// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync state model of datacore/ over a scripted submit
// function. The contract is the data core's phi_host.proto (DC = the
// lock's source, include/phi_host.proto: UnlockSync 863-877, RequestSync
// 819-840, SyncReport 1828-1874, SyncStatus 1899-1925, SyncUnlock
// 5108-5119) and Mac's data-core branch (MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715): Sources/DataCore/
// AccountDataCore.swift, DataCoreSyncStatus.swift, DataCoreSyncReport.swift
// and Sources/UserInterface/Preferences/Devices/DataCoreSyncPaneView.swift.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/sync_state.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

constexpr char kStore[] = "store-1";

using Status = SyncStateModel::SubmitStatus;

// What the model submitted, in a form a test compares.
struct Sent {
  enum class Kind { kUnlock, kRequest, kOther };
  Kind kind = Kind::kOther;
  std::string store;
  host_v1::SyncDemand demand = host_v1::SyncDemand::kUnspecified;

  bool operator==(const Sent&) const = default;
};

void PrintTo(const Sent& sent, std::ostream* out) {
  *out << (sent.kind == Sent::Kind::kUnlock    ? "unlock_sync"
           : sent.kind == Sent::Kind::kRequest ? "request_sync"
                                               : "other")
       << "(" << sent.store << ", demand " << static_cast<uint32_t>(sent.demand)
       << ")";
}

Sent Unlock() {
  return {Sent::Kind::kUnlock, kStore, host_v1::SyncDemand::kUnspecified};
}

Sent Request(host_v1::SyncDemand demand) {
  return {Sent::Kind::kRequest, kStore, demand};
}

// Records each submission the core accepted, and answers each from a queue
// of statuses (accepted when the queue is empty, or |always| when set).
struct ScriptedCore {
  std::vector<Sent> accepted;
  std::vector<uint64_t> tickets;
  int attempts = 0;
  std::deque<Status> answers;
  std::optional<Status> always;
  uint64_t next_ticket = 100;
  std::vector<std::string> log;

  SyncStateModel::Submitted Submit(const host_v1::Submission& submission) {
    ++attempts;
    Status status = Status::kAccepted;
    if (always) {
      status = *always;
    } else if (!answers.empty()) {
      status = answers.front();
      answers.pop_front();
    }
    if (status != Status::kAccepted) {
      return {status, 0};
    }
    Sent sent;
    if (const auto* unlock =
            std::get_if<host_v1::Submission::kUnlockSync>(&submission.work)) {
      sent = {Sent::Kind::kUnlock, unlock->store,
              host_v1::SyncDemand::kUnspecified};
    } else if (const auto* request =
                   std::get_if<host_v1::Submission::kRequestSync>(
                       &submission.work)) {
      sent = {Sent::Kind::kRequest, request->store, request->demand};
    }
    accepted.push_back(sent);
    tickets.push_back(next_ticket);
    return {Status::kAccepted, next_ticket++};
  }
};

std::unique_ptr<SyncStateModel> MakeModel(ScriptedCore& core) {
  return std::make_unique<SyncStateModel>(
      kStore,
      [&core](const host_v1::Submission& submission) {
        return core.Submit(submission);
      },
      [&core](const std::string& line) { core.log.push_back(line); });
}

// --- The unlock at mount (MACDC AccountDataCore.swift:760-775) ---

TEST(DatacoreSyncStateTest, AMountAsksForTheUnlock) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnMountReady();
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
  EXPECT_EQ(SyncState::kNotStarted, model->view().state);
  EXPECT_FALSE(model->view().report.has_value());
}

host_v1::Completed UnlockAnswer(uint64_t ticket,
                                host_v1::SyncUnlockStart start) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kSyncUnlock>().start = start;
  return completed;
}

TEST(DatacoreSyncStateTest, NotEnrolledIsOnlyTakenAsTheUnlocksAnswer) {
  // DC proto:5112-5119: a store that is not paired answers NOT_ENROLLED
  // and no unlock runs; MACDC AccountDataCore.swift:298-300 only logs it.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnMountReady();
  const SyncView before = model->view();
  EXPECT_TRUE(model->OnCompleted(UnlockAnswer(
      core.tickets.at(0), host_v1::SyncUnlockStart::kNotEnrolled)));
  EXPECT_EQ(before, model->view());
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
  // Another ticket is not the model's.
  EXPECT_FALSE(model->OnCompleted(
      UnlockAnswer(999, host_v1::SyncUnlockStart::kStarted)));
}

