// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SHORTCUT_TABLE_H_
#define CLIENT_SHORTCUT_TABLE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"

namespace phi_client {

// The effective shortcut table: the client's default keys, the user's
// overrides and Chromium's own accelerators, as one answer for every key
// press. Pure: no framework call.
//
// Commands are named by Mac's command ids (Mac Shortcuts.swift:18-161,
// CommandWrapper): Chromium's IDC_ numbers for the commands Chromium has,
// 90000 and up for Phi's own. A command is either the client's (it has a
// row in the client's default table, key_commands.h) or Chromium's (any
// other id below 90000), which the client runs with ExecuteChromiumCommand
// once the user gave it a key of its own.

// One row of Chromium's accelerator table, as the Linux shell interface
// exports it (GetChromiumAccelerators).
struct ChromiumAccelerator {
  int command = 0;
  phi_framework::PhiShellChord chord = {0, 0};
  bool reserved = false;
};

// The rows of GetChromiumAccelerators' JSON array. Empty when the text is
// not such an array; a row that is not an object of the documented members
// is left out.
std::vector<ChromiumAccelerator> ParseChromiumAccelerators(
    std::string_view json);

// The three states of a command (Mac ShortcutConfiguration.swift:8-33,
// without its `excluding`): no entry in the overrides is "the defaults",
// kDisabled is no key at all, kCustom is exactly `key`.
struct ShortcutOverride {
  enum class Kind { kDisabled, kCustom };
  Kind kind = Kind::kDisabled;
  phi_framework::PhiShellChord key = {0, 0};
};

using ShortcutOverrides = std::map<int, ShortcutOverride>;

// Mac's command ids of the client's commands that have rows.
inline constexpr int kCommandIdNewWindow = 34000;
inline constexpr int kCommandIdNewIncognitoWindow = 34001;
inline constexpr int kCommandIdCloseWindow = 34012;
inline constexpr int kCommandIdNewTab = 34014;
inline constexpr int kCommandIdCloseTab = 34015;
inline constexpr int kCommandIdNextTab = 34016;
inline constexpr int kCommandIdPreviousTab = 34017;
inline constexpr int kCommandIdReopenClosedTab = 34028;
inline constexpr int kCommandIdFullscreen = 34030;
inline constexpr int kCommandIdQuit = 34031;
inline constexpr int kCommandIdBack = 33000;
inline constexpr int kCommandIdForward = 33001;
inline constexpr int kCommandIdReload = 33002;
inline constexpr int kCommandIdBookmarkTab = 35000;
inline constexpr int kCommandIdFocusAddressBar = 39001;
inline constexpr int kCommandIdDevTools = 40004;
inline constexpr int kCommandIdShowHistory = 40010;
inline constexpr int kCommandIdDownloads = 40012;
inline constexpr int kCommandIdOpenSettings = 40015;
inline constexpr int kCommandIdToggleDevTools = 40237;
inline constexpr int kCommandIdTabSearch = 52500;
inline constexpr int kCommandIdToggleSidebar = 90000;
inline constexpr int kCommandIdNextSpace = 90005;
inline constexpr int kCommandIdPreviousSpace = 90006;
inline constexpr int kCommandIdSelectSpace0 = 90010;  // Up to 90018.
inline constexpr int kCommandIdCopyUrl = 90020;
inline constexpr int kCommandIdToggleReaderView = 90021;
inline constexpr int kCommandIdNewIncognitoSpace = 90023;
inline constexpr int kCommandIdSplitWithNewTab = 90030;
inline constexpr int kCommandIdToggleBalancedLayout = 90032;

class ShortcutTable {
 public:
  // The defaults alone: no override and no row of Chromium's.
  ShortcutTable();
  explicit ShortcutTable(std::vector<ChromiumAccelerator> chromium);
  ShortcutTable(const ShortcutTable&);
  ShortcutTable& operator=(const ShortcutTable&);
  ~ShortcutTable();

  // Chromium's table (fixed for the process, read once).
  void SetChromiumAccelerators(std::vector<ChromiumAccelerator> chromium);

  // Replaces every override. An entry the table cannot hold is dropped: a
  // fixed command's (Quit, the F12 developer tools toggle), an id that is
  // no command, and a custom key equal to the command's default, which is
  // the same as no override (Mac Shortcuts+Custom.swift:401-413).
  void SetOverrides(const ShortcutOverrides& overrides);
  const ShortcutOverrides& overrides() const { return overrides_; }

  // What a key press runs: false when the key is not the client's (the page
  // or Chromium gets it as if the client had no table). A key that is taken
  // and runs nothing answers Command::kInert; a Chromium command answers
  // Command::kChromiumCommand with its id.
  bool MapChord(int32_t vk, uint32_t modifiers, KeyCommand* out) const;

  // The chords to declare with SetReservedKeys, each once: the keys of the
  // reserved commands, a key Chromium reserves that a command took, and the
  // dead keys among Chromium's reserved ones.
  std::vector<phi_framework::PhiShellChord> ReservedChords() const;

  // The override of `id`, null for none.
  const ShortcutOverride* OverrideOf(int id) const;
  // The default main key of `id`: the first key of the client's row, or
  // Chromium's first key of a Chromium command. Null when it has none or
  // `id` is no command of the table.
  std::optional<phi_framework::PhiShellChord> DefaultKeyOf(int id) const;
  // The keys of command `id`, for the menus and conflict checks: with no
  // override its default key, the default's aliases and Chromium's keys of
  // the same command; the custom key; none when disabled.
  std::vector<phi_framework::PhiShellChord> KeysOf(int id) const;
  // The ids of every command that has `chord` among its keys, the fixed
  // ones and the editing commands included, smallest first.
  std::vector<int> OwnersOf(phi_framework::PhiShellChord chord) const;

 private:
  struct Answer {
    enum class Kind { kNone, kClient, kChromium, kDead };
    Kind kind = Kind::kNone;
    KeyCommand command = {Command::kInert, 0};
    bool reserved = false;  // The command is reserved on any key.
  };
  Answer Resolve(phi_framework::PhiShellChord chord) const;
  // With no override: the client's default keys of `id` and Chromium's keys
  // of the same command.
  std::vector<phi_framework::PhiShellChord> DefaultKeys(int id) const;
  std::vector<phi_framework::PhiShellChord> ChromiumKeys(int id) const;
  bool ChromiumReserves(phi_framework::PhiShellChord chord) const;
  bool ChromiumBinds(phi_framework::PhiShellChord chord, int id) const;

  std::vector<ChromiumAccelerator> chromium_;
  ShortcutOverrides overrides_;
};

}  // namespace phi_client

#endif  // CLIENT_SHORTCUT_TABLE_H_
