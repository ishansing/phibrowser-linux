// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/parked_windows_json.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

std::optional<std::set<int64_t>> ParkedWindowIds(const char* json) {
  if (!json) {
    return std::nullopt;
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_list()) {
    return std::nullopt;
  }
  std::set<int64_t> ids;
  for (const base::Value& row : value->GetList()) {
    if (!row.is_dict()) {
      continue;
    }
    const base::ListValue* windows = row.GetDict().FindList("windowIds");
    if (!windows) {
      continue;
    }
    for (const base::Value& id : *windows) {
      if (id.is_int() && id.GetInt() > 0) {
        ids.insert(id.GetInt());
      }
    }
  }
  return ids;
}

std::optional<std::vector<ParkedWindow>> ParkedWindowsByProfile(
    const char* json) {
  if (!json) {
    return std::nullopt;
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_list()) {
    return std::nullopt;
  }
  std::vector<ParkedWindow> windows;
  for (const base::Value& row : value->GetList()) {
    if (!row.is_dict()) {
      continue;
    }
    const std::string* profile = row.GetDict().FindString("profile");
    const base::ListValue* ids = row.GetDict().FindList("windowIds");
    if (!profile || profile->empty() || !ids) {
      continue;
    }
    for (const base::Value& id : *ids) {
      if (id.is_int() && id.GetInt() > 0) {
        windows.push_back({*profile, id.GetInt()});
      }
    }
  }
  return windows;
}

}  // namespace phi_client
