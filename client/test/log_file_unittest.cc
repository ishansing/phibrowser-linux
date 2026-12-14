// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/log_file.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// "[2026-12-03 14:05:01.123 +0800] ".
const char kPrefix[] =
    R"(\[\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} [+-]\d{4}\] )";

// A log file in a temporary directory, writing to a descriptor that stands in
// for the standard error; the "terminal" is a pipe the test reads.
class LogFileTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-log-file-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    dir_ = root_ + "/Phi/PhiLogs";
    int fds[2];
    ASSERT_EQ(0, pipe2(fds, O_CLOEXEC));
    terminal_ = fds[0];
    target_ = fds[1];
  }
  void TearDown() override {
    log_.reset();
    if (target_ >= 0) {
      close(target_);
    }
    if (terminal_ >= 0) {
      close(terminal_);
    }
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  void Write(const std::string& text) const {
    ASSERT_EQ(static_cast<ssize_t>(text.size()),
              write(target_, text.data(), text.size()));
  }

  // Everything the terminal got, once the log file has stopped and the
  // descriptor is closed.
  std::string StopAndReadTerminal() {
    log_->Stop();
    close(target_);
    target_ = -1;
    return ReadTerminal();
  }

  // The terminal's bytes until every writer has closed it.
  std::string ReadTerminal() const {
    std::string text;
    char buffer[4096];
    ssize_t got = 0;
    while ((got = read(terminal_, buffer, sizeof(buffer))) > 0) {
      text.append(buffer, static_cast<size_t>(got));
    }
    return text;
  }

  // Waits (at most 10 s) until a file of the directory holds |text|: the
  // reader has taken it in, in a read of its own.
  void WaitInFiles(const std::string& text) const {
    for (int i = 0; i < 1000; ++i) {
      for (const std::string& name : Files()) {
        if (Read(dir_ + "/" + name).find(text) != std::string::npos) {
          return;
        }
      }
      usleep(10000);
    }
    ADD_FAILURE() << "never in a file: " << text;
  }

  std::vector<std::string> Files() const {
    std::vector<std::string> names;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, error)) {
      names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
  }

  static std::string Read(const std::string& path) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }

  static std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> lines;
    std::stringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
      lines.push_back(line);
    }
    return lines;
  }

  std::string root_;
  std::string dir_;
  int terminal_ = -1;
  int target_ = -1;
  std::unique_ptr<LogFile> log_;
};

TEST_F(LogFileTest, LinesGoToTheFileWithTheirTimeAndToTheTerminalAsWritten) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  Write("[PhiClient] one\n");
  Write("[1203/140501.123:ERROR:x.cc(1)] two\n");

  EXPECT_EQ("[PhiClient] one\n[1203/140501.123:ERROR:x.cc(1)] two\n",
            StopAndReadTerminal());
  ASSERT_EQ(1u, Files().size());
  EXPECT_EQ(dir_ + "/" + Files()[0], log_->path());
  const std::vector<std::string> lines = Lines(Read(log_->path()));
  ASSERT_EQ(2u, lines.size());
  EXPECT_TRUE(std::regex_match(
      lines[0], std::regex(std::string(kPrefix) + R"(\[PhiClient\] one)")))
      << lines[0];
  EXPECT_TRUE(std::regex_match(
      lines[1], std::regex(std::string(kPrefix) +
                           R"(\[1203/140501\.123:ERROR:x\.cc\(1\)\] two)")))
      << lines[1];
}

TEST_F(LogFileTest, APartialLineGetsOneTimeAndIsKeptAtTheStop) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  Write("par");
  WaitInFiles("par");  // The rest comes in a read of its own.
  Write("tial\nnext\nend");

  EXPECT_EQ("partial\nnext\nend", StopAndReadTerminal());
  const std::vector<std::string> lines = Lines(Read(log_->path()));
  ASSERT_EQ(3u, lines.size());
  EXPECT_TRUE(
      std::regex_match(lines[0], std::regex(std::string(kPrefix) + "partial")))
      << lines[0];
  EXPECT_TRUE(
      std::regex_match(lines[1], std::regex(std::string(kPrefix) + "next")))
      << lines[1];
  EXPECT_TRUE(
      std::regex_match(lines[2], std::regex(std::string(kPrefix) + "end")))
      << lines[2];
}

