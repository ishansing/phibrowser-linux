// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/key_commands.h"

#include <cstdint>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

namespace {

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;

struct Entry {
  int32_t vk;
  uint32_t modifiers;
  Command command;
  int space_index;
  bool reserved;
};

constexpr uint32_t kCtrl = kShellKeyCtrl;

// One row per chord. `reserved` follows the Windows client's reserved list
// (phi_keyboard_accelerators.cc:156-170); the rest is page-first.
constexpr Entry kTable[] = {
    {kVkT, kCtrl, Command::kNewTab, 0, true},
    {kVkW, kCtrl, Command::kCloseTab, 0, true},
    {kVkT, kCtrl | kShellKeyShift, Command::kReopenClosedTab, 0, true},
    {kVkN, kCtrl, Command::kNewWindow, 0, true},
    {kVkW, kCtrl | kShellKeyShift, Command::kCloseWindow, 0, true},
    {kVkL, kCtrl, Command::kFocusAddressBar, 0, false},
    {kVkR, kCtrl, Command::kReload, 0, false},
    {kVkF5, 0, Command::kReload, 0, false},
    // The page gets F11 first, then it is the window's.
    {kVkF11, 0, Command::kToggleFullscreen, 0, false},
    {kVkD, kCtrl, Command::kBookmarkTab, 0, false},
    // Chromium's IDC_SHOW_DOWNLOADS chord on Linux and Windows (Mac
    // Cmd+Shift+J, Shortcuts.swift:676): the Phi popup instead of Chromium's
    // page.
    {kVkJ, kCtrl, Command::kDownloads, 0, false},
    // Chromium's IDC_SHOW_HISTORY chord on Linux and Windows (Mac Cmd+Y,
    // Shortcuts.swift:672): a key the page left comes to the client before
    // Chromium's accelerator, which then does not run (as F12 below).
    {kVkH, kCtrl, Command::kShowHistory, 0, false},
    {kVkLeft, kShellKeyAlt, Command::kBack, 0, false},
    {kVkRight, kShellKeyAlt, Command::kForward, 0, false},
    {kVk1 + 0, kCtrl, Command::kSelectSpace, 0, true},
    {kVk1 + 1, kCtrl, Command::kSelectSpace, 1, true},
    {kVk1 + 2, kCtrl, Command::kSelectSpace, 2, true},
    {kVk1 + 3, kCtrl, Command::kSelectSpace, 3, true},
    {kVk1 + 4, kCtrl, Command::kSelectSpace, 4, true},
    {kVk1 + 5, kCtrl, Command::kSelectSpace, 5, true},
    {kVk1 + 6, kCtrl, Command::kSelectSpace, 6, true},
    {kVk1 + 7, kCtrl, Command::kSelectSpace, 7, true},
    {kVk1 + 8, kCtrl, Command::kSelectSpace, 8, true},
    {kVkLeft, kCtrl | kShellKeyAlt, Command::kPreviousSpace, 0, true},
    {kVkRight, kCtrl | kShellKeyAlt, Command::kNextSpace, 0, true},
    // A second pair: GNOME takes Ctrl+Alt+Left / Right for
    // its workspaces, so the chord above never arrives there. Neither
    // Chromium's table nor GNOME's defaults use Ctrl+Alt+PageUp / PageDown.
    {kVkPageUp, kCtrl | kShellKeyAlt, Command::kPreviousSpace, 0, true},
    {kVkPageDown, kCtrl | kShellKeyAlt, Command::kNextSpace, 0, true},
    {kVkQ, kCtrl, Command::kQuit, 0, true},
    // Mac Cmd+, (Shortcuts.swift:619), Windows Ctrl+, (phi_preferences.cc:
    // 43-44); not on Windows' reserved list, so a page may take it first.
    {kVkOemComma, kCtrl, Command::kOpenSettings, 0, false},
    // Ctrl+Shift+N: a new incognito Phi window (Mac and Windows run
    // IDC_NEW_INCOGNITO_WINDOW). Chromium
    // reserves it (accelerator_table.cc kReservedCommandIds, so the page
    // never sees it): only a declared chord reaches the client.
    {kVkN, kCtrl | kShellKeyShift, Command::kNewIncognitoWindow, 0, true},
    // Ctrl+Alt+N: a new Incognito Space (Mac's
    // Control+Shift+N, Shortcuts.swift:731, has no free twin here, as the
    // Windows client says choosing the same chord, phi_preferences.cc:52-55).
    // Chromium's Linux table does not use it (accelerator_table.cc:232 is
    // ChromeOS only); reserved as Windows reserves its command
    // (phi_keyboard_accelerators.cc:160-163), so a page never takes it.
    {kVkN, kCtrl | kShellKeyAlt, Command::kNewIncognitoSpace, 0, true},
    // Chromium's Ctrl+Shift+O (bookmark manager, an error page) does
    // nothing until that feature exists. It is not reserved: the page gets
    // it first.
    {kVkO, kCtrl | kShellKeyShift, Command::kInert, 0, false},
    // Tab search: Windows' chord (phi_preferences.cc:
    // 153-154; Mac Shift+Cmd+A, Shortcuts.swift:107), not on Windows'
    // reserved list (phi_keyboard_accelerators.cc:165-190): the page gets it
    // first, and a key the page left comes to the client before Chromium's
    // own IDC_TAB_SEARCH, which then does not run (as F12 below does).
    {kVkA, kCtrl | kShellKeyShift, Command::kTabSearch, 0, false},
    // Mac's Control+Shift+L (Shortcuts.swift:724,
    // PHI_TOGGLE_BALANCED_LAYOUT). Chromium's Linux table maps the chord to
    // IDC_TOGGLE_VERTICAL_TABS_COLLAPSE (accelerator_table.cc:173-174,
    // desktop platforms but Mac): a key the page left comes to the client
    // before Chromium's accelerator, which then does not run (as Ctrl+H and
    // Ctrl+Shift+A above). Page-first: not reserved.
    {kVkL, kCtrl | kShellKeyShift, Command::kToggleBalancedLayout, 0, false},
    // Mac's Cmd+S for Toggle Sidebar (Shortcuts.swift:706). Page first
    // as Mac (CommandDispatcher.swift:23-43 does not list
    // PHI_TOGGLE_SIDEBAR, so the page gets the key and a key it left reaches
    // the menu), unlike Windows' reserved list (phi_keyboard_accelerators.cc:
    // 180-183). A key the page left comes to the client before Chromium's
    // IDC_SAVE_PAGE accelerator, which then does not run.
    {kVkS, kCtrl, Command::kToggleSidebar, 0, false},
    // Reader View: Windows' chord
    // (phi_preferences.cc:121-124; Mac Cmd-Opt-R, CommandDispatcher.swift:
    // 314-321), not on Windows' reserved list (phi_keyboard_accelerators.cc:
    // 165-190): the page gets it first, the reader page too (shell
    // header rule 57).
    {kVkR, kCtrl | kShellKeyAlt, Command::kToggleReaderView, 0, false},
    // Developer tools with the keyboard in the sidebar. Not
    // reserved: the page and Chromium get the keys first from the page, and
    // a key the page left comes to the client before Chromium's accelerator
    // (browser_view.cc HandleKeyboardEvent), which then does not run: one
    // toggle. Mac has Cmd+Opt+I only (Shortcuts.swift:664, a main-menu
    // shortcut) and no F12 default; F12 is Linux-differs (chromium
    // accelerator_table.cc:158 IDC_DEV_TOOLS_TOGGLE, :160 IDC_DEV_TOOLS).
    {kVkF12, 0, Command::kToggleDevTools, 0, false},
    {kVkI, kCtrl | kShellKeyShift, Command::kDevTools, 0, false},
    // Mac's Ctrl+Shift+= (Shortcuts.swift:741) is Chromium's zoom here,
    // so Windows' chord (phi_preferences.cc:78-80); not on
    // Windows' reserved list, so a page may take it first.
    {kVkOem5, kCtrl | kShellKeyShift, Command::kSplitWithNewTab, 0, false},
    // Mac runs Chromium's own IDC_SELECT_NEXT_TAB / PREVIOUS_TAB
    // (Shortcuts.swift:87-88); they are disabled in this build, so the
    // client switches itself. Ctrl+Shift+PageUp/Down stay unmapped
    // (Chromium's move-tab).
    {kVkPageDown, kCtrl, Command::kNextTab, 0, true},
    {kVkTab, kCtrl, Command::kNextTab, 0, true},
    {kVkPageUp, kCtrl, Command::kPreviousTab, 0, true},
    {kVkTab, kCtrl | kShellKeyShift, Command::kPreviousTab, 0, true},
};

}  // namespace

bool MapChord(int32_t vk, uint32_t modifiers, KeyCommand* out) {
  for (const Entry& entry : kTable) {
    if (entry.vk == vk && entry.modifiers == modifiers) {
      if (out) {
        *out = {entry.command, entry.space_index};
      }
      return true;
    }
  }
  return false;
}

std::vector<phi_framework::PhiShellChord> ReservedChords() {
  std::vector<phi_framework::PhiShellChord> chords;
  for (const Entry& entry : kTable) {
    if (entry.reserved) {
      chords.push_back({entry.vk, entry.modifiers});
    }
  }
  return chords;
}

}  // namespace phi_client
