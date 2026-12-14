// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core's side of the Sync pane: the mount's SyncView and the pane's
// PaneView in the words of the settings protocol (protocol/README.md "Settings
// window", member "sync"). The handle's lifecycle through the adapter is tested
// with the sync host's own fakes in data_core_sync_host_unittest.cc.

#include "client/store/data_core/data_core_sync_pane.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/store/sync_pane_source.h"
#include "datacore/codec/host_v1.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/sync_state.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace host_v1 = phi_datacore::host_v1;
namespace dsync = phi_datacore::sync;

// The nine states (datacore SyncState; Mac DataCoreSyncStatus.swift:
// 15-40) to the protocol's words.
TEST(DataCoreSyncPaneTest, EachStateHasItsWord) {
  const std::pair<dsync::SyncState, const char*> cases[] = {
      {dsync::SyncState::kNotStarted, "not_started"},
      {dsync::SyncState::kUnlocking, "unlocking"},
      {dsync::SyncState::kResolving, "resolving"},
      {dsync::SyncState::kReady, "ready"},
      {dsync::SyncState::kWaiting, "waiting"},
      {dsync::SyncState::kNeedsJoin, "needs_join"},
      {dsync::SyncState::kNotSignedIn, "not_signed_in"},
      {dsync::SyncState::kDeviceKeyMissing, "device_key_missing"},
      {dsync::SyncState::kStopped, "stopped"},
  };
  for (const auto& [state, word] : cases) {
    dsync::SyncView view;
    view.state = state;
    EXPECT_EQ(word, MakeSyncPaneSnapshot(view, dsync::PaneView()).state);
  }
}

// The report: every problem and status, with and without the last
// success (Mac DataCoreSyncReport.swift:25-80).
TEST(DataCoreSyncPaneTest, TheReportHasItsWords) {
  const std::pair<dsync::ReportProblem, const char*> problems[] = {
      {dsync::ReportProblem::kNone, "none"},
      {dsync::ReportProblem::kOffline, "offline"},
      {dsync::ReportProblem::kServiceError, "service_error"},
      {dsync::ReportProblem::kNotSignedIn, "not_signed_in"},
      {dsync::ReportProblem::kDeviceRemoved, "device_removed"},
      {dsync::ReportProblem::kDeviceKeyMissing, "device_key_missing"},
      {dsync::ReportProblem::kResetRequired, "reset_required"},
      {dsync::ReportProblem::kLocalStateMissing, "local_state_missing"},
      {dsync::ReportProblem::kUnnamedFailure, "unnamed_failure"},
  };
  for (const auto& [problem, word] : problems) {
    dsync::SyncView view;
    view.state = dsync::SyncState::kWaiting;
    view.report.emplace();
    view.report->problem = problem;
    view.report->failed_rounds = 4;
    const SyncPaneSnapshot snapshot =
        MakeSyncPaneSnapshot(view, dsync::PaneView());
    ASSERT_TRUE(snapshot.report.has_value());
    const SyncPaneReport report = snapshot.report.value_or(SyncPaneReport());
    EXPECT_EQ(word, report.problem);
    EXPECT_EQ(4U, report.failed_rounds);
    EXPECT_FALSE(report.last_success_ms.has_value());
  }
  const std::pair<dsync::ReportStatus, const char*> statuses[] = {
      {dsync::ReportStatus::kNone, "none"},
      {dsync::ReportStatus::kSyncing, "syncing"},
      {dsync::ReportStatus::kUpToDate, "up_to_date"},
  };
  for (const auto& [status, word] : statuses) {
    dsync::SyncView view;
    view.state = dsync::SyncState::kReady;
    view.report.emplace();
    view.report->status = status;
    view.report->last_success_ms = int64_t{1765500000123};
    const SyncPaneSnapshot snapshot =
        MakeSyncPaneSnapshot(view, dsync::PaneView());
    ASSERT_TRUE(snapshot.report.has_value());
    const SyncPaneReport report = snapshot.report.value_or(SyncPaneReport());
    EXPECT_EQ(word, report.status);
    EXPECT_EQ(std::optional<int64_t>(1765500000123), report.last_success_ms);
  }
  EXPECT_FALSE(MakeSyncPaneSnapshot(dsync::SyncView(), dsync::PaneView())
                   .report.has_value());
}

