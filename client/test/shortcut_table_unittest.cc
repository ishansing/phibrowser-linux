// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shortcut_table.h"

#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::PhiShellChord;

constexpr uint32_t kC = kShellKeyCtrl;
constexpr uint32_t kS = kShellKeyShift;
constexpr uint32_t kA = kShellKeyAlt;

constexpr int32_t kTab = 0x09;
constexpr int32_t kPageUp = 0x21;
constexpr int32_t kPageDown = 0x22;
constexpr int32_t kLeft = 0x25;
constexpr int32_t kRight = 0x27;
constexpr int32_t kF4 = 0x73;
constexpr int32_t kF5 = 0x74;
constexpr int32_t kF11 = 0x7A;
constexpr int32_t kF12 = 0x7B;
constexpr int32_t kComma = 0xBC;
constexpr int32_t kBackslash = 0xDC;
constexpr int32_t kBrowserBack = 0xA6;
constexpr int32_t kBrowserRefresh = 0xA8;
constexpr int32_t kVkNew = 0xEB;    // ui::VKEY_NEW
constexpr int32_t kVkClose = 0xEC;  // ui::VKEY_CLOSE

// Chromium's IDC_ numbers (chrome/app/chrome_command_ids.h).
constexpr int kIdcBack = 33000;
constexpr int kIdcForward = 33001;
constexpr int kIdcReload = 33002;
constexpr int kIdcNewWindow = 34000;
constexpr int kIdcNewIncognitoWindow = 34001;
constexpr int kIdcCloseWindow = 34012;
constexpr int kIdcNewTab = 34014;
constexpr int kIdcCloseTab = 34015;
constexpr int kIdcSelectNextTab = 34016;
constexpr int kIdcSelectPreviousTab = 34017;
constexpr int kIdcSelectTab0 = 34018;
constexpr int kIdcSelectLastTab = 34026;
constexpr int kIdcRestoreTab = 34028;
constexpr int kIdcFullscreen = 34030;
constexpr int kIdcToggleVerticalTabsCollapse = 34061;
constexpr int kIdcCycleToNextTab = 34062;
constexpr int kIdcCycleToPrevTab = 34063;
constexpr int kIdcBookmarkThisTab = 35000;
constexpr int kIdcSavePage = 35004;
constexpr int kIdcFind = 37000;
constexpr int kIdcFocusLocation = 39001;
constexpr int kIdcDevTools = 40004;
constexpr int kIdcShowHistory = 40010;
constexpr int kIdcShowBookmarkManager = 40011;
constexpr int kIdcShowDownloads = 40012;
constexpr int kIdcDevToolsToggle = 40237;
constexpr int kIdcTabSearch = 52500;

ChromiumAccelerator Row(int command,
                        int32_t vk,
                        uint32_t modifiers,
                        bool reserved = false) {
  return {command, {vk, modifiers}, reserved};
}

