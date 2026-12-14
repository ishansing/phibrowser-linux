// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_CLEANUP_WORK_H_
#define DATACORE_SYNC_CLEANUP_WORK_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/sync_state.h"

// The cleanup works of one mounted account: the removal of this device, the
// reset of the account's sync data and the reconfiguration (phi_host.proto
// RemoveThisDevice, ResetAccountSyncData, ReconfigureSync, answered
// SyncCleanup), the pending one kept in the cleanup record and sent again at
// each mount, and the quiesce barrier released when sync is ready again. It
// follows the reference host of the data core (Mac's data-core branch, MACDC =
// phibrowser-mac origin/integration/phi-data-core 84ad0715,
// Sources/DataCore/AccountDataCore.swift and DataCoreSyncCleanup.swift).
//
// The record (CleanupRecord, the platform's CleanupRecordStore) is read and
// written through the host: the model asks with ReadRecord / UpdateRecord
// and the host hands every read back as OnRecordRead, on the model's
// thread. An update answers nothing: the model reads the record again
// after it. The quiesce barrier is written by the cleanup effects on the
// sync sequence; the host calls RecordChanged() after it, so that
// barrier_held() follows.
//
// No timer: a work the core's mailbox refused (BUSY) is owed and sent at
// the next Completed the host hands in.
//
// Threads: used on one, the host's (the UI thread). The work starts none,
// takes no lock, reads no clock. It may be destroyed on another thread
// after the host's last use: the owner's release orders it.

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// How a cleanup work that was run ended (MACDC DataCoreSyncCleanup.swift
// :296-313 for the two without an answer).
struct CleanupOutcome {
  enum class End {
    kAnswered,
    // The store refuses the cleanup for now (STORE_ERROR_CODE_CLEANUP_
    // PENDING).
    kBlocked,
    // The work could not be sent, or ended without an answer otherwise.
    kUnavailable,
  };
  // The work that was run.
  host_v1::SyncCleanupMode mode = host_v1::SyncCleanupMode::kUnspecified;
  End end = End::kUnavailable;
  // With kAnswered.
  host_v1::SyncCleanup answer;

  bool operator==(const CleanupOutcome&) const = default;
};

class CleanupWork {
 public:
  using Submitted = SyncStateModel::Submitted;
  using SubmitStatus = SyncStateModel::SubmitStatus;
  // The mount's Submit, as SyncStateModel's: it never hands a Completed to
  // the model before it returns.
  using Submit = SyncStateModel::Submit;
  using RecordChange = std::function<void(CleanupRecord&)>;
  // Reads the record (CleanupRecordStore::Read); the host hands the answer
  // to OnRecordRead later, never inside this call: one answer for each
  // call, in the order of the calls (the store applies its calls in order;
  // a second answer of one Read is dropped by the host).
  using ReadRecord = std::function<void()>;
  // Applies |change| to the record (CleanupRecordStore::Update). |change|
  // may run on any thread: it holds no reference to the model.
  using UpdateRecord = std::function<void(RecordChange change)>;
  // Told how each work that Run started ended (the Sync pane shows it). Never
  // told of a work sent again at a mount (MACDC AccountDataCore.swift:435-439
  // drops that result). It may destroy the model.
  using Listener = std::function<void(const CleanupOutcome&)>;
  // One line for the host's log: the work and its outcome, nothing of the
  // account.
  using Log = SyncStateModel::Log;

  // |store| is the mount's (MountReady.store).
  CleanupWork(std::string store,
              Submit submit,
              ReadRecord read_record,
              UpdateRecord update_record,
              Log log);
  CleanupWork(const CleanupWork&) = delete;
  CleanupWork& operator=(const CleanupWork&) = delete;
  ~CleanupWork();

  void SetListener(Listener listener);
  // Told once after each read of the record whose pending_mode() differs from
  // the one before (the pane's "Try again"); as the listener, the last thing of
  // an input, and it may destroy the model.
  void SetRecordListener(std::function<void()> listener);

