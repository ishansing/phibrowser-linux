// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The runtime adapter kernel of datacore/: datacore/runtime/
// against a FakeCoreApi that answers what each test scripts and records
// every call with its bytes. The contract is the data core's phi_core.h
// (DC = the lock's source, include/phi_core.h) and phi_host.proto; the
// answers to effects nobody handles are Swift's Effect.declined()
// (DC bindings/swift/Sources/PhiDataCore/AccountSession.swift). The real
// core is driven by data_core_runtime_unittest.cc.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <latch>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/fake_core_api.h"
#include "datacore/runtime/mount.h"
#include "gtest/gtest.h"

namespace phi_datacore::runtime {
namespace {

using host_v1::Effect;
using host_v1::EffectCompletion;
using host_v1::EffectToken;
using host_v1::Encode;
using host_v1::Event;
using host_v1::Submission;

using Call = FakeCoreApi::Call;
using PumpResult = Mount::PumpResult;
using JoinStatus = Mount::JoinStatus;

constexpr uint64_t kHandle = 7;  // FakeCoreApi's default handle.

template <size_t I, class Member>
Event MakeEvent(Member member) {
  Event event;
  event.kind.emplace<I>(std::move(member));
  return event;
}

Event ClosedEvent(host_v1::CloseReport report) {
  host_v1::Closed closed;
  closed.report = report;
  return MakeEvent<Event::kClosed>(closed);
}

FakeCoreApi::Answer Polled(const Event& event) {
  return {CoreStatus::kOk, Encode(event)};
}

EffectToken Token(uint64_t serial) {
  EffectToken token;
  token.mount = 3;
  token.serial = serial;
  return token;
}

host_v1::OpenRequest Request() {
  host_v1::OpenRequest request;
  request.backend_identity = "backend";
  request.account_storage_id = "account";
  request.control_directory = "/accounts/a";
  request.data_file = "data.sqlite";
  request.no_legacy_source = true;
  return request;
}

Submission ReadSpaces() {
  Submission submission;
  submission.work.emplace<Submission::kRead>().family =
      host_v1::Family::kSpaces;
  return submission;
}

// A sink that records each call as the Event it was given (the member
// put back at the index of the Event member the method stands for), so
// that a test compares what arrived with what was scripted.
class RecordingSink : public EventSink {
 public:
  struct Entry {
    std::string method;
    Event event;
    bool operator==(const Entry&) const = default;
  };

  void OnMountReady(const host_v1::MountReady& v) override {
    Add("OnMountReady", MakeEvent<Event::kMountReady>(v));
  }
  void OnMountRetrying(const host_v1::MountRetrying& v) override {
    Add("OnMountRetrying", MakeEvent<Event::kMountRetrying>(v));
  }
  void OnMountUnavailable(const host_v1::MountUnavailable& v) override {
    Add("OnMountUnavailable", MakeEvent<Event::kMountUnavailable>(v));
  }
  void OnVerificationProgress(const host_v1::ScanProgress& v) override {
    Add("OnVerificationProgress", MakeEvent<Event::kVerification>(v));
  }
  void OnClosingProgress(const host_v1::ScanProgress& v) override {
    Add("OnClosingProgress", MakeEvent<Event::kClosing>(v));
  }
  void OnCompleted(const host_v1::Completed& v) override {
    Add("OnCompleted", MakeEvent<Event::kCompleted>(v));
  }
  void OnChanged(const host_v1::Changed& v) override {
    Add("OnChanged", MakeEvent<Event::kChanged>(v));
  }
  void OnPinScopeApplied(const host_v1::PinScopeApplied& v) override {
    Add("OnPinScopeApplied", MakeEvent<Event::kPinScopeApplied>(v));
  }
  void OnSyncStatus(const host_v1::SyncStatusChanged& v) override {
    Add("OnSyncStatus", MakeEvent<Event::kSync>(v));
  }
  void OnSyncReport(const host_v1::SyncReport& v) override {
    Add("OnSyncReport", MakeEvent<Event::kSyncReport>(v));
  }
  void OnStreamClosed(const host_v1::StreamClosed& v) override {
    Add("OnStreamClosed", MakeEvent<Event::kStreamClosed>(v));
  }
  void OnChromiumInvalidation(const host_v1::ChromiumInvalidation& v) override {
    Add("OnChromiumInvalidation", MakeEvent<Event::kChromiumInvalidation>(v));
  }
  void OnChromiumKeysChanged() override {
    Add("OnChromiumKeysChanged",
        MakeEvent<Event::kChromiumKeysChanged>(host_v1::Empty()));
  }
  void OnStartOverNotice() override {
    Add("OnStartOverNotice",
        MakeEvent<Event::kStartOverNotice>(host_v1::Empty()));
  }
  void OnMigrationSession(const host_v1::MigrationStatus& v) override {
    Add("OnMigrationSession", MakeEvent<Event::kMigrationSession>(v));
  }
  void OnEnded(const EndReport& end) override { ends.push_back(end); }
  void OnEffectAnswerFailed(const EffectToken& token,
                            CoreStatus status) override {
    answer_failures.emplace_back(token, status);
  }

  void Add(const char* method, Event event) {
    entries.push_back({method, std::move(event)});
  }

  std::vector<Entry> entries;
  std::vector<EndReport> ends;
  std::vector<std::pair<EffectToken, CoreStatus>> answer_failures;
};

// A fixture with a fake core, a recording sink and a mount opened on them.
class MountTest : public testing::Test {
 protected:
  void OpenMount(Handlers handlers = {}) {
    Mount::OpenResult opened = Mount::Open(api_, Request(), sink_, handlers);
    ASSERT_EQ(CoreStatus::kOk, opened.status);
    ASSERT_NE(nullptr, opened.mount);
    mount_ = std::move(opened.mount);
  }

  // Scripts |event| as the next poll answer and pumps once.
  PumpResult PumpEvent(const Event& event) {
    api_.QueuePoll(Polled(event));
    return mount_->PumpOnce(0);
  }

