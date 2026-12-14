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
  // A pinned split of two panes: the other pane's record,
  // "" for none, and the split's layout ("vertical" side by side,
  // "horizontal" stacked; "" for none). The store lists the pair together,
  // this record's pane first when `partner` follows it.
  std::string partner;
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

// The two cells of the pinned split `cell` is a pane of, in the grid's order:
// the records name each other (PinRecord::partner). None
// for a single pinned tab, and for a record whose partner is not among
// `cells` or does not name it back: that one is a cell of its own.
std::vector<PinCell> PinnedPair(const std::vector<PinCell>& cells,
                                const PinCell& cell);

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
