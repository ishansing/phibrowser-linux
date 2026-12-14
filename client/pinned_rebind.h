// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PINNED_REBIND_H_
#define CLIENT_PINNED_REBIND_H_

#include <map>
#include <string>
#include <vector>

namespace phi_client {

// One pinned record as a change of the pinned tab scope pairs it (Mac
// PinnedTabScopeSyncVariant, BrowserState+PinnedTabScope.swift:8-19): its
// guid, its lineage (the copies a migration makes of one pin share it) and
// its variant. The variant is the core's merge signature (phi_local_store.cc
// VariantSignature): the saved URL and title, the split partner's lineage,
// URL and title ("" without a partner) and the layout. Mac's also has the
// favicons; Linux's open tabs have no stored favicon to compare.
struct PinVariant {
  std::string guid;
  std::string lineage;
  std::string url;
  std::string title;
  std::string partner_lineage;
  std::string partner_url;
  std::string partner_title;
  std::string layout;

  friend bool operator==(const PinVariant&, const PinVariant&) = default;
};

// Pairs the records a Space instance saw before a change of scope with the
// ones it sees after, as Mac's pinnedTabScopeSyncMatches does
// (BrowserState+PinnedTabScope.swift:27-90): over the WHOLE set, in three
// passes: the same guid; then the same lineage and variant; then the same
// lineage where exactly one unpaired record of it is left on each side. A
// greedy lineage match could give a live tab the record of another variant
// of its pin. Returns old guid -> new guid; a record left unpaired is not in
// it.
std::map<std::string, std::string> PairAcrossScopeChange(
    const std::vector<PinVariant>& before,
    const std::vector<PinVariant>& after);

}  // namespace phi_client

#endif  // CLIENT_PINNED_REBIND_H_
