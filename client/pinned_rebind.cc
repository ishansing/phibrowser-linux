// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/pinned_rebind.h"

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace phi_client {

namespace {

bool SameVariant(const PinVariant& a, const PinVariant& b) {
  return a.lineage == b.lineage && a.url == b.url && a.title == b.title &&
         a.partner_lineage == b.partner_lineage &&
         a.partner_url == b.partner_url && a.partner_title == b.partner_title &&
         a.layout == b.layout;
}

}  // namespace

std::map<std::string, std::string> PairAcrossScopeChange(
    const std::vector<PinVariant>& before,
    const std::vector<PinVariant>& after) {
  std::map<std::string, std::string> pairs;
  std::set<size_t> old_left;
  std::set<size_t> new_left;
  for (size_t i = 0; i < before.size(); ++i) {
    old_left.insert(i);
  }
  for (size_t i = 0; i < after.size(); ++i) {
    new_left.insert(i);
  }
  const auto pair = [&](size_t old_index, size_t new_index) {
    pairs[before[old_index].guid] = after[new_index].guid;
    old_left.erase(old_index);
    new_left.erase(new_index);
  };
  // Mac assignMatches (:35-46): each new record in order takes the first
  // old one left that the predicate accepts.
  const auto assign = [&](const std::function<bool(const PinVariant&,
                                                   const PinVariant&)>& same) {
    for (size_t n = 0; n < after.size(); ++n) {
      if (!new_left.count(n)) {
        continue;
      }
      for (size_t o : old_left) {
        if (same(after[n], before[o])) {
          pair(o, n);
          break;
        }
      }
    }
  };
  assign([](const PinVariant& a, const PinVariant& b) {
    return a.guid == b.guid;
  });
  assign(SameVariant);
  // Lineage alone, only one-to-one (Mac :65-85).
  std::set<std::string> lineages;
  for (size_t n : new_left) {
    lineages.insert(after[n].lineage);
  }
  for (const std::string& lineage : lineages) {
    std::vector<size_t> olds;
    std::vector<size_t> news;
    for (size_t o : old_left) {
      if (before[o].lineage == lineage) {
        olds.push_back(o);
      }
    }
    for (size_t n : new_left) {
      if (after[n].lineage == lineage) {
        news.push_back(n);
      }
    }
    if (olds.size() == 1 && news.size() == 1) {
      pair(olds[0], news[0]);
    }
  }
  return pairs;
}

std::map<std::string, std::string> PairAfterScopeChange(
    const std::vector<PinVariant>& before,
    const std::vector<PinVariant>& after,
    const std::optional<std::map<std::string, std::string>>& id_changes) {
  if (!id_changes) {
    return PairAcrossScopeChange(before, after);
  }
  std::set<std::string> listed;
  for (const PinVariant& record : after) {
    listed.insert(record.guid);
  }
  std::map<std::string, std::string> pairs;
  for (const PinVariant& record : before) {
    const auto changed = id_changes->find(record.guid);
    const std::string& copy =
        changed == id_changes->end() ? record.guid : changed->second;
    if (listed.count(copy)) {
      pairs[record.guid] = copy;
    }
  }
  return pairs;
}

}  // namespace phi_client