  FakeCoreApi api_;
  RecordingSink sink_;
  std::unique_ptr<Mount> mount_;
};

// ---- The fake ------------------------------------------------------

TEST(FakeCoreApiTest, AnswersWhatIsScriptedAndRecordsEachCall) {
  FakeCoreApi api;
  api.QueuePoll({CoreStatus::kOk, "event"});
  api.SetStatus("Submit", CoreStatus::kBusy);
  std::string out = "stale";
  EXPECT_EQ(CoreStatus::kOk, api.Poll(kHandle, 25, &out));
  EXPECT_EQ("event", out);
  EXPECT_EQ(CoreStatus::kOk, api.Poll(kHandle, 0, &out));
  EXPECT_EQ("", out);  // Nothing queued: nothing arrived.
  uint64_t ticket = 0;
  EXPECT_EQ(CoreStatus::kBusy, api.Submit(kHandle, "work", &ticket));
  EXPECT_EQ(0u, ticket);
  EXPECT_EQ((std::vector<Call>{{"Poll", kHandle, "", 25},
                               {"Poll", kHandle, "", 0},
                               {"Submit", kHandle, "work", 0}}),
            api.calls());
}

// ---- Open and PumpOnce -----------------------------------------

TEST_F(MountTest, OpenSendsTheEncodedRequest) {
  OpenMount();
  ASSERT_EQ(1u, api_.calls().size());
  EXPECT_EQ((Call{"Open", 0, Encode(Request()), 0}), api_.calls()[0]);
  // The field the empty-account activation needs is on the wire
  // (OpenRequest.no_legacy_source = 5, varint 1).
  EXPECT_NE(std::string::npos, api_.calls()[0].bytes.find("\x28\x01"));
}

TEST_F(MountTest, OpenPassesTheCoresRefusalOnWithoutAMount) {
  for (CoreStatus status :
       {CoreStatus::kInvalidArgument, CoreStatus::kExhausted}) {
    FakeCoreApi api;
    api.SetStatus("Open", status);
    Mount::OpenResult opened = Mount::Open(api, Request(), sink_, {});
    EXPECT_EQ(status, opened.status);
    EXPECT_EQ(nullptr, opened.mount);
  }
}

TEST_F(MountTest, AnEmptyPollIsIdleAndPassesTheWaitOn) {
  OpenMount();
  EXPECT_EQ(PumpResult::kIdle, mount_->PumpOnce(500));
  EXPECT_EQ((std::vector<Call>{{"Poll", kHandle, "", 500}}),
            api_.CallsOf("Poll"));
}

TEST_F(MountTest, AnEventIsHandedOn) {
  OpenMount();
  host_v1::MountReady ready;
  ready.store = std::string(16, 's');
  EXPECT_EQ(PumpResult::kEvent,
            PumpEvent(MakeEvent<Event::kMountReady>(ready)));
}

TEST_F(MountTest, AfterClosedThePumpNeverPollsAgain) {
  OpenMount();
  EXPECT_EQ(PumpResult::kEnded,
            PumpEvent(ClosedEvent(host_v1::CloseReport::kClean)));
  // The core answers an ended worker's poll at once (DC lib.rs, poll):
  // a pump that kept polling would spin.
  EXPECT_EQ(PumpResult::kEnded, mount_->PumpOnce(500));
  EXPECT_EQ(PumpResult::kEnded, mount_->PumpOnce(500));
  EXPECT_EQ(1u, api_.CallsOf("Poll").size());
}

TEST_F(MountTest, AFailedPollEndsThePump) {
  OpenMount();
  api_.QueuePoll({CoreStatus::kInvalidHandle, ""});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_EQ(1u, api_.CallsOf("Poll").size());
}

TEST_F(MountTest, BytesThatAreNoEventEndThePump) {
  OpenMount();
  // Field 2047, which no message of the schema has.
  api_.QueuePoll({CoreStatus::kOk, "\xF8\x7F\x01"});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_EQ(1u, api_.CallsOf("Poll").size());
  EXPECT_TRUE(sink_.entries.empty());
}

// The end says which message of the core was refused,
// by its size only, so that the host can log why the mount ended.
TEST_F(MountTest, AMessageOverTheLimitEndsWithItsSize) {
  OpenMount();
  api_.QueuePoll(
      {CoreStatus::kOk, std::string(host_v1::kMaxMessageBytes + 1, '\0')});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  ASSERT_EQ(1u, sink_.ends.size());
  EXPECT_EQ(EndReport::Refused::kTooLarge, sink_.ends[0].refused);
  EXPECT_EQ(host_v1::kMaxMessageBytes + 1, sink_.ends[0].refused_bytes);
  EXPECT_EQ(std::nullopt, sink_.ends[0].report);
}

TEST_F(MountTest, AMessageThatDoesNotDecodeEndsWithItsSize) {
  OpenMount();
  api_.QueuePoll({CoreStatus::kOk, "\xF8\x7F\x01"});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  ASSERT_EQ(1u, sink_.ends.size());
  EXPECT_EQ(EndReport::Refused::kNotDecoded, sink_.ends[0].refused);
  EXPECT_EQ(3u, sink_.ends[0].refused_bytes);
}

TEST_F(MountTest, AMessageAtTheLimitIsNotRefusedForItsSize) {
  OpenMount();
  // Exactly the limit: refused only because it is no event.
  api_.QueuePoll(
      {CoreStatus::kOk, std::string(host_v1::kMaxMessageBytes, '\0')});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  ASSERT_EQ(1u, sink_.ends.size());
  EXPECT_EQ(EndReport::Refused::kNotDecoded, sink_.ends[0].refused);
  EXPECT_EQ(host_v1::kMaxMessageBytes, sink_.ends[0].refused_bytes);
}

TEST_F(MountTest, ARefusedPollRefusedNoMessage) {
  OpenMount();
  api_.QueuePoll({CoreStatus::kInvalidHandle, ""});
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  ASSERT_EQ(1u, sink_.ends.size());
  EXPECT_EQ(EndReport::Refused::kNone, sink_.ends[0].refused);
  EXPECT_EQ(0u, sink_.ends[0].refused_bytes);
}

TEST_F(MountTest, AJoinAnswerOverTheLimitEndsWithItsSize) {
  OpenMount();
  api_.QueueJoin(
      {CoreStatus::kOk, std::string(host_v1::kMaxMessageBytes + 2, '\0')});
  EXPECT_EQ(JoinStatus::kFailed, mount_->JoinClose(0));
  ASSERT_EQ(1u, sink_.ends.size());
  EXPECT_EQ(EndReport::Refused::kTooLarge, sink_.ends[0].refused);
  EXPECT_EQ(host_v1::kMaxMessageBytes + 2, sink_.ends[0].refused_bytes);
}

// An event with no kind cannot come from a poll (its bytes would be none,
// which is "nothing arrived"), but a JoinResult can carry one: the join's
// answer is then no answer of this schema, and nothing of it is handed on.
TEST_F(MountTest, AJoinedEventWithNoKindFailsTheJoin) {
  OpenMount();
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kClean;
  joined.undelivered = {ClosedEvent(host_v1::CloseReport::kClean), Event()};
  const std::string bytes = Encode(joined);
  api_.QueueJoin({CoreStatus::kOk, bytes});
  EXPECT_EQ(JoinStatus::kFailed, mount_->JoinClose(0));
  EXPECT_TRUE(sink_.entries.empty());
  EXPECT_EQ(
      (std::vector<EndReport>{{false, std::nullopt,
                               EndReport::Refused::kNotDecoded, bytes.size()}}),
      sink_.ends);
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_TRUE(api_.CallsOf("Poll").empty());
}

// ---- Dispatch ----------------------------------------------------

struct Route {
  const char* method;
  Event event;
};

std::vector<Route> Routes() {
  std::vector<Route> routes;
  {
    host_v1::MountReady v;
    v.store = std::string(16, 's');
    v.revision = 3;
    routes.push_back({"OnMountReady", MakeEvent<Event::kMountReady>(v)});
  }
  {
    host_v1::MountRetrying v;
    v.attempt = 2;
    v.delay_ms = 5000;
    v.cause = host_v1::Incomplete::kBusy;
    routes.push_back({"OnMountRetrying", MakeEvent<Event::kMountRetrying>(v)});
  }
  {
    host_v1::MountUnavailable v;
    v.failure = host_v1::MountFailure::kNotActivated;
    routes.push_back(
        {"OnMountUnavailable", MakeEvent<Event::kMountUnavailable>(v)});
  }
  {
    host_v1::ScanProgress v;
    v.attempt = 1;
    v.stage = host_v1::ScanStage::kTableStarted;
    v.table = 4;
    routes.push_back(
        {"OnVerificationProgress", MakeEvent<Event::kVerification>(v)});
  }
  {
    host_v1::Completed v;
    v.ticket = 9;
    v.result.emplace<host_v1::Completed::kOutcome>().revision = 6;
    routes.push_back({"OnCompleted", MakeEvent<Event::kCompleted>(v)});
  }
  {
    host_v1::ScanProgress v;
    v.attempt = 2;
    v.stage = host_v1::ScanStage::kRowScanned;
    v.rows = 40;
    routes.push_back({"OnClosingProgress", MakeEvent<Event::kClosing>(v)});
  }
  {
    host_v1::Changed v;
    v.revision = 5;
    v.families.push_back({host_v1::Family::kPins});
    routes.push_back({"OnChanged", MakeEvent<Event::kChanged>(v)});
  }
  {
    host_v1::SyncStatusChanged v;
    v.status = host_v1::SyncStatus::kWaiting;
    routes.push_back({"OnSyncStatus", MakeEvent<Event::kSync>(v)});
  }
  {
    host_v1::StreamClosed v;
    v.stream = Token(4);
    routes.push_back({"OnStreamClosed", MakeEvent<Event::kStreamClosed>(v)});
  }
  {
    host_v1::ChromiumInvalidation v;
    v.hints.emplace<host_v1::ChromiumInvalidation::kCatchUp>().user_initiated =
        true;
    routes.push_back(
        {"OnChromiumInvalidation", MakeEvent<Event::kChromiumInvalidation>(v)});
  }
  {
    host_v1::PinScopeApplied v;
    v.operation = std::string(16, 'o');
    v.revision = 8;
    routes.push_back(
        {"OnPinScopeApplied", MakeEvent<Event::kPinScopeApplied>(v)});
  }
  routes.push_back({"OnChromiumKeysChanged",
                    MakeEvent<Event::kChromiumKeysChanged>(host_v1::Empty())});
  {
    host_v1::SyncReport v;
    v.failed_rounds = 3;
    v.round_running = true;
    routes.push_back({"OnSyncReport", MakeEvent<Event::kSyncReport>(v)});
  }
  {
    host_v1::MigrationStatus v;
    v.authority = host_v1::MigrationAuthority::kCore;
    v.legacy_source = true;
    routes.push_back(
        {"OnMigrationSession", MakeEvent<Event::kMigrationSession>(v)});
  }
  routes.push_back({"OnStartOverNotice",
                    MakeEvent<Event::kStartOverNotice>(host_v1::Empty())});
  return routes;
}

// Fifteen members of Event go to their own sink method (the other two,
// closed and effect, are below), each with its content, and to no other.
TEST(MountDispatchTest, EachEventMemberReachesItsOwnSinkMethod) {
  const std::vector<Route> routes = Routes();
  ASSERT_EQ(15u, routes.size());
  for (const Route& route : routes) {
    SCOPED_TRACE(route.method);
    FakeCoreApi api;
    RecordingSink sink;
    Mount::OpenResult opened = Mount::Open(api, Request(), sink, {});
    ASSERT_NE(nullptr, opened.mount);
    api.QueuePoll(Polled(route.event));
    EXPECT_EQ(PumpResult::kEvent, opened.mount->PumpOnce(0));
    EXPECT_EQ((std::vector<RecordingSink::Entry>{{route.method, route.event}}),
              sink.entries);
    EXPECT_TRUE(sink.ends.empty());
  }
}

TEST_F(MountTest, ClosedReachesOnlyOnEnded) {
  OpenMount();
  EXPECT_EQ(PumpResult::kEnded,
            PumpEvent(ClosedEvent(host_v1::CloseReport::kUnclean)));
  EXPECT_TRUE(sink_.entries.empty());
  EXPECT_EQ((std::vector<EndReport>{{false, host_v1::CloseReport::kUnclean}}),
            sink_.ends);
}

TEST_F(MountTest, EventsArriveInTheOrderTheCoreGaveThem) {
  OpenMount();
  const std::vector<Route> routes = Routes();
  // A command's Changed comes before its Completed, and PinScopeApplied
  // follows the Changed of the Pins (phi_host.proto, Event).
  std::vector<RecordingSink::Entry> expected;
  for (const char* method : {"OnChanged", "OnCompleted", "OnPinScopeApplied"}) {
    for (const Route& route : routes) {
      if (std::string(route.method) == method) {
        api_.QueuePoll(Polled(route.event));
        expected.push_back({route.method, route.event});
      }
    }
  }
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(PumpResult::kEvent, mount_->PumpOnce(0));
  }
  EXPECT_EQ(expected, sink_.entries);
}

TEST_F(MountTest, VerificationAndClosingProgressAreToldApart) {
  OpenMount();
  host_v1::ScanProgress progress;
  progress.attempt = 1;
  PumpEvent(MakeEvent<Event::kVerification>(progress));
  PumpEvent(MakeEvent<Event::kClosing>(progress));
  ASSERT_EQ(2u, sink_.entries.size());
  EXPECT_EQ("OnVerificationProgress", sink_.entries[0].method);
  EXPECT_EQ("OnClosingProgress", sink_.entries[1].method);
}

// ---- Submit, tickets, Cancel ---------------------------------------

TEST(PlanIdsTest, AnswersTheDecodedPlannedIds) {
  FakeCoreApi api;
  host_v1::PlannedIds planned;
  planned.kind.emplace<host_v1::PlannedIds::kCreated>().ids = {"a", "b"};
  api.planned = Encode(planned);
  Submission execute;
  execute.work.emplace<Submission::kExecute>().store = "store";
  const PlanResult result = PlanIds(api, execute);
  EXPECT_EQ(CoreStatus::kOk, result.status);
  EXPECT_EQ(std::optional<host_v1::PlannedIds>(planned), result.ids);
  ASSERT_EQ(1u, api.calls().size());
  EXPECT_EQ(Encode(execute), api.calls()[0].bytes);
}

TEST(PlanIdsTest, ARefusalComesBackWithoutIds) {
  FakeCoreApi api;
  api.SetStatus("PlannedIds", CoreStatus::kInvalidArgument);
  Submission query;
  query.work.emplace<Submission::kReceipt>().operation = "op";
  const PlanResult result = PlanIds(api, query);
  EXPECT_EQ(CoreStatus::kInvalidArgument, result.status);
  EXPECT_FALSE(result.ids.has_value());
}

TEST_F(MountTest, SubmitSendsTheEncodedSubmissionAndReturnsItsTicket) {
  OpenMount();
  const Mount::SubmitResult result = mount_->Submit(ReadSpaces());
  EXPECT_EQ(CoreStatus::kOk, result.status);
  EXPECT_EQ(1u, result.ticket);
  EXPECT_EQ((std::vector<Call>{{"Submit", kHandle, Encode(ReadSpaces()), 0}}),
            api_.CallsOf("Submit"));
  EXPECT_EQ(2u, mount_->Submit(ReadSpaces()).ticket);
}

TEST_F(MountTest, SubmitPassesTheCoresRefusalOnWithoutATicket) {
  OpenMount();
  for (CoreStatus status :
       {CoreStatus::kNotMounted, CoreStatus::kBusy, CoreStatus::kRetired,
        CoreStatus::kPoisoned, CoreStatus::kInvalidPayload,
        CoreStatus::kInvalidHandle}) {
    api_.SetStatus("Submit", status);
    const Mount::SubmitResult result = mount_->Submit(ReadSpaces());
    EXPECT_EQ(status, result.status);
    EXPECT_EQ(0u, result.ticket);
  }
}

TEST_F(MountTest, ASubmissionWithoutWorkIsRefusedWithoutACall) {
  OpenMount();
  const Mount::SubmitResult result = mount_->Submit(Submission());
  EXPECT_EQ(CoreStatus::kInvalidArgument, result.status);
  EXPECT_EQ(0u, result.ticket);
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
}

TEST_F(MountTest, AnEnumValueOutOfItsEnumIsRefusedWithoutACall) {
  OpenMount();
  // Encode writes it as it is (host_v1.h); the core would refuse it.
  Submission submission;
  submission.work.emplace<Submission::kRead>().family =
      static_cast<host_v1::Family>(9999);
  EXPECT_EQ(CoreStatus::kInvalidArgument, mount_->Submit(submission).status);
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
  EXPECT_EQ(CoreStatus::kInvalidArgument, PlanIds(api_, submission).status);
  EXPECT_TRUE(api_.CallsOf("PlannedIds").empty());
}

TEST_F(MountTest, CancelWritesWhetherTheWorkWillNeverRun) {
  OpenMount();
  bool cancelled = false;
  api_.cancelled = true;
  EXPECT_EQ(CoreStatus::kOk, mount_->Cancel(4, &cancelled));
  EXPECT_TRUE(cancelled);
  api_.cancelled = false;
  EXPECT_EQ(CoreStatus::kOk, mount_->Cancel(5, &cancelled));
  EXPECT_FALSE(cancelled);
  EXPECT_EQ((std::vector<Call>{{"Cancel", kHandle, "", 4},
                               {"Cancel", kHandle, "", 5}}),
            api_.CallsOf("Cancel"));
  EXPECT_EQ(CoreStatus::kOk, mount_->CancelMount());
  EXPECT_EQ(1u, api_.CallsOf("CancelMount").size());
}

// The kernel keeps no ticket table: a Completed that the pump takes while
// Submit has not returned yet (here: from inside the core's submit call)
// reaches the sink with its ticket all the same.
TEST_F(MountTest, ACompletionBeforeSubmitReturnedReachesTheSink) {
  OpenMount();
  host_v1::Completed completed;
  completed.ticket = 1;
  completed.result.emplace<host_v1::Completed::kCancelled>();
  api_.QueuePoll(Polled(MakeEvent<Event::kCompleted>(completed)));
  Mount* mount = mount_.get();
  api_.on_submit = [mount] {
    EXPECT_EQ(PumpResult::kEvent, mount->PumpOnce(0));
  };
  const Mount::SubmitResult result = mount_->Submit(ReadSpaces());
  EXPECT_EQ(1u, result.ticket);
  EXPECT_EQ((std::vector<RecordingSink::Entry>{
                {"OnCompleted", MakeEvent<Event::kCompleted>(completed)}}),
            sink_.entries);
}

// ---- Effects -----------------------------------------------------

struct DefaultAnswer {
  const char* kind;
  Effect effect;
  EffectCompletion answer;
};

// Every kind of effect, with the answer the kernel gives when no handler
// takes it, written field by field (Swift Effect.declined();
// phi_host.proto, EffectCompletion).
std::vector<DefaultAnswer> DefaultAnswers() {
  std::vector<DefaultAnswer> rows;
  auto row = [&rows](const char* kind, Effect effect) -> EffectCompletion& {
    effect.token = Token(rows.size() + 1);
    EffectCompletion answer;
    answer.token = effect.token;
    rows.push_back({kind, std::move(effect), std::move(answer)});
    return rows.back().answer;
  };
  Effect e;
  e.kind.emplace<Effect::kObserveSpace>().space = "s";
  row("observe_space", e)
      .result.emplace<EffectCompletion::kSpaceObserved>()
      .kind.emplace<host_v1::SpaceObserved::kUnavailable>();
  e.kind.emplace<Effect::kHideSpace>().space = "s";
  row("hide_space", e)
      .result.emplace<EffectCompletion::kSpaceHidden>()
      .outcome = host_v1::SpaceHideOutcome::kUnknown;
  e.kind.emplace<Effect::kReadDeviceKey>();
  row("read_device_key", e)
      .result.emplace<EffectCompletion::kDeviceKeyUnavailable>();
  e.kind.emplace<Effect::kHttp>().path = "/p";
  row("http", e)
      .result.emplace<EffectCompletion::kHttp>()
      .kind.emplace<host_v1::HttpAnswer::kNoResponse>();
  e.kind.emplace<Effect::kObserveProfiles>();
  row("observe_profiles", e)
      .result.emplace<EffectCompletion::kProfiles>()
      .kind.emplace<host_v1::NativeProfileList::kUnavailable>();
  e.kind.emplace<Effect::kCreateDeviceKey>();
  row("create_device_key", e)
      .result.emplace<EffectCompletion::kDeviceKeyUnavailable>();
  e.kind.emplace<Effect::kCheckProfileNames>().excluding = "x";
  row("check_profile_names", e)
      .result.emplace<EffectCompletion::kProfileNames>()
      .kind.emplace<host_v1::ProfileNamesChecked::kUnavailable>();
  e.kind.emplace<Effect::kCreateProfile>().name = "n";
  row("create_profile", e)
      .result.emplace<EffectCompletion::kProfileCreation>()
      .kind.emplace<host_v1::ProfileCreation::kUnresolved>();
  e.kind.emplace<Effect::kCompareProfileNames>().name = "n";
  row("compare_profile_names", e)
      .result.emplace<EffectCompletion::kProfileNamesCompared>()
      .kind.emplace<host_v1::ProfileNamesCompared::kUnavailable>();
  e.kind.emplace<Effect::kRenameProfile>().name = "n";
  row("rename_profile", e)
      .result.emplace<EffectCompletion::kProfileRenamed>()
      .kind.emplace<host_v1::ProfileRenamed::kUnresolved>();
  e.kind.emplace<Effect::kObserveProfile>().profile = "p";
  row("observe_profile", e)
      .result.emplace<EffectCompletion::kProfileObserved>()
      .kind.emplace<host_v1::ProfileObserved::kUnavailable>();
  e.kind.emplace<Effect::kDeleteProfile>().profile = "p";
  row("delete_profile", e)
      .result.emplace<EffectCompletion::kProfileDeleted>()
      .outcome = host_v1::ProfileDeletionOutcome::kUnknown;
  e.kind.emplace<Effect::kOpenInvalidationStream>().path = "/s";
  row("open_invalidation_stream", e)
      .result.emplace<EffectCompletion::kStreamOpened>()
      .kind.emplace<host_v1::StreamOpened::kNoResponse>();
  e.kind.emplace<Effect::kQuiesceSync>().reference = "r";
  row("quiesce_sync", e)
      .result.emplace<EffectCompletion::kSyncQuiesced>()
      .quiesced = false;
  e.kind.emplace<Effect::kSyncArtifacts>().reference = "r";
  row("sync_artifacts", e)
      .result.emplace<EffectCompletion::kSyncArtifacts>()
      .available = false;
  e.kind.emplace<Effect::kDeviceKeyRotation>().reference = "r";
  row("device_key_rotation", e)
      .result.emplace<EffectCompletion::kDeviceKeyRotation>()
      .result = host_v1::DeviceKeyRotationResult::kUnavailable;
  e.kind.emplace<Effect::kDeviceKeyRemoval>().reference = "r";
  row("device_key_removal", e)
      .result.emplace<EffectCompletion::kDeviceKeyRemoval>()
      .available = false;
  e.kind.emplace<Effect::kRemoveAccountData>().reference = "r";
  row("remove_account_data", e)
      .result.emplace<EffectCompletion::kAccountDataRemoval>()
      .accepted = false;
  return rows;
}

TEST(MountEffectTest, EveryKindWithoutAHandlerGetsItsDefaultAnswer) {
  const std::vector<DefaultAnswer> rows = DefaultAnswers();
  ASSERT_EQ(18u, rows.size());
  for (const DefaultAnswer& row : rows) {
    SCOPED_TRACE(row.kind);
    FakeCoreApi api;
    RecordingSink sink;
    Mount::OpenResult opened = Mount::Open(api, Request(), sink, {});
    ASSERT_NE(nullptr, opened.mount);
    api.QueuePoll(Polled(MakeEvent<Event::kEffect>(row.effect)));
    EXPECT_EQ(PumpResult::kEvent, opened.mount->PumpOnce(0));
    EXPECT_EQ(
        (std::vector<Call>{{"CompleteEffect", kHandle, Encode(row.answer), 0}}),
        api.CallsOf("CompleteEffect"));
    EXPECT_TRUE(sink.answer_failures.empty());
    // The same answer is public, for a handler that cannot help.
    EXPECT_EQ(row.answer, Declined(row.effect));
  }
}

TEST_F(MountTest, AnEffectReachesNoSinkMethod) {
  OpenMount();
  Effect effect;
  effect.token = Token(1);
  effect.kind.emplace<Effect::kObserveSpace>().space = "s";
  EXPECT_EQ(PumpResult::kEvent, PumpEvent(MakeEvent<Event::kEffect>(effect)));
  EXPECT_TRUE(sink_.entries.empty());
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
}

TEST_F(MountTest, AnEffectWithNoKindIsDeclinedAndTheRefusalReported) {
  OpenMount();
  api_.SetStatus("CompleteEffect", CoreStatus::kInvalidArgument);
  Effect effect;
  effect.token = Token(2);
  EXPECT_EQ(PumpResult::kEvent, PumpEvent(MakeEvent<Event::kEffect>(effect)));
  EffectCompletion expected;
  expected.token = Token(2);
  expected.result.emplace<EffectCompletion::kSpaceObserved>()
      .kind.emplace<host_v1::SpaceObserved::kUnavailable>();
  EXPECT_EQ(
      (std::vector<Call>{{"CompleteEffect", kHandle, Encode(expected), 0}}),
      api_.CallsOf("CompleteEffect"));
  ASSERT_EQ(1u, sink_.answer_failures.size());
  EXPECT_EQ(Token(2), sink_.answer_failures[0].first);
  EXPECT_EQ(CoreStatus::kInvalidArgument, sink_.answer_failures[0].second);
}

// A Spaces handler that keeps each reply to answer later.
class KeepingSpaces : public SpaceEffects {
 public:
  void ObserveSpace(const EffectToken& token,
                    const host_v1::ObserveSpace& effect,
                    EffectReply reply) override {
    observed.emplace_back(token, effect.space);
    replies.push_back(reply);
  }
  void HideSpace(const EffectToken& token,
                 const host_v1::HideSpace& effect,
                 EffectReply reply) override {
    hidden.emplace_back(token, effect.space);
    replies.push_back(reply);
  }
  std::vector<std::pair<EffectToken, std::string>> observed;
  std::vector<std::pair<EffectToken, std::string>> hidden;
  std::vector<EffectReply> replies;
};

TEST_F(MountTest, AHandlerGetsItsEffectAndAnswersLater) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  Effect effect;
  effect.token = Token(5);
  effect.kind.emplace<Effect::kHideSpace>().space = "s2";
  EXPECT_EQ(PumpResult::kEvent, PumpEvent(MakeEvent<Event::kEffect>(effect)));
  EXPECT_EQ(
      (std::vector<std::pair<EffectToken, std::string>>{{Token(5), "s2"}}),
      spaces.hidden);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_EQ(PumpResult::kIdle, mount_->PumpOnce(0));

