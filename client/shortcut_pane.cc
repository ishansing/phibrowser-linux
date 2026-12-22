// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shortcut_pane.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"

namespace phi_client {

namespace {

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::PhiShellChord;

// Mac lists "Go to Space" rows for the nine Spaces the number keys reach.
constexpr size_t kMaxSpaceRows = 9;

struct NamedKey {
  int vk;
  const char* name;
};

// The keys with a word or a character of their own (Windows virtual key
// codes). The text matches the Linux menus' (app_menu.cc).
constexpr NamedKey kNamedKeys[] = {
    {0x08, "Backspace"}, {0x09, "Tab"},      {0x0D, "Enter"}, {0x20, "Space"},
    {0x21, "PageUp"},    {0x22, "PageDown"}, {0x23, "End"},   {0x24, "Home"},
    {0x25, "Left"},      {0x26, "Up"},       {0x27, "Right"}, {0x28, "Down"},
    {0x2D, "Insert"},    {0x2E, "Delete"},   {0xBA, ";"},     {0xBB, "="},
    {0xBC, ","},         {0xBD, "-"},        {0xBE, "."},     {0xBF, "/"},
    {0xC0, "`"},         {0xDB, "["},        {0xDC, "\\"},    {0xDD, "]"},
    {0xDE, "'"},
};

std::string KeyName(int vk) {
  if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
    return std::string(1, static_cast<char>(vk));
  }
  if (vk >= 0x70 && vk <= 0x87) {  // VK_F1 to VK_F24.
    return "F" + std::to_string(vk - 0x70 + 1);
  }
  for (const NamedKey& named : kNamedKeys) {
    if (named.vk == vk) {
      return named.name;
    }
  }
  return "Key" + std::to_string(vk);
}

// The text a keycap sorts by: the modifiers in Mac's order (control, option,
// shift: Shortcuts+Custom.swift:607-616), then the key.
std::string SortText(const SettingsKeycap& keycap) {
  std::string text;
  if (keycap.ctrl) {
    text += "Ctrl+";
  }
  if (keycap.alt) {
    text += "Alt+";
  }
  if (keycap.shift) {
    text += "Shift+";
  }
  return text + keycap.key;
}

struct GroupSpec {
  const char* id;
  std::vector<int> commands;
};

// Mac's `commands` then `discoveredCommands` of each group, the client's
// commands only. Quit and the F12 toggle are fixed, and select-tab and
// Chromium's own commands are no rows here.
const std::vector<GroupSpec>& Groups() {
  static const std::vector<GroupSpec> kGroups = {
      {"app", {kCommandIdOpenSettings}},
      {"file",
       {kCommandIdNewTab, kCommandIdNewWindow, kCommandIdNewIncognitoWindow,
        kCommandIdNewIncognitoSpace, kCommandIdReopenClosedTab,
        kCommandIdFocusAddressBar, kCommandIdCloseWindow, kCommandIdCloseTab}},
      {"edit", {kCommandIdCopyUrl}},
      {"view",
       {kCommandIdReload, kCommandIdDevTools, kCommandIdToggleSidebar,
        kCommandIdToggleBalancedLayout, kCommandIdToggleReaderView,
        kCommandIdFullscreen}},
      {"history", {kCommandIdBack, kCommandIdForward, kCommandIdShowHistory}},
      {"bookmarks", {kCommandIdBookmarkTab}},
      {"window", {kCommandIdDownloads}},
      {"tab",
       {kCommandIdSplitWithNewTab, kCommandIdNextTab, kCommandIdPreviousTab,
        kCommandIdTabSearch}},
      {"spaces", {kCommandIdNextSpace, kCommandIdPreviousSpace}},
  };
  return kGroups;
}

SettingsShortcutRow RowOf(const ShortcutTable& table, int id) {
  SettingsShortcutRow row;
  row.command_id = id;
  row.overridden = table.OverrideOf(id) != nullptr;
  const std::vector<PhiShellChord> chords = table.KeysOf(id);
  if (chords.empty()) {
    return row;
  }
  row.key = KeycapOf(chords.front());
  // Mac's detail leaves the main key out of the aliases
  // (ShortcutRecordingSection.swift:18-20).
  for (size_t i = 1; i < chords.size(); ++i) {
    SettingsKeycap alias = KeycapOf(chords[i]);
    if (alias == *row.key || std::find(row.aliases.begin(), row.aliases.end(),
                                       alias) != row.aliases.end()) {
      continue;
    }
    row.aliases.push_back(std::move(alias));
  }
  std::stable_sort(row.aliases.begin(), row.aliases.end(),
                   [](const SettingsKeycap& a, const SettingsKeycap& b) {
                     return SortText(a) < SortText(b);
                   });
  return row;
}

}  // namespace

SettingsKeycap KeycapOf(PhiShellChord chord) {
  SettingsKeycap keycap;
  keycap.vk = chord.vk;
  keycap.ctrl = (chord.modifiers & kShellKeyCtrl) != 0;
  keycap.shift = (chord.modifiers & kShellKeyShift) != 0;
  keycap.alt = (chord.modifiers & kShellKeyAlt) != 0;
  keycap.key = KeyName(chord.vk);
  return keycap;
}

std::vector<SettingsShortcutGroup> BuildShortcutGroups(
    const ShortcutTable& table,
    const std::vector<std::string>& space_names) {
  std::vector<SettingsShortcutGroup> groups;
  for (const GroupSpec& spec : Groups()) {
    SettingsShortcutGroup group;
    group.id = spec.id;
    for (int id : spec.commands) {
      group.rows.push_back(RowOf(table, id));
    }
    if (group.id == "spaces") {
      const size_t count = std::min(space_names.size(), kMaxSpaceRows);
      for (size_t i = 0; i < count; ++i) {
        SettingsShortcutRow row =
            RowOf(table, kCommandIdSelectSpace0 + static_cast<int>(i));
        row.space_name = space_names[i];
        group.rows.push_back(std::move(row));
      }
    }
    groups.push_back(std::move(group));
  }
  return groups;
}

bool HasShortcutRow(const std::vector<SettingsShortcutGroup>& groups, int id) {
  for (const SettingsShortcutGroup& group : groups) {
    for (const SettingsShortcutRow& row : group.rows) {
      if (row.command_id == id) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace phi_client
