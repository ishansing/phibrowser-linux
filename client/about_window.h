// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ABOUT_WINDOW_H_
#define CLIENT_ABOUT_WINDOW_H_

#include <cstdint>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/one_shell.h"

namespace phi_client {

// What the About page can ask of the client: a link of the acknowledgement
// sentence, opened in a new tab of the normal Phi window used last (a new
// normal one with only incognito windows open).
// Implemented by the delegate. UI thread.
class AboutActions {
 public:
  virtual ~AboutActions() = default;
  virtual void OpenLink(const std::string& url) = 0;
};

// The About window: a shell of kind about
// (phi_linux_shell_api.h rule 38) showing chrome://phi-shell/about.html. One
// for the application, not modal: Open on an open window raises it (Mac
// AppController+Menu.swift:3497-3501). Closing it forgets it; the next Open
// makes a new one. It tells the page the name and Phi's version, validates
// what the page sends and hands the links to AboutActions.
class AboutWindow {
 public:
  // The content size of Mac's AboutView (AboutView.swift:11).
  static constexpr int32_t kWidth = 290;
  static constexpr int32_t kHeight = 392;

  explicit AboutWindow(phi_framework::PhiLinuxShellHost* host);
  AboutWindow(const AboutWindow&) = delete;
  AboutWindow& operator=(const AboutWindow&) = delete;

  // Before the first Open.
  void SetActions(AboutActions* actions) { actions_ = actions; }

  // Opens the window, or raises and focuses the open one.
  void Open() { one_.Open(); }
  // Closes the window; nothing when none is open.
  void Close() { one_.Close(); }

  phi_framework::ShellId shell() const { return one_.shell(); }
  bool Owns(phi_framework::ShellId shell) const { return one_.Owns(shell); }

  // The shell's events, forwarded by LinuxShellController.
  void OnPageReady(phi_framework::ShellId shell);
  void OnPageMessage(phi_framework::ShellId shell, const char* json);
  void OnCloseRequested(phi_framework::ShellId shell);
  // The framework closed the window; the next Open makes a new one.
  void OnShellClosed(phi_framework::ShellId shell) { one_.OnClosed(shell); }

 private:
  struct Posted;
  static void RunPosted(void* context);

  phi_framework::PhiLinuxShellHost* const host_;
  AboutActions* actions_ = nullptr;
  OneShell one_;
};

}  // namespace phi_client

#endif  // CLIENT_ABOUT_WINDOW_H_