  EffectResult hidden;
  hidden.emplace<EffectCompletion::kSpaceHidden>().outcome =
      host_v1::SpaceHideOutcome::kHidden;
  ASSERT_EQ(1u, spaces.replies.size());
  EXPECT_EQ(Token(5), spaces.replies[0].token());
  EXPECT_EQ(CoreStatus::kOk, spaces.replies[0].Answer(hidden));
  EffectCompletion expected;
  expected.token = Token(5);
  expected.result = hidden;
  EXPECT_EQ(
      (std::vector<Call>{{"CompleteEffect", kHandle, Encode(expected), 0}}),
      api_.CallsOf("CompleteEffect"));
}

TEST_F(MountTest, ARefusedAnswerComesBackToItsCallerOnce) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  Effect effect;
  effect.token = Token(6);
  effect.kind.emplace<Effect::kObserveSpace>().space = "s";
  PumpEvent(MakeEvent<Event::kEffect>(effect));
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  EffectResult unavailable;
  unavailable.emplace<EffectCompletion::kSpaceObserved>()
      .kind.emplace<host_v1::SpaceObserved::kUnavailable>();
  ASSERT_EQ(1u, spaces.replies.size());
  EXPECT_EQ(CoreStatus::kUnknownEffect, spaces.replies[0].Answer(unavailable));
  // No retry: one call. A handler's answer is the handler's to report
  // (the sink is told only of the kernel's own answers).
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_TRUE(sink_.answer_failures.empty());
}

