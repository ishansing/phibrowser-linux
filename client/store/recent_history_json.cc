// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ParseRecentlyClosed (client/recent_history.h). It sits in client/store
// because it reads the framework's JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include "client/recent_history.h"

#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

std::vector<ClosedTab> ParseRecentlyClosed(std::string_view search_tabs_json,
                                           size_t limit) {
  std::vector<ClosedTab> tabs;
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(search_tabs_json, base::JSON_PARSE_RFC);
  const base::ListValue* list =
      root ? root->FindList("recentlyClosed") : nullptr;
  if (!list) {
    return tabs;
  }
  for (const base::Value& value : *list) {
    if (tabs.size() >= limit) {
      break;
    }
    const base::DictValue* entry = value.GetIfDict();
    if (!entry) {
      continue;
    }
    // A number with ".0", or a plain integer.
    const base::Value* id = entry->Find("sessionId");
    const std::string* url = entry->FindString("url");
    if (!id || !(id->is_int() || id->is_double()) || !url) {
      continue;
    }
    const double session = id->is_int() ? id->GetInt() : id->GetDouble();
    if (!(session >= 1) || session != std::floor(session) || session > 9e15) {
      continue;
    }
    ClosedTab tab;
    tab.session_id = static_cast<int64_t>(session);
    tab.url = *url;
    if (const base::Value* title = entry->Find("title")) {
      if (!title->is_string()) {
        continue;
      }
      tab.title = title->GetString();
    }
    tabs.push_back(std::move(tab));
  }
  return tabs;
}

std::vector<VisitedPage> ParseRecentVisited(std::string_view json,
                                            size_t limit) {
  std::vector<VisitedPage> pages;
  std::optional<base::Value> root =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::ListValue* list = root ? root->GetIfList() : nullptr;
  if (!list) {
    return pages;
  }
  for (const base::Value& value : *list) {
    if (pages.size() >= limit) {
      break;
    }
    const base::DictValue* entry = value.GetIfDict();
    const std::string* url = entry ? entry->FindString("url") : nullptr;
    if (!url || url->empty()) {
      continue;
    }
    VisitedPage page;
    page.url = *url;
    if (const base::Value* title = entry->Find("title")) {
      if (!title->is_string()) {
        continue;
      }
      page.title = title->GetString();
    }
    pages.push_back(std::move(page));
  }
  return pages;
}

}  // namespace phi_client
