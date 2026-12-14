// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The browser's own log in a feedback report: which file,
// how much of it, and what stands in for a log that is not there. Real
// temporary directories.

#include "client/feedback_log_snapshot.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#include "client/feedback_job.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr int64_t kNow = 1796212800;
constexpr char kName[] = "phi-2026-12-03--01-02-03-004.log";

class FeedbackLogSnapshotTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_feedback_log_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "job");
    logs_ = (root_ / "PhiLogs").string();
  }
  void TearDown() override {
    std::error_code ignored;
    for (const fs::directory_entry& e : fs::recursive_directory_iterator(
             root_, fs::directory_options::skip_permission_denied, ignored)) {
      fs::permissions(e.path(), fs::perms::owner_all, fs::perm_options::add,
                      ignored);
    }
    fs::remove_all(root_, ignored);
  }

  void Write(const std::string& name, const std::string& bytes) {
    fs::create_directories(logs_);
    std::ofstream(logs_ + "/" + name, std::ios::binary) << bytes;
  }
  void SetTime(const std::string& name, time_t seconds) {
    const struct timespec times[2] = {{seconds, 0}, {seconds, 0}};
    ASSERT_EQ(0, ::utimensat(AT_FDCWD, (logs_ + "/" + name).c_str(), times, 0));
  }
  static std::string Read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }
  std::string Job() const { return (root_ / "job").string(); }
  std::vector<FeedbackLogFile> Capture(
      const std::string& system_logs = std::string(),
      const FeedbackLogHooks& hooks = {}) {
    return CaptureFeedbackLogs(logs_, system_logs, Job(), kNow, hooks);
  }

  fs::path root_;
  std::string logs_;
};

// --- Which file (Mac :983-1009) ---------------------------------------------

TEST_F(FeedbackLogSnapshotTest, NoDirectoryIsMissing) {
  EXPECT_EQ(PhiLogChoice::Kind::kMissing, ChoosePhiLog(logs_).kind);
}

TEST_F(FeedbackLogSnapshotTest, ADirectoryWithoutAFileIsEmpty) {
  fs::create_directories(logs_);
  EXPECT_EQ(PhiLogChoice::Kind::kEmpty, ChoosePhiLog(logs_).kind);
  fs::create_directories(logs_ + "/subdirectory");
  EXPECT_EQ(PhiLogChoice::Kind::kEmpty, ChoosePhiLog(logs_).kind);
}

TEST_F(FeedbackLogSnapshotTest, OneFileIsTheFile) {
  Write(kName, "x");
  const PhiLogChoice choice = ChoosePhiLog(logs_);
  EXPECT_EQ(PhiLogChoice::Kind::kFile, choice.kind);
  EXPECT_EQ(kName, choice.name);
}

TEST_F(FeedbackLogSnapshotTest, TheNewestModificationTimeWinsNotTheName) {
  Write("a.log", "a");
  Write("b.log", "b");
  Write("c.log", "c");
  SetTime("a.log", 3000);
  SetTime("b.log", 1000);
  SetTime("c.log", 2000);
  EXPECT_EQ("a.log", ChoosePhiLog(logs_).name);
}

TEST_F(FeedbackLogSnapshotTest, EqualTimesGoByPathAscending) {
  Write("b.log", "b");
  Write("a.log", "a");
  Write("c.log", "c");
  for (const char* name : {"a.log", "b.log", "c.log"}) {
    SetTime(name, 5000);
  }
  EXPECT_EQ("a.log", ChoosePhiLog(logs_).name);
}

TEST_F(FeedbackLogSnapshotTest, OnlyRegularFilesCount) {
  Write("a.log", "a");
  SetTime("a.log", 1000);
  fs::create_directories(logs_ + "/newer");
  ASSERT_EQ(0, ::symlink("a.log", (logs_ + "/link.log").c_str()));
  EXPECT_EQ("a.log", ChoosePhiLog(logs_).name);
}

TEST_F(FeedbackLogSnapshotTest, ADirectoryThatCannotBeListedIsUnreadable) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root lists any directory";
  }
  fs::create_directories(logs_);
  ASSERT_EQ(0, ::chmod(logs_.c_str(), 0));
  const PhiLogChoice choice = ChoosePhiLog(logs_);
  EXPECT_EQ(PhiLogChoice::Kind::kUnreadable, choice.kind);
  EXPECT_EQ(EACCES, choice.error);
}

// --- How much (Mac :619-646) ------------------------------------------------

