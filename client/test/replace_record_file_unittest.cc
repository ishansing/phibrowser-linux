// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The replace record file (the port
// datacore/sync/ports.h ReplaceRecordStore; Mac DataCoreReplace.swift:14-58,
// DataCoreReplaceRecord). The JSON is read back by value.

#include "client/store/data_core/replace_record_file.h"

#include <stdlib.h>
#include <sys/stat.h>

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "datacore/sync/ports.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_datacore::sync::ReplaceRecord;
using phi_datacore::sync::ReplaceRecordRead;

// The first answer of a call, from any thread.
template <typename T>
class Await {
 public:
  std::function<void(T)> Callback() {
    std::shared_ptr<State> state = state_;
    return [state](T value) {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->answers.push_back(std::move(value));
      state->thread = std::this_thread::get_id();
      state->changed.notify_all();
    };
  }
  T Get() {
    std::unique_lock<std::mutex> lock(state_->mutex);
    if (!state_->changed.wait_for(lock, std::chrono::seconds(30),
                                  [&] { return !state_->answers.empty(); })) {
      ADD_FAILURE() << "the record did not answer";
      return T{};
    }
    return state_->answers.front();
  }
  size_t count() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->answers.size();
  }
  std::thread::id thread() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->thread;
  }

 private:
  struct State {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<T> answers;
    std::thread::id thread;
  };
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

class ReplaceRecordFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-replace-record-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    dir_ = pattern;
    path_ = dir_ + "/pairing-replace.json";
  }
  void TearDown() override {
    std::string cmd = "rm -rf '" + dir_ + "'";
    if (system(cmd.c_str()) != 0) {
      ADD_FAILURE();
    }
  }

  ReplaceRecordRead ReadNow(ReplaceRecordFile& file) {
    Await<ReplaceRecordRead> answer;
    file.Read(answer.Callback());
    return answer.Get();
  }
  bool WriteNow(ReplaceRecordFile& file, ReplaceRecord record) {
    Await<bool> answer;
    file.Write(std::move(record), answer.Callback());
    return answer.Get();
  }
  bool RemoveNow(ReplaceRecordFile& file) {
    Await<bool> answer;
    file.Remove(answer.Callback());
    return answer.Get();
  }
  std::string Text() {
    std::ifstream in(path_, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }
  void SetText(const std::string& text) {
    std::ofstream out(path_, std::ios::binary);
    out << text;
  }
  bool Exists() {
    struct stat info = {};
    return stat(path_.c_str(), &info) == 0;
  }

  std::string dir_;
  std::string path_;
};

std::string Bytes() {
  std::string bytes;
  for (int i = 0; i < 16; ++i) {
    bytes.push_back(static_cast<char>(i * 0x11));
  }
  return bytes;
}

ReplaceRecord Full() {
  return ReplaceRecord{Bytes(), {"Profile 2", "Profile 3"}, false};
}

constexpr char kUpper[] = "00112233-4455-6677-8899-AABBCCDDEEFF";

// Mac :39: no file reads as no record, readable.
TEST_F(ReplaceRecordFileTest, NoFileReadsAsNoRecord) {
  ReplaceRecordFile file(dir_);
  const ReplaceRecordRead read = ReadNow(file);
  EXPECT_TRUE(read.readable);
  EXPECT_FALSE(read.record.has_value());
  EXPECT_FALSE(Exists());
}

