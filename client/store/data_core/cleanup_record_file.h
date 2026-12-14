// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_CLEANUP_RECORD_FILE_H_
#define CLIENT_STORE_DATA_CORE_CLEANUP_RECORD_FILE_H_

#include <functional>
#include <optional>
#include <string>

#include "client/store/data_core/serial_worker.h"
#include "datacore/sync/ports.h"

namespace phi_client {

// The account's CleanupRecord (datacore/sync/ports.h, CleanupRecordStore) in
// <account dir>/sync-cleanup.json (Mac keeps it in <account
// dir>/core/sync-cleanup.json, AccountDataCore.swift: 177-182). The JSON is
// Mac's (DataCoreSyncCleanup.swift:56-66, DataCoreCleanupRecord.Contents):
// {"barrier": {"reference": <string>, "epoch": <integer>}, "receipts":
// [<string>...], "pending": <integer>}, "barrier" and "pending" left out when
// unset. No file reads as an empty record; a file that is not such JSON cannot
// be read (nullopt), and an Update then writes nothing and answers false (Mac
// `update` throws before it writes, :77-86). An epoch beyond +-2^53 is not
// written (a JSON number keeps it exactly only below that): Update answers
// false.
//
// Every call runs on the record's own worker thread, one after another in
// order, and answers there, never inside the call. A write replaces the
// file durably (a temp file, fsync, rename, fsync of the directory:
// port::WriteFileDurable), so a crash leaves the old record or the new
// one. The directory is not created: the host made the account directory.
// Destruction drops the calls not yet started and waits for the one in
// hand; a `done` must not destroy the record.
class CleanupRecordFile final : public phi_datacore::sync::CleanupRecordStore {
 public:
  explicit CleanupRecordFile(const std::string& account_dir);
  CleanupRecordFile(const CleanupRecordFile&) = delete;
  CleanupRecordFile& operator=(const CleanupRecordFile&) = delete;
  ~CleanupRecordFile() override;

  void Read(
      std::function<void(std::optional<phi_datacore::sync::CleanupRecord>)>
          done) override;
  void Update(std::function<void(phi_datacore::sync::CleanupRecord&)> change,
              std::function<void(bool)> done) override;

 private:
  const std::string path_;
  // Declared last: joined before the path goes.
  SerialWorker worker_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_CLEANUP_RECORD_FILE_H_