// The rows of Chromium's Linux table (framework chrome/browser/ui/
// accelerator_table.cc) that meet the client's keys, written out by hand:
// "reserved" is its kReservedCommandIds (:355-376).
std::vector<ChromiumAccelerator> LinuxRows() {
  return {
      Row(kIdcDevToolsToggle, kF12, 0),                   // :158
      Row(kIdcDevTools, 'I', kC | kS),                    // :160
      Row(kIdcBookmarkThisTab, 'D', kC),                  // :57
      Row(kIdcCloseTab, 'W', kC, true),                   // :60
      Row(kIdcCloseWindow, 'W', kC | kS, true),           // :61-62
      Row(kIdcFind, 'F', kC),                             // :63
      Row(kIdcTabSearch, 'A', kC | kS),                   // :64-65
      Row(kIdcFocusLocation, 'L', kC),                    // :69
      Row(kIdcNewTab, 'T', kC, true),                     // :70
      Row(kIdcReload, 'R', kC),                           // :73
      Row(kIdcSavePage, 'S', kC),                         // :76
      Row(kIdcSelectLastTab, '9', kC),                    // :77
      Row(kIdcCycleToNextTab, kTab, kC, true),            // :81
      Row(kIdcSelectNextTab, kPageDown, kC, true),        // :82
      Row(kIdcCycleToPrevTab, kTab, kC | kS, true),       // :83-84
      Row(kIdcSelectPreviousTab, kPageUp, kC, true),      // :85
      Row(kIdcSelectTab0, '1', kC),                       // :86
      Row(kIdcSelectTab0 + 1, '2', kC),                   // :88
      Row(kIdcCloseTab, kF4, kC, true),                   // :114
      Row(kIdcCloseWindow, kF4, kA, true),                // :115
      Row(kIdcReload, kF5, 0),                            // :116
      Row(kIdcFullscreen, kF11, 0),                       // :123
      Row(kIdcNewIncognitoWindow, 'N', kC | kS, true),    // :128-129
      Row(kIdcNewWindow, 'N', kC, true),                  // :130
      Row(kIdcRestoreTab, 'T', kC | kS, true),            // :131-132
      Row(kIdcBack, kLeft, kA),                           // :138
      Row(kIdcFocusLocation, 'D', kA),                    // :141
      Row(kIdcForward, kRight, kA),                       // :145
      Row(kIdcShowBookmarkManager, 'O', kC | kS),         // :150-151
      Row(kIdcShowDownloads, 'J', kC),                    // :152
      Row(kIdcShowHistory, 'H', kC),                      // :153
      Row(kIdcToggleVerticalTabsCollapse, 'L', kC | kS),  // :173-174
      Row(kIdcBack, kBrowserBack, 0),                     // :241
      Row(kIdcReload, kBrowserRefresh, 0),                // :244
      Row(kIdcCloseTab, kVkClose, 0, true),               // :247
      Row(kIdcNewTab, kVkNew, 0, true),                   // :248
  };
}

// Today's answer for every key of the client's table (key_commands.cc
// before the effective table), written out by hand.
struct Baseline {
  int32_t vk;
  uint32_t mods;
  Command command;
  int space;
  bool reserved;
};

constexpr Baseline kToday[] = {
    {'T', kC, Command::kNewTab, 0, true},
    {'W', kC, Command::kCloseTab, 0, true},
    {'T', kC | kS, Command::kReopenClosedTab, 0, true},
    {'N', kC, Command::kNewWindow, 0, true},
    {'W', kC | kS, Command::kCloseWindow, 0, true},
    {'L', kC, Command::kFocusAddressBar, 0, false},
    {'R', kC, Command::kReload, 0, false},
    {kF5, 0, Command::kReload, 0, false},
    {kF11, 0, Command::kToggleFullscreen, 0, false},
    {'D', kC, Command::kBookmarkTab, 0, false},
    {'J', kC, Command::kDownloads, 0, false},
    {'H', kC, Command::kShowHistory, 0, false},
    {kLeft, kA, Command::kBack, 0, false},
    {kRight, kA, Command::kForward, 0, false},
    {'1', kC, Command::kSelectSpace, 0, true},
    {'2', kC, Command::kSelectSpace, 1, true},
    {'3', kC, Command::kSelectSpace, 2, true},
    {'4', kC, Command::kSelectSpace, 3, true},
    {'5', kC, Command::kSelectSpace, 4, true},
    {'6', kC, Command::kSelectSpace, 5, true},
    {'7', kC, Command::kSelectSpace, 6, true},
    {'8', kC, Command::kSelectSpace, 7, true},
    {'9', kC, Command::kSelectSpace, 8, true},
    {kLeft, kC | kA, Command::kPreviousSpace, 0, true},
    {kRight, kC | kA, Command::kNextSpace, 0, true},
    {kPageUp, kC | kA, Command::kPreviousSpace, 0, true},
    {kPageDown, kC | kA, Command::kNextSpace, 0, true},
    {'Q', kC, Command::kQuit, 0, true},
    {kComma, kC, Command::kOpenSettings, 0, false},
    {'N', kC | kS, Command::kNewIncognitoWindow, 0, true},
    {'N', kC | kA, Command::kNewIncognitoSpace, 0, true},
    {'O', kC | kS, Command::kInert, 0, false},
    {'A', kC | kS, Command::kTabSearch, 0, false},
    {'L', kC | kS, Command::kToggleBalancedLayout, 0, false},
    {'S', kC, Command::kToggleSidebar, 0, false},
    {'R', kC | kA, Command::kToggleReaderView, 0, false},
    {kF12, 0, Command::kToggleDevTools, 0, false},
    {'I', kC | kS, Command::kDevTools, 0, false},
    {kBackslash, kC | kS, Command::kSplitWithNewTab, 0, false},
    {kPageDown, kC, Command::kNextTab, 0, true},
    {kTab, kC, Command::kNextTab, 0, true},
    {kPageUp, kC, Command::kPreviousTab, 0, true},
    {kTab, kC | kS, Command::kPreviousTab, 0, true},
};

