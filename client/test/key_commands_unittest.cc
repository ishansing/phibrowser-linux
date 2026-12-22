// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/key_commands.h"
#include "client/shortcut_table.h"

#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The default table (no override, no row of Chromium's).
bool MapChord(int32_t vk, uint32_t modifiers, KeyCommand* out) {
  return ShortcutTable().MapChord(vk, modifiers, out);
}

std::vector<phi_framework::PhiShellChord> ReservedChords() {
  return ShortcutTable().ReservedChords();
}

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;

constexpr uint32_t kC = kShellKeyCtrl;

// Expectations come from the shortcut table, written out by hand.
struct Row {
  int32_t vk;
  uint32_t mods;
  Command command;
  int space;
};

constexpr Row kTable[] = {
    {'T', kC, Command::kNewTab, 0},
    {'W', kC, Command::kCloseTab, 0},
    {'T', kC | kShellKeyShift, Command::kReopenClosedTab, 0},
    {'N', kC, Command::kNewWindow, 0},
    // Chromium's IDC_NEW_INCOGNITO_WINDOW.
    {'N', kC | kShellKeyShift, Command::kNewIncognitoWindow, 0},
    // The incognito Space (Windows phi_preferences.cc:52-55).
    {'N', kC | kShellKeyAlt, Command::kNewIncognitoSpace, 0},
    {'W', kC | kShellKeyShift, Command::kCloseWindow, 0},
    {'L', kC, Command::kFocusAddressBar, 0},
    {'R', kC, Command::kReload, 0},
    {0x74, 0, Command::kReload, 0},  // F5
    {'D', kC, Command::kBookmarkTab, 0},
    {0x25, kShellKeyAlt, Command::kBack, 0},     // Left
    {0x27, kShellKeyAlt, Command::kForward, 0},  // Right
    {'1', kC, Command::kSelectSpace, 0},
    {'2', kC, Command::kSelectSpace, 1},
    {'3', kC, Command::kSelectSpace, 2},
    {'4', kC, Command::kSelectSpace, 3},
    {'5', kC, Command::kSelectSpace, 4},
    {'6', kC, Command::kSelectSpace, 5},
    {'7', kC, Command::kSelectSpace, 6},
    {'8', kC, Command::kSelectSpace, 7},
    {'9', kC, Command::kSelectSpace, 8},
    {0x25, kC | kShellKeyAlt, Command::kPreviousSpace, 0},
    {0x27, kC | kShellKeyAlt, Command::kNextSpace, 0},
    // A second pair, GNOME takes Ctrl+Alt+Left / Right.
    {0x21, kC | kShellKeyAlt, Command::kPreviousSpace, 0},  // PageUp
    {0x22, kC | kShellKeyAlt, Command::kNextSpace, 0},      // PageDown
    {'Q', kC, Command::kQuit, 0},
    {0x22, kC, Command::kNextTab, 0},                       // PageDown
    {0x09, kC, Command::kNextTab, 0},                       // Tab
    {0x21, kC, Command::kPreviousTab, 0},                   // PageUp
    {0x09, kC | kShellKeyShift, Command::kPreviousTab, 0},  // Shift+Tab
    {0x7A, 0, Command::kToggleFullscreen, 0},               // F11
    // Mac Cmd+, (Shortcuts.swift:619), Windows Ctrl+,
    // (phi_preferences.cc:43-44). 0xBC is VK_OEM_COMMA.
    {0xBC, kC, Command::kOpenSettings, 0},
    // The developer tools; 0x7B is VK_F12, 'I' the letter.
    {0x7B, 0, Command::kToggleDevTools, 0},
    {'I', kC | kShellKeyShift, Command::kDevTools, 0},
    // Windows' chord, phi_preferences.cc:78-80; 0xDC is
    // VK_OEM_5, the backslash key.
    {0xDC, kC | kShellKeyShift, Command::kSplitWithNewTab, 0},
};

