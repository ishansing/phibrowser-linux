// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_REPLACE_RECORD_FILE_H_
#define CLIENT_STORE_DATA_CORE_REPLACE_RECORD_FILE_H_

#include <functional>
#include <string>

#include "client/store/data_core/serial_worker.h"
#include "datacore/sync/ports.h"

namespace phi_client {

// The account's ReplaceRecord (datacore/sync/ports.h, ReplaceRecordStore) in
// <account dir>/pairing-replace.json (Mac keeps it in <account
// dir>/core/pairing-replace.json, AccountDataCore.swift: 183-185). The JSON is
// Mac's (DataCoreReplace.swift:21-27): {"operation": <UUID text, upper case
// written, either case read>, "profiles": [<string>...], "replaced": <bool>}.
// No file reads as no record; a file that is not JSON, not an object, lacks a
// key, has one of another type or an operation that is not a UUID cannot be
// read, and is left as it is.
//
// Every call runs on the record's own worker thread, one after another in
// order, and answers there, never inside the call. A write replaces the
// file durably with the cleanup record's helper (WriteFileDurably), so a
// crash leaves the old record or the new one. The directory is not created:
// the host made the account directory. Destruction drops the calls not yet
// started and waits for the one in hand; a `done` must not destroy the
// record.
class ReplaceRecordFile final : public phi_datacore::sync::ReplaceRecordStore {
 public:
  explicit ReplaceRecordFile(const std::string& account_dir);
  ReplaceRecordFile(const ReplaceRecordFile&) = delete;
  ReplaceRecordFile& operator=(const ReplaceRecordFile&) = delete;
  ~ReplaceRecordFile() override;

  void Read(
      std::function<void(phi_datacore::sync::ReplaceRecordRead)> done) override;
  void Write(phi_datacore::sync::ReplaceRecord record,
             std::function<void(bool)> done) override;
  void Remove(std::function<void(bool)> done) override;

 private:
  const std::string path_;
  // Declared last: joined before the path goes.
  SerialWorker worker_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_REPLACE_RECORD_FILE_H_
