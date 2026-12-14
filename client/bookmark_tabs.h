// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_BOOKMARK_TABS_H_
#define CLIENT_BOOKMARK_TABS_H_

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "client/bookmark_store.h"
#include "client/tab_state.h"

namespace phi_client {

// The tab of a split bookmark's pane after the first while its split is
// bound: what the row draws of it.
struct BookmarkPaneTab {
  int32_t tab = 0;
  uint32_t favicon = 0;  // As TabItem::favicon.
  bool unloaded = false;
  bool audible = false;
  bool muted = false;
  bool agent = false;  // As TabItem::agent.

  friend bool operator==(const BookmarkPaneTab&,
                         const BookmarkPaneTab&) = default;
};

// One visible row of the bookmark section for one Browser. A bookmark is
// "open" in a Browser when that Browser has a tab marked with its guid
// (Mac BookmarkModel isOpened, BookmarkModel.swift:53-57). A split bookmark
// is open while a split bound to it is: `tab` and the
// tab's states are its first pane's, `active` is any pane's (Mac
// syncSplitBookmarkOpenedState, BrowserState+Bookmark.swift:381-407).
struct BookmarkRow {
  BookmarkNode node;
  int level = 1;          // 1 for the top level (Mac indents level * 10).
  bool expanded = false;  // A folder only.
  int32_t tab = 0;        // The bound tab's id, 0 when not open.
  bool active = false;
  bool unloaded = false;
  bool audible = false;
  bool muted = false;
  uint32_t favicon = 0;  // The bound tab's favicon revision, 0 for none.
  // Revision of the row's own icon (stored or fetched by URL), served as
  // /pinfavicon/<guid>/<stored>.png; 0 for none.
  uint32_t stored = 0;
  // A split bookmark: the icon revision of each pane after the first, in
  // the order of node.panes, served as /pinfavicon/<guid>~<slot>/<rev>.png
  // (slot 1 is the second pane); 0 for none.
  std::vector<uint32_t> pane_stored;
  // A bound split: the tabs of its panes after the first, in slot order.
  std::vector<BookmarkPaneTab> pane_tabs;
  std::string tab_url;  // The bound tab's current URL, "" when not open.
  bool agent = false;   // The bound (first pane's) tab's TabItem::agent.

  friend bool operator==(const BookmarkRow&, const BookmarkRow&) = default;
};

struct BookmarkSection {
  // False while the Space has no bookmark or folder: nothing at all is shown
  // (Mac TabListViewController.swift:929).
  bool shown = false;
  std::string title;  // The Space's name.
  bool expanded = true;
  std::vector<BookmarkRow> rows;

  friend bool operator==(const BookmarkSection&,
                         const BookmarkSection&) = default;
};

struct BookmarkView {
  BookmarkSection section;
  // The tabs the normal list shows: `tabs` without the ones bound to a
  // bookmark.
  std::vector<TabItem> normal;
  // Every bookmark (not folder) with a tab in this Browser, also one hidden
  // by a folded folder or section: their icons are kept up to date too.
  std::vector<BookmarkRow> bound;
};

// Splits a Browser's tabs into the bookmark rows and the normal list. A tab
// whose mark names a bookmark (not a folder) belongs to its row even while
// the row is hidden by a collapsed folder or section (no proxy row: not part
// of the milestone); of several tabs with one mark the first is the row's.
// `expanded` holds the expanded folders' guids. `bound_splits` maps a split
// bookmark's guid to the id of the split bound to it in this Browser: every
// pane of that split (the tabs with that split id, in strip order, which is
// slot order) belongs to the row, which then takes no marked tab (Mac
// updateNormalTabs, BrowserState.swift:1352-1365).
BookmarkView BuildBookmarkView(
    const std::vector<BookmarkNode>& nodes,
    const std::vector<TabItem>& tabs,
    const std::set<std::string>& expanded,
    bool root_collapsed,
    const std::string& title,
    const std::map<std::string, std::string>& bound_splits = {});

}  // namespace phi_client

#endif  // CLIENT_BOOKMARK_TABS_H_
