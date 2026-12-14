// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ARCHIVE_RESTORE_H_
#define CLIENT_ARCHIVE_RESTORE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "client/auto_archive.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

// Why a restore failed (Mac HistoryFailure, HistoryTypes.swift:180-215, the
// cases LocalArchiveProvider.restore throws, LocalArchiveProvider.swift:
// 48-63).
enum class ArchiveRestoreError {
  kNone,
  // A member's address is not file, or http / https with a host.
  kUnsafeUrl,
  // The records are not all of one profile, or that profile is not loaded.
  kMissingProfile,
  // The store is not the account's any more, the ids are all taken or
  // gone, the Browser changed, or the records could not be removed.
  kUnavailable,
  // The target Space is not a stored Space of the profile, or its Browser
  // could not be had.
  kArchiveSpaceMissing,
};

struct ArchiveRestoreResult {
  ArchiveRestoreError error = ArchiveRestoreError::kNone;
  // The ids of the records restored and removed from the store; empty with
  // kNone when nothing landed (the records stay).
  std::set<std::string> restored;
};

// What a restore needs of the account, the shell and the framework
// (ClientDelegate and the shell; a test's fake). UI thread.
class ArchiveRestorePort {
 public:
  virtual ~ArchiveRestorePort() = default;
  // The data account's archive store, null when there is none or it is not
  // open.
  virtual TabArchiveStore* Store() = 0;
  // The records whose close is still running (AutoArchiver::
  // ClosingRecordIds).
  virtual std::set<std::string> ClosingRecordIds() = 0;
  // The profile is loaded (Mac ProfileManager.profile(for:) != nil).
  virtual bool ProfileLoaded(const std::string& profile_id) = 0;
  // Every stored Space of `profile_id` (id -> name); nullopt when the
  // complete list cannot be known (ArchivePagesPort::SpacesOf). Incognito
  // and agent Spaces are never stored, so they are never in it.
  virtual std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) = 0;
  // Shows `space_id` in a Browser, making one when it has none (Mac
  // SpaceManager.openWindow(forSpaceId:activate: true)), and calls `done`
  // with the Browser's window id, or with 0 when the request was refused or
  // the window went away. `done` may run before this returns.
  virtual void RequestBrowser(const std::string& space_id,
                              std::function<void(int64_t window)> done) = 0;
  // The live Browser `window` with its strip and splits as they are now
  // (PhiFramework::Snapshot); nullopt when it is gone.
  virtual std::optional<AutoArchiveWindow> LiveWindow(int64_t window) = 0;
  // The first normal tab of `window` when that Browser opens new tabs at
  // the top, else 0 (LinuxShellController::NewTabAnchor; Mac
  // opensNewTabsAtTop and normalTabs.first, BrowserState.swift:310-312).
  virtual int32_t NewTabAnchor(int64_t window) = 0;
  // PhiFramework::RestoreTabs: synchronous; its answer maps each key to
  // the new tab's id ("{}" when nothing was restored).
  virtual std::string RestoreTabs(int64_t window,
                                  const std::string& order_json,
                                  const std::string& groups_json,
                                  const std::string& splits_json) = 0;
  virtual bool CloseTab(int64_t window, int32_t tab) = 0;
  virtual bool ActivateTab(int64_t window, int32_t tab) = 0;
};

// Restores Archived Tabs records into one Space (Mac TabArchiveCoordinator
// .restore, TabArchiveCoordinator.swift:511-575, TAC below, and the checks of
// LocalArchiveProvider.restore, LocalArchiveProvider.swift:48-63, LAP below,
// at 6a51b1a9): all records of one request go into the target Space's
// Browser in one framework batch; a record whose pages and split all landed
// is removed from the store, the tabs of any other record this call made are
// closed and its record stays.
//
// No timer: the Browser is waited for as long as the port takes (Mac has no
// deadline for it), and since RestoreTabs is synchronous on Linux and a
// split it skipped never forms later, the landing is judged as soon as the
// call returns (Mac polls up to 5 s, TAC:556, for its asynchronous strip;
// the judgement is the same).
class ArchiveRestore {
 public:
  using Done = std::function<void(const ArchiveRestoreResult&)>;

  // `port` outlives this object.
  explicit ArchiveRestore(ArchiveRestorePort& port);
  ~ArchiveRestore();
  ArchiveRestore(const ArchiveRestore&) = delete;
  ArchiveRestore& operator=(const ArchiveRestore&) = delete;

  // Restores the records `ids` into the Space `target_space_id`. `done` is
  // called once, maybe before this returns; never after Stop or the
  // destructor.
  void Restore(const std::vector<std::string>& ids,
               const std::string& target_space_id,
               Done done);
  // The data account's store was reopened (another account): a request in
  // flight writes nothing; it answers unavailable when it was still waiting
  // for its Browser (TAC:530), and closes what its batch made and answers
  // empty when the change came during the batch (TAC:557-566).
  void OnStoreChanged();
  // Nothing runs after this: no answer, no record removed, no tab made
  // (Choice: tabs a batch already made when it is called from inside that
  // batch stay; the quit closes them).
  void Stop();

 private:
  struct Request {
    std::vector<TabArchiveRecord> records;
    std::string profile_id;
    std::string space_id;
    uint64_t store_generation = 0;
    Done done;
  };

  // The Space's Browser came (0: it could not be had).
  void OnBrowser(uint64_t id, int64_t window);
  // Removes the records restored; false when that failed.
  bool RemoveRecords(const std::set<std::string>& ids,
                     const std::string& profile_id);
  // The request ends with `result`: its ids are free again.
  void Finish(Request& request, const ArchiveRestoreResult& result);

  ArchiveRestorePort& port_;
  // The requests waiting for their Browser, by number.
  std::map<uint64_t, Request> requests_;
  uint64_t next_request_ = 0;
  // Bumped by OnStoreChanged: a request of an older store writes nothing.
  uint64_t store_generation_ = 0;
  bool stopped_ = false;
  // The ids of every request that has not ended (Mac restoringIds).
  std::set<std::string> restoring_;
  // False once this object is gone: a late Browser does nothing then.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_ARCHIVE_RESTORE_H_