TEST_F(MountTest, AnUnsetAnswerIsRefusedWithoutACall) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  Effect effect;
  effect.token = Token(7);
  effect.kind.emplace<Effect::kObserveSpace>().space = "s";
  PumpEvent(MakeEvent<Event::kEffect>(effect));
  ASSERT_EQ(1u, spaces.replies.size());
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            spaces.replies[0].Answer(EffectResult()));
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            mount_->CompleteEffect(EffectCompletion()));
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

TEST_F(MountTest, AFamilyWithoutAHandlerIsDeclinedBesideOneWithAHandler) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  Effect effect;
  effect.token = Token(8);
  effect.kind.emplace<Effect::kObserveProfiles>();
  PumpEvent(MakeEvent<Event::kEffect>(effect));
  EXPECT_TRUE(spaces.observed.empty());
  EXPECT_TRUE(spaces.hidden.empty());
  ASSERT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_EQ(Encode(Declined(effect)), api_.CallsOf("CompleteEffect")[0].bytes);
}

TEST_F(MountTest, CompleteEffectSendsTheAnswerAsGiven) {
  OpenMount();
  EffectCompletion completion;
  completion.token = Token(9);
  completion.result.emplace<EffectCompletion::kSpaceHidden>().outcome =
      host_v1::SpaceHideOutcome::kNotHidden;
  EXPECT_EQ(CoreStatus::kOk, mount_->CompleteEffect(completion));
  EXPECT_EQ(
      (std::vector<Call>{{"CompleteEffect", kHandle, Encode(completion), 0}}),
      api_.CallsOf("CompleteEffect"));
}