using ChordSet = std::set<std::pair<int32_t, uint32_t>>;

ChordSet Declared(const ShortcutTable& table) {
  ChordSet chords;
  for (const PhiShellChord& chord : table.ReservedChords()) {
    EXPECT_TRUE(chords.insert({chord.vk, chord.modifiers}).second)
        << "declared twice: vk " << chord.vk << " mods " << chord.modifiers;
  }
  return chords;
}

ChordSet TodaysReservedSet() {
  ChordSet chords;
  for (const Baseline& row : kToday) {
    if (row.reserved) {
      chords.insert({row.vk, row.mods});
    }
  }
  return chords;
}

void ExpectToday(const ShortcutTable& table) {
  for (const Baseline& row : kToday) {
    KeyCommand got{Command::kQuit, -1};
    ASSERT_TRUE(table.MapChord(row.vk, row.mods, &got))
        << "vk " << row.vk << " mods " << row.mods;
    EXPECT_EQ(row.command, got.command) << "vk " << row.vk;
    EXPECT_EQ(row.space, got.space_index) << "vk " << row.vk;
  }
  EXPECT_EQ(25u, TodaysReservedSet().size());
  EXPECT_EQ(TodaysReservedSet(), Declared(table));
}

// With no override the table answers as the fixed table did.
TEST(ShortcutTableTest, WithNoOverrideEveryKeyAnswersAsToday) {
  ExpectToday(ShortcutTable());
}

// Chromium's rows change nothing until a command is moved: Ctrl+F4 and the
// other keys Chromium binds stay Chromium's, none is declared.
TEST(ShortcutTableTest, ChromiumsRowsAloneChangeNothing) {
  const ShortcutTable table(LinuxRows());
  ExpectToday(table);
  KeyCommand got{Command::kQuit, 0};
  EXPECT_FALSE(table.MapChord(kF4, kC, &got));      // IDC_CLOSE_TAB
  EXPECT_FALSE(table.MapChord(kF4, kA, &got));      // IDC_CLOSE_WINDOW
  EXPECT_FALSE(table.MapChord(kVkClose, 0, &got));  // IDC_CLOSE_TAB
  EXPECT_FALSE(table.MapChord('D', kA, &got));      // IDC_FOCUS_LOCATION
  EXPECT_FALSE(table.MapChord('F', kC, &got));      // IDC_FIND
  EXPECT_FALSE(table.MapChord(kBrowserRefresh, 0, &got));
}

ShortcutOverride Custom(int32_t vk, uint32_t mods) {
  return {ShortcutOverride::Kind::kCustom, {vk, mods}};
}
ShortcutOverride Disabled() {
  return {ShortcutOverride::Kind::kDisabled, {0, 0}};
}

ChordSet AsSet(const std::vector<PhiShellChord>& chords) {
  ChordSet set;
  for (const PhiShellChord& chord : chords) {
    set.insert({chord.vk, chord.modifiers});
  }
  return set;
}

KeyCommand Map(const ShortcutTable& table, int32_t vk, uint32_t mods) {
  KeyCommand got{Command::kChromiumCommand, -1, -1};
  EXPECT_TRUE(table.MapChord(vk, mods, &got)) << "vk " << vk << " " << mods;
  return got;
}

bool Maps(const ShortcutTable& table, int32_t vk, uint32_t mods) {
  return table.MapChord(vk, mods, nullptr);
}

