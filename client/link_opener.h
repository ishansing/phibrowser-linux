// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LINK_OPENER_H_
#define CLIENT_LINK_OPENER_H_

#include <functional>
#include <memory>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// Opens a link in the system's browser (xdg-open) for the onboarding page,
// which has no window of ours to show it in (Windows OnboardingOpenLink).
//
// One child at a time: a request while the last one still runs is ignored, so
// the page cannot start a crowd of programs. The child is reaped without a
// handler for SIGCHLD (Chromium owns the signals of this process, and a
// handler of ours would take its children's too) and without blocking: a
// task of the shell interface asks for the child's end with a non-blocking
// wait until it has ended. UI thread only.
class LinkOpener {
 public:
  // Starts the program for `url`; its process id, or -1.
  using SpawnFn = std::function<int(const std::string& url)>;
  // True once `pid` has ended and is reaped (or is not ours to wait for any
  // more); false while it runs. Never blocks.
  using ReapFn = std::function<bool(int pid)>;

  LinkOpener(phi_framework::PhiLinuxShellHost* host,
             SpawnFn spawn,
             ReapFn reap,
             int poll_ms = 500);
  ~LinkOpener();
  LinkOpener(const LinkOpener&) = delete;
  LinkOpener& operator=(const LinkOpener&) = delete;

  // False when the request was ignored (one is running) or could not start.
  bool Open(const std::string& url);

  // The real thing: posix_spawnp("xdg-open", url) and waitpid(WNOHANG).
  static SpawnFn XdgOpen();
  static ReapFn WaitNoHang();

 private:
  struct State;
  static void Poll(void* context);

  std::shared_ptr<State> state_;
};

}  // namespace phi_client

#endif  // CLIENT_LINK_OPENER_H_
