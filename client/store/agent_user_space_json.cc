// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The JSON of the agent's reads of the user's Spaces
// (client/agent_user_space_verbs.h).

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_user_space_verbs.h"

namespace phi_client {

namespace {

std::string Write(base::DictValue dict) {
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(dict)), &json);
  return json;
}

// A Browser's id as JSON, as agent_json.cc's WindowIdValue writes it: an
// integer, a double only past int's range. A copy: that one is private to
// agent_json.cc, whose header keeps base out of client/.
base::Value WindowIdValue(int64_t window) {
  if (window >= INT32_MIN && window <= INT32_MAX) {
    return base::Value(static_cast<int>(window));
  }
  return base::Value(static_cast<double>(window));
}

const char* KindWire(AgentTabKind kind) {
  switch (kind) {
    case AgentTabKind::kPinned:
      return "pinned";
    case AgentTabKind::kBookmark:
      return "bookmark";
    case AgentTabKind::kNormal:
      break;
  }
  return "normal";
}

}  // namespace

AgentListTabsPayload ReadAgentListTabsPayload(std::string_view payload_json) {
  AgentListTabsPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  if (const std::string* space = dict->FindString("spaceId")) {
    out.space_id = *space;
  }
  // An integer only (Mac `as? Int`); one past int's range comes as a double.
  if (const base::Value* window = dict->Find("windowId")) {
    if (window->is_int()) {
      out.window_id = window->GetInt();
    } else if (window->is_double()) {
      const double value = window->GetDouble();
      if (value > -9.0e15 && value < 9.0e15 &&
          static_cast<double>(static_cast<int64_t>(value)) == value) {
        out.window_id = static_cast<int64_t>(value);
      }
    }
  }
  return out;
}

std::string AgentSpaceListJson(const std::vector<AgentSpaceRow>& rows) {
  base::ListValue list;
  for (const AgentSpaceRow& row : rows) {
    base::ListValue windows;
    for (int64_t window : row.window_ids) {
      windows.Append(WindowIdValue(window));
    }
    base::DictValue entry;
    entry.Set("spaceId", row.space.id);
    entry.Set("name", row.space.name);
    entry.Set("colorHex", row.space.color);
    entry.Set("themeId", row.theme_id);
    entry.Set("iconName", row.space.icon);
    entry.Set("profileId", row.space.profile_id);
    entry.Set("sortOrder", row.sort_order);
    entry.Set("isDefault", row.is_default);
    entry.Set("isActive", row.is_active);
    entry.Set("windowIds", std::move(windows));
    list.Append(std::move(entry));
  }
  base::DictValue out;
  out.Set("spaces", std::move(list));
  return Write(std::move(out));
}

std::string AgentSpaceFocusJson(const AgentSpaceFocus& focus) {
  base::DictValue out;
  out.Set("spaceId", focus.space_id);
  out.Set("spaceName", focus.space_name);
  out.Set("isAgentSpace", focus.is_agent_space);
  out.Set("isIncognito", focus.is_incognito);
  if (focus.window_id) {
    out.Set("windowId", WindowIdValue(*focus.window_id));
  }
  if (focus.tab) {
    base::DictValue tab;
    tab.Set("tabId", focus.tab->id);
    tab.Set("url", focus.tab->url);
    tab.Set("title", focus.tab->title);
    out.Set("tab", std::move(tab));
  }
  return Write(std::move(out));
}

std::string AgentSpaceTabsJson(int64_t window,
                               const std::string& space_id,
                               const std::vector<AgentUserTab>& tabs) {
  base::ListValue list;
  for (const AgentUserTab& tab : tabs) {
    base::DictValue entry;
    entry.Set("tabId", tab.id);
    entry.Set("url", tab.url);
    entry.Set("title", tab.title);
    entry.Set("active", tab.active);
    entry.Set("kind", KindWire(tab.kind));
    list.Append(std::move(entry));
  }
  base::DictValue out;
  out.Set("windowId", WindowIdValue(window));
  out.Set("spaceId", space_id);
  out.Set("tabs", std::move(list));
  return Write(std::move(out));
}

}  // namespace phi_client
