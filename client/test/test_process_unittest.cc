// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/test/test_process.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "client/test/http_test_server.h"
#include "client/test/test_process_owner.h"
#include "gtest/gtest.h"

extern char** environ;

namespace phi_client {
namespace {

// The middle process: this test binary run again with this one test, the
// way it should die in kChildMode and the descriptor for the helper's pid in
// kChildPidFd. In a normal run neither is set and the test skips.
constexpr char kChildMode[] = "PHI_TEST_PROCESS_CHILD";
constexpr char kChildPidFd[] = "PHI_TEST_PROCESS_PID_FD";
constexpr char kChildTest[] = "TestProcessChild.StartsAHelperThenDies";
// kOwnedHelperVariable is set when the middle is to own a helper class
// instead (kHttp, which serves from the directory in kChildDirectory, or a
// kind added with AddOwnedHelper) and to start a second child that holds
// what the helper left inheritable.
constexpr char kChildDirectory[] = "PHI_TEST_PROCESS_CHILD_DIRECTORY";
constexpr char kHttp[] = "http";

// The helper classes added with AddOwnedHelper, by kind.
std::map<std::string, OwnedHelperStart>& OwnedHelpers() {
  static std::map<std::string, OwnedHelperStart> helpers;
  return helpers;
}

// The helper a bus test starts, else one that also ignores its stdin.
std::vector<std::string> HelperArgv() {
  for (const char* dir : {"/usr/bin/", "/bin/"}) {
    if (access((std::string(dir) + "dbus-daemon").c_str(), X_OK) == 0) {
      return {"dbus-daemon", "--session", "--nofork", "--print-address=1"};
    }
  }
  return {"sh", "-c", "echo ready; exec sleep 600"};
}

// Whether `pid` has ended: no such process, or a zombie its new parent has
// not reaped yet.
bool Ended(pid_t pid) {
  std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
  std::string text;
  if (!stat || !std::getline(stat, text)) {
    return true;
  }
  const size_t paren = text.rfind(')');
  return paren == std::string::npos || paren + 2 >= text.size() ||
         text[paren + 2] == 'Z';
}

// Polls Ended(pid). The bound (5 s) is this test's only proof that the
// helper went; it is no limit on the helper.
bool EndsWithin5s(pid_t pid) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (std::chrono::steady_clock::now() < deadline) {
    if (Ended(pid)) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return Ended(pid);
}

// Starts the middle process in `mode` with `extra_env` added; returns its
// pid and puts the helper's pid in *helper and the second child's, if the
// middle started one, in *holder (0 if none came within 20 s).
pid_t StartMiddle(const char* mode,
                  pid_t* helper,
                  pid_t* holder = nullptr,
                  const std::vector<std::string>& extra_env = {}) {
  *helper = 0;
  int fds[2];
  if (pipe(fds) != 0) {
    return 0;
  }
  const std::string exe = "/proc/self/exe";
  const std::string filter = std::string("--gtest_filter=") + kChildTest;
  std::vector<std::string> env_strings;
  // Not the parent's gtest settings: under a shard the middle would run only
  // its share of the filter, which may leave out the one test it is to run.
  for (char** e = environ; *e; ++e) {
    if (std::string_view(*e).substr(0, 6) != "GTEST_") {
      env_strings.emplace_back(*e);
    }
  }
  env_strings.push_back(std::string(kChildMode) + "=" + mode);
  env_strings.push_back(std::string(kChildPidFd) + "=" +
                        std::to_string(fds[1]));
  env_strings.insert(env_strings.end(), extra_env.begin(), extra_env.end());
  std::vector<char*> envp;
  envp.reserve(env_strings.size() + 1);
  for (std::string& e : env_strings) {
    envp.push_back(e.data());
  }
  envp.push_back(nullptr);
  std::string arg0 = exe;
  std::string arg1 = filter;
  char* argv[] = {arg0.data(), arg1.data(), nullptr};
  // The middle's own gtest lines and abort message are not this test's: they
  // go to /dev/null. It starts in "/": an earlier test may leave this process
  // in a removed directory, and gtest aborts where it cannot read its own.
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addchdir_np(&actions, "/");
  posix_spawn_file_actions_addclose(&actions, fds[0]);
  posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  pid_t middle = 0;
  const int rc =
      posix_spawn(&middle, exe.c_str(), &actions, nullptr, argv, envp.data());
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    return 0;
  }
  std::string line;
  pollfd poll_fd{fds[0], POLLIN, 0};
  while (poll(&poll_fd, 1, 20000) > 0) {
    char c;
    if (read(fds[0], &c, 1) != 1 || c == '\n') {
      break;
    }
    line += c;
  }
  close(fds[0]);
  char* rest = nullptr;
  *helper = static_cast<pid_t>(std::strtol(line.c_str(), &rest, 10));
  if (holder) {
    *holder = static_cast<pid_t>(std::strtol(rest, nullptr, 10));
  }
  return middle;
}

// Ends a helper a red run left behind, by the pid it printed.
void EndLeftover(pid_t helper) {
  if (helper > 0 && !Ended(helper)) {
    kill(helper, SIGKILL);
  }
}

// In the middle process: starts the helper class `kind` names, then a second
// child that stays. Returns "<helper pid> <second pid>". The second child
// ignores the parent-death signal, so it outlives the middle as a leftover
// process would. Both objects are leaked: no destructor may stop them.
std::string StartOwnedHelperAndHolder(const std::string& kind) {
  if (kind == kHttp) {
    const char* directory = getenv(kChildDirectory);
    auto* owner = new HttpTestServer();
    if (!directory || !owner->Start(directory)) {
      // The class does not say why it did not start.
      const bool available = system(
                                 "command -v python3 >/dev/null && "
                                 "command -v openssl >/dev/null") == 0;
      _exit(available ? 3 : kOwnedHelperUnavailable);
    }
  } else {
    const auto added = OwnedHelpers().find(kind);
    const int code = added == OwnedHelpers().end() ? 3 : added->second();
    if (code != 0) {
      _exit(code);
    }
  }
  // The helper is this thread's only child so far. The classes keep its pid
  // to themselves.
  std::ifstream children("/proc/thread-self/children");
  pid_t helper = 0;
  children >> helper;
  auto* holder = new TestProcess();
  std::string line;
  if (helper <= 0 ||
      !holder->Start({"sh", "-c", "trap '' TERM; echo ready; exec sleep 600"},
                     {}, &line)) {
    _exit(3);
  }
  return std::to_string(helper) + " " + std::to_string(holder->pid());
}

TEST(TestProcessChild, StartsAHelperThenDies) {
  const char* mode = getenv(kChildMode);
  const char* fd_text = getenv(kChildPidFd);
  if (!mode || !fd_text) {
    GTEST_SKIP() << "only run by the TestProcessTest cases";
  }
  const int fd = std::atoi(fd_text);
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  rlimit no_core{0, 0};
  setrlimit(RLIMIT_CORE, &no_core);
  std::string pids;
  if (const char* kind = getenv(kOwnedHelperVariable)) {
    pids = StartOwnedHelperAndHolder(kind);
  } else {
    // Leaked on purpose: no destructor may stop the helper.
    auto* helper = new TestProcess();
    std::string line;
    if (!helper->Start(HelperArgv(), {}, &line)) {
      _exit(3);
    }
    pids = std::to_string(helper->pid());
  }
  const std::string pid = pids + "\n";
  if (write(fd, pid.data(), pid.size()) != static_cast<ssize_t>(pid.size())) {
    _exit(4);
  }
  close(fd);
  if (std::strcmp(mode, "abort") == 0) {
    abort();
  }
  for (;;) {
    pause();  // Until the test sends SIGKILL.
  }
}

// Ends the middle process (by the pid StartMiddle gave) when it printed no
// helper, and says how it had ended.
std::string EndMiddle(pid_t middle) {
  kill(middle, SIGKILL);
  int status = 0;
  if (waitpid(middle, &status, 0) != middle) {
    return "not reaped";
  }
  if (WIFEXITED(status)) {
    return "exit " + std::to_string(WEXITSTATUS(status));
  }
  return "signal " + std::to_string(WTERMSIG(status));
}

TEST(TestProcessTest, AHelperEndsWhenItsTestProcessAborts) {
  pid_t helper = 0;
  const pid_t middle = StartMiddle("abort", &helper);
  ASSERT_GT(middle, 0);
  ASSERT_GT(helper, 0) << "the middle process started no helper: "
                       << EndMiddle(middle);
  int status = 0;
  ASSERT_EQ(middle, waitpid(middle, &status, 0));
  EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  EXPECT_TRUE(EndsWithin5s(helper)) << "helper " << helper << " outlived it";
  EndLeftover(helper);
}

TEST(TestProcessTest, AHelperEndsWhenItsTestProcessIsKilled) {
  pid_t helper = 0;
  const pid_t middle = StartMiddle("hold", &helper);
  ASSERT_GT(middle, 0);
  ASSERT_GT(helper, 0) << "the middle process started no helper: "
                       << EndMiddle(middle);
  ASSERT_EQ(0, kill(middle, SIGKILL));
  int status = 0;
  ASSERT_EQ(middle, waitpid(middle, &status, 0));
  EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
  EXPECT_TRUE(EndsWithin5s(helper)) << "helper " << helper << " outlived it";
  EndLeftover(helper);
}

}  // namespace

