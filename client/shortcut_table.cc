// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shortcut_table.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"

namespace phi_client {

namespace {

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using Chord = phi_framework::PhiShellChord;

constexpr uint32_t kCtrl = kShellKeyCtrl;
constexpr Chord kNoKey = {0, 0};

bool Same(Chord a, Chord b) {
  return a.vk == b.vk && a.modifiers == b.modifiers;
}

// A command of the client's default table. `keys` holds the default key
// first, then its alias; kNoKey fills the rest.
struct ClientRow {
  int id;  // Mac's command id; 0 for the inert row, which is no command.
  Command command;
  int space_index;
  // A page never gets the command's key: the Windows client's
  // IsReservedCommand (phi_keyboard_accelerators.cc:167-195) and the two
  // tab-switching commands, whatever key the command has.
  bool reserved;
  // No override: Quit (Mac Shortcuts+Custom.swift:161), the F12 developer
  // tools toggle (Chromium's built-in key, Mac Preferences/Shortcuts/
  // README.md:198-200) and the inert row.
  bool fixed;
  Chord keys[2];
};

// One row per command (Mac's command ids, Shortcuts.swift:18-161).
constexpr ClientRow kClientRows[] = {
    // Mac Cmd+, (Shortcuts.swift:619), Windows Ctrl+, (phi_preferences.cc:
    // 43-44); not on Windows' reserved list, so a page may take it first.
    {kCommandIdOpenSettings,
     Command::kOpenSettings,
     0,
     false,
     false,
     {{kVkOemComma, kCtrl}, kNoKey}},
    {kCommandIdNewTab,
     Command::kNewTab,
     0,
     true,
     false,
     {{kVkT, kCtrl}, kNoKey}},
    {kCommandIdNewWindow,
     Command::kNewWindow,
     0,
     true,
     false,
     {{kVkN, kCtrl}, kNoKey}},
    // Ctrl+Shift+N: a new incognito Phi window (Mac and Windows run
    // IDC_NEW_INCOGNITO_WINDOW). Chromium reserves it (its
    // kReservedCommandIds, so the page never sees it): only a declared
    // chord reaches the client.
    {kCommandIdNewIncognitoWindow,
     Command::kNewIncognitoWindow,
     0,
     true,
     false,
     {{kVkN, kCtrl | kShellKeyShift}, kNoKey}},
    // Ctrl+Alt+N: a new Incognito Space (Mac's Control+Shift+N,
    // Shortcuts.swift:731, has no free twin here, as the Windows client says
    // choosing the same chord, phi_preferences.cc:52-55). Chromium's Linux
    // table does not use it; reserved as Windows reserves its command
    // (phi_keyboard_accelerators.cc:172), so a page never takes it.
    {kCommandIdNewIncognitoSpace,
     Command::kNewIncognitoSpace,
     0,
     true,
     false,
     {{kVkN, kCtrl | kShellKeyAlt}, kNoKey}},
    {kCommandIdReopenClosedTab,
     Command::kReopenClosedTab,
     0,
     true,
     false,
     {{kVkT, kCtrl | kShellKeyShift}, kNoKey}},
    {kCommandIdFocusAddressBar,
     Command::kFocusAddressBar,
     0,
     false,
     false,
     {{kVkL, kCtrl}, kNoKey}},
    {kCommandIdCloseWindow,
     Command::kCloseWindow,
     0,
     true,
     false,
     {{kVkW, kCtrl | kShellKeyShift}, kNoKey}},
    {kCommandIdCloseTab,
     Command::kCloseTab,
     0,
     true,
     false,
     {{kVkW, kCtrl}, kNoKey}},
    // Mac's PHI_COPY_URL (its Cmd+Shift+C is Chromium's Inspect here): a
    // row with no default key.
    {kCommandIdCopyUrl, Command::kCopyUrl, 0, false, false, {kNoKey, kNoKey}},
    {kCommandIdReload,
     Command::kReload,
     0,
     false,
     false,
     {{kVkR, kCtrl}, {kVkF5, 0}}},
    // The page gets F11 first, then it is the window's.
    {kCommandIdFullscreen,
     Command::kToggleFullscreen,
     0,
     false,
     false,
     {{kVkF11, 0}, kNoKey}},
    // Developer tools with the keyboard in the sidebar too. Not reserved:
    // the page gets the keys first, and a key the page left comes to the
    // client before Chromium's accelerator, which then does not run: one
    // toggle. Ctrl+Shift+I is Open DevTools, Mac's Cmd+Opt+I
    // (Shortcuts.swift:664); F12 is Chromium's built-in toggle, which Mac
    // keeps too and only lists for conflict warnings (Mac Preferences/
    // Shortcuts/README.md:198-200): it is not the user's to change.
    {kCommandIdDevTools,
     Command::kDevTools,
     0,
     false,
     false,
     {{kVkI, kCtrl | kShellKeyShift}, kNoKey}},
    {kCommandIdToggleDevTools,
     Command::kToggleDevTools,
     0,
     false,
     true,
     {{kVkF12, 0}, kNoKey}},
    // Mac's Cmd+S for Toggle Sidebar (Shortcuts.swift:706). Page first
    // as Mac (CommandDispatcher.swift:23-43 does not list
    // PHI_TOGGLE_SIDEBAR, so the page gets the key and a key it left reaches
    // the menu), unlike Windows' reserved list (phi_keyboard_accelerators.cc:
    // 180-183). A key the page left comes to the client before Chromium's
    // IDC_SAVE_PAGE accelerator, which then does not run.
    {kCommandIdToggleSidebar,
     Command::kToggleSidebar,
     0,
     false,
     false,
     {{kVkS, kCtrl}, kNoKey}},
    // Mac's Control+Shift+L (Shortcuts.swift:724). Chromium's Linux table
    // maps the chord to IDC_TOGGLE_VERTICAL_TABS_COLLAPSE: a key the page
    // left comes to the client before Chromium's accelerator, which then
    // does not run. Page-first: not reserved.
    {kCommandIdToggleBalancedLayout,
     Command::kToggleBalancedLayout,
     0,
     false,
     false,
     {{kVkL, kCtrl | kShellKeyShift}, kNoKey}},
    // Reader View: Windows' chord (phi_preferences.cc:121-124; Mac
    // Cmd-Opt-R, CommandDispatcher.swift:314-321), not on Windows' reserved
    // list: the page gets it first, the reader page too.
    {kCommandIdToggleReaderView,
     Command::kToggleReaderView,
     0,
     false,
     false,
     {{kVkR, kCtrl | kShellKeyAlt}, kNoKey}},
    {kCommandIdBack,
     Command::kBack,
     0,
     false,
     false,
     {{kVkLeft, kShellKeyAlt}, kNoKey}},
    {kCommandIdForward,
     Command::kForward,
     0,
     false,
     false,
     {{kVkRight, kShellKeyAlt}, kNoKey}},
    // Chromium's IDC_SHOW_HISTORY chord on Linux and Windows (Mac Cmd+Y,
    // Shortcuts.swift:672): a key the page left comes to the client before
    // Chromium's accelerator, which then does not run.
    {kCommandIdShowHistory,
     Command::kShowHistory,
     0,
     false,
     false,
     {{kVkH, kCtrl}, kNoKey}},
    {kCommandIdBookmarkTab,
     Command::kBookmarkTab,
     0,
     false,
     false,
     {{kVkD, kCtrl}, kNoKey}},
    // Chromium's IDC_SHOW_DOWNLOADS chord on Linux and Windows (Mac
    // Cmd+Shift+J, Shortcuts.swift:676): the Phi popup instead of Chromium's
    // page.
    {kCommandIdDownloads,
     Command::kDownloads,
     0,
     false,
     false,
     {{kVkJ, kCtrl}, kNoKey}},
    // Mac runs Chromium's own IDC_SELECT_NEXT_TAB / PREVIOUS_TAB
    // (Shortcuts.swift:87-88); they are disabled in this build, so the
    // client switches itself. Chromium reserves both and its Ctrl+Tab
    // commands, and the Windows client reserves the commands that took
    // those chords over (phi_keyboard_accelerators.cc:184-189), so a web
    // page cannot swallow them. Ctrl+Shift+PageUp/Down stay unmapped
    // (Chromium's move-tab).
    {kCommandIdNextTab,
     Command::kNextTab,
     0,
     true,
     false,
     {{kVkTab, kCtrl}, {kVkPageDown, kCtrl}}},
    {kCommandIdPreviousTab,
     Command::kPreviousTab,
     0,
     true,
     false,
     {{kVkTab, kCtrl | kShellKeyShift}, {kVkPageUp, kCtrl}}},
    // Mac's Ctrl+Shift+= (Shortcuts.swift:741) is Chromium's zoom here,
    // so Windows' chord (phi_preferences.cc:78-80); not on Windows' reserved
    // list, so a page may take it first.
    {kCommandIdSplitWithNewTab,
     Command::kSplitWithNewTab,
     0,
     false,
     false,
     {{kVkOem5, kCtrl | kShellKeyShift}, kNoKey}},
    // Tab search: Windows' chord (phi_preferences.cc:153-154; Mac
    // Shift+Cmd+A, Shortcuts.swift:107), not on Windows' reserved list: the
    // page gets it first, and a key the page left comes to the client
    // before Chromium's own IDC_TAB_SEARCH, which then does not run.
    {kCommandIdTabSearch,
     Command::kTabSearch,
     0,
     false,
     false,
     {{kVkA, kCtrl | kShellKeyShift}, kNoKey}},
    // A second pair: GNOME takes Ctrl+Alt+Left / Right for its workspaces,
    // so the first key never arrives there. Neither Chromium's table nor
    // GNOME's defaults use Ctrl+Alt+PageUp / PageDown.
    {kCommandIdNextSpace,
     Command::kNextSpace,
     0,
     true,
     false,
     {{kVkRight, kCtrl | kShellKeyAlt}, {kVkPageDown, kCtrl | kShellKeyAlt}}},
    {kCommandIdPreviousSpace,
     Command::kPreviousSpace,
     0,
     true,
     false,
     {{kVkLeft, kCtrl | kShellKeyAlt}, {kVkPageUp, kCtrl | kShellKeyAlt}}},
    // The nine Space keys are nine commands (Mac PHI_SELECT_SPACE_0..8).
    {kCommandIdSelectSpace0 + 0,
     Command::kSelectSpace,
     0,
     true,
     false,
     {{kVk1 + 0, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 1,
     Command::kSelectSpace,
     1,
     true,
     false,
     {{kVk1 + 1, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 2,
     Command::kSelectSpace,
     2,
     true,
     false,
     {{kVk1 + 2, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 3,
     Command::kSelectSpace,
     3,
     true,
     false,
     {{kVk1 + 3, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 4,
     Command::kSelectSpace,
     4,
     true,
     false,
     {{kVk1 + 4, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 5,
     Command::kSelectSpace,
     5,
     true,
     false,
     {{kVk1 + 5, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 6,
     Command::kSelectSpace,
     6,
     true,
     false,
     {{kVk1 + 6, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 7,
     Command::kSelectSpace,
     7,
     true,
     false,
     {{kVk1 + 7, kCtrl}, kNoKey}},
    {kCommandIdSelectSpace0 + 8,
     Command::kSelectSpace,
     8,
     true,
     false,
     {{kVk1 + 8, kCtrl}, kNoKey}},
    {kCommandIdQuit, Command::kQuit, 0, true, true, {{kVkQ, kCtrl}, kNoKey}},
    // Chromium's Ctrl+Shift+O (bookmark manager, an error page) does
    // nothing until that feature exists. It is not reserved: the page gets
    // it first. Every command's key wins over it.
    {0,
     Command::kInert,
     0,
     false,
     true,
     {{kVkO, kCtrl | kShellKeyShift}, kNoKey}},
};

// The editing commands: not the user's to change and never the client's to
// run (the page edits), but their keys are taken for conflict checks (Mac
// Shortcuts+Custom.swift:668-682, isSystemShortcut; Mac's command ids,
// Shortcuts.swift:41-47, with Ctrl for Cmd).
struct SystemRow {
  int id;
  Chord key;
};
constexpr SystemRow kSystemRows[] = {
    {50154, {'Z', kCtrl}},                   // Undo
    {50155, {'Z', kCtrl | kShellKeyShift}},  // Redo
    {50155, {'Y', kCtrl}},                   // Redo
    {50151, {'X', kCtrl}},                   // Cut
    {50150, {'C', kCtrl}},                   // Copy
    {50152, {'V', kCtrl}},                   // Paste
    {50157, {'V', kCtrl | kShellKeyShift}},  // Paste and match style
    {50156, {'A', kCtrl}},                   // Select all
};

// Mac's ids of Phi's own commands start here; below are Chromium's.
constexpr int kFirstPhiCommandId = 90000;

const ClientRow* FindClientRow(int id) {
  if (id == 0) {
    return nullptr;
  }
  for (const ClientRow& row : kClientRows) {
    if (row.id == id) {
      return &row;
    }
  }
  return nullptr;
}

bool IsSystemId(int id) {
  for (const SystemRow& row : kSystemRows) {
    if (row.id == id) {
      return true;
    }
  }
  return false;
}

// A Chromium command the client can run on a key of the user's.
bool IsChromiumId(int id) {
  return id > 0 && id < kFirstPhiCommandId && !FindClientRow(id) &&
         !IsSystemId(id);
}

// The order in which commands that share a key take it. A command that
// cannot change keeps its key; then the smaller command id, as Mac resolves
// equivalent bindings (CommandDispatcher.swift:539-546; for one key Mac keeps
// a single command, :70-77, so the order itself is a choice); the inert row
// comes after every command.
int Rank(const ClientRow& row) {
  if (row.id == 0) {
    return kFirstPhiCommandId * 10;
  }
  return row.fixed ? row.id - kFirstPhiCommandId * 10 : row.id;
}

void AddOnce(std::vector<Chord>* chords, Chord chord) {
  for (const Chord& seen : *chords) {
    if (Same(seen, chord)) {
      return;
    }
  }
  chords->push_back(chord);
}

}  // namespace

std::vector<ChromiumAccelerator> ParseChromiumAccelerators(
    std::string_view json) {
  std::vector<ChromiumAccelerator> rows;
  const std::optional<base::ListValue> list =
      base::JSONReader::ReadList(json, base::JSON_PARSE_RFC);
  if (!list) {
    return rows;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* dict = value.GetIfDict();
    if (!dict) {
      continue;
    }
    const std::optional<int> command = dict->FindInt("command");
    const std::optional<int> vk = dict->FindInt("vk");
    const std::optional<bool> ctrl = dict->FindBool("ctrl");
    const std::optional<bool> shift = dict->FindBool("shift");
    const std::optional<bool> alt = dict->FindBool("alt");
    const std::optional<bool> reserved = dict->FindBool("reserved");
    if (!command || !vk || !ctrl || !shift || !alt || !reserved ||
        *command <= 0 || *vk <= 0) {
      continue;
    }
    rows.push_back(
        {*command,
         {*vk, (*ctrl ? kShellKeyCtrl : 0u) | (*shift ? kShellKeyShift : 0u) |
                   (*alt ? kShellKeyAlt : 0u)},
         *reserved});
  }
  return rows;
}

ShortcutTable::ShortcutTable() = default;
ShortcutTable::ShortcutTable(std::vector<ChromiumAccelerator> chromium)
    : chromium_(std::move(chromium)) {}
ShortcutTable::ShortcutTable(const ShortcutTable&) = default;
ShortcutTable& ShortcutTable::operator=(const ShortcutTable&) = default;
ShortcutTable::~ShortcutTable() = default;

void ShortcutTable::SetChromiumAccelerators(
    std::vector<ChromiumAccelerator> chromium) {
  chromium_ = std::move(chromium);
  // A Chromium command's default comes from this table.
  SetOverrides(ShortcutOverrides(overrides_));
}

void ShortcutTable::SetOverrides(const ShortcutOverrides& overrides) {
  overrides_.clear();
  for (const auto& [id, state] : overrides) {
    const bool custom = state.kind == ShortcutOverride::Kind::kCustom;
    if (custom && state.key.vk <= 0) {
      continue;  // No key.
    }
    const ClientRow* row = FindClientRow(id);
    if (row ? row->fixed : !IsChromiumId(id)) {
      continue;  // Fixed, or no command of the table.
    }
    const std::optional<Chord> default_key = DefaultKeyOf(id);
    if (custom && default_key && Same(*default_key, state.key)) {
      continue;  // The default is no override.
    }
    overrides_[id] = state;
  }
}

const ShortcutOverride* ShortcutTable::OverrideOf(int id) const {
  const auto found = overrides_.find(id);
  return found == overrides_.end() ? nullptr : &found->second;
}

std::optional<Chord> ShortcutTable::DefaultKeyOf(int id) const {
  if (const ClientRow* row = FindClientRow(id)) {
    return row->keys[0].vk != 0 ? std::optional<Chord>(row->keys[0])
                                : std::nullopt;
  }
  if (IsChromiumId(id)) {
    for (const ChromiumAccelerator& accelerator : chromium_) {
      if (accelerator.command == id) {
        return accelerator.chord;
      }
    }
  }
  return std::nullopt;
}

std::vector<Chord> ShortcutTable::ChromiumKeys(int id) const {
  std::vector<Chord> keys;
  for (const ChromiumAccelerator& accelerator : chromium_) {
    if (accelerator.command == id) {
      AddOnce(&keys, accelerator.chord);
    }
  }
  return keys;
}

bool ShortcutTable::ChromiumReserves(Chord chord) const {
  for (const ChromiumAccelerator& accelerator : chromium_) {
    if (accelerator.reserved && Same(accelerator.chord, chord)) {
      return true;
    }
  }
  return false;
}

bool ShortcutTable::ChromiumBinds(Chord chord, int id) const {
  for (const ChromiumAccelerator& accelerator : chromium_) {
    if (accelerator.command == id && Same(accelerator.chord, chord)) {
      return true;
    }
  }
  return false;
}

std::vector<Chord> ShortcutTable::DefaultKeys(int id) const {
  std::vector<Chord> keys;
  if (const ClientRow* row = FindClientRow(id)) {
    for (const Chord& key : row->keys) {
      if (key.vk != 0) {
        AddOnce(&keys, key);
      }
    }
  }
  // The twins: Chromium's keys of the same command (Ctrl+F4 closes the tab
  // as Ctrl+W does).
  for (const Chord& key : ChromiumKeys(id)) {
    AddOnce(&keys, key);
  }
  return keys;
}

std::vector<Chord> ShortcutTable::KeysOf(int id) const {
  if (const ShortcutOverride* state = OverrideOf(id)) {
    if (state->kind == ShortcutOverride::Kind::kCustom) {
      return {state->key};
    }
    return {};
  }
  if (IsSystemId(id)) {
    std::vector<Chord> keys;
    for (const SystemRow& row : kSystemRows) {
      if (row.id == id) {
        AddOnce(&keys, row.key);
      }
    }
    return keys;
  }
  return DefaultKeys(id);
}

ShortcutTable::Answer ShortcutTable::Resolve(Chord chord) const {
  Answer answer;
  // 1. The client's commands, on the keys the client itself answers for:
  // no override, the default key and its alias (Chromium runs the twins as
  // it always did); a custom key; none when disabled.
  const ClientRow* best = nullptr;
  for (const ClientRow& row : kClientRows) {
    if (best && Rank(*best) <= Rank(row)) {
      continue;
    }
    const ShortcutOverride* state = row.id != 0 ? OverrideOf(row.id) : nullptr;
    bool owns = false;
    if (!state) {
      owns = Same(row.keys[0], chord) || Same(row.keys[1], chord);
    } else if (state->kind == ShortcutOverride::Kind::kCustom) {
      owns = Same(state->key, chord);
    }
    if (owns && chord.vk != 0) {
      best = &row;
    }
  }
  if (best) {
    answer.kind = Answer::Kind::kClient;
    answer.command = {best->command, best->space_index};
    answer.reserved = best->reserved;
    return answer;
  }
  // 2. A Chromium command the user gave this key, the smallest id first.
  for (const auto& [id, state] : overrides_) {
    if (IsChromiumId(id) && state.kind == ShortcutOverride::Kind::kCustom &&
        Same(state.key, chord)) {
      answer.kind = Answer::Kind::kChromium;
      answer.command = {Command::kChromiumCommand, 0, id};
      // A command Chromium reserves stays reserved on its new key.
      for (const ChromiumAccelerator& accelerator : chromium_) {
        if (accelerator.command == id && accelerator.reserved) {
          answer.reserved = true;
        }
      }
      return answer;
    }
  }
  // 3. An old key of a command that was moved or disabled.
  for (const auto& [id, state] : overrides_) {
    for (const Chord& old : DefaultKeys(id)) {
      if (!Same(old, chord) || (state.kind == ShortcutOverride::Kind::kCustom &&
                                Same(state.key, chord))) {
        continue;
      }
      if (ChromiumReserves(chord) || ChromiumBinds(chord, id)) {
        // Chromium would run its command before the page gets the key, or
        // run the moved command itself: taken, nothing runs.
        answer.kind = Answer::Kind::kDead;
        answer.command = {Command::kInert, 0};
        return answer;
      }
    }
  }
  return answer;
}

bool ShortcutTable::MapChord(int32_t vk,
                             uint32_t modifiers,
                             KeyCommand* out) const {
  const Answer answer = Resolve({vk, modifiers});
  if (answer.kind == Answer::Kind::kNone) {
    return false;
  }
  if (out) {
    *out = answer.command;
  }
  return true;
}

std::vector<Chord> ShortcutTable::ReservedChords() const {
  // Every key that can have an answer: the client's defaults, the custom
  // keys and Chromium's keys.
  std::vector<Chord> candidates;
  for (const ClientRow& row : kClientRows) {
    for (const Chord& key : row.keys) {
      if (key.vk != 0) {
        AddOnce(&candidates, key);
      }
    }
  }
  for (const auto& [id, state] : overrides_) {
    if (state.kind == ShortcutOverride::Kind::kCustom) {
      AddOnce(&candidates, state.key);
    }
  }
  for (const ChromiumAccelerator& accelerator : chromium_) {
    AddOnce(&candidates, accelerator.chord);
  }
  std::vector<Chord> declared;
  for (const Chord& chord : candidates) {
    const Answer answer = Resolve(chord);
    if (answer.kind == Answer::Kind::kNone) {
      continue;
    }
    // A reserved command on whatever key it has; any answer on a key
    // Chromium reserves, which otherwise runs Chromium's command before the
    // client is asked (a dead key among them).
    if (answer.reserved || ChromiumReserves(chord)) {
      declared.push_back(chord);
    }
  }
  return declared;
}

std::vector<int> ShortcutTable::OwnersOf(Chord chord) const {
  std::vector<int> owners;
  for (const ClientRow& row : kClientRows) {
    if (row.id == 0) {
      continue;
    }
    for (const Chord& key : KeysOf(row.id)) {
      if (Same(key, chord)) {
        owners.push_back(row.id);
      }
    }
  }
  for (const ChromiumAccelerator& accelerator : chromium_) {
    if (IsChromiumId(accelerator.command)) {
      for (const Chord& key : KeysOf(accelerator.command)) {
        if (Same(key, chord)) {
          owners.push_back(accelerator.command);
        }
      }
    }
  }
  for (const auto& [id, state] : overrides_) {
    if (state.kind == ShortcutOverride::Kind::kCustom &&
        Same(state.key, chord)) {
      owners.push_back(id);
    }
  }
  for (const SystemRow& row : kSystemRows) {
    if (Same(row.key, chord)) {
      owners.push_back(row.id);
    }
  }
  std::sort(owners.begin(), owners.end());
  owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
  return owners;
}

}  // namespace phi_client
