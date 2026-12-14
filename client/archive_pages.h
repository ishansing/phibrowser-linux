// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ARCHIVE_PAGES_H_
#define CLIENT_ARCHIVE_PAGES_H_

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/archive_pages_json.h"

namespace phi_client {

class TabArchiveStore;
struct ArchiveRestoreResult;

// What the Archived Tabs channel reads (ClientDelegate; a test's fake). UI
// thread.
class ArchivePagesPort {
 public:
  virtual ~ArchivePagesPort() = default;
  // The data account's archive store, null when there is none or it is not
  // open (Mac isCurrentStore, LocalArchiveProvider.swift:21-23).
  virtual TabArchiveStore* Store() = 0;
  // The records whose close is still running (Mac closingArchiveIds,
  // TabArchiveCoordinator.swift:53, :216, :220).
  virtual std::set<std::string> ClosingRecordIds() = 0;
  // Every stored Space of `profile_id` (id -> its current name), asleep or
  // not, shown in this session or not: Mac store.getAllSpaces(profileId:)
  // (LocalArchiveProvider.swift:102-108). Nullopt when the client cannot
  // know the complete list (the account's store is not open).
  virtual std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) = 0;
  // Restores the records `ids` into Space `target_space_id`
  // (ArchiveRestore::Restore, client/archive_restore.h); `done` runs once,
  // maybe before this returns, maybe after this channel is gone.
  virtual void Restore(
      const std::vector<std::string>& ids,
      const std::string& target_space_id,
      std::function<void(const ArchiveRestoreResult&)> done) = 0;
};

// The Archived Tabs half of the History page's channel (protocol/README.md,
// "History page"): which sub-page a page shows, the archive queries and
// deletes of each page against the account's archive store, the delete's
// confirmation, and the "archives changed" signal. Like HistoryPages it does
// not know how a page is hosted: the host adds a page with an id and a way to
// post to it.
//
// Mac LocalArchiveProvider.swift (LAP): the records of the page's profile,
// newest first, pending ones included except those whose close is still
// running (LAP:81-100); the filters of HistoryQuery.matches
// (HistoryTypes.swift:146-153) and ArchiveSource (:62-74); pages of at most
// 150 from one snapshot of the query, the last three kept (LAP:14-15,
// :25-35; HistoryTypes.swift:282-292); the source Spaces (LAP:65-72,
// :102-114), and the Spaces a record may be restored to
// (LocalArchiveProvider.swift:74-79). It passes a page's restore to the port
// and the answer back to that page only (Mac LAP:48-63): a page removed,
// reloaded or replaced by then gets nothing. An Incognito window never shows
// the page (a Linux choice): its queries are refused with status 1, as
// HistoryPages refuses its history queries, and its restores with
// missingProfile.
class ArchivePages {
 public:
  using PageId = int64_t;
  using Post = std::function<void(const std::string& json)>;
  // Asks the user to confirm deleting `count` archived tabs of the page; the
  // answer comes back through OnDeleteConfirmed with `page_request`. Must
  // answer (false) when it cannot ask.
  using Confirm = std::function<void(int count, int64_t page_request)>;

  // `port` outlives this object.
  explicit ArchivePages(ArchivePagesPort& port);
  ArchivePages(const ArchivePages&) = delete;
  ArchivePages& operator=(const ArchivePages&) = delete;
  ~ArchivePages();

  // A page of a window of `profile_id` (`incognito`: an Incognito window).
  // Replaces a page with the same id. `post` reaches the page until it is
  // removed.
  void AddPage(PageId page,
               const std::string& profile_id,
               bool incognito,
               Post post,
               Confirm confirm = nullptr);
  void RemovePage(PageId page);
  // The sub-page the page's tab address names (`archived`: Archived Tabs,
  // else Visits). Posted when the page is ready, and at once when it changes
  // after that.
  void SetPageSubpage(PageId page, bool archived);
  // The page said it is ready (again after a reload): it is told its
  // sub-page; its query snapshots are dropped.
  void OnPageReady(PageId page);
  // A message the page sent. What is not an archive query is dropped.
  void OnPageMessage(PageId page, std::string_view json);
  // The user answered the confirmation `page_request` of `page` (Mac
  // NativeHistoryViewController.swift:74-96). Nothing when the page is gone.
  void OnDeleteConfirmed(PageId page, int64_t page_request, bool confirmed);
  // The archive store changed (a write, a close that settled, another
  // account): every page that may show the list is told (Mac
  // LocalStore.tabArchiveChanged, NativeHistoryViewController.swift:45-48).
  void OnArchivesChanged();

 private:
  struct Page {
    std::string profile_id;
    bool incognito = false;
    Post post;
    Confirm confirm;
    // The store the page's list was last read from (TabArchiveStore::
    // open_count); 0 before the first read.
    uint64_t listed_store = 0;
    // Changes when the page is added, replaced or ready again: an answer for
    // an older generation is not the page's any more.
    uint64_t generation = 0;
    bool archived = false;
    bool ready = false;
    // The last three queries' filtered records, newest query last.
    std::deque<std::pair<int64_t, std::vector<ArchiveItem>>> snapshots;
  };

  void Query(Page& page, const ArchivePageRequest& request);
  void Delete(const Page& page, const ArchivePageRequest& request);
  void Restore(PageId id, const Page& page, const ArchivePageRequest& request);
  std::vector<ArchiveItem> Load(
      const Page& page,
      const ArchivePageRequest& request,
      const std::string& host,
      std::vector<ArchiveSourceSpace>* sources,
      std::vector<ArchiveSourceSpace>* restore_spaces);

  ArchivePagesPort& port_;
  std::map<PageId, Page> pages_;
  int64_t next_snapshot_ = 0;
  uint64_t next_generation_ = 0;
  // Lives as long as this object: an answer that comes later finds it gone.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_ARCHIVE_PAGES_H_
