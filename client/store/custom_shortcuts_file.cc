// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/custom_shortcuts_file.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/phi_local_store.h"
#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

constexpr char kFileName[] = "CustomShortcuts.json";

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;

// Mac's decoder (ShortcutConfiguration.swift:76-82): `commandId` is a
// required integer, a `key` that is null or absent means disabled, a `key`
// object has all four members, anything else fails the file. Members it
// does not know are ignored.
std::optional<ShortcutOverride> DecodeKey(const base::Value* key) {
  ShortcutOverride state;
  if (!key || key->is_none()) {
    state.kind = ShortcutOverride::Kind::kDisabled;
    return state;
  }
  const base::DictValue* dict = key->GetIfDict();
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int> vk = dict->FindInt("vk");
  const std::optional<bool> ctrl = dict->FindBool("ctrl");
  const std::optional<bool> shift = dict->FindBool("shift");
  const std::optional<bool> alt = dict->FindBool("alt");
  if (!vk || !ctrl || !shift || !alt) {
    return std::nullopt;
  }
  state.kind = ShortcutOverride::Kind::kCustom;
  state.key.vk = *vk;
  state.key.modifiers = (*ctrl ? kShellKeyCtrl : 0u) |
                        (*shift ? kShellKeyShift : 0u) |
                        (*alt ? kShellKeyAlt : 0u);
  return state;
}

// Fills `out` and returns "" when `text` is the documented array, else
// says what is wrong (never with the text in it).
std::string Decode(const std::string& text, ShortcutOverrides* out) {
  std::optional<base::Value> root =
      base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!root) {
    return "not valid JSON";
  }
  const base::ListValue* list = root->GetIfList();
  if (!list) {
    return "not a list";
  }
  ShortcutOverrides loaded;
  for (const base::Value& item : *list) {
    const base::DictValue* record = item.GetIfDict();
    const std::optional<int> id =
        record ? record->FindInt("commandId") : std::nullopt;
    if (!id) {
      return "a record has no integer commandId";
    }
    const std::optional<ShortcutOverride> state =
        DecodeKey(record->Find("key"));
    if (!state) {
      return "a record has a key that is not {vk, ctrl, shift, alt}";
    }
    if (!loaded.emplace(*id, *state).second) {
      return "a command is listed twice";
    }
  }
  *out = std::move(loaded);
  return std::string();
}

std::string Encode(const ShortcutOverrides& overrides) {
  base::ListValue list;
  for (const auto& [id, state] : overrides) {  // Sorted by command id.
    base::DictValue record;
    record.Set("commandId", id);
    if (state.kind == ShortcutOverride::Kind::kCustom) {
      base::DictValue key;
      key.Set("vk", static_cast<int>(state.key.vk));
      key.Set("ctrl", (state.key.modifiers & kShellKeyCtrl) != 0);
      key.Set("shift", (state.key.modifiers & kShellKeyShift) != 0);
      key.Set("alt", (state.key.modifiers & kShellKeyAlt) != 0);
      record.Set("key", std::move(key));
    } else {
      record.Set("key", base::Value());
    }
    list.Append(std::move(record));
  }
  return base::WriteJson(list).value_or("[]");
}

CustomShortcutsFile::FileAccess::ReadResult ReadLive(const std::string& path,
                                                     std::string* data) {
  using Result = CustomShortcutsFile::FileAccess::ReadResult;
  const int fd = ::open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    return errno == ENOENT ? Result::kMissing : Result::kFailed;
  }
  data->clear();
  char buffer[4096];
  for (;;) {
    const ssize_t n = ::read(fd, buffer, sizeof(buffer));
    if (n < 0) {
      ::close(fd);
      return Result::kFailed;
    }
    if (n == 0) {
      break;
    }
    data->append(buffer, static_cast<size_t>(n));
  }
  ::close(fd);
  return Result::kRead;
}

