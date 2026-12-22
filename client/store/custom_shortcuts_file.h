// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_CUSTOM_SHORTCUTS_FILE_H_
#define CLIENT_STORE_CUSTOM_SHORTCUTS_FILE_H_

#include <functional>
#include <optional>
#include <string>

#include "client/shortcut_table.h"

// One account's custom shortcuts, `CustomShortcuts.json`: a JSON array of
// {"commandId": <id>, "key": {"vk", "ctrl", "shift", "alt"} | null}, sorted
// by command id; a null key is a disabled command and a command without a
// record keeps its default (Mac ShortcutConfiguration.swift:36-205, README
// "CustomShortcuts.json"). The class reads and writes the file and holds
// the overrides that are on disk; what a key means is the shortcut table's.
// Used on the UI thread only.
//
// A file that is missing reads as empty. A file that cannot be read, is not
// the documented array or names a command twice is "failed": the overrides
// of the same file stay as they were, those of another file are dropped,
// and no write is made until a reload succeeds or the file is reset, so the
// user's bytes are never replaced by guesses.

namespace phi_client {

// The file's path for an account: "" is the guest (<user data dir>/Phi/
// CustomShortcuts.json), any other id has its own directory under
// <user data dir>/Phi/users (the one the account's store is in).
std::string CustomShortcutsPath(const std::string& user_data_dir,
                                const std::string& account_id);

class CustomShortcutsFile {
 public:
  // The file system calls, so a test can make any of them fail.
  struct FileAccess {
    enum class ReadResult { kRead, kMissing, kFailed };
    std::function<ReadResult(const std::string& path, std::string* data)> read;
    // Creates the parent directory and replaces the file durably.
    std::function<bool(const std::string& path, const std::string& data)> write;
    // Copies `from` to `to`; fails when `to` exists.
    std::function<bool(const std::string& from, const std::string& to)> backup;
  };
  static FileAccess LiveFileAccess();

  CustomShortcutsFile();
  explicit CustomShortcutsFile(FileAccess files);
  ~CustomShortcutsFile();

  // Reads `path`. A path other than the last one first drops the overrides
  // and the recovery path (one account's keys never carry into another's).
  // False when the file failed; see load_error().
  bool Reload(const std::string& path);

  // Sets (or, with no value, removes) the override of `id` and applies
  // `conflicts` (other commands' new states) in the same write. A path that
  // differs from the last is reloaded first. False and nothing written when
  // the file failed or the write did; the overrides then stay as they were.
  bool Set(const std::string& path,
           int id,
           const std::optional<ShortcutOverride>& state,
           const ShortcutOverrides& conflicts = {});

  // Writes an empty list. A file that failed is first copied beside itself
  // as CustomShortcuts.recovery-<UUID>.json (recovery_path()); when the copy
  // fails nothing is written.
  bool RestoreDefaults(const std::string& path);

  const ShortcutOverrides& overrides() const { return overrides_; }
  bool load_failed() const { return load_failed_; }
  // Why the last read failed, without the file's contents; empty when it
  // did not.
  const std::string& load_error() const { return load_error_; }
  const std::string& recovery_path() const { return recovery_path_; }
  const std::string& path() const { return path_; }

 private:
  bool Commit(const std::string& path, const ShortcutOverrides& updated);

  FileAccess files_;
  ShortcutOverrides overrides_;
  std::string path_;
  bool load_failed_ = false;
  std::string load_error_;
  std::string recovery_path_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_CUSTOM_SHORTCUTS_FILE_H_
