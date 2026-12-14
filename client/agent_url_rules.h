// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_URL_RULES_H_
#define CLIENT_AGENT_URL_RULES_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_verbs.h"
#include "client/url_rule_store.h"

namespace phi_client {

class GlobalPreferences;

// agentSpace.urlRules.list / add / update / delete: an agent reads and writes
// the user's Space URL rules as Mac's router does (phibrowser-mac
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :683-864).

// What the verbs need of the shell: the rule store as the Settings editor
// uses it, and the user's Spaces.
class AgentUrlRuleHost {
 public:
  virtual ~AgentUrlRuleHost() = default;
  // The committed rules (Mac storedRules, MM:674-681); none while the store
  // is not open.
  virtual std::vector<UrlRule> AgentUrlRules() = 0;
  // Whether `space_id` is one of the user's stored Spaces.
  virtual bool IsStoredSpace(const std::string& space_id) = 0;
  // Writes in one all-or-nothing write and, once it landed, pushes the
  // routing table again, as a Save of the editor does. False: nothing
  // changed.
  virtual bool WriteAgentUrlRules(const std::vector<UrlRuleEdit>& upserts,
                                  const std::vector<std::string>& deleted) = 0;
};

// A verb's payload as Mac reads it (MM:717-864): each member present only
// when it has Mac's type; `has_path_prefix` says whether the key is there at
// all (update clears the path with a null, MM:786-793).
struct AgentUrlRulePayload {
  bool is_object = false;
  std::optional<std::string> id;
  std::optional<std::string> space_id;
  std::optional<std::string> host;
  bool has_path_prefix = false;
  std::optional<std::string> path_prefix;
  std::optional<bool> ask;
};
// Defined in client/store/agent_url_rules_json.cc.
AgentUrlRulePayload ReadAgentUrlRulePayload(std::string_view payload_json);
// urlRules.list's answer (MM:697-711): {rules:[{id, spaceId, host,
// pathPrefix (null for any path), ask, sortOrder}]} in the store's order.
std::string AgentUrlRuleListJson(const std::vector<UrlRule>& rules);

// Runs the verb `type` (one of the four) for an agent: refused while the
// switch "Allow agents to operate your Spaces" is off, before the payload is
// read (Mac registerUserSpaceManaged, ExtensionMessageRouter.swift:
// 65-80, :451-465). `host` null answers as a store that is not open.
AgentVerbResult RunAgentUrlRuleVerb(const GlobalPreferences* preferences,
                                    AgentUrlRuleHost* host,
                                    std::string_view type,
                                    std::string_view payload_json);

}  // namespace phi_client

#endif  // CLIENT_AGENT_URL_RULES_H_