// ---- Close -------------------------------------------------------

TEST_F(MountTest, BeginClosePassesTheDeadlineOnAsGiven) {
  OpenMount();
  EXPECT_EQ(CoreStatus::kOk, mount_->BeginClose(1500));
  EXPECT_EQ((std::vector<Call>{{"BeginClose", kHandle, "", 1500}}),
            api_.CallsOf("BeginClose"));
}

// phi_core.h does not say what a second
// begin_close does; the core keeps the first deadline and answers OK (DC
// crates/phi-runtime/src/lib.rs, begin_close: "if !shared.stopping"), or
// INVALID_HANDLE once joined. The kernel asks once and does not depend on
// it: a later call returns what the first one answered.
TEST_F(MountTest, ASecondBeginCloseIsNotSentAndReturnsTheFirstAnswer) {
  OpenMount();
  EXPECT_EQ(CoreStatus::kOk, mount_->BeginClose(1500));
  EXPECT_EQ(CoreStatus::kOk, mount_->BeginClose(0));
  EXPECT_EQ((std::vector<Call>{{"BeginClose", kHandle, "", 1500}}),
            api_.CallsOf("BeginClose"));
}

TEST_F(MountTest, ASecondBeginCloseReturnsTheFirstRefusal) {
  OpenMount();
  api_.SetStatus("BeginClose", CoreStatus::kInvalidHandle);
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->BeginClose(0));
  api_.SetStatus("BeginClose", CoreStatus::kOk);
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->BeginClose(0));
  EXPECT_EQ(1u, api_.CallsOf("BeginClose").size());
}

