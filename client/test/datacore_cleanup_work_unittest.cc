// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The cleanup works of datacore/sync over a scripted submit
// function and a scripted record. The contract is the data core's
// phi_host.proto (DC = the lock's source, include/phi_host.proto:
// RemoveThisDevice 170-182, ResetAccountSyncData 184-195, ReconfigureSync
// 197-204, SyncCleanup 3467-3518, STORE_ERROR_CODE_CLEANUP_PENDING 5473)
// and Mac's data-core branch (MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715): Sources/DataCore/
// AccountDataCore.swift and DataCoreSyncCleanup.swift.

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/ports.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

constexpr char kStore[] = "store-1";

using Mode = host_v1::SyncCleanupMode;
using Outcome = host_v1::SyncCleanupOutcome;
using End = CleanupOutcome::End;
using Status = CleanupWork::SubmitStatus;

// What the model submitted, in a form a test compares.
struct Sent {
  enum class Kind { kRemove, kReset, kReconfigure, kOther };
  Kind kind = Kind::kOther;
  std::string store;

  bool operator==(const Sent&) const = default;
};

void PrintTo(const Sent& sent, std::ostream* out) {
  *out << (sent.kind == Sent::Kind::kRemove        ? "remove_this_device"
           : sent.kind == Sent::Kind::kReset       ? "reset_account_sync_data"
           : sent.kind == Sent::Kind::kReconfigure ? "reconfigure_sync"
                                                   : "other")
       << "(" << sent.store << ")";
}

Sent SentOf(Sent::Kind kind) {
  return {kind, kStore};
}

// The core (answers each submission from a queue of statuses, accepted when
// it is empty) and the record (counts the reads asked for, applies each
// update to |record| and keeps the count).
struct Host {
  std::vector<Sent> accepted;
  std::vector<uint64_t> tickets;
  int attempts = 0;
  std::deque<Status> answers;
  uint64_t next_ticket = 100;
  std::vector<std::string> log;
  std::vector<CleanupOutcome> told;
  int reads = 0;
  int updates = 0;
  CleanupRecord record;

  CleanupWork::Submitted Submit(const host_v1::Submission& submission) {
    ++attempts;
    Status status = Status::kAccepted;
    if (!answers.empty()) {
      status = answers.front();
      answers.pop_front();
    }
    if (status != Status::kAccepted) {
      return {status, 0};
    }
    Sent sent;
    if (const auto* remove =
            std::get_if<host_v1::Submission::kRemoveThisDevice>(
                &submission.work)) {
      sent = {Sent::Kind::kRemove, remove->store};
    } else if (const auto* reset =
                   std::get_if<host_v1::Submission::kResetAccountSyncData>(
                       &submission.work)) {
      sent = {Sent::Kind::kReset, reset->store};
    } else if (const auto* reconfigure =
                   std::get_if<host_v1::Submission::kReconfigureSync>(
                       &submission.work)) {
      sent = {Sent::Kind::kReconfigure, reconfigure->store};
    }
    accepted.push_back(sent);
    tickets.push_back(next_ticket);
    return {Status::kAccepted, next_ticket++};
  }
};

std::unique_ptr<CleanupWork> MakeWork(Host& host) {
  auto work = std::make_unique<CleanupWork>(
      kStore,
      [&host](const host_v1::Submission& submission) {
        return host.Submit(submission);
      },
      [&host] { ++host.reads; },
      [&host](const CleanupWork::RecordChange& change) {
        ++host.updates;
        change(host.record);
      },
      [&host](const std::string& line) { host.log.push_back(line); });
  work->SetListener(
      [&host](const CleanupOutcome& outcome) { host.told.push_back(outcome); });
  return work;
}

host_v1::Completed Answer(uint64_t ticket, Mode mode, Outcome outcome) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  host_v1::SyncCleanup& answer =
      completed.result.emplace<host_v1::Completed::kSyncCleanup>();
  answer.mode = mode;
  answer.outcome = outcome;
  return completed;
}

host_v1::Completed Failed(uint64_t ticket, host_v1::StoreErrorCode code) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kFailed>().code = code;
  return completed;
}

host_v1::Completed Cancelled(uint64_t ticket) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kCancelled>();
  return completed;
}

host_v1::SyncStatusChanged StatusOf(host_v1::SyncStatus status) {
  host_v1::SyncStatusChanged changed;
  changed.status = status;
  return changed;
}