host_v1::SyncStatusChanged StatusOf(host_v1::SyncStatus status) {
  host_v1::SyncStatusChanged changed;
  changed.status = status;
  return changed;
}

// --- The statuses (MACDC DataCoreSyncStatus.swift:28-40; Sync Now
// DataCoreSyncPaneView.swift:427; the setup row :450-451; approvals
// :173, :190) ---

TEST(DatacoreSyncStateTest, EachStatusIsItsStateWithWhatThePageOffers) {
  struct Row {
    host_v1::SyncStatus status;
    SyncState state;
    bool sync_now;
    bool setup;
    bool approvals;
  };
  using S = host_v1::SyncStatus;
  const Row rows[] = {
      {S::kUnspecified, SyncState::kNotStarted, false, true, false},
      {S::kUnlocking, SyncState::kUnlocking, false, false, false},
      {S::kResolving, SyncState::kResolving, false, false, false},
      {S::kReady, SyncState::kReady, true, false, true},
      {S::kWaiting, SyncState::kWaiting, false, false, false},
      {S::kNeedsJoin, SyncState::kNeedsJoin, false, true, false},
      {S::kNotSignedIn, SyncState::kNotSignedIn, false, false, false},
      {S::kDeviceKeyMissing, SyncState::kDeviceKeyMissing, false, false, false},
      {S::kStopped, SyncState::kStopped, false, false, false},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.status));
    ScriptedCore core;
    auto model = MakeModel(core);
    // From another state first, so that each row is a change.
    model->OnSyncStatus(
        StatusOf(row.status == S::kWaiting ? S::kReady : S::kWaiting));
    model->OnSyncStatus(StatusOf(row.status));
    EXPECT_EQ(row.state, model->view().state);
    EXPECT_EQ(row.sync_now, model->view().sync_now_offered);
    EXPECT_EQ(row.setup, model->view().setup_offered);
    EXPECT_EQ(row.approvals, model->view().approvals_possible);
    EXPECT_TRUE(core.accepted.empty());
  }
}

// --- The report (MACDC DataCoreSyncReport.swift:25-82; shown only
// with a state, DataCoreSyncPaneView.swift:315-320) ---

host_v1::SyncReport ReportOf(host_v1::SyncProblem problem,
                             bool round_running,
                             std::optional<int64_t> last_success_ms,
                             uint32_t failed_rounds = 0,
                             bool setup_required = false) {
  host_v1::SyncReport report;
  report.problem = problem;
  report.round_running = round_running;
  report.last_success_ms = last_success_ms;
  report.failed_rounds = failed_rounds;
  report.setup_required = setup_required;
  return report;
}

std::unique_ptr<SyncStateModel> ReadyModel(ScriptedCore& core) {
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  return model;
}

TEST(DatacoreSyncStateTest, WithoutAProblemTheReportSaysSyncingOrUpToDate) {
  // DataCoreSyncReport.swift:34-41: a running round is "Syncing", else a
  // last success is "Up to date", else no status line.
  struct Row {
    bool round_running;
    std::optional<int64_t> last_success_ms;
    ReportStatus status;
  };
  const Row rows[] = {
      {false, std::nullopt, ReportStatus::kNone},
      {false, 1700000000000, ReportStatus::kUpToDate},
      {true, std::nullopt, ReportStatus::kSyncing},
      {true, 1700000000000, ReportStatus::kSyncing},
  };
  for (const host_v1::SyncProblem none :
       {host_v1::SyncProblem::kNone, host_v1::SyncProblem::kUnspecified}) {
    for (const Row& row : rows) {
      SCOPED_TRACE(testing::Message()
                   << static_cast<int>(none) << " " << row.round_running);
      ScriptedCore core;
      auto model = ReadyModel(core);
      model->OnSyncReport(
          ReportOf(none, row.round_running, row.last_success_ms, 3));
      ASSERT_TRUE(model->view().report.has_value());
      const ReportView report = model->view().report.value_or(ReportView());
      EXPECT_EQ(ReportProblem::kNone, report.problem);
      EXPECT_EQ(row.status, report.status);
      EXPECT_EQ(row.last_success_ms, report.last_success_ms);
      EXPECT_EQ(0u, report.failed_rounds);
      EXPECT_FALSE(report.setup_required);
    }
  }
}

