// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/cleanup_work.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::sync {

CleanupWork::CleanupWork(std::string store,
                         Submit submit,
                         ReadRecord read_record,
                         UpdateRecord update_record,
                         Log log)
    : store_(std::move(store)),
      submit_(std::move(submit)),
      read_record_(std::move(read_record)),
      update_record_(std::move(update_record)),
      log_(std::move(log)) {}

CleanupWork::~CleanupWork() {
  if (destroyed_) {
    *destroyed_ = true;
  }
}

void CleanupWork::SetListener(Listener listener) {
  listener_ = std::move(listener);
}

void CleanupWork::SetRecordListener(std::function<void()> listener) {
  record_listener_ = std::move(listener);
}

namespace {

bool HasWork(host_v1::SyncCleanupMode mode) {
  return mode == host_v1::SyncCleanupMode::kReconfigure ||
         mode == host_v1::SyncCleanupMode::kRemoveThisDevice ||
         mode == host_v1::SyncCleanupMode::kResetAccountSyncData;
}

const char* ModeName(host_v1::SyncCleanupMode mode) {
  switch (mode) {
    case host_v1::SyncCleanupMode::kReconfigure:
      return "reconfigure";
    case host_v1::SyncCleanupMode::kRemoveThisDevice:
      return "remove this device";
    case host_v1::SyncCleanupMode::kResetAccountSyncData:
      return "reset account sync data";
    default:
      return "unspecified";
  }
}

// MACDC DataCoreSyncCleanup.swift:296-313: the store's refusal for now
// apart from every other end without an answer.
CleanupOutcome::End EndOf(const host_v1::Completed& completed) {
  if (completed.result.index() == host_v1::Completed::kSyncCleanup) {
    return CleanupOutcome::End::kAnswered;
  }
  if (const auto* failed =
          std::get_if<host_v1::Completed::kFailed>(&completed.result)) {
    if (failed->code == host_v1::StoreErrorCode::kCleanupPending) {
      return CleanupOutcome::End::kBlocked;
    }
  }
  return CleanupOutcome::End::kUnavailable;
}

const char* EndName(CleanupOutcome::End end) {
  switch (end) {
    case CleanupOutcome::End::kAnswered:
      return "answered";
    case CleanupOutcome::End::kBlocked:
      return "blocked";
    case CleanupOutcome::End::kUnavailable:
      return "unavailable";
  }
  return "unavailable";
}

}  // namespace

void CleanupWork::Run(host_v1::SyncCleanupMode mode) {
  if (ended_) {
    return;
  }
  const Work work{mode, /*tell=*/true};
  if (!HasWork(mode)) {
    // MACDC AccountDataCore.swift:375.
    Tell(work, {mode, CleanupOutcome::End::kUnavailable, {}});
  } else {
    Want(work);
  }
  Deliver();
}

void CleanupWork::OnMountReady() {
  if (ended_) {
    return;
  }
  resume_at_ = AskRead();
}

void CleanupWork::OnSyncStatus(const host_v1::SyncStatusChanged& status) {
  if (ended_ || status.status != host_v1::SyncStatus::kReady) {
    return;
  }
  // The record is read now, not taken from the last read: the barrier was
  // written on the sync sequence (MACDC :229 reads the file at READY).
  release_at_ = AskRead();
}

void CleanupWork::RecordChanged() {
  if (ended_) {
    return;
  }
  AskRead();
}

void CleanupWork::OnRecordRead(std::optional<CleanupRecord> record) {
  if (ended_) {
    return;
  }
  const std::optional<host_v1::SyncCleanupMode> pending_before = pending_mode();
  record_ = std::move(record);
  ++reads_answered_;
  if (pending_mode() != pending_before) {
    pending_changed_ = true;
  }
  // Each purpose belongs to the read asked for it; an earlier read that
  // answers first does not stand for it.
  const bool resume = resume_at_ != 0 && reads_answered_ >= resume_at_;
  const bool release = release_at_ != 0 && reads_answered_ >= release_at_;
  if (resume) {
    resume_at_ = 0;
  }
  if (release) {
    release_at_ = 0;
  }
  if (release && barrier_held()) {
    // MACDC AccountDataCore.swift:229-232; a record that could not be read
    // is asked too, as Mac does (its update then fails).
    log_("cleanup barrier released at ready");
    Update([](CleanupRecord& kept) {
      kept.barrier.reset();
      kept.receipts.clear();
    });
  }
  if (resume && *record_ && (*record_)->pending_mode) {
    // MACDC AccountDataCore.swift:435-439: a mode without a work is not
    // sent (runCleanupResult :375 ends it unavailable).
    const auto mode =
        static_cast<host_v1::SyncCleanupMode>(*(*record_)->pending_mode);
    if (HasWork(mode)) {
      log_(std::string("cleanup ") + ModeName(mode) + " resumes at the mount");
      Want({mode, /*tell=*/false});
    }
  }
  Deliver();
}