CleanupRecord WithBarrier() {
  CleanupRecord record;
  record.barrier = CleanupRecord::Barrier{"op-1", 7};
  record.receipts = {"op-1"};
  return record;
}

CleanupRecord WithPending(Mode mode) {
  CleanupRecord record;
  record.pending_mode = static_cast<int32_t>(mode);
  return record;
}

// --- 1. Run sends the work of its mode (MACDC AccountDataCore.swift
// :365-375) ---

TEST(DatacoreCleanupWorkTest, RunSendsTheWorkOfEachMode) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  work->Run(Mode::kResetAccountSyncData);
  work->Run(Mode::kReconfigure);
  EXPECT_EQ((std::vector<Sent>{SentOf(Sent::Kind::kRemove),
                               SentOf(Sent::Kind::kReset),
                               SentOf(Sent::Kind::kReconfigure)}),
            host.accepted);
  EXPECT_TRUE(host.told.empty());
  EXPECT_EQ(0, host.updates);
}

// MACDC AccountDataCore.swift:375: UNSPECIFIED has no work.
TEST(DatacoreCleanupWorkTest, AModeWithoutAWorkIsUnavailableAtOnce) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kUnspecified);
  EXPECT_EQ(0, host.attempts);
  EXPECT_EQ((std::vector<CleanupOutcome>{
                {Mode::kUnspecified, End::kUnavailable, {}}}),
            host.told);
}

// --- 2. The answer's pending mode in the record (MACDC
// AccountDataCore.swift:381-387) ---

TEST(DatacoreCleanupWorkTest, APendingAnswerKeepsItsModeInTheRecord) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  EXPECT_TRUE(work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kPending)));
  EXPECT_EQ(1, host.updates);
  EXPECT_EQ(WithPending(Mode::kRemoveThisDevice), host.record);
  EXPECT_EQ((std::vector<CleanupOutcome>{
                {Mode::kRemoveThisDevice,
                 End::kAnswered,
                 {Mode::kRemoveThisDevice, Outcome::kPending}}}),
            host.told);
}

TEST(DatacoreCleanupWorkTest, OtherPendingKeepsTheModeTheAnswerNames) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kReconfigure);
  ASSERT_EQ(1u, host.tickets.size());
  work->OnCompleted(Answer(host.tickets[0], Mode::kResetAccountSyncData,
                           Outcome::kOtherPending));
  EXPECT_EQ(WithPending(Mode::kResetAccountSyncData), host.record);
}

TEST(DatacoreCleanupWorkTest, BusyLeavesTheEarlierPendingModeAlone) {
  Host host;
  host.record = WithPending(Mode::kReconfigure);
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kBusy));
  EXPECT_EQ(0, host.updates);
  EXPECT_EQ(WithPending(Mode::kReconfigure), host.record);
  ASSERT_EQ(1u, host.told.size());
  EXPECT_EQ(End::kAnswered, host.told[0].end);
}

TEST(DatacoreCleanupWorkTest, AnyOtherAnswerClearsThePendingMode) {
  Host host;
  host.record = WithPending(Mode::kRemoveThisDevice);
  host.record.barrier = CleanupRecord::Barrier{"op-1", 7};
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  work->OnCompleted(Answer(host.tickets[0], Mode::kRemoveThisDevice,
                           Outcome::kDeviceRemoved));
  EXPECT_EQ(1, host.updates);
  CleanupRecord expected;
  expected.barrier = CleanupRecord::Barrier{"op-1", 7};
  EXPECT_EQ(expected, host.record);
}

// The update answers nothing: the record is read again after it, so that
// barrier_held() follows what the work left.
TEST(DatacoreCleanupWorkTest, TheRecordIsReadAgainAfterAnUpdate) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kReconfigure);
  ASSERT_EQ(1u, host.tickets.size());
  work->OnCompleted(
      Answer(host.tickets[0], Mode::kReconfigure, Outcome::kReconfigured));
  EXPECT_EQ(1, host.reads);
}

// --- 3. The pending work again at each mount (MACDC
// AccountDataCore.swift:435-439, :776-777) ---

