// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/data_core_sync_pane.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "client/store/data_core/sync_host.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "datacore/codec/host_v1.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/sync_state.h"

namespace phi_client::data_core {

namespace {

const char* StateWord(sync::SyncState state) {
  switch (state) {
    case sync::SyncState::kNotStarted:
      return "not_started";
    case sync::SyncState::kUnlocking:
      return "unlocking";
    case sync::SyncState::kResolving:
      return "resolving";
    case sync::SyncState::kReady:
      return "ready";
    case sync::SyncState::kWaiting:
      return "waiting";
    case sync::SyncState::kNeedsJoin:
      return "needs_join";
    case sync::SyncState::kNotSignedIn:
      return "not_signed_in";
    case sync::SyncState::kDeviceKeyMissing:
      return "device_key_missing";
    case sync::SyncState::kStopped:
      return "stopped";
  }
  return "not_started";
}

const char* ProblemWord(sync::ReportProblem problem) {
  switch (problem) {
    case sync::ReportProblem::kNone:
      return "none";
    case sync::ReportProblem::kOffline:
      return "offline";
    case sync::ReportProblem::kServiceError:
      return "service_error";
    case sync::ReportProblem::kNotSignedIn:
      return "not_signed_in";
    case sync::ReportProblem::kDeviceRemoved:
      return "device_removed";
    case sync::ReportProblem::kDeviceKeyMissing:
      return "device_key_missing";
    case sync::ReportProblem::kResetRequired:
      return "reset_required";
    case sync::ReportProblem::kLocalStateMissing:
      return "local_state_missing";
    case sync::ReportProblem::kUnnamedFailure:
      return "unnamed_failure";
  }
  return "none";
}

const char* StatusWord(sync::ReportStatus status) {
  switch (status) {
    case sync::ReportStatus::kNone:
      return "none";
    case sync::ReportStatus::kSyncing:
      return "syncing";
    case sync::ReportStatus::kUpToDate:
      return "up_to_date";
  }
  return "none";
}

const char* ListingWord(sync::DeviceListing listing) {
  switch (listing) {
    case sync::DeviceListing::kLoading:
      return "loading";
    case sync::DeviceListing::kListed:
      return "listed";
    case sync::DeviceListing::kNotSignedIn:
      return "not_signed_in";
    case sync::DeviceListing::kUnavailable:
      return "unavailable";
  }
  return "loading";
}

// Mac DataCoreSyncPaneView.swift:508-539 (DataCoreJoinRequestText): one word
// per text; none for kNone.
const char* NoteWord(sync::DecisionNote note) {
  switch (note) {
    case sync::DecisionNote::kNone:
      return "";
    case sync::DecisionNote::kExpired:
      return "expired";
    case sync::DecisionNote::kChanged:
      return "changed";
    case sync::DecisionNote::kNotReady:
      return "not_ready";
    case sync::DecisionNote::kNotEnrolled:
      return "not_enrolled";
    case sync::DecisionNote::kNotSignedIn:
      return "not_signed_in";
    case sync::DecisionNote::kFailed:
      return "failed";
  }
  return "";
}

// Mac DataCoreSyncCleanup.swift:515-535 (DataCoreStartOverAnswer): one word per
// answer; none for kNone.
const char* StartOverAnswerWord(sync::StartOverAnswer answer) {
  switch (answer) {
    case sync::StartOverAnswer::kNone:
      return "";
    case sync::StartOverAnswer::kApproved:
      return "approved";
    case sync::StartOverAnswer::kDeclined:
      return "declined";
    case sync::StartOverAnswer::kFailed:
      return "failed";
  }
  return "";
}

// Mac DataCoreSyncPaneView.swift:717-723: anything but active and revoked
// is "Unknown".
const char* DeviceStatusWord(host_v1::AccountDeviceStatus status) {
  switch (status) {
    case host_v1::AccountDeviceStatus::kActive:
      return "active";
    case host_v1::AccountDeviceStatus::kRevoked:
      return "revoked";
    default:
      return "other";
  }
}

class DataCoreSyncPane final : public SyncPaneSource {
 public:
  DataCoreSyncPane(std::unique_ptr<SyncPaneHandle> handle,
                   SyncPaneEntries entries)
      : handle_(std::move(handle)), entries_(std::move(entries)) {
    // The owner's callbacks may destroy this source, and with it the handle
    // that calls: both are allowed (sync_host.h); nothing is touched after.
    handle_->SetOnChange([this] {
      const std::function<void()> changed = changed_;
      if (changed) {
        changed();
      }
    });
    handle_->SetOnEnded([this] {
      const std::function<void()> ended = ended_;
      if (ended) {
        ended();
      }
    });
  }
  DataCoreSyncPane(const DataCoreSyncPane&) = delete;
  DataCoreSyncPane& operator=(const DataCoreSyncPane&) = delete;
  ~DataCoreSyncPane() override = default;