  // Sends the work of |mode| (MACDC AccountDataCore.swift:365-375); a mode
  // without a work ends kUnavailable at once.
  void Run(host_v1::SyncCleanupMode mode);
  // The mount is ready: the record is read and a pending work sent again,
  // once (MACDC AccountDataCore.swift:435-439, :776-777).
  void OnMountReady();
  // At READY a held barrier is released: the barrier and the receipts are
  // cleared (MACDC AccountDataCore.swift:225-232).
  void OnSyncStatus(const host_v1::SyncStatusChanged& status);
  // Something else wrote the record (the quiesce barrier): it is read
  // again.
  void RecordChanged();
  // A read of the record: nullopt when it could not be read.
  void OnRecordRead(std::optional<CleanupRecord> record);
  // A Completed the host received. False when its ticket is not one of the
  // model's; every Completed may free the core's mailbox, so what is owed
  // is sent here.
  bool OnCompleted(const host_v1::Completed& completed);
  // The mount ended: nothing is owed, and every later input is ignored.
  void OnEnded();

  // The quiesce barrier holds: the record holds one, or it could not be read,
  // or it was not read yet (MACDC DataCoreSyncCleanup.swift:87-93: a broken
  // record never lets sync writers start). The host asks no RequestSync while
  // it holds (MACDC AccountDataCore.swift:447).
  bool barrier_held() const;
  // The pending work the last read of the record holds (MACDC
  // DataCoreSyncPaneView.swift:284, :349); nullopt before the first read,
  // for a record that could not be read, without one, and for a number
  // that names no work.
  std::optional<host_v1::SyncCleanupMode> pending_mode() const;

 private:
  struct Work {
    host_v1::SyncCleanupMode mode = host_v1::SyncCleanupMode::kUnspecified;
    // Started by Run: the listener is told how it ended.
    bool tell = false;
  };

  // Owes |work| and sends what is owed.
  void Want(Work work);
  // Sends what is owed, in order, until the core is busy.
  void Flush();
  // False when the core was busy: the work stays owed.
  bool SubmitWork(const Work& work);
  // Keeps the pending mode of |answer| in the record (MACDC
  // AccountDataCore.swift:381-387).
  void KeepPending(const host_v1::SyncCleanup& answer);
  // Asks for a read; returns its number.
  uint64_t AskRead();
  // Reads the record again after the update.
  void Update(RecordChange change);
  // Keeps |outcome| for the listener when |work| was started by Run.
  void Tell(const Work& work, const CleanupOutcome& outcome);
  // Tells the listener what Tell kept; the last thing each entry does, since
  // the listener may destroy the model.
  void Deliver();

  const std::string store_;
  const Submit submit_;
  const ReadRecord read_record_;
  const UpdateRecord update_record_;
  const Log log_;
  Listener listener_;
  std::function<void()> record_listener_;
  // A read changed pending_mode(): the record listener is told in Deliver.
  bool pending_changed_ = false;

  bool ended_ = false;
  // The last read: unset before the first, nullopt when unreadable.
  std::optional<std::optional<CleanupRecord>> record_;
  // The reads asked for and answered so far; the number of the read that
  // the mount's resume and READY's release wait for (0: none).
  uint64_t reads_asked_ = 0;
  uint64_t reads_answered_ = 0;
  uint64_t resume_at_ = 0;
  uint64_t release_at_ = 0;
  // The works owed (BUSY), in order, one per mode.
  std::vector<Work> owed_;
  // The works in flight, by ticket.
  std::map<uint64_t, Work> in_flight_;
  // The outcomes the listener is told at the end of the entry.
  std::vector<CleanupOutcome> to_tell_;
  // Deliver's re-entrance guard, and the destructor's notice: points to
  // Deliver's local flag while it calls out.
  bool delivering_ = false;
  bool* destroyed_ = nullptr;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_CLEANUP_WORK_H_