TEST(DatacoreSyncStateTest, AProblemHidesTheStatusAndOnlyUnnamedKeepsACount) {
  // DataCoreSyncReport.swift:33-35 (no status while a problem stands),
  // :47-82 (the problems; only UNNAMED_FAILURE names failed_rounds).
  using P = host_v1::SyncProblem;
  struct Row {
    P problem;
    ReportProblem expected;
    uint32_t failed_rounds;
  };
  const Row rows[] = {
      {P::kOffline, ReportProblem::kOffline, 0},
      {P::kServiceError, ReportProblem::kServiceError, 0},
      {P::kNotSignedIn, ReportProblem::kNotSignedIn, 0},
      {P::kDeviceRemoved, ReportProblem::kDeviceRemoved, 0},
      {P::kDeviceKeyMissing, ReportProblem::kDeviceKeyMissing, 0},
      {P::kResetRequired, ReportProblem::kResetRequired, 0},
      {P::kLocalStateMissing, ReportProblem::kLocalStateMissing, 0},
      {P::kUnnamedFailure, ReportProblem::kUnnamedFailure, 4},
  };
  for (const Row& row : rows) {
    for (const bool running : {false, true}) {
      for (const std::optional<int64_t> last :
           {std::optional<int64_t>(), std::optional<int64_t>(42)}) {
        SCOPED_TRACE(testing::Message() << static_cast<int>(row.problem) << " "
                                        << running << " " << last.has_value());
        ScriptedCore core;
        auto model = ReadyModel(core);
        model->OnSyncReport(ReportOf(row.problem, running, last, 4));
        ASSERT_TRUE(model->view().report.has_value());
        const ReportView report = model->view().report.value_or(ReportView());
        EXPECT_EQ(row.expected, report.problem);
        EXPECT_EQ(ReportStatus::kNone, report.status);
        EXPECT_EQ(row.failed_rounds, report.failed_rounds);
        EXPECT_EQ(last, report.last_success_ms);
      }
    }
  }
}

TEST(DatacoreSyncStateTest, AReportThatAsksForSetupOffersIt) {
  // DataCoreSyncPaneView.swift:450-451: report?.setupRequired.
  ScriptedCore core;
  auto model = ReadyModel(core);
  ASSERT_FALSE(model->view().setup_offered);
  model->OnSyncReport(ReportOf(host_v1::SyncProblem::kResetRequired, false,
                               std::nullopt, 0, true));
  EXPECT_TRUE(model->view().setup_offered);
  ASSERT_TRUE(model->view().report.has_value());
  EXPECT_TRUE(model->view().report.value_or(ReportView()).setup_required);
}

TEST(DatacoreSyncStateTest, AReportIsShownOnlyOnceTheUnlockReportedAState) {
  // DataCoreSyncPaneView.swift:316: no report lines while notStarted; the
  // report is kept and shown when a state comes.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncReport(ReportOf(host_v1::SyncProblem::kNone, false, int64_t{7}));
  EXPECT_FALSE(model->view().report.has_value());
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kWaiting));
  ASSERT_TRUE(model->view().report.has_value());
  EXPECT_EQ(ReportStatus::kUpToDate,
            model->view().report.value_or(ReportView()).status);
}

// --- The rounds the host asks for ---

TEST(DatacoreSyncStateTest, SyncNowAsksForAUserRoundOnlyWhileReady) {
  // MACDC DataCoreSyncPaneView.swift:256 requestSync(.user); the button
  // exists only while ready (:427-432).
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kWaiting));
  model->SyncNow();
  EXPECT_TRUE(core.accepted.empty());
  EXPECT_EQ(0, core.attempts);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  model->SyncNow();
  EXPECT_EQ(std::vector<Sent>{Request(host_v1::SyncDemand::kUser)},
            core.accepted);
}

TEST(DatacoreSyncStateTest, TheForegroundAsksForAForegroundRoundInAnyState) {
  // MACDC AccountDataCore.swift:235-247: activation and wake ask
  // requestSync(.foreground) whatever the state; DC proto:836-839.
  using S = host_v1::SyncStatus;
  for (const S status : {S::kUnspecified, S::kUnlocking, S::kReady, S::kWaiting,
                         S::kNotSignedIn, S::kNeedsJoin}) {
    SCOPED_TRACE(static_cast<int>(status));
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncStatus(StatusOf(status));
    model->OnForeground();
    EXPECT_EQ(std::vector<Sent>{Request(host_v1::SyncDemand::kForeground)},
              core.accepted);
  }
}

