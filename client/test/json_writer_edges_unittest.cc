// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the client's hand-written JSON writers and the core's base::JSONWriter
// make of the same awkward inputs today. This pins behaviour, right or wrong:
// a writer that changes a row here changes what its readers get.
//
// Ours: JsonQuoted for strings; for numbers the writer of overlay
// positions (MakeOverlayAgentCursor, three decimals at most), the writer of
// split fractions in a restore batch (shortest digits) and std::to_string
// for integers (MakeOverlayShell). "same" is whether a JSON reader that has
// one number type, as the pages do, gets one value from ours and the core's.

#include <unistd.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/archive_restore.h"
#include "client/json_write.h"
#include "client/overlay_json.h"
#include "client/shell_json.h"
#include "client/store/tab_archive_store.h"
#include "client/test/archive_restore_fakes.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
using std::string_view_literals::operator""sv;

std::string Core(const base::Value& value, int options) {
  std::string text;
  EXPECT_TRUE(base::JSONWriter::WriteWithOptions(value, options, &text));
  return text;
}

constexpr int kDefault = 0;
constexpr int kOmit = base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION;

// U+FFFD in UTF-8.
#define FFFD "\xef\xbf\xbd"

TEST(JsonWriterEdgesTest, Strings) {
  const struct {
    const char* name;
    std::string_view input;
    std::string_view core;
  } cases[] = {
      {"empty", "", R"("")"},
      {"ascii", "a b", R"("a b")"},
      {"quote and backslash", R"(a"b\c)", R"("a\"b\\c")"},
      {"slash", "a/b", R"("a/b")"},
      {"angles and ampersand", "<>&", R"("\u003C>&")"},
      {"0x00", "\0"sv, R"("\u0000")"},
      {"0x08", "\x08", R"("\b")"},
      {"0x0a", "\x0a", R"("\n")"},
      {"0x1f", "\x1f", R"("\u001F")"},
      {"0x7f", "\x7f", "\"\x7f\""},
      {"U+2028 U+2029", "\xe2\x80\xa8\xe2\x80\xa9", R"("\u2028\u2029")"},
      {"4-byte character", "\xf0\x9f\x98\x80", "\"\xf0\x9f\x98\x80\""},
      {"truncated sequence", "\xe2\x82", "\"" FFFD "\""},
      {"truncated before ASCII", "\xe2\x82z", "\"" FFFD "z\""},
      {"bare 0x80", "\x80", "\"" FFFD "\""},
      {"bare 0xff", "\xff", "\"" FFFD "\""},
      {"encoded surrogate", "\xed\xa0\x80", "\"" FFFD FFFD FFFD "\""},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const base::Value value(c.input);
    EXPECT_EQ(c.core, Core(value, kDefault));
    EXPECT_EQ(c.core, Core(value, kOmit));
    EXPECT_EQ(c.core, JsonQuoted(c.input));
  }
}

#undef FFFD

// The text between `before` and `after` in `message`.
std::string Between(const std::string& message,
                    const std::string& before,
                    const std::string& after) {
  const size_t begin = message.find(before);
  if (begin == std::string::npos) {
    ADD_FAILURE() << "no " << before << " in " << message;
    return "";
  }
  const size_t from = begin + before.size();
  const size_t end = message.find(after, from);
  if (end == std::string::npos) {
    ADD_FAILURE() << "no " << after << " in " << message;
    return "";
  }
  return message.substr(from, end - from);
}

// The number a page reads from `text`; nullopt when it is not JSON.
std::optional<double> PageNumber(std::string_view text) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  return value ? value->GetIfDouble() : std::nullopt;
}

bool Same(std::string_view ours, std::string_view core) {
  const std::optional<double> a = PageNumber(ours);
  return a && a == PageNumber(core);
}

// Writes `fraction` as a pane share of a two-page split by restoring an
// archived record that holds it; nullopt when the store refuses the record,
// so the writer never sees the number.
class SplitFractionWriter {
 public:
  SplitFractionWriter()
      : root_(fs::temp_directory_path() /
              ("phi_json_edges_" + std::to_string(::getpid()))) {
    fs::remove_all(root_);
    fs::create_directories(root_);
    EXPECT_EQ(store_.Open(root_.string()), TabArchiveStore::OpenResult::kOk);
    port_.store = &store_;
    port_.loaded = {"Default"};
    port_.spaces["space"] = {"Default", "Work"};
    port_.browser_for["space"] = 7;
    port_.windows[7].window = 7;
    port_.windows[7].profile_id = "Default";
    port_.windows[7].space_id = "space";
    port_.windows[7].stored_space = true;
  }
  ~SplitFractionWriter() {
    restore_.Stop();
    store_.Close();
    fs::remove_all(root_);
  }
  SplitFractionWriter(const SplitFractionWriter&) = delete;
  SplitFractionWriter& operator=(const SplitFractionWriter&) = delete;

  std::optional<std::string> Write(double fraction) {
    TabArchiveRecord record;
    record.id = "record-" + std::to_string(++records_);
    record.source_profile_id = "Default";
    record.source_space_id = "space";
    record.members = {{"https://a.test/", "a"}, {"https://b.test/", "b"}};
    record.split_layout = "vertical";
    record.split_fractions = {fraction, 0.5};
    if (!store_.AddPending(record)) {
      return std::nullopt;
    }
    EXPECT_TRUE(store_.Finalize(record.id));
    port_.restores.clear();
    restore_.Restore({record.id}, "space", [](const ArchiveRestoreResult&) {});
    if (port_.restores.size() != 1) {
      ADD_FAILURE() << "no batch for " << fraction;
      return std::nullopt;
    }
    return Between(port_.restores[0].splits, "\"fractions\":[", ",");
  }

