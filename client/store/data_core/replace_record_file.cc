// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/replace_record_file.h"

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/store/device_key_files.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/replace_work.h"

namespace phi_client {

namespace {

using phi_datacore::sync::ReplaceRecord;
using phi_datacore::sync::ReplaceRecordRead;

constexpr char kFileName[] = "/pairing-replace.json";
// Mac's member names (DataCoreReplace.swift:21-27).
constexpr char kOperation[] = "operation";
constexpr char kProfiles[] = "profiles";
constexpr char kReplaced[] = "replaced";

// The whole file; nullopt and |missing| when there is none, nullopt alone
// when it cannot be read.
std::optional<std::string> ReadWhole(const std::string& path, bool* missing) {
  *missing = false;
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    *missing = errno == ENOENT;
    return std::nullopt;
  }
  std::string text;
  char buffer[4096];
  for (;;) {
    const ssize_t got = read(fd, buffer, sizeof(buffer));
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got < 0) {
      close(fd);
      return std::nullopt;
    }
    if (got == 0) {
      break;
    }
    text.append(buffer, static_cast<size_t>(got));
  }
  close(fd);
  return text;
}

// Mac's Contents as Swift's decoder takes it: the three keys required with
// their types, other members ignored.
std::optional<ReplaceRecord> Decode(const std::string& text) {
  std::optional<base::Value> json = base::JSONReader::Read(text);
  if (!json || !json->is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = json->GetDict();
  const std::string* operation_text = dict.FindString(kOperation);
  const base::ListValue* profiles = dict.FindList(kProfiles);
  const std::optional<bool> replaced = dict.FindBool(kReplaced);
  if (!operation_text || !profiles || !replaced) {
    return std::nullopt;
  }
  std::optional<std::string> operation =
      phi_datacore::sync::OperationFromText(*operation_text);
  if (!operation) {
    return std::nullopt;
  }
  ReplaceRecord record;
  record.operation = std::move(*operation);
  record.replaced = *replaced;
  for (const base::Value& profile : *profiles) {
    if (!profile.is_string()) {
      return std::nullopt;
    }
    record.profiles.push_back(profile.GetString());
  }
  return record;
}

// nullopt for an operation that is not 16 bytes.
std::optional<std::string> Encode(const ReplaceRecord& record) {
  const std::string operation =
      phi_datacore::sync::OperationText(record.operation);
  if (operation.empty()) {
    return std::nullopt;
  }
  base::DictValue dict;
  dict.Set(kOperation, operation);
  base::ListValue profiles;
  for (const std::string& profile : record.profiles) {
    profiles.Append(profile);
  }
  dict.Set(kProfiles, std::move(profiles));
  dict.Set(kReplaced, record.replaced);
  std::string text = WriteJson(dict);
  if (text.empty()) {
    return std::nullopt;
  }
  return text;
}

ReplaceRecordRead Load(const std::string& path) {
  ReplaceRecordRead read;
  bool missing = false;
  const std::optional<std::string> text = ReadWhole(path, &missing);
  if (!text) {
    // Mac :39: no file, no record.
    read.readable = missing;
    return read;
  }
  read.record = Decode(*text);
  read.readable = read.record.has_value();
  return read;
}

}  // namespace

ReplaceRecordFile::ReplaceRecordFile(const std::string& account_dir)
    : path_(account_dir + kFileName) {}

ReplaceRecordFile::~ReplaceRecordFile() = default;

void ReplaceRecordFile::Read(std::function<void(ReplaceRecordRead)> done) {
  worker_.Post([this, done = std::move(done)] { done(Load(path_)); });
}

void ReplaceRecordFile::Write(ReplaceRecord record,
                              std::function<void(bool)> done) {
  worker_.Post([this, record = std::move(record), done = std::move(done)] {
    const std::optional<std::string> text = Encode(record);
    done(text && WriteFileDurably(path_, *text));
  });
}

void ReplaceRecordFile::Remove(std::function<void(bool)> done) {
  // Mac :52-56: a missing file counts as removed.
  worker_.Post([this, done = std::move(done)] { done(RemoveKeyFile(path_)); });
}

}  // namespace phi_client