TEST_F(LogFileTest, ALineLongerThanAnAtomicPipeWriteIsOneLine) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  // Written while the reader reads: more than PIPE_BUF (4096) and more than
  // one read of the reader.
  const std::string text(size_t{200} * 1024, 'x');
  std::thread writer([&] { Write(text + "\n"); });
  // The terminal pipe holds 64 KiB; it is read while the line goes through.
  std::string terminal;
  std::thread reader([&] {
    char buffer[4096];
    ssize_t got = 0;
    while ((got = read(terminal_, buffer, sizeof(buffer))) > 0) {
      terminal.append(buffer, static_cast<size_t>(got));
    }
  });
  writer.join();
  log_->Stop();
  close(target_);
  target_ = -1;
  reader.join();

  EXPECT_EQ(text + "\n", terminal);
  const std::vector<std::string> lines = Lines(Read(log_->path()));
  ASSERT_EQ(1u, lines.size());
  // "[2026-12-03 14:05:01.123 +0800] " is 32 characters.
  ASSERT_EQ(32 + text.size(), lines[0].size());
  EXPECT_TRUE(std::regex_match(lines[0].substr(0, 32), std::regex(kPrefix)))
      << lines[0].substr(0, 32);
  EXPECT_EQ(text, lines[0].substr(32));
}

TEST_F(LogFileTest, AFileIsClosedAtTheLimitAndTheNextBegun) {
  LogFileOptions options;
  options.max_file_bytes = 100;
  log_ = LogFile::Start(target_, dir_, options);
  ASSERT_NE(nullptr, log_);
  // Each line is 72 bytes in the file (32 of them the time): the second
  // takes a file over 100.
  for (int i = 0; i < 6; ++i) {
    Write("line " + std::to_string(i) + std::string(33, '.') + "\n");
    WaitInFiles("line " + std::to_string(i) + ".");
  }
  StopAndReadTerminal();

  // Three full files and the fourth begun (empty, the current one).
  const std::vector<std::string> files = Files();
  ASSERT_EQ(4u, files.size());
  EXPECT_EQ(dir_ + "/" + files.back(), log_->path());
  EXPECT_EQ("", Read(log_->path()));
  for (size_t f = 0; f + 1 < files.size(); ++f) {
    const std::vector<std::string> lines = Lines(Read(dir_ + "/" + files[f]));
    ASSERT_EQ(2u, lines.size()) << files[f];
    EXPECT_NE(std::string::npos,
              lines[0].find("line " + std::to_string(2 * f) + "."));
    EXPECT_NE(std::string::npos,
              lines[1].find("line " + std::to_string(2 * f + 1) + "."));
  }
}

TEST_F(LogFileTest, SevenFilesAreKeptAndTheOldestRemoved) {
  LogFileOptions options;
  options.max_file_bytes = 10;  // Every line begins the next file.
  log_ = LogFile::Start(target_, dir_, options);
  ASSERT_NE(nullptr, log_);
  for (int i = 0; i < 9; ++i) {
    Write("line " + std::to_string(i) + "\n");
    WaitInFiles("line " + std::to_string(i) + "\n");
  }
  StopAndReadTerminal();

  // Nine lines filled nine files and began a tenth (empty, the current one):
  // the seven newest are kept, so lines 0 to 2 are gone.
  const std::vector<std::string> files = Files();
  ASSERT_EQ(7u, files.size());
  EXPECT_EQ(dir_ + "/" + files.back(), log_->path());
  EXPECT_EQ("", Read(log_->path()));
  for (size_t f = 0; f + 1 < files.size(); ++f) {
    EXPECT_NE(std::string::npos,
              Read(dir_ + "/" + files[f]).find("line " + std::to_string(f + 3)))
        << files[f];
  }
}

