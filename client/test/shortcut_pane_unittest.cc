// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shortcut_pane.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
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

const SettingsShortcutGroup* GroupOf(
    const std::vector<SettingsShortcutGroup>& groups,
    const std::string& id) {
  for (const SettingsShortcutGroup& group : groups) {
    if (group.id == id) {
      return &group;
    }
  }
  return nullptr;
}

const SettingsShortcutRow* RowOf(
    const std::vector<SettingsShortcutGroup>& groups,
    int command_id) {
  for (const SettingsShortcutGroup& group : groups) {
    for (const SettingsShortcutRow& row : group.rows) {
      if (row.command_id == command_id) {
        return &row;
      }
    }
  }
  return nullptr;
}

std::vector<int> IdsOf(const SettingsShortcutGroup& group) {
  std::vector<int> ids;
  ids.reserve(group.rows.size());
  for (const SettingsShortcutRow& row : group.rows) {
    ids.push_back(row.command_id);
  }
  return ids;
}

ShortcutOverride Custom(int32_t vk, uint32_t modifiers) {
  ShortcutOverride custom;
  custom.kind = ShortcutOverride::Kind::kCustom;
  custom.key = {vk, modifiers};
  return custom;
}

ShortcutOverride Disabled() {
  return {};
}

SettingsKeycap Cap(int vk, bool ctrl, bool shift, bool alt, std::string key) {
  SettingsKeycap keycap;
  keycap.vk = vk;
  keycap.ctrl = ctrl;
  keycap.shift = shift;
  keycap.alt = alt;
  keycap.key = std::move(key);
  return keycap;
}

TEST(ShortcutPaneTest, TheGroupsAndRowsFollowMacsOrderWithoutAnyOverride) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {});

  std::vector<std::string> ids;
  ids.reserve(groups.size());
  for (const SettingsShortcutGroup& group : groups) {
    ids.push_back(group.id);
  }
  EXPECT_EQ(ids,
            (std::vector<std::string>{"app", "file", "edit", "view", "history",
                                      "bookmarks", "window", "tab", "spaces"}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "app")), (std::vector<int>{40015}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "file")),
            (std::vector<int>{34014, 34000, 34001, 90023, 34028, 39001, 34012,
                              34015}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "edit")), (std::vector<int>{90020}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "view")),
            (std::vector<int>{33002, 40004, 90000, 90032, 90021, 34030}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "history")),
            (std::vector<int>{33000, 33001, 40010}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "bookmarks")), (std::vector<int>{35000}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "window")), (std::vector<int>{40012}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "tab")),
            (std::vector<int>{90030, 34016, 34017, 52500}));
  EXPECT_EQ(IdsOf(*GroupOf(groups, "spaces")),
            (std::vector<int>{90005, 90006}));
}

TEST(ShortcutPaneTest, FixedCommandsHaveNoRow) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {"A", "B"});
  EXPECT_EQ(RowOf(groups, kCommandIdQuit), nullptr);
  EXPECT_EQ(RowOf(groups, kCommandIdToggleDevTools), nullptr);
}

TEST(ShortcutPaneTest, CopyUrlHasARowAndNoDefaultKey) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdCopyUrl);
  ASSERT_NE(row, nullptr);
  EXPECT_FALSE(row->key.has_value());
  EXPECT_TRUE(row->aliases.empty());
  EXPECT_FALSE(row->overridden);
}

TEST(ShortcutPaneTest, TheMainKeyIsFirstAndTheOthersAreAliases) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdReload);
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(row->key, std::make_optional(Cap('R', true, false, false, "R")));
  EXPECT_EQ(
      row->aliases,
      (std::vector<SettingsKeycap>{Cap(0x74, false, false, false, "F5")}));
  EXPECT_FALSE(row->overridden);
}

TEST(ShortcutPaneTest, AliasesIncludeChromiumsKeysOfTheSameCommandSorted) {
  ShortcutTable table({{kCommandIdCloseTab, {0x73, kC}, true},  // Ctrl+F4
                       {kCommandIdCloseTab, {'W', kC}, true}});
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(table, {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdCloseTab);
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(row->key, std::make_optional(Cap('W', true, false, false, "W")));
  EXPECT_EQ(row->aliases,
            (std::vector<SettingsKeycap>{Cap(0x73, true, false, false, "F4")}));
}

TEST(ShortcutPaneTest, AliasesAreSortedByTheirKeyText) {
  // Chromium binds Alt+F4 and Ctrl+F4 to Close Window, which has Ctrl+Shift+W.
  ShortcutTable table({{kCommandIdCloseWindow, {0x73, kA}, true},
                       {kCommandIdCloseWindow, {0x73, kC}, true}});
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(table, {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdCloseWindow);
  ASSERT_NE(row, nullptr);
  ASSERT_EQ(row->aliases.size(), 2u);
  // "Alt+F4" sorts before "Ctrl+F4".
  EXPECT_EQ(row->aliases[0], Cap(0x73, false, false, true, "F4"));
  EXPECT_EQ(row->aliases[1], Cap(0x73, true, false, false, "F4"));
}

TEST(ShortcutPaneTest, ACustomKeyIsTheOnlyKeyAndMarksTheRowOverridden) {
  ShortcutTable table;
  table.SetOverrides({{kCommandIdReload, Custom('E', kC | kA)}});
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(table, {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdReload);
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(row->key, std::make_optional(Cap('E', true, false, true, "E")));
  EXPECT_TRUE(row->aliases.empty());
  EXPECT_TRUE(row->overridden);
}

TEST(ShortcutPaneTest, ADisabledCommandHasNoKeyAndStaysOverridden) {
  ShortcutTable table;
  table.SetOverrides({{kCommandIdReload, Disabled()}});
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(table, {});
  const SettingsShortcutRow* row = RowOf(groups, kCommandIdReload);
  ASSERT_NE(row, nullptr);
  EXPECT_FALSE(row->key.has_value());
  EXPECT_TRUE(row->aliases.empty());
  EXPECT_TRUE(row->overridden);
}

TEST(ShortcutPaneTest, NoSpaceRowsWithoutListedSpaces) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {});
  EXPECT_EQ(RowOf(groups, kCommandIdSelectSpace0), nullptr);
}

TEST(ShortcutPaneTest, ThreeSpacesGiveThreeRowsWithTheirNamesInOrder) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {"Work", "Home", "Incognito 1"});
  const SettingsShortcutGroup* spaces = GroupOf(groups, "spaces");
  ASSERT_NE(spaces, nullptr);
  EXPECT_EQ(IdsOf(*spaces),
            (std::vector<int>{90005, 90006, 90010, 90011, 90012}));
  EXPECT_EQ(spaces->rows[2].space_name, "Work");
  EXPECT_EQ(spaces->rows[3].space_name, "Home");
  EXPECT_EQ(spaces->rows[4].space_name, "Incognito 1");
  EXPECT_EQ(spaces->rows[2].key,
            std::make_optional(Cap('1', true, false, false, "1")));
  EXPECT_TRUE(spaces->rows[0].space_name.empty());
}

