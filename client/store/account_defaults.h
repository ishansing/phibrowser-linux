// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_ACCOUNT_DEFAULTS_H_
#define CLIENT_STORE_ACCOUNT_DEFAULTS_H_

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "client/session_restore/restore_record.h"

// The account's defaults file, `<account dir>/defaults/account_defaults.json`:
// what an account keeps beside its store (Mac AccountUserDefaults; Windows
// keeps the same file under the Mac's key names, phi_account_storage.h: 64-68,
// 106-115). Every SpaceSource reads it: the core's store and the data core's.
// The header uses standard and client types only, so client/store/data_core/
// can include it; the JSON lives in the .cc, which is compiled with the core's
// flags like the rest of client/store/. Used on the UI thread only.
//
// A write keeps the change in the session only when it reached the disk
// (temp file, fsync, rename), so memory and disk agree. Members of the file
// this class does not own are kept as they are.

namespace phi_client {

class AccountDefaults {
 public:
  // The defaults of a store that did not open: empty, every write refused.
  AccountDefaults();
  // Reads the file under `account_dir`. As Windows does (phi_file_io.cc:140-162
  // PhiReadJsonFile, phi_account_storage.cc:112-120): absent reads as empty; a
  // file that is not a JSON object is renamed aside and reads as empty, and
  // saving works; a file that exists but cannot be read is left alone and turns
  // saving off for the session (Windows' save_blocked_). Each case but the
  // first writes one stderr line.
  explicit AccountDefaults(const std::string& account_dir);
  ~AccountDefaults();
  AccountDefaults(AccountDefaults&&) noexcept;
  AccountDefaults& operator=(AccountDefaults&&) noexcept;

  // Whether a write may be tried: false for the defaults of a store that did
  // not open. A file that cannot be read keeps this true but refuses writes.
  bool writable() const;

  // The Space the user last switched to (Mac activeSpaceId), "" when none.
  std::string LastActiveSpace() const;
  // Nothing for "" or the value it has.
  void SaveLastActiveSpace(const std::string& space_id);
  // Mac lastKnownSidebarWidth; 0 when none or not a number in range.
  int32_t LastSidebarWidth() const;
  // Zero or a negative width is not written (Mac AccountUserDefaults.swift:
  // 395-399).
  void SaveSidebarWidth(int32_t width);
  // Mac slotsRestoreSnapshot (see SpaceSource::LoadRestoreRecord).
  session_restore::RestoreRecord LoadRestoreRecord() const;
  bool SaveRestoreRecord(const session_restore::RestoreRecord& record);

  // The bookmark section's state (BookmarkStore's members of the same names).
  bool RootCollapsed(const std::string& space_id) const;
  bool SetRootCollapsed(const std::string& space_id, bool collapsed);
  std::set<std::string> ExpandedFolders() const;
  bool SetFolderExpanded(const std::string& guid, bool expanded);
  std::map<std::string, std::string> SplitBookmarkBindings() const;
  bool SetSplitBookmarkBindings(
      const std::map<std::string, std::string>& bindings);

  // The Space the default role was last handed to (Mac defaultSpaceId), ""
  // when never.
  std::string DefaultSpace() const;
  // The theme pinned to a Space (Mac spaceThemeIds), "" when none.
  std::string SpaceTheme(const std::string& space_id) const;
  // Pins `theme` to the Space. False when it could not be kept.
  bool SetSpaceTheme(const std::string& space_id, const std::string& theme);
  // Whether the themes this file held are in the data core: the data core's
  // source sends them there once. Linux's own key.
  bool SpaceThemesCarried() const;
  // Marks them as carried. False when it could not be kept.
  bool MarkSpaceThemesCarried();
  // After a Space was deleted (Mac SpaceManager.swift:6578-6590): its theme
  // record goes, the default role moves to `new_default_space` when that is
  // not "", and it is no longer the last active Space. False when the write
  // failed (nothing changes then).
  bool ForgetSpace(const std::string& space_id,
                   const std::string& new_default_space);

  // The operation of a deletion of the Space that the data core may still have
  // open: its 16 bytes, "" when none is kept. The data core's source only;
  // ForgetSpace drops it too.
  std::string SpaceDeletionOperation(const std::string& space_id) const;
  // Keeps `operation` (16 bytes) for the Space; "" drops it. False when it
  // could not be kept (nothing changes then).
  bool SetSpaceDeletionOperation(const std::string& space_id,
                                 const std::string& operation);

 private:
  struct File;
  std::unique_ptr<File> file_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_ACCOUNT_DEFAULTS_H_