TEST_F(LogFileTest, AStartContinuesTheNewestFileUnderTheLimit) {
  ASSERT_EQ(0, std::filesystem::create_directories(dir_) ? 0 : 1);
  const std::string older = dir_ + "/phi-2026-12-01--10-00-00-000.log";
  const std::string newest = dir_ + "/phi-2026-12-02--10-00-00-000.log";
  std::ofstream(older) << "older\n";
  std::ofstream(newest) << "earlier run\n";

  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  Write("this run\n");
  StopAndReadTerminal();

  EXPECT_EQ(newest, log_->path());
  EXPECT_EQ(2u, Files().size());
  const std::vector<std::string> lines = Lines(Read(newest));
  ASSERT_EQ(2u, lines.size());
  EXPECT_EQ("earlier run", lines[0]);
  EXPECT_TRUE(
      std::regex_match(lines[1], std::regex(std::string(kPrefix) + "this run")))
      << lines[1];
}

TEST_F(LogFileTest, AStartBeginsANewFileWhenTheNewestIsFull) {
  ASSERT_TRUE(std::filesystem::create_directories(dir_));
  const std::string full = dir_ + "/phi-2026-12-02--10-00-00-000.log";
  std::ofstream(full) << std::string(100, 'f');
  LogFileOptions options;
  options.max_file_bytes = 100;

  log_ = LogFile::Start(target_, dir_, options);
  ASSERT_NE(nullptr, log_);
  Write("this run\n");
  StopAndReadTerminal();

  const std::vector<std::string> files = Files();
  ASSERT_EQ(2u, files.size());
  EXPECT_EQ(dir_ + "/" + files.back(), log_->path());
  EXPECT_GT(files.back(), "phi-2026-12-02--10-00-00-000.log");
  EXPECT_EQ(std::string(100, 'f'), Read(full));
  EXPECT_NE(std::string::npos, Read(log_->path()).find("this run"));
}

// A clock that went back (or a file of a machine whose clock was ahead):
// the new file still sorts after the newest one, so it is the one a start
// continues and the one the feedback report takes.
TEST_F(LogFileTest, ANewFileSortsAfterANewestNameFromTheFuture) {
  ASSERT_TRUE(std::filesystem::create_directories(dir_));
  const std::string future = dir_ + "/phi-2099-01-01--00-00-00-000.log";
  std::ofstream(future) << std::string(100, 'f');
  LogFileOptions options;
  options.max_file_bytes = 100;

  log_ = LogFile::Start(target_, dir_, options);
  ASSERT_NE(nullptr, log_);
  StopAndReadTerminal();

  EXPECT_EQ(dir_ + "/phi-2099-01-01--00-00-00-001.log", log_->path());
}

TEST_F(LogFileTest, TheDirectoryIs0700AndTheFile0600) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  StopAndReadTerminal();

  struct stat st = {};
  ASSERT_EQ(0, stat(dir_.c_str(), &st));
  EXPECT_EQ(0700u, st.st_mode & 0777);
  ASSERT_EQ(0, stat(log_->path().c_str(), &st));
  EXPECT_EQ(0600u, st.st_mode & 0777);
}

TEST_F(LogFileTest, AnUnusableDirectoryLeavesTheDescriptorAsItWas) {
  // A regular file where a directory is needed.
  std::ofstream(root_ + "/Phi") << "not a directory";

  log_ = LogFile::Start(target_, dir_);
  EXPECT_EQ(nullptr, log_);
  Write("after\n");
  close(target_);
  target_ = -1;
  const std::string terminal = ReadTerminal();
  EXPECT_EQ(
      "[PhiClient] log file: cannot use " + dir_ + ": Not a directory\nafter\n",
      terminal);
}