TEST(ShortcutPaneTest, NoMoreThanNineSpaceRows) {
  std::vector<std::string> names;
  names.reserve(12);
  for (int i = 0; i < 12; ++i) {
    names.push_back("Space " + std::to_string(i));
  }
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), names);
  const SettingsShortcutGroup* spaces = GroupOf(groups, "spaces");
  ASSERT_NE(spaces, nullptr);
  EXPECT_EQ(spaces->rows.size(), 2u + 9u);
  EXPECT_EQ(spaces->rows.back().command_id, kCommandIdSelectSpace0 + 8);
  EXPECT_EQ(spaces->rows.back().space_name, "Space 8");
}

TEST(ShortcutPaneTest, KeyNamesOfLettersDigitsAndFunctionKeys) {
  EXPECT_EQ(KeycapOf({'A', 0}).key, "A");
  EXPECT_EQ(KeycapOf({'Z', 0}).key, "Z");
  EXPECT_EQ(KeycapOf({'0', 0}).key, "0");
  EXPECT_EQ(KeycapOf({'9', 0}).key, "9");
  EXPECT_EQ(KeycapOf({0x70, 0}).key, "F1");
  EXPECT_EQ(KeycapOf({0x7B, 0}).key, "F12");
  EXPECT_EQ(KeycapOf({0x87, 0}).key, "F24");
}

TEST(ShortcutPaneTest, KeyNamesOfTheNamedKeys) {
  const std::pair<int, const char*> named[] = {
      {0x25, "Left"},   {0x27, "Right"},     {0x26, "Up"},
      {0x28, "Down"},   {0x24, "Home"},      {0x23, "End"},
      {0x21, "PageUp"}, {0x22, "PageDown"},  {0x20, "Space"},
      {0x0D, "Enter"},  {0x08, "Backspace"}, {0x2E, "Delete"},
      {0x2D, "Insert"}, {0x09, "Tab"},
  };
  for (const auto& [vk, name] : named) {
    EXPECT_EQ(KeycapOf({vk, 0}).key, name) << vk;
  }
}

TEST(ShortcutPaneTest, KeyNamesOfPunctuationAreTheUsKeysOwnCharacter) {
  const std::pair<int, const char*> punctuation[] = {
      {0xBC, ","}, {0xBD, "-"}, {0xBB, "="}, {0xDC, "\\"},
      {0xDB, "["}, {0xDD, "]"}, {0xBA, ";"}, {0xDE, "'"},
      {0xBF, "/"}, {0xBE, "."}, {0xC0, "`"},
  };
  for (const auto& [vk, name] : punctuation) {
    EXPECT_EQ(KeycapOf({vk, 0}).key, name) << vk;
  }
}

TEST(ShortcutPaneTest, AKeyWithNoNameIsKeyAndItsCode) {
  EXPECT_EQ(KeycapOf({0xA6, 0}).key, "Key166");
  EXPECT_EQ(KeycapOf({0x1B, 0}).key, "Key27");
}

TEST(ShortcutPaneTest, ModifiersBecomeFlags) {
  const SettingsKeycap keycap = KeycapOf({'N', kC | kS | kA});
  EXPECT_EQ(keycap, Cap('N', true, true, true, "N"));
  EXPECT_EQ(KeycapOf({'N', 0}), Cap('N', false, false, false, "N"));
  EXPECT_EQ(KeycapOf({'N', kS}), Cap('N', false, true, false, "N"));
}

TEST(ShortcutPaneTest, ACommandHasARowOrNot) {
  const std::vector<SettingsShortcutGroup> groups =
      BuildShortcutGroups(ShortcutTable(), {"Work"});
  EXPECT_TRUE(HasShortcutRow(groups, kCommandIdNewTab));
  EXPECT_TRUE(HasShortcutRow(groups, kCommandIdCopyUrl));
  EXPECT_TRUE(HasShortcutRow(groups, kCommandIdSelectSpace0));
  EXPECT_FALSE(HasShortcutRow(groups, kCommandIdSelectSpace0 + 1));
  EXPECT_FALSE(HasShortcutRow(groups, kCommandIdQuit));
  EXPECT_FALSE(HasShortcutRow(groups, kCommandIdToggleDevTools));
  EXPECT_FALSE(HasShortcutRow(groups, 0));
}

}  // namespace
}  // namespace phi_client
