// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_URL_RULE_STORE_H_
#define CLIENT_URL_RULE_STORE_H_

#include <optional>
#include <string>
#include <vector>

namespace phi_client {

// A Space URL rule as the store keeps it (Mac SpaceURLRule; the core's
// store::UrlRule without its sync bookkeeping). `host` is the stored form
// (Mac LocalStore.normalizedHost: trimmed, lowercased Unicode, the wildcard
// forms "*.x" and "*x*" kept); `path_prefix` nullopt matches any path.
struct UrlRule {
  std::string id;
  std::string sync_id;   // "" while the row has none.
  std::string space_id;  // A Space id, "space.incognito" or "__phi_kiosk__".
  std::string host;
  std::optional<std::string> path_prefix;
  bool ask = false;
  int sort_order = 0;
  bool operator==(const UrlRule&) const = default;
};

// One rule to write: `id` "" adds a rule, any other id rewrites that rule's
// target and content (Mac LocalStore.URLRuleDraft with every unit given).
// `sort_order` nullopt leaves the order to the store (a new rule last, a
// rewritten one where it was); a value places the rule at that index of its
// target's rules (an agent's move to another Space).
struct UrlRuleEdit {
  std::string id;
  std::string space_id;
  std::string host;
  std::optional<std::string> path_prefix;
  bool ask = false;
  std::optional<int> sort_order;
};

// Where the Space URL rules live: the account's local store (phi-client-core
// LocalStore, space_url_rule). The routing table, the editor and the agent's
// verbs read and write only through it. Used on the UI thread only.
class UrlRuleStore {
 public:
  virtual ~UrlRuleStore() = default;
  // Whether the store is open; a store that is not has no rules.
  virtual bool Usable() const = 0;
  // The live rules in the store's order (target Space, then sort order; Mac
  // getAllURLRules). Soft-deleted rows are not among them.
  virtual std::vector<UrlRule> Rules() = 0;
  // Writes `upserts` and deletes `deleted_ids` in one all-or-nothing write
  // (Mac applyURLRuleEdits; the core's ApplyUrlRuleEdits). False when the
  // store refused: nothing changed then. On the data core the call waits for
  // the core's answer and the re-read, so Rules() shows the batch
  // when it returns true.
  virtual bool ApplyEdits(const std::vector<UrlRuleEdit>& upserts,
                          const std::vector<std::string>& deleted_ids) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_URL_RULE_STORE_H_
