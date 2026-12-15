// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/sync_state.h"

#include <string>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"

namespace phi_datacore::sync {

namespace {

const char* AnswerName(const host_v1::Completed& completed) {
  if (const auto* unlock =
          std::get_if<host_v1::Completed::kSyncUnlock>(&completed.result)) {
    switch (unlock->start) {
      case host_v1::SyncUnlockStart::kStarted:
        return "started";
      case host_v1::SyncUnlockStart::kNotEnrolled:
        return "not enrolled";
      default:
        return "unspecified";
    }
  }
  if (const auto* requested =
          std::get_if<host_v1::Completed::kSyncRequested>(&completed.result)) {
    switch (requested->outcome) {
      case host_v1::SyncRequestOutcome::kRequested:
        return "requested";
      case host_v1::SyncRequestOutcome::kNotReady:
        return "not ready";
      default:
        return "unspecified";
    }
  }
  switch (completed.result.index()) {
    case host_v1::Completed::kFailed:
      return "failed";
    case host_v1::Completed::kCancelled:
      return "cancelled";
    case host_v1::Completed::kInterrupted:
      return "interrupted";
    case host_v1::Completed::kRetired:
      return "retired";
    default:
      return "another answer";
  }
}

// MACDC DataCoreSyncStatus.swift:28-40: its eight statuses one to one,
// UNSPECIFIED is kNotStarted. So is DEVICE_KEY_UNAVAILABLE, which the core
// reports only after a device_key_unavailable answer: KeyEffects keeps the
// effect open instead (key_effects.h).
SyncState StateOf(host_v1::SyncStatus status) {
  switch (status) {
    case host_v1::SyncStatus::kUnlocking:
      return SyncState::kUnlocking;
    case host_v1::SyncStatus::kResolving:
      return SyncState::kResolving;
    case host_v1::SyncStatus::kReady:
      return SyncState::kReady;
    case host_v1::SyncStatus::kWaiting:
      return SyncState::kWaiting;
    case host_v1::SyncStatus::kNeedsJoin:
      return SyncState::kNeedsJoin;
    case host_v1::SyncStatus::kNotSignedIn:
      return SyncState::kNotSignedIn;
    case host_v1::SyncStatus::kDeviceKeyMissing:
      return SyncState::kDeviceKeyMissing;
    case host_v1::SyncStatus::kStopped:
      return SyncState::kStopped;
    default:
      return SyncState::kNotStarted;
  }
}

// MACDC DataCoreSyncReport.swift:47-82: NONE and UNSPECIFIED are no
// problem; DEVICE_KEY_UNAVAILABLE does not come (StateOf).
ReportProblem ProblemOf(host_v1::SyncProblem problem) {
  switch (problem) {
    case host_v1::SyncProblem::kOffline:
      return ReportProblem::kOffline;
    case host_v1::SyncProblem::kServiceError:
      return ReportProblem::kServiceError;
    case host_v1::SyncProblem::kNotSignedIn:
      return ReportProblem::kNotSignedIn;
    case host_v1::SyncProblem::kDeviceRemoved:
      return ReportProblem::kDeviceRemoved;
    case host_v1::SyncProblem::kDeviceKeyMissing:
      return ReportProblem::kDeviceKeyMissing;
    case host_v1::SyncProblem::kResetRequired:
      return ReportProblem::kResetRequired;
    case host_v1::SyncProblem::kLocalStateMissing:
      return ReportProblem::kLocalStateMissing;
    case host_v1::SyncProblem::kUnnamedFailure:
      return ReportProblem::kUnnamedFailure;
    default:
      return ReportProblem::kNone;
  }
}

// MACDC DataCoreSyncReport.swift:25-44 without words.
ReportView ReportViewOf(const host_v1::SyncReport& report) {
  ReportView view;
  view.problem = ProblemOf(report.problem);
  if (view.problem == ReportProblem::kNone) {
    if (report.round_running) {
      view.status = ReportStatus::kSyncing;
    } else if (report.last_success_ms) {
      view.status = ReportStatus::kUpToDate;
    }
  }
  if (view.problem == ReportProblem::kUnnamedFailure) {
    view.failed_rounds = report.failed_rounds;
  }
  view.last_success_ms = report.last_success_ms;
  view.setup_required = report.setup_required;
  return view;
}

}  // namespace

SyncStateModel::SyncStateModel(std::string store, Submit submit, Log log)
    : store_(std::move(store)),
      submit_(std::move(submit)),
      log_(std::move(log)) {}

SyncStateModel::~SyncStateModel() {
  if (destroyed_) {
    *destroyed_ = true;
  }
}

// static
const char* SyncStateModel::WorkName(Work work) {
  switch (work) {
    case Work::kUnlock:
      return "unlock";
    case Work::kForeground:
      return "foreground round";
    case Work::kUser:
      return "user round";
  }
  return "";
}

// static
std::string SyncStateModel::Describe(Work work, const char* reason) {
  return std::string(WorkName(work)) + " (" + reason + ")";
}

void SyncStateModel::SetListener(Listener listener) {
  listener_ = std::move(listener);
}

void SyncStateModel::OnMountReady() {
  // MACDC AccountDataCore.swift:775: UnlockSync at every mount, without
  // asking first; a store that is not paired answers NOT_ENROLLED.
  token_unlock_sent_ = false;
  Want(Work::kUnlock, "mount");
}

void SyncStateModel::OnSetupPaired() {
  // MACDC DataCoreSyncPaneView.swift:133-134.
  token_unlock_sent_ = false;
  Want(Work::kUnlock, "setup");
}

void SyncStateModel::OnSignInCompleted() {
  // The data core's author: after a sign-in completes always UnlockSync.
  token_unlock_sent_ = false;
  Want(Work::kUnlock, "sign-in");
}

void SyncStateModel::OnTokenRenewed() {
  // Not on Mac: one unlock per refusal, so that a service that refuses every
  // new token makes no loop.
  if (state_ != SyncState::kNotSignedIn || token_unlock_sent_) {
    return;
  }
  token_unlock_sent_ = true;
  Want(Work::kUnlock, "new token");
}

void SyncStateModel::OnForeground() {
  // MACDC AccountDataCore.swift:235-247.
  Want(Work::kForeground, "foreground");
}

void SyncStateModel::SyncNow() {
  // MACDC DataCoreSyncPaneView.swift:256, offered only while ready
  // (:427-432).
  if (state_ == SyncState::kReady) {
    Want(Work::kUser, "sync now");
  }
}

void SyncStateModel::SetKeyStoreLocked(bool locked) {
  if (ended_) {
    return;
  }
  key_store_locked_ = locked;
  Update();
}

void SyncStateModel::OnSyncStatus(const host_v1::SyncStatusChanged& status) {
  if (ended_) {
    return;  // A late status of the mount that ended.
  }
  state_ = StateOf(status.status);
  Update();
}

void SyncStateModel::OnSyncReport(const host_v1::SyncReport& report) {
  if (ended_) {
    return;
  }
  report_ = report;
  Update();
}

bool SyncStateModel::OnCompleted(const host_v1::Completed& completed) {
  // Any answer may have freed a place in the core's mailbox.
  if (!ended_) {
    Flush();
  }
  const auto found = in_flight_.find(completed.ticket);
  if (found == in_flight_.end()) {
    return false;
  }
  const auto [work, reason] = found->second;
  in_flight_.erase(found);
  if (ended_) {
    return true;
  }
  // The answer only says whether an unlock or the rounds run: the state
  // comes from the SyncStatus events (MACDC AccountDataCore.swift:298-300,
  // :450-452 log it).
  log_(Describe(work, reason) + ": " + AnswerName(completed));
  return true;
}

void SyncStateModel::OnEnded() {
  // MACDC DataCoreSyncStatus.swift:160-168, DataCoreSyncReport.swift:
  // 102-110: the mount takes its state and its report with it.
  ended_ = true;
  owed_.clear();
  state_ = SyncState::kNotStarted;
  report_.reset();
  key_store_locked_ = false;
  Update();
}

void SyncStateModel::Want(Work work, const char* reason) {
  if (ended_) {
    return;
  }
  // While something is owed the core is busy: the wish waits for the next
  // Completed with it (one per kind).
  const bool waiting = !owed_.empty();
  owed_.emplace(work, reason);
  if (!waiting) {
    Flush();
  }
}

void SyncStateModel::Flush() {
  while (!owed_.empty()) {
    const auto [work, reason] = *owed_.begin();
    if (!SubmitWork(work, reason)) {
      return;
    }
    owed_.erase(work);
  }
}

bool SyncStateModel::SubmitWork(Work work, const char* reason) {
  host_v1::Submission submission;
  if (work == Work::kUnlock) {
    submission.work.emplace<host_v1::Submission::kUnlockSync>().store = store_;
  } else {
    host_v1::RequestSync& request =
        submission.work.emplace<host_v1::Submission::kRequestSync>();
    request.store = store_;
    request.demand = work == Work::kUser ? host_v1::SyncDemand::kUser
                                         : host_v1::SyncDemand::kForeground;
  }
  const Submitted submitted = submit_(submission);
  switch (submitted.status) {
    case SubmitStatus::kAccepted:
      in_flight_[submitted.ticket] = {work, reason};
      return true;
    case SubmitStatus::kBusy:
      // Sent at the next Completed; what is owed after it waits too.
      log_(Describe(work, reason) + " waits: the core is busy");
      return false;
    case SubmitStatus::kRefused:
      log_(Describe(work, reason) + " was refused; it is not sent again");
      return true;
  }
  return true;
}

SyncView SyncStateModel::Build() const {
  SyncView view;
  view.state = state_;
  view.key_store_locked = key_store_locked_;
  // MACDC DataCoreSyncPaneView.swift:427: Sync Now only while ready;
  // :173, :190: other devices' requests only while ready.
  view.sync_now_offered = state_ == SyncState::kReady;
  view.approvals_possible = state_ == SyncState::kReady;
  // :450-451 (the cleanup gate is not this model's).
  view.setup_offered = state_ == SyncState::kNotStarted ||
                       state_ == SyncState::kNeedsJoin ||
                       (report_ && report_->setup_required);
  // :315-320: the report is shown once the unlock reported a state.
  if (report_ && state_ != SyncState::kNotStarted) {
    view.report = ReportViewOf(*report_);
  }
  return view;
}

void SyncStateModel::Update() {
  view_ = Build();
  if (delivering_) {
    return;  // Told after the call in progress returns.
  }
  delivering_ = true;
  bool destroyed = false;
  destroyed_ = &destroyed;
  while (!(view_ == told_)) {
    told_ = view_;
    if (listener_) {
      // A copy: the call may destroy the model, and |listener_| with it.
      const Listener listener = listener_;
      listener();
      if (destroyed) {
        return;
      }
    }
  }
  destroyed_ = nullptr;
  delivering_ = false;
}

}  // namespace phi_datacore::sync
