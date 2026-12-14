// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The FydeOS device key file.

#include "client/store/device_key_files.h"

#include <stdlib.h>
#include <sys/stat.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

class DeviceKeyFilesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-device-key-files-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    dir_ = pattern;
    path_ = dir_ + "/sync-device-key";
  }
  void TearDown() override {
    std::string cmd = "rm -rf '" + dir_ + "'";
    if (system(cmd.c_str()) != 0) {
      ADD_FAILURE();
    }
  }

  void WriteRaw(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  }
  std::vector<uint8_t> ReadRaw(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
  }

  // What ReadKeyFile handed to `use`: how often, and a copy of the bytes.
  KeyFileRead Read(const std::string& path,
                   int* calls,
                   std::vector<uint8_t>* bytes) {
    return ReadKeyFile(path, [&](std::span<const uint8_t> b) {
      ++*calls;
      bytes->assign(b.begin(), b.end());
    });
  }

  std::string dir_;
  std::string path_;
};

std::vector<uint8_t> FakeKey(size_t size) {
  std::vector<uint8_t> key(size);
  for (size_t i = 0; i < size; ++i) {
    key[i] = static_cast<uint8_t>(i % 2 ? 0xff : i);
  }
  return key;
}

TEST_F(DeviceKeyFilesTest, AWrittenKeyIsReadBackAndOnlyItsUserMayReadIt) {
  const std::vector<uint8_t> key = FakeKey(32);
  ASSERT_TRUE(WriteKeyFile(path_, key));
  struct stat info = {};
  ASSERT_EQ(0, stat(path_.c_str(), &info));
  EXPECT_EQ(0600u, info.st_mode & 0777);
  EXPECT_EQ(32, info.st_size);
  int calls = 0;
  std::vector<uint8_t> seen;
  EXPECT_EQ(KeyFileRead::kFound, Read(path_, &calls, &seen));
  EXPECT_EQ(1, calls);
  EXPECT_TRUE(seen == key) << "the bytes read differ from those written";
}

TEST_F(DeviceKeyFilesTest, WritingAgainReplacesTheFile) {
  ASSERT_TRUE(WriteKeyFile(path_, FakeKey(32)));
  const std::vector<uint8_t> other(32, 7);
  ASSERT_TRUE(WriteKeyFile(path_, other));
  EXPECT_TRUE(ReadRaw(path_) == other);
}

TEST_F(DeviceKeyFilesTest, NoFileIsAbsent) {
  int calls = 0;
  std::vector<uint8_t> seen;
  EXPECT_EQ(KeyFileRead::kAbsent, Read(path_, &calls, &seen));
  EXPECT_EQ(KeyFileRead::kAbsent,
            Read(dir_ + "/no-such-dir/sync-device-key", &calls, &seen));
  EXPECT_EQ(0, calls);
}

// A directory where the file should be: EISDIR, which is not "no key". (A
// directory rather than chmod 000, which root could still read.)
TEST_F(DeviceKeyFilesTest, AFileThatCannotBeReadIsUnreadableNotAbsent) {
  ASSERT_EQ(0, mkdir(path_.c_str(), 0700));
  int calls = 0;
  std::vector<uint8_t> seen;
  EXPECT_EQ(KeyFileRead::kUnreadable, Read(path_, &calls, &seen));
  EXPECT_EQ(0, calls);
}

TEST_F(DeviceKeyFilesTest, AnEmptyFileIsFoundWithNoBytes) {
  WriteRaw(path_, {});
  int calls = 0;
  std::vector<uint8_t> seen = {9};
  EXPECT_EQ(KeyFileRead::kFound, Read(path_, &calls, &seen));
  EXPECT_EQ(1, calls);
  EXPECT_TRUE(seen.empty());
}

TEST_F(DeviceKeyFilesTest, ALongFileIsFoundWithItsFirstBytesOnly) {
  const std::vector<uint8_t> long_file = FakeKey(100);
  WriteRaw(path_, long_file);
  int calls = 0;
  std::vector<uint8_t> seen;
  EXPECT_EQ(KeyFileRead::kFound, Read(path_, &calls, &seen));
  EXPECT_EQ(1, calls);
  EXPECT_TRUE(seen ==
              std::vector<uint8_t>(long_file.begin(), long_file.begin() + 64));
}

// The temp file's name taken by a directory: the write cannot start, and
// nothing is left at the key's path.
TEST_F(DeviceKeyFilesTest, AWriteThatFailsLeavesNoFile) {
  ASSERT_EQ(0, mkdir((path_ + ".tmp").c_str(), 0700));
  EXPECT_FALSE(WriteKeyFile(path_, FakeKey(32)));
  struct stat info = {};
  EXPECT_NE(0, stat(path_.c_str(), &info));
}

std::atomic<int> g_wiped{0};
std::atomic<int> g_wiped_dirty{0};
void CountWipes(std::span<const uint8_t> storage) {
  ++g_wiped;
  for (uint8_t b : storage) {
    if (b != 0) {
      ++g_wiped_dirty;
      return;
    }
  }
}

TEST_F(DeviceKeyFilesTest, TheReadBufferIsZerosWhenItGoesAway) {
  ASSERT_TRUE(WriteKeyFile(path_, FakeKey(32)));
  g_wiped = 0;
  g_wiped_dirty = 0;
  KeyBuffer::SetWipeObserverForTesting(&CountWipes);
  int calls = 0;
  std::vector<uint8_t> seen;
  EXPECT_EQ(KeyFileRead::kFound, Read(path_, &calls, &seen));
  {
    KeyBuffer buffer;
    buffer.storage()[0] = 0x5a;
    buffer.SetSize(1);
  }
  KeyBuffer::SetWipeObserverForTesting(nullptr);
  EXPECT_LE(2, g_wiped.load());
  EXPECT_EQ(0, g_wiped_dirty.load());
}

// RETIRE (proto DeviceKeyRotation; Mac AccountDataCore.swift:
// 1196-1198 with delete :1143-1148): the file goes; none counts as gone.
TEST_F(DeviceKeyFilesTest, RemovingDeletesTheFileAndNoneCountsAsDeleted) {
  WriteRaw(path_, std::vector<uint8_t>(32, 7));
  EXPECT_TRUE(RemoveKeyFile(path_));
  struct stat info = {};
  EXPECT_NE(0, stat(path_.c_str(), &info));
  EXPECT_TRUE(RemoveKeyFile(path_));
}

// Any other error is a failure: a directory in the file's place stays.
TEST_F(DeviceKeyFilesTest, AFileThatCannotBeRemovedIsAFailure) {
  ASSERT_EQ(0, mkdir(path_.c_str(), 0700));
  EXPECT_FALSE(RemoveKeyFile(path_));
  struct stat info = {};
  ASSERT_EQ(0, stat(path_.c_str(), &info));
  EXPECT_TRUE(S_ISDIR(info.st_mode));
}

}  // namespace
}  // namespace phi_client