// The three states (Mac ShortcutConfiguration.swift:8-33): no
// override is the default key and its aliases, disabled is no key, custom
// is exactly one key.
TEST(ShortcutTableTest, ACommandHasItsDefaultsNoKeyOrExactlyItsCustomKey) {
  ShortcutTable table(LinuxRows());
  EXPECT_EQ(AsSet(table.KeysOf(kCommandIdReload)),
            (ChordSet{{'R', kC}, {kF5, 0}, {kBrowserRefresh, 0}}));
  table.SetOverrides({{kCommandIdReload, Disabled()}});
  EXPECT_TRUE(table.KeysOf(kCommandIdReload).empty());
  table.SetOverrides({{kCommandIdReload, Custom('R', kC | kA | kS)}});
  EXPECT_EQ(AsSet(table.KeysOf(kCommandIdReload)),
            (ChordSet{{'R', kC | kA | kS}}));
  EXPECT_EQ(Command::kReload, Map(table, 'R', kC | kA | kS).command);
}

// Mac Preferences/Shortcuts/README.md:537-547: a custom key replaces every
// alias, the client's (F5) and Chromium's (Ctrl+F4); disabling clears them;
// restoring brings them back.
TEST(ShortcutTableTest, ACustomKeyReplacesEveryAliasAndRestoringBringsThem) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdReload, Custom('E', kC | kA)}});
  EXPECT_EQ(Command::kReload, Map(table, 'E', kC | kA).command);
  // The old keys run nothing now: F5 is the client's alias, Ctrl+R, F5 and
  // the keyboard's refresh key are Chromium's keys of the same command.
  EXPECT_EQ(Command::kInert, Map(table, kF5, 0).command);
  EXPECT_EQ(Command::kInert, Map(table, 'R', kC).command);
  EXPECT_EQ(Command::kInert, Map(table, kBrowserRefresh, 0).command);
  table.SetOverrides({{kCommandIdNextTab, Disabled()}});
  EXPECT_TRUE(table.KeysOf(kCommandIdNextTab).empty());
  EXPECT_EQ(Command::kInert, Map(table, kTab, kC).command);
  EXPECT_EQ(Command::kInert, Map(table, kPageDown, kC).command);
  table.SetOverrides({});
  EXPECT_EQ(AsSet(table.KeysOf(kCommandIdNextTab)),
            (ChordSet{{kTab, kC}, {kPageDown, kC}}));
  ExpectToday(table);
  EXPECT_FALSE(Maps(table, kBrowserRefresh, 0));  // Chromium's again.
}

// Mac Shortcuts+Custom.swift:401-413: recording the default key is
// no override, so the alias comes back with it.
TEST(ShortcutTableTest, ACustomKeyEqualToTheDefaultIsNoOverride) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides(
      {{kCommandIdReload, Custom('R', kC)}, {kIdcFind, Custom('F', kC)}});
  EXPECT_TRUE(table.overrides().empty());
  EXPECT_EQ(Command::kReload, Map(table, kF5, 0).command);
  // The alias is no default: F5 alone is a custom key.
  table.SetOverrides({{kCommandIdReload, Custom(kF5, 0)}});
  EXPECT_EQ(1u, table.overrides().size());
  EXPECT_FALSE(Maps(table, 'R', kC) &&
               Map(table, 'R', kC).command == Command::kReload);
}

// Mac Preferences/Shortcuts/README.md:296-301, Shortcuts+Custom.swift:161,
// :668-682: Quit
// and the editing commands are not the user's to change, but their keys
// stay in the owner lookup.
TEST(ShortcutTableTest, QuitAndTheEditingKeysCannotChangeButStayOwners) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdQuit, Disabled()},
                      {50150, Custom('C', kC | kA)},
                      {50154, Disabled()}});
  EXPECT_TRUE(table.overrides().empty());
  EXPECT_EQ(Command::kQuit, Map(table, 'Q', kC).command);
  EXPECT_EQ(std::vector<int>{kCommandIdQuit}, table.OwnersOf({'Q', kC}));
  const struct {
    int id;
    PhiShellChord key;
  } editing[] = {
      {50154, {'Z', kC}},      {50155, {'Z', kC | kS}}, {50155, {'Y', kC}},
      {50151, {'X', kC}},      {50150, {'C', kC}},      {50152, {'V', kC}},
      {50157, {'V', kC | kS}}, {50156, {'A', kC}},
  };
  for (const auto& row : editing) {
    EXPECT_EQ(std::vector<int>{row.id}, table.OwnersOf(row.key)) << row.id;
    // The page edits: never the client's key.
    EXPECT_FALSE(Maps(table, row.key.vk, row.key.modifiers)) << row.id;
  }
  // A command recorded on an editing key conflicts with it.
  table.SetOverrides({{kCommandIdReload, Custom('C', kC)}});
  EXPECT_EQ((std::vector<int>{kCommandIdReload, 50150}),
            table.OwnersOf({'C', kC}));
}

