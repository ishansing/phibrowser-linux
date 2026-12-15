// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Sync pane's work of datacore/ over a scripted submit
// function. The contract is the data core's phi_host.proto (DC = the core's
// source 823f8e2, include/phi_host.proto, "proto:N": ListAccountDevices
// 161-168, ListJoinRequests 337-345, ApproveJoinRequest 347-361,
// DenyJoinRequest 363-369, start_over_notice 1817-1824, AccountDevices
// 3540-3559, JoinRequests 4358-4371, JoinRequestDecision 4494-4527) and
// Mac's data-core branch (MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715): "WORK:N" is
// Sources/DataCore/DataCoreSyncCleanup.swift, "PANE:N"
// Sources/UserInterface/Preferences/Devices/DataCoreSyncPaneView.swift,
// "ADC:N" Sources/DataCore/AccountDataCore.swift; "SWIFT:N" is the data
// core's bindings/swift/Sources/PhiDataCore/AccountSession.swift. "Choice"
// marks a choice of this client.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/sync_state.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

constexpr char kStore[] = "store-1";

using Status = PaneWork::SubmitStatus;

// What the model submitted, in a form a test compares.
struct Sent {
  enum class Kind { kDevices, kRequests, kApprove, kDeny, kOther };
  Kind kind = Kind::kOther;
  std::string store;
  std::string request_id;
  std::string code;

  bool operator==(const Sent&) const = default;
};

void PrintTo(const Sent& sent, std::ostream* out) {
  const char* names[] = {"list_account_devices", "list_join_requests",
                         "approve_join_request", "deny_join_request", "other"};
  *out << names[static_cast<int>(sent.kind)] << "(" << sent.store << ", "
       << sent.request_id << ", " << sent.code << ")";
}

Sent Devices() {
  return {Sent::Kind::kDevices, kStore, "", ""};
}
Sent Requests() {
  return {Sent::Kind::kRequests, kStore, "", ""};
}
Sent Approve(const std::string& id, const std::string& code) {
  return {Sent::Kind::kApprove, kStore, id, code};
}
Sent Deny(const std::string& id) {
  return {Sent::Kind::kDeny, kStore, id, ""};
}

// Records each submission the core accepted (and every attempt), and answers
// each from a queue of statuses (accepted when the queue is empty).
struct ScriptedCore {
  std::vector<Sent> accepted;
  std::vector<uint64_t> tickets;
  std::vector<Sent> attempted;
  std::deque<Status> answers;
  uint64_t next_ticket = 100;
  std::vector<std::string> log;

  PaneWork::Submitted Submit(const host_v1::Submission& submission) {
    Sent sent;
    if (const auto* devices =
            std::get_if<host_v1::Submission::kListAccountDevices>(
                &submission.work)) {
      sent = {Sent::Kind::kDevices, devices->store, "", ""};
    } else if (const auto* requests =
                   std::get_if<host_v1::Submission::kListJoinRequests>(
                       &submission.work)) {
      sent = {Sent::Kind::kRequests, requests->store, "", ""};
    } else if (const auto* approve =
                   std::get_if<host_v1::Submission::kApproveJoinRequest>(
                       &submission.work)) {
      sent = {Sent::Kind::kApprove, approve->store, approve->request_id,
              approve->verification_code};
    } else if (const auto* deny =
                   std::get_if<host_v1::Submission::kDenyJoinRequest>(
                       &submission.work)) {
      sent = {Sent::Kind::kDeny, deny->store, deny->request_id, ""};
    }
    attempted.push_back(sent);
    Status status = Status::kAccepted;
    if (!answers.empty()) {
      status = answers.front();
      answers.pop_front();
    }
    if (status != Status::kAccepted) {
      return {status, 0};
    }
    accepted.push_back(sent);
    tickets.push_back(next_ticket);
    return {Status::kAccepted, next_ticket++};
  }

  // The ticket of the last accepted work; 0 (no work's) when none.
  uint64_t Last() const { return tickets.empty() ? 0 : tickets.back(); }
};

std::unique_ptr<PaneWork> MakeModel(ScriptedCore& core) {
  return std::make_unique<PaneWork>(
      kStore,
      [&core](const host_v1::Submission& submission) {
        return core.Submit(submission);
      },
      [&core](const std::string& line) { core.log.push_back(line); });
}

SyncView ViewReady(bool ready) {
  SyncView view;
  view.state = ready ? SyncState::kReady : SyncState::kWaiting;
  view.approvals_possible = ready;
  return view;
}

host_v1::AccountDevice Device(const std::string& id,
                              const std::string& name,
                              host_v1::AccountDeviceStatus status,
                              std::optional<int64_t> revoked_ms,
                              bool this_device) {
  host_v1::AccountDevice device;
  device.id = id;
  device.name = name;
  device.platform = "linux";
  device.status = status;
  device.created_ms = 1000;
  device.revoked_ms = revoked_ms;
  device.this_device = this_device;
  return device;
}

std::vector<host_v1::AccountDevice> TwoDevices() {
  return {Device("dev-a", "Laptop", host_v1::AccountDeviceStatus::kActive,
                 std::nullopt, true),
          Device("dev-b", "Old", host_v1::AccountDeviceStatus::kRevoked, 5000,
                 false)};
}

host_v1::Completed DevicesAnswer(
    uint64_t ticket,
    host_v1::AccountDevicesOutcome outcome,
    std::vector<host_v1::AccountDevice> devices = {}) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  auto& answer =
      completed.result.emplace<host_v1::Completed::kAccountDevices>();
  answer.outcome = outcome;
  answer.devices = std::move(devices);
  return completed;
}

host_v1::PendingJoinRequest Request(const std::string& id,
                                    const std::string& code) {
  host_v1::PendingJoinRequest request;
  request.request_id = id;
  request.name = "Phone";
  request.platform = "android";
  request.verification_code = code;
  request.created_ms = 2000;
  request.expires_ms = 9000;
  return request;
}

host_v1::StartOverRequest StartOver() {
  host_v1::StartOverRequest start_over;
  start_over.join_request_id = "so-1";
  start_over.name = "Tablet";
  start_over.verification_code = "SO-CODE";
  start_over.approvable = true;
  return start_over;
}

host_v1::Completed RequestsAnswer(
    uint64_t ticket,
    host_v1::JoinRequestsOutcome outcome,
    std::vector<host_v1::PendingJoinRequest> requests = {},
    std::optional<host_v1::StartOverRequest> start_over = std::nullopt) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  auto& answer = completed.result.emplace<host_v1::Completed::kJoinRequests>();
  answer.outcome = outcome;
  answer.requests = std::move(requests);
  answer.start_over = std::move(start_over);
  return completed;
}

host_v1::Completed DecisionAnswer(uint64_t ticket,
                                  host_v1::JoinRequestDecisionOutcome outcome) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kJoinRequestDecision>().outcome =
      outcome;
  return completed;
}

// A Completed of |ticket| that is no answer of a pane's work: failed,
// cancelled, interrupted, retired, or an answer of another kind.
enum class Strange { kFailed, kCancelled, kInterrupted, kRetired, kOtherKind };

host_v1::Completed StrangeAnswer(uint64_t ticket, Strange strange) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  switch (strange) {
    case Strange::kFailed:
      completed.result.emplace<host_v1::Completed::kFailed>();
      break;
    case Strange::kCancelled:
      completed.result.emplace<host_v1::Completed::kCancelled>();
      break;
    case Strange::kInterrupted:
      completed.result.emplace<host_v1::Completed::kInterrupted>();
      break;
    case Strange::kRetired:
      completed.result.emplace<host_v1::Completed::kRetired>();
      break;
    case Strange::kOtherKind:
      completed.result.emplace<host_v1::Completed::kSyncUnlock>();
      break;
  }
  return completed;
}

using DO = host_v1::AccountDevicesOutcome;
using RO = host_v1::JoinRequestsOutcome;
using JO = host_v1::JoinRequestDecisionOutcome;

// A pane opened while approvals are possible, its first two reads answered
// (the devices listed, the requests with |requests|).
struct OpenPane {
  ScriptedCore core;
  std::unique_ptr<PaneWork> model;

  explicit OpenPane(std::vector<host_v1::PendingJoinRequest> requests = {
                        Request("req-1", "ABCD-1234")}) {
    model = MakeModel(core);
    model->OnSyncView(ViewReady(true));
    model->Open();
    model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
    model->OnCompleted(
        RequestsAnswer(core.Last(), RO::kListed, std::move(requests)));
  }