TEST(DatacoreCleanupWorkTest, AMountSendsThePendingWorkOnce) {
  Host host;
  auto work = MakeWork(host);
  work->OnMountReady();
  EXPECT_EQ(1, host.reads);
  EXPECT_EQ(0, host.attempts);
  work->OnRecordRead(WithPending(Mode::kResetAccountSyncData));
  EXPECT_EQ(std::vector<Sent>{SentOf(Sent::Kind::kReset)}, host.accepted);
  ASSERT_EQ(1u, host.tickets.size());
  // A later read is not a mount.
  work->OnRecordRead(WithPending(Mode::kResetAccountSyncData));
  EXPECT_EQ(1u, host.accepted.size());
  // Its answer reaches the record, not the listener (MACDC :438 drops it).
  work->OnCompleted(Answer(host.tickets[0], Mode::kResetAccountSyncData,
                           Outcome::kAccountSyncDataDeleted));
  EXPECT_EQ(CleanupRecord{}, host.record);
  EXPECT_TRUE(host.told.empty());
}

TEST(DatacoreCleanupWorkTest, AMountWithoutAPendingWorkSendsNothing) {
  Host host;
  auto work = MakeWork(host);
  work->OnMountReady();
  work->OnRecordRead(CleanupRecord{});
  work->OnMountReady();
  work->OnRecordRead(std::nullopt);
  work->OnMountReady();
  work->OnRecordRead(WithPending(Mode::kUnspecified));
  EXPECT_EQ(0, host.attempts);
}

// --- 4. The barrier released at READY (MACDC AccountDataCore.swift
// :225-232) ---

TEST(DatacoreCleanupWorkTest, ReadyReleasesAHeldBarrier) {
  Host host;
  host.record = WithBarrier();
  host.record.pending_mode = static_cast<int32_t>(Mode::kReconfigure);
  auto work = MakeWork(host);
  work->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  EXPECT_EQ(1, host.reads);
  EXPECT_EQ(0, host.updates);
  work->OnRecordRead(host.record);
  EXPECT_EQ(1, host.updates);
  EXPECT_EQ(WithPending(Mode::kReconfigure), host.record);
  // Read again after the update.
  EXPECT_EQ(2, host.reads);
  work->OnRecordRead(host.record);
  EXPECT_FALSE(work->barrier_held());
  EXPECT_EQ(1, host.updates);
}

TEST(DatacoreCleanupWorkTest, ReadyWithoutABarrierWritesNothing) {
  Host host;
  auto work = MakeWork(host);
  work->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  work->OnRecordRead(CleanupRecord{});
  EXPECT_EQ(0, host.updates);
}

TEST(DatacoreCleanupWorkTest, AStatusOtherThanReadyReleasesNothing) {
  Host host;
  auto work = MakeWork(host);
  work->OnSyncStatus(StatusOf(host_v1::SyncStatus::kUnlocking));
  EXPECT_EQ(0, host.reads);
  work->OnRecordRead(WithBarrier());
  EXPECT_EQ(0, host.updates);
}

// --- 5. barrier_held() (MACDC DataCoreSyncCleanup.swift:87-93) ---

TEST(DatacoreCleanupWorkTest, TheBarrierHoldsAsTheRecordSays) {
  Host host;
  auto work = MakeWork(host);
  // Not read yet: held, as an unreadable record.
  EXPECT_TRUE(work->barrier_held());
  work->OnRecordRead(CleanupRecord{});
  EXPECT_FALSE(work->barrier_held());
  work->OnRecordRead(WithBarrier());
  EXPECT_TRUE(work->barrier_held());
  work->OnRecordRead(std::nullopt);
  EXPECT_TRUE(work->barrier_held());
}

TEST(DatacoreCleanupWorkTest, ARecordChangedElsewhereIsReadAgain) {
  Host host;
  auto work = MakeWork(host);
  work->RecordChanged();
  EXPECT_EQ(1, host.reads);
  EXPECT_EQ(0, host.attempts);
  EXPECT_EQ(0, host.updates);
}

// --- 6. A work without an answer (MACDC DataCoreSyncCleanup.swift
// :296-313); the record is not written (MACDC AccountDataCore.swift
// :376-380) ---

TEST(DatacoreCleanupWorkTest, TheStoresCleanupRefusalIsBlocked) {
  Host host;
  host.record = WithPending(Mode::kReconfigure);
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  EXPECT_TRUE(work->OnCompleted(
      Failed(host.tickets[0], host_v1::StoreErrorCode::kCleanupPending)));
  EXPECT_EQ((std::vector<CleanupOutcome>{
                {Mode::kRemoveThisDevice, End::kBlocked, {}}}),
            host.told);
  EXPECT_EQ(0, host.updates);
}

