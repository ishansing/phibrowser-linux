// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_PINNED_TABS_H_
#define CLIENT_AGENT_PINNED_TABS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_verbs.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/space_model.h"

namespace phi_client {

class GlobalPreferences;

// agentSpace.pinnedTabs.list / add / update / remove: an agent reads and
// writes the user's pinned-tab records as Mac's router does (phibrowser-mac
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :1206-1344).

// What the verbs need of the shell (UI thread).
class AgentPinnedTabHost {
 public:
  virtual ~AgentPinnedTabHost() = default;
  // Every Space a window can show, the agent Spaces among them (Mac
  // SpaceManager.spaces; AgentUserSpaces::Spaces).
  virtual std::vector<SpaceInfo> PinSpaces() = 0;
  // Mac activeSpaceId (AgentUserSpaces::ActiveSpaceId); "" for none.
  virtual std::string PinActiveSpaceId() = 0;
  // Mac currentDefaultSpaceId.
  virtual std::string PinDefaultSpaceId() = 0;
  // The user's profiles in the client's order (Linux has no agent profile
  // to leave out of Mac's userAssignableProfiles).
  virtual std::vector<ProfileInfo> PinProfiles() = 0;
  // The account's pin store; null (or not usable) while none is open.
  virtual PinStore* AgentPinStore() = 0;
  // A write of the record `guid` landed: every Phi window shows its pinned
  // area again, as after the user's own pin edits. `new_url`: the record's
  // address changed, and every tab bound to it loads that address in place
  // (Mac syncPinnedTabMetadata -> navigateOpenPinnedTab,
  // BrowserState.swift:983-991, :1038-1044).
  virtual void AgentPinWritten(const std::string& guid,
                               const std::optional<std::string>& new_url) = 0;
};

// A verb's payload as Mac reads it (MM:1247-1333): each member present only
// when it is a string.
struct AgentPinnedTabPayload {
  bool is_object = false;
  std::optional<std::string> profile_id;
  std::optional<std::string> space_id;
  std::optional<std::string> guid;
  std::optional<std::string> url;
  std::optional<std::string> title;
};
// Defined in client/store/agent_pinned_tabs_json.cc.
AgentPinnedTabPayload ReadAgentPinnedTabPayload(std::string_view payload_json);
// pinnedTabs.list's answer (MM:1257-1266): {pinnedTabs:[{guid, url, title,
// index, profileId, spaceId}]}, `index` the place in the list.
std::string AgentPinnedTabListJson(const std::vector<PinRecord>& records,
                                   const std::string& profile_id,
                                   const std::string& space_id);
// pinnedTabs.add's answer (MM:1292): {guid, profileId, spaceId}.
std::string AgentPinnedTabAddJson(const std::string& guid,
                                  const std::string& profile_id,
                                  const std::string& space_id);

// Runs the verb `type` (one of the four) for an agent: refused while the
// switch "Allow agents to operate your Spaces" is off, before the payload is
// read (Mac registerUserSpaceManaged, ExtensionMessageRouter.swift:
// 65-80). `host` null answers as a store that is not open.
AgentVerbResult RunAgentPinnedTabVerb(const GlobalPreferences* preferences,
                                      AgentPinnedTabHost* host,
                                      std::string_view type,
                                      std::string_view payload_json);

}  // namespace phi_client

#endif  // CLIENT_AGENT_PINNED_TABS_H_
