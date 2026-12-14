// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ParseExtensionList (client/extension_list.h). It sits in client/store
// because it reads the framework's JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/extension_list.h"

namespace phi_client {

namespace {

// Chromium's extension id: 32 letters a..p (crx_file::id_util).
bool IsExtensionId(const std::string& id) {
  if (id.size() != 32) {
    return false;
  }
  for (char c : id) {
    if (c < 'a' || c > 'p') {
      return false;
    }
  }
  return true;
}

bool IsHex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

// "#AARRGGBB" as the framework writes a badge colour, else "".
std::string Colour(const base::DictValue& row, const char* key) {
  const std::string* value = row.FindString(key);
  if (!value || value->size() != 9 || (*value)[0] != '#') {
    return std::string();
  }
  for (size_t i = 1; i < value->size(); ++i) {
    if (!IsHex((*value)[i])) {
      return std::string();
    }
  }
  return *value;
}

bool Flag(const base::DictValue& row, const char* key, bool fallback) {
  return row.FindBool(key).value_or(fallback);
}

}  // namespace

std::vector<ExtensionItem> ParseExtensionList(std::string_view json) {
  std::vector<ExtensionItem> items;
  const std::optional<base::Value> root =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::ListValue* list = root ? root->GetIfList() : nullptr;
  if (!list) {
    return items;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* row = value.GetIfDict();
    const std::string* id = row ? row->FindString("id") : nullptr;
    const std::string* name = row ? row->FindString("name") : nullptr;
    if (!id || !name || !IsExtensionId(*id)) {
      continue;
    }
    ExtensionItem item;
    item.id = *id;
    item.name = *name;
    item.pinned = Flag(*row, "pinned", false);
    item.pinned_index = row->FindInt("pinnedIndex").value_or(-1);
    const std::string* badge = row->FindString("badgeText");
    item.badge_text = badge ? *badge : std::string();
    item.badge_background = Colour(*row, "badgeBackground");
    item.badge_text_color = Colour(*row, "badgeTextColor");
    item.visible = Flag(*row, "visible", true);
    item.enabled = Flag(*row, "enabled", true);
    item.grayscale = Flag(*row, "grayscale", false);
    items.push_back(std::move(item));
  }
  return items;
}

}  // namespace phi_client
