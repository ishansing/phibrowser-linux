// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/url_rule_editing.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/values.h"
#include "client/json_write.h"
#include "client/url_routing_table.h"
#include "client/url_rule_store.h"

namespace phi_client {

namespace {

struct KindName {
  UrlRuleKind kind;
  const char* name;
};

constexpr KindName kKindNames[] = {
    {UrlRuleKind::kDomainSuffix, "domain_suffix"},
    {UrlRuleKind::kDomain, "domain"},
    {UrlRuleKind::kDomainContains, "domain_contains"},
    {UrlRuleKind::kUrl, "url"},
    {UrlRuleKind::kApp, "app"},
};

// Mac SpaceRoutingRule.sourceAppHostPrefix (Space.swift:111-116).
constexpr std::string_view kAppPrefix = "app:";

// "*." dropped once from the front (ED:592, :602, :605).
std::string_view WithoutWildcard(std::string_view host) {
  return host.starts_with("*.") ? host.substr(2) : host;
}

// Mac stripPort (ED:619-624): cut at the last ':' only when what follows is
// one or more digits.
std::string_view WithoutPort(std::string_view host) {
  const size_t colon = host.rfind(':');
  if (colon == std::string_view::npos) {
    return host;
  }
  const std::string_view port = host.substr(colon + 1);
  if (port.empty() || !std::all_of(port.begin(), port.end(), [](char c) {
        return c >= '0' && c <= '9';
      })) {
    return host;
  }
  return host.substr(0, colon);
}

// The bundle id of an App rule host, lowercased; nullopt when `host` is none
// (Mac sourceAppBundleId, Space.swift:111-116).
std::optional<std::string> AppBundleId(std::string_view host) {
  if (host.size() <= kAppPrefix.size()) {
    return std::nullopt;
  }
  for (size_t i = 0; i < kAppPrefix.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(host[i])) != kAppPrefix[i]) {
      return std::nullopt;
    }
  }
  std::string id(host.substr(kAppPrefix.size()));
  for (char& c : id) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return id;
}

}  // namespace

const char* UrlRuleKindName(UrlRuleKind kind) {
  for (const KindName& entry : kKindNames) {
    if (entry.kind == kind) {
      return entry.name;
    }
  }
  return "";
}

std::optional<UrlRuleKind> UrlRuleKindOf(std::string_view name) {
  for (const KindName& entry : kKindNames) {
    if (name == entry.name) {
      return entry.kind;
    }
  }
  return std::nullopt;
}

EncodedRuleValue EncodeRuleValue(UrlRuleKind kind, std::string_view value) {
  if (kind == UrlRuleKind::kApp) {
    return {};
  }
  std::string_view work = value;
  if (const size_t scheme = work.find("://");
      scheme != std::string_view::npos) {
    work = work.substr(scheme + 3);
  }
  const size_t slash = work.find('/');
  if (kind == UrlRuleKind::kUrl) {
    std::string_view host_part = work;
    std::string_view path_part;
    if (slash != std::string_view::npos) {
      host_part = work.substr(0, slash);
      path_part = work.substr(slash);
    }
    EncodedRuleValue out;
    out.host = std::string(WithoutPort(WithoutWildcard(host_part)));
    if (!path_part.empty()) {
      out.path_prefix = std::string(path_part);
    }
    return out;
  }
  if (slash != std::string_view::npos) {
    work = work.substr(0, slash);
  }
  work = WithoutPort(work);
  switch (kind) {
    case UrlRuleKind::kDomainSuffix: {
      const std::string_view bare = WithoutWildcard(work);
      return {bare.empty() ? std::string() : "*." + std::string(bare),
              std::nullopt};
    }
    case UrlRuleKind::kDomainContains: {
      // Only the stars at either end go (Mac trimmingCharacters "*").
      const size_t first = work.find_first_not_of('*');
      if (first == std::string_view::npos) {
        return {};
      }
      const size_t last = work.find_last_not_of('*');
      return {"*" + std::string(work.substr(first, last - first + 1)) + "*",
              std::nullopt};
    }
    case UrlRuleKind::kDomain:
    case UrlRuleKind::kUrl:
    case UrlRuleKind::kApp:
      break;
  }
  return {std::string(WithoutWildcard(work)), std::nullopt};
}

DecodedRuleValue DecodeRuleValue(
    std::string_view host,
    const std::optional<std::string>& path_prefix) {
  const bool has_path = path_prefix && !path_prefix->empty();
  if (!has_path) {
    if (std::optional<std::string> app = AppBundleId(host)) {
      return {UrlRuleKind::kApp, std::move(*app)};
    }
  }
  if (has_path) {
    return {UrlRuleKind::kUrl, std::string(host) + *path_prefix};
  }
  // Contains before suffix: "*.git.*" is a needle (ED:626-631).
  if (host.size() > 2 && host.starts_with('*') && host.ends_with('*')) {
    return {UrlRuleKind::kDomainContains,
            std::string(host.substr(1, host.size() - 2))};
  }
  if (host.starts_with("*.")) {
    return {UrlRuleKind::kDomainSuffix, std::string(host.substr(2))};
  }
  return {UrlRuleKind::kDomain, std::string(host)};
}

