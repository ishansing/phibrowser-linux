// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/one_shell.h"

#include <cstdio>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

bool OneShell::Open() {
  if (shell_ != 0) {
    host_->ShowShell(shell_, /*activate=*/true);
    FocusPage();
    return true;
  }
  const phi_framework::ShellId shell =
      host_->CreateShellOfKind(kind_, width_, height_);
  if (shell == 0) {
    std::fprintf(stderr, "[PhiClient] no window of shell kind %d\n", kind_);
    return false;
  }
  shell_ = shell;
  ready_ = false;
  host_->ShowShell(shell, /*activate=*/true);
  return true;
}

void OneShell::Close() {
  const phi_framework::ShellId shell = shell_;
  shell_ = 0;
  ready_ = false;
  if (shell != 0) {
    // Rule 5: the id is dead when this returns; no OnShellClosed follows.
    host_->CloseShell(shell);
  }
}

void OneShell::OnClosed(phi_framework::ShellId shell) {
  if (Owns(shell)) {
    shell_ = 0;
    ready_ = false;
  }
}

bool OneShell::PageReady(phi_framework::ShellId shell) {
  if (!Owns(shell)) {
    return false;
  }
  ready_ = true;
  FocusPage();
  return true;
}

void OneShell::FocusPage() {
  if (shell_ != 0 && ready_) {
    host_->FocusShellPage(shell_);
  }
}

}  // namespace phi_client