// The flags of the SyncView pass as they are.
TEST(DataCoreSyncPaneTest, TheFlagsPass) {
  dsync::SyncView view;
  view.state = dsync::SyncState::kReady;
  view.sync_now_offered = true;
  view.setup_offered = false;
  view.key_store_locked = true;
  SyncPaneSnapshot snapshot = MakeSyncPaneSnapshot(view, dsync::PaneView());
  EXPECT_TRUE(snapshot.sync_now);
  EXPECT_FALSE(snapshot.setup_offered);
  EXPECT_TRUE(snapshot.key_store_locked);
  snapshot = MakeSyncPaneSnapshot(dsync::SyncView(), dsync::PaneView());
  EXPECT_FALSE(snapshot.sync_now);
  EXPECT_TRUE(snapshot.setup_offered);
  EXPECT_FALSE(snapshot.key_store_locked);
}

// The device list as the service listed it, every device, the revoked
// one with its date (Mac PANE:564-567, :616-635, :717-723); the other
// listings carry no rows.
TEST(DataCoreSyncPaneTest, TheDeviceListPassesInOrder) {
  dsync::PaneView pane;
  pane.listing = dsync::DeviceListing::kListed;
  host_v1::AccountDevice gone;
  gone.id = "dev-1";
  gone.name = "Old \"Box\" \xC3\xA9";
  gone.platform = "macos";
  gone.status = host_v1::AccountDeviceStatus::kRevoked;
  gone.created_ms = 1000;
  gone.revoked_ms = 2000;
  host_v1::AccountDevice self;
  self.id = "dev-2";
  self.name = "Laptop";
  self.platform = "linux";
  self.status = host_v1::AccountDeviceStatus::kActive;
  self.created_ms = 3000;
  self.this_device = true;
  host_v1::AccountDevice odd;
  odd.name = "Odd";
  odd.status = host_v1::AccountDeviceStatus::kUnspecified;
  pane.devices = {gone, self, odd};
  const SyncPaneSnapshot snapshot =
      MakeSyncPaneSnapshot(dsync::SyncView(), pane);
  EXPECT_EQ("listed", snapshot.listing);
  SyncPaneDevice first;
  first.name = "Old \"Box\" \xC3\xA9";
  first.platform = "macos";
  first.status = "revoked";
  first.created_ms = 1000;
  first.revoked_ms = 2000;
  SyncPaneDevice second;
  second.name = "Laptop";
  second.platform = "linux";
  second.status = "active";
  second.created_ms = 3000;
  second.this_device = true;
  SyncPaneDevice third;
  third.name = "Odd";
  third.status = "other";
  EXPECT_EQ((std::vector<SyncPaneDevice>{first, second, third}),
            snapshot.devices);

  const std::pair<dsync::DeviceListing, const char*> listings[] = {
      {dsync::DeviceListing::kLoading, "loading"},
      {dsync::DeviceListing::kNotSignedIn, "not_signed_in"},
      {dsync::DeviceListing::kUnavailable, "unavailable"},
  };
  for (const auto& [listing, word] : listings) {
    pane.listing = listing;
    const SyncPaneSnapshot other =
        MakeSyncPaneSnapshot(dsync::SyncView(), pane);
    EXPECT_EQ(word, other.listing);
    EXPECT_TRUE(other.devices.empty());
  }
}