bool IsLockedUrlRule(const UrlRule& rule) {
  return rule.space_id == kKioskRuleTarget ||
         DecodeRuleValue(rule.host, rule.path_prefix).kind == UrlRuleKind::kApp;
}

UrlRuleEditSet ComputeUrlRuleEditSet(
    const std::vector<UrlRuleRow>& rows,
    const std::vector<std::string>& removed_ids,
    const std::vector<UrlRule>& stored) {
  const auto find = [&](const std::string& id) -> const UrlRule* {
    for (const UrlRule& rule : stored) {
      if (rule.id == id) {
        return &rule;
      }
    }
    return nullptr;
  };
  // A locked rule is never written or deleted, whatever the page sends.
  const auto locked = [&](const std::string& id) {
    const UrlRule* rule = find(id);
    return rule && IsLockedUrlRule(*rule);
  };
  UrlRuleEditSet edits;
  const auto remove = [&](const std::string& id) {
    if (!id.empty() && !locked(id) &&
        std::find(edits.deleted_ids.begin(), edits.deleted_ids.end(), id) ==
            edits.deleted_ids.end()) {
      edits.deleted_ids.push_back(id);
    }
  };
  for (const UrlRuleRow& row : rows) {
    // Mac trims whitespace and newlines (ED:386).
    constexpr std::string_view kSpace = " \t\n\r\f\v";
    std::string_view value = row.value;
    const size_t first = value.find_first_not_of(kSpace);
    value =
        first == std::string_view::npos
            ? std::string_view()
            : value.substr(first, value.find_last_not_of(kSpace) - first + 1);
    const EncodedRuleValue encoded =
        value.empty() ? EncodedRuleValue() : EncodeRuleValue(row.kind, value);
    if (encoded.host.empty()) {
      remove(row.store_id);  // ED:392-395: cleared means deleted.
      continue;
    }
    UrlRuleEdit edit{row.store_id,        row.space_id, encoded.host,
                     encoded.path_prefix, row.ask,      std::nullopt};
    if (row.store_id.empty()) {
      edits.upserts.push_back(std::move(edit));  // ED:408-419.
      continue;
    }
    const bool content_touched =
        row.value_touched || row.kind_touched || row.ask_touched;
    if (!content_touched && !row.target_touched) {
      continue;  // ED:421-424: an untouched row is never written.
    }
    const UrlRule* current = find(row.store_id);
    if (!current) {
      edits.upserts.push_back(std::move(edit));  // ED:425-440: recovery.
      continue;
    }
    if (IsLockedUrlRule(*current)) {
      continue;
    }
    // ED:442-466: each touched unit only when it differs from the store.
    const bool content =
        content_touched &&
        (NormalizedRuleValue(encoded) !=
             EncodedRuleValue{current->host, current->path_prefix} ||
         current->ask != row.ask);
    const bool target = row.target_touched && current->space_id != row.space_id;
    if (!content && !target) {
      continue;
    }
    if (!content) {
      edit.host = current->host;
      edit.path_prefix = current->path_prefix;
      edit.ask = current->ask;
    }
    if (!target) {
      edit.space_id = current->space_id;
    }
    edits.upserts.push_back(std::move(edit));
  }
  for (const std::string& id : removed_ids) {
    remove(id);
  }
  return edits;
}

std::vector<UrlRule> UrlRulesInEditorOrder(
    const std::vector<UrlRule>& rules,
    const std::vector<std::string>& space_order) {
  const auto group = [&](const UrlRule& rule) {
    const auto at =
        std::find(space_order.begin(), space_order.end(), rule.space_id);
    if (at != space_order.end()) {
      return static_cast<size_t>(at - space_order.begin());
    }
    if (rule.space_id == kIncognitoRuleTarget) {
      return space_order.size();
    }
    return space_order.size() + (rule.space_id == kKioskRuleTarget ? 1 : 2);
  };
  std::vector<UrlRule> ordered = rules;
  std::stable_sort(
      ordered.begin(), ordered.end(),
      [&](const UrlRule& a, const UrlRule& b) { return group(a) < group(b); });
  return ordered;
}

std::string UrlRulesJson(const std::vector<UrlRule>& rules) {
  base::ListValue list;
  for (const UrlRule& rule : rules) {
    const DecodedRuleValue decoded =
        DecodeRuleValue(rule.host, rule.path_prefix);
    list.Append(base::DictValue()
                    .Set("id", rule.id)
                    .Set("kind", UrlRuleKindName(decoded.kind))
                    .Set("value", decoded.value)
                    .Set("space_id", rule.space_id)
                    .Set("ask", rule.ask)
                    .Set("locked", IsLockedUrlRule(rule)));
  }
  return WriteJson(list);
}

}  // namespace phi_client
