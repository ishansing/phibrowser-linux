// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_SPACE_MANAGEMENT_H_
#define CLIENT_AGENT_SPACE_MANAGEMENT_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/space_model.h"

namespace phi_client {

class GlobalPreferences;

// What agentSpace.spaces.create and agentSpace.spaces.update ask of the
// user's Spaces: the shell controller's Space store and Space
// strip, so a unit test can stand in for them. UI thread.
class AgentUserSpaceHost {
 public:
  enum class SpaceKind { kNone, kStored, kAgent, kIncognito };

  virtual ~AgentUserSpaceHost() = default;
  // Which kind of Space `space_id` is; kNone for an id the client does not
  // have.
  virtual SpaceKind KindOfSpace(const std::string& space_id) const = 0;
  // The stored Space `space_id`; null for any other.
  virtual const SpaceInfo* StoredSpace(const std::string& space_id) const = 0;
  // The client's profiles, in the order the pages list them.
  virtual std::vector<ProfileInfo> SpaceProfiles() const = 0;
  // The Space the focused normal Phi window shows (Mac activeSpaceId); ""
  // when there is no such window.
  virtual std::string ActiveSpace() const = 0;
  // The profile the Space `space_id` (any kind) is bound to; "" for none.
  virtual std::string ProfileOfUserSpace(const std::string& space_id) const = 0;
  // Stores `space` (its name, icon, theme, colour and profile) at the end of
  // the list and sends the strips the new list; with `activate` the focused
  // normal Phi window goes to it. The new id, "" when nothing was made.
  virtual std::string CreateUserSpace(const SpaceInfo& space,
                                      bool activate) = 0;
  // Writes what is given to the stored Space `space_id`, as the strip's own
  // rename, icon and colour do.
  virtual void UpdateUserSpace(const std::string& space_id,
                               const std::optional<std::string>& name,
                               const std::optional<std::string>& icon,
                               const std::optional<std::string>& theme) = 0;
};

// Whether `type` is one of agentSpace.spaces.create, .update, .delete.
bool IsAgentSpaceManagementVerb(std::string_view type);

// Runs one of them for the payload `payload_json` (a JSON object's text):
// the switch "Allow agents to operate your Spaces" first
// (AgentUserSpaceOperationsRefusal over `preferences`), then the payload,
// then `host` (null: internal).
AgentVerbResult RunAgentSpaceManagementVerb(
    AgentUserSpaceHost* host,
    const GlobalPreferences* preferences,
    std::string_view type,
    std::string_view payload_json);

// The fields of a spaces.create / spaces.update payload as Mac reads them
// (MM:95-112, :157-158): a field of another JSON type is as if absent.
// client/store/agent_space_management_json.cc.
struct AgentSpacePayload {
  bool valid = false;  // A JSON object.
  std::optional<std::string> space_id;
  std::optional<std::string> name;
  std::optional<std::string> theme_id;
  std::optional<std::string> color_hex;
  std::optional<std::string> icon_name;
  std::optional<std::string> profile_id;
  bool activate = false;
};
AgentSpacePayload ReadAgentSpacePayload(std::string_view payload_json);
// The answers: {spaceId, profileId, themeId, iconName} of a create (MM:149-
// 150) and {themeId[, iconName]} of an update (MM:190-193).
std::string AgentSpaceCreatedJson(const std::string& space_id,
                                  const std::string& profile_id,
                                  const std::string& theme_id,
                                  const std::string& icon_name);
std::string AgentSpaceUpdatedJson(const std::string& theme_id,
                                  const std::optional<std::string>& icon_name);

// The built-in theme a colour snaps to (Mac BrowserMigrationSpaceTheme.
// resolved, BrowserMigrationPlanner.swift:339-385): by hue, the default
// theme for a colour without one. `hex` is "#RRGGBB" or "RRGGBB".
std::string NearestThemeId(std::string_view hex);

}  // namespace phi_client

#endif  // CLIENT_AGENT_SPACE_MANAGEMENT_H_