// The waiting requests in the service's order, every
// field as the core gave it, busy only on the ids whose decision runs (Mac
// DataCoreSyncPaneView.swift:637-679, :672-674).
TEST(DataCoreSyncPaneTest, TheRequestsPassInOrderWithTheirBusyMarks) {
  dsync::PaneView pane;
  host_v1::PendingJoinRequest first;
  first.request_id = "req-1";
  first.name = "Old \"Box\" \xC3\xA9";
  first.platform = "macos";
  first.verification_code = "ABCD-1234";
  first.created_ms = 500;
  first.expires_ms = 1500;
  host_v1::PendingJoinRequest second;
  second.request_id = "req-2";
  second.name = "Laptop";
  second.platform = "linux";
  second.verification_code = "EFGH-5678";
  second.expires_ms = 2500;
  pane.requests = {first, second};
  pane.busy_requests = {"req-2", "gone"};
  const SyncPaneSnapshot snapshot =
      MakeSyncPaneSnapshot(dsync::SyncView(), pane);
  SyncPaneRequest one;
  one.request_id = "req-1";
  one.name = "Old \"Box\" \xC3\xA9";
  one.platform = "macos";
  one.verification_code = "ABCD-1234";
  one.expires_ms = 1500;
  SyncPaneRequest two;
  two.request_id = "req-2";
  two.name = "Laptop";
  two.platform = "linux";
  two.verification_code = "EFGH-5678";
  two.expires_ms = 2500;
  two.busy = true;
  EXPECT_EQ((std::vector<SyncPaneRequest>{one, two}), snapshot.requests);
  EXPECT_TRUE(MakeSyncPaneSnapshot(dsync::SyncView(), dsync::PaneView())
                  .requests.empty());
}

// Each decision note to the protocol's word, none for
// kNone (Mac DataCoreSyncPaneView.swift:508-539; the texts are the page's).
TEST(DataCoreSyncPaneTest, EachDecisionNoteHasItsWord) {
  const std::pair<dsync::DecisionNote, const char*> cases[] = {
      {dsync::DecisionNote::kNone, ""},
      {dsync::DecisionNote::kExpired, "expired"},
      {dsync::DecisionNote::kChanged, "changed"},
      {dsync::DecisionNote::kNotReady, "not_ready"},
      {dsync::DecisionNote::kNotEnrolled, "not_enrolled"},
      {dsync::DecisionNote::kNotSignedIn, "not_signed_in"},
      {dsync::DecisionNote::kFailed, "failed"},
  };
  for (const auto& [note, word] : cases) {
    dsync::PaneView pane;
    pane.note = note;
    EXPECT_EQ(word, MakeSyncPaneSnapshot(dsync::SyncView(), pane).request_note);
  }
}

// Another device's request to start sync over passes
// field by field (Mac DataCoreSyncPaneView.swift:680-707, the banner reads
// all seven); none without one.
TEST(DataCoreSyncPaneTest, TheStartOverRequestPassesEveryField) {
  EXPECT_FALSE(MakeSyncPaneSnapshot(dsync::SyncView(), dsync::PaneView())
                   .start_over.has_value());
  dsync::PaneView pane;
  host_v1::StartOverRequest request;
  request.join_request_id = "join-1";
  request.name = "Old \"Box\" \xC3\xA9";
  request.platform = "linux";
  request.verification_code = "ABCD-1234";
  request.created_ms = int64_t{1765500000123};
  request.execute_after_ms = int64_t{1765672800123};
  request.approvable = true;
  pane.start_over = request;
  SyncPaneStartOver expected;
  expected.join_request_id = "join-1";
  expected.name = "Old \"Box\" \xC3\xA9";
  expected.platform = "linux";
  expected.verification_code = "ABCD-1234";
  expected.created_ms = int64_t{1765500000123};
  expected.execute_after_ms = int64_t{1765672800123};
  expected.approvable = true;
  EXPECT_EQ(expected, MakeSyncPaneSnapshot(dsync::SyncView(), pane).start_over);
}

