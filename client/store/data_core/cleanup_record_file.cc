// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/cleanup_record_file.h"

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/store/device_key_files.h"
#include "datacore/sync/ports.h"

namespace phi_client {

namespace {

using phi_datacore::sync::CleanupRecord;

constexpr char kFileName[] = "/sync-cleanup.json";
// Mac's member names (DataCoreSyncCleanup.swift:56-66).
constexpr char kBarrier[] = "barrier";
constexpr char kReference[] = "reference";
constexpr char kEpoch[] = "epoch";
constexpr char kReceipts[] = "receipts";
constexpr char kPending[] = "pending";
// A JSON number keeps a whole number exactly up to this.
constexpr int64_t kMaxExact = int64_t{1} << 53;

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

// A whole number of at most 2^53, as an int or a double.
std::optional<int64_t> WholeNumber(const base::Value& value) {
  if (value.is_int()) {
    return value.GetInt();
  }
  if (!value.is_double()) {
    return std::nullopt;
  }
  const double d = value.GetDouble();
  if (!(d >= -static_cast<double>(kMaxExact) &&
        d <= static_cast<double>(kMaxExact)) ||
      std::trunc(d) != d) {
    return std::nullopt;
  }
  return static_cast<int64_t>(d);
}

// Mac's Contents as Swift's decoder takes it: "receipts" is required, the
// optionals may be missing or null, other members are ignored.
std::optional<CleanupRecord> Decode(const std::string& text) {
  std::optional<base::Value> json = base::JSONReader::Read(text);
  if (!json || !json->is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = json->GetDict();
  CleanupRecord record;
  const base::ListValue* receipts = dict.FindList(kReceipts);
  if (!receipts) {
    return std::nullopt;
  }
  for (const base::Value& receipt : *receipts) {
    if (!receipt.is_string()) {
      return std::nullopt;
    }
    record.receipts.push_back(receipt.GetString());
  }
  if (const base::Value* barrier = dict.Find(kBarrier);
      barrier && !barrier->is_none()) {
    if (!barrier->is_dict()) {
      return std::nullopt;
    }
    const std::string* reference = barrier->GetDict().FindString(kReference);
    const base::Value* epoch_value = barrier->GetDict().Find(kEpoch);
    const std::optional<int64_t> epoch =
        epoch_value ? WholeNumber(*epoch_value) : std::nullopt;
    if (!reference || !epoch) {
      return std::nullopt;
    }
    record.barrier = CleanupRecord::Barrier{*reference, *epoch};
  }
  if (const base::Value* pending = dict.Find(kPending);
      pending && !pending->is_none()) {
    const std::optional<int64_t> mode = WholeNumber(*pending);
    if (!mode || *mode < std::numeric_limits<int32_t>::min() ||
        *mode > std::numeric_limits<int32_t>::max()) {
      return std::nullopt;
    }
    record.pending_mode = static_cast<int32_t>(*mode);
  }
  return record;
}

// Mac's JSONEncoder leaves an unset optional out. nullopt when the epoch
// would not read back exactly.
std::optional<std::string> Encode(const CleanupRecord& record) {
  base::DictValue dict;
  base::ListValue receipts;
  for (const std::string& receipt : record.receipts) {
    receipts.Append(receipt);
  }
  dict.Set(kReceipts, std::move(receipts));
  if (record.barrier) {
    if (record.barrier->epoch > kMaxExact ||
        record.barrier->epoch < -kMaxExact) {
      return std::nullopt;
    }
    base::DictValue barrier;
    barrier.Set(kReference, record.barrier->reference);
    barrier.Set(kEpoch, JsonNumber(record.barrier->epoch));
    dict.Set(kBarrier, std::move(barrier));
  }
  if (record.pending_mode) {
    dict.Set(kPending, *record.pending_mode);
  }
  std::string text = WriteJson(dict);
  if (text.empty()) {
    return std::nullopt;
  }
  return text;
}

// The record in |path|: empty when there is no file (Mac :95-98).
std::optional<CleanupRecord> Load(const std::string& path) {
  bool missing = false;
  const std::optional<std::string> text = ReadWhole(path, &missing);
  if (!text) {
    return missing ? std::optional<CleanupRecord>(CleanupRecord{})
                   : std::nullopt;
  }
  return Decode(*text);
}

}  // namespace

CleanupRecordFile::CleanupRecordFile(const std::string& account_dir)
    : path_(account_dir + kFileName) {}

CleanupRecordFile::~CleanupRecordFile() = default;

void CleanupRecordFile::Read(
    std::function<void(std::optional<CleanupRecord>)> done) {
  worker_.Post([this, done = std::move(done)] { done(Load(path_)); });
}

// Mac DataCoreCleanupRecord.update (:77-86): read, change, replace.
void CleanupRecordFile::Update(std::function<void(CleanupRecord&)> change,
                               std::function<void(bool)> done) {
  worker_.Post([this, change = std::move(change), done = std::move(done)] {
    std::optional<CleanupRecord> record = Load(path_);
    if (!record) {
      done(false);
      return;
    }
    change(*record);
    const std::optional<std::string> text = Encode(*record);
    done(text && WriteFileDurably(path_, *text));
  });
}

}  // namespace phi_client