// Mac Shortcuts.swift:18-161: the ids are Mac's, and each of the
// nine Space keys is a command of its own.
TEST(ShortcutTableTest, CommandIdsAreMacsAndEachSpaceKeyIsACommand) {
  ShortcutTable table;
  EXPECT_EQ(std::vector<int>{34014}, table.OwnersOf({'T', kC}));
  EXPECT_EQ(std::vector<int>{90000}, table.OwnersOf({'S', kC}));
  EXPECT_EQ(std::vector<int>{90032}, table.OwnersOf({'L', kC | kS}));
  EXPECT_EQ(std::vector<int>{90023}, table.OwnersOf({'N', kC | kA}));
  for (int i = 0; i < 9; ++i) {
    EXPECT_EQ(std::vector<int>{90010 + i}, table.OwnersOf({'1' + i, kC}));
  }
  table.SetOverrides({{90012, Custom('3', kC | kA)}});
  const KeyCommand moved = Map(table, '3', kC | kA);
  EXPECT_EQ(Command::kSelectSpace, moved.command);
  EXPECT_EQ(2, moved.space_index);
  EXPECT_FALSE(Maps(table, '3', kC));
  EXPECT_EQ(1, Map(table, '2', kC).space_index);
  EXPECT_EQ(3, Map(table, '4', kC).space_index);
}

// Copy URL is a row with Mac's id and no default key; a key given
// to it is its own.
TEST(ShortcutTableTest, CopyUrlHasARowAndNoDefaultKey) {
  ShortcutTable table(LinuxRows());
  EXPECT_TRUE(table.KeysOf(kCommandIdCopyUrl).empty());
  table.SetOverrides({{kCommandIdCopyUrl, Custom('U', kC | kS)}});
  EXPECT_EQ(1u, table.overrides().size());
  EXPECT_EQ(Command::kCopyUrl, Map(table, 'U', kC | kS).command);
}

// The key a recorded one is compared with (Mac Shortcuts+Custom.swift:
// 405-408): the command's own first key, whatever the overrides say.
TEST(ShortcutTableTest, TheDefaultKeyOfACommand) {
  ShortcutTable table({Row(kIdcFind, 'F', kC), Row(kIdcFind, 'G', kC | kA)});
  const auto is = [&table](int id, int32_t vk, uint32_t modifiers) {
    const std::optional<PhiShellChord> key = table.DefaultKeyOf(id);
    return key && key->vk == vk && key->modifiers == modifiers;
  };
  EXPECT_TRUE(is(kIdcNewTab, 'T', kC));
  EXPECT_TRUE(is(kIdcReload, 'R', kC));
  EXPECT_TRUE(is(kCommandIdQuit, 'Q', kC));
  EXPECT_TRUE(is(kIdcFind, 'F', kC));
  EXPECT_FALSE(table.DefaultKeyOf(kCommandIdCopyUrl));
  EXPECT_FALSE(table.DefaultKeyOf(kIdcSavePage));  // Not in the rows.
  table.SetOverrides({{kIdcNewTab, {ShortcutOverride::Kind::kDisabled, {}}}});
  EXPECT_TRUE(is(kIdcNewTab, 'T', kC));
}

