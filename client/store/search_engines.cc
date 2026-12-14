// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/search_engines.h"

#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/shell_json.h"

namespace phi_client {

std::vector<SettingsSearchEngine> ParseSearchEngines(const char* json,
                                                     std::string* selected) {
  selected->clear();
  std::vector<SettingsSearchEngine> engines;
  if (!json) {
    return engines;
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_list()) {
    return engines;
  }
  for (const base::Value& entry : value->GetList()) {
    if (!entry.is_dict()) {
      continue;
    }
    const std::string* keyword = entry.GetDict().FindString("keyword");
    const std::string* name = entry.GetDict().FindString("name");
    if (!keyword || !name || keyword->empty() || name->empty()) {
      continue;
    }
    engines.push_back({*keyword, *name});
    if (entry.GetDict().FindBool("default").value_or(false)) {
      *selected = *keyword;
    }
  }
  return engines;
}

}  // namespace phi_client