// A core for two threads that counts begin_close (FakeCoreApi is for one
// thread only); every other call answers OK with nothing.
class CloseCountingCore final : public CoreApi {
 public:
  CoreStatus Info(std::string*) override { return CoreStatus::kOk; }
  CoreStatus PlannedIds(std::string_view, std::string*) override {
    return CoreStatus::kOk;
  }
  CoreStatus Open(std::string_view, uint64_t* handle) override {
    *handle = kHandle;
    return CoreStatus::kOk;
  }
  CoreStatus Submit(uint64_t, std::string_view, uint64_t*) override {
    return CoreStatus::kOk;
  }
  CoreStatus CompleteEffect(uint64_t, std::string_view) override {
    return CoreStatus::kOk;
  }
  CoreStatus Poll(uint64_t, uint32_t, std::string* out) override {
    out->clear();
    return CoreStatus::kOk;
  }
  CoreStatus Cancel(uint64_t, uint64_t, bool*) override {
    return CoreStatus::kOk;
  }
  CoreStatus CancelMount(uint64_t) override { return CoreStatus::kOk; }
  CoreStatus BeginClose(uint64_t, uint32_t) override {
    ++begin_closes;
    return CoreStatus::kOk;
  }
  CoreStatus JoinClose(uint64_t, uint32_t, std::string* out) override {
    out->clear();
    return CoreStatus::kOk;
  }

  std::atomic<int> begin_closes{0};
};

TEST(MountCloseTest, BeginCloseFromTwoThreadsAsksTheCoreOnce) {
  CloseCountingCore core;
  RecordingSink sink;
  Mount::OpenResult opened = Mount::Open(core, Request(), sink, {});
  ASSERT_NE(nullptr, opened.mount);
  Mount* mount = opened.mount.get();
  std::latch start(2);
  std::vector<CoreStatus> answers(2, CoreStatus::kInternalError);
  std::vector<std::thread> threads;
  threads.reserve(2);
  for (size_t i = 0; i < 2; ++i) {
    threads.emplace_back([&, i] {
      start.arrive_and_wait();
      answers[i] = mount->BeginClose(0);
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(1, core.begin_closes.load());
  EXPECT_EQ((std::vector<CoreStatus>{CoreStatus::kOk, CoreStatus::kOk}),
            answers);
}

TEST_F(MountTest, AClosedAfterBeginCloseIsClosedByHost) {
  OpenMount();
  mount_->BeginClose(0);
  PumpEvent(ClosedEvent(host_v1::CloseReport::kClean));
  EXPECT_EQ((std::vector<EndReport>{{true, host_v1::CloseReport::kClean}}),
            sink_.ends);
}

TEST_F(MountTest, BeginCloseIsRecordedEvenWhenTheCoreRefusesIt) {
  OpenMount();
  api_.SetStatus("BeginClose", CoreStatus::kInvalidHandle);
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->BeginClose(0));
  PumpEvent(ClosedEvent(host_v1::CloseReport::kNotMounted));
  EXPECT_EQ((std::vector<EndReport>{{true, host_v1::CloseReport::kNotMounted}}),
            sink_.ends);
}

TEST_F(MountTest, AClosedNobodyAskedForIsWithoutClose) {
  OpenMount();
  PumpEvent(ClosedEvent(host_v1::CloseReport::kClean));
  EXPECT_EQ((std::vector<EndReport>{{false, host_v1::CloseReport::kClean}}),
            sink_.ends);
}

TEST_F(MountTest, APoisonedWorkerIsWithoutCloseEvenWhenAsked) {
  OpenMount();
  mount_->BeginClose(0);
  PumpEvent(ClosedEvent(host_v1::CloseReport::kPoisoned));
  EXPECT_EQ((std::vector<EndReport>{{false, host_v1::CloseReport::kPoisoned}}),
            sink_.ends);
}

TEST_F(MountTest, AFailedPollEndsWithoutCloseAndWithoutReport) {
  OpenMount();
  mount_->BeginClose(0);
  api_.QueuePoll({CoreStatus::kInvalidHandle, ""});
  mount_->PumpOnce(0);
  mount_->PumpOnce(0);
  EXPECT_EQ((std::vector<EndReport>{{false, std::nullopt}}), sink_.ends);
}

TEST_F(MountTest, JoinCloseOfARunningWorkerKeepsTheHandle) {
  OpenMount();
  EXPECT_EQ(JoinStatus::kRunning, mount_->JoinClose(250));
  EXPECT_EQ(JoinStatus::kRunning, mount_->JoinClose(0));
  EXPECT_EQ((std::vector<Call>{{"JoinClose", kHandle, "", 250},
                               {"JoinClose", kHandle, "", 0}}),
            api_.CallsOf("JoinClose"));
  EXPECT_TRUE(sink_.ends.empty());
}

TEST_F(MountTest, JoinedEventsReachTheSinkInOrderAndEndTheMountOnce) {
  OpenMount();
  mount_->BeginClose(0);
  host_v1::Completed completed;
  completed.ticket = 3;
  completed.result.emplace<host_v1::Completed::kRetired>();
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kClean;
  joined.undelivered = {MakeEvent<Event::kCompleted>(completed),
                        ClosedEvent(host_v1::CloseReport::kClean)};
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});
  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));
  EXPECT_EQ((std::vector<RecordingSink::Entry>{
                {"OnCompleted", MakeEvent<Event::kCompleted>(completed)}}),
            sink_.entries);
  EXPECT_EQ((std::vector<EndReport>{{true, host_v1::CloseReport::kClean}}),
            sink_.ends);
  // The pump is over: it does not poll the retired handle.
  EXPECT_EQ(PumpResult::kEnded, mount_->PumpOnce(0));
  EXPECT_TRUE(api_.CallsOf("Poll").empty());
}

