// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SHORTCUT_PANE_H_
#define CLIENT_SHORTCUT_PANE_H_

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"

namespace phi_client {

// The Shortcuts pane's list: the client's commands in Mac's groups and
// order (Mac Shortcuts+Custom.swift:188-358), each with the keys the table
// answers. Pure: the table and the names of the listed Spaces in, groups
// out.

// A key as the pane shows it. The name is the key as the Linux menus write
// it: a letter in upper case, a digit, F1 to F24, a word for the named keys
// (Left, PageUp, Space, ...), the US key's own character for punctuation,
// otherwise "Key<vk>".
SettingsKeycap KeycapOf(phi_framework::PhiShellChord chord);

// Mac's groups in its order, without Kiosk & Peek and Help. Each group's
// rows are the client's commands of that group; the Space rows follow the
// two Space-switching rows, one for each of the first nine listed Spaces
// (`space_names`, in the order the Spaces are listed).
std::vector<SettingsShortcutGroup> BuildShortcutGroups(
    const ShortcutTable& table,
    const std::vector<std::string>& space_names);

// True when command `id` has a row in `groups`.
bool HasShortcutRow(const std::vector<SettingsShortcutGroup>& groups, int id);

}  // namespace phi_client

#endif  // CLIENT_SHORTCUT_PANE_H_