// The three keys round trip; Mac's shape exactly, the operation in
// upper case; mode 0600 as the cleanup record's.
TEST_F(ReplaceRecordFileTest, TheThreeKeysRoundTrip) {
  ReplaceRecordFile file(dir_);
  ASSERT_TRUE(WriteNow(file, Full()));
  std::optional<base::Value> json = base::JSONReader::Read(Text());
  ASSERT_TRUE(json && json->is_dict());
  const base::DictValue dict = std::move(json)
                                   .value_or(base::Value(base::DictValue()))
                                   .GetDict()
                                   .Clone();
  EXPECT_EQ(3u, dict.size());
  ASSERT_NE(nullptr, dict.FindString("operation"));
  EXPECT_EQ(kUpper, *dict.FindString("operation"));
  ASSERT_NE(nullptr, dict.FindList("profiles"));
  EXPECT_EQ(2u, dict.FindList("profiles")->size());
  EXPECT_EQ(std::optional<bool>(false), dict.FindBool("replaced"));
  struct stat info = {};
  ASSERT_EQ(0, stat(path_.c_str(), &info));
  EXPECT_EQ(0600u, info.st_mode & 0777);

  ReplaceRecordRead read = ReadNow(file);
  EXPECT_TRUE(read.readable);
  EXPECT_EQ(std::optional<ReplaceRecord>(Full()), read.record);

  ReplaceRecord replaced = Full();
  replaced.replaced = true;
  ASSERT_TRUE(WriteNow(file, replaced));
  read = ReadNow(file);
  EXPECT_EQ(std::optional<ReplaceRecord>(replaced), read.record);
}

// An operation in lower case reads too.
TEST_F(ReplaceRecordFileTest, ALowerCaseOperationReads) {
  SetText(R"({"operation":"00112233-4455-6677-8899-aabbccddeeff",)"
          R"("profiles":["Profile 2"],"replaced":true,"extra":1})");
  ReplaceRecordFile file(dir_);
  const ReplaceRecordRead read = ReadNow(file);
  EXPECT_TRUE(read.readable);
  ASSERT_TRUE(read.record.has_value());
  const ReplaceRecord record = read.record.value_or(ReplaceRecord());
  EXPECT_EQ(Bytes(), record.operation);
  EXPECT_TRUE(record.replaced);
}

// Each unreadable form; the file survives the read.
TEST_F(ReplaceRecordFileTest, UnreadableFormsLeaveTheFile) {
  const std::string op = std::string("\"operation\":\"") + kUpper + "\"";
  const std::string forms[] = {
      "not json",
      "[1, 2]",
      "{" + op + ",\"profiles\":[]}",
      "{" + op + ",\"replaced\":false}",
      "{\"profiles\":[],\"replaced\":false}",
      "{" + op + ",\"profiles\":\"x\",\"replaced\":false}",
      "{" + op + ",\"profiles\":[1],\"replaced\":false}",
      "{" + op + ",\"profiles\":[],\"replaced\":\"no\"}",
      "{\"operation\":7,\"profiles\":[],\"replaced\":false}",
      "{\"operation\":\"not-a-uuid\",\"profiles\":[],\"replaced\":false}",
  };
  for (const std::string& form : forms) {
    SCOPED_TRACE(form);
    SetText(form);
    ReplaceRecordFile file(dir_);
    const ReplaceRecordRead read = ReadNow(file);
    EXPECT_FALSE(read.readable);
    EXPECT_FALSE(read.record.has_value());
    EXPECT_EQ(form, Text());
  }
}

// Mac :52-56: Remove deletes; a missing file counts as removed.
TEST_F(ReplaceRecordFileTest, RemoveDeletesAndAMissingFileCounts) {
  ReplaceRecordFile file(dir_);
  ASSERT_TRUE(WriteNow(file, Full()));
  EXPECT_TRUE(RemoveNow(file));
  EXPECT_FALSE(Exists());
  EXPECT_TRUE(RemoveNow(file));
  // An operation that is not 16 bytes is not written.
  ReplaceRecord bad = Full();
  bad.operation = "short";
  EXPECT_FALSE(WriteNow(file, bad));
  EXPECT_FALSE(Exists());
}

// Answers come from the record's own thread, never inside the call.
TEST_F(ReplaceRecordFileTest, AnswersOnItsOwnThread) {
  ReplaceRecordFile file(dir_);
  Await<ReplaceRecordRead> answer;
  file.Read(answer.Callback());
  answer.Get();
  EXPECT_NE(std::this_thread::get_id(), answer.thread());
}

}  // namespace
}  // namespace phi_client