  SyncPaneSnapshot Snapshot() const override {
    SyncPaneSnapshot snapshot =
        MakeSyncPaneSnapshot(handle_->sync_view(), handle_->view());
    // The mount's cleanup as this pane shows it.
    const SyncCleanupView cleanup = handle_->cleanup_view();
    snapshot.cleanup_running = cleanup.running;
    snapshot.cleanup_pending = cleanup.pending.has_value();
    snapshot.cleanup_message = CleanupMessageWord(cleanup.last);
    return snapshot;
  }
  void Tick() override { handle_->Tick(); }
  void SyncNow() override {
    if (!handle_->ended() && entries_.sync_now) {
      entries_.sync_now();
    }
  }
  void RetryKeyStore() override {
    if (!handle_->ended() && entries_.retry_keys) {
      entries_.retry_keys();
    }
  }
  void CheckKeyStore(std::function<void(bool)> done) override {
    if (handle_->ended() || !entries_.availability || !entries_.post) {
      return;
    }
    // The vault answers on its own thread; the answer goes back to the UI
    // thread and to this source only while it lives.
    const std::weak_ptr<bool> alive = alive_;
    const std::function<bool(std::function<void()>)> post = entries_.post;
    entries_.availability([alive, post, done](bool usable) {
      post([alive, done, usable] {
        if (alive.lock() && done) {
          done(usable);
        }
      });
    });
  }
  std::unique_ptr<SyncSetupSource> OpenSetup() override {
    if (handle_->ended() || !entries_.open_setup) {
      return nullptr;
    }
    return entries_.open_setup();
  }
  void RunCleanup(SyncCleanupAction action) override {
    if (!handle_->ended() && entries_.run_cleanup) {
      entries_.run_cleanup(action);
    }
  }
  void RetryPendingCleanup() override {
    if (!handle_->ended() && entries_.retry_cleanup) {
      entries_.retry_cleanup();
    }
  }
  void Approve(std::string_view request_id,
               std::string_view verification_code) override {
    handle_->Approve(request_id, verification_code);
  }
  void Deny(std::string_view request_id) override { handle_->Deny(request_id); }
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code) override {
    handle_->ApproveStartOver(join_request_id, verification_code);
  }
  void DeclineStartOver() override { handle_->DeclineStartOver(); }
  void DismissStartOverAnswer() override { handle_->DismissStartOverAnswer(); }
  void SetListener(std::function<void()> changed) override {
    changed_ = std::move(changed);
  }
  void SetEnded(std::function<void()> ended) override {
    ended_ = std::move(ended);
  }

 private:
  // Declared before the handle, so destroyed after it.
  std::function<void()> changed_;
  std::function<void()> ended_;
  const std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  std::unique_ptr<SyncPaneHandle> handle_;
  const SyncPaneEntries entries_;
};

}  // namespace

