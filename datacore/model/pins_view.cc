// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/model/pins_view.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/model/owner.h"

namespace phi_datacore::model {

namespace {

// |rows| (one owner's, in snapshot order) in display order: a pair's second
// Pin right after its first, the first being the earlier row. A partner
// that is not one of |rows|, or does not name the Pin back, is no partner.
std::vector<PinView> DisplayOrder(std::vector<PinView> rows) {
  std::map<std::string, size_t> at;
  for (size_t i = 0; i < rows.size(); ++i) {
    at.emplace(rows[i].id, i);
  }
  // A pair is two Pins of |rows| naming each other.
  std::vector<bool> paired(rows.size(), false);
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto partner = at.find(rows[i].partner);
    paired[i] = !rows[i].partner.empty() && partner != at.end() &&
                rows[partner->second].partner == rows[i].id;
  }
  for (size_t i = 0; i < rows.size(); ++i) {
    if (!paired[i]) {
      rows[i].partner.clear();
      rows[i].layout.clear();
    }
  }
  std::vector<PinView> ordered;
  ordered.reserve(rows.size());
  std::vector<bool> taken(rows.size(), false);
  for (size_t i = 0; i < rows.size(); ++i) {
    if (taken[i]) {
      continue;
    }
    taken[i] = true;
    const std::string partner = rows[i].partner;
    ordered.push_back(std::move(rows[i]));
    if (!partner.empty() && !taken[at.at(partner)]) {
      taken[at.at(partner)] = true;
      ordered.push_back(std::move(rows[at.at(partner)]));
    }
  }
  return ordered;
}

}  // namespace

const std::vector<PinView>& PinsView::Of(const OwnerKey& owner) const {
  static const std::vector<PinView>* const kNone = new std::vector<PinView>();
  const auto found = by_owner.find(owner);
  return found == by_owner.end() ? *kNone : found->second;
}

const PinView* PinsView::Find(const std::string& id) const {
  for (const auto& [owner, pins] : by_owner) {
    for (const PinView& pin : pins) {
      if (pin.id == id) {
        return &pin;
      }
    }
  }
  return nullptr;
}

PinsView FromSnapshot(const host_v1::PinsSnapshot& snapshot) {
  PinsView view;
  view.scope = snapshot.scope;
  view.scope_generation = snapshot.scope_generation;
  view.pending = snapshot.pending;
  std::map<OwnerKey, std::vector<PinView>> rows;
  for (const host_v1::PinRow& row : snapshot.pins) {
    std::optional<OwnerKey> owner =
        row.owner ? OwnerOf(*row.owner) : std::nullopt;
    if (!owner) {
      ++view.dropped;
      continue;
    }
    PinView pin;
    pin.id = row.id;
    pin.owner = *owner;
    pin.title = row.title;
    pin.url = row.url;
    pin.icon = row.icon.value_or(std::string());
    pin.partner = row.partner.value_or(std::string());
    pin.layout = row.layout.value_or(std::string());
    pin.panes = row.panes;
    pin.needs_metadata = row.needs_metadata;
    pin.image_primary = row.image_primary;
    pin.image_secondary = row.image_secondary;
    pin.revision = row.revision;
    rows[*owner].push_back(std::move(pin));
  }
  for (auto& [owner, pins] : rows) {
    view.by_owner.emplace(owner, DisplayOrder(std::move(pins)));
  }
  return view;
}

}  // namespace phi_datacore::model