TEST(KeyCommandsTest, EveryChordOfTheTableMapsToItsCommand) {
  for (const Row& row : kTable) {
    KeyCommand got{Command::kQuit, -1};
    ASSERT_TRUE(MapChord(row.vk, row.mods, &got))
        << "vk " << row.vk << " mods " << row.mods;
    EXPECT_EQ(row.command, got.command) << "vk " << row.vk;
    EXPECT_EQ(row.space, got.space_index) << "vk " << row.vk;
  }
}

// Ctrl+Alt+PageDown / PageUp are a second pair for the next / previous
// Space; Ctrl+PageDown / PageUp stay the tab chords, and the neighbours of
// the new chords map to nothing.
TEST(KeyCommandsTest, CtrlAltPageKeysDoNotTouchTheTabChordsOrTheirNeighbours) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord(0x22, kC, &got));  // Ctrl+PageDown
  EXPECT_EQ(Command::kNextTab, got.command);
  ASSERT_TRUE(MapChord(0x21, kC, &got));  // Ctrl+PageUp
  EXPECT_EQ(Command::kPreviousTab, got.command);
  const uint32_t neighbours[] = {kShellKeyAlt, kShellKeyShift | kShellKeyAlt,
                                 kC | kShellKeyShift | kShellKeyAlt};
  for (uint32_t mods : neighbours) {
    EXPECT_FALSE(MapChord(0x21, mods, &got)) << mods;
    EXPECT_FALSE(MapChord(0x22, mods, &got)) << mods;
  }
}

TEST(KeyCommandsTest, F11IsTheWindowsAndThePageGetsItFirst) {
  KeyCommand got{Command::kQuit, 0};
  ASSERT_TRUE(MapChord(0x7A, 0, &got));
  EXPECT_EQ(got.command, Command::kToggleFullscreen);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_NE(chord.vk, 0x7A) << "a reserved chord is the page's no more";
  }
}

// Chromium's accelerator for IDC_SHOW_BOOKMARK_MANAGER
// (accelerator_table.cc:150-151) opens a broken page; it does nothing until
// the feature exists. Page-first like the other unreserved chords.
TEST(KeyCommandsTest, CtrlShiftOIsInert) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('O', kC | kShellKeyShift, &got));
  EXPECT_EQ(Command::kInert, got.command);
  got = {Command::kQuit, 0};
  EXPECT_FALSE(MapChord('N', kC | kShellKeyShift | kShellKeyAlt, &got));
  EXPECT_FALSE(MapChord('O', kC, &got));
}

// The page gets F12 and Ctrl+Shift+I first, as Chromium's own
// accelerators do; neither chord is reserved.
TEST(KeyCommandsTest, TheDeveloperToolsChordsAreNotReserved) {
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 0x7B && chord.modifiers == 0);
    EXPECT_FALSE(chord.vk == 'I' && chord.modifiers == (kC | kShellKeyShift));
  }
  KeyCommand got{Command::kQuit, -1};
  EXPECT_FALSE(MapChord(0x7B, kC, &got));
  EXPECT_FALSE(MapChord(0x7B, kShellKeyShift, &got));
  EXPECT_FALSE(MapChord('I', kC, &got));
  EXPECT_FALSE(MapChord('I', kC | kShellKeyShift | kShellKeyAlt, &got));
}

// Not on Windows' reserved list (phi_keyboard_accelerators.cc:165-192),
// so a page may take Ctrl+Shift+\ first.
TEST(KeyCommandsTest, TheSplitWithNewTabChordIsNotReserved) {
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 0xDC && chord.modifiers == (kC | kShellKeyShift));
  }
  KeyCommand got{Command::kQuit, -1};
  EXPECT_FALSE(MapChord(0xDC, kC, &got));
  EXPECT_FALSE(MapChord(0xDC, kShellKeyShift, &got));
  EXPECT_FALSE(MapChord(0xDC, kC | kShellKeyShift | kShellKeyAlt, &got));
}