TEST_F(FeedbackLogSnapshotTest, ASmallerFileIsTakenWhole) {
  Write(kName, "line one\nline two\n");
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  const FeedbackLogFile& f = files[0];
  EXPECT_EQ(std::string("PhiLogs/") + kName, f.archive_path);
  EXPECT_EQ(std::string("logs/primary/PhiLogs/") + kName, f.relative_path);
  EXPECT_EQ(18, f.original_bytes.value_or(-1));
  EXPECT_EQ(0, f.offset);
  EXPECT_EQ(18, f.collected_bytes);
  EXPECT_FALSE(f.truncated);
  EXPECT_EQ("collected", f.status);
  EXPECT_EQ(kNow, f.captured_at);
  EXPECT_EQ("line one\nline two\n", Read(Job() + "/" + f.relative_path));
}

TEST_F(FeedbackLogSnapshotTest, OnlyTheLastFiveMegabytesOfALargerFile) {
  std::string big(static_cast<size_t>(kFeedbackLogBytes) + 1000, 'a');
  for (size_t i = 0; i < big.size(); ++i) {
    big[i] = static_cast<char>('a' + i % 23);  // The cut is visible.
  }
  Write(kName, big);
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  const FeedbackLogFile& f = files[0];
  EXPECT_EQ(static_cast<int64_t>(big.size()), f.original_bytes.value_or(-1));
  EXPECT_EQ(1000, f.offset);
  EXPECT_EQ(kFeedbackLogBytes, f.collected_bytes);
  EXPECT_TRUE(f.truncated);
  EXPECT_EQ("collected", f.status);
  // Mac does not cut at a line start (:626-632; only the Sentinel logs do).
  EXPECT_EQ(big.substr(1000), Read(Job() + "/" + f.relative_path));
}

TEST_F(FeedbackLogSnapshotTest, AnEmptyFileIsEmpty) {
  Write(kName, "");
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(0, files[0].collected_bytes);
  EXPECT_EQ(0, files[0].original_bytes.value_or(-1));
  EXPECT_FALSE(files[0].truncated);
  EXPECT_EQ("empty", files[0].status);
  EXPECT_EQ("", Read(Job() + "/" + files[0].relative_path));
}

TEST_F(FeedbackLogSnapshotTest, TheNewestFileOfSeveralIsTaken) {
  Write("old.log", "old\n");
  Write("new.log", "new\n");
  SetTime("old.log", 1000);
  SetTime("new.log", 2000);
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ("PhiLogs/new.log", files[0].archive_path);
}

// --- Nothing to take (Mac :919-931, :943-953) -------------------------------

TEST_F(FeedbackLogSnapshotTest, NoDirectoryLeavesMissingTxt) {
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  const FeedbackLogFile& f = files[0];
  EXPECT_EQ("PhiLogs/missing.txt", f.archive_path);
  EXPECT_EQ("logs/primary/PhiLogs/missing.txt", f.relative_path);
  EXPECT_EQ(kFeedbackPhiLogsMissingText, Read(Job() + "/" + f.relative_path));
  EXPECT_EQ(static_cast<int64_t>(sizeof(kFeedbackPhiLogsMissingText) - 1),
            f.collected_bytes);
  EXPECT_FALSE(f.truncated);
  EXPECT_EQ("collected", f.status);
}

TEST_F(FeedbackLogSnapshotTest, NoFileLeavesEmptyTxt) {
  fs::create_directories(logs_);
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ("PhiLogs/empty.txt", files[0].archive_path);
  EXPECT_EQ(kFeedbackPhiLogsEmptyText,
            Read(Job() + "/" + files[0].relative_path));
}

// --- The system logs come first (Mac :774-794) ------------------------------

TEST_F(FeedbackLogSnapshotTest, TheSystemLogsAreTheFirstRecord) {
  Write(kName, "browser\n");
  const std::vector<FeedbackLogFile> files = Capture("system\n");
  ASSERT_EQ(2u, files.size());
  EXPECT_EQ("system_logs.txt", files[0].archive_path);
  EXPECT_EQ("logs/primary/system_logs.txt", files[0].relative_path);
  EXPECT_EQ("system\n", Read(Job() + "/" + files[0].relative_path));
  EXPECT_EQ(7, files[0].original_bytes.value_or(-1));
  EXPECT_EQ("collected", files[0].status);
  EXPECT_EQ(std::string("PhiLogs/") + kName, files[1].archive_path);
}

