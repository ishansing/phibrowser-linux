// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_SYNC_STATE_H_
#define DATACORE_SYNC_SYNC_STATE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include "datacore/codec/host_v1.h"

// The sync state of one mounted account: the driver of the core's unlock
// (UnlockSync) and of the rounds the host asks for (RequestSync), and the view
// of where sync stands that the Sync pages show, built from the core's
// SyncStatusChanged and SyncReport events. It follows the reference host of the
// data core (Mac's data-core branch, Sources/DataCore/AccountDataCore.swift,
// DataCoreSyncStatus.swift, DataCoreSyncReport.swift,
// DataCoreSyncPaneView.swift).
//
// No timer: every submission answers an input of the host (a mount, a
// finished setup, a sign-in, a new token, the foreground, Sync Now). The
// core retries the unlock by itself (phi_host.proto SyncStatus WAITING). A
// submission the core's mailbox refused (BUSY) is owed and sent again at
// the next Completed the host hands in; several wishes of one kind wait as
// one.
//
// The view holds enums only: the words are the pages'.
//
// Threads: used on one, the host's (the UI thread). The model starts none,
// takes no lock, reads no clock. It may be destroyed on another thread
// after the host's last use: the owner's release orders it.

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// Where the core's unlock stands (DataCoreSyncState): kNotStarted before
// the first status of the mount and after its end, then Mac's eight
// statuses one to one.
enum class SyncState {
  kNotStarted,
  kUnlocking,
  kResolving,
  kReady,
  kWaiting,
  kNeedsJoin,
  kNotSignedIn,
  kDeviceKeyMissing,
  kStopped,
};

// The report's problem (phi_host.proto SyncProblem); kNone also for
// UNSPECIFIED.
enum class ReportProblem {
  kNone,
  kOffline,
  kServiceError,
  kNotSignedIn,
  kDeviceRemoved,
  kDeviceKeyMissing,
  kResetRequired,
  kLocalStateMissing,
  kUnnamedFailure,
};

// The report's status line when there is no problem: a round runs, or the
// last round of this mount published everything, or neither.
enum class ReportStatus {
  kNone,
  kSyncing,
  kUpToDate,
};

// The core's SyncReport as the page shows it (DataCoreSyncReportLines),
// without words or time formatting.
struct ReportView {
  ReportProblem problem = ReportProblem::kNone;
  // kNone while a problem stands.
  ReportStatus status = ReportStatus::kNone;
  // Rounds in a row that failed; kept for kUnnamedFailure only, the one
  // problem whose words name the count.
  uint32_t failed_rounds = 0;
  // The host's wall time of the last round of this mount that published
  // everything, as the core gave it: absent before the first.
  std::optional<int64_t> last_success_ms;
  // The device must be set up again.
  bool setup_required = false;

  bool operator==(const ReportView&) const = default;
};

struct SyncView {
  SyncState state = SyncState::kNotStarted;
  // The latest report, while the state is not kNotStarted.
  std::optional<ReportView> report;
  // Sync Now is offered: only while the state is kReady.
  bool sync_now_offered = false;
  // The setup is offered: the state is kNotStarted or kNeedsJoin, or the
  // latest report asks for a new setup.
  bool setup_offered = true;
  // Requests of other devices may be read and approved: only while the
  // state is kReady.
  bool approvals_possible = false;
  // The platform's key store is locked (set by the platform).
  bool key_store_locked = false;

  bool operator==(const SyncView&) const = default;
};

class SyncStateModel {
 public:
  enum class SubmitStatus {
    kAccepted,
    kBusy,     // The core's mailbox is full: try again later.
    kRefused,  // Anything else: the mount is not usable.
  };
  struct Submitted {
    SubmitStatus status = SubmitStatus::kRefused;
    uint64_t ticket = 0;  // Set when kAccepted.
  };
  // The mount's Submit. It must not hand a Completed to the model before
  // it returns: the model matches the answer by the ticket this returns.
  using Submit = std::function<Submitted(const host_v1::Submission&)>;
  // Told once per change of view(), never from inside another call of the
  // listener. It may destroy the model.
  using Listener = std::function<void()>;
  // One line for the host's log: the trigger and the outcome, nothing of
  // the account.
  using Log = std::function<void(const std::string& line)>;

  // |store| is the mount's (MountReady.store).
  SyncStateModel(std::string store, Submit submit, Log log);
  SyncStateModel(const SyncStateModel&) = delete;
  SyncStateModel& operator=(const SyncStateModel&) = delete;
  ~SyncStateModel();

  void SetListener(Listener listener);

  // The mount is ready: the unlock starts (a store that is not paired
  // answers NOT_ENROLLED and nothing runs).
  void OnMountReady();
  // A setup paired this device.
  void OnSetupPaired();
  // The user signed in again while this mount lives.
  void OnSignInCompleted();
  // The platform holds a token newer than the one the service refused:
  // one unlock per refusal, while the state is kNotSignedIn.
  void OnTokenRenewed();
  // The app came to the foreground.
  void OnForeground();
  // Sync Now: a round, only while the state is kReady.
  void SyncNow();
  void SetKeyStoreLocked(bool locked);

  void OnSyncStatus(const host_v1::SyncStatusChanged& status);
  void OnSyncReport(const host_v1::SyncReport& report);
  // A Completed the host received. False when its ticket is not one of the
  // model's; every Completed may free the core's mailbox, so what is owed
  // is sent here.
  bool OnCompleted(const host_v1::Completed& completed);
  // The mount ended: the view goes back to kNotStarted without a report,
  // nothing is owed, and every later input and event is ignored.
  void OnEnded();

  const SyncView& view() const { return view_; }

 private:
  // What the model submits, in the order an owed one is sent.
  enum class Work { kUnlock, kForeground, kUser };
  static const char* WorkName(Work work);
  // "<work> (<reason>)", for the log.
  static std::string Describe(Work work, const char* reason);

  // Owes |work| and sends what is owed.
  void Want(Work work, const char* reason);
  // Sends what is owed, in Work order, until the core is busy.
  void Flush();
  // False when the core was busy: the work stays owed. A refused work is
  // dropped.
  bool SubmitWork(Work work, const char* reason);
  SyncView Build() const;
  // Rebuilds the view and tells the listener when it changed.
  void Update();

  const std::string store_;
  const Submit submit_;
  const Log log_;
  Listener listener_;

  SyncView view_;
  // The last view the listener was told of.
  SyncView told_;
  SyncState state_ = SyncState::kNotStarted;
  std::optional<host_v1::SyncReport> report_;
  bool key_store_locked_ = false;
  bool ended_ = false;
  // The submissions owed (BUSY): the reason of each, by work.
  std::map<Work, const char*> owed_;
  // The submissions in flight: ticket -> work and reason.
  std::map<uint64_t, std::pair<Work, const char*>> in_flight_;
  // An unlock was asked for a new token, and since then neither a mount,
  // a setup nor a sign-in asked for one: a new token asks for no more (one
  // per refusal).
  bool token_unlock_sent_ = false;
  // Update's re-entrance guard, and the destructor's notice: points to
  // Update's local flag while it tells the listener.
  bool delivering_ = false;
  bool* destroyed_ = nullptr;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_SYNC_STATE_H_
