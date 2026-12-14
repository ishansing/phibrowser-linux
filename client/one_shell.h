// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ONE_SHELL_H_
#define CLIENT_ONE_SHELL_H_

#include <cstdint>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// One shell window of a kind for the whole application (the settings and
// About windows): opened or raised, closed, its page ready,
// the keyboard in the page. Mac keeps one controller or window per kind and
// raises it when asked again (AppController+Settings.swift:117-199,
// AppController+Menu.swift:3498-3501). UI thread.
class OneShell {
 public:
  OneShell(phi_framework::PhiLinuxShellHost* host,
           int32_t kind,
           int32_t width,
           int32_t height)
      : host_(host), kind_(kind), width_(width), height_(height) {}
  OneShell(const OneShell&) = delete;
  OneShell& operator=(const OneShell&) = delete;

  // Makes the window and shows it, or raises the open one and gives its page
  // the keyboard. False when the host could not make a window.
  bool Open();
  // Closes the window; nothing when none is open. The id is dead afterwards
  // (shell interface rule 5).
  void Close();
  // The framework closed the window itself (OnShellClosed, not our Close):
  // forget the id, so the next Open makes a new window. Nothing for a shell
  // that is not this window's.
  void OnClosed(phi_framework::ShellId shell);
  // The page can take messages: it gets the keyboard. False for a shell that
  // is not this window's.
  bool PageReady(phi_framework::ShellId shell);

  phi_framework::ShellId shell() const { return shell_; }
  bool ready() const { return ready_; }
  bool Owns(phi_framework::ShellId shell) const {
    return shell != 0 && shell == shell_;
  }

 private:
  // The window holds no Browser, so nothing takes the keyboard when it is
  // activated: the page does (rule 24), or Escape and the buttons need a
  // click first (Mac makeKeyAndOrderFront makes the pane first responder).
  void FocusPage();

  phi_framework::PhiLinuxShellHost* const host_;
  const int32_t kind_;
  const int32_t width_;
  const int32_t height_;
  phi_framework::ShellId shell_ = 0;
  bool ready_ = false;
};

}  // namespace phi_client

#endif  // CLIENT_ONE_SHELL_H_