bool WriteLive(const std::string& path, const std::string& data) {
  const size_t slash = path.rfind('/');
  if (slash != std::string::npos && slash > 0 &&
      !MakeDirectories(path.substr(0, slash))) {
    return false;
  }
  return port::WriteFileDurable(path, data);
}

// Like copyItem: an existing target is an error, so a recovery copy is
// never overwritten.
bool BackupLive(const std::string& from, const std::string& to) {
  std::string data;
  if (ReadLive(from, &data) !=
      CustomShortcutsFile::FileAccess::ReadResult::kRead) {
    return false;
  }
  const int fd = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0) {
    return false;
  }
  size_t done = 0;
  bool ok = true;
  while (done < data.size()) {
    const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
    if (n <= 0) {
      ok = false;
      break;
    }
    done += static_cast<size_t>(n);
  }
  ok = ::fsync(fd) == 0 && ok;
  ok = ::close(fd) == 0 && ok;
  if (!ok) {
    ::unlink(to.c_str());
  }
  return ok;
}

}  // namespace

std::string CustomShortcutsPath(const std::string& user_data_dir,
                                const std::string& account_id) {
  const std::string root = user_data_dir + "/Phi";
  if (account_id.empty()) {
    return root + "/" + kFileName;
  }
  return port::AccountDirPath(root, account_id) + "/" + kFileName;
}

CustomShortcutsFile::FileAccess CustomShortcutsFile::LiveFileAccess() {
  return {ReadLive, WriteLive, BackupLive};
}

CustomShortcutsFile::CustomShortcutsFile() : files_(LiveFileAccess()) {}

CustomShortcutsFile::CustomShortcutsFile(FileAccess files)
    : files_(std::move(files)) {}

CustomShortcutsFile::~CustomShortcutsFile() = default;

bool CustomShortcutsFile::Reload(const std::string& path) {
  if (path != path_) {
    overrides_.clear();
    recovery_path_.clear();
  }
  path_ = path;
  std::string text;
  const FileAccess::ReadResult read = files_.read(path, &text);
  if (read == FileAccess::ReadResult::kMissing) {
    overrides_.clear();
    load_failed_ = false;
    load_error_.clear();
    return true;
  }
  std::string error = read == FileAccess::ReadResult::kFailed
                          ? "the file cannot be read"
                          : Decode(text, &overrides_);
  load_failed_ = !error.empty();
  load_error_ = std::move(error);
  return !load_failed_;
}

bool CustomShortcutsFile::Set(const std::string& path,
                              int id,
                              const std::optional<ShortcutOverride>& state,
                              const ShortcutOverrides& conflicts) {
  if (path != path_) {
    Reload(path);
  }
  if (load_failed_) {
    return false;
  }
  ShortcutOverrides updated = overrides_;
  for (const auto& [other, other_state] : conflicts) {
    if (other != id) {
      updated[other] = other_state;
    }
  }
  if (state) {
    updated[id] = *state;
  } else {
    updated.erase(id);
  }
  return Commit(path, updated);
}

bool CustomShortcutsFile::RestoreDefaults(const std::string& path) {
  if (path != path_) {
    Reload(path);
  }
  if (load_failed_) {
    const std::string suffix = ".json";
    const std::string stem =
        path.size() > suffix.size() && path.compare(path.size() - suffix.size(),
                                                    suffix.size(), suffix) == 0
            ? path.substr(0, path.size() - suffix.size())
            : path;
    const std::string backup =
        stem + ".recovery-" + store::NewUppercaseUuid() + ".json";
    if (!files_.backup(path, backup)) {
      return false;
    }
    recovery_path_ = backup;
  }
  return Commit(path, {});
}

bool CustomShortcutsFile::Commit(const std::string& path,
                                 const ShortcutOverrides& updated) {
  if (!files_.write(path, Encode(updated))) {
    return false;
  }
  overrides_ = updated;
  path_ = path;
  load_failed_ = false;
  load_error_.clear();
  return true;
}

}  // namespace phi_client