TEST_F(LogFileTest, AStoppedTerminalBlocksNoWriterAndTheFileGetsTheLines) {
  LogFileOptions options;
  options.terminal_queue_bytes = size_t{64} * 1024;
  log_ = LogFile::Start(target_, dir_, options);
  ASSERT_NE(nullptr, log_);
  // Nobody reads the terminal: its pipe (64 KiB) and the queue fill up. A
  // writer that waited for it would never finish these 4 MiB.
  const std::string line = std::string(1023, 'b') + "\n";
  std::atomic<bool> written{false};
  std::thread writer([&] {
    for (int i = 0; i < 4096; ++i) {
      Write(line);
    }
    Write("last\n");
    written = true;
  });
  for (int i = 0; i < 1000 && !written; ++i) {
    usleep(10000);
  }
  EXPECT_TRUE(written) << "the writer waited for the terminal";
  // Let the terminal go, so that the writer (if it hangs) and Stop can end.
  std::thread drain([&] {
    char buffer[4096];
    while (read(terminal_, buffer, sizeof(buffer)) > 0) {
    }
  });
  writer.join();
  log_->Stop();
  close(target_);
  target_ = -1;
  drain.join();

  const std::string file = Read(log_->path());
  ASSERT_GE(file.size(), 5u);
  EXPECT_EQ("last\n", file.substr(file.size() - 5));
}

TEST_F(LogFileTest, AClosedTerminalBlocksNoWriterAndTheFileGetsTheLines) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  close(terminal_);
  terminal_ = -1;
  for (int i = 0; i < 100; ++i) {
    Write("line " + std::to_string(i) + "\n");
  }
  log_->Stop();

  const std::vector<std::string> lines = Lines(Read(log_->path()));
  ASSERT_EQ(100u, lines.size());
  EXPECT_NE(std::string::npos, lines[99].find("line 99"));
}

TEST_F(LogFileTest, TheStopWritesEverythingWrittenBeforeIt) {
  log_ = LogFile::Start(target_, dir_);
  ASSERT_NE(nullptr, log_);
  std::string expected;
  for (int i = 0; i < 2000; ++i) {
    const std::string line = "line " + std::to_string(i) + "\n";
    expected += line;
    Write(line);
  }
  // At once: most of it is still in the pipe or the queue.
  const std::string terminal = StopAndReadTerminal();

  EXPECT_EQ(expected, terminal);
  const std::vector<std::string> lines = Lines(Read(log_->path()));
  ASSERT_EQ(2000u, lines.size());
  EXPECT_NE(std::string::npos, lines[1999].find("line 1999"));
  // After the stop the descriptor reaches the terminal directly again.
}

TEST(LogFileFormat, TheLinePrefixIsTheLocalTimeWithItsOffset) {
  const char* old = std::getenv("TZ");
  const std::string saved = old ? old : "";
  setenv("TZ", "CST-8", 1);  // UTC+8, no summer time.
  tzset();
  // 2026-12-03 06:05:01.123 UTC.
  const std::string prefix = LogLinePrefix({1796277901, 123456789});
  if (old) {
    setenv("TZ", saved.c_str(), 1);
  } else {
    unsetenv("TZ");
  }
  tzset();
  EXPECT_EQ("[2026-12-03 14:05:01.123 +0800] ", prefix);
}

TEST(LogFileFormat, TheFileNameIsTheUtcTimeAndSortsByAge) {
  EXPECT_EQ("phi-2026-12-03--06-05-01-123.log",
            LogFileName({1796277901, 123456789}));
  EXPECT_LT(LogFileName({1796277901, 123456789}),
            LogFileName({1796277901, 124000000}));
  EXPECT_LT(LogFileName({1796277901, 999000000}), LogFileName({1796277902, 0}));
}

}  // namespace
}  // namespace phi_client
