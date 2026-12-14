// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/url_routing_table.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/phi_url_rule_normalize.h"
#include "client/url_rule_store.h"

namespace phi_client {

namespace {

// The Mac's payload order (SpaceManager.swift:7867-7885): the tie-break key
// (the target Space id without sync, :732-734), the sort order, the rule id
// (sync id, else id, :7949).
auto OrderKey(const UrlRule& rule) {
  return std::make_tuple(rule.space_id, rule.sort_order,
                         rule.sync_id.empty() ? rule.id : rule.sync_id);
}

}  // namespace

std::string SpaceRoutingTableJson(const std::vector<UrlRule>& rules,
                                  const std::set<std::string>& live_spaces,
                                  int64_t incognito_window) {
  std::vector<const UrlRule*> pushed;
  for (const UrlRule& rule : rules) {
    const bool live = rule.space_id == kIncognitoRuleTarget ||
                      live_spaces.count(rule.space_id) != 0;
    if (live && !store::IsSourceAppRuleHost(rule.host)) {
      pushed.push_back(&rule);
    }
  }
  std::stable_sort(pushed.begin(), pushed.end(),
                   [](const UrlRule* a, const UrlRule* b) {
                     return OrderKey(*a) < OrderKey(*b);
                   });
  base::ListValue list;
  for (const UrlRule* rule : pushed) {
    base::DictValue entry;
    entry.Set("spaceId", rule->space_id);
    entry.Set("host", store::RuleHostForRouting(rule->host));
    if (rule->path_prefix && !rule->path_prefix->empty()) {
      entry.Set("pathPrefix", *rule->path_prefix);
    }
    entry.Set("ask", rule->ask);
    entry.Set("sortOrder", rule->sort_order);
    list.Append(std::move(entry));
  }
  base::DictValue table;
  table.Set("rules", std::move(list));
  base::DictValue windows;
  if (incognito_window != 0) {
    windows.Set(kIncognitoRuleTarget, static_cast<double>(incognito_window));
  }
  table.Set("spaceWindows", std::move(windows));
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(table)), &json);
  return json;
}

}  // namespace phi_client