// Mac Preferences/Shortcuts/README.md:198-200: F12 is Chromium's
// built-in toggle and stays when Open DevTools moves; it cannot change.
TEST(ShortcutTableTest, F12StaysWhenOpenDevToolsChanges) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdDevTools, Disabled()},
                      {kCommandIdToggleDevTools, Custom(kF12, kC)}});
  EXPECT_EQ(1u, table.overrides().size());
  EXPECT_EQ(Command::kToggleDevTools, Map(table, kF12, 0).command);
  EXPECT_FALSE(Maps(table, kF12, kC));
  EXPECT_EQ(std::vector<int>{kCommandIdToggleDevTools},
            table.OwnersOf({kF12, 0}));
}

// Quit and F12 cannot change (Mac Shortcuts+Custom.swift:161,
// Preferences/Shortcuts/README.md:198-200): a command given their key does
// not take it from them, whatever its id.
TEST(ShortcutTableTest, AFixedKeyStaysWithItsCommand) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides(
      {{kCommandIdBack, Custom('Q', kC)}, {kCommandIdReload, Custom(kF12, 0)}});
  EXPECT_EQ(Command::kQuit, Map(table, 'Q', kC).command);
  EXPECT_EQ(Command::kToggleDevTools, Map(table, kF12, 0).command);
  EXPECT_EQ(1u, Declared(table).count({'Q', kC}));
}

// A key of a client command and of a Chromium command is the
// client's (Mac CommandDispatcher.swift:444-459: Phi's bindings come before
// Chromium's hidden accelerators); of two client commands, the smaller id
// takes it (a choice: Mac keeps one command for a key, :70-77, and resolves
// equivalent bindings so, :539-546).
TEST(ShortcutTableTest, AClientCommandWinsAndOfTwoTheSmallerIdWins) {
  ShortcutTable table(LinuxRows());
  // Save Page's default and a Chromium command given the same key: the
  // sidebar's.
  table.SetOverrides({{kIdcFind, Custom('S', kC)}});
  EXPECT_EQ(Command::kToggleSidebar, Map(table, 'S', kC).command);
  // Downloads (40012) recorded on New Tab's key (34014): New Tab keeps it.
  table.SetOverrides({{kCommandIdDownloads, Custom('T', kC)}});
  EXPECT_EQ(Command::kNewTab, Map(table, 'T', kC).command);
  // New Tab recorded on Downloads' key: New Tab takes it from Downloads.
  table.SetOverrides({{kCommandIdNewTab, Custom('J', kC)}});
  EXPECT_EQ(Command::kNewTab, Map(table, 'J', kC).command);
  // Once Save Page has a key of its own, Ctrl+S is still the sidebar's and
  // the new key runs Save Page.
  table.SetOverrides({{kIdcSavePage, Custom('S', kC | kA)}});
  EXPECT_EQ(Command::kToggleSidebar, Map(table, 'S', kC).command);
  const KeyCommand save = Map(table, 'S', kC | kA);
  EXPECT_EQ(Command::kChromiumCommand, save.command);
  EXPECT_EQ(kIdcSavePage, save.chromium_id);
  // A command's key wins over the inert Ctrl+Shift+O.
  table.SetOverrides({{kCommandIdTabSearch, Custom('O', kC | kS)}});
  EXPECT_EQ(Command::kTabSearch, Map(table, 'O', kC | kS).command);
}

// A reserved command is reserved on its new key; a
// command that is not reserved declares a new key that Chromium reserves,
// or Chromium's reserved path runs its own command first.
TEST(ShortcutTableTest, TheReservedPropertyFollowsTheCommand) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdNewTab, Custom('T', kC | kA)},
                      {kCommandIdDownloads, Custom('T', kC)},
                      {kCommandIdShowHistory, Custom('H', kC | kA)}});
  const ChordSet declared = Declared(table);
  EXPECT_EQ(1u, declared.count({'T', kC | kA}));  // New Tab's new key.
  EXPECT_EQ(1u, declared.count({'T', kC}));       // Chromium reserves it.
  EXPECT_EQ(Command::kDownloads, Map(table, 'T', kC).command);
  EXPECT_EQ(0u, declared.count({'H', kC | kA}));  // Neither reserves it.
  EXPECT_EQ(0u, declared.count({'J', kC}));
}