  // The submissions after the first |from|.
  std::vector<Sent> SentFrom(size_t from) const {
    return {core.accepted.begin() + static_cast<std::ptrdiff_t>(from),
            core.accepted.end()};
  }
};

// --- Open (PANE:93-96, :336, :350, :158-166; WORK:504-507) ---

TEST(DatacorePaneWorkTest, OpenReadsTheDevicesThenTheRequests) {
  // Mac: PANE:93-96 (start = bind + the poll), :350 (bind reads the
  // devices), :158-166 (the first poll at once), WORK:504-507.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(true));
  model->Open();
  EXPECT_EQ(std::vector<Sent>{Devices()}, core.accepted);
  EXPECT_EQ(DeviceListing::kLoading, model->view().listing);
  EXPECT_TRUE(model->OnCompleted(
      DevicesAnswer(core.Last(), DO::kListed, TwoDevices())));
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests()}), core.accepted);
  model->Open();
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests()}), core.accepted);
}

TEST(DatacorePaneWorkTest, OpenWhileNotReadyReadsOnlyTheDevices) {
  // Mac: WORK:480-485 (no requests read without mayApprove), PANE:173.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(false));
  model->Open();
  EXPECT_EQ(std::vector<Sent>{Devices()}, core.accepted);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
  EXPECT_EQ(std::vector<Sent>{Devices()}, core.accepted);
  EXPECT_TRUE(model->view().requests.empty());
  EXPECT_FALSE(model->view().start_over.has_value());
}

// --- The devices read (WORK:448-475) ---

TEST(DatacorePaneWorkTest, EachDevicesOutcome) {
  // Mac: WORK:461-474. Core: proto:3540-3559 (the devices in the service's
  // order, revoked ones included).
  struct Row {
    DO outcome;
    DeviceListing listing;
    bool devices;
    bool owed;
  };
  const Row rows[] = {
      {DO::kListed, DeviceListing::kListed, true, false},
      {DO::kNotSignedIn, DeviceListing::kNotSignedIn, false, false},
      {DO::kUnavailable, DeviceListing::kUnavailable, false, false},
      {DO::kUnspecified, DeviceListing::kUnavailable, false, false},
      {DO::kBusy, DeviceListing::kLoading, false, true},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(false));
    model->Open();
    model->OnCompleted(DevicesAnswer(core.Last(), row.outcome, TwoDevices()));
    EXPECT_EQ(row.listing, model->view().listing);
    if (row.devices) {
      EXPECT_EQ(TwoDevices(), model->view().devices);
    } else {
      EXPECT_TRUE(model->view().devices.empty());
    }
    // Not ready: a Tick reads only devices that are owed.
    model->Tick();
    EXPECT_EQ(row.owed ? 2u : 1u, core.accepted.size());
  }
}

TEST(DatacorePaneWorkTest, AListStaysWhileItIsReadAgain) {
  // Mac: WORK:450-453.
  {
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(false));
    model->Open();
    model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
    model->OnSetupPaired();
    EXPECT_EQ((std::vector<Sent>{Devices(), Devices()}), core.accepted);
    EXPECT_EQ(DeviceListing::kListed, model->view().listing);
    EXPECT_EQ(TwoDevices(), model->view().devices);
  }
  for (const DO outcome : {DO::kUnavailable, DO::kNotSignedIn}) {
    SCOPED_TRACE(static_cast<int>(outcome));
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(false));
    model->Open();
    model->OnCompleted(DevicesAnswer(core.Last(), outcome));
    model->OnSetupPaired();
    EXPECT_EQ((std::vector<Sent>{Devices(), Devices()}), core.accepted);
    EXPECT_EQ(DeviceListing::kLoading, model->view().listing);
  }
}

TEST(DatacorePaneWorkTest, OwedDevicesAreReadAtTheNextTick) {
  // Mac: WORK:468-470, :504-507.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(true));
  model->Open();
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kBusy));
  ASSERT_EQ((std::vector<Sent>{Devices(), Requests()}), core.accepted);
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
  model->Tick();
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests(), Devices()}),
            core.accepted);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests(), Devices(), Requests()}),
            core.accepted);
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
  model->Tick();
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests(), Devices(), Requests(),
                               Requests()}),
            core.accepted);
}

TEST(DatacorePaneWorkTest, AFailedListIsNotReadByTheTick) {
  // Mac: WORK:456-459, :471-473, :504-505. Choice.
  enum class How { kUnavailable, kRefused, kFailed };
  for (const How how : {How::kUnavailable, How::kRefused, How::kFailed}) {
    SCOPED_TRACE(static_cast<int>(how));
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(true));
    if (how == How::kRefused) {
      core.answers = {Status::kRefused};
    }
    model->Open();
    if (how == How::kUnavailable) {
      model->OnCompleted(DevicesAnswer(core.Last(), DO::kUnavailable));
    } else if (how == How::kFailed) {
      model->OnCompleted(StrangeAnswer(core.Last(), Strange::kFailed));
    }
    EXPECT_EQ(DeviceListing::kUnavailable, model->view().listing);
    ASSERT_FALSE(core.accepted.empty());
    ASSERT_EQ(Requests(), core.accepted.back());
    model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
    const size_t before = core.accepted.size();
    model->Tick();
    EXPECT_EQ(std::vector<Sent>{Requests()},
              std::vector<Sent>(
                  core.accepted.begin() + static_cast<std::ptrdiff_t>(before),
                  core.accepted.end()));
  }
}

// --- The requests read (WORK:480-500) ---

TEST(DatacorePaneWorkTest, EachRequestsOutcome) {
  // Mac: WORK:489-499. Core: proto:4358-4371.
  const std::vector<host_v1::PendingJoinRequest> two = {Request("req-1", "C1"),
                                                        Request("req-2", "C2")};
  {
    OpenPane pane({});
    pane.model->Tick();
    pane.model->OnCompleted(
        RequestsAnswer(pane.core.Last(), RO::kListed, two, StartOver()));
    EXPECT_EQ(two, pane.model->view().requests);
    EXPECT_EQ(StartOver(), pane.model->view().start_over);
  }
  struct Row {
    RO outcome;
    bool cleared;
  };
  const Row rows[] = {{RO::kListed, false},
                      {RO::kNotSignedIn, true},
                      {RO::kUnavailable, false},
                      {RO::kBusy, false},
                      {RO::kUnspecified, false}};
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    OpenPane pane({});
    pane.model->Tick();
    pane.model->OnCompleted(
        RequestsAnswer(pane.core.Last(), RO::kListed, two, StartOver()));
    pane.model->Tick();
    const std::vector<host_v1::PendingJoinRequest> one = {
        Request("req-3", "C3")};
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), row.outcome, one));
    if (row.outcome == RO::kListed) {
      // LISTED without a start-over request: none.
      EXPECT_EQ(one, pane.model->view().requests);
      EXPECT_FALSE(pane.model->view().start_over.has_value());
    } else if (row.cleared) {
      EXPECT_TRUE(pane.model->view().requests.empty());
      EXPECT_FALSE(pane.model->view().start_over.has_value());
    } else {
      EXPECT_EQ(two, pane.model->view().requests);
      EXPECT_EQ(StartOver(), pane.model->view().start_over);
    }
  }
}

TEST(DatacorePaneWorkTest, TheTickReadsOnlyWhileApprovalsArePossible) {
  // Mac: WORK:480-485, PANE:173. Core: proto:4513-4515.
  OpenPane pane;
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(
      pane.core.Last(), RO::kListed, {Request("req-1", "C1")}, StartOver()));
  ASSERT_FALSE(pane.model->view().requests.empty());
  const size_t before = pane.core.accepted.size();
  pane.model->OnSyncView(ViewReady(false));
  pane.model->Tick();
  EXPECT_EQ(before, pane.core.accepted.size());
  EXPECT_TRUE(pane.model->view().requests.empty());
  EXPECT_FALSE(pane.model->view().start_over.has_value());
  pane.model->OnSyncView(ViewReady(true));
  pane.model->Tick();
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, NothingIsReadWhileTheSetupIsOpen) {
  // Mac: PANE:171-174, :149-156, :179-185.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(true));
  model->Open();
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kBusy));  // Owed.
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
  ASSERT_EQ(2u, core.accepted.size());
  model->SetSetupOpen(true);
  model->Tick();
  model->OnStartOverNotice();
  EXPECT_EQ(2u, core.accepted.size());
  model->SetSetupOpen(false);
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests(), Devices()}),
            core.accepted);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
  model->Tick();
  EXPECT_EQ(Requests(), core.accepted.back());
  EXPECT_EQ(4u, core.accepted.size());
}

