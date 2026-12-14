// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_HTTP_TEST_SERVER_H_
#define CLIENT_TEST_HTTP_TEST_SERVER_H_

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

extern char** environ;

namespace phi_client {

// Starts client/test/http_test_server.py (a local server on 127.0.0.1 with a
// test CA made by the openssl command line at start) and stops it. Started()
// is false when python3 or openssl is missing: a test then skips, which the
// report counts as not run.
class HttpTestServer {
 public:
  HttpTestServer() = default;
  HttpTestServer(const HttpTestServer&) = delete;
  HttpTestServer& operator=(const HttpTestServer&) = delete;
  ~HttpTestServer() { Stop(); }

  bool Start(const std::string& directory) {
    directory_ = directory;
    std::string script = FindScript();
    if (script.empty()) {
      return false;
    }
    int to_child[2];
    int from_child[2];
    // Close-on-exec, so that no other child holds this one's stdin open: the
    // server ends at end of file there, also when this process has died
    // without Stop(). The dup2 actions clear the flag on 0 and 1.
    if (pipe2(to_child, O_CLOEXEC) != 0 || pipe2(from_child, O_CLOEXEC) != 0) {
      return false;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, to_child[0], 0);
    posix_spawn_file_actions_adddup2(&actions, from_child[1], 1);
    posix_spawn_file_actions_addclose(&actions, to_child[1]);
    posix_spawn_file_actions_addclose(&actions, from_child[0]);
    char python[] = "python3";
    char* argv[] = {python, const_cast<char*>(script.c_str()),
                    const_cast<char*>(directory.c_str()), nullptr};
    int rc = posix_spawnp(&pid_, "python3", &actions, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(to_child[0]);
    close(from_child[1]);
    if (rc != 0) {
      close(to_child[1]);
      close(from_child[0]);
      pid_ = 0;
      return false;
    }
    stdin_fd_ = to_child[1];
    // The first line, within 30 s (the certificates take a moment).
    std::string line;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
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
          break;
        }
        line += c;
      }
    }
    close(from_child[0]);
    if (std::sscanf(line.c_str(), "READY %d %d %d %d", &http_port_, &tls_port_,
                    &wrong_name_port_, &self_signed_port_) != 4) {
      Stop();
      return false;
    }
    return true;
  }

  // The script, found by walking up from the test binary (out/<arch>/...)
  // to the repository root.
  static std::string FindScript() {
    char buffer[4096];
    ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (n <= 0) {
      return "";
    }
    std::string dir(buffer, static_cast<size_t>(n));
    while (!dir.empty() && dir != "/") {
      dir.erase(dir.rfind('/'));
      std::string candidate = dir + "/client/test/http_test_server.py";
      if (access(candidate.c_str(), R_OK) == 0) {
        return candidate;
      }
    }
    return "";
  }

  void Stop() {
    if (stdin_fd_ >= 0) {
      close(stdin_fd_);  // The server exits at end of file.
      stdin_fd_ = -1;
    }
    if (pid_ > 0) {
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

  std::string HttpUrl(const std::string& path) const {
    return "http://127.0.0.1:" + std::to_string(http_port_) + path;
  }
  std::string TlsUrl(const std::string& path) const {
    return "https://127.0.0.1:" + std::to_string(tls_port_) + path;
  }
  std::string WrongNameUrl(const std::string& path) const {
    return "https://127.0.0.1:" + std::to_string(wrong_name_port_) + path;
  }
  std::string SelfSignedUrl(const std::string& path) const {
    return "https://127.0.0.1:" + std::to_string(self_signed_port_) + path;
  }
  std::string ca_file() const { return directory_ + "/ca.pem"; }
  std::string other_ca_file() const { return directory_ + "/other-ca.pem"; }
  int http_port() const { return http_port_; }
  int tls_port() const { return tls_port_; }

 private:
  pid_t pid_ = 0;
  int stdin_fd_ = -1;
  int http_port_ = 0;
  int tls_port_ = 0;
  int wrong_name_port_ = 0;
  int self_signed_port_ = 0;
  std::string directory_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_HTTP_TEST_SERVER_H_
