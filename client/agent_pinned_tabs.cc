// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_pinned_tabs.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/edited_url.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/trim.h"

namespace phi_client {

namespace {

// The names Mac answers with that the closed code table has no row for go
// out as invalid_payload with the name as the reason.
AgentVerbResult Reason(const char* reason) {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         reason);
}
AgentVerbResult Invalid() {
  return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
}

// The account's store; null while none is open (Mac no_account).
PinStore* StoreOf(AgentPinnedTabHost* host) {
  PinStore* store = host ? host->AgentPinStore() : nullptr;
  return store && store->Usable() ? store : nullptr;
}

const SpaceInfo* FindSpace(const std::vector<SpaceInfo>& spaces,
                           const std::string& id) {
  for (const SpaceInfo& space : spaces) {
    if (space.id == id) {
      return &space;
    }
  }
  return nullptr;
}

// Mac resolveProfileId (MM:1209-1228): by id or display name among every
// profile; none named, the active Space's profile (not an Incognito
// Space's), else the first profile, else the default one.
std::optional<std::string> ResolveProfile(
    AgentPinnedTabHost* host,
    const std::optional<std::string>& requested) {
  const std::vector<ProfileInfo> profiles = host->PinProfiles();
  if (requested && !requested->empty()) {
    for (const ProfileInfo& profile : profiles) {
      if (profile.id == *requested || profile.name == *requested) {
        return profile.id;
      }
    }
    return std::nullopt;
  }
  const std::string active = host->PinActiveSpaceId();
  if (!active.empty() && !IsIncognitoSpaceId(active)) {
    const std::vector<SpaceInfo> spaces = host->PinSpaces();
    if (const SpaceInfo* space = FindSpace(spaces, active)) {
      return space->profile_id;
    }
  }
  return profiles.empty() ? std::string(kDefaultProfileId)
                          : profiles.front().id;
}

// Mac resolvePinnedTabSpaceId (MM:1230-1242): the requested Space when it is
// the profile's, else the active Space when it is, else the profile's first,
// else the default Space; never an error. The two fallbacks pass over agent
// Spaces (they keep no records).
std::string ResolveSpace(AgentPinnedTabHost* host,
                         const std::optional<std::string>& requested,
                         const std::string& profile_id) {
  const std::vector<SpaceInfo> spaces = host->PinSpaces();
  const auto of_profile = [&](const std::string& id) {
    const SpaceInfo* space = FindSpace(spaces, id);
    return space && space->profile_id == profile_id;
  };
  if (requested && of_profile(*requested)) {
    return *requested;
  }
  std::string active = host->PinActiveSpaceId();
  if (!IsAgentSpaceId(active) && of_profile(active)) {
    return active;
  }
  for (const SpaceInfo& space : spaces) {
    if (space.profile_id == profile_id && !IsAgentSpaceId(space.id)) {
      return space.id;
    }
  }
  return host->PinDefaultSpaceId();
}

// The (profile, Space) a list or an add is for, or the refusal.
struct Owner {
  std::string profile_id;
  std::string space_id;
};
std::optional<AgentVerbResult> ResolveOwner(
    AgentPinnedTabHost* host,
    const AgentPinnedTabPayload& payload,
    Owner* owner) {
  const std::optional<std::string> profile =
      ResolveProfile(host, payload.profile_id);
  if (!profile) {
    return Reason("unknown_profile");
  }
  // Mac takes an agent Space; Linux refuses it.
  if (payload.space_id && IsAgentSpaceId(*payload.space_id)) {
    return Reason("agent_space");
  }
  owner->profile_id = *profile;
  owner->space_id = ResolveSpace(host, payload.space_id, *profile);
  return std::nullopt;
}

// An address as the store keeps it: trimmed (Mac trims for update,
// MM:1316-1318; for add it checks the trimmed form, MM:1276, and stores the
// raw one: Linux stores the trimmed one for both), a
// phi:// one in the framework's chrome:// form as the pinned tab editor
// keeps it (PinnedActions::Edit). Mac's URL(string:) is not repeated: only
// an empty address is refused.
std::optional<std::string> StoredUrl(const std::string& url) {
  const std::string trimmed = TrimSpaces(url);
  if (trimmed.empty()) {
    return std::nullopt;
  }
  return ForFrameworkUrl(trimmed);
}

AgentVerbResult WriteFailed() {
  return Reason("write_failed");
}

AgentVerbResult List(AgentPinnedTabHost* host,
                     const AgentPinnedTabPayload& payload) {
  PinStore* store = StoreOf(host);
  if (!store) {
    return Reason("no_account");
  }
  Owner owner;
  if (std::optional<AgentVerbResult> refusal =
          ResolveOwner(host, payload, &owner)) {
    return *refusal;
  }
  return AgentVerbResult::Ok(
      AgentPinnedTabListJson(store->Pins(owner.profile_id, owner.space_id),
                             owner.profile_id, owner.space_id));
}

// MM:1270-1294; written before the answer (Mac writes in the background).
AgentVerbResult Add(AgentPinnedTabHost* host,
                    const AgentPinnedTabPayload& payload) {
  const std::optional<std::string> url =
      payload.url ? StoredUrl(*payload.url) : std::nullopt;
  if (!payload.is_object || !url) {
    return Invalid();
  }
  PinStore* store = StoreOf(host);
  if (!store) {
    return Reason("no_account");
  }
  Owner owner;
  if (std::optional<AgentVerbResult> refusal =
          ResolveOwner(host, payload, &owner)) {
    return *refusal;
  }
  // Small choice 4: `index` is not read; CreatePin appends.
  const std::string guid = store->CreatePin(owner.profile_id, owner.space_id,
                                            *url, payload.title.value_or(""));
  if (guid.empty()) {
    return WriteFailed();
  }
  host->AgentPinWritten(guid, std::nullopt);
  return AgentVerbResult::Ok(
      AgentPinnedTabAddJson(guid, owner.profile_id, owner.space_id));
}

// MM:1296-1326: the record must be of the current scope (:1311-1315).
AgentVerbResult Update(AgentPinnedTabHost* host,
                       const AgentPinnedTabPayload& payload) {
  if (!payload.is_object || !payload.guid) {
    return Invalid();
  }
  const std::optional<std::string> url =
      payload.url ? StoredUrl(*payload.url) : std::nullopt;
  if (payload.url && !url) {
    return Invalid();
  }
  PinStore* store = StoreOf(host);
  if (!store) {
    return Reason("no_account");
  }
  const std::optional<ActivePinRecord> found = store->ActivePin(*payload.guid);
  if (!found) {
    return Reason("unknown_pinned_tab");
  }
  if (!url && !payload.title) {
    // LocalStore+PinnedTabScope.swift:417: nothing to write, still ok.
    return AgentVerbResult::Ok();
  }
  const std::string new_url = url.value_or(found->record.url);
  if (!store->UpdatePin(*payload.guid, new_url,
                        payload.title.value_or(found->record.title))) {
    return WriteFailed();
  }
  host->AgentPinWritten(*payload.guid, new_url != found->record.url
                                           ? std::optional<std::string>(new_url)
                                           : std::nullopt);
  return AgentVerbResult::Ok();
}

// MM:1328-1344: a hard delete in the current scope; answered once the
// store's synchronous write returned.
AgentVerbResult Remove(AgentPinnedTabHost* host,
                       const AgentPinnedTabPayload& payload) {
  if (!payload.is_object || !payload.guid) {
    return Invalid();
  }
  PinStore* store = StoreOf(host);
  if (!store) {
    return Reason("no_account");
  }
  const std::optional<ActivePinRecord> found = store->ActivePin(*payload.guid);
  if (!found) {
    return Reason("unknown_pinned_tab");
  }
  if (!store->RemovePin(*payload.guid, found->profile_id, found->space_id)) {
    return WriteFailed();
  }
  host->AgentPinWritten(*payload.guid, std::nullopt);
  return AgentVerbResult::Ok();
}

}  // namespace

AgentVerbResult RunAgentPinnedTabVerb(const GlobalPreferences* preferences,
                                      AgentPinnedTabHost* host,
                                      std::string_view type,
                                      std::string_view payload_json) {
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    return AgentVerbResult::Fail(*refusal);
  }
  const AgentPinnedTabPayload payload = ReadAgentPinnedTabPayload(payload_json);
  if (type == "agentSpace.pinnedTabs.list") {
    return List(host, payload);
  }
  if (type == "agentSpace.pinnedTabs.add") {
    return Add(host, payload);
  }
  if (type == "agentSpace.pinnedTabs.update") {
    return Update(host, payload);
  }
  if (type == "agentSpace.pinnedTabs.remove") {
    return Remove(host, payload);
  }
  return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
}

}  // namespace phi_client
