// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CONTEXT_MENUS_UI_H_
#define CLIENT_CONTEXT_MENUS_UI_H_

#include <cstdint>
#include <optional>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/menu_command.h"
#include "client/overlay_content.h"
#include "client/shell_feature_host.h"

namespace phi_client {

// The sidebar's context menus of the Phi windows: a tab row's menu, the menu
// of the empty area, the Space strip's overflow menu, and the New Space
// form's Profile menu. The rows are client/menu_specs.*. Mac's
// lists and flows: Tab+Sidebar.swift:54-479, TabAreaContextMenuHelper.swift:
// 25-125, AppController+Menu.swift:2244-2335 and :2757-2863.
//
// Each menu gathers what it shows through the host, by name, opens, and
// turns the chosen row into a MenuCommand that the controller runs; it runs
// nothing itself. It keeps no state of its own: what a menu was opened on
// travels in its callback, and a row checks again, when it is chosen, what
// the code before the module checked then (ADR 0001).
class ContextMenusUi {
 public:
  // `host` outlives the module.
  explicit ContextMenusUi(ShellFeatureHost& host);
  ContextMenusUi(const ContextMenusUi&) = delete;
  ContextMenusUi& operator=(const ContextMenusUi&) = delete;

  // The menus at (x, y) in the window's client area: of the tab row `tab`,
  // of the empty area, of the strip's overflow, of the form's profile field.
  void OpenTabMenu(phi_framework::ShellId shell, int32_t tab, int x, int y);
  void OpenAreaMenu(phi_framework::ShellId shell, int x, int y);
  // The menu of the tab group header `group`. Nothing for a group the
  // window does not list.
  void OpenGroupMenu(phi_framework::ShellId shell,
                     const std::string& group,
                     int x,
                     int y);
  void OpenOverflowMenu(phi_framework::ShellId shell, int x, int y);
  void OpenProfileMenu(phi_framework::ShellId shell, int x, int y);

 private:
  void OnTabResult(phi_framework::ShellId shell,
                   int64_t browser,
                   int32_t tab,
                   const OverlayResult& result);
  void OnGroupResult(phi_framework::ShellId shell,
                     int64_t browser,
                     const std::string& group,
                     const OverlayResult& result);
  void OnAreaResult(phi_framework::ShellId shell,
                    const std::string& space,
                    const OverlayResult& result);
  void OnOverflowResult(phi_framework::ShellId shell,
                        const OverlayResult& result);
  void OnProfileResult(phi_framework::ShellId shell,
                       const OverlayResult& result);
  void Run(phi_framework::ShellId shell,
           const std::optional<MenuCommand>& command);
  // The split view the tab `tab` is a pane of, as the window has it now.
  std::optional<TabSplit> SplitOfTab(phi_framework::ShellId shell,
                                     int32_t tab) const;

  ShellFeatureHost& host_;
};

}  // namespace phi_client

#endif  // CLIENT_CONTEXT_MENUS_UI_H_
