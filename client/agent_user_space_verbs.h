// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_USER_SPACE_VERBS_H_
#define CLIENT_AGENT_USER_SPACE_VERBS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_verbs.h"
#include "client/space_model.h"

namespace phi_client {

class GlobalPreferences;

// The agent's reads of the user's own Spaces: agentSpace.spaces.list,
// agentSpace.spaces.focus and
// agentSpace.spaces.listTabs, as Mac answers them
// (AgentSpaceRouter+Management.swift:55-87, :300-342, :454-484). Each is
// refused while "Allow agents to operate your Spaces" is off, before its
// payload is read (Mac registerUserSpaceManaged,
// ExtensionMessageRouter.swift:65-80). No owner, keep-alive or profile check
// and no telemetry.

// How the sidebar files a tab (Mac agentTabInventory's `kind`,
// BrowserState.swift:1312-1338): bound to a pinned record, opened from a
// bookmark (a split bound to one included), or a normal tab.
enum class AgentTabKind { kNormal, kPinned, kBookmark };

// One tab of a user Space's Browser, as spaces.listTabs reports it.
struct AgentUserTab {
  int32_t id = 0;
  std::string url;
  std::string title;
  bool active = false;
  AgentTabKind kind = AgentTabKind::kNormal;
};

// A Browser of a Space that a normal Phi window holds (Mac's
// SpaceSessionController of browserType .normal; its windowId is the
// Browser's id here too).
struct AgentUserSpaceWindow {
  int64_t window = 0;
  std::string space_id;
};

// What the reads see of the Phi windows: the shell controller's (UI thread).
class AgentUserSpaces {
 public:
  virtual ~AgentUserSpaces() = default;
  // Every Space a window can show, in the strip's order: the stored ones,
  // the Incognito Spaces and the agent Spaces (Mac SpaceManager.spaces).
  virtual std::vector<SpaceInfo> Spaces() const = 0;
  // The Space holding the default role (Mac currentDefaultSpaceId).
  virtual std::string DefaultSpaceId() const = 0;
  // Where the user is (Mac activeSpaceId, SpaceManager.swift:1159-1161): the
  // current Space of the normal Phi window used last; "" for none.
  virtual std::string ActiveSpaceId() const = 0;
  // Every Browser of a Space in a normal Phi window (a standalone incognito
  // window has no Space; an agent task's Browser is in none), those of the
  // window used last first.
  virtual std::vector<AgentUserSpaceWindow> Windows() const = 0;
  // The tabs of the Browser `window` in strip order; nullopt when they
  // cannot be read now.
  virtual std::optional<std::vector<AgentUserTab>> Tabs(int64_t window) = 0;
};

// Mac spaceWindow (AgentSpaceRouter+Management.swift:889-911): the Browser
// of the user Space `space_id` in a normal Phi window, the one of the window
// used last first; an agent Space has none here (its windows are the
// task's), and an Incognito Space's Browser is no normal window (:893).
// `window_id` narrows to that one Browser. Shared with the layout verbs'
// spaceId path.
std::optional<int64_t> AgentUserSpaceBrowser(const AgentUserSpaces& spaces,
                                             const std::string& space_id,
                                             std::optional<int64_t> window_id);

// Whether `type` is one of the three verbs.
bool IsAgentUserSpaceReadVerb(std::string_view type);

// Answers one of the three verbs. `preferences` holds the switch (null:
// off); `spaces` may be null only while the switch is off. `named`, when
// given, is set to the user Space spaces.listTabs resolved to a Browser of:
// the Space it names for the agent's debugging scope (Windows
// names a scoped verb's Space once its scope is valid,
// phi_control_dispatcher.cc:1013-1015); untouched otherwise.
AgentVerbResult RunAgentUserSpaceReadVerb(std::string_view type,
                                          std::string_view payload_json,
                                          const GlobalPreferences* preferences,
                                          AgentUserSpaces* spaces,
                                          std::string* named = nullptr);

// The JSON of the three verbs (client/store/agent_user_space_json.cc).

// spaces.listTabs' payload: {spaceId?, windowId?} (helpers.mjs:7190-7191);
// a field of another type is absent (Mac `as? String`, `as? Int`).
struct AgentListTabsPayload {
  std::optional<std::string> space_id;
  std::optional<int64_t> window_id;
};
AgentListTabsPayload ReadAgentListTabsPayload(std::string_view payload_json);

// One row of spaces.list (Mac :67-84).
struct AgentSpaceRow {
  SpaceInfo space;
  std::string theme_id;
  int sort_order = 0;
  bool is_default = false;
  bool is_active = false;
  std::vector<int64_t> window_ids;
};
// {spaces:[{spaceId, name, colorHex, themeId, iconName, profileId,
// sortOrder, isDefault, isActive, windowIds}]}
std::string AgentSpaceListJson(const std::vector<AgentSpaceRow>& rows);

// spaces.focus (Mac :462-482).
struct AgentSpaceFocus {
  std::string space_id;
  std::string space_name;
  bool is_agent_space = false;
  bool is_incognito = false;
  std::optional<int64_t> window_id;
  std::optional<AgentUserTab> tab;
};
// {spaceId, spaceName, isAgentSpace, isIncognito, windowId?,
// tab?:{tabId, url, title}}
std::string AgentSpaceFocusJson(const AgentSpaceFocus& focus);

// spaces.listTabs (Mac :329-339): {windowId, spaceId, tabs:[{tabId, url,
// title, active, kind}]}.
std::string AgentSpaceTabsJson(int64_t window,
                               const std::string& space_id,
                               const std::vector<AgentUserTab>& tabs);

}  // namespace phi_client

#endif  // CLIENT_AGENT_USER_SPACE_VERBS_H_
