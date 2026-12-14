// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_APP_MENU_UI_H_
#define CLIENT_APP_MENU_UI_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/menu_command.h"
#include "client/overlay_content.h"
#include "client/overlay_port.h"
#include "client/recent_history.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"

namespace phi_client {

// The "..." app menu of the Phi windows (the rows are
// client/app_menu.*): it gathers what the menu shows for the window, opens
// it under the "..." button, owns that button's box, and turns the chosen
// row into a MenuCommand that the controller runs. It runs nothing itself.
//
// It owns its state per Phi window (the button's box), made when a live
// window first needs it and dropped by ForgetWindow. What the menu was opened
// on (the Browser, placeholder mode) is read once, before the calls out that
// gather the menu, and travels in the menu's callback: a row acts on what the
// menu was opened on, and the controller checks again when it runs the
// command that the window still holds that Browser. What is read after those
// calls (the Space) is asked for after them (ADR 0001).
class AppMenuUi {
 public:
  // `host` outlives the module.
  explicit AppMenuUi(ShellFeatureHost& host);
  AppMenuUi(const AppMenuUi&) = delete;
  AppMenuUi& operator=(const AppMenuUi&) = delete;

  // The page's app_menu action, a click on the "..." button whose box it
  // gives: the box is kept (the anchor of an extension the menu runs)
  // and the menu opens under it, its left edge on the
  // button's, 2 below.
  void OnButtonClick(phi_framework::ShellId shell, const PageAction& action);

  // The page's profile_menu action, a click on the sidebar footer's profile
  // button whose box it gives: its menu opens with
  // its left edge on the button's, above it, 5 away (Mac
  // ProfileButton.swift:105-107). The overlay's page flips a menu above its
  // anchor when it does not fit below, which under the footer it never does.
  // The box is not kept.
  void OnProfileButtonClick(phi_framework::ShellId shell,
                            const PageAction& action);

  // The "..." button's box as the page last gave it (with the app menu's or
  // the downloads popup's anchor); empty before, and for a gone window.
  OverlayRect Button(phi_framework::ShellId shell) const;
  void SetButton(phi_framework::ShellId shell, const OverlayRect& box);

  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

 private:
  struct WindowMenu {
    OverlayRect button;
  };
  // What the menu was opened on, for its rows: the Browser the commands act
  // on (0: none), whether the window was empty (placeholder mode), its
  // current Space, and the closed tabs and visited pages the menu lists.
  struct Opened {
    int64_t browser = 0;
    bool placeholder = false;
    std::string space;
    std::vector<ClosedTab> closed;
    std::vector<VisitedPage> visited;
  };

  // The state of the live window `shell`, made on first need; null when the
  // host has no such window.
  WindowMenu* Find(phi_framework::ShellId shell);
  void Open(phi_framework::ShellId shell, int x, int y);
  void OnResult(phi_framework::ShellId shell,
                const Opened& opened,
                const OverlayResult& result);
  // The command of the row `id` of a menu opened on `opened`; unset for a
  // row that runs nothing, and for a closed tab or a visited page the menu
  // did not list.
  static std::optional<MenuCommand> Decode(const Opened& opened,
                                           const std::string& id);

  ShellFeatureHost& host_;
  std::map<phi_framework::ShellId, WindowMenu> windows_;
};

}  // namespace phi_client

#endif  // CLIENT_APP_MENU_UI_H_