TEST_F(MountTest, AJoinedClosedAfterThePumpsOwnDoesNotEndTwice) {
  OpenMount();
  PumpEvent(ClosedEvent(host_v1::CloseReport::kClean));
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kClean;
  joined.undelivered = {ClosedEvent(host_v1::CloseReport::kClean)};
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});
  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));
  EXPECT_EQ(1u, sink_.ends.size());
}

// An effect nobody took before the close is never answered (phi_host.proto,
// Effect: "An effect with no answer when the mount closes is never
// answered"); the joined handle is dead, so it is not handed on.
TEST_F(MountTest, AJoinedEffectIsNeitherHandledNorDeclined) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  PumpEvent(ClosedEvent(host_v1::CloseReport::kClean));
  Effect observe;
  observe.token = Token(1);
  observe.kind.emplace<Effect::kObserveSpace>().space = "s";
  Effect profiles;
  profiles.token = Token(2);
  profiles.kind.emplace<Effect::kObserveProfiles>();
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kClean;
  joined.undelivered = {MakeEvent<Event::kEffect>(observe),
                        MakeEvent<Event::kEffect>(profiles)};
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});
  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));
  EXPECT_TRUE(spaces.observed.empty());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(sink_.answer_failures.empty());
}

TEST_F(MountTest, AJoinThatTheCoreRefusesEndsTheMountOnce) {
  OpenMount();
  api_.SetStatus("JoinClose", CoreStatus::kInvalidHandle);
  EXPECT_EQ(JoinStatus::kFailed, mount_->JoinClose(0));
  EXPECT_EQ(JoinStatus::kFailed, mount_->JoinClose(0));
  EXPECT_EQ((std::vector<EndReport>{{false, std::nullopt}}), sink_.ends);
  EXPECT_EQ(PumpResult::kFailed, mount_->PumpOnce(0));
  EXPECT_TRUE(api_.CallsOf("Poll").empty());
}

// The core always queues Closed (DC worker.rs, run); should a JoinResult
// lack it, its own report ends the mount.
TEST_F(MountTest, AJoinWithoutClosedEndsTheMountWithItsReport) {
  OpenMount();
  mount_->BeginClose(0);
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kUnclean;
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});
  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));
  EXPECT_EQ((std::vector<EndReport>{{true, host_v1::CloseReport::kUnclean}}),
            sink_.ends);
  EXPECT_EQ(PumpResult::kEnded, mount_->PumpOnce(0));
  EXPECT_TRUE(api_.CallsOf("Poll").empty());
}

TEST_F(MountTest, JoinCloseDuringAPumpDoesNothing) {
  OpenMount();
  Mount* mount = mount_.get();
  std::optional<JoinStatus> during;
  api_.on_poll = [mount, &during] { during = mount->JoinClose(0); };
  mount_->PumpOnce(0);
  EXPECT_EQ(std::optional<JoinStatus>(JoinStatus::kPumpRunning), during);
  EXPECT_TRUE(api_.CallsOf("JoinClose").empty());
  api_.on_poll = nullptr;
  EXPECT_EQ(JoinStatus::kRunning, mount_->JoinClose(0));
}

// A mount the core refused still needs
// JoinClose ("A mount must be joined even when it failed", phi_core.h). The
// worker ends by itself after MountUnavailable (DC worker.rs, unavailable:
// CloseReport::NotMounted), nobody asked for the close; what nobody took
// reaches the sink in order, an effect among it is never answered, and
// nothing is answered after the join.
TEST_F(MountTest, ARefusedMountIsJoinedWithWhatNobodyTook) {
  KeepingSpaces spaces;
  OpenMount({&spaces, nullptr, nullptr});
  host_v1::MountUnavailable unavailable;
  unavailable.failure = host_v1::MountFailure::kNotActivated;
  EXPECT_EQ(PumpResult::kEvent,
            PumpEvent(MakeEvent<Event::kMountUnavailable>(unavailable)));
  host_v1::ScanProgress progress;
  progress.rows = 1;
  Effect observe;
  observe.token = Token(4);
  observe.kind.emplace<Effect::kObserveSpace>().space = "s";
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kNotMounted;
  joined.undelivered = {MakeEvent<Event::kVerification>(progress),
                        MakeEvent<Event::kEffect>(observe),
                        ClosedEvent(host_v1::CloseReport::kNotMounted)};
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});

  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));

  EXPECT_EQ((std::vector<RecordingSink::Entry>{
                {"OnMountUnavailable",
                 MakeEvent<Event::kMountUnavailable>(unavailable)},
                {"OnVerificationProgress",
                 MakeEvent<Event::kVerification>(progress)}}),
            sink_.entries);
  EXPECT_EQ(
      (std::vector<EndReport>{{false, host_v1::CloseReport::kNotMounted}}),
      sink_.ends);
  EXPECT_TRUE(spaces.observed.empty());
  // After the join: no poll, no second join, no answer of any effect.
  EXPECT_EQ(PumpResult::kEnded, mount_->PumpOnce(0));
  std::vector<std::string> names;
  for (const Call& call : api_.calls()) {
    names.push_back(call.name);
  }
  EXPECT_EQ((std::vector<std::string>{"Open", "Poll", "JoinClose"}), names);
}

TEST_F(MountTest, AfterJoinTheCoresInvalidHandleComesBackUnchanged) {
  OpenMount();
  host_v1::JoinResult joined;
  joined.report = host_v1::CloseReport::kClean;
  api_.QueueJoin({CoreStatus::kOk, Encode(joined)});
  EXPECT_EQ(JoinStatus::kJoined, mount_->JoinClose(0));
  for (const char* name : {"Submit", "CompleteEffect", "Cancel", "CancelMount",
                           "BeginClose", "JoinClose"}) {
    api_.SetStatus(name, CoreStatus::kInvalidHandle);
  }
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->Submit(ReadSpaces()).status);
  bool cancelled = false;
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->Cancel(1, &cancelled));
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->CancelMount());
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->BeginClose(0));
  EffectCompletion completion;
  completion.token = Token(1);
  completion.result.emplace<EffectCompletion::kDeviceKeyMissing>();
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount_->CompleteEffect(completion));
  EXPECT_EQ(JoinStatus::kFailed, mount_->JoinClose(0));
}

// ---- The secret calls -----------------------------------------

// Fake key bytes of a test (no real key): |size| bytes counting from 1.
std::vector<uint8_t> FakeKey(size_t size) {
  std::vector<uint8_t> key(size);
  for (size_t i = 0; i < size; ++i) {
    key[i] = static_cast<uint8_t>(i + 1);
  }
  return key;
}

