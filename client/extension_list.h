// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_EXTENSION_LIST_H_
#define CLIENT_EXTENSION_LIST_H_

#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// One extension of a Browser's profile as the address row's controls need
// it: a row of the framework's
// ListExtensionsJson (phi_framework_api.h), whose last six members are the
// action's state on that Browser's active tab.
struct ExtensionItem {
  std::string id;  // Chromium's id: 32 letters a..p.
  std::string name;
  bool pinned = false;
  int pinned_index = -1;
  std::string badge_text;
  // "#AARRGGBB", or "" when the framework gave none or not in that form.
  std::string badge_background;
  std::string badge_text_color;
  bool visible = true;
  bool enabled = true;
  bool grayscale = false;
  // Where the page loads the icon from (the shell controller fills it:
  // "/exticon/<shell>/<id>/<revision>.png"); "" for none yet.
  std::string icon;

  bool operator==(const ExtensionItem&) const = default;
};

// The rows of `json` (the framework's ListExtensionsJson). Not a JSON list:
// none. A row that is not an object, has no valid id (32 letters a..p, what
// the icon path carries) or no string name is skipped; a missing flag takes
// its default (pinned false, visible and enabled true, grayscale false), a
// missing or malformed pinnedIndex -1. In client/store/extensions_json.cc
// (the core's JSON reader).
std::vector<ExtensionItem> ParseExtensionList(std::string_view json);

// Phi's own extensions, which Mac's sidebar never shows: all four in a
// Release build, the one of them that is also hidden in a Canary one
// otherwise (Mac ExtensionManager.swift:311-327, NIGHTLY_BUILD).
bool IsHiddenPhiExtension(std::string_view id, bool canary);

// What the page is given: `rows` without the hidden ones, in Mac's order
// (ExtensionManager.swift:323-337): the pinned ones first by pinnedIndex,
// then the others by name.
std::vector<ExtensionItem> ShownExtensions(std::vector<ExtensionItem> rows,
                                           bool canary);

}  // namespace phi_client

#endif  // CLIENT_EXTENSION_LIST_H_