bool CleanupWork::OnCompleted(const host_v1::Completed& completed) {
  // Any answer may have freed a place in the core's mailbox.
  if (!ended_) {
    Flush();
  }
  const auto found = in_flight_.find(completed.ticket);
  if (found == in_flight_.end()) {
    Deliver();
    return false;
  }
  const Work work = found->second;
  in_flight_.erase(found);
  if (ended_) {
    return true;
  }
  CleanupOutcome outcome{work.mode, EndOf(completed), {}};
  if (outcome.end == CleanupOutcome::End::kAnswered) {
    outcome.answer =
        std::get<host_v1::Completed::kSyncCleanup>(completed.result);
    KeepPending(outcome.answer);
  }
  // MACDC AccountDataCore.swift:376-380: without an answer the record
  // stays as it is.
  log_(std::string("cleanup ") + ModeName(work.mode) + ": " +
       EndName(outcome.end));
  Tell(work, outcome);
  Deliver();
  return true;
}

void CleanupWork::OnEnded() {
  ended_ = true;
  pending_changed_ = false;
  owed_.clear();
  resume_at_ = 0;
  release_at_ = 0;
}

std::optional<host_v1::SyncCleanupMode> CleanupWork::pending_mode() const {
  // MACDC DataCoreSyncPaneView.swift:349 (`try? read()?.pending`), :289-290
  // (a number that names no work offers nothing).
  if (!record_ || !*record_ || !(*record_)->pending_mode) {
    return std::nullopt;
  }
  const auto mode =
      static_cast<host_v1::SyncCleanupMode>(*(*record_)->pending_mode);
  if (!HasWork(mode)) {
    return std::nullopt;
  }
  return mode;
}

bool CleanupWork::barrier_held() const {
  // MACDC DataCoreSyncCleanup.swift:87-93; not read yet counts as not
  // readable.
  if (!record_ || !*record_) {
    return true;
  }
  return (*record_)->barrier.has_value();
}

void CleanupWork::Want(Work work) {
  bool owed = false;
  for (Work& waiting : owed_) {
    if (waiting.mode == work.mode) {
      waiting.tell = waiting.tell || work.tell;
      owed = true;
    }
  }
  if (!owed) {
    owed_.push_back(work);
  }
  Flush();
}

void CleanupWork::Flush() {
  while (!owed_.empty()) {
    const Work work = owed_.front();
    if (!SubmitWork(work)) {
      return;
    }
    owed_.erase(owed_.begin());
  }
}

bool CleanupWork::SubmitWork(const Work& work) {
  host_v1::Submission submission;
  switch (work.mode) {
    case host_v1::SyncCleanupMode::kRemoveThisDevice:
      submission.work.emplace<host_v1::Submission::kRemoveThisDevice>().store =
          store_;
      break;
    case host_v1::SyncCleanupMode::kResetAccountSyncData:
      submission.work.emplace<host_v1::Submission::kResetAccountSyncData>()
          .store = store_;
      break;
    case host_v1::SyncCleanupMode::kReconfigure:
      submission.work.emplace<host_v1::Submission::kReconfigureSync>().store =
          store_;
      break;
    default:
      // Not reached: Run and the resume send only modes with a work.
      Tell(work, {work.mode, CleanupOutcome::End::kUnavailable, {}});
      return true;
  }
  const Submitted submitted = submit_(submission);
  switch (submitted.status) {
    case SubmitStatus::kAccepted:
      in_flight_[submitted.ticket] = work;
      return true;
    case SubmitStatus::kBusy:
      log_(std::string("cleanup ") + ModeName(work.mode) +
           " waits: the core is busy");
      return false;
    case SubmitStatus::kRefused:
      break;
  }
  // Not sent again (MACDC AccountDataCore.swift:368: no session, no work).
  log_(std::string("cleanup ") + ModeName(work.mode) + " was refused");
  Tell(work, {work.mode, CleanupOutcome::End::kUnavailable, {}});
  return true;
}

void CleanupWork::KeepPending(const host_v1::SyncCleanup& answer) {
  switch (answer.outcome) {
    case host_v1::SyncCleanupOutcome::kPending:
    case host_v1::SyncCleanupOutcome::kOtherPending: {
      const auto mode = static_cast<int32_t>(answer.mode);
      Update([mode](CleanupRecord& kept) { kept.pending_mode = mode; });
      return;
    }
    case host_v1::SyncCleanupOutcome::kBusy:
      // The earlier pending mode stays: nothing to write.
      return;
    default:
      Update([](CleanupRecord& kept) { kept.pending_mode.reset(); });
      return;
  }
}

uint64_t CleanupWork::AskRead() {
  read_record_();
  return ++reads_asked_;
}

void CleanupWork::Update(RecordChange change) {
  update_record_(std::move(change));
  AskRead();
}

void CleanupWork::Tell(const Work& work, const CleanupOutcome& outcome) {
  if (work.tell) {
    to_tell_.push_back(outcome);
  }
}

void CleanupWork::Deliver() {
  if (delivering_) {
    return;  // Told after the call in progress returns.
  }
  delivering_ = true;
  bool destroyed = false;
  destroyed_ = &destroyed;
  while (!to_tell_.empty() || pending_changed_) {
    if (to_tell_.empty()) {
      pending_changed_ = false;
      // A copy: the call may destroy the model.
      const std::function<void()> listener = record_listener_;
      if (listener) {
        listener();
        if (destroyed) {
          return;
        }
      }
      continue;
    }
    const CleanupOutcome outcome = to_tell_.front();
    to_tell_.erase(to_tell_.begin());
    if (listener_) {
      // A copy: the call may destroy the model, and |listener_| with it.
      const Listener listener = listener_;
      listener(outcome);
      if (destroyed) {
        return;
      }
    }
  }
  destroyed_ = nullptr;
  delivering_ = false;
}

}  // namespace phi_datacore::sync