// Windows phi_keyboard_accelerators.cc:444-452: a
// default key Chromium reserves stays declared and runs nothing once its
// command moved, Chromium's twins too; a command recorded there later runs.
TEST(ShortcutTableTest, AMovedReservedDefaultIsADeadKey) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdCloseTab, Custom('W', kC | kA)}});
  ChordSet declared = Declared(table);
  for (const PhiShellChord key :
       {PhiShellChord{'W', kC}, PhiShellChord{kF4, kC},
        PhiShellChord{kVkClose, 0}}) {
    EXPECT_EQ(1u, declared.count({key.vk, key.modifiers})) << key.vk;
    EXPECT_EQ(Command::kInert, Map(table, key.vk, key.modifiers).command)
        << key.vk;
  }
  EXPECT_EQ(Command::kCloseTab, Map(table, 'W', kC | kA).command);
  EXPECT_EQ(1u, declared.count({'W', kC | kA}));
  // Ctrl+Tab is Chromium's IDC_CYCLE_TO_NEXT_TAB, reserved: dead too.
  table.SetOverrides({{kCommandIdNextTab, Disabled()}});
  declared = Declared(table);
  EXPECT_EQ(1u, declared.count({kTab, kC}));
  EXPECT_EQ(1u, declared.count({kPageDown, kC}));
  EXPECT_EQ(Command::kInert, Map(table, kTab, kC).command);
  // A command recorded on the dead key runs.
  table.SetOverrides({{kCommandIdCloseTab, Custom('W', kC | kA)},
                      {kCommandIdSplitWithNewTab, Custom('W', kC)}});
  EXPECT_EQ(Command::kSplitWithNewTab, Map(table, 'W', kC).command);
  EXPECT_EQ(1u, Declared(table).count({'W', kC}));
}

// A key the client declared but Chromium does
// not reserve is the page's once its command moved; the page and Chromium
// get it as if the client had no table (Ctrl+2 selects the second tab).
TEST(ShortcutTableTest, AClientReservedKeyChromiumLeavesGoesBackToThePage) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdSelectSpace0 + 1, Custom('2', kC | kA)},
                      {kCommandIdNewIncognitoSpace, Disabled()},
                      {kCommandIdNextSpace, Custom('M', kC | kA)}});
  const ChordSet declared = Declared(table);
  for (const PhiShellChord key :
       {PhiShellChord{'2', kC}, PhiShellChord{'N', kC | kA},
        PhiShellChord{kRight, kC | kA}, PhiShellChord{kPageDown, kC | kA}}) {
    EXPECT_EQ(0u, declared.count({key.vk, key.modifiers})) << key.vk;
    EXPECT_FALSE(Maps(table, key.vk, key.modifiers)) << key.vk;
  }
  EXPECT_EQ(1u, declared.count({'2', kC | kA}));
  EXPECT_EQ(1u, declared.count({'M', kC | kA}));
  EXPECT_EQ(1u, declared.count({'1', kC}));
}

// Mac Preferences/Shortcuts/README.md:505, :537-547: an old key that is not
// reserved goes to the page first; one Chromium binds to the moved command
// is then taken and runs nothing; any other is Chromium's (Save Page on
// Ctrl+S) or nobody's.
TEST(ShortcutTableTest, AnOldPageFirstKeyIsTakenOnlyWhenItIsATwin) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kCommandIdShowHistory, Custom('H', kC | kA)},
                      {kCommandIdToggleSidebar, Custom('S', kC | kA)},
                      {kCommandIdSplitWithNewTab, Disabled()},
                      {kCommandIdToggleBalancedLayout, Disabled()},
                      {kCommandIdFocusAddressBar, Custom('L', kC | kA)}});
  const ChordSet declared = Declared(table);
  // Twins: taken after the page, never declared.
  for (const PhiShellChord key :
       {PhiShellChord{'H', kC}, PhiShellChord{'L', kC},
        PhiShellChord{'D', kA}}) {
    EXPECT_EQ(Command::kInert, Map(table, key.vk, key.modifiers).command)
        << key.vk;
    EXPECT_EQ(0u, declared.count({key.vk, key.modifiers})) << key.vk;
  }
  // Another Chromium command, or none: not the client's.
  EXPECT_FALSE(Maps(table, 'S', kC));              // IDC_SAVE_PAGE
  EXPECT_FALSE(Maps(table, 'L', kC | kS));         // vertical tabs
  EXPECT_FALSE(Maps(table, kBackslash, kC | kS));  // unused
  EXPECT_EQ(0u, declared.count({'S', kC}));
}

