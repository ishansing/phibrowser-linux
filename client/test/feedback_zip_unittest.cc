// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The feedback log archive: a zip the client writes
// itself, which a standard tool (Info-ZIP's unzip) lists, tests and extracts.

#include "client/feedback_zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <system_error>
#include <vector>

#include "client/png_encode.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// 2026-12-02 12:00:00 UTC.
constexpr int64_t kNoon = 1796212800;

class FeedbackZipTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-feedback-zip-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
  }
  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }
  std::string Save(const std::string& bytes) {
    const std::string path = root_ + "/logs.zip";
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
  }
  // What `command` prints, and its exit status in `*status`.
  static std::string Run(const std::string& command, int* status) {
    std::string out;
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) {
      *status = -1;
      return out;
    }
    char buffer[4096];
    size_t got = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
      out.append(buffer, got);
    }
    *status = pclose(pipe);
    return out;
  }
  static bool HaveUnzip() { return access("/usr/bin/unzip", X_OK) == 0; }

  std::string root_;
};

TEST_F(FeedbackZipTest, AStandardToolListsTestsAndExtractsTheEntries) {
  if (!HaveUnzip()) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  // The legacy job's two entries (Mac FeedbackOutbox.swift:650-664,
  // :683-689, :710-716), one of them large and binary.
  std::string logs;
  for (int i = 0; i < 70000; ++i) {
    logs += static_cast<char>(i * 7);
  }
  const std::string manifest = "[\n  {\n    \"archivePath\" : \"x\"\n  }\n]";
  const std::string path = Save(StoredZip(
      {{"system_logs.txt", logs}, {"collection-manifest.json", manifest}},
      kNoon));
  int status = 0;
  const std::string names = Run("/usr/bin/unzip -Z1 " + path, &status);
  EXPECT_EQ(0, status);
  EXPECT_EQ("system_logs.txt\ncollection-manifest.json\n", names);
  Run("/usr/bin/unzip -tqq " + path, &status);
  EXPECT_EQ(0, status) << "unzip -t found a CRC or structure error";
  EXPECT_EQ(logs,
            Run("/usr/bin/unzip -p " + path + " system_logs.txt", &status));
  EXPECT_EQ(0, status);
  EXPECT_EQ(
      manifest,
      Run("/usr/bin/unzip -p " + path + " collection-manifest.json", &status));
}

TEST_F(FeedbackZipTest, EntriesAreStoredWithTheirCrcAndUtf8Names) {
  const std::string data = "hello";
  const std::string zip = StoredZip({{"d\xc3\xa9j\xc3\xa0.txt", data}}, kNoon);
  ASSERT_GE(zip.size(), 30u);
  auto u16 = [&](size_t at) {
    return static_cast<unsigned>(static_cast<uint8_t>(zip[at])) |
           static_cast<unsigned>(static_cast<uint8_t>(zip[at + 1])) << 8;
  };
  auto u32 = [&](size_t at) {
    return static_cast<uint32_t>(u16(at)) | static_cast<uint32_t>(u16(at + 2))
                                                << 16;
  };
  // APPNOTE 4.3.7: the local file header.
  EXPECT_EQ(0x04034b50u, u32(0));
  EXPECT_EQ(0x0800u, u16(6) & 0x0808u);  // UTF-8, no data descriptor.
  EXPECT_EQ(0u, u16(8));                 // Stored.
  EXPECT_EQ(Crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size()),
            u32(14));
  EXPECT_EQ(data.size(), u32(18));
  EXPECT_EQ(data.size(), u32(22));
  // The end of central directory record: one entry.
  ASSERT_GE(zip.size(), 22u);
  const size_t end = zip.size() - 22;
  EXPECT_EQ(0x06054b50u, u32(end));
  EXPECT_EQ(1u, u16(end + 10));
}

// The CRC-32 of every length around the 8-byte steps of the writer's own
// CRC (ISO 3309 as the PNG writer has it, png_encode.h), from every
// alignment.
TEST_F(FeedbackZipTest, TheCrcIsIso3309ForEveryLengthAndAlignment) {
  std::string bytes;
  for (int i = 0; i < 80; ++i) {
    bytes += static_cast<char>(i * 37 + 11);
  }
  for (size_t start = 0; start < 8; ++start) {
    for (size_t length = 0; length + start <= bytes.size(); ++length) {
      const std::string data = bytes.substr(start, length);
      const std::string zip = StoredZip({{"a", data}}, kNoon);
      ASSERT_GE(zip.size(), 18u);
      uint32_t crc = 0;
      for (int b = 3; b >= 0; --b) {
        crc = (crc << 8) | static_cast<uint8_t>(zip[14 + b]);
      }
      EXPECT_EQ(
          Crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size()),
          crc)
          << "start " << start << " length " << length;
    }
  }
}

TEST_F(FeedbackZipTest, AnEmptyListIsAnEmptyArchive) {
  // APPNOTE 4.3.16: only the end record.
  const std::string zip = StoredZip({}, kNoon);
  ASSERT_EQ(22u, zip.size());
  EXPECT_EQ(std::string("PK\x05\x06", 4), zip.substr(0, 4));
}

}  // namespace
}  // namespace phi_client