std::string AsString(const std::vector<uint8_t>& bytes) {
  return std::string(bytes.begin(), bytes.end());
}

using SecretCall = FakeCoreApi::SecretCall;

// A 32-byte key goes to phi_core_complete_effect_secret_v1 with
// the mount and the serial of the effect's token (phi_core.h,
// complete_effect_secret: "`mount` and `serial` are the token of the
// effect"); any other size is INVALID_ARGUMENT there, so the reply refuses
// it without a call.
TEST_F(MountTest, AnswerSecretSendsThirtyTwoBytesUnderTheEffectsToken) {
  EffectToken token;
  token.mount = 11;
  token.serial = 12;
  const EffectReply reply(&api_, kHandle, token);
  const std::vector<uint8_t> key = FakeKey(32);
  EXPECT_EQ(CoreStatus::kOk, reply.AnswerSecret(key));
  SecretCall expected;
  expected.name = "CompleteEffectSecret";
  expected.handle = kHandle;
  expected.mount = 11;
  expected.serial = 12;
  expected.bytes = AsString(key);
  EXPECT_EQ(std::vector<SecretCall>{expected}, api_.secret_calls());
  EXPECT_TRUE(api_.calls().empty());

  for (const size_t size : {size_t{31}, size_t{33}, size_t{0}}) {
    EXPECT_EQ(CoreStatus::kInvalidArgument, reply.AnswerSecret(FakeKey(size)))
        << size;
  }
  EXPECT_EQ(1u, api_.secret_calls().size());
}

TEST_F(MountTest, AnswerSecretPassesTheCoresRefusalOn) {
  api_.SetStatus("CompleteEffectSecret", CoreStatus::kUnknownEffect);
  const EffectReply reply(&api_, kHandle, Token(1));
  EXPECT_EQ(CoreStatus::kUnknownEffect, reply.AnswerSecret(FakeKey(32)));
}

// A waiting secret is handed to |use| once while the core's
// buffer lives, then freed through phi_core_secret_buffer_free_v1; OK
// without a secret means that nothing waits, and |use| is not called
// (phi_core.h, take_secret).
TEST_F(MountTest, TakeSecretHandsTheWaitingSecretOverOnceAndFreesIt) {
  api_.QueueSecret(9, "fake-secret");
  const EffectReply reply(&api_, kHandle, Token(1));
  std::vector<std::string> used;
  const auto use = [&used](std::span<const uint8_t> secret) {
    used.emplace_back(secret.begin(), secret.end());
  };
  EXPECT_EQ(CoreStatus::kOk, reply.TakeSecret(9, use));
  EXPECT_EQ(std::vector<std::string>{"fake-secret"}, used);
  SecretCall take;
  take.name = "TakeSecret";
  take.handle = kHandle;
  take.ticket = 9;
  SecretCall free;
  free.name = "FreeSecret";
  free.handle = kHandle;
  free.ticket = 9;
  EXPECT_EQ((std::vector<SecretCall>{take, free}), api_.secret_calls());

  // Taken once: nothing waits any more.
  EXPECT_EQ(CoreStatus::kOk, reply.TakeSecret(9, use));
  EXPECT_EQ(1u, used.size());
  EXPECT_EQ((std::vector<SecretCall>{take, free, take}), api_.secret_calls());
}

TEST_F(MountTest, TakeSecretPassesTheCoresRefusalOnWithoutUse) {
  OpenMount();
  api_.QueueSecret(4, "fake-secret");
  api_.SetStatus("TakeSecret", CoreStatus::kInvalidHandle);
  bool used = false;
  EXPECT_EQ(CoreStatus::kInvalidHandle,
            mount_->TakeSecret(
                4, [&used](std::span<const uint8_t>) { used = true; }));
  EXPECT_FALSE(used);
}

// A submission that travels with a secret (phi_core.h,
// submit_secret): the encoded submission and the secret reach the core,
// and the ticket comes back.
TEST_F(MountTest, SubmitSecretSendsTheSubmissionAndTheSecretAndReturnsTicket) {
  OpenMount();
  Submission submission;
  submission.work.emplace<Submission::kConfirmRecovery>();
  const Mount::SubmitResult result =
      mount_->SubmitSecret(submission, "fake-code");
  EXPECT_EQ(CoreStatus::kOk, result.status);
  EXPECT_EQ(1u, result.ticket);
  SecretCall expected;
  expected.name = "SubmitSecret";
  expected.handle = kHandle;
  expected.ticket = 1;
  expected.bytes = Encode(submission);
  expected.secret = "fake-code";
  EXPECT_EQ(std::vector<SecretCall>{expected}, api_.secret_calls());
}

TEST_F(MountTest, SubmitSecretWithoutWorkIsRefusedWithoutACall) {
  OpenMount();
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            mount_->SubmitSecret(Submission(), "fake-code").status);
  EXPECT_TRUE(api_.secret_calls().empty());
}

TEST_F(MountTest, SubmitSecretPassesTheCoresRefusalOnWithoutATicket) {
  OpenMount();
  api_.SetStatus("SubmitSecret", CoreStatus::kBusy);
  Submission submission;
  submission.work.emplace<Submission::kJoinWithRecovery>();
  const Mount::SubmitResult result =
      mount_->SubmitSecret(submission, "fake-code");
  EXPECT_EQ(CoreStatus::kBusy, result.status);
  EXPECT_EQ(0u, result.ticket);
}

// A CoreApi that does not offer the secret calls refuses them and calls
// nothing (core_api.h): the existing test doubles keep compiling.
class NoSecretsCore final : public CoreApi {
 public:
  CoreStatus Info(std::string*) override { return CoreStatus::kOk; }
  CoreStatus PlannedIds(std::string_view, std::string*) override {
    return CoreStatus::kOk;
  }
  CoreStatus Open(std::string_view, uint64_t*) override {
    return CoreStatus::kOk;
  }
  CoreStatus Submit(uint64_t, std::string_view, uint64_t*) override {
    return CoreStatus::kOk;
  }
  CoreStatus CompleteEffect(uint64_t, std::string_view) override {
    return CoreStatus::kOk;
  }
  CoreStatus Poll(uint64_t, uint32_t, std::string*) override {
    return CoreStatus::kOk;
  }
  CoreStatus Cancel(uint64_t, uint64_t, bool*) override {
    return CoreStatus::kOk;
  }
  CoreStatus CancelMount(uint64_t) override { return CoreStatus::kOk; }
  CoreStatus BeginClose(uint64_t, uint32_t) override { return CoreStatus::kOk; }
  CoreStatus JoinClose(uint64_t, uint32_t, std::string*) override {
    return CoreStatus::kOk;
  }
};

TEST(CoreApiTest, ACoreApiWithoutTheSecretCallsRefusesThem) {
  NoSecretsCore core;
  const std::vector<uint8_t> key = FakeKey(32);
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            core.CompleteEffectSecret(kHandle, 1, 2, key));
  bool used = false;
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            core.TakeSecret(kHandle, 3, [&used](std::span<const uint8_t>) {
              used = true;
            }));
  EXPECT_FALSE(used);
  uint64_t ticket = 5;
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            core.SubmitSecret(kHandle, "work", "fake-code", &ticket));
  EXPECT_EQ(5u, ticket);
}

}  // namespace
}  // namespace phi_datacore::runtime