bool AddOwnedHelper(const std::string& kind, OwnedHelperStart start) {
  OwnedHelpers()[kind] = start;
  return true;
}

// The owner of a helper class dies with no code running (abort) while a
// later child of it still runs. The helper ends at end of file on its stdin,
// so the later child must have no copy of the pipe.
void ExpectTheHelperToEndWithoutItsOwner(
    const std::vector<std::string>& extra_env) {
  pid_t helper = 0;
  pid_t holder = 0;
  const pid_t middle = StartMiddle("abort", &helper, &holder, extra_env);
  ASSERT_GT(middle, 0);
  if (helper <= 0 || holder <= 0) {
    const std::string how = EndMiddle(middle);
    if (how == "exit " + std::to_string(kOwnedHelperUnavailable)) {
      GTEST_SKIP() << "the helper cannot run here (python3 or openssl)";
    }
    FAIL() << "the middle process started no helper: " << how;
  }
  int status = 0;
  EXPECT_EQ(middle, waitpid(middle, &status, 0));
  EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  EXPECT_TRUE(EndsWithin5s(helper)) << "helper " << helper << " outlived it";
  EXPECT_FALSE(Ended(holder)) << "the later child had to outlive the owner";
  EndLeftover(holder);
  EndLeftover(helper);
}

