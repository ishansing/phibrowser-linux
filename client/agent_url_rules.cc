// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_url_rules.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/space_model.h"
#include "client/url_routing_table.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"

namespace phi_client {

namespace {

// The names Mac answers with (MM:731, :742, :776) that the closed code table
// has no row for go out as invalid_payload with the name as the reason
// protocol 1 answers the name itself, as Mac.
AgentVerbResult UnknownSpace() {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         "unknown_space");
}
AgentVerbResult UnknownRule() {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         "unknown_rule");
}
AgentVerbResult Invalid() {
  return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
}

// Mac isValidRuleTarget (MM:683-692): a user Space that is not an agent or
// an Incognito Space, or the generic Incognito target.
bool IsValidRuleTarget(AgentUrlRuleHost* host, const std::string& space_id) {
  if (space_id == kIncognitoRuleTarget) {
    return true;
  }
  return host && !IsAgentSpaceId(space_id) && !IsIncognitoSpaceId(space_id) &&
         host->IsStoredSpace(space_id);
}

// The host as the store keeps it (trimmed, lowercased; the core's
// normalization, which Mac's trimming and lowercasing before the write
// feed, MM:722, :779-781). Empty is refused (MM:723, :782).
std::string StoredHost(const std::string& host) {
  return NormalizedRuleValue({host, std::nullopt}).host;
}

// Writes and answers after the write (MM:739-755: ok means committed).
AgentVerbResult Write(AgentUrlRuleHost* host,
                      const std::vector<UrlRuleEdit>& upserts,
                      const std::vector<std::string>& deleted) {
  if (!host || !host->WriteAgentUrlRules(upserts, deleted)) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "write_failed");
  }
  return AgentVerbResult::Ok();
}

std::vector<UrlRule> Rules(AgentUrlRuleHost* host) {
  return host ? host->AgentUrlRules() : std::vector<UrlRule>();
}

// The rule `id` of `all`; null when there is none (unknown_rule, MM:775-778,
// :841-844).
const UrlRule* FindRule(const std::vector<UrlRule>& all,
                        const std::string& id) {
  const auto found =
      std::find_if(all.begin(), all.end(),
                   [&id](const UrlRule& rule) { return rule.id == id; });
  return found == all.end() ? nullptr : &*found;
}

// urlRules.add (MM:713-757): one new rule; the store gives it its id and
// puts it last in its Space's rules (Mac's urlRuleAddEdits, MM:625-639).
AgentVerbResult Add(AgentUrlRuleHost* host,
                    const AgentUrlRulePayload& payload) {
  if (!payload.space_id || !payload.host) {
    return Invalid();
  }
  const std::string stored_host = StoredHost(*payload.host);
  if (stored_host.empty()) {
    return Invalid();
  }
  if (!IsValidRuleTarget(host, *payload.space_id)) {
    return UnknownSpace();
  }
  UrlRuleEdit edit;
  edit.space_id = *payload.space_id;
  edit.host = stored_host;
  edit.path_prefix = payload.path_prefix;
  edit.ask = payload.ask.value_or(false);
  return Write(host, {edit}, {});
}

// urlRules.update (MM:759-826): one rule by id under the same id; what the
// payload leaves out keeps its value. In its own Space the rule keeps its
// place; moved, it goes last in the new Space's rules (Mac
// urlRuleUpdateEdits, MM:641-672).
AgentVerbResult Update(AgentUrlRuleHost* host,
                       const AgentUrlRulePayload& payload) {
  if (!payload.id) {
    return Invalid();
  }
  const std::vector<UrlRule> all = Rules(host);
  const UrlRule* existing = FindRule(all, *payload.id);
  if (!existing) {
    return UnknownRule();
  }
  const std::string stored_host =
      payload.host ? StoredHost(*payload.host) : existing->host;
  if (stored_host.empty()) {
    return Invalid();
  }
  UrlRuleEdit edit;
  edit.id = existing->id;
  edit.space_id = payload.space_id.value_or(existing->space_id);
  edit.host = stored_host;
  // MM:786-793: a pathPrefix that is there but not a string clears it.
  edit.path_prefix =
      payload.has_path_prefix ? payload.path_prefix : existing->path_prefix;
  edit.ask = payload.ask.value_or(existing->ask);
  if (edit.space_id != existing->space_id) {
    if (!IsValidRuleTarget(host, edit.space_id)) {
      return UnknownSpace();
    }
    edit.sort_order = static_cast<int>(std::count_if(
        all.begin(), all.end(),
        [&](const UrlRule& rule) { return rule.space_id == edit.space_id; }));
  }
  return Write(host, {edit}, {});
}

// urlRules.delete (MM:828-864): one rule by id, the store's soft delete.
AgentVerbResult Delete(AgentUrlRuleHost* host,
                       const AgentUrlRulePayload& payload) {
  if (!payload.id) {
    return Invalid();
  }
  if (!FindRule(Rules(host), *payload.id)) {
    return UnknownRule();
  }
  return Write(host, {}, {*payload.id});
}

}  // namespace

AgentVerbResult RunAgentUrlRuleVerb(const GlobalPreferences* preferences,
                                    AgentUrlRuleHost* host,
                                    std::string_view type,
                                    std::string_view payload_json) {
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    return AgentVerbResult::Fail(*refusal);
  }
  if (type == "agentSpace.urlRules.list") {
    // MM:697-711: no payload is read.
    return AgentVerbResult::Ok(AgentUrlRuleListJson(Rules(host)));
  }
  const AgentUrlRulePayload payload = ReadAgentUrlRulePayload(payload_json);
  if (!payload.is_object) {
    return Invalid();
  }
  if (type == "agentSpace.urlRules.add") {
    return Add(host, payload);
  }
  if (type == "agentSpace.urlRules.update") {
    return Update(host, payload);
  }
  if (type == "agentSpace.urlRules.delete") {
    return Delete(host, payload);
  }
  return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
}

}  // namespace phi_client