// --- The core's mailbox. Choice: a BUSY submission is owed until the next
// Completed, as the read model does (datacore/model/read_model.h:28-41);
// MACDC awaits each call instead. ---

TEST(DatacoreSyncStateTest, ABusyUnlockIsSentOnceAtTheNextCompleted) {
  ScriptedCore core;
  auto model = MakeModel(core);
  core.always = Status::kBusy;
  model->OnMountReady();
  model->OnSetupPaired();
  EXPECT_TRUE(core.accepted.empty());
  EXPECT_EQ(1, core.attempts);
  core.always.reset();
  // Any Completed may free the mailbox, the host's own too.
  EXPECT_FALSE(model->OnCompleted(
      UnlockAnswer(999, host_v1::SyncUnlockStart::kStarted)));
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
  EXPECT_FALSE(model->OnCompleted(
      UnlockAnswer(998, host_v1::SyncUnlockStart::kStarted)));
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
}

TEST(DatacoreSyncStateTest, ABusyRoundWaitsAndIsSentAfterTheUnlock) {
  ScriptedCore core;
  auto model = MakeModel(core);
  core.always = Status::kBusy;
  model->OnMountReady();
  model->OnForeground();
  model->OnForeground();
  EXPECT_TRUE(core.accepted.empty());
  // Nothing is tried again before a Completed frees the mailbox.
  EXPECT_EQ(1, core.attempts);
  core.always.reset();
  model->OnCompleted(UnlockAnswer(999, host_v1::SyncUnlockStart::kStarted));
  EXPECT_EQ(
      (std::vector<Sent>{Unlock(), Request(host_v1::SyncDemand::kForeground)}),
      core.accepted);
}

TEST(DatacoreSyncStateTest, ARefusedUnlockIsDroppedWithOneLogLine) {
  ScriptedCore core;
  auto model = MakeModel(core);
  core.always = Status::kRefused;
  model->OnMountReady();
  EXPECT_EQ(1, core.attempts);
  EXPECT_EQ(1u, core.log.size());
  core.always.reset();
  model->OnCompleted(UnlockAnswer(999, host_v1::SyncUnlockStart::kStarted));
  EXPECT_EQ(1, core.attempts);
  EXPECT_TRUE(core.accepted.empty());
  EXPECT_EQ(1u, core.log.size());
}

// --- The unlock after a refused token. Linux-differs: one unlock after a
// new token (MACDC has no such call, PhiChromiumCoordinator.swift:
// 1896-1902); Choice: the bound of one per refusal. The sign-in rule is
// the data core author's. ---

TEST(DatacoreSyncStateTest, ANewTokenAfterARefusalUnlocksOnce) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  model->OnTokenRenewed();
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
}

TEST(DatacoreSyncStateTest, ASecondRefusalWaitsForASignIn) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kUnlocking));
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
  model->OnSignInCompleted();
  EXPECT_EQ((std::vector<Sent>{Unlock(), Unlock()}), core.accepted);
  // The sign-in lifts the bound: the next refusal gets one more.
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  EXPECT_EQ((std::vector<Sent>{Unlock(), Unlock(), Unlock()}), core.accepted);
}

TEST(DatacoreSyncStateTest, ReadyBetweenTwoRefusalsDoesNotLiftTheBound) {
  // Choice: only a sign-in, a mount or a setup lift the
  // bound; a round refused after READY must not start a loop of new tokens.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
  model->OnMountReady();
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnSetupPaired();
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kNotSignedIn));
  model->OnTokenRenewed();
  EXPECT_EQ(
      (std::vector<Sent>{Unlock(), Unlock(), Unlock(), Unlock(), Unlock()}),
      core.accepted);
}

TEST(DatacoreSyncStateTest, ANewTokenWithoutARefusalAsksNothing) {
  using S = host_v1::SyncStatus;
  for (const S status :
       {S::kUnspecified, S::kUnlocking, S::kReady, S::kWaiting}) {
    SCOPED_TRACE(static_cast<int>(status));
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncStatus(StatusOf(status));
    model->OnTokenRenewed();
    EXPECT_EQ(0, core.attempts);
  }
}

TEST(DatacoreSyncStateTest, ASignInAlwaysUnlocks) {
  // The data core author's rule: UnlockSync after every finished sign-in,
  // whatever the state.
  ScriptedCore core;
  auto model = ReadyModel(core);
  model->OnSignInCompleted();
  EXPECT_EQ(std::vector<Sent>{Unlock()}, core.accepted);
}

