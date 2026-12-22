// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_KEY_COMMANDS_H_
#define CLIENT_KEY_COMMANDS_H_

#include <cstdint>

namespace phi_client {

// The commands a key can run and the key codes of the client's default
// keys. Which key runs which command is the shortcut table's
// (shortcut_table.h); the framework only delivers chords (shell ABI 4, rules
// 21-22).

enum class Command {
  kNewTab,
  kCloseTab,
  kReopenClosedTab,
  kNewWindow,
  kNewIncognitoWindow,  // Ctrl+Shift+N: Chromium's IDC_NEW_INCOGNITO_WINDOW.
  kNewIncognitoSpace,   // Ctrl+Alt+N: a new Incognito Space.
  kCloseWindow,
  kFocusAddressBar,
  kReload,
  kBookmarkTab,
  kBack,
  kForward,
  kSelectSpace,  // KeyCommand::space_index says which (0-based).
  kPreviousSpace,
  kNextSpace,
  kQuit,
  kNextTab,           // Strip order, wrapping (Chromium's IDC_SELECT_NEXT_TAB).
  kPreviousTab,       // Likewise backwards.
  kToggleFullscreen,  // F11: the Phi window's fullscreen.
  kInert,             // The chord is taken and nothing runs.
  kDownloads,         // Ctrl+J: toggles the downloads popup.
  kOpenSettings,      // Ctrl+,: the settings window.
  kOpenAbout,         // No chord (the app menu row only): the About window.
  kToggleDevTools,    // F12: Chromium's IDC_DEV_TOOLS_TOGGLE.
  kDevTools,          // Ctrl+Shift+I: IDC_DEV_TOOLS.
  kSplitWithNewTab,   // Ctrl+Shift+\: a new tab beside this one.
  kOpenUrlRules,      // No chord (the Spaces menu row only).
  kTabSearch,         // Ctrl+Shift+A: toggles tab search.
  kToggleReaderView,  // Ctrl+Alt+R: toggles Reader View.
  kViewSource,        // No chord: Ctrl+U in a Reader panel only.
  kShowHistory,       // Ctrl+H: the window's History tab, or a new one.
  kShowDownloads,     // No chord: the window's downloads tab, or a new one.
  kClearBrowsingData,  // No chord: Ctrl+Shift+Delete there only.
  kViewArchive,        // No chord (the History menu's row only).
  // Ctrl+Shift+L, Mac's PHI_TOGGLE_BALANCED_LAYOUT: Balanced, or
  // Performance when Balanced is on already.
  kToggleBalancedLayout,
  kSetLayoutBalanced,     // No chord (the layout menus' rows only).
  kSetLayoutPerformance,  // Likewise.
  // Ctrl+S, Mac's PHI_TOGGLE_SIDEBAR (Shortcuts.swift:706): hides or
  // shows the sidebar of a Balanced Phi window.
  kToggleSidebar,
  // Mac's PHI_COPY_URL: a row of the shortcut table with no default key.
  // A key given to it tells the shell page to copy the address of the
  // page in front (the shown Peek's, else the active tab's).
  kCopyUrl,
  // A Chromium command the user gave a key of its own
  // (KeyCommand::chromium_id says which): run with ExecuteChromiumCommand.
  kChromiumCommand,
};

struct KeyCommand {
  Command command;
  int space_index;      // Only for kSelectSpace, else 0.
  int chromium_id = 0;  // Only for kChromiumCommand: its IDC_ number.
};

// Windows virtual key codes (ui::KeyboardCode), the `vk` of both key
// callbacks.
inline constexpr int32_t kVkTab = 0x09;
inline constexpr int32_t kVkA = 0x41;
inline constexpr int32_t kVkPageUp = 0x21;
inline constexpr int32_t kVkPageDown = 0x22;
inline constexpr int32_t kVkLeft = 0x25;
inline constexpr int32_t kVkRight = 0x27;
inline constexpr int32_t kVk1 = 0x31;
inline constexpr int32_t kVkD = 0x44;
inline constexpr int32_t kVkI = 0x49;
inline constexpr int32_t kVkJ = 0x4A;
inline constexpr int32_t kVkL = 0x4C;
inline constexpr int32_t kVkN = 0x4E;
inline constexpr int32_t kVkO = 0x4F;
inline constexpr int32_t kVkQ = 0x51;
inline constexpr int32_t kVkR = 0x52;
inline constexpr int32_t kVkS = 0x53;
inline constexpr int32_t kVkT = 0x54;
inline constexpr int32_t kVkU = 0x55;
inline constexpr int32_t kVkW = 0x57;
inline constexpr int32_t kVkH = 0x48;
inline constexpr int32_t kVkDelete = 0x2E;
inline constexpr int32_t kVkF5 = 0x74;
inline constexpr int32_t kVkF11 = 0x7A;
inline constexpr int32_t kVkF12 = 0x7B;
inline constexpr int32_t kVkOemComma = 0xBC;
inline constexpr int32_t kVkOem5 = 0xDC;  // The backslash key.

}  // namespace phi_client

#endif  // CLIENT_KEY_COMMANDS_H_