TEST(DatacorePaneWorkTest, ASlowReadIsNotDoubled) {
  // Mac: PANE:158-166 (the sequential loop). Choice.
  OpenPane pane;
  size_t before = pane.core.accepted.size();
  pane.model->Tick();
  ASSERT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->Tick();
  pane.model->Tick();
  pane.model->Tick();
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->Tick();
  EXPECT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));

  // A read queued behind a decision.
  before = pane.core.accepted.size();
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->Tick();
  pane.model->Tick();
  pane.model->Tick();
  EXPECT_EQ(std::vector<Sent>{Approve("req-1", "ABCD-1234")},
            pane.SentFrom(before));
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  // The tick's read, then the decision's two reads (never merged).
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests()}),
            pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests(),
                               Requests(), Devices()}),
            pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, TheNoticeReadsTheRequestsAtOnce) {
  // Mac: PANE:179-185. Core: proto:1817-1824.
  {
    OpenPane pane;
    const size_t before = pane.core.accepted.size();
    pane.model->OnStartOverNotice();
    EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  }
  {
    OpenPane pane;
    const size_t before = pane.core.accepted.size();
    ASSERT_FALSE(pane.model->view().requests.empty());
    pane.model->OnSyncView(ViewReady(false));
    pane.model->OnStartOverNotice();
    EXPECT_EQ(before, pane.core.accepted.size());
    EXPECT_TRUE(pane.model->view().requests.empty());
  }
  {
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(true));
    model->OnStartOverNotice();
    model->Tick();
    EXPECT_TRUE(core.attempted.empty());
  }
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeDuringAReadReadsOnceMore) {
  // Mac: PANE:179-185 (every notice reads the requests), WORK:425-434 (the
  // read runs after what was given before it).
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  ASSERT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->OnStartOverNotice();
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  ASSERT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
  EXPECT_FALSE(pane.model->view().start_over.has_value());
  pane.model->OnCompleted(
      RequestsAnswer(pane.core.Last(), RO::kListed, {}, StartOver()));
  EXPECT_TRUE(pane.model->view().start_over.has_value());
  EXPECT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeManyDuringOneReadAddOne) {
  // Mac: PANE:179-185, WORK:425-434. Choice: the one read that waits is sent
  // after every notice, so it serves them all (Mac queues one each).
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  pane.model->OnStartOverNotice();
  pane.model->OnStartOverNotice();
  pane.model->OnStartOverNotice();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  ASSERT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeDuringTheExtraReadReads) {
  // Mac: PANE:179-185, WORK:425-434.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  pane.model->OnStartOverNotice();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  ASSERT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
  pane.model->OnStartOverNotice();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Requests(), Requests(), Requests()}),
            pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeBehindAWaitingReadAddsNone) {
  // Choice, for a read that waits unsent.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->Tick();
  pane.model->OnStartOverNotice();
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  // The tick's read, then the decision's two reads.
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests(),
                               Requests(), Devices()}),
            pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeWhileHeldWaitsForTheRelease) {
  // Mac: PANE:280, WORK:425-434.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  pane.model->Hold([] {});
  pane.model->OnStartOverNotice();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  ASSERT_TRUE(pane.model->held());
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->Release();
  ASSERT_EQ((std::vector<Sent>{Requests(), Requests()}), pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Requests(), Requests(), Devices()}),
            pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeReadIsDroppedAtTheEnd) {
  // Mac: WORK:438-444.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  const uint64_t in_flight = pane.core.Last();
  pane.model->OnStartOverNotice();
  pane.model->OnEnded();
  EXPECT_TRUE(pane.model->OnCompleted(RequestsAnswer(in_flight, RO::kListed)));
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeWhenNotReadyReadsNothing) {
  // Mac: WORK:481-485 (no requests read without mayApprove; the rows go).
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  pane.model->OnSyncView(ViewReady(false));
  pane.model->OnStartOverNotice();
  EXPECT_TRUE(pane.model->view().requests.empty());
  EXPECT_FALSE(pane.model->view().start_over.has_value());
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, PaneWorkStartOverNoticeLeavesTheTickMerging) {
  // Mac: PANE:158-166 (the poll never overlaps itself). Choice.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Tick();
  pane.model->Tick();
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, BecomingReadyReadsAListWithoutAnswer) {
  // Mac: PANE:258-262, :355-366.
  struct Row {
    std::optional<DO> answer;  // None: the first read still runs.
    bool start_ready;
    size_t reads;
  };
  const Row rows[] = {
      {DO::kUnavailable, false, 1}, {DO::kBusy, false, 1},
      {DO::kListed, false, 0},      {std::nullopt, false, 0},
      {DO::kNotSignedIn, false, 0}, {DO::kUnavailable, true, 0},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(testing::Message()
                 << (row.answer ? static_cast<int>(*row.answer) : -1) << " "
                 << row.start_ready);
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(row.start_ready));
    model->Open();
    if (row.answer) {
      model->OnCompleted(DevicesAnswer(core.Last(), *row.answer));
    }
    if (row.start_ready) {
      // The requests read of Open().
      model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
    }
    const size_t before = core.accepted.size();
    model->OnSyncView(ViewReady(true));
    if (row.answer && row.reads == 0 && !row.start_ready) {
      // Nothing more is waiting either.
      EXPECT_EQ(before, core.accepted.size());
    }
    size_t devices = 0;
    for (size_t i = before; i < core.accepted.size(); ++i) {
      devices += core.accepted[i] == Devices() ? 1 : 0;
    }
    if (!row.answer) {
      // The running read is answered: nothing new is queued behind it.
      model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed));
      devices = core.accepted.size() - before;
    }
    EXPECT_EQ(row.reads, devices);
  }
}

// --- The decisions (PANE:193-214) ---

TEST(DatacorePaneWorkTest, ApproveSendsTheComparedCode) {
  // Mac: PANE:194-198, :209. Core: proto:357-361.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Approve("req-1", "ABCD-1234");
  EXPECT_EQ(std::vector<Sent>{Approve("req-1", "ABCD-1234")},
            pane.SentFrom(before));
  EXPECT_EQ(std::vector<std::string>{"req-1"},
            pane.model->view().busy_requests);
}

TEST(DatacorePaneWorkTest, DenySendsTheRequest) {
  // Mac: PANE:200-202. Core: proto:366-369.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Deny("req-1");
  EXPECT_EQ(std::vector<Sent>{Deny("req-1")}, pane.SentFrom(before));
  EXPECT_EQ(std::vector<std::string>{"req-1"},
            pane.model->view().busy_requests);
}

TEST(DatacorePaneWorkTest, ADecisionWaitsForTheRunningWork) {
  // Mac: WORK:425-434, PANE:211.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(false));
  model->Open();
  model->Approve("req-1", "ABCD-1234");
  EXPECT_EQ(std::vector<Sent>{Devices()}, core.accepted);
  EXPECT_EQ(std::vector<std::string>{"req-1"}, model->view().busy_requests);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed));
  EXPECT_EQ((std::vector<Sent>{Devices(), Approve("req-1", "ABCD-1234")}),
            core.accepted);
}

TEST(DatacorePaneWorkTest, ADecisionIsFollowedByBothReads) {
  // Mac: PANE:210-213, WORK:481-485.
  {
    OpenPane pane;
    const size_t before = pane.core.accepted.size();
    pane.model->Approve("req-1", "ABCD-1234");
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
    EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests()}),
              pane.SentFrom(before));
    EXPECT_EQ(std::vector<std::string>{"req-1"},
              pane.model->view().busy_requests);
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
    EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests(),
                                 Devices()}),
              pane.SentFrom(before));
    EXPECT_EQ(std::vector<std::string>{"req-1"},
              pane.model->view().busy_requests);
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
    EXPECT_TRUE(pane.model->view().busy_requests.empty());
  }
  {
    // Not ready when the decision is answered: the rows go, no read.
    OpenPane pane;
    const size_t before = pane.core.accepted.size();
    pane.model->Approve("req-1", "ABCD-1234");
    pane.model->OnSyncView(ViewReady(false));
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kNotReady));
    EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Devices()}),
              pane.SentFrom(before));
    EXPECT_TRUE(pane.model->view().requests.empty());
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
    EXPECT_TRUE(pane.model->view().busy_requests.empty());
  }
}

