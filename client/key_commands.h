// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_KEY_COMMANDS_H_
#define CLIENT_KEY_COMMANDS_H_

#include <cstdint>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// The user's shortcut table (Mac
// Shortcuts.swift:616-755 with Cmd replaced by Ctrl, Windows
// phi_keyboard_accelerators.cc / phi_preferences.cc for the rest). The
// mapping is the client's; the framework only delivers chords (shell ABI 4,
// rules 21-22). This module is pure: no framework call, no state.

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
};

struct KeyCommand {
  Command command;
  int space_index;  // Only for kSelectSpace, else 0.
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

// Maps a chord (`modifiers` are kShellKey* bits; the set must match exactly)
// to its command. False when the chord is not in the table.
bool MapChord(int32_t vk, uint32_t modifiers, KeyCommand* out);

// The chords a page must not be able to take, to declare with
// SetReservedKeys: new tab, new window, reopen closed tab, close tab, close
// window, quit, the inert Ctrl+Shift+N, new Incognito Space, Space 1-9,
// previous/next Space
// (the Windows client's IsReservedCommand,
// phi_keyboard_accelerators.cc:156-170), and the four tab-switching chords:
// Chromium reserves IDC_SELECT_NEXT_TAB and IDC_SELECT_PREVIOUS_TAB too
// (kReservedCommandIds, accelerator_table.cc:364-365, read by
// BrowserCommandController::IsReservedCommandOrKey,
// browser_command_controller.cc:512,:570) and the Windows list lacks them, so
// this is a documented choice: otherwise a web page could swallow them.
std::vector<phi_framework::PhiShellChord> ReservedChords();

}  // namespace phi_client

#endif  // CLIENT_KEY_COMMANDS_H_
