// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_BOOKMARKS_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_BOOKMARKS_SOURCE_H_

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/bookmark_store.h"
#include "client/store/account_defaults.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/tab_backend.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/bookmarks_view.h"
#include "datacore/model/owner.h"

namespace phi_client::data_core {

// The account's bookmark trees from the data core's BOOKMARKS view, read-only,
// and the sidebar's states from the account defaults file as the client core's
// source keeps them, and its writes through the core: each waits for the core's
// answer and the re-read (write_channel.h), so Nodes() shows the new state when
// a write returns true or an id.
class BookmarksSource final : public BookmarkStore {
 public:
  // |wrote| runs after every write the channel carried: the source then
  // delivers, from a later task, what the observer was not told meanwhile
  // (data_core_source.cc WakeForHeld).
  BookmarksSource(ReadAccess& access,
                  AccountDefaults& defaults,
                  WriteChannel& channel,
                  std::function<void()> wrote)
      : access_(access),
        defaults_(defaults),
        channel_(channel),
        wrote_(std::move(wrote)) {}

  bool Usable() const override;
  std::vector<BookmarkNode> Nodes(const std::string& profile_id,
                                  const std::string& space_id) override;
  std::string CreateBookmark(const std::string& profile_id,
                             const std::string& space_id,
                             const std::string& parent,
                             const std::string& url,
                             const std::string& title,
                             const FaviconBitmap* favicon) override;
  std::string CreateSplitBookmark(const std::string& profile_id,
                                  const std::string& space_id,
                                  const BookmarkNode& node,
                                  const FaviconBitmap* favicon) override;
  std::string CreateFolder(const std::string& profile_id,
                           const std::string& space_id,
                           const std::string& parent,
                           const std::string& title) override;
  bool Rename(const std::string& guid, const std::string& title) override;
  bool UpdateUrl(const std::string& guid, const std::string& url) override;
  bool Update(const std::string& guid,
              const std::string& title,
              const std::string& url) override;
  bool SetSplitLayout(const std::string& guid,
                      const std::string& layout) override;
  bool Move(const std::string& profile_id,
            const std::string& guid,
            const std::string& parent) override;
  bool Delete(const std::string& guid) override;
  bool SetLastSeen(const std::string& guid) override;
  bool RootCollapsed(const std::string& space_id) override;
  bool SetRootCollapsed(const std::string& space_id, bool collapsed) override;
  std::set<std::string> ExpandedFolders() override;
  bool SetFolderExpanded(const std::string& guid, bool expanded) override;
  std::map<std::string, std::string> SplitBookmarkBindings() override;
  bool SetSplitBookmarkBindings(
      const std::map<std::string, std::string>& bindings) override;

 private:
  // The row |guid| as the BOOKMARKS view lists it, with its owner; null
  // when the store is not usable or no tree lists it. Valid until the next
  // write (which installs a new view): read it before writing.
  const model::BookmarkView* Find(const std::string& guid,
                                  model::OwnerKey* owner) const;
  // Where a create in |owner|'s tree under |parent| lands: the folder when
  // |parent| is a folder of that owner, else the owner's root (the old
  // store's and Mac's fallback).
  host_v1::BookmarkDestination DestinationIn(const model::OwnerKey& owner,
                                             const std::string& parent) const;
  // CreateBookmark and CreateSplitBookmark: |panes| and |layout| only for a
  // split bookmark.
  std::string Create(const char* call,
                     const std::string& profile_id,
                     const std::string& space_id,
                     const std::string& parent,
                     const std::string& url,
                     const std::string& title,
                     const std::vector<SplitPane>& panes,
                     const std::string& layout,
                     const FaviconBitmap* favicon);
  // The one id a create's Created answer names; "" after the line when it
  // is not one.
  static std::string CreatedId(const char* call,
                               const std::optional<host_v1::Outcome>& outcome);
  // UpdateUrl, Update and SetSplitLayout: an EditBookmark of |guid| that
  // |fill| completes; false without a submission when the row is not a
  // bookmark (a folder or not listed), or when |needs_panes| and it has no
  // second pane.
  bool Edit(const char* call,
            const std::string& guid,
            bool needs_panes,
            const std::function<void(host_v1::EditBookmark&)>& fill);
  // After the channel carried a write: wakes the held notice and, when
  // there is no answer, writes the line with |why|; the answer otherwise.
  std::optional<host_v1::Completed> Answered(
      const char* call,
      std::optional<host_v1::Completed> completed,
      const std::string& why);
  // Runs |command| through the channel, waiting for BOOKMARKS. The Outcome
  // when its kind is one of |success|; otherwise nullopt after the line.
  std::optional<host_v1::Outcome> Write(const char* call,
                                        host_v1::Command command,
                                        std::initializer_list<size_t> success);

  ReadAccess& access_;
  AccountDefaults& defaults_;
  WriteChannel& channel_;
  const std::function<void()> wrote_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_BOOKMARKS_SOURCE_H_
