// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_REPLACE_WORK_H_
#define DATACORE_SYNC_REPLACE_WORK_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/sync_state.h"

// "Use your account's data": the rules of the replace's record, and the resume
// of a replace at a mount. It follows the reference host of the data core
// (Mac's data-core branch, MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715,
// Sources/DataCore/DataCoreReplace.swift, "REPL" below).
//
// The record (ReplaceRecord, the platform's ReplaceRecordStore) is read and
// written through the host: the work asks with ReadRecord / WriteRecord /
// RemoveRecord and the host hands each answer back later (OnRecordRead,
// OnRecordChanged), on the work's thread, never inside the call.
//
// Threads: used on one, the host's (the UI thread). No thread, lock, clock,
// timer or random source.

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// What an answer of ReplaceLocalData does to the record (REPL:68-89).
enum class ReplaceRecordChange {
  // PROFILES_REMAIN, BUSY, UNSPECIFIED and an answer this build does not
  // know: the same work goes again.
  kKeep,
  // REPLACED: the record says so.
  kMarkReplaced,
  // PAIRED and every answer that says that nothing changed.
  kRemove,
};
ReplaceRecordChange RecordChangeAfter(host_v1::LocalReplacementOutcome outcome);

// The outcome's name for a log line, as Mac's Swift case names
// (REPL:107); "unrecognized" for a number this build does not know.
const char* LocalReplacementName(host_v1::LocalReplacementOutcome outcome);

// The record's text form of an operation: the 16 bytes as a UUID, 8-4-4-4-12
// hexadecimal digits, upper case as Swift's encoder writes it. Empty for
// anything but 16 bytes.
std::string OperationText(std::string_view operation);
// The 16 bytes of a UUID text in either case; nullopt for any other text.
std::optional<std::string> OperationFromText(std::string_view text);

// The resume of a replace at a mount (REPL:91-113; Mac AccountDataCore.swift
// :779-781, :813-826): a record whose work the core has not answered
// REPLACED for is sent again, without the host duties and without a page;
// its answer updates the record (RecordChangeAfter) and is logged as one
// line. Nothing more: a work that does not complete waits for the next
// mount (no retry of its own, no timer).
class ReplaceResume {
 public:
  using Submitted = SyncStateModel::Submitted;
  using SubmitStatus = SyncStateModel::SubmitStatus;
  // The mount's Submit, as SyncStateModel's: it never hands a Completed to
  // the work before it returns.
  using Submit = SyncStateModel::Submit;
  // Reads the record; answered by OnRecordRead.
  using ReadRecord = std::function<void()>;
  // Replaces the record; answered by OnRecordChanged.
  using WriteRecord = std::function<void(ReplaceRecord record)>;
  // Deletes the record; answered by OnRecordChanged.
  using RemoveRecord = std::function<void()>;
  // One line for the host's log: never a Profile, the operation or a count.
  using Log = SyncStateModel::Log;

  ReplaceResume(std::string store,
                Submit submit,
                ReadRecord read_record,
                WriteRecord write_record,
                RemoveRecord remove_record,
                Log log);
  ReplaceResume(const ReplaceResume&) = delete;
  ReplaceResume& operator=(const ReplaceResume&) = delete;
  ~ReplaceResume();

  // The mount's sync started: the record is read, once per work.
  void OnMountReady();
  void OnRecordRead(const ReplaceRecordRead& read);
  void OnRecordChanged(bool done);
  // False when |completed| is not the answer of the resumed work.
  bool OnCompleted(const host_v1::Completed& completed);
  // The mount ended: every later input is ignored.
  void OnEnded();

 private:
  enum class Stage {
    kIdle,
    kReading,
    kSent,
    kChanging,
    kDone,
  };

  const std::string store_;
  const Submit submit_;
  const ReadRecord read_record_;
  const WriteRecord write_record_;
  const RemoveRecord remove_record_;
  const Log log_;

  Stage stage_ = Stage::kIdle;
  uint64_t ticket_ = 0;
  ReplaceRecord record_;
  // The outcome's line, logged once the record changed.
  std::string logged_;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_REPLACE_WORK_H_