// Ctrl+Shift+A is tab search (Windows phi_preferences.cc:
// 153-154; Mac Shift+Cmd+A, Shortcuts.swift:107), not on Windows' reserved
// list (phi_keyboard_accelerators.cc:165-190), so the page gets it first.
// Shift+Alt+A, Chromium's other tab-search chord, is not the client's.
TEST(KeyCommandsTest, CtrlShiftAIsTabSearchAndNotReserved) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('A', kC | kShellKeyShift, &got));
  EXPECT_EQ(Command::kTabSearch, got.command);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 'A' && chord.modifiers == (kC | kShellKeyShift));
  }
  EXPECT_FALSE(MapChord('A', kShellKeyShift | kShellKeyAlt, &got));
  EXPECT_FALSE(MapChord('A', kC, &got));
}

// Reader View: Windows' Ctrl+Alt+R (phi_preferences.cc:
// 121-124; Mac Cmd-Opt-R, CommandDispatcher.swift:314-321), off Windows'
// reserved list (phi_keyboard_accelerators.cc:165-190): the page gets
// it first.
TEST(KeyCommandsTest, CtrlAltRTogglesReaderViewAndIsNotReserved) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('R', kC | kShellKeyAlt, &got));
  EXPECT_EQ(Command::kToggleReaderView, got.command);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 'R' && chord.modifiers == (kC | kShellKeyAlt));
  }
  EXPECT_FALSE(MapChord('R', kShellKeyAlt, &got));
  EXPECT_FALSE(MapChord('R', kC | kShellKeyAlt | kShellKeyShift, &got));
}

// Chromium's chord for IDC_SHOW_HISTORY (Mac's is Cmd+Y, Shortcuts.swift:
// 672), now the client's: page-first, as Ctrl+J and F12 are.
TEST(KeyCommandsTest, CtrlHShowsHistoryAndIsNotReserved) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('H', kC, &got));
  EXPECT_EQ(Command::kShowHistory, got.command);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 'H' && chord.modifiers == kC);
  }
  EXPECT_FALSE(MapChord('H', 0, &got));
  EXPECT_FALSE(MapChord('H', kC | kShellKeyShift, &got));
  EXPECT_FALSE(MapChord('H', kC | kShellKeyAlt, &got));
}

// Mac's Control+Shift+L (Shortcuts.swift:724, command
// PHI_TOGGLE_BALANCED_LAYOUT), page-first as Ctrl+Shift+A is. Chromium's own
// IDC_TOGGLE_VERTICAL_TABS_COLLAPSE chord no longer runs. Ctrl+L stays the
// address bar.
TEST(KeyCommandsTest, CtrlShiftLTogglesBalancedLayoutAndIsNotReserved) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('L', kC | kShellKeyShift, &got));
  EXPECT_EQ(Command::kToggleBalancedLayout, got.command);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 'L' && chord.modifiers == (kC | kShellKeyShift));
  }
  ASSERT_TRUE(MapChord('L', kC, &got));
  EXPECT_EQ(Command::kFocusAddressBar, got.command);
  // The two set commands have no chord.
}

// Mac's Cmd+S for Toggle Sidebar (Shortcuts.swift:
// 706) as Ctrl+S. Page first as Mac (CommandDispatcher.swift:23-43 does not
// list PHI_TOGGLE_SIDEBAR), unlike Windows' reserved list
// (phi_keyboard_accelerators.cc:180-183).
TEST(KeyCommandsTest, SidebarToggleCtrlSTogglesTheSidebarAndIsNotReserved) {
  KeyCommand got{Command::kQuit, -1};
  ASSERT_TRUE(MapChord('S', kC, &got));
  EXPECT_EQ(Command::kToggleSidebar, got.command);
  for (const phi_framework::PhiShellChord& chord : ReservedChords()) {
    EXPECT_FALSE(chord.vk == 'S' && chord.modifiers == kC);
  }
  EXPECT_FALSE(MapChord('S', 0, &got));
  EXPECT_FALSE(MapChord('S', kC | kShellKeyShift, &got));
  EXPECT_FALSE(MapChord('S', kC | kShellKeyAlt, &got));
}