TEST(DatacoreCleanupWorkTest, AnyOtherFailureIsUnavailable) {
  Host host;
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  work->Run(Mode::kReconfigure);
  ASSERT_EQ(2u, host.tickets.size());
  work->OnCompleted(
      Failed(host.tickets[0], host_v1::StoreErrorCode::kStaleSession));
  work->OnCompleted(Cancelled(host.tickets[1]));
  EXPECT_EQ((std::vector<CleanupOutcome>{
                {Mode::kRemoveThisDevice, End::kUnavailable, {}},
                {Mode::kReconfigure, End::kUnavailable, {}}}),
            host.told);
  EXPECT_EQ(0, host.updates);
}

TEST(DatacoreCleanupWorkTest, ARefusedSubmissionIsUnavailable) {
  Host host;
  host.answers = {Status::kRefused};
  auto work = MakeWork(host);
  work->Run(Mode::kReconfigure);
  EXPECT_EQ((std::vector<CleanupOutcome>{
                {Mode::kReconfigure, End::kUnavailable, {}}}),
            host.told);
  // Not owed: the next Completed sends nothing.
  work->OnCompleted(Cancelled(999));
  EXPECT_EQ(1, host.attempts);
}

// --- 7. The core's mailbox is full (BUSY) ---

TEST(DatacoreCleanupWorkTest, AWorkTheMailboxRefusedIsSentAtTheNextAnswer) {
  Host host;
  host.answers = {Status::kBusy};
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  EXPECT_TRUE(host.accepted.empty());
  EXPECT_TRUE(host.told.empty());
  // Another component's answer frees the mailbox: one submission.
  EXPECT_FALSE(work->OnCompleted(Cancelled(999)));
  EXPECT_EQ(std::vector<Sent>{SentOf(Sent::Kind::kRemove)}, host.accepted);
  work->OnCompleted(Cancelled(998));
  ASSERT_EQ(1u, host.tickets.size());
  // It is still the user's work: its outcome is told.
  work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kPending));
  ASSERT_EQ(1u, host.told.size());
  EXPECT_EQ(Mode::kRemoveThisDevice, host.told[0].mode);
}

TEST(DatacoreCleanupWorkTest, AWorkOwedTwiceIsSentOnce) {
  Host host;
  host.answers = {Status::kBusy, Status::kBusy};
  auto work = MakeWork(host);
  work->Run(Mode::kReconfigure);
  work->Run(Mode::kReconfigure);
  work->OnCompleted(Cancelled(999));
  EXPECT_EQ(std::vector<Sent>{SentOf(Sent::Kind::kReconfigure)}, host.accepted);
}

// --- 8. The end of the mount ---

TEST(DatacoreCleanupWorkTest, AfterTheEndEveryInputIsIgnored) {
  Host host;
  host.answers = {Status::kAccepted, Status::kBusy};
  auto work = MakeWork(host);
  work->Run(Mode::kRemoveThisDevice);
  work->Run(Mode::kReconfigure);  // Owed.
  ASSERT_EQ(1u, host.tickets.size());
  work->OnEnded();
  const int attempts = host.attempts;
  work->Run(Mode::kResetAccountSyncData);
  work->OnMountReady();
  work->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kReconfigure));
  work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kPending));
  EXPECT_EQ(attempts, host.attempts);
  EXPECT_EQ(0, host.reads);
  EXPECT_EQ(0, host.updates);
  EXPECT_TRUE(host.told.empty());
}

// The listener may destroy the model (ASan in --check).
TEST(DatacoreCleanupWorkTest, TheListenerMayDestroyTheModel) {
  Host host;
  auto work = MakeWork(host);
  work->SetListener([&work](const CleanupOutcome&) { work.reset(); });
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  EXPECT_TRUE(work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kPending)));
  EXPECT_EQ(nullptr, work);
}

// A listener that runs another work while it is told is told of that one
// after it returns, in order; and it may destroy the model then (ASan in
// --check).
TEST(DatacoreCleanupWorkTest, AListenerThatRunsAWorkIsToldInOrder) {
  Host host;
  auto work = MakeWork(host);
  std::vector<Mode> told;
  work->SetListener([&](const CleanupOutcome& outcome) {
    told.push_back(outcome.mode);
    if (outcome.mode == Mode::kRemoveThisDevice) {
      work->Run(Mode::kUnspecified);
      told.push_back(Mode::kRemoveThisDevice);  // Back from Run.
    } else {
      work.reset();
    }
  });
  work->Run(Mode::kRemoveThisDevice);
  ASSERT_EQ(1u, host.tickets.size());
  EXPECT_TRUE(work->OnCompleted(
      Answer(host.tickets[0], Mode::kRemoveThisDevice, Outcome::kPending)));
  EXPECT_EQ((std::vector<Mode>{Mode::kRemoveThisDevice, Mode::kRemoveThisDevice,
                               Mode::kUnspecified}),
            told);
  EXPECT_EQ(nullptr, work);
}

