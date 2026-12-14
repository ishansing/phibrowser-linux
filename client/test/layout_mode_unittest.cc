// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/layout_mode.h"

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/store/global_preferences_file.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// The layout mode in the global preferences file: Mac's key
// "layoutMode" and raw values (PhiPreferences.swift:30-33, :381-407),
// Windows' too (phi_app_model.cc:78, :399). The default is ONE constant
// (it was Performance once); a value this client does not know reads
// as the default and stays in the file until the user chooses a mode
// (Mac loadLayoutMode falls back, PhiPreferences.swift:383-402).
class LayoutModeTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_layout_mode_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string UserDataDir() const { return root_.string(); }
  fs::path File() const { return root_ / "Phi" / "PhiPreferences.json"; }
  void WriteRaw(const std::string& text) {
    fs::create_directories(File().parent_path());
    std::ofstream(File(), std::ios::binary) << text;
  }
  base::DictValue ReadDict() const {
    std::ifstream in(File(), std::ios::binary);
    const std::string raw((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    return dict ? std::move(*dict) : base::DictValue();
  }

  fs::path root_;
};

// A user who has not chosen a layout gets Balanced (Mac's
// default, SyncableSettings.swift:160).
TEST_F(LayoutModeTest, TheDefaultIsBalanced) {
  EXPECT_EQ(LayoutMode::kBalanced, kDefaultLayoutMode);
}

TEST_F(LayoutModeTest, TheNamesAreMacsRawValues) {
  EXPECT_STREQ("performance", LayoutModeName(LayoutMode::kPerformance));
  EXPECT_STREQ("balanced", LayoutModeName(LayoutMode::kBalanced));
  EXPECT_EQ(LayoutMode::kPerformance, LayoutModeFromName("performance"));
  EXPECT_EQ(LayoutMode::kBalanced, LayoutModeFromName("balanced"));
  EXPECT_EQ(std::nullopt, LayoutModeFromName("comfortable"));
  EXPECT_EQ(std::nullopt, LayoutModeFromName("Balanced"));
  EXPECT_EQ(std::nullopt, LayoutModeFromName(""));
}

TEST_F(LayoutModeTest, AMissingKeyReadsAsTheDefaultAndWritesNothing) {
  EXPECT_EQ(kDefaultLayoutMode,
            ReadLayoutMode(*OpenGlobalPreferences(UserDataDir())));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
}

TEST_F(LayoutModeTest, EachModeIsStoredUnderMacsKeyAndReadBack) {
  for (LayoutMode mode : {LayoutMode::kBalanced, LayoutMode::kPerformance}) {
    StoreLayoutMode(*OpenGlobalPreferences(UserDataDir()), mode);
    const base::DictValue dict = ReadDict();
    const std::string* stored = dict.FindString("layoutMode");
    ASSERT_TRUE(stored);
    EXPECT_EQ(LayoutModeName(mode), *stored);
    EXPECT_EQ(mode, ReadLayoutMode(*OpenGlobalPreferences(UserDataDir())));
  }
}

TEST_F(LayoutModeTest, AnUnknownValueReadsAsTheDefaultAndIsLeftInTheFile) {
  for (const char* raw : {R"({"schema":1,"layoutMode":"comfortable"})",
                          R"({"schema":1,"layoutMode":"wide"})",
                          R"({"schema":1,"layoutMode":true})"}) {
    WriteRaw(raw);
    auto prefs = OpenGlobalPreferences(UserDataDir());
    EXPECT_EQ(kDefaultLayoutMode, ReadLayoutMode(*prefs)) << raw;
    // Reading does not replace what is there.
    const base::Value before = base::JSONReader::Read(raw, base::JSON_PARSE_RFC)
                                   .value_or(base::Value());
    ASSERT_TRUE(before.is_dict());
    EXPECT_EQ(*before.GetDict().Find("layoutMode"),
              *ReadDict().Find("layoutMode"))
        << raw;
  }
}

TEST_F(LayoutModeTest, ChoosingAModeReplacesAnUnknownValue) {
  WriteRaw(R"({"schema":1,"layoutMode":"comfortable"})");
  // The default itself is written too: the user chose it.
  StoreLayoutMode(*OpenGlobalPreferences(UserDataDir()), kDefaultLayoutMode);
  const base::DictValue dict = ReadDict();
  const std::string* stored = dict.FindString("layoutMode");
  ASSERT_TRUE(stored);
  EXPECT_EQ(LayoutModeName(kDefaultLayoutMode), *stored);
}

TEST_F(LayoutModeTest, StoringTheModeKeepsTheFilesOtherKeys) {
  WriteRaw(R"({"schema":1,"newTabsAtTop":true,"guestModeEnabled":true,)"
           R"("someNewerKey":{"a":1}})");
  StoreLayoutMode(*OpenGlobalPreferences(UserDataDir()), LayoutMode::kBalanced);
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(true, dict.FindBool("newTabsAtTop"));
  EXPECT_EQ(true, dict.FindBool("guestModeEnabled"));
  ASSERT_TRUE(dict.FindDict("someNewerKey"));
  EXPECT_EQ(1, dict.FindDict("someNewerKey")->FindInt("a"));
  const std::string* stored = dict.FindString("layoutMode");
  ASSERT_TRUE(stored);
  EXPECT_EQ("balanced", *stored);
}

}  // namespace
}  // namespace phi_client