// A Chromium command given a key is the client's to run
// there; its own keys are old keys as the client's are.
TEST(ShortcutTableTest, AChromiumCommandRunsOnItsNewKeyAndItsOldKeysStop) {
  ShortcutTable table(LinuxRows());
  table.SetOverrides({{kIdcFind, Custom('F', kC | kS)}});
  const KeyCommand find = Map(table, 'F', kC | kS);
  EXPECT_EQ(Command::kChromiumCommand, find.command);
  EXPECT_EQ(kIdcFind, find.chromium_id);
  EXPECT_EQ(Command::kInert, Map(table, 'F', kC).command);
  const ChordSet declared = Declared(table);
  EXPECT_EQ(0u, declared.count({'F', kC | kS}));
  EXPECT_EQ(0u, declared.count({'F', kC}));
  EXPECT_EQ(AsSet(table.KeysOf(kIdcFind)), (ChordSet{{'F', kC | kS}}));
  // On a key Chromium reserves (New Tab moved away) the key is declared.
  table.SetOverrides(
      {{kCommandIdNewTab, Custom('T', kC | kA)}, {kIdcFind, Custom('T', kC)}});
  EXPECT_EQ(kIdcFind, Map(table, 'T', kC).chromium_id);
  EXPECT_EQ(1u, Declared(table).count({'T', kC}));
  // Disabled: every old key stops.
  table.SetOverrides({{kIdcSavePage, Disabled()}});
  EXPECT_TRUE(table.KeysOf(kIdcSavePage).empty());
  EXPECT_EQ(Command::kToggleSidebar, Map(table, 'S', kC).command);
  table.SetOverrides(
      {{kIdcSavePage, Disabled()}, {kCommandIdToggleSidebar, Disabled()}});
  EXPECT_EQ(Command::kInert, Map(table, 'S', kC).command);
}

// Shell interface rule 67: the exported rows as the framework writes them.
TEST(ShortcutTableTest, ParsesTheExportedRows) {
  const std::vector<ChromiumAccelerator> rows = ParseChromiumAccelerators(
      R"([{"command":34014,"vk":84,"ctrl":true,"shift":false,"alt":false,)"
      R"("reserved":true},)"
      R"({"command":33000,"vk":37,"ctrl":false,"shift":false,"alt":true,)"
      R"("reserved":false}])");
  ASSERT_EQ(2u, rows.size());
  EXPECT_EQ(34014, rows[0].command);
  EXPECT_EQ('T', rows[0].chord.vk);
  EXPECT_EQ(kC, rows[0].chord.modifiers);
  EXPECT_TRUE(rows[0].reserved);
  EXPECT_EQ(33000, rows[1].command);
  EXPECT_EQ(kLeft, rows[1].chord.vk);
  EXPECT_EQ(kA, rows[1].chord.modifiers);
  EXPECT_FALSE(rows[1].reserved);
}

// A text that is no array gives no row; a row without its members is left
// out, the others stay.
TEST(ShortcutTableTest, LeavesOutWhatIsNotARow) {
  EXPECT_TRUE(ParseChromiumAccelerators("").empty());
  EXPECT_TRUE(ParseChromiumAccelerators("{}").empty());
  EXPECT_TRUE(ParseChromiumAccelerators("[1,").empty());
  const std::vector<ChromiumAccelerator> rows = ParseChromiumAccelerators(
      R"([1,{"command":34014,"vk":84},)"
      R"({"command":"x","vk":84,"ctrl":true,"shift":false,"alt":false,)"
      R"("reserved":true},)"
      R"({"command":37000,"vk":70,"ctrl":true,"shift":false,"alt":false,)"
      R"("reserved":false}])");
  ASSERT_EQ(1u, rows.size());
  EXPECT_EQ(37000, rows[0].command);
}

}  // namespace
}  // namespace phi_client