SyncPaneSnapshot MakeSyncPaneSnapshot(const sync::SyncView& sync,
                                      const sync::PaneView& pane) {
  SyncPaneSnapshot snapshot;
  snapshot.state = StateWord(sync.state);
  if (sync.report) {
    SyncPaneReport report;
    report.problem = ProblemWord(sync.report->problem);
    report.status = StatusWord(sync.report->status);
    report.failed_rounds = sync.report->failed_rounds;
    report.last_success_ms = sync.report->last_success_ms;
    snapshot.report = report;
  }
  snapshot.sync_now = sync.sync_now_offered;
  snapshot.setup_offered = sync.setup_offered;
  snapshot.key_store_locked = sync.key_store_locked;
  snapshot.listing = ListingWord(pane.listing);
  if (pane.listing == sync::DeviceListing::kListed) {
    for (const host_v1::AccountDevice& device : pane.devices) {
      SyncPaneDevice row;
      row.name = device.name;
      row.platform = device.platform;
      row.status = DeviceStatusWord(device.status);
      row.created_ms = device.created_ms;
      row.revoked_ms = device.revoked_ms;
      row.this_device = device.this_device;
      snapshot.devices.push_back(std::move(row));
    }
  }
  // The waiting requests in the service's order, busy while their decision runs
  // (Mac :637-679, :672-674), and the last note.
  for (const host_v1::PendingJoinRequest& request : pane.requests) {
    SyncPaneRequest row;
    row.request_id = request.request_id;
    row.name = request.name;
    row.platform = request.platform;
    row.verification_code = request.verification_code;
    row.expires_ms = request.expires_ms;
    row.busy = std::find(pane.busy_requests.begin(), pane.busy_requests.end(),
                         request.request_id) != pane.busy_requests.end();
    snapshot.requests.push_back(std::move(row));
  }
  snapshot.request_note = NoteWord(pane.note);
  // Another device's request to start sync over, field by field (Mac
  // DataCoreSyncPaneView.swift:680-707), and the answer's word with its note
  // only when it failed (Mac DataCoreSyncCleanup.swift: 515-535;
  // DataCoreSyncPaneView.swift:789-805).
  if (pane.start_over) {
    SyncPaneStartOver& request = snapshot.start_over.emplace();
    request.join_request_id = pane.start_over->join_request_id;
    request.name = pane.start_over->name;
    request.platform = pane.start_over->platform;
    request.verification_code = pane.start_over->verification_code;
    request.created_ms = pane.start_over->created_ms;
    request.execute_after_ms = pane.start_over->execute_after_ms;
    request.approvable = pane.start_over->approvable;
  }
  snapshot.start_over_answering = pane.answering_start_over;
  snapshot.start_over_answer = StartOverAnswerWord(pane.start_over_answer);
  if (pane.start_over_answer == sync::StartOverAnswer::kFailed) {
    snapshot.start_over_answer_note = NoteWord(pane.start_over_answer_note);
  }
  return snapshot;
}

std::string CleanupMessageWord(
    const std::optional<sync::CleanupOutcome>& outcome) {
  // Mac DataCoreSyncCleanup.swift:296-371, one word per text.
  if (!outcome) {
    return std::string();
  }
  switch (outcome->end) {
    case sync::CleanupOutcome::End::kBlocked:
      return "blocked";
    case sync::CleanupOutcome::End::kUnavailable:
      return "unavailable";
    case sync::CleanupOutcome::End::kAnswered:
      break;
  }
  using O = host_v1::SyncCleanupOutcome;
  switch (outcome->answer.outcome) {
    case O::kDeviceRemoved:
      return "device_removed";
    case O::kAccountSyncDataDeleted:
      return "account_sync_data_deleted";
    case O::kReconfigured:
      return "reconfigured";
    case O::kLastActiveDevice:
      return "last_active_device";
    case O::kNotLastDevice:
      return "not_last_device";
    case O::kDeviceNotFound:
      return "device_not_found";
    case O::kOperationConflict:
      return "operation_conflict";
    case O::kNotRegistered:
      return "not_registered";
    case O::kNotSignedIn:
      return "not_signed_in";
    case O::kPending:
      return "pending";
    case O::kOtherPending:
      return "other_pending";
    case O::kBusy:
      return "busy";
    default:
      // Mac :367-369: unspecified and an unknown value.
      return "save_failed";
  }
}

std::unique_ptr<SyncPaneSource> MakeDataCoreSyncPane(
    std::unique_ptr<SyncPaneHandle> handle,
    SyncPaneEntries entries) {
  if (!handle) {
    return nullptr;
  }
  return std::make_unique<DataCoreSyncPane>(std::move(handle),
                                            std::move(entries));
}

}  // namespace phi_client::data_core