// Each read answers the request it was asked for, in order: a read asked
// before READY (here the one after RecordChanged) does not stand for the
// read that READY asks (MACDC AccountDataCore.swift:229 reads at READY).
TEST(DatacoreCleanupWorkTest, AnEarlierReadDoesNotStandForTheReadAtReady) {
  Host host;
  auto work = MakeWork(host);
  work->RecordChanged();
  work->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  EXPECT_EQ(2, host.reads);
  work->OnRecordRead(CleanupRecord{});  // The earlier read.
  EXPECT_EQ(0, host.updates);
  host.record = WithBarrier();
  work->OnRecordRead(host.record);  // The read of READY.
  EXPECT_EQ(1, host.updates);
  EXPECT_EQ(CleanupRecord{}, host.record);
}

// The same for the read of a mount.
TEST(DatacoreCleanupWorkTest, AnEarlierReadDoesNotStandForTheReadAtAMount) {
  Host host;
  auto work = MakeWork(host);
  work->RecordChanged();
  work->OnMountReady();
  work->OnRecordRead(CleanupRecord{});                  // The earlier read.
  work->OnRecordRead(WithPending(Mode::kReconfigure));  // The mount's.
  EXPECT_EQ(std::vector<Sent>{SentOf(Sent::Kind::kReconfigure)}, host.accepted);
}

// --- The pending mode as the last read had it (MACDC
// DataCoreSyncPaneView.swift:284, :349: `(try? read())?.pending`) ---

TEST(DatacoreCleanupWorkTest, ThePendingModeFollowsTheLastRead) {
  Host host;
  auto work = MakeWork(host);
  // Not read yet: none.
  EXPECT_EQ(std::nullopt, work->pending_mode());
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kRemoveThisDevice));
  EXPECT_EQ(Mode::kRemoveThisDevice, work->pending_mode());
  // Unreadable: none (Mac's `try?` gives nil).
  work->RecordChanged();
  work->OnRecordRead(std::nullopt);
  EXPECT_EQ(std::nullopt, work->pending_mode());
  // An unknown number: none (Mac `SyncCleanupMode(rawValue:)` fails,
  // PANE:288-290).
  CleanupRecord unknown;
  unknown.pending_mode = 99;
  work->RecordChanged();
  work->OnRecordRead(unknown);
  EXPECT_EQ(std::nullopt, work->pending_mode());
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kResetAccountSyncData));
  EXPECT_EQ(Mode::kResetAccountSyncData, work->pending_mode());
  work->RecordChanged();
  work->OnRecordRead(CleanupRecord{});
  EXPECT_EQ(std::nullopt, work->pending_mode());
}

TEST(DatacoreCleanupWorkTest, ARecordNoticeOnlyWhenThePendingModeChanged) {
  // Choice: the pane's "Try again" follows every read.
  Host host;
  auto work = MakeWork(host);
  int notices = 0;
  work->SetRecordListener([&notices] { ++notices; });
  work->RecordChanged();
  work->OnRecordRead(CleanupRecord{});
  EXPECT_EQ(0, notices);
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kRemoveThisDevice));
  EXPECT_EQ(1, notices);
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kRemoveThisDevice));
  EXPECT_EQ(1, notices);
  work->RecordChanged();
  work->OnRecordRead(WithPending(Mode::kReconfigure));
  EXPECT_EQ(2, notices);
  work->RecordChanged();
  work->OnRecordRead(std::nullopt);
  EXPECT_EQ(3, notices);
  // After the end: nothing.
  work->RecordChanged();
  work->OnEnded();
  work->OnRecordRead(WithPending(Mode::kReconfigure));
  EXPECT_EQ(3, notices);
}

TEST(DatacoreCleanupWorkTest, TheRecordListenerMayDestroyTheModel) {
  Host host;
  auto work = MakeWork(host);
  work->SetRecordListener([&work] { work.reset(); });
  work->OnMountReady();
  work->OnRecordRead(WithPending(Mode::kRemoveThisDevice));
  EXPECT_EQ(nullptr, work);
  // The resent work went out before the notice.
  EXPECT_EQ(std::vector<Sent>{SentOf(Sent::Kind::kRemove)}, host.accepted);
}

}  // namespace
}  // namespace phi_datacore::sync
