// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_BOOKMARK_STORE_H_
#define CLIENT_BOOKMARK_STORE_H_

#include <map>
#include <set>
#include <string>
#include <vector>

#include "client/tab_backend.h"

namespace phi_client {

// A pane of a split bookmark after the first (Mac SplitBookmarkFields,
// BrowserState+Bookmark.swift:14-43).
struct SplitPane {
  std::string url;
  std::string title;  // "" when not stored (empty or the first pane's).

  friend bool operator==(const SplitPane&, const SplitPane&) = default;
};

// One bookmark or folder of a Space's tree as the store holds it.
struct BookmarkNode {
  std::string guid;
  std::string parent;  // The folder's guid, "" for the top level.
  std::string title;   // The saved title.
  std::string url;     // The saved URL, "" for a folder.
  bool folder = false;
  // A split bookmark (one row, Mac secondaryUrl / splitExtraPanes): the
  // panes after the first in slot order, one to three; empty for a page.
  // The empty braces keep the brace-initialized nodes of older code free of
  // -Wmissing-field-initializers, which clang-tidy calls redundant.
  std::vector<SplitPane> panes{};  // NOLINT(readability-redundant-member-init)
  // "vertical" (side by side) or "horizontal" (stacked).
  std::string layout{};  // NOLINT(readability-redundant-member-init)

  friend bool operator==(const BookmarkNode&, const BookmarkNode&) = default;
};

// Where the bookmark trees live: the account's local store (phi-client-core
// LocalStore, bookmark and folder rows) and the sidebar's expanded states in
// the account defaults. One tree per (profile, Space). Used on the UI
// thread only. On the data core (the default) each tree
// write, from CreateBookmark to SetLastSeen, waits for the core's answer and
// the re-read, so Nodes() shows it when the call returns.
class BookmarkStore {
 public:
  virtual ~BookmarkStore() = default;
  // Whether the store is open (see PinStore::Usable): an empty tree of a
  // store that is not is no proof that a bookmark was deleted.
  virtual bool Usable() const = 0;
  // The tree without its hidden root, parents before their children and
  // siblings in order. Empty when the store is not usable.
  virtual std::vector<BookmarkNode> Nodes(const std::string& profile_id,
                                          const std::string& space_id) = 0;
  // Appends at the end of `parent` ("" = the top level). `favicon`, when not
  // null and valid, is kept with the row. The new guid, "" when refused.
  virtual std::string CreateBookmark(const std::string& profile_id,
                                     const std::string& space_id,
                                     const std::string& parent,
                                     const std::string& url,
                                     const std::string& title,
                                     const FaviconBitmap* favicon) = 0;
  // A split bookmark: `node`'s url and title (the first pane's), panes and
  // layout at the end of `node.parent`; `favicon` as for CreateBookmark.
  // The new guid, "" when refused.
  virtual std::string CreateSplitBookmark(const std::string& profile_id,
                                          const std::string& space_id,
                                          const BookmarkNode& node,
                                          const FaviconBitmap* favicon) = 0;
  virtual std::string CreateFolder(const std::string& profile_id,
                                   const std::string& space_id,
                                   const std::string& parent,
                                   const std::string& title) = 0;
  virtual bool Rename(const std::string& guid, const std::string& title) = 0;
  virtual bool UpdateUrl(const std::string& guid, const std::string& url) = 0;
  // The editor's Save: the name and the address in one
  // write; a blank `title` keeps the old name (Mac LocalStore+Bookmark.swift:
  // 1305-1308), a blank `url` is refused.
  virtual bool Update(const std::string& guid,
                      const std::string& title,
                      const std::string& url) = 0;
  // A split bookmark's saved layout, "vertical" (side by side) or
  // "horizontal" (stacked) (Mac updateSplitLayout, BrowserState+Bookmark.
  // swift:296-302). False for a bookmark without a second pane.
  virtual bool SetSplitLayout(const std::string& guid,
                              const std::string& layout) = 0;
  // To the end of `parent` ("" = the top level of the row's own Space).
  virtual bool Move(const std::string& profile_id,
                    const std::string& guid,
                    const std::string& parent) = 0;
  // A folder goes with everything inside it.
  virtual bool Delete(const std::string& guid) = 0;
  // A click stamps the row (Mac BS+Bm:230-293).
  virtual bool SetLastSeen(const std::string& guid) = 0;

  // The section header of a Space is shown unless it was collapsed (Mac and
  // Windows key SidebarCollapsedBookmarkRootSpaceIds).
  virtual bool RootCollapsed(const std::string& space_id) = 0;
  virtual bool SetRootCollapsed(const std::string& space_id,
                                bool collapsed) = 0;
  // The folders the user has expanded (guids); the rest are collapsed.
  virtual std::set<std::string> ExpandedFolders() = 0;
  virtual bool SetFolderExpanded(const std::string& guid, bool expanded) = 0;

  // The split bookmarks' bindings saved with the account, split id ->
  // bookmark guid (Mac splitBookmarkBindingsBySplitId, BrowserState+
  // Bookmark.swift:519-539). Empty when there are none, or when the value is
  // not a map of strings (Mac reads it with `as? [String: String]`).
  virtual std::map<std::string, std::string> SplitBookmarkBindings() = 0;
  // Replaces them; an empty map takes the key out of the file. False when
  // nothing was written.
  virtual bool SetSplitBookmarkBindings(
      const std::map<std::string, std::string>& bindings) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_BOOKMARK_STORE_H_
