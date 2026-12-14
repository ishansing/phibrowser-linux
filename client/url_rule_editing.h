// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_URL_RULE_EDITING_H_
#define CLIENT_URL_RULE_EDITING_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/url_rule_store.h"

namespace phi_client {

// The URL rules editor of the settings window (Mac
// URLRulesEditor, phibrowser-mac Sources/UserInterface/Sidebar/Spaces/
// SpaceURLRulesEditor.swift, "ED" below): how a typed value becomes a stored
// rule and back, and which writes one Save makes.

// A rule's match kind (Mac MatchType, ED:504-531). Linux offers the first
// four; an App rule (Mac's sourceApp, links opened from another app) is only
// recognised so that it is shown greyed and kept.
enum class UrlRuleKind { kDomainSuffix, kDomain, kDomainContains, kUrl, kApp };

// The page's word for a kind ("domain_suffix", "domain", "domain_contains",
// "url", "app"), and back (nullopt for any other word).
const char* UrlRuleKindName(UrlRuleKind kind);
std::optional<UrlRuleKind> UrlRuleKindOf(std::string_view name);

// A stored rule's (host, path prefix) pair.
struct EncodedRuleValue {
  std::string host;
  std::optional<std::string> path_prefix;
  bool operator==(const EncodedRuleValue&) const = default;
};

// Mac MatchType.encode (ED:566-613) for the four host kinds: a scheme up to
// "://" is dropped; kUrl splits at the first "/" into the host (a leading
// "*." and a port dropped) and the path (nullopt when empty); the others cut
// at the first "/", drop a port and add their own sigils ("*." + host,
// "*" + needle + "*"; an empty result stays empty). A port is cut only when
// everything after the last ":" is digits (ED:619-624). kApp gives an empty
// host: Linux never writes one.
EncodedRuleValue EncodeRuleValue(UrlRuleKind kind, std::string_view value);

// The kind and the text the editor shows for a stored rule (Mac
// MatchType.decode, ED:632-647).
struct DecodedRuleValue {
  UrlRuleKind kind = UrlRuleKind::kDomain;
  std::string value;
  bool operator==(const DecodedRuleValue&) const = default;
};
DecodedRuleValue DecodeRuleValue(std::string_view host,
                                 const std::optional<std::string>& path_prefix);

// The Kiosk target of a rule (Mac kioskRuleTargetId; the core's
// kKioskRuleTargetId). Linux offers no Kiosk.
inline constexpr char kKioskRuleTarget[] = "__phi_kiosk__";

// A stored rule this editor shows greyed and never writes or deletes: an App
// rule or a Kiosk target.
bool IsLockedUrlRule(const UrlRule& rule);

// The stored form of a pair as the store writes it (the core's
// NormalizedRuleHost and NormalizedRulePathPrefix; Mac
// LocalStore.normalizedRule): what Save compares a touched row with.
// Defined in client/store/, which sees the core.
EncodedRuleValue NormalizedRuleValue(const EncodedRuleValue& value);

// One row of the editor as Save hands it over: `store_id` "" for a row added
// in the editor; the rest as the user left it, with which of its controls the
// user touched since the editor opened (Mac RowDirty, ED:62-72: the value
// field, the kind, and the target menu, which touches `ask` alone when "Ask
// every time" is picked and both when a target is, ED:928-941).
struct UrlRuleRow {
  std::string store_id;
  UrlRuleKind kind = UrlRuleKind::kDomainSuffix;
  std::string value;
  std::string space_id;
  bool ask = false;
  bool value_touched = false;
  bool kind_touched = false;
  bool ask_touched = false;
  bool target_touched = false;
};

struct UrlRuleEditSet {
  std::vector<UrlRuleEdit> upserts;
  std::vector<std::string> deleted_ids;
  bool empty() const { return upserts.empty() && deleted_ids.empty(); }
};

// Mac computeEditSet (ED:365-478) against `stored`, the store's rules now:
// a row whose trimmed value encodes to an empty host is not written and, when
// it came from the store, is deleted; `removed_ids` (rows deleted in the
// editor) are deleted; a new row is written whole; a row from the store is
// written only when the user touched it and it differs from the stored rule
// (its content when the value, kind or ask was touched, its target when the
// target was), or whole under its own id when its rule has gone from the
// store meanwhile (ED:425-440). A locked rule is never written or deleted.
UrlRuleEditSet ComputeUrlRuleEditSet(
    const std::vector<UrlRuleRow>& rows,
    const std::vector<std::string>& removed_ids,
    const std::vector<UrlRule>& stored);

// The rules in the editor's order (Mac rulesInDisplayOrder, which
// URLRulesEditor.load reads, ED:162-166): grouped by target,
// the groups in the order of `space_order` (the stored Spaces in the strip's
// order), then the generic Incognito target, then Kiosk, then any other
// target; within a group the store's order.
std::vector<UrlRule> UrlRulesInEditorOrder(
    const std::vector<UrlRule>& rules,
    const std::vector<std::string>& space_order);

// The settings state's "url_rules" member: a JSON array of
// {"id", "kind", "value", "space_id", "ask", "locked"}, the kind and value as
// DecodeRuleValue gives them, `locked` as IsLockedUrlRule.
std::string UrlRulesJson(const std::vector<UrlRule>& rules);

// The page's Save (protocol/README.md, "Settings window"):
//   {"v":1,"type":"set_url_rules",
//    "rows":[{"id", "kind", "value", "space_id", "ask",
//             "touched":[any of "value", "kind", "ask", "target"]}],
//    "removed":[the ids of the stored rows deleted in the editor]}
// False for anything else (another type or version, a member missing or of
// the wrong kind, an unknown kind or touched word), leaving `*rows` and
// `*removed_ids` untouched. Defined in client/store/url_rules_json.cc, which
// reads JSON with the core's reader.
bool ParseUrlRulesSave(std::string_view json,
                       std::vector<UrlRuleRow>* rows,
                       std::vector<std::string>* removed_ids);

}  // namespace phi_client

#endif  // CLIENT_URL_RULE_EDITING_H_
