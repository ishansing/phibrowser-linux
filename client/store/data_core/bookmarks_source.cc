// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/bookmarks_source.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/bookmark_store.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/tab_backend.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/bookmarks_view.h"
#include "datacore/model/owner.h"
#include "datacore/model/read_model.h"

namespace phi_client::data_core {

namespace {

// The core's name of an owner of a bookmark tree: only a Space owns one.
using model::SpaceOwnerFor;

// A URL as Mac's data-core branch sends it: user_text, the text as it is, which
// the core normalizes as the app's input did (DataCoreBookmarks.swift:203-207,
// :245-258, :303-322; DC crates/phi-core/src/url_input.rs legacy_mac_input). A
// tab's URL Chromium keeps raw bytes in (a data: page) was refused as
// serialized.
host_v1::UrlInput UserText(const std::string& url) {
  host_v1::UrlInput input;
  input.kind.emplace<host_v1::UrlInput::kUserText>(url);
  return input;
}

// "" is no value (phi_host.proto ExtraPane: "An absent or empty title is
// none"; the old store keeps no empty pane title or layout either).
std::optional<std::string> UnlessEmpty(const std::string& text) {
  return text.empty() ? std::nullopt : std::optional<std::string>(text);
}

// Every bookmark command changes BOOKMARKS only (DC
// crates/phi-store/src/data_read.rs, the families of each command), and so
// does a seen mark of a bookmark (phi_host.proto MarkRowSeen).
model::Families BookmarkReads() {
  model::Families reads;
  reads.Add(host_v1::Family::kBookmarks);
  return reads;
}

// The words of the line of a seen mark that was not marked.
std::string Unmarked(const host_v1::Completed& completed) {
  const host_v1::RowSeen* seen =
      std::get_if<host_v1::Completed::kRowSeen>(&completed.result);
  if (!seen) {
    return Unwritten(completed);
  }
  if (seen->outcome == host_v1::RowSeenOutcome::kRefused) {
    return "rejected " +
           std::to_string(static_cast<unsigned>(
               seen->rejection.value_or(host_v1::Rejection()).code));
  }
  return "row seen " + std::to_string(static_cast<unsigned>(seen->outcome));
}

}  // namespace

const model::BookmarkView* BookmarksSource::Find(const std::string& guid,
                                                 model::OwnerKey* owner) const {
  const std::shared_ptr<const model::BookmarksView> view =
      access_.model().bookmarks();
  if (!access_.usable() || !view) {
    return nullptr;
  }
  return view->Find(guid, owner);
}

std::optional<host_v1::Completed> BookmarksSource::Answered(
    const char* call,
    std::optional<host_v1::Completed> completed,
    const std::string& why) {
  if (wrote_) {
    wrote_();
  }
  if (!completed) {
    LogUnwritten(call, why);
  }
  return completed;
}

std::optional<host_v1::Outcome> BookmarksSource::Write(
    const char* call,
    host_v1::Command command,
    std::initializer_list<size_t> success) {
  std::string why;
  std::optional<host_v1::Completed> answer =
      channel_.Execute(std::move(command), BookmarkReads(), &why);
  const std::optional<host_v1::Completed> completed =
      Answered(call, std::move(answer), why);
  if (!completed) {
    return std::nullopt;
  }
  const host_v1::Outcome* outcome =
      std::get_if<host_v1::Completed::kOutcome>(&completed->result);
  if (outcome) {
    for (const size_t kind : success) {
      if (outcome->kind.index() == kind) {
        return *outcome;
      }
    }
  }
  LogUnwritten(call, Unwritten(*completed));
  return std::nullopt;
}

bool BookmarksSource::Usable() const {
  return access_.usable();
}

// The view is the owner's tree in depth-first pre-order without its root
// (bookmarks_view.h), what Nodes promises: parents before their children,
// siblings in order.
std::vector<BookmarkNode> BookmarksSource::Nodes(const std::string& profile_id,
                                                 const std::string& space_id) {
  std::vector<BookmarkNode> nodes;
  const std::shared_ptr<const model::BookmarksView> view =
      access_.model().bookmarks();
  if (!access_.usable() || !view) {
    return nodes;
  }
  const std::vector<model::BookmarkView>& rows =
      view->Of(SpaceOwnerOf(profile_id, space_id));
  nodes.reserve(rows.size());
  for (const model::BookmarkView& row : rows) {
    BookmarkNode node;
    node.guid = row.id;
    node.parent = row.parent;
    node.title = row.title;
    node.folder = row.folder;
    node.url = row.folder ? std::string() : row.url;
    if (!row.folder && !row.panes.empty()) {
      for (const model::PaneView& pane : row.panes) {
        node.panes.push_back({pane.url, pane.title});
      }
      // As the client core's source: a layout only with a second pane.
      node.layout = row.layout;
    }
    nodes.push_back(std::move(node));
  }
  return nodes;
}

host_v1::BookmarkDestination BookmarksSource::DestinationIn(
    const model::OwnerKey& owner,
    const std::string& parent) const {
  host_v1::BookmarkDestination destination;
  destination.owner = SpaceOwnerFor(owner);
  model::OwnerKey parent_owner;
  const model::BookmarkView* folder =
      parent.empty() ? nullptr : Find(parent, &parent_owner);
  if (folder && folder->folder && parent_owner == owner) {
    destination.parent.emplace<host_v1::BookmarkDestination::kFolder>(parent);
  } else {
    destination.parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  }
  return destination;
}

std::string BookmarksSource::CreatedId(
    const char* call,
    const std::optional<host_v1::Outcome>& outcome) {
  if (!outcome) {
    return std::string();
  }
  const std::vector<std::string>& ids =
      std::get<host_v1::Outcome::kCreated>(outcome->kind).ids;
  if (ids.size() != 1) {
    LogUnwritten(call, "unexpected answer");
    return std::string();
  }
  return ids.front();
}

// The old store (core_space_source.cc CreateBookmark, CreateSplitBookmark;
// phi_local_store.cc CreateBookmark): an empty url is refused, an empty
// title is the url, the favicon is kept only when valid, the second pane
// carries the layout and panes 3 and 4. The core's CreateBookmark has the
// same shape (phi_host.proto CreateBookmark; DC
// crates/phi-core/src/bookmark_creation.rs).
std::string BookmarksSource::Create(const char* call,
                                    const std::string& profile_id,
                                    const std::string& space_id,
                                    const std::string& parent,
                                    const std::string& url,
                                    const std::string& title,
                                    const std::vector<SplitPane>& panes,
                                    const std::string& layout,
                                    const FaviconBitmap* favicon) {
  if (!access_.usable() || url.empty()) {
    return std::string();
  }
  host_v1::Command command;
  host_v1::CreateBookmark& create =
      command.kind.emplace<host_v1::Command::kCreateBookmark>();
  create.url = UserText(url);
  create.title = UnlessEmpty(title);
  create.empty_title = host_v1::EmptyTitle::kUseUrl;
  if (!panes.empty()) {
    host_v1::SecondaryBookmark& secondary = create.secondary.emplace();
    secondary.url = UserText(panes.front().url);
    secondary.title = UnlessEmpty(panes.front().title);
    secondary.layout = UnlessEmpty(layout);
    for (size_t i = 1; i < panes.size(); ++i) {
      host_v1::ExtraPane& pane = create.extra_panes.emplace_back();
      pane.url = UserText(panes[i].url);
      pane.title = UnlessEmpty(panes[i].title);
    }
  }
  if (favicon && favicon->Valid()) {
    host_v1::BgraImage& image =
        create.asset.emplace().kind.emplace<host_v1::LocalAsset::kBgra>();
    image.pixels.assign(favicon->bgra.begin(), favicon->bgra.end());
    image.width = static_cast<uint32_t>(favicon->width);
    image.height = static_cast<uint32_t>(favicon->height);
  }
  create.destination =
      DestinationIn(SpaceOwnerOf(profile_id, space_id), parent);
  return CreatedId(
      call, Write(call, std::move(command), {host_v1::Outcome::kCreated}));
}

std::string BookmarksSource::CreateBookmark(const std::string& profile_id,
                                            const std::string& space_id,
                                            const std::string& parent,
                                            const std::string& url,
                                            const std::string& title,
                                            const FaviconBitmap* favicon) {
  return Create("CreateBookmark", profile_id, space_id, parent, url, title, {},
                std::string(), favicon);
}

// A split bookmark has at least a second pane (core_space_source.cc
// CreateSplitBookmark: no panes is ""). More than three panes after the
// first are the core's to refuse (INVALID_STATE); the client makes at most
// four in all (bookmark_actions.cc kMaxSplitPanes).
std::string BookmarksSource::CreateSplitBookmark(const std::string& profile_id,
                                                 const std::string& space_id,
                                                 const BookmarkNode& node,
                                                 const FaviconBitmap* favicon) {
  if (node.panes.empty()) {
    return std::string();
  }
  return Create("CreateSplitBookmark", profile_id, space_id, node.parent,
                node.url, node.title, node.panes, node.layout, favicon);
}

// Any title, the empty one included (phi_local_store.cc CreateFolder).
std::string BookmarksSource::CreateFolder(const std::string& profile_id,
                                          const std::string& space_id,
                                          const std::string& parent,
                                          const std::string& title) {
  if (!access_.usable()) {
    return std::string();
  }
  host_v1::Command command;
  host_v1::CreateFolder& create =
      command.kind.emplace<host_v1::Command::kCreateFolder>();
  create.title = title;
  create.destination =
      DestinationIn(SpaceOwnerOf(profile_id, space_id), parent);
  return CreatedId("CreateFolder", Write("CreateFolder", std::move(command),
                                         {host_v1::Outcome::kCreated}));
}

// The old store (core_space_source.cc Rename): an empty title is no name
// and is refused before the store; an unknown row is false; equal values
// are true (the core answers Unchanged, DC crates/phi-core/src/commands.rs).
bool BookmarksSource::Rename(const std::string& guid,
                             const std::string& title) {
  model::OwnerKey owner;
  if (title.empty() || !Find(guid, &owner)) {
    return false;
  }
  host_v1::Command command;
  host_v1::RenameBookmark& rename =
      command.kind.emplace<host_v1::Command::kRenameBookmark>();
  rename.id = guid;
  rename.owner = SpaceOwnerFor(owner);
  rename.title = title;
  // Never used (the title is not empty), but UNSPECIFIED is refused.
  rename.empty_title = host_v1::EmptyTitle::kPreserve;
  return Write("Rename", std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

bool BookmarksSource::Edit(
    const char* call,
    const std::string& guid,
    bool needs_panes,
    const std::function<void(host_v1::EditBookmark&)>& fill) {
  model::OwnerKey owner;
  const model::BookmarkView* row = Find(guid, &owner);
  // A folder's url is the core's placeholder, never written by a host; no
  // caller edits one (bookmark_actions.cc ReplaceSavedUrl, Edit;
  // agent_bookmarks.cc Update).
  if (!row || row->folder || (needs_panes && row->panes.empty())) {
    return false;
  }
  host_v1::Command command;
  host_v1::EditBookmark& edit =
      command.kind.emplace<host_v1::Command::kEditBookmark>();
  edit.id = guid;
  edit.owner = SpaceOwnerFor(owner);
  // "An absent member keeps its value" (phi_host.proto EditBookmark); a
  // title is only ever sent when it is not empty.
  edit.empty_title = host_v1::EmptyTitle::kPreserve;
  fill(edit);
  return Write(call, std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// The old store (core_space_source.cc UpdateUrl): an empty url or an
// unknown row is false.
bool BookmarksSource::UpdateUrl(const std::string& guid,
                                const std::string& url) {
  if (url.empty()) {
    return false;
  }
  return Edit("UpdateUrl", guid, false, [&url](host_v1::EditBookmark& edit) {
    edit.url = UserText(url);
  });
}

// bookmark_store.h Update: a blank title keeps the old name (Mac
// LocalStore+Bookmark.swift:1305-1308), a blank url is refused.
bool BookmarksSource::Update(const std::string& guid,
                             const std::string& title,
                             const std::string& url) {
  if (url.empty()) {
    return false;
  }
  return Edit("Update", guid, false, [&](host_v1::EditBookmark& edit) {
    edit.title = UnlessEmpty(title);
    edit.url = UserText(url);
  });
}

// bookmark_store.h SetSplitLayout: false for a bookmark without a second
// pane (the core would answer INVALID_STATE, DC
// crates/phi-core/src/bookmark_editing.rs).
bool BookmarksSource::SetSplitLayout(const std::string& guid,
                                     const std::string& layout) {
  return Edit(
      "SetSplitLayout", guid, true, [&layout](host_v1::EditBookmark& edit) {
        edit.layout.emplace().kind.emplace<host_v1::TextPatch::kSet>(layout);
      });
}

// The old store (core_space_source.cc Move; phi_local_store.cc
// MoveBookmark): to the end of a folder, anywhere it is; an unknown parent
// or none is the row's own Space's root (Mac LocalStore+Bookmark.swift
// moveBookmark: "use the row's Space, fall back to its root for a
// missing/nil parentId, and do not retag"); an unknown row and a move into
// itself are false. A move into its own subtree is the core's to refuse
// (WOULD_CYCLE); the place it already has is Unchanged, true. The profile
// only chose the old store's root: the row's owner names it here.
bool BookmarksSource::Move(const std::string& /*profile_id*/,
                           const std::string& guid,
                           const std::string& parent) {
  model::OwnerKey owner;
  if (!Find(guid, &owner) || parent == guid) {
    return false;
  }
  host_v1::Command command;
  host_v1::MoveBookmarks& move =
      command.kind.emplace<host_v1::Command::kMoveBookmarks>();
  move.ids = {guid};
  move.source = SpaceOwnerFor(owner);
  host_v1::BookmarkDestination& destination = move.destination.emplace();
  model::OwnerKey folder_owner;
  const model::BookmarkView* folder =
      parent.empty() ? nullptr : Find(parent, &folder_owner);
  if (folder && folder->folder) {
    destination.owner = SpaceOwnerFor(folder_owner);
    destination.parent.emplace<host_v1::BookmarkDestination::kFolder>(parent);
  } else {
    destination.owner = SpaceOwnerFor(owner);
    destination.parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  }
  return Write("Move", std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// The old store refuses an unknown row and a root (phi_local_store.cc
// DeleteBookmark); a folder goes with its whole subtree, in the core too
// (DC crates/phi-core/src/bookmark_deletion.rs). An existing row is never
// answered Unchanged: any answer but Changed is a refusal.
bool BookmarksSource::Delete(const std::string& guid) {
  model::OwnerKey owner;
  if (!Find(guid, &owner)) {
    return false;
  }
  host_v1::Command command;
  host_v1::DeleteBookmarks& remove =
      command.kind.emplace<host_v1::Command::kDeleteBookmarks>();
  remove.ids = {guid};
  remove.owner = SpaceOwnerFor(owner);
  return Write("Delete", std::move(command), {host_v1::Outcome::kChanged})
      .has_value();
}

// bookmark_store.h SetLastSeen: a click stamps the row with the wall clock in
// ms (core_space_source.cc SetLastSeen); a folder or an unknown row is false
// (phi_local_store.cc SetLastSeen). The mark waits like every other write. The
// core keeps the later time: a mark that changes nothing is Unchanged, still
// true (phi_host.proto RowSeenOutcome).
bool BookmarksSource::SetLastSeen(const std::string& guid) {
  const model::BookmarkView* row = Find(guid, nullptr);
  if (!row || row->folder) {
    return false;
  }
  host_v1::Submission work;
  host_v1::MarkRowSeen& mark =
      work.work.emplace<host_v1::Submission::kMarkRowSeen>();
  mark.row = guid;
  mark.seen_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::system_clock::now().time_since_epoch())
                     .count();
  std::string why;
  std::optional<host_v1::Completed> answer =
      channel_.Submit(std::move(work), BookmarkReads(), &why);
  const std::optional<host_v1::Completed> completed =
      Answered("SetLastSeen", std::move(answer), why);
  if (!completed) {
    return false;
  }
  const host_v1::RowSeen* seen =
      std::get_if<host_v1::Completed::kRowSeen>(&completed->result);
  if (seen && (seen->outcome == host_v1::RowSeenOutcome::kMarked ||
               seen->outcome == host_v1::RowSeenOutcome::kUnchanged)) {
    return true;
  }
  LogUnwritten("SetLastSeen", Unmarked(*completed));
  return false;
}

bool BookmarksSource::RootCollapsed(const std::string& space_id) {
  return defaults_.RootCollapsed(space_id);
}

bool BookmarksSource::SetRootCollapsed(const std::string& space_id,
                                       bool collapsed) {
  return defaults_.SetRootCollapsed(space_id, collapsed);
}

std::set<std::string> BookmarksSource::ExpandedFolders() {
  return defaults_.ExpandedFolders();
}

bool BookmarksSource::SetFolderExpanded(const std::string& guid,
                                        bool expanded) {
  return defaults_.SetFolderExpanded(guid, expanded);
}

std::map<std::string, std::string> BookmarksSource::SplitBookmarkBindings() {
  return defaults_.SplitBookmarkBindings();
}

bool BookmarksSource::SetSplitBookmarkBindings(
    const std::map<std::string, std::string>& bindings) {
  return defaults_.SetSplitBookmarkBindings(bindings);
}

}  // namespace phi_client::data_core