TEST(DatacorePaneWorkTest, EachDecisionOutcomeIsItsNote) {
  // Mac: PANE:510-538, :211.
  struct Row {
    JO outcome;
    DecisionNote note;
  };
  const Row rows[] = {
      {JO::kApproved, DecisionNote::kNone},
      {JO::kDenied, DecisionNote::kNone},
      {JO::kAlreadyResolved, DecisionNote::kNone},
      {JO::kDeclinedStartOver, DecisionNote::kNone},
      {JO::kExpired, DecisionNote::kExpired},
      {JO::kChanged, DecisionNote::kChanged},
      {JO::kNotReady, DecisionNote::kNotReady},
      {JO::kNotEnrolled, DecisionNote::kNotEnrolled},
      {JO::kNotSignedIn, DecisionNote::kNotSignedIn},
      {JO::kUnavailable, DecisionNote::kFailed},
      {JO::kBusy, DecisionNote::kFailed},
      {JO::kUnspecified, DecisionNote::kFailed},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    OpenPane pane;
    pane.model->Deny("req-1");
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), row.outcome));
    EXPECT_EQ(row.note, pane.model->view().note);
  }
  // Each decision replaces the note.
  OpenPane pane;
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kExpired));
  ASSERT_EQ(DecisionNote::kExpired, pane.model->view().note);
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  pane.model->Approve("req-2", "C2");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  EXPECT_EQ(DecisionNote::kNone, pane.model->view().note);
}

TEST(DatacorePaneWorkTest, ABusyRequestTakesNoSecondPress) {
  // Mac: PANE:208, :672-674.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->Deny("req-1");
  EXPECT_EQ(std::vector<Sent>{Approve("req-1", "ABCD-1234")},
            pane.SentFrom(before));
  pane.model->Approve("req-2", "C2");
  EXPECT_EQ(std::vector<Sent>{Approve("req-1", "ABCD-1234")},
            pane.SentFrom(before));
  EXPECT_EQ((std::vector<std::string>{"req-1", "req-2"}),
            pane.model->view().busy_requests);
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  // req-2 was queued before req-1's follow-up reads.
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"),
                               Approve("req-2", "C2")}),
            pane.SentFrom(before));
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  EXPECT_EQ(std::vector<std::string>{"req-2"},
            pane.model->view().busy_requests);
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  EXPECT_TRUE(pane.model->view().busy_requests.empty());
  EXPECT_EQ(
      (std::vector<Sent>{Approve("req-1", "ABCD-1234"), Approve("req-2", "C2"),
                         Requests(), Devices(), Requests(), Devices()}),
      pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, NothingIsResentForAnUnknownDecision) {
  // Mac: PANE:211-213. Core: proto:4520-4521. Choice.
  OpenPane pane;
  const size_t before = pane.core.accepted.size();
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kUnavailable));
  EXPECT_EQ(DecisionNote::kFailed, pane.model->view().note);
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Requests(),
                               Devices(), Requests()}),
            pane.SentFrom(before));
}

// --- Mac's nil (ADC:331-354: try?, SWIFT:1983-1985, :2004-2013, :677-684,
// :1193-1230). Choice ---

enum class WorkKind { kDevices, kRequests, kDecision };

// Answers every work the model sends until none is left: the requests
// UNAVAILABLE, the devices LISTED, a decision APPROVED.
void Drain(OpenPane& pane, std::set<uint64_t>& answered) {
  while (!pane.core.tickets.empty() && !answered.count(pane.core.Last())) {
    const uint64_t ticket = pane.core.Last();
    answered.insert(ticket);
    switch (pane.core.accepted.back().kind) {
      case Sent::Kind::kRequests:
        pane.model->OnCompleted(RequestsAnswer(ticket, RO::kUnavailable));
        break;
      case Sent::Kind::kDevices:
        pane.model->OnCompleted(DevicesAnswer(ticket, DO::kListed));
        break;
      default:
        pane.model->OnCompleted(DecisionAnswer(ticket, JO::kApproved));
        break;
    }
  }
}

// Sends one work of |kind| with another work behind it, fails the first
// with |fail| (which may set the core's status for the first submit in
// |prepare| instead, or answer the work in flight and record its ticket in
// |answered|), and checks what Mac's nil means for it.
void ExpectNil(
    WorkKind kind,
    const std::function<void(OpenPane&)>& prepare,
    const std::function<void(OpenPane&, std::set<uint64_t>&)>& fail) {
  OpenPane pane;
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed,
                                         {Request("req-1", "ABCD-1234")},
                                         StartOver()));
  std::set<uint64_t> answered(pane.core.tickets.begin(),
                              pane.core.tickets.end());
  const PaneView shown = pane.model->view();
  const size_t log_before = pane.core.log.size();
  const size_t before = pane.core.accepted.size();
  prepare(pane);
  switch (kind) {
    case WorkKind::kDevices:
      pane.model->OnSetupPaired();
      pane.model->OnStartOverNotice();  // Behind it.
      break;
    case WorkKind::kRequests:
      pane.model->Tick();
      pane.model->OnSetupPaired();  // Behind it.
      break;
    case WorkKind::kDecision:
      pane.model->Approve("req-1", "ABCD-1234");
      pane.model->OnSetupPaired();  // Behind it.
      break;
  }
  fail(pane, answered);
  switch (kind) {
    case WorkKind::kDevices:
      EXPECT_EQ(DeviceListing::kUnavailable, pane.model->view().listing);
      EXPECT_TRUE(pane.model->view().devices.empty());
      break;
    case WorkKind::kRequests:
      EXPECT_EQ(shown.requests, pane.model->view().requests);
      EXPECT_EQ(shown.start_over, pane.model->view().start_over);
      break;
    case WorkKind::kDecision:
      EXPECT_EQ(DecisionNote::kFailed, pane.model->view().note);
      break;
  }
  EXPECT_LT(log_before, pane.core.log.size());
  // The work behind it went at once.
  ASSERT_LT(before, pane.core.accepted.size());
  EXPECT_FALSE(answered.count(pane.core.Last()));
  Drain(pane, answered);
  const std::vector<Sent> sent = pane.SentFrom(before);
  if (kind == WorkKind::kDecision) {
    // The decision's two reads were sent, and its busy mark went.
    ASSERT_LE(2u, sent.size());
    EXPECT_EQ(Requests(), sent[sent.size() - 2]);
    EXPECT_EQ(Devices(), sent.back());
    EXPECT_TRUE(pane.model->view().busy_requests.empty());
  }
  // Nothing is owed or sent again.
  EXPECT_GE(1, std::count_if(sent.begin(), sent.end(), [](const Sent& one) {
              return one.kind == Sent::Kind::kApprove;
            }));
  const size_t settled = pane.core.attempted.size();
  pane.model->Tick();
  ASSERT_EQ(settled + 1, pane.core.attempted.size());
  EXPECT_EQ(Requests(), pane.core.attempted.back());
  Drain(pane, answered);
  EXPECT_EQ(settled + 1, pane.core.attempted.size());
}

TEST(DatacorePaneWorkTest, ASubmissionTheCoreDidNotTakeIsMacsNil) {
  // Core: SWIFT:1983-1985 (a submission not taken throws). Mac:
  // ADC:331-354 (try? -> nil). Choice.
  for (const WorkKind kind :
       {WorkKind::kDevices, WorkKind::kRequests, WorkKind::kDecision}) {
    for (const Status status : {Status::kBusy, Status::kRefused}) {
      SCOPED_TRACE(testing::Message() << static_cast<int>(kind) << " "
                                      << static_cast<int>(status));
      ExpectNil(
          kind, [status](OpenPane& pane) { pane.core.answers = {status}; },
          [](OpenPane&, std::set<uint64_t>&) {});
    }
  }
}

