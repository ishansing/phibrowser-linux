// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The cleanup record file (the port
// datacore/sync/ports.h CleanupRecordStore; Mac DataCoreSyncCleanup.swift:
// 50-99, DataCoreCleanupRecord). The JSON is read back by value.

#include "client/store/data_core/cleanup_record_file.h"

#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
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

using phi_datacore::sync::CleanupRecord;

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

class CleanupRecordFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-cleanup-record-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    dir_ = pattern;
    path_ = dir_ + "/sync-cleanup.json";
  }
  void TearDown() override {
    std::string cmd = "rm -rf '" + dir_ + "'";
    if (system(cmd.c_str()) != 0) {
      ADD_FAILURE();
    }
  }

  std::optional<CleanupRecord> ReadNow(CleanupRecordFile& record) {
    Await<std::optional<CleanupRecord>> answer;
    record.Read(answer.Callback());
    return answer.Get();
  }
  bool UpdateNow(CleanupRecordFile& record,
                 std::function<void(CleanupRecord&)> change) {
    Await<bool> answer;
    record.Update(std::move(change), answer.Callback());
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

CleanupRecord Full() {
  CleanupRecord record;
  record.barrier = CleanupRecord::Barrier{"phi.cleanup/r1", 7};
  record.receipts = {"artifact-a", "artifact-b"};
  record.pending_mode = 2;
  return record;
}

// Mac :95-98: no file reads as empty contents; nothing is written by
// a read.
TEST_F(CleanupRecordFileTest, NoFileReadsAsAnEmptyRecord) {
  CleanupRecordFile record(dir_);
  std::optional<CleanupRecord> read = ReadNow(record);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(CleanupRecord{}, *read);
  EXPECT_FALSE(Exists());
}

// The file has Mac's fields (DataCoreSyncCleanup.swift:56-66) and
// reads back equal, also in a new object.
TEST_F(CleanupRecordFileTest, AnUpdateWritesMacsFieldsAndReadsBack) {
  {
    CleanupRecordFile record(dir_);
    EXPECT_TRUE(UpdateNow(record, [](CleanupRecord& r) { r = Full(); }));
  }
  std::optional<base::Value> json = base::JSONReader::Read(Text());
  if (!(json.has_value() && json->is_dict())) {
    FAIL() << "no json";
  }
  const base::DictValue& dict = json->GetDict();
  const base::DictValue* barrier = dict.FindDict("barrier");
  ASSERT_NE(nullptr, barrier);
  const std::string* reference = barrier->FindString("reference");
  ASSERT_NE(nullptr, reference);
  EXPECT_EQ("phi.cleanup/r1", *reference);
  EXPECT_EQ(7, barrier->FindInt("epoch").value_or(-1));
  const base::ListValue* receipts = dict.FindList("receipts");
  ASSERT_NE(nullptr, receipts);
  ASSERT_EQ(2u, receipts->size());
  EXPECT_EQ("artifact-a", (*receipts)[0].GetString());
  EXPECT_EQ("artifact-b", (*receipts)[1].GetString());
  EXPECT_EQ(2, dict.FindInt("pending").value_or(-1));
  EXPECT_EQ(3u, dict.size());

  CleanupRecordFile again(dir_);
  std::optional<CleanupRecord> read = ReadNow(again);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(Full(), *read);
  struct stat info = {};
  ASSERT_EQ(0, stat(path_.c_str(), &info));
  EXPECT_EQ(0600u, info.st_mode & 0777);
}

// Mac's encoder leaves out an unset optional: an empty record is only the
// receipts.
TEST_F(CleanupRecordFileTest, UnsetFieldsAreLeftOut) {
  CleanupRecordFile record(dir_);
  EXPECT_TRUE(
      UpdateNow(record, [](CleanupRecord& r) { r.receipts.push_back("x"); }));
  std::optional<base::Value> json = base::JSONReader::Read(Text());
  if (!(json.has_value() && json->is_dict())) {
    FAIL() << "no json";
  }
  EXPECT_EQ(1u, json->GetDict().size());
  EXPECT_NE(nullptr, json->GetDict().FindList("receipts"));
}

// A file Mac wrote reads as its contents (unknown members ignored, as
// Swift's decoder does; null optionals are unset).
TEST_F(CleanupRecordFileTest, AFileInMacsFormReads) {
  SetText(
      R"({"receipts":["artifact-a","artifact-b"],"pending":2,)"
      R"("barrier":{"epoch":7,"reference":"phi.cleanup/r1"},"later":true})");
  CleanupRecordFile record(dir_);
  std::optional<CleanupRecord> read = ReadNow(record);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(Full(), *read);
  SetText(R"({"receipts":[],"barrier":null,"pending":null})");
  read = ReadNow(record);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(CleanupRecord{}, *read);
}

// An epoch beyond an int's range is kept exactly below 2^53; beyond that
// it is not written.
TEST_F(CleanupRecordFileTest, ALargeEpochIsKeptExactlyOrNotWritten) {
  CleanupRecordFile record(dir_);
  const int64_t large = (int64_t{1} << 53) - 1;
  EXPECT_TRUE(UpdateNow(record, [&](CleanupRecord& r) {
    r.barrier = CleanupRecord::Barrier{"r", large};
  }));
  std::optional<CleanupRecord> read = ReadNow(record);
  if (!(read.has_value() && read->barrier.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(large, read->barrier->epoch);
  const std::string before = Text();
  EXPECT_FALSE(UpdateNow(record, [](CleanupRecord& r) {
    r.barrier = CleanupRecord::Barrier{"r", (int64_t{1} << 53) + 1};
  }));
  EXPECT_EQ(before, Text());
}

// Mac :97: a file that does not decode cannot be read (and
// barrierHeld :87-93 is then true; no file is false: the empty record).
TEST_F(CleanupRecordFileTest, AFileThatIsNotTheRecordCannotBeRead) {
  CleanupRecordFile record(dir_);
  for (const char* text :
       {"", "not json", "[]", R"({"barrier":null})", R"({"receipts":"a"})",
        R"({"receipts":[1]})", R"({"receipts":[],"barrier":"r"})",
        R"({"receipts":[],"barrier":{"reference":"r"}})",
        R"({"receipts":[],"barrier":{"reference":"r","epoch":"7"}})",
        R"({"receipts":[],"barrier":{"reference":"r","epoch":1.5}})",
        R"({"receipts":[],"barrier":{"reference":1,"epoch":1}})",
        R"({"receipts":[],"pending":"2"})",
        R"({"receipts":[],"pending":4294967296})"}) {
    SCOPED_TRACE(text);
    SetText(text);
    EXPECT_FALSE(ReadNow(record).has_value());
  }
  ASSERT_EQ(0, mkdir((path_ + "-dir").c_str(), 0700));
  ASSERT_EQ(0, unlink(path_.c_str()));
  ASSERT_EQ(0, rename((path_ + "-dir").c_str(), path_.c_str()));
  EXPECT_FALSE(ReadNow(record).has_value()) << "a directory in its place";
}

// The port and Mac :77-86: an Update of a record that cannot be read
// changes nothing, writes nothing and answers false.
TEST_F(CleanupRecordFileTest, AnUnreadableRecordIsNotOverwritten) {
  SetText("not json");
  CleanupRecordFile record(dir_);
  bool changed = false;
  EXPECT_FALSE(UpdateNow(record, [&](CleanupRecord& r) {
    changed = true;
    r = Full();
  }));
  EXPECT_FALSE(changed);
  EXPECT_EQ("not json", Text());
}

// Updates from two threads are applied one after another: none is
// lost.
TEST_F(CleanupRecordFileTest, UpdatesFromTwoThreadsAreAllKept) {
  CleanupRecordFile record(dir_);
  std::vector<Await<bool>> answers(40);
  auto post = [&](int from) {
    for (int i = from; i < from + 20; ++i) {
      record.Update(
          [i](CleanupRecord& r) { r.receipts.push_back(std::to_string(i)); },
          answers[static_cast<size_t>(i)].Callback());
    }
  };
  std::thread first(post, 0);
  std::thread second(post, 20);
  first.join();
  second.join();
  for (Await<bool>& answer : answers) {
    EXPECT_TRUE(answer.Get());
  }
  std::optional<CleanupRecord> read = ReadNow(record);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  const std::vector<std::string> receipts = read->receipts;
  EXPECT_EQ(40u, receipts.size());
  for (int i = 0; i < 40; ++i) {
    EXPECT_EQ(1,
              std::count(receipts.begin(), receipts.end(), std::to_string(i)));
  }
}

// A write that cannot be made (a directory in the place of the temp
// file) answers false and leaves the old file as it was.
TEST_F(CleanupRecordFileTest, AFailedWriteLeavesTheOldFile) {
  CleanupRecordFile record(dir_);
  ASSERT_TRUE(UpdateNow(record, [](CleanupRecord& r) { r = Full(); }));
  const std::string before = Text();
  ASSERT_EQ(0, mkdir((path_ + ".tmp").c_str(), 0700));
  EXPECT_FALSE(UpdateNow(record, [](CleanupRecord& r) { r.receipts.clear(); }));
  EXPECT_EQ(before, Text());
  std::optional<CleanupRecord> read = ReadNow(record);
  if (!(read.has_value())) {
    FAIL() << "no read";
  }
  EXPECT_EQ(Full(), *read);
}

// Every call answers once, on the record's own thread, never inside it.
TEST_F(CleanupRecordFileTest, EachCallAnswersOnceOffTheCallersThread) {
  CleanupRecordFile record(dir_);
  Await<bool> updated;
  Await<std::optional<CleanupRecord>> read;
  record.Update([](CleanupRecord& r) { r.pending_mode = 1; },
                updated.Callback());
  record.Read(read.Callback());
  EXPECT_TRUE(updated.Get());
  std::optional<CleanupRecord> got = read.Get();
  if (!(got.has_value())) {
    FAIL() << "no got";
  }
  EXPECT_EQ(std::optional<int32_t>(1), got->pending_mode);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_EQ(2u, updated.count() + read.count());
  EXPECT_NE(std::this_thread::get_id(), updated.thread());
}

}  // namespace
}  // namespace phi_client