TEST_F(FeedbackLogSnapshotTest, LargeSystemLogsAreCutToTheLastFiveMegabytes) {
  std::string big(static_cast<size_t>(kFeedbackLogBytes) + 10, 's');
  big.replace(0, 10, "0123456789");
  const std::vector<FeedbackLogFile> files = Capture(big);
  ASSERT_EQ(2u, files.size());
  EXPECT_EQ(10, files[0].offset);
  EXPECT_EQ(kFeedbackLogBytes, files[0].collected_bytes);
  EXPECT_TRUE(files[0].truncated);
  EXPECT_EQ(big.substr(10), Read(Job() + "/" + files[0].relative_path));
}

// --- While it is read, and when it cannot be --------------------------------

TEST_F(FeedbackLogSnapshotTest, AFileThatGrowsWhileItIsReadIsTakenAsItWas) {
  Write(kName, "before\n");
  FeedbackLogHooks hooks;
  hooks.after_open = [&] {
    std::ofstream(logs_ + "/" + kName, std::ios::app) << "after the open\n";
  };
  const std::vector<FeedbackLogFile> files = Capture(std::string(), hooks);
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(7, files[0].original_bytes.value_or(-1));
  EXPECT_EQ(7, files[0].collected_bytes);
  EXPECT_EQ("before\n", Read(Job() + "/" + files[0].relative_path));
}

TEST_F(FeedbackLogSnapshotTest, AFileReplacedByARotationIsTakenAsItWas) {
  Write(kName, "the old file\n");
  FeedbackLogHooks hooks;
  hooks.after_open = [&] {
    ASSERT_TRUE(fs::remove(logs_ + "/" + kName));
    Write(kName, "a new file with the same name, and longer\n");
  };
  const std::vector<FeedbackLogFile> files = Capture(std::string(), hooks);
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ("the old file\n", Read(Job() + "/" + files[0].relative_path));
  EXPECT_EQ("collected", files[0].status);
}

TEST_F(FeedbackLogSnapshotTest, AFileThatShrinksWhileItIsReadKeepsWhatIsThere) {
  Write(kName, "0123456789");
  FeedbackLogHooks hooks;
  hooks.after_open = [&] { fs::resize_file(logs_ + "/" + kName, 4); };
  const std::vector<FeedbackLogFile> files = Capture(std::string(), hooks);
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(10, files[0].original_bytes.value_or(-1));
  EXPECT_EQ(4, files[0].collected_bytes);
  EXPECT_TRUE(files[0].truncated);
  EXPECT_EQ("0123", Read(Job() + "/" + files[0].relative_path));
}

TEST_F(FeedbackLogSnapshotTest, AFileThatCannotBeReadIsARecordWithAState) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root reads any file";
  }
  Write(kName, "secret\n");
  ASSERT_EQ(0, ::chmod((logs_ + "/" + kName).c_str(), 0));
  const std::vector<FeedbackLogFile> files = Capture("system\n");
  ASSERT_EQ(2u, files.size());
  EXPECT_EQ("system_logs.txt", files[0].archive_path);
  EXPECT_EQ(std::string("PhiLogs/") + kName, files[1].archive_path);
  EXPECT_EQ("unavailable_errno_13", files[1].status);
  EXPECT_EQ("", files[1].relative_path);
  EXPECT_FALSE(files[1].original_bytes.has_value());
  EXPECT_FALSE(
      fs::exists(Job() + std::string("/logs/primary/PhiLogs/") + kName));
}

TEST_F(FeedbackLogSnapshotTest, ADirectoryThatCannotBeListedIsARecord) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root lists any directory";
  }
  fs::create_directories(logs_);
  ASSERT_EQ(0, ::chmod(logs_.c_str(), 0));
  const std::vector<FeedbackLogFile> files = Capture();
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ("PhiLogs/", files[0].archive_path);
  EXPECT_EQ("unavailable_errno_13", files[0].status);
  EXPECT_EQ("", files[0].relative_path);
}

TEST_F(FeedbackLogSnapshotTest, ACopyThatCannotBeWrittenIsARecordWithAState) {
  Write(kName, "browser\n");
  // The job's directory is a file: nothing can be written under it.
  const std::string blocked = (root_ / "blocked").string();
  std::ofstream(blocked) << "x";
  const std::vector<FeedbackLogFile> files =
      CaptureFeedbackLogs(logs_, "system\n", blocked, kNow);
  ASSERT_EQ(2u, files.size());
  for (const FeedbackLogFile& f : files) {
    EXPECT_EQ("", f.relative_path) << f.archive_path;
    EXPECT_EQ(0u, f.status.rfind("unavailable_errno_", 0)) << f.status;
  }
}

}  // namespace
}  // namespace phi_client