TEST(DatacorePaneWorkTest, AFailedOrStrangeAnswerIsMacsNil) {
  // Core: SWIFT:2004-2013 (failed, cancelled, interrupted, retired throw),
  // :677-684, :1193-1230 (another answer throws). Mac: ADC:331-354.
  // Choice.
  for (const WorkKind kind :
       {WorkKind::kDevices, WorkKind::kRequests, WorkKind::kDecision}) {
    for (const Strange strange :
         {Strange::kFailed, Strange::kCancelled, Strange::kInterrupted,
          Strange::kRetired, Strange::kOtherKind}) {
      SCOPED_TRACE(testing::Message() << static_cast<int>(kind) << " "
                                      << static_cast<int>(strange));
      ExpectNil(
          kind, [](OpenPane&) {},
          [strange](OpenPane& pane, std::set<uint64_t>& answered) {
            // The work in flight is the first one the trigger sent.
            const uint64_t ticket = pane.core.tickets.at(answered.size());
            answered.insert(ticket);
            EXPECT_TRUE(
                pane.model->OnCompleted(StrangeAnswer(ticket, strange)));
          });
    }
  }
}

// --- The other inputs ---

TEST(DatacorePaneWorkTest, SetupPairedReadsTheDevices) {
  // Mac: PANE:133-136, :144-147.
  OpenPane pane;
  size_t before = pane.core.accepted.size();
  pane.model->OnSetupPaired();
  EXPECT_EQ(std::vector<Sent>{Devices()}, pane.SentFrom(before));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  before = pane.core.accepted.size();
  pane.model->SetSetupOpen(true);
  pane.model->OnSetupPaired();
  EXPECT_EQ(std::vector<Sent>{Devices()}, pane.SentFrom(before));
}

TEST(DatacorePaneWorkTest, ADevicesReadIsNotQueuedTwice) {
  // Choice. Each of the three triggers wants the devices on its own:
  // the ready transition because the devices are owed (a BUSY answer).
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(false));
  model->Open();
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kBusy));
  const size_t before = core.accepted.size();
  model->Approve("req-1", "ABCD-1234");
  model->OnSyncView(ViewReady(true));
  model->SetSetupOpen(true);
  model->SetSetupOpen(false);
  model->OnSetupPaired();
  EXPECT_EQ(std::vector<Sent>{Approve("req-1", "ABCD-1234")},
            std::vector<Sent>(
                core.accepted.begin() + static_cast<std::ptrdiff_t>(before),
                core.accepted.end()));
  model->OnCompleted(DecisionAnswer(core.Last(), JO::kApproved));
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed));
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed));
  EXPECT_EQ((std::vector<Sent>{Approve("req-1", "ABCD-1234"), Devices(),
                               Requests(), Devices()}),
            std::vector<Sent>(
                core.accepted.begin() + static_cast<std::ptrdiff_t>(before),
                core.accepted.end()));
}

TEST(DatacorePaneWorkTest, TheEndDropsEverything) {
  // Mac: WORK:438-444. The state model's OnEnded.
  OpenPane pane;
  pane.model->OnSetupPaired();                // In flight.
  pane.model->Approve("req-1", "ABCD-1234");  // Queued.
  const uint64_t in_flight = pane.core.Last();
  const size_t before = pane.core.attempted.size();
  pane.model->OnEnded();
  EXPECT_EQ(PaneView{}, pane.model->view());
  EXPECT_TRUE(pane.model->OnCompleted(
      DevicesAnswer(in_flight, DO::kListed, TwoDevices())));
  EXPECT_EQ(PaneView{}, pane.model->view());
  pane.model->Open();
  pane.model->Tick();
  pane.model->Approve("req-2", "C2");
  pane.model->Deny("req-2");
  pane.model->OnStartOverNotice();
  pane.model->OnSetupPaired();
  pane.model->SetSetupOpen(true);
  pane.model->SetSetupOpen(false);
  pane.model->OnSyncView(ViewReady(false));
  pane.model->OnSyncView(ViewReady(true));
  EXPECT_EQ(before, pane.core.attempted.size());
  EXPECT_EQ(PaneView{}, pane.model->view());
}

TEST(DatacorePaneWorkTest, OtherTicketsAreNotThePanes) {
  // The state model's rule.
  OpenPane pane;
  pane.model->Tick();
  const PaneView shown = pane.model->view();
  const size_t before = pane.core.attempted.size();
  EXPECT_FALSE(
      pane.model->OnCompleted(DevicesAnswer(999, DO::kListed, TwoDevices())));
  EXPECT_FALSE(pane.model->OnCompleted(RequestsAnswer(999, RO::kNotSignedIn)));
  EXPECT_EQ(shown, pane.model->view());
  EXPECT_EQ(before, pane.core.attempted.size());
}

TEST(DatacorePaneWorkTest, NothingOfTheAccountIsLogged) {
  ScriptedCore core;
  auto model = MakeModel(core);
  host_v1::AccountDevice device =
      Device("DEV-ID-1", "DEV-NAME-1", host_v1::AccountDeviceStatus::kActive,
             std::nullopt, true);
  device.platform = "PLAT-1";
  host_v1::PendingJoinRequest request = Request("REQ-ID-1", "CODE-1234");
  request.name = "DEV-NAME-1";
  request.platform = "PLAT-1";
  model->OnSyncView(ViewReady(true));
  model->Open();
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, {device}));
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed, {request}));
  model->Approve("REQ-ID-1", "CODE-1234");
  model->OnCompleted(DecisionAnswer(core.Last(), JO::kExpired));
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed, {request}));
  core.answers = {Status::kRefused};
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, {device}));
  model->Deny("REQ-ID-1");
  model->OnCompleted(StrangeAnswer(core.Last(), Strange::kFailed));
  ASSERT_FALSE(core.log.empty());
  for (const std::string& line : core.log) {
    SCOPED_TRACE(line);
    for (const char* secret :
         {"DEV-NAME-1", "REQ-ID-1", "CODE-1234", "PLAT-1", kStore}) {
      EXPECT_EQ(std::string::npos, line.find(secret));
    }
  }
}

TEST(DatacorePaneWorkTest, TheListenerIsToldOncePerChange) {
  // The state model's rule (its listener tests).
  {
    OpenPane pane;
    int told = 0;
    pane.model->SetListener([&] { ++told; });
    pane.model->Tick();
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kUnavailable));
    pane.model->Tick();
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kUnavailable));
    EXPECT_EQ(0, told);
    pane.model->Approve("req-1", "ABCD-1234");
    EXPECT_EQ(1, told);
  }
  {
    // A listener that destroys the model on a change.
    OpenPane pane;
    pane.model->SetListener([&] { pane.model.reset(); });
    pane.model->Approve("req-1", "ABCD-1234");
    EXPECT_EQ(nullptr, pane.model);
  }
  {
    // A listener that destroys the model while an answer is taken and the
    // next work is sent.
    OpenPane pane;
    pane.model->OnSetupPaired();
    pane.model->Approve("req-1", "ABCD-1234");
    pane.model->SetListener([&] { pane.model.reset(); });
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kUnavailable));
    EXPECT_EQ(nullptr, pane.model);
  }
  {
    // Destroyed with a work in flight and two queued: nothing is called.
    OpenPane pane;
    int told = 0;
    pane.model->SetListener([&] { ++told; });
    pane.model->OnSetupPaired();
    pane.model->Approve("req-1", "ABCD-1234");
    pane.model->Tick();
    const int before = told;
    const size_t attempts = pane.core.attempted.size();
    pane.model.reset();
    EXPECT_EQ(before, told);
    EXPECT_EQ(attempts, pane.core.attempted.size());
  }
}

// --- The cleanup's turn (Mac PANE:275-286, WORK:425-434) ---

TEST(DatacorePaneWorkTest, AHoldWaitsForTheReadInFlight) {
  // Mac: PANE:280 (`work.run`), WORK:425-434 (after every work given
  // before it); the core answers a second work BUSY (WORK:388-399).
  OpenPane pane;
  pane.model->Tick();
  ASSERT_EQ(Requests(), pane.core.accepted.back());
  const size_t sent = pane.core.accepted.size();
  int turns = 0;
  pane.model->Hold([&turns] { ++turns; });
  EXPECT_EQ(0, turns);
  EXPECT_FALSE(pane.model->held());
  // Mac PANE:278: running from the press on, before the queue's wait.
  EXPECT_TRUE(pane.model->view().exclusive_running);
  // A tick meanwhile sends nothing.
  pane.model->Tick();
  EXPECT_EQ(sent, pane.core.accepted.size());
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ(1, turns);
  EXPECT_TRUE(pane.model->held());
  // Held: nothing more is sent, also not by a tick or a notice.
  pane.model->Tick();
  pane.model->OnStartOverNotice();
  pane.model->OnSetupPaired();
  EXPECT_EQ(sent, pane.core.accepted.size());
  EXPECT_EQ(1, turns);
}