namespace {

TEST(TestProcessTest, TheHttpTestServerEndsWithItsOwnerWhileALaterChildRuns) {
  char directory[] = "/tmp/phi-test-process-http-XXXXXX";
  ASSERT_NE(nullptr, mkdtemp(directory));
  ExpectTheHelperToEndWithoutItsOwner(
      {std::string(kOwnedHelperVariable) + "=" + kHttp,
       std::string(kChildDirectory) + "=" + directory});
  std::error_code ignored;
  std::filesystem::remove_all(directory, ignored);
}

TEST(TestProcessTest, StopEndsTheHelper) {
  TestProcess helper;
  std::string line;
  ASSERT_TRUE(helper.Start(HelperArgv(), {}, &line));
  EXPECT_FALSE(line.empty());
  const pid_t pid = helper.pid();
  ASSERT_GT(pid, 0);
  helper.Stop();
  EXPECT_EQ(0, helper.pid());
  // Stop() reaped it: the pid is gone, not a zombie.
  EXPECT_EQ(-1, kill(pid, 0));
  EXPECT_EQ(ESRCH, errno);
}

TEST(TestProcessTest, AProgramThatIsNotThereDoesNotStart) {
  TestProcess helper;
  std::string line;
  EXPECT_FALSE(helper.Start({"phi-no-such-program-kt33"}, {}, &line, 2));
  EXPECT_EQ(0, helper.pid());
}

TEST(TestProcessTest, TheEnvironmentReachesTheHelper) {
  TestProcess helper;
  std::string line;
  ASSERT_TRUE(helper.Start({"sh", "-c", "echo \"$PHI_TEST_PROCESS_VALUE\""},
                           {"PHI_TEST_PROCESS_VALUE=seen"}, &line));
  EXPECT_EQ("seen", line);
}

}  // namespace
}  // namespace phi_client
