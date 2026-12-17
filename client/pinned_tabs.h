// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PINNED_TABS_H_
#define CLIENT_PINNED_TABS_H_

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/tab_state.h"

namespace phi_client {

// One pinned record as the store holds it (core Tab of type kPinnedTab):
// the fields the sidebar needs. `icon` is the storage value ("phi:<id>",
// "emoji:<x>") or "" / "default" for the favicon.
struct PinRecord {
  std::string guid;
  std::string url;    // The saved URL.
  std::string title;  // The title kept when the record was made.
  std::string icon;
  // A pane of a pinned split of two to four panes: the guids of every record
  // of the split in the grid's order, this one included; empty for a pinned
  // tab alone. The store lists them together, in that order. `layout` is the
  // split's ("vertical" side by side, "horizontal" stacked; "" for none).
  std::vector<std::string> unit;
  std::string layout;

  friend bool operator==(const PinRecord&, const PinRecord&) = default;
};

// One cell of the pinned grid for one Browser. A record is "open" in a
// Browser when that Browser has a tab marked with its guid (Mac
// BrowserState.isOpenned, BrowserState.swift:1087-1110); the same record is
// not open in another Browser until that one opens it.
struct PinCell {
  PinRecord record;
  int32_t tab = 0;  // The bound tab's id, 0 when not open.
  bool active = false;
  bool unloaded = false;
  uint32_t favicon = 0;  // The bound tab's favicon revision, 0 for none.
  // Revision of the record's own icon (stored or fetched by URL), served as
  // /pinfavicon/<guid>/<stored>.png; 0 for none.
  uint32_t stored = 0;
  std::string tab_url;  // The bound tab's current URL, "" when not open.
  std::string tab_title;
  bool agent = false;  // The bound tab's TabItem::agent.
  // The tabs of the live split the bound tab is a pane of, in pane order
  // (the framework keeps a split's panes together in the strip in that
  // order); empty for none.
  std::vector<int32_t> split;

  // What the cell stands for now: the open page's URL, else the saved one.
  const std::string& Url() const { return tab != 0 ? tab_url : record.url; }

  friend bool operator==(const PinCell&, const PinCell&) = default;
};

struct PinnedView {
  std::vector<PinCell> cells;   // In record order.
  std::vector<TabItem> normal;  // The tabs the normal list shows, strip order.
  // Tabs that carry a mark naming no record. They are in `normal`; the
  // caller clears their mark.
  std::vector<int32_t> orphans;
  // Tabs whose mark named a record from before a change of scope and was
  // resolved to its copy (PinnedActions::View): shown bound to it; the
  // caller writes the new mark.
  std::vector<std::pair<int32_t, std::string>> rebinds;
};

// The cells of the pinned split `cell` is a pane of, in the grid's order
// (PinRecord::unit). None for a single pinned tab, and when the split is not
// whole among `cells` (a member missing, or one naming other members): `cell`
// is then a cell of its own.
std::vector<PinCell> PinnedUnit(const std::vector<PinCell>& cells,
                                const PinCell& cell);

// `unit`, the cells of a pinned split in the grid's order (PinnedUnit), in the
// order its icons are shown (Mac PinnedTabViewController.swift:778-788): the
// live split's panes while that split is made of exactly these cells' tabs,
// the grid's order otherwise.
std::vector<PinCell> InShownOrder(std::vector<PinCell> unit);

// The marker prefix of Peek tabs, which share the mark's slot but are not
// bindings (phi_tab_data.h IsPhiPeekMarkerValue).
inline constexpr char kPeekMarkerPrefix[] = "phi-peek";
bool IsPeekMarker(const std::string& mark);

// Splits a Browser's tabs into the pinned cells and the normal list (Mac
// BrowserState.swift:1311-1329 leaves a tab bound to an open record out of
// the normal list). `binding` are tabs the client is just binding (opened,
// mark not set yet): they are shown nowhere. Of several tabs marked
// with one guid the first is the cell's and the others are normal tabs.
//
// A mark that names no pinned record is an orphan unless `claimed`
// says another kind of record owns it (the bookmarks' guids are added there:
// this is the one place that decides what an orphan is). Peek markers are
// never orphans.
using MarkClaim = std::function<bool(const std::string& mark)>;
PinnedView BuildPinnedView(const std::vector<PinRecord>& records,
                           const std::vector<TabItem>& tabs,
                           const std::set<int32_t>& binding,
                           const MarkClaim& claimed = MarkClaim());

}  // namespace phi_client

#endif  // CLIENT_PINNED_TABS_H_