TEST(DatacorePaneWorkTest, AHoldWithNothingInFlightHasItsTurnAtOnce) {
  // Mac: PANE:280, WORK:425-434 (nothing before it: it runs now).
  OpenPane pane;
  int turns = 0;
  pane.model->Hold([&turns] { ++turns; });
  EXPECT_EQ(1, turns);
  EXPECT_TRUE(pane.model->held());
}

TEST(DatacorePaneWorkTest, TheReleaseReadsTheDevicesOnceAndEndsRunning) {
  // Mac: PANE:285 (one devices read after the cleanup), :279 (running ends
  // when runCleanup returns, after that read).
  OpenPane pane;
  pane.model->Hold([] {});
  const size_t sent = pane.core.accepted.size();
  pane.model->Release();
  EXPECT_FALSE(pane.model->held());
  EXPECT_EQ(std::vector<Sent>{Devices()}, pane.SentFrom(sent));
  EXPECT_TRUE(pane.model->view().exclusive_running);
  pane.model->OnCompleted(
      DevicesAnswer(pane.core.Last(), DO::kListed, TwoDevices()));
  EXPECT_FALSE(pane.model->view().exclusive_running);
  EXPECT_EQ(std::vector<Sent>{Devices()}, pane.SentFrom(sent));
}

TEST(DatacorePaneWorkTest, RunningEndsAlsoWhenTheDevicesReadFails) {
  // Mac: PANE:279 (`defer`): running ends whatever the read answered.
  OpenPane pane;
  pane.model->Hold([] {});
  pane.core.answers.push_back(Status::kBusy);
  pane.model->Release();
  EXPECT_FALSE(pane.model->view().exclusive_running);
}

TEST(DatacorePaneWorkTest, TheWorksAskedWhileHeldGoAfterTheRelease) {
  // Mac: WORK:425-434: the works given meanwhile run after it, in order.
  OpenPane pane;
  pane.model->Hold([] {});
  pane.model->Tick();
  pane.model->Approve("req-1", "ABCD-1234");
  const size_t sent = pane.core.accepted.size();
  pane.model->Release();
  EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(sent));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Requests(), Approve("req-1", "ABCD-1234")}),
            pane.SentFrom(sent));
}

TEST(DatacorePaneWorkTest, AHoldBeforeOpenKeepsTheFirstReadsWaiting) {
  // Mac: the pane's model and its queue outlive the pane (HOSTVC:12,
  // PANE:104-116); a pane shown while a cleanup runs reads after it
  // (PANE:350 through WORK:454, behind the cleanup's `work.run`, :280).
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnSyncView(ViewReady(true));
  int turns = 0;
  model->Hold([&turns] { ++turns; });
  EXPECT_EQ(1, turns);
  model->Open();
  EXPECT_TRUE(core.accepted.empty());
  EXPECT_TRUE(model->view().exclusive_running);
  model->Release();
  // The open's devices read, then the open's requests read, then the
  // release's devices read (PANE:285), which ends running.
  EXPECT_EQ(std::vector<Sent>{Devices()}, core.accepted);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
  model->OnCompleted(RequestsAnswer(core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Devices(), Requests(), Devices()}),
            core.accepted);
  EXPECT_TRUE(model->view().exclusive_running);
  model->OnCompleted(DevicesAnswer(core.Last(), DO::kListed, TwoDevices()));
  EXPECT_FALSE(model->view().exclusive_running);
}

TEST(DatacorePaneWorkTest, AReleaseBeforeTheTurnDropsTheHold) {
  // Choice: the owner sent the work without this pane's turn (another
  // pane's); the hold goes, the devices are read after the work in flight.
  OpenPane pane;
  pane.model->Tick();
  int turns = 0;
  pane.model->Hold([&turns] { ++turns; });
  const size_t sent = pane.core.accepted.size();
  pane.model->Release();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ(0, turns);
  EXPECT_FALSE(pane.model->held());
  EXPECT_EQ(std::vector<Sent>{Devices()}, pane.SentFrom(sent));
}

TEST(DatacorePaneWorkTest, OneHoldAtATime) {
  // Mac: PANE:276 (`guard !cleanupRunning`).
  OpenPane pane;
  pane.model->Tick();
  int turns = 0;
  pane.model->Hold([&turns] { ++turns; });
  pane.model->Hold([&turns] { turns += 10; });
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ(1, turns);
  pane.model->Hold([&turns] { turns += 10; });
  EXPECT_EQ(1, turns);
}

TEST(DatacorePaneWorkTest, TheEndDropsAHold) {
  // Mac: WORK:438-444 (reset drops what waits).
  OpenPane pane;
  pane.model->Tick();
  int turns = 0;
  pane.model->Hold([&turns] { ++turns; });
  pane.model->OnEnded();
  EXPECT_FALSE(pane.model->view().exclusive_running);
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->Release();
  pane.model->Hold([&turns] { ++turns; });
  EXPECT_EQ(0, turns);
  EXPECT_FALSE(pane.model->held());
}

TEST(DatacorePaneWorkTest, TheTurnOrItsListenerMayDestroyTheModel) {
  {
    // The turn's callback destroys the model.
    OpenPane pane;
    pane.model->Tick();
    pane.model->Hold([&pane] { pane.model.reset(); });
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
    EXPECT_EQ(nullptr, pane.model);
  }
  {
    // The turn's callback releases at once (a work refused synchronously),
    // and the listener of that change destroys the model.
    OpenPane pane;
    pane.model->SetListener([&pane] {
      if (!pane.model->view().exclusive_running) {
        pane.model.reset();
      }
    });
    pane.core.answers.push_back(Status::kBusy);
    pane.model->Hold([&pane] { pane.model->Release(); });
    EXPECT_EQ(nullptr, pane.model);
  }
}

// --- The answer to a request to start sync over (PANE:219-252, :334-335,
// :766-805; WORK:515-535) ---

// The pane shows |start_over| (and the row req-1) after a 3 s read.
void ShowStartOver(OpenPane& pane,
                   host_v1::StartOverRequest start_over = StartOver()) {
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed,
                                         {Request("req-1", "ABCD-1234")},
                                         std::move(start_over)));
}

TEST(DatacorePaneWorkTest, ApproveStartOverSendsThePresentedRequest) {
  // Mac: PANE:226-235 (the request comes with the press, `presenting:`
  // :776-783); proto:357-361.
  {
    OpenPane pane;
    ShowStartOver(pane);
    const size_t before = pane.core.accepted.size();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_EQ(std::vector<Sent>{Approve("so-1", "SO-CODE")},
              pane.SentFrom(before));
    // While it answers: nothing more.
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    pane.model->ApproveStartOver("so-2", "OTHER");
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
    EXPECT_EQ(
        (std::vector<Sent>{Approve("so-1", "SO-CODE"), Requests(), Devices()}),
        pane.SentFrom(before));
  }
  {
    // A later read shows another code: the step's request is sent.
    OpenPane pane;
    host_v1::StartOverRequest changed = StartOver();
    changed.verification_code = "NEW-CODE";
    ShowStartOver(pane, changed);
    const size_t before = pane.core.accepted.size();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_EQ(std::vector<Sent>{Approve("so-1", "SO-CODE")},
              pane.SentFrom(before));
  }
  {
    // A later read shows none.
    OpenPane pane;
    const size_t before = pane.core.accepted.size();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_EQ(std::vector<Sent>{Approve("so-1", "SO-CODE")},
              pane.SentFrom(before));
  }
  {
    // Before Open: nothing (pane_work.h).
    ScriptedCore core;
    auto model = MakeModel(core);
    model->OnSyncView(ViewReady(true));
    model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_TRUE(core.attempted.empty());
  }
}