// The answer and its note as the protocol's words
// (Mac DataCoreSyncCleanup.swift:515-535, DataCoreSyncPaneView.swift:
// 789-805, :858-873): "" for none, the note only with "failed"; the
// answering flag passes.
TEST(DataCoreSyncPaneTest, TheStartOverAnswerHasItsWords) {
  const struct {
    dsync::StartOverAnswer answer;
    dsync::DecisionNote note;
    const char* word;
    const char* note_word;
  } cases[] = {
      {dsync::StartOverAnswer::kNone, dsync::DecisionNote::kNone, "", ""},
      {dsync::StartOverAnswer::kApproved, dsync::DecisionNote::kNone,
       "approved", ""},
      {dsync::StartOverAnswer::kDeclined, dsync::DecisionNote::kNone,
       "declined", ""},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kExpired, "failed",
       "expired"},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kChanged, "failed",
       "changed"},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kNotReady,
       "failed", "not_ready"},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kNotEnrolled,
       "failed", "not_enrolled"},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kNotSignedIn,
       "failed", "not_signed_in"},
      {dsync::StartOverAnswer::kFailed, dsync::DecisionNote::kFailed, "failed",
       "failed"},
      // A note beside another answer is not the page's.
      {dsync::StartOverAnswer::kApproved, dsync::DecisionNote::kExpired,
       "approved", ""},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(std::string(c.word) + "/" + c.note_word);
    dsync::PaneView pane;
    pane.start_over_answer = c.answer;
    pane.start_over_answer_note = c.note;
    const SyncPaneSnapshot snapshot =
        MakeSyncPaneSnapshot(dsync::SyncView(), pane);
    EXPECT_EQ(c.word, snapshot.start_over_answer);
    EXPECT_EQ(c.note_word, snapshot.start_over_answer_note);
    EXPECT_FALSE(snapshot.start_over_answering);
  }
  dsync::PaneView answering;
  answering.answering_start_over = true;
  EXPECT_TRUE(
      MakeSyncPaneSnapshot(dsync::SyncView(), answering).start_over_answering);
}

// Each way a cleanup ended to the protocol's word
// (Mac DataCoreSyncCleanup.swift:316-371; the texts are the page's).
TEST(DataCoreSyncPaneTest, EachCleanupOutcomeHasItsWord) {
  using O = host_v1::SyncCleanupOutcome;
  const std::pair<O, const char*> answered[] = {
      {O::kDeviceRemoved, "device_removed"},
      {O::kAccountSyncDataDeleted, "account_sync_data_deleted"},
      {O::kReconfigured, "reconfigured"},
      {O::kLastActiveDevice, "last_active_device"},
      {O::kNotLastDevice, "not_last_device"},
      {O::kDeviceNotFound, "device_not_found"},
      {O::kOperationConflict, "operation_conflict"},
      {O::kNotRegistered, "not_registered"},
      {O::kNotSignedIn, "not_signed_in"},
      {O::kPending, "pending"},
      {O::kOtherPending, "other_pending"},
      {O::kBusy, "busy"},
      {O::kUnspecified, "save_failed"},
      {static_cast<O>(99), "save_failed"},
  };
  for (const auto& [outcome, word] : answered) {
    SCOPED_TRACE(word);
    dsync::CleanupOutcome ended;
    ended.end = dsync::CleanupOutcome::End::kAnswered;
    ended.answer.outcome = outcome;
    EXPECT_EQ(word, CleanupMessageWord(ended));
  }
  dsync::CleanupOutcome blocked;
  blocked.end = dsync::CleanupOutcome::End::kBlocked;
  EXPECT_EQ("blocked", CleanupMessageWord(blocked));
  dsync::CleanupOutcome unavailable;
  unavailable.end = dsync::CleanupOutcome::End::kUnavailable;
  EXPECT_EQ("unavailable", CleanupMessageWord(unavailable));
  EXPECT_EQ("", CleanupMessageWord(std::nullopt));
}

}  // namespace
}  // namespace phi_client::data_core
