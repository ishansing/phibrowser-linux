// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_TEST_PROCESS_H_
#define CLIENT_TEST_TEST_PROCESS_H_

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <string>
#include <vector>

extern char** environ;

namespace phi_client {

// A helper process of a test: started with extra environment variables, its
// first line of output read within a timeout, stopped by closing its stdin
// (and, if it does not end, SIGKILL), and ended by SIGTERM when the test
// process ends without stopping it (an abort skips every destructor). Used
// for dbus-daemon and the fake Secret Service; a test skips when Start() is
// false.
class TestProcess {
 public:
  TestProcess() = default;
  TestProcess(const TestProcess&) = delete;
  TestProcess& operator=(const TestProcess&) = delete;
  ~TestProcess() { Stop(); }

  // `argv` is searched on PATH. `env` entries are "NAME=value". The first
  // line the process prints is put in *first_line.
  //
  // The helper ends when the test process ends, however it ends (return,
  // abort(), SIGKILL from outside): it is started with the parent-death
  // signal SIGTERM. That signal follows the thread that calls Start(), so
  // call it on the test's main thread. The helper keeps the test's stderr,
  // so that its diagnostics stay in a failed test's log; the parent-death
  // signal is what keeps a helper from holding that stderr after the test.
  bool Start(const std::vector<std::string>& argv,
             const std::vector<std::string>& env,
             std::string* first_line,
             int timeout_s = 20) {
    // Everything the child needs is made before the fork: between fork and
    // exec it may only make async-signal-safe calls.
    const std::string program = FindProgram(argv[0]);
    if (program.empty()) {
      return false;
    }
    std::vector<char*> args;
    args.reserve(argv.size() + 1);
    for (const std::string& a : argv) {
      args.push_back(const_cast<char*>(a.c_str()));
    }
    args.push_back(nullptr);
    std::vector<char*> environment;
    // The inherited environment, minus the names `env` sets: getenv returns
    // the first entry, so an appended duplicate would lose.
    for (char** e = environ; *e; ++e) {
      bool overridden = false;
      for (const std::string& mine : env) {
        const std::string name = mine.substr(0, mine.find('=') + 1);
        overridden =
            overridden || std::string(*e).compare(0, name.size(), name) == 0;
      }
      if (!overridden) {
        environment.push_back(*e);
      }
    }
    for (const std::string& e : env) {
      environment.push_back(const_cast<char*>(e.c_str()));
    }
    environment.push_back(nullptr);
    // Close-on-exec, so that a later helper does not hold this one's stdin
    // open; dup2 onto 0 and 1 clears the flag there.
    int to_child[2];
    int from_child[2];
    if (pipe2(to_child, O_CLOEXEC) != 0) {
      return false;
    }
    if (pipe2(from_child, O_CLOEXEC) != 0) {
      close(to_child[0]);
      close(to_child[1]);
      return false;
    }
    const pid_t parent = getpid();
    pid_ = fork();
    if (pid_ == 0) {
      sigset_t term;
      sigemptyset(&term);
      sigaddset(&term, SIGTERM);
      sigprocmask(SIG_UNBLOCK, &term, nullptr);
      struct sigaction by_default = {};
      by_default.sa_handler = SIG_DFL;
      sigaction(SIGTERM, &by_default, nullptr);
      // The parent may have died before the prctl: then no signal comes.
      if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parent ||
          !MoveTo(to_child[0], 0) || !MoveTo(from_child[1], 1)) {
        _exit(127);
      }
      execve(program.c_str(), args.data(), environment.data());
      _exit(127);
    }
    close(to_child[0]);
    close(from_child[1]);
    if (pid_ < 0) {
      close(to_child[1]);
      close(from_child[0]);
      pid_ = 0;
      return false;
    }
    stdin_fd_ = to_child[1];
    std::string line;
    auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
    bool got_line = false;
    while (std::chrono::steady_clock::now() < deadline) {
      fd_set fds;
      FD_ZERO(&fds);
      FD_SET(from_child[0], &fds);
      timeval tv{0, 200000};
      if (select(from_child[0] + 1, &fds, nullptr, nullptr, &tv) > 0) {
        char c;
        if (read(from_child[0], &c, 1) != 1) {
          break;
        }
        if (c == '\n') {
          got_line = true;
          break;
        }
        line += c;
      }
    }
    close(from_child[0]);
    if (!got_line) {
      Stop();
      return false;
    }
    *first_line = line;
    return true;
  }

  void Stop() {
    if (stdin_fd_ >= 0) {
      close(stdin_fd_);
      stdin_fd_ = -1;
    }
    if (pid_ > 0) {
      kill(pid_, SIGTERM);
      for (int i = 0; i < 50; ++i) {
        int status;
        if (waitpid(pid_, &status, WNOHANG) == pid_) {
          pid_ = 0;
          return;
        }
        usleep(100 * 1000);
      }
      kill(pid_, SIGKILL);
      waitpid(pid_, nullptr, 0);
      pid_ = 0;
    }
  }

  // The running helper's pid; 0 when none runs.
  pid_t pid() const { return pid_; }

  // The directory of this test binary's repository: where client/test/ is.
  static std::string FindRepoFile(const std::string& relative) {
    char buffer[4096];
    ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (n <= 0) {
      return "";
    }
    std::string dir(buffer, static_cast<size_t>(n));
    while (!dir.empty() && dir != "/") {
      dir.erase(dir.rfind('/'));
      std::string candidate = dir;
      candidate += "/";
      candidate += relative;
      if (access(candidate.c_str(), R_OK) == 0) {
        return candidate;
      }
    }
    return "";
  }

 private:
  // `name` as execvp would find it: itself when it holds a '/', else the
  // first executable file (not a directory) of that name on PATH, or on
  // glibc's default "/bin:/usr/bin" when PATH is unset; "" when there is
  // none. Unlike execvp, a file without a "#!" line is not run by /bin/sh.
  static std::string FindProgram(const std::string& name) {
    if (name.find('/') != std::string::npos) {
      return IsProgram(name) ? name : "";
    }
    const char* path = getenv("PATH");
    std::string dirs = path ? path : "/bin:/usr/bin";
    size_t begin = 0;
    while (begin <= dirs.size()) {
      size_t end = dirs.find(':', begin);
      if (end == std::string::npos) {
        end = dirs.size();
      }
      std::string candidate = dirs.substr(begin, end - begin);
      if (candidate.empty()) {
        candidate = ".";
      }
      candidate += "/";
      candidate += name;
      if (IsProgram(candidate)) {
        return candidate;
      }
      begin = end + 1;
    }
    return "";
  }

  static bool IsProgram(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
           access(path.c_str(), X_OK) == 0;
  }

  // Makes `fd` the descriptor `target` and keeps it across exec. dup2 onto
  // itself would keep the close-on-exec flag. Async-signal-safe.
  static bool MoveTo(int fd, int target) {
    if (fd == target) {
      return fcntl(fd, F_SETFD, 0) == 0;
    }
    return dup2(fd, target) == target;
  }

  pid_t pid_ = 0;
  int stdin_fd_ = -1;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_TEST_PROCESS_H_