TEST(KeyCommandsTest, NearMissesMapToNothing) {
  const Row misses[] = {
      {'W', kC | kShellKeyAlt, Command::kQuit, 0},  // Ctrl+Alt+W
      {'L', kC | kShellKeyAlt, Command::kQuit, 0},  // Ctrl+Alt+L
      {'L', kShellKeyShift, Command::kQuit, 0},     // Shift+L
      {'L', 0, Command::kQuit, 0},                  // plain L
      {'T', 0, Command::kQuit, 0},                  // plain letters
      {'W', 0, Command::kQuit, 0},
      {'T', kShellKeyAlt, Command::kQuit, 0},
      {0x21, kC | kShellKeyShift, Command::kQuit, 0},  // move-tab chords
      {0x22, kC | kShellKeyShift, Command::kQuit, 0},
      {0x21, 0, Command::kQuit, 0},  // plain PageUp / PageDown / Tab
      {0x22, 0, Command::kQuit, 0},
      {0x09, 0, Command::kQuit, 0},
      {0x09, kShellKeyAlt, Command::kQuit, 0},  // Alt+Tab
      {0x22, kC | kShellKeyShift | kShellKeyAlt, Command::kQuit, 0},
      {0x09, kC | kShellKeyShift | kShellKeyAlt, Command::kQuit, 0},
      {0x1B, 0, Command::kQuit, 0},   // Esc
      {0x7A, kC, Command::kQuit, 0},  // Ctrl+F11
      {0x7A, kShellKeyShift, Command::kQuit, 0},
      {'0', kC, Command::kQuit, 0},  // Ctrl+0
      {'1', 0, Command::kQuit, 0},
      {'1', kC | kShellKeyShift, Command::kQuit, 0},
      {0x74, kC, Command::kQuit, 0},  // Ctrl+F5
      {0x25, 0, Command::kQuit, 0},   // plain Left
      {0x25, kC, Command::kQuit, 0},  // Ctrl+Left
      {0x25, kC | kShellKeyShift | kShellKeyAlt, Command::kQuit, 0},
      {'Q', kC | kShellKeyShift, Command::kQuit, 0},
  };
  for (const Row& row : misses) {
    KeyCommand got{Command::kQuit, 0};
    EXPECT_FALSE(MapChord(row.vk, row.mods, &got))
        << "vk " << row.vk << " mods " << row.mods;
  }
}

TEST(KeyCommandsTest, ReservedChordsAreExactlyTheReservedSet) {
  // New tab, new window, reopen, close tab, close window, quit, Space 1-9,
  // previous and next Space: 6 + 9 + 2 chords, and the four tab-switching
  // chords (IDC_SELECT_NEXT_TAB / PREVIOUS_TAB are reserved in Chromium,
  // browser_command_controller.cc IsReservedCommandOrKey).
  std::set<std::pair<int32_t, uint32_t>> want = {
      {'T', kC},
      {'N', kC},
      {'T', kC | kShellKeyShift},
      {'W', kC},
      {'W', kC | kShellKeyShift},
      {'Q', kC},
      {0x25, kC | kShellKeyAlt},
      {0x27, kC | kShellKeyAlt},
      {0x21, kC | kShellKeyAlt},  // The second pair
      {0x22, kC | kShellKeyAlt},
      {0x22, kC},
      {0x09, kC},
      {0x21, kC},
      {0x09, kC | kShellKeyShift},
      // Chromium reserves its new-incognito-window chord (it never reaches
      // the page), so the client has to claim it to run it.
      {'N', kC | kShellKeyShift},
      // Windows reserves its New Incognito Space
      // command (phi_keyboard_accelerators.cc:160-163).
      {'N', kC | kShellKeyAlt},
  };
  for (int32_t vk = '1'; vk <= '9'; ++vk) {
    want.insert({vk, kC});
  }
  std::set<std::pair<int32_t, uint32_t>> got;
  const auto reserved = ReservedChords();
  for (const auto& chord : reserved) {
    got.insert({chord.vk, chord.modifiers});
  }
  EXPECT_EQ(want, got);
  EXPECT_EQ(want.size(), reserved.size());  // No duplicates.
}

TEST(KeyCommandsTest, EveryReservedChordIsMapped) {
  for (const auto& chord : ReservedChords()) {
    KeyCommand got{Command::kQuit, 0};
    EXPECT_TRUE(MapChord(chord.vk, chord.modifiers, &got)) << "vk " << chord.vk;
  }
}

}  // namespace
}  // namespace phi_client
