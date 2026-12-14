// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_COMMAND_HOST_H_
#define CLIENT_COMMAND_HOST_H_

#include <cstdint>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"

namespace phi_client {

// Chromium command ids the shortcuts and page actions run through
// PhiFramework::ExecuteChromiumCommand. Values from
// chrome/app/chrome_command_ids.h (IDC_NEW_WINDOW 34000, IDC_CLOSE_WINDOW
// 34012, IDC_CLOSE_TAB 34015, IDC_RESTORE_TAB 34028,
// IDC_NEW_INCOGNITO_WINDOW 34001); that header is not included.
inline constexpr int kIdcNewWindow = 34000;
inline constexpr int kIdcNewIncognitoWindow = 34001;
inline constexpr int kIdcCloseTab = 34015;
inline constexpr int kIdcRestoreTab = 34028;
inline constexpr int kIdcViewSource = 35002;
inline constexpr int kIdcDevTools = 40004;
inline constexpr int kIdcShowHistory = 40010;
inline constexpr int kIdcShowDownloads = 40012;
inline constexpr int kIdcClearBrowsingData = 40013;
inline constexpr int kIdcDevToolsToggle = 40237;

// What the shortcut handler asks of the browser: the part of the shared ABI
// it uses, so a unit test can stand in for the framework.
class CommandHost {
 public:
  virtual ~CommandHost() = default;
  virtual bool ExecuteChromiumCommand(int64_t window_id, int command_id) = 0;
  // Whether the command is supported and enabled for the window now
  // (shared ABI IsChromiumCommandEnabled).
  virtual bool IsChromiumCommandEnabled(int64_t window_id, int command_id) = 0;
  virtual void NewTab(int64_t window_id, const char* url) = 0;
  virtual void GoBack(int64_t window_id) = 0;
  virtual void GoForward(int64_t window_id) = 0;
  virtual void Reload(int64_t window_id, bool bypass_cache) = 0;
  // Ends the fullscreen of the instance's page (shared ABI).
  virtual void ExitContentFullscreen(int64_t window_id) = 0;
};

// CommandHost over the framework given to OnFrameworkReady. Does nothing
// while there is none.
class FrameworkCommandHost final : public CommandHost {
 public:
  void set_framework(phi_framework::PhiFramework* framework) {
    framework_ = framework;
  }

  bool ExecuteChromiumCommand(int64_t window_id, int command_id) override;
  bool IsChromiumCommandEnabled(int64_t window_id, int command_id) override;
  void NewTab(int64_t window_id, const char* url) override;
  void GoBack(int64_t window_id) override;
  void GoForward(int64_t window_id) override;
  void Reload(int64_t window_id, bool bypass_cache) override;
  void ExitContentFullscreen(int64_t window_id) override;

 private:
  phi_framework::PhiFramework* framework_ = nullptr;
};

}  // namespace phi_client

#endif  // CLIENT_COMMAND_HOST_H_