TEST(DatacorePaneWorkTest, DeclineStartOverNeedsTheShownRequest) {
  // Mac: PANE:238-241; the core declines it by its own route, proto:363-369.
  {
    OpenPane pane;
    const size_t before = pane.core.attempted.size();
    pane.model->DeclineStartOver();
    EXPECT_EQ(before, pane.core.attempted.size());
  }
  {
    OpenPane pane;
    ShowStartOver(pane);
    const size_t before = pane.core.accepted.size();
    pane.model->DeclineStartOver();
    EXPECT_EQ(std::vector<Sent>{Deny("so-1")}, pane.SentFrom(before));
    pane.model->DeclineStartOver();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_EQ(std::vector<Sent>{Deny("so-1")}, pane.SentFrom(before));
  }
}

TEST(DatacorePaneWorkTest, AnsweringSpansTheDecisionAndBothReads) {
  // Mac: PANE:245-252 (answering until the decision and the requests and
  // devices reads after it are done; `work.run`, WORK:425-434).
  OpenPane pane;
  ShowStartOver(pane);
  EXPECT_FALSE(pane.model->view().answering_start_over);
  pane.model->Tick();  // A read in flight: the answer waits behind it.
  const size_t before = pane.core.accepted.size();
  pane.model->DeclineStartOver();
  EXPECT_TRUE(pane.model->view().answering_start_over);
  EXPECT_EQ(before, pane.core.accepted.size());
  pane.model->OnCompleted(
      RequestsAnswer(pane.core.Last(), RO::kListed, {}, StartOver()));
  EXPECT_EQ(std::vector<Sent>{Deny("so-1")}, pane.SentFrom(before));
  EXPECT_TRUE(pane.model->view().answering_start_over);
  pane.model->OnCompleted(
      DecisionAnswer(pane.core.Last(), JO::kDeclinedStartOver));
  EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Requests()}),
            pane.SentFrom(before));
  EXPECT_TRUE(pane.model->view().answering_start_over);
  // A tick meanwhile adds no second requests read.
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Requests(), Devices()}),
            pane.SentFrom(before));
  EXPECT_TRUE(pane.model->view().answering_start_over);
  // The devices read ends it, whatever it answered.
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kUnavailable));
  EXPECT_FALSE(pane.model->view().answering_start_over);
  EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Requests(), Devices()}),
            pane.SentFrom(before));
  // Answered: the next press is taken again.
  pane.model->ApproveStartOver("so-1", "SO-CODE");
  EXPECT_TRUE(pane.model->view().answering_start_over);
}

TEST(DatacorePaneWorkTest, NotReadyWhenAnsweredClearsTheRowsAndReadsDevices) {
  // Mac: PANE:251 refreshRequests -> WORK:480-485 (no read while this
  // device cannot approve: the rows and the request go).
  OpenPane pane;
  ShowStartOver(pane);
  const size_t before = pane.core.accepted.size();
  pane.model->ApproveStartOver("so-1", "SO-CODE");
  pane.model->OnSyncView(ViewReady(false));
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kNotReady));
  EXPECT_EQ((std::vector<Sent>{Approve("so-1", "SO-CODE"), Devices()}),
            pane.SentFrom(before));
  EXPECT_FALSE(pane.model->view().start_over.has_value());
  EXPECT_TRUE(pane.model->view().answering_start_over);
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  EXPECT_FALSE(pane.model->view().answering_start_over);
}

TEST(DatacorePaneWorkTest, EachStartOverOutcomeIsItsAnswer) {
  // Mac: WORK:528-534 (DataCoreStartOverAnswer.of), PANE:858-873 (a failed
  // answer's text is the decision note's, nil -> "request failed").
  struct Row {
    JO outcome;
    StartOverAnswer answer;
    DecisionNote note;
  };
  const Row rows[] = {
      {JO::kApproved, StartOverAnswer::kApproved, DecisionNote::kNone},
      {JO::kDeclinedStartOver, StartOverAnswer::kDeclined, DecisionNote::kNone},
      {JO::kDenied, StartOverAnswer::kDeclined, DecisionNote::kNone},
      {JO::kAlreadyResolved, StartOverAnswer::kFailed, DecisionNote::kExpired},
      {JO::kExpired, StartOverAnswer::kFailed, DecisionNote::kExpired},
      {JO::kChanged, StartOverAnswer::kFailed, DecisionNote::kChanged},
      {JO::kNotReady, StartOverAnswer::kFailed, DecisionNote::kNotReady},
      {JO::kNotEnrolled, StartOverAnswer::kFailed, DecisionNote::kNotEnrolled},
      {JO::kNotSignedIn, StartOverAnswer::kFailed, DecisionNote::kNotSignedIn},
      {JO::kUnavailable, StartOverAnswer::kFailed, DecisionNote::kFailed},
      {JO::kBusy, StartOverAnswer::kFailed, DecisionNote::kFailed},
      {JO::kUnspecified, StartOverAnswer::kFailed, DecisionNote::kFailed},
  };
  for (const Row& row : rows) {
    for (const bool approve : {true, false}) {
      SCOPED_TRACE(static_cast<int>(row.outcome));
      SCOPED_TRACE(approve);
      OpenPane pane;
      ShowStartOver(pane);
      if (approve) {
        pane.model->ApproveStartOver("so-1", "SO-CODE");
      } else {
        pane.model->DeclineStartOver();
      }
      pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), row.outcome));
      // Set before the two reads (PANE:250-252).
      EXPECT_EQ(row.answer, pane.model->view().start_over_answer);
      EXPECT_EQ(row.note, pane.model->view().start_over_answer_note);
    }
  }
  // No usable answer (Mac's nil): a failed or strange Completed, and a
  // submission the core did not take. Both still read twice.
  for (const Strange strange :
       {Strange::kFailed, Strange::kCancelled, Strange::kInterrupted,
        Strange::kRetired, Strange::kOtherKind}) {
    SCOPED_TRACE(static_cast<int>(strange));
    OpenPane pane;
    ShowStartOver(pane);
    const size_t before = pane.core.accepted.size();
    pane.model->DeclineStartOver();
    pane.model->OnCompleted(StrangeAnswer(pane.core.Last(), strange));
    EXPECT_EQ(StartOverAnswer::kFailed, pane.model->view().start_over_answer);
    EXPECT_EQ(DecisionNote::kFailed, pane.model->view().start_over_answer_note);
    EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Requests()}),
              pane.SentFrom(before));
  }
  for (const Status status : {Status::kRefused, Status::kBusy}) {
    SCOPED_TRACE(static_cast<int>(status));
    OpenPane pane;
    ShowStartOver(pane);
    const size_t before = pane.core.accepted.size();
    pane.core.answers = {status};
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    EXPECT_EQ(StartOverAnswer::kFailed, pane.model->view().start_over_answer);
    EXPECT_EQ(DecisionNote::kFailed, pane.model->view().start_over_answer_note);
    EXPECT_EQ(std::vector<Sent>{Requests()}, pane.SentFrom(before));
    EXPECT_TRUE(pane.model->view().answering_start_over);
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
    EXPECT_FALSE(pane.model->view().answering_start_over);
  }
}

TEST(DatacorePaneWorkTest, TheAnswerOutlivesTheRequestUntilDismissed) {
  // Mac: PANE:766-770 (a request the next poll no longer lists does not
  // take its message away), :789-805 (only closing the alert clears it).
  OpenPane pane;
  ShowStartOver(pane);
  pane.model->DeclineStartOver();
  pane.model->OnCompleted(
      DecisionAnswer(pane.core.Last(), JO::kDeclinedStartOver));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  EXPECT_FALSE(pane.model->view().start_over.has_value());
  EXPECT_EQ(StartOverAnswer::kDeclined, pane.model->view().start_over_answer);
  pane.model->Tick();
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kNotSignedIn));
  EXPECT_EQ(StartOverAnswer::kDeclined, pane.model->view().start_over_answer);
  const size_t before = pane.core.attempted.size();
  pane.model->DismissStartOverAnswer();
  EXPECT_EQ(StartOverAnswer::kNone, pane.model->view().start_over_answer);
  EXPECT_EQ(DecisionNote::kNone, pane.model->view().start_over_answer_note);
  EXPECT_EQ(before, pane.core.attempted.size());
  // A failed answer's note goes with it.
  ShowStartOver(pane);
  pane.model->ApproveStartOver("so-1", "SO-CODE");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kChanged));
  ASSERT_EQ(DecisionNote::kChanged, pane.model->view().start_over_answer_note);
  pane.model->DismissStartOverAnswer();
  EXPECT_EQ(StartOverAnswer::kNone, pane.model->view().start_over_answer);
  EXPECT_EQ(DecisionNote::kNone, pane.model->view().start_over_answer_note);
}

