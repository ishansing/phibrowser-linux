// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_PROFILES_H_
#define CLIENT_AGENT_PROFILES_H_

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "client/agent_verbs.h"
#include "client/profile_list.h"

namespace phi_client {

class GlobalPreferences;

// agentSpace.profiles.create and agentSpace.profiles.rename: an agent makes a
// profile or renames any profile as Mac's router does (phibrowser-mac
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :495-551). profiles.delete is not registered (Linux has no
// agent-only profile).

// What the verbs need of the client: its one profile list and the paths the
// Settings page creates and renames through, so the Profiles pane and every
// other list follow. UI thread.
class AgentProfileHost {
 public:
  using Created = std::function<void(const std::string& profile_id)>;

  virtual ~AgentProfileHost() = default;
  // The profile list read again from the framework now (Mac refresh(),
  // ProfileManager.swift:255, :555).
  virtual const ProfileList& AgentProfileList() = 0;
  // Asks for a profile named `name` (trimmed, checked); `done` runs once,
  // after the profile is in the list, with its id, or with "" when none was
  // made.
  virtual void CreateAgentProfile(const std::string& name, Created done) = 0;
  // Renames `profile_id` to `name` (trimmed, checked). True when the list
  // read afterwards has the new name.
  virtual bool RenameAgentProfile(const std::string& profile_id,
                                  const std::string& name) = 0;
};

// Whether `type` is agentSpace.profiles.create or .rename.
bool IsAgentProfileVerb(std::string_view type);

// Runs one of them for the payload `payload_json`: the switch "Allow agents
// to operate your Spaces" first, then the payload, then `host`
// (null: internal). `reply` runs once; for a create, after the framework
// answered.
void RunAgentProfileVerb(
    const GlobalPreferences* preferences,
    AgentProfileHost* host,
    std::string_view type,
    std::string_view payload_json,
    const std::function<void(const AgentVerbResult&)>& reply);

// A profiles.* payload as Mac reads it (MM:497-506, :525-530): a member of
// another JSON type is as if absent. client/store/agent_profiles_json.cc.
struct AgentProfilePayload {
  bool is_object = false;
  std::optional<std::string> profile_id;
  std::optional<std::string> display_name;
  bool agent_only = false;
};
AgentProfilePayload ReadAgentProfilePayload(std::string_view payload_json);
// profiles.create's answer fields (MM:509-512): {profileId, agentOnly}.
std::string AgentProfileCreatedJson(const std::string& profile_id,
                                    bool agent_only);

}  // namespace phi_client

#endif  // CLIENT_AGENT_PROFILES_H_