 private:
  fs::path root_;
  TabArchiveStore store_;
  ArchiveRestoreFakePort port_;
  ArchiveRestore restore_{port_};
  int records_ = 0;
};

TEST(JsonWriterEdgesTest, Doubles) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  constexpr double kInf = std::numeric_limits<double>::infinity();
  // A null `fraction`: the store takes shares of 0 to 1 only, so the split
  // writer cannot be handed the number.
  const struct {
    const char* name;
    double input;
    std::string_view overlay;
    const char* fraction;
    std::string_view core;
    std::string_view core_omit;
    bool overlay_same;
    std::optional<bool> fraction_same;
  } cases[] = {
      {"0", 0.0, "0", "0", "0.0", "0", true, true},
      // The split writer used to print "-0" and "1e-07" (printf); it now
      // writes what the shared writer writes: "0" and "1e-7".
      {"-0.0", -0.0, "0", "0", "-0.0", "0", true, true},
      {"1.0", 1.0, "1", "1", "1.0", "1", true, true},
      {"40.0", 40.0, "40", nullptr, "40.0", "40", true, std::nullopt},
      {"1/3", 1.0 / 3, "0.333", "0.3333333333333333", "0.3333333333333333",
       "0.3333333333333333", false, true},
      {"1e-7", 1e-7, "0", "1e-7", "1e-7", "1e-7", false, true},
      {"1e21", 1e21, "1e+21", nullptr, "1e+21", "1e+21", true, std::nullopt},
      {"13-digit milliseconds", 1733616000000.0, "1733616000000", nullptr,
       "1.733616e+12", "1733616000000", true, std::nullopt},
      {"2^31", 2147483648.0, "2147483648", nullptr, "2147483648.0",
       "2147483648", true, std::nullopt},
      // 2^53 + 1 has no double: the literal is 2^53.
      {"2^53+1", 9007199254740993.0, "9007199254740992", nullptr,
       "9.007199254740992e+15", "9007199254740992", true, std::nullopt},
      // base::Value holds 0 for these, here and in the overlay messages.
      {"NaN", kNan, "0", nullptr, "0.0", "0", true, std::nullopt},
      {"infinity", kInf, "0", nullptr, "0.0", "0", true, std::nullopt},
      {"-infinity", -kInf, "0", nullptr, "0.0", "0", true, std::nullopt},
  };
  SplitFractionWriter fractions;
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const std::string overlay =
        Between(MakeOverlayAgentCursor(c.input, 0), "\"x\":", ",");
    EXPECT_EQ(c.overlay, overlay);
    const base::Value value(c.input);
    const std::string core = Core(value, kDefault);
    const std::string core_omit = Core(value, kOmit);
    EXPECT_EQ(c.core, core);
    EXPECT_EQ(c.core_omit, core_omit);
    EXPECT_EQ(c.overlay_same, Same(overlay, core));
    EXPECT_EQ(c.overlay_same, Same(overlay, core_omit));
    const std::optional<std::string> fraction = fractions.Write(c.input);
    if (!c.fraction) {
      EXPECT_FALSE(fraction.has_value()) << fraction.value_or("");
      continue;
    }
    EXPECT_EQ(c.fraction, fraction.value_or("(refused)"));
    EXPECT_EQ(c.fraction_same, Same(fraction.value_or(""), core));
    EXPECT_EQ(c.fraction_same, Same(fraction.value_or(""), core_omit));
  }
}

// base::Value has 32-bit integers only, so a larger one goes in as a double.
TEST(JsonWriterEdgesTest, Integers) {
  const struct {
    const char* name;
    int64_t input;
    std::string_view ours;
    std::string_view core;
    std::string_view core_omit;
    bool same;
  } cases[] = {
      {"0", 0, "0", "0", "0", true},
      {"40", 40, "40", "40", "40", true},
      {"13-digit milliseconds", 1733616000000, "1733616000000", "1.733616e+12",
       "1733616000000", true},
      {"2^31", int64_t{1} << 31, "2147483648", "2147483648.0", "2147483648",
       true},
      // The overlay message holds it as a double, as a page would read it.
      {"2^53+1", (int64_t{1} << 53) + 1, "9007199254740992",
       "9.007199254740992e+15", "9007199254740992", true},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const std::string ours =
        Between(MakeOverlayShell(c.input, WindowMode::kNormal, false),
                "\"shell\":", ",");
    EXPECT_EQ(c.ours, ours);
    const bool fits = c.input >= std::numeric_limits<int>::min() &&
                      c.input <= std::numeric_limits<int>::max();
    const base::Value value = fits ? base::Value(static_cast<int>(c.input))
                                   : base::Value(static_cast<double>(c.input));
    const std::string core = Core(value, kDefault);
    const std::string core_omit = Core(value, kOmit);
    EXPECT_EQ(c.core, core);
    EXPECT_EQ(c.core_omit, core_omit);
    EXPECT_EQ(c.same, Same(ours, core));
    EXPECT_EQ(c.same, Same(ours, core_omit));
  }
}

}  // namespace
}  // namespace phi_client
