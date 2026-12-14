// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space_verbs.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/space_model.h"

namespace phi_client {

namespace {

constexpr std::string_view kList = "agentSpace.spaces.list";
constexpr std::string_view kFocus = "agentSpace.spaces.focus";
constexpr std::string_view kListTabs = "agentSpace.spaces.listTabs";

// The page's theme for a Space that pins none (ui/src/app/themes.ts
// DEFAULT_THEME_ID). Mac gives the app's current theme there
// (resolvedThemeId, SpaceManager.swift:7491-7496); Linux has no app theme
// apart from that default.
constexpr char kDefaultThemeId[] = "pure";

// A user Space: neither an agent Space nor an Incognito Space (Mac
// handleSpacesList's filter, AgentSpaceRouter+Management.swift:67).
bool IsUserSpace(const std::string& space_id) {
  return !IsAgentSpaceId(space_id) && !IsIncognitoSpaceId(space_id);
}

// Mac windowSpace (:906-914): the user Space a window shows.
std::optional<std::string> WindowSpace(const AgentUserSpaces& spaces,
                                       int64_t window_id) {
  for (const AgentUserSpaceWindow& window : spaces.Windows()) {
    if (window.window == window_id) {
      return IsUserSpace(window.space_id)
                 ? std::optional<std::string>(window.space_id)
                 : std::nullopt;
    }
  }
  return std::nullopt;
}

AgentVerbResult List(const AgentUserSpaces& spaces) {
  const std::string active = spaces.ActiveSpaceId();
  const std::string default_space = spaces.DefaultSpaceId();
  const std::vector<AgentUserSpaceWindow> windows = spaces.Windows();
  std::vector<AgentSpaceRow> rows;
  for (const SpaceInfo& space : spaces.Spaces()) {
    if (!IsUserSpace(space.id)) {
      continue;
    }
    AgentSpaceRow row;
    row.space = space;
    row.theme_id = space.theme.empty() ? kDefaultThemeId : space.theme;
    // Linux keeps no sortOrder: the place in the strip is its order.
    row.sort_order = static_cast<int>(rows.size());
    row.is_default = space.id == default_space;
    row.is_active = space.id == active;
    for (const AgentUserSpaceWindow& window : windows) {
      if (window.space_id == space.id) {
        row.window_ids.push_back(window.window);
      }
    }
    rows.push_back(std::move(row));
  }
  return AgentVerbResult::Ok(AgentSpaceListJson(rows));
}

AgentVerbResult Focus(AgentUserSpaces& spaces) {
  const std::string active = spaces.ActiveSpaceId();
  if (active.empty()) {
    // Mac :465-467; not in the closed table.
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "no_active_space");
  }
  AgentSpaceFocus focus;
  focus.space_id = active;
  for (const SpaceInfo& space : spaces.Spaces()) {
    if (space.id == active) {
      focus.space_name = space.name;
      break;
    }
  }
  focus.is_agent_space = IsAgentSpaceId(active);
  focus.is_incognito = IsIncognitoSpaceId(active);
  // Mac :470-480: the window and the active normal tab, never of an
  // Incognito Space; spaceWindow gives none of an agent Space.
  focus.window_id = AgentUserSpaceBrowser(spaces, active, std::nullopt);
  if (focus.window_id) {
    if (const std::optional<std::vector<AgentUserTab>> tabs =
            spaces.Tabs(*focus.window_id)) {
      // Mac normalTabs: neither pinned nor a bookmark's in its sidebar
      // layout, Linux's only one (BrowserState.swift:1365-1376).
      for (const AgentUserTab& tab : *tabs) {
        if (tab.active && tab.kind == AgentTabKind::kNormal) {
          focus.tab = tab;
          break;
        }
      }
    }
  }
  return AgentVerbResult::Ok(AgentSpaceFocusJson(focus));
}

AgentVerbResult ListTabs(AgentUserSpaces& spaces,
                         std::string_view payload_json,
                         std::string* named) {
  const AgentListTabsPayload payload = ReadAgentListTabsPayload(payload_json);
  if (!payload.space_id && !payload.window_id) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  std::optional<int64_t> window;
  std::string space_id;
  if (payload.space_id) {
    space_id = *payload.space_id;
    window = AgentUserSpaceBrowser(spaces, space_id, payload.window_id);
  } else if (std::optional<std::string> shown =
                 WindowSpace(spaces, *payload.window_id)) {
    space_id = std::move(*shown);
    window = payload.window_id;
  }
  if (!window) {
    return AgentVerbResult::Fail(payload.window_id
                                     ? AgentErrorCode::kWindowNotOpen
                                     : AgentErrorCode::kSpaceNotOpen);
  }
  if (named) {
    *named = space_id;
  }
  const std::optional<std::vector<AgentUserTab>> tabs = spaces.Tabs(*window);
  if (!tabs) {
    // Mac :330-332 (a transient, never an empty list); not in the closed
    // table.
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "window_not_ready");
  }
  return AgentVerbResult::Ok(AgentSpaceTabsJson(*window, space_id, *tabs));
}

}  // namespace

std::optional<int64_t> AgentUserSpaceBrowser(const AgentUserSpaces& spaces,
                                             const std::string& space_id,
                                             std::optional<int64_t> window_id) {
  if (!IsUserSpace(space_id)) {
    return std::nullopt;
  }
  for (const AgentUserSpaceWindow& window : spaces.Windows()) {
    if (window.space_id == space_id &&
        (!window_id || window.window == *window_id)) {
      return window.window;
    }
  }
  return std::nullopt;
}

bool IsAgentUserSpaceReadVerb(std::string_view type) {
  return type == kList || type == kFocus || type == kListTabs;
}

AgentVerbResult RunAgentUserSpaceReadVerb(std::string_view type,
                                          std::string_view payload_json,
                                          const GlobalPreferences* preferences,
                                          AgentUserSpaces* spaces,
                                          std::string* named) {
  // Rule 7: the switch before the payload (Mac registerUserSpaceManaged,
  // ExtensionMessageRouter.swift:65-80).
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    return AgentVerbResult::Fail(*refusal);
  }
  if (!spaces) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  if (type == kList) {
    return List(*spaces);
  }
  if (type == kFocus) {
    return Focus(*spaces);
  }
  if (type == kListTabs) {
    return ListTabs(*spaces, payload_json, named);
  }
  return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
}

}  // namespace phi_client
