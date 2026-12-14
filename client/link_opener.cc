// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/link_opener.h"

#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

struct LinkOpener::State {
  phi_framework::PhiLinuxShellHost* host;
  SpawnFn spawn;
  ReapFn reap;
  int poll_ms;
  int pid = 0;  // The child that runs, 0 for none.
  // The opener is gone: a poll task that comes late does nothing.
  bool alive = true;
};

LinkOpener::LinkOpener(phi_framework::PhiLinuxShellHost* host,
                       SpawnFn spawn,
                       ReapFn reap,
                       int poll_ms)
    : state_(std::make_shared<State>()) {
  state_->host = host;
  state_->spawn = std::move(spawn);
  state_->reap = std::move(reap);
  state_->poll_ms = poll_ms;
}

LinkOpener::~LinkOpener() {
  state_->alive = false;
}

bool LinkOpener::Open(const std::string& url) {
  State& state = *state_;
  if (state.pid > 0 && !state.reap(state.pid)) {
    return false;  // The last one still runs.
  }
  state.pid = 0;
  const int pid = state.spawn(url);
  if (pid <= 0) {
    std::fprintf(stderr, "[PhiClient] could not run xdg-open for a link\n");
    return false;
  }
  state.pid = pid;
  state.host->PostTask(&LinkOpener::Poll, new std::shared_ptr<State>(state_),
                       state.poll_ms);
  return true;
}

// static
void LinkOpener::Poll(void* context) {
  std::unique_ptr<std::shared_ptr<State>> held(
      static_cast<std::shared_ptr<State>*>(context));
  State& state = **held;
  if (!state.alive || state.pid <= 0) {
    return;
  }
  if (state.reap(state.pid)) {
    state.pid = 0;
    return;
  }
  state.host->PostTask(&LinkOpener::Poll, new std::shared_ptr<State>(*held),
                       state.poll_ms);
}

// static
LinkOpener::SpawnFn LinkOpener::XdgOpen() {
  return [](const std::string& url) {
    char* argv[] = {const_cast<char*>("xdg-open"),
                    const_cast<char*>(url.c_str()), nullptr};
    pid_t pid = 0;
    // The URL is one argument, never shell text.
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0) {
      return -1;
    }
    return static_cast<int>(pid);
  };
}

// static
LinkOpener::ReapFn LinkOpener::WaitNoHang() {
  return [](int pid) {
    int status = 0;
    // <sys/wait.h> is the header for WNOHANG; include-cleaner wants glibc's
    // <bits/waitflags.h>, which is not one to include.
    const pid_t done =
        waitpid(pid, &status, WNOHANG);  // NOLINT(misc-include-cleaner)
    if (done == 0) {
      return false;
    }
    // Reaped, or not ours to wait for (ECHILD).
    return true;
  };
}

}  // namespace phi_client
