// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_profiles.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"

namespace phi_client {

namespace {

constexpr std::string_view kCreate = "agentSpace.profiles.create";
constexpr std::string_view kRename = "agentSpace.profiles.rename";

AgentVerbResult Invalid() {
  return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
}
// Mac's names the closed code table has no row for go out as
// invalid_payload with the name as the reason.
AgentVerbResult InvalidOrDuplicateName() {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         "invalid_or_duplicate_name");
}

// The trimmed name, or nullopt when there is none (MM:499-501, :528-530).
std::optional<std::string> TrimmedName(const AgentProfilePayload& payload) {
  if (!payload.display_name) {
    return std::nullopt;
  }
  std::string name = ProfileList::TrimName(*payload.display_name);
  if (name.empty()) {
    return std::nullopt;
  }
  return name;
}

// profiles.create (MM:495-521).
void Create(AgentProfileHost* host,
            const AgentProfilePayload& payload,
            const std::function<void(const AgentVerbResult&)>& reply) {
  const std::optional<std::string> name = TrimmedName(payload);
  if (!payload.is_object || !name) {
    reply(Invalid());
    return;
  }
  if (payload.agent_only) {
    // No agent-only profile on Linux (Mac makes one,
    // MM:506, ProfileManager.swift:270-276).
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                          "agent_only_not_supported"));
    return;
  }
  if (!host) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInternal));
    return;
  }
  // Mac ProfileManager.createProfile reads the list again and checks the
  // name first (ProfileManager.swift:255-263).
  if (host->AgentProfileList().CheckName(*name) !=
      ProfileList::NameCheck::kOk) {
    reply(InvalidOrDuplicateName());
    return;
  }
  host->CreateAgentProfile(*name, [reply](const std::string& profile_id) {
    if (profile_id.empty()) {
      reply(InvalidOrDuplicateName());  // MM:513-518.
      return;
    }
    reply(AgentVerbResult::Ok(
        AgentProfileCreatedJson(profile_id, /*agent_only=*/false)));
  });
}

// profiles.rename (MM:523-551): any profile, whoever made it.
AgentVerbResult Rename(AgentProfileHost* host,
                       const AgentProfilePayload& payload) {
  const std::optional<std::string> name = TrimmedName(payload);
  if (!payload.is_object || !payload.profile_id || !name) {
    return Invalid();
  }
  if (!host) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  const ProfileList& list = host->AgentProfileList();
  if (!list.Find(*payload.profile_id)) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "unknown_profile");
  }
  // ProfileManager.swift:556-564: no other profile's name, the case ignored.
  if (list.CheckName(*name, *payload.profile_id) !=
          ProfileList::NameCheck::kOk ||
      !host->RenameAgentProfile(*payload.profile_id, *name)) {
    return InvalidOrDuplicateName();  // MM:544-547.
  }
  return AgentVerbResult::Ok();
}

}  // namespace

bool IsAgentProfileVerb(std::string_view type) {
  return type == kCreate || type == kRename;
}

void RunAgentProfileVerb(
    const GlobalPreferences* preferences,
    AgentProfileHost* host,
    std::string_view type,
    std::string_view payload_json,
    const std::function<void(const AgentVerbResult&)>& reply) {
  // Rule 7: the switch before the payload (Mac registerUserSpaceManaged,
  // ExtensionMessageRouter.swift:65-80, :439-446).
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    reply(AgentVerbResult::Fail(*refusal));
    return;
  }
  const AgentProfilePayload payload = ReadAgentProfilePayload(payload_json);
  if (type == kCreate) {
    Create(host, payload, reply);
    return;
  }
  reply(Rename(host, payload));
}

}  // namespace phi_client