// --- The end of the mount (MACDC DataCoreSyncStatus.swift:160-168,
// DataCoreSyncReport.swift:102-110; late events after Closed are
// ignored) ---

TEST(DatacoreSyncStateTest, TheEndForgetsTheViewAndIgnoresWhatComesLater) {
  ScriptedCore core;
  auto model = ReadyModel(core);
  model->OnMountReady();
  model->OnSyncReport(ReportOf(host_v1::SyncProblem::kNone, false, int64_t{7}));
  core.always = Status::kBusy;
  model->OnForeground();  // Owed.
  core.always.reset();
  model->OnEnded();
  EXPECT_EQ(SyncView(), model->view());
  EXPECT_EQ(SyncState::kNotStarted, model->view().state);
  EXPECT_FALSE(model->view().report.has_value());
  const int attempts = core.attempts;
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  model->OnSyncReport(ReportOf(host_v1::SyncProblem::kNone, false, int64_t{8}));
  model->OnMountReady();
  model->OnSetupPaired();
  model->OnSignInCompleted();
  model->OnForeground();
  model->SyncNow();
  model->SetKeyStoreLocked(true);
  model->OnCompleted(UnlockAnswer(999, host_v1::SyncUnlockStart::kStarted));
  EXPECT_EQ(SyncView(), model->view());
  EXPECT_EQ(attempts, core.attempts);
  // The answer of an earlier unlock is still the model's, and ignored.
  const size_t lines = core.log.size();
  EXPECT_TRUE(model->OnCompleted(
      UnlockAnswer(core.tickets.at(0), host_v1::SyncUnlockStart::kStarted)));
  EXPECT_EQ(lines, core.log.size());
}

// --- The locked key store. Choice (Mac has none): a field the platform
// sets. ---

TEST(DatacoreSyncStateTest, ALockedKeyStoreIsShownAndAsksNothing) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kUnlocking));
  model->SetKeyStoreLocked(true);
  EXPECT_TRUE(model->view().key_store_locked);
  EXPECT_EQ(SyncState::kUnlocking, model->view().state);
  EXPECT_EQ(0, core.attempts);
  model->SetKeyStoreLocked(false);
  EXPECT_FALSE(model->view().key_store_locked);
}

// --- The listener. Choice: the read
// model's contract, datacore/model/read_model.h:81-86; MACDC's feeds tell
// each observer per change, DataCoreSyncStatus.swift:185-193. ---

TEST(DatacoreSyncStateTest, TheListenerIsToldOncePerChangeOfTheView) {
  ScriptedCore core;
  auto model = MakeModel(core);
  int told = 0;
  model->SetListener([&] { ++told; });
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  EXPECT_EQ(1, told);
  // Submissions do not change the view.
  model->SyncNow();
  model->OnForeground();
  EXPECT_EQ(1, told);
  model->OnSyncReport(ReportOf(host_v1::SyncProblem::kNone, true, {}));
  EXPECT_EQ(2, told);
  model->OnEnded();
  EXPECT_EQ(3, told);
}

TEST(DatacoreSyncStateTest, AChangeFromTheListenerIsToldAfterItReturns) {
  ScriptedCore core;
  auto model = MakeModel(core);
  int depth = 0;
  int deepest = 0;
  std::vector<bool> locked_seen;
  model->SetListener([&] {
    ++depth;
    deepest = std::max(deepest, depth);
    locked_seen.push_back(model->view().key_store_locked);
    if (locked_seen.size() == 1) {
      model->SetKeyStoreLocked(true);
    }
    --depth;
  });
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kUnlocking));
  EXPECT_EQ(1, deepest);
  EXPECT_EQ((std::vector<bool>{false, true}), locked_seen);
}

TEST(DatacoreSyncStateTest, AListenerMayDestroyTheModel) {
  // Run under ASan by build-client.py --sanitize.
  ScriptedCore core;
  auto model = MakeModel(core);
  int told = 0;
  model->SetListener([&] {
    ++told;
    model.reset();
  });
  model->OnSyncStatus(StatusOf(host_v1::SyncStatus::kReady));
  EXPECT_EQ(nullptr, model);
  EXPECT_EQ(1, told);
}

}  // namespace
}  // namespace phi_datacore::sync
