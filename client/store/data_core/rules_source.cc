// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/rules_source.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/url_routing_table.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/model/rules_view.h"

namespace phi_client::data_core {

namespace {

std::string TargetId(const model::RuleView& rule) {
  switch (rule.target) {
    case model::RuleView::Target::kDefaultSpace:
      return kDataCoreDefaultSpaceId;
    case model::RuleView::Target::kSpace:
      return rule.space;
    case model::RuleView::Target::kKiosk:
      return kKioskRuleTarget;
    case model::RuleView::Target::kIncognito:
      return kIncognitoRuleTarget;
  }
  return std::string();
}

// The core's name of a rule's target (phi_host.proto RuleTarget): the
// client's names of the default Space, the generic Incognito and Kiosk,
// any other name a Space id (one the core has not got it refuses with
// UNAVAILABLE_OWNER, data_rules.rs writable).
host_v1::RuleTarget TargetOf(const std::string& space_id) {
  host_v1::RuleTarget target;
  if (space_id == kDataCoreDefaultSpaceId) {
    target.kind.emplace<host_v1::RuleTarget::kDefaultSpace>();
  } else if (space_id == kIncognitoRuleTarget) {
    target.kind.emplace<host_v1::RuleTarget::kIncognito>();
  } else if (space_id == kKioskRuleTarget) {
    target.kind.emplace<host_v1::RuleTarget::kKiosk>();
  } else {
    target.kind.emplace<host_v1::RuleTarget::kSpace>(space_id);
  }
  return target;
}

// The content as given: the core normalises it, as the old store does
// (normalize.rs; phi_url_rule_normalize.cc).
host_v1::RuleContent ContentOf(const UrlRuleEdit& edit) {
  host_v1::RuleContent content;
  content.host = edit.host;
  content.path_prefix = edit.path_prefix;
  content.ask = edit.ask;
  return content;
}

std::optional<int64_t> IndexOf(const UrlRuleEdit& edit) {
  return edit.sort_order ? std::optional<int64_t>(*edit.sort_order)
                         : std::nullopt;
}

}  // namespace

bool RulesSource::Usable() const {
  return access_.usable();
}

std::vector<UrlRule> RulesSource::Rules() {
  std::vector<UrlRule> result;
  const std::shared_ptr<const model::RulesView> view = access_.model().rules();
  if (!access_.usable() || !view) {
    return result;
  }
  result.reserve(view->rules.size());
  for (const model::RuleView& row : view->rules) {
    UrlRule rule;
    rule.id = row.id;
    // The core keeps no sync id on a rule row (phi_host.proto RuleRow);
    // the routing table uses it only to break ties (url_routing_table.cc).
    rule.space_id = TargetId(row);
    rule.host = row.host;
    rule.path_prefix = row.path_prefix;
    rule.ask = row.ask;
    rule.sort_order = static_cast<int>(row.sort_order);
    result.push_back(std::move(rule));
  }
  std::stable_sort(
      result.begin(), result.end(), [](const UrlRule& a, const UrlRule& b) {
        return a.space_id != b.space_id ? a.space_id < b.space_id
                                        : a.sort_order < b.sort_order;
      });
  return result;
}

// One EditRules for the whole call, waited for on the UI thread; the old
// store's answers (core_space_source.cc ApplyUrlRuleEdits, phi_local_store.cc
// ApplyUrlRuleEdits).
bool RulesSource::ApplyEdits(const std::vector<UrlRuleEdit>& upserts,
                             const std::vector<std::string>& deleted_ids) {
  if (!access_.usable()) {
    return false;  // The old store's "not open" answer: no line.
  }
  if (upserts.empty() && deleted_ids.empty()) {
    return true;
  }
  // The core refuses a whole batch with a rule that has no target or host
  // (convert.rs local_space; normalize.rs); the old store stores it, no caller
  // sends it. Refused here with one line that names no rule, nothing submitted.
  for (const UrlRuleEdit& edit : upserts) {
    if (edit.space_id.empty() || edit.host.empty()) {
      LogUnwritten("ApplyEdits", "a rule without a target or a host");
      return false;
    }
  }
  // The ids the core has now; a rule edited under another id is gone
  // (deleted elsewhere, or never the core's).
  std::set<std::string> known;
  if (const std::shared_ptr<const model::RulesView> view =
          access_.model().rules()) {
    for (const model::RuleView& row : view->rules) {
      known.insert(row.id);
    }
  }
  host_v1::Command command;
  host_v1::EditRules& batch =
      command.kind.emplace<host_v1::Command::kEditRules>();
  for (const UrlRuleEdit& edit : upserts) {
    if (!edit.id.empty() && known.count(edit.id) != 0) {
      host_v1::RuleEdit& rewrite = batch.edits.emplace_back();
      rewrite.id = edit.id;
      rewrite.content = ContentOf(edit);
      rewrite.target = TargetOf(edit.space_id);
      rewrite.index = IndexOf(edit);
      continue;
    }
    // A new rule; or a touched rule that is gone, written again as a complete
    // draft (Mac SpaceURLRulesEditor.swift:424-439): the core takes no id from
    // the host, so it comes back under a new one.
    host_v1::RuleCreate& create = batch.creates.emplace_back();
    create.content = ContentOf(edit);
    create.target = TargetOf(edit.space_id);
    create.index = IndexOf(edit);
  }
  // Deletes as given: one the core has not got is ignored there, as the
  // old store ignores it (rules.rs plan; phi_local_store.cc step 7).
  batch.deletes = deleted_ids;
  return Write(std::move(command));
}

bool RulesSource::Write(host_v1::Command command) {
  model::Families reads;
  // EditRules changes RULES only (DC crates/phi-store/src/data_read.rs).
  reads.Add(host_v1::Family::kRules);
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Execute(std::move(command), reads, &why);
  if (wrote_) {
    wrote_();
  }
  if (!completed) {
    LogUnwritten("ApplyEdits", why);
    return false;
  }
  const host_v1::Outcome* outcome =
      std::get_if<host_v1::Completed::kOutcome>(&completed->result);
  if (outcome && (outcome->kind.index() == host_v1::Outcome::kChanged ||
                  outcome->kind.index() == host_v1::Outcome::kUnchanged ||
                  outcome->kind.index() == host_v1::Outcome::kRulesCreated)) {
    return true;
  }
  LogUnwritten("ApplyEdits", Unwritten(*completed));
  return false;
}

}  // namespace phi_client::data_core