TEST(DatacorePaneWorkTest, AStartOverAnswerLeavesTheRowsAlone) {
  // Mac: PANE:245-252 touch neither busyRequests nor requestMessage (only
  // decide, :206-213, does); decide checks only busyRequests (:208).
  OpenPane pane;
  ShowStartOver(pane);
  pane.model->Approve("req-1", "ABCD-1234");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kExpired));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed,
                                         {Request("req-1", "ABCD-1234")},
                                         StartOver()));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  ASSERT_EQ(DecisionNote::kExpired, pane.model->view().note);
  const size_t before = pane.core.accepted.size();
  pane.model->DeclineStartOver();
  EXPECT_TRUE(pane.model->view().busy_requests.empty());
  // An ordinary decision while the answer runs is taken (queued after it).
  pane.model->Deny("req-1");
  EXPECT_EQ(std::vector<std::string>{"req-1"},
            pane.model->view().busy_requests);
  pane.model->OnCompleted(
      DecisionAnswer(pane.core.Last(), JO::kDeclinedStartOver));
  EXPECT_EQ(DecisionNote::kExpired, pane.model->view().note);
  EXPECT_EQ(std::vector<std::string>{"req-1"},
            pane.model->view().busy_requests);
  EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Deny("req-1")}),
            pane.SentFrom(before));
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kDenied));
  EXPECT_EQ(DecisionNote::kNone, pane.model->view().note);
  EXPECT_EQ(StartOverAnswer::kDeclined, pane.model->view().start_over_answer);
  // The ordinary decision leaves the start-over answer alone too.
  for (int read = 0; read < 4; ++read) {
    const uint64_t ticket = pane.core.Last();
    if (pane.core.accepted.back().kind == Sent::Kind::kRequests) {
      pane.model->OnCompleted(RequestsAnswer(ticket, RO::kListed));
    } else {
      pane.model->OnCompleted(DevicesAnswer(ticket, DO::kListed));
    }
  }
  EXPECT_EQ((std::vector<Sent>{Deny("so-1"), Deny("req-1"), Requests(),
                               Devices(), Requests(), Devices()}),
            pane.SentFrom(before));
  EXPECT_FALSE(pane.model->view().answering_start_over);
  EXPECT_TRUE(pane.model->view().busy_requests.empty());
  EXPECT_EQ(StartOverAnswer::kDeclined, pane.model->view().start_over_answer);
}

TEST(DatacorePaneWorkTest, AStartOverAnswerTakesItsTurnAroundAHold) {
  // Mac: the cleanup (PANE:276-285) and the answer (:246-248) each guard
  // only their own flag and both go through `work.run` in order.
  {
    // Pressed while held: sent after the Release, before its devices read.
    OpenPane pane;
    ShowStartOver(pane);
    pane.model->Hold([] {});
    ASSERT_TRUE(pane.model->held());
    const size_t before = pane.core.accepted.size();
    pane.model->DeclineStartOver();
    EXPECT_TRUE(pane.model->view().answering_start_over);
    EXPECT_EQ(before, pane.core.accepted.size());
    pane.model->Release();
    EXPECT_EQ(std::vector<Sent>{Deny("so-1")}, pane.SentFrom(before));
  }
  {
    // A hold while answering has its turn after the decision: the two reads
    // are works of their own, run after it (WORK:425-434; PANE:251-252
    // call `run` only once the decision returned). Answering lasts until
    // they answered.
    OpenPane pane;
    ShowStartOver(pane);
    int turns = 0;
    const size_t before = pane.core.accepted.size();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    pane.model->Hold([&turns] { ++turns; });
    EXPECT_EQ(0, turns);
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
    EXPECT_EQ(1, turns);
    EXPECT_EQ(std::vector<Sent>{Approve("so-1", "SO-CODE")},
              pane.SentFrom(before));
    EXPECT_TRUE(pane.model->view().answering_start_over);
    pane.model->Release();
    pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
    EXPECT_TRUE(pane.model->view().answering_start_over);
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
    EXPECT_FALSE(pane.model->view().answering_start_over);
    EXPECT_TRUE(pane.model->view().exclusive_running);
    pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
    EXPECT_FALSE(pane.model->view().exclusive_running);
    EXPECT_EQ((std::vector<Sent>{Approve("so-1", "SO-CODE"), Requests(),
                                 Devices(), Devices()}),
              pane.SentFrom(before));
  }
}

TEST(DatacorePaneWorkTest, TheEndClearsTheStartOverAnswer) {
  // Mac: PANE:334-335 (startOverAnswer cleared), WORK:438-444; a late
  // answer of an ended mount is not taken.
  {
    OpenPane pane;
    ShowStartOver(pane);
    pane.model->DeclineStartOver();
    pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kDenied));
    ASSERT_EQ(StartOverAnswer::kDeclined, pane.model->view().start_over_answer);
    ASSERT_TRUE(pane.model->view().answering_start_over);
    const uint64_t in_flight = pane.core.Last();
    pane.model->OnEnded();
    EXPECT_EQ(PaneView{}, pane.model->view());
    pane.model->OnCompleted(RequestsAnswer(in_flight, RO::kListed));
    EXPECT_EQ(PaneView{}, pane.model->view());
  }
  {
    // An answer in flight is dropped, and nothing is taken after the end.
    OpenPane pane;
    ShowStartOver(pane);
    const size_t sent_before = pane.core.accepted.size();
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    ASSERT_EQ(std::vector<Sent>{Approve("so-1", "SO-CODE")},
              pane.SentFrom(sent_before));
    const uint64_t in_flight = pane.core.Last();
    pane.model->OnEnded();
    const size_t before = pane.core.attempted.size();
    pane.model->OnCompleted(DecisionAnswer(in_flight, JO::kApproved));
    pane.model->ApproveStartOver("so-1", "SO-CODE");
    pane.model->DeclineStartOver();
    pane.model->DismissStartOverAnswer();
    EXPECT_EQ(before, pane.core.attempted.size());
    EXPECT_EQ(PaneView{}, pane.model->view());
  }
}

TEST(DatacorePaneWorkTest, NothingOfAStartOverRequestIsLogged) {
  // Mac logs the outcome only (PANE:249).
  OpenPane pane;
  host_v1::StartOverRequest start_over;
  start_over.join_request_id = "SO-ID-77";
  start_over.name = "SO-NAME-77";
  start_over.platform = "SO-PLAT-77";
  start_over.verification_code = "SO-CODE-77";
  start_over.approvable = true;
  ShowStartOver(pane, start_over);
  pane.model->ApproveStartOver("SO-ID-77", "SO-CODE-77");
  pane.model->OnCompleted(DecisionAnswer(pane.core.Last(), JO::kApproved));
  pane.model->OnCompleted(
      RequestsAnswer(pane.core.Last(), RO::kListed, {}, start_over));
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  pane.model->DeclineStartOver();
  pane.model->OnCompleted(
      DecisionAnswer(pane.core.Last(), JO::kDeclinedStartOver));
  pane.model->OnCompleted(RequestsAnswer(pane.core.Last(), RO::kListed));
  pane.core.answers = {Status::kRefused};
  pane.model->OnCompleted(DevicesAnswer(pane.core.Last(), DO::kListed));
  pane.model->ApproveStartOver("SO-ID-77", "SO-CODE-77");
  const std::vector<std::string>& log = pane.core.log;
  // Mac: PANE:249 ("not sent" for nil).
  EXPECT_NE(log.end(),
            std::find(log.begin(), log.end(), "start-over approval: not sent"));
  EXPECT_NE(log.end(),
            std::find(log.begin(), log.end(), "start-over approval: approved"));
  EXPECT_NE(log.end(), std::find(log.begin(), log.end(),
                                 "start-over decline: declined start over"));
  for (const std::string& line : log) {
    SCOPED_TRACE(line);
    for (const char* secret :
         {"SO-ID-77", "SO-NAME-77", "SO-PLAT-77", "SO-CODE-77", kStore}) {
      EXPECT_EQ(std::string::npos, line.find(secret));
    }
  }
}

}  // namespace
}  // namespace phi_datacore::sync
