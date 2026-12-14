// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync host layer of datacore/: SyncRouter on a real
// runtime::Mount over a FakeCoreApi, with fake ports. The contract is the
// data core's phi_host.proto (DC = the lock's source, include/phi_host.proto:
// Effect, HttpRequest, HttpAnswer) and phi_core.h (complete_effect); the
// request rules are Mac's data-core branch (phibrowser-mac
// origin/integration/phi-data-core 84ad0715, Sources/DataCore/
// DataCoreHTTP.swift and DataCoreEffects.swift).

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/fake_core_api.h"
#include "datacore/runtime/mount.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/sync_router.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

using host_v1::Effect;
using host_v1::EffectCompletion;
using host_v1::EffectToken;
using host_v1::Encode;
using host_v1::Event;
using host_v1::HttpContentType;
using host_v1::HttpMethod;
using runtime::CoreStatus;
using runtime::FakeCoreApi;
using runtime::Mount;
using Call = FakeCoreApi::Call;
using Headers = std::vector<std::pair<std::string, std::string>>;

constexpr uint64_t kHandle = 7;  // FakeCoreApi's default handle.

template <size_t I, class Member>
Event MakeEvent(Member member) {
  Event event;
  event.kind.emplace<I>(std::move(member));
  return event;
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
  return request;
}

Effect HttpEffect(uint64_t serial,
                  HttpMethod method,
                  std::string path,
                  std::optional<std::string> body = std::nullopt,
                  HttpContentType type = HttpContentType::kUnspecified) {
  Effect effect;
  effect.token = Token(serial);
  host_v1::HttpRequest& request = effect.kind.emplace<Effect::kHttp>();
  request.method = method;
  request.path = std::move(path);
  request.body = std::move(body);
  request.content_type = type;
  return effect;
}

// The completion the core must receive: an HttpResponse, or no_response
// when |response| is empty (phi_host.proto, HttpAnswer).
EffectCompletion HttpAnswered(
    uint64_t serial,
    std::optional<host_v1::HttpResponse> response = std::nullopt) {
  EffectCompletion completion;
  completion.token = Token(serial);
  host_v1::HttpAnswer& answer =
      completion.result.emplace<EffectCompletion::kHttp>();
  if (response) {
    answer.kind.emplace<host_v1::HttpAnswer::kResponse>(*response);
  } else {
    answer.kind.emplace<host_v1::HttpAnswer::kNoResponse>();
  }
  return completion;
}

std::vector<Call> Completions(std::initializer_list<EffectCompletion> list) {
  std::vector<Call> calls;
  calls.reserve(list.size());
  for (const EffectCompletion& completion : list) {
    calls.push_back({"CompleteEffect", kHandle, Encode(completion), 0});
  }
  return calls;
}

// A sequence the test drains by hand; it can refuse every Post.
class FakeSequence final : public SyncSequence {
 public:
  bool Post(std::function<void()> task) override {
    if (refuse) {
      return false;
    }
    tasks_.push_back(std::move(task));
    return true;
  }
  void RunUntilIdle() {
    while (!tasks_.empty()) {
      std::function<void()> task = std::move(tasks_.front());
      tasks_.pop_front();
      task();
    }
  }
  size_t pending() const { return tasks_.size(); }

  bool refuse = false;

 private:
  std::deque<std::function<void()>> tasks_;
};

// An HttpPort that records each call and keeps its |done|; with |inside|
// set it calls |done| with it inside Send, |inside_times| times.
class FakeHttpPort final : public HttpPort {
 public:
  struct Sent {
    HttpCall call;
    std::function<void(HttpResult)> done;
  };
  void Send(HttpCall call, std::function<void(HttpResult)> done) override {
    sent.push_back({std::move(call), done});
    if (inside) {
      for (int i = 0; i < inside_times; ++i) {
        done(*inside);
      }
    }
  }

  std::vector<Sent> sent;
  std::optional<HttpResult> inside;
  int inside_times = 1;
};

class RecordingNotes final : public SyncNotes {
 public:
  void OnAnswerRefused(std::string_view kind, CoreStatus status) override {
    refused.emplace_back(std::string(kind), status);
  }
  std::vector<std::pair<std::string, CoreStatus>> refused;
};

// The host's sink: records each event as the Event it stands for.
class RecordingSink : public runtime::EventSink {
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
  void OnEnded(const runtime::EndReport& end) override { ends.push_back(end); }
  void OnEffectAnswerFailed(const EffectToken& token,
                            CoreStatus status) override {
    answer_failures.emplace_back(token, status);
  }

  void Add(const char* method, Event event) {
    entries.push_back({method, std::move(event)});
  }

  std::vector<Entry> entries;
  std::vector<runtime::EndReport> ends;
  std::vector<std::pair<EffectToken, CoreStatus>> answer_failures;
};

// A fake core, a mount opened with the router as its sink and sync
// handler, and the fake ports.
class SyncRouterTest : public testing::Test {
 protected:
  void Open(runtime::SyncEffects* others = nullptr) {
    router_ = std::make_unique<SyncRouter>(
        SyncRouter::Ports{&sequence_, &http_, &notes_}, host_, others);
    Mount::OpenResult opened =
        Mount::Open(api_, Request(), router_->sink(),
                    runtime::Handlers{nullptr, nullptr, router_.get()});
    ASSERT_EQ(CoreStatus::kOk, opened.status);
    mount_ = std::move(opened.mount);
  }

  // Scripts |event| as the next poll answer and pumps once.
  void Pump(const Event& event) {
    api_.QueuePoll({CoreStatus::kOk, Encode(event)});
    ASSERT_NE(Mount::PumpResult::kFailed, mount_->PumpOnce(0));
  }
  void PumpEffect(const Effect& effect) {
    Pump(MakeEvent<Event::kEffect>(effect));
  }
  // Pumps |effect|, runs the sequence and expects one more request.
  HttpCall SendOne(const Effect& effect) {
    const size_t before = http_.sent.size();
    PumpEffect(effect);
    sequence_.RunUntilIdle();
    EXPECT_EQ(before + 1, http_.sent.size());
    return http_.sent.empty() ? HttpCall() : http_.sent.back().call;
  }
  // Calls the |index|th request's done with |result| and runs the sequence.
  void Answer(size_t index, HttpResult result) {
    if (index >= http_.sent.size()) {
      ADD_FAILURE() << "no request " << index;
      return;
    }
    http_.sent[index].done(std::move(result));
    sequence_.RunUntilIdle();
  }

  FakeCoreApi api_;
  RecordingSink host_;
  FakeSequence sequence_;
  FakeHttpPort http_;
  RecordingNotes notes_;
  std::unique_ptr<SyncRouter> router_;
  std::unique_ptr<Mount> mount_;
};

HttpResult Responded(uint32_t status, std::string body = "") {
  HttpResult result;
  result.responded = true;
  result.status = status;
  result.body = std::move(body);
  return result;
}

// ---- The http effect -----------------------------------------------------

// A GET goes to the port with the path as the core gave it (query
// included; phi_host.proto, HttpRequest.path) and Cache-Control: no-cache
// (Mac DataCoreHTTP.swift:122-125); the answer reaches the core once, with
// the status, the body and every Date and Retry-After value as they came
// (phi_host.proto, HttpRequest and HttpResponse).
TEST_F(SyncRouterTest, AGetIsSentAsGivenAndItsAnswerReachesTheCoreOnce) {
  Open();
  const HttpCall call =
      SendOne(HttpEffect(1, HttpMethod::kGet, "/v1/updates?from=4&n=2"));
  EXPECT_EQ((HttpCall{"GET",
                      "/v1/updates?from=4&n=2",
                      std::nullopt,
                      {{"Cache-Control", "no-cache"}}}),
            call);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());

  HttpResult result = Responded(200, "payload");
  result.date = {"Sat, 12 Dec 2026 08:00:00 GMT", "second"};
  result.retry_after = {"5"};
  Answer(0, result);
  host_v1::HttpResponse response;
  response.status = 200;
  response.body = "payload";
  response.date = {"Sat, 12 Dec 2026 08:00:00 GMT", "second"};
  response.retry_after = {"5"};
  EXPECT_EQ(Completions({HttpAnswered(1, response)}),
            api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(notes_.refused.empty());
}

// The method's name and the body's Content-Type (phi_host.proto,
// HttpMethod and HttpContentType; Mac DataCoreHTTP.swift:107-118,127-137).
// A content type without a body is not looked at: the request is sent
// without Content-Type (Mac :127, only `if http.hasBody`).
TEST_F(SyncRouterTest, EachMethodAndContentTypeIsNamedAsTheProtoSays) {
  struct Row {
    HttpMethod method;
    std::optional<std::string> body;
    HttpContentType type;
    HttpCall expected;
  };
  const std::vector<Row> rows = {
      {HttpMethod::kPut,
       "{\"a\":1}",
       HttpContentType::kJson,
       {"PUT", "/p", "{\"a\":1}", {{"Content-Type", "application/json"}}}},
      {HttpMethod::kPost,
       std::string("\x00\x01", 2),
       HttpContentType::kOctetStream,
       {"POST",
        "/p",
        std::string("\x00\x01", 2),
        {{"Content-Type", "application/octet-stream"}}}},
      {HttpMethod::kPatch,
       "{}",
       HttpContentType::kJson,
       {"PATCH", "/p", "{}", {{"Content-Type", "application/json"}}}},
      {HttpMethod::kPost,
       std::nullopt,
       HttpContentType::kJson,
       {"POST", "/p", std::nullopt, {}}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(row.expected.method);
    FakeCoreApi api;
    RecordingSink host;
    FakeSequence sequence;
    FakeHttpPort http;
    SyncRouter router(SyncRouter::Ports{&sequence, &http, nullptr}, host);
    Mount::OpenResult opened =
        Mount::Open(api, Request(), router.sink(),
                    runtime::Handlers{nullptr, nullptr, &router});
    ASSERT_NE(nullptr, opened.mount);
    api.QueuePoll(
        {CoreStatus::kOk, Encode(MakeEvent<Event::kEffect>(HttpEffect(
                              1, row.method, "/p", row.body, row.type)))});
    opened.mount->PumpOnce(0);
    sequence.RunUntilIdle();
    ASSERT_EQ(1u, http.sent.size());
    EXPECT_EQ(row.expected, http.sent[0].call);
  }
}

// A request that cannot be sent is answered no_response without
// the port (Mac DataCoreHTTP.swift:21 (path), :116-117 (method), :133-134
// (a body without a known content type)).
TEST_F(SyncRouterTest, ARequestThatCannotBeSentIsAnsweredWithoutThePort) {
  Open();
  PumpEffect(HttpEffect(1, HttpMethod::kUnspecified, "/p"));
  PumpEffect(HttpEffect(2, HttpMethod::kGet, "v1/no-slash"));
  PumpEffect(HttpEffect(3, HttpMethod::kPut, "/p", "{}",
                        HttpContentType::kUnspecified));
  sequence_.RunUntilIdle();
  EXPECT_TRUE(http_.sent.empty());
  EXPECT_EQ(Completions({HttpAnswered(1), HttpAnswered(2), HttpAnswered(3)}),
            api_.CallsOf("CompleteEffect"));
}

// No response, or a status outside 100..599, is no_response (Mac
// DataCoreHTTP.swift:160-167; phi_host.proto, HttpResponse.status); the
// two ends of the range are answers.
TEST_F(SyncRouterTest, NoResponseOrAStatusOutOfRangeIsNoResponse) {
  Open();
  std::vector<EffectCompletion> expected;
  const std::vector<std::pair<HttpResult, bool>> rows = {
      {HttpResult(), false},   {Responded(0), false},  {Responded(99), false},
      {Responded(600), false}, {Responded(100), true}, {Responded(599), true},
  };
  uint64_t serial = 0;
  for (const auto& [result, answered] : rows) {
    ++serial;
    PumpEffect(HttpEffect(serial, HttpMethod::kGet, "/p"));
    sequence_.RunUntilIdle();
    Answer(serial - 1, result);
    std::optional<host_v1::HttpResponse> response;
    if (answered) {
      response.emplace().status = result.status;
    }
    expected.push_back(HttpAnswered(serial, response));
  }
  std::vector<Call> calls;
  calls.reserve(expected.size());
  for (const EffectCompletion& completion : expected) {
    calls.push_back({"CompleteEffect", kHandle, Encode(completion), 0});
  }
  EXPECT_EQ(calls, api_.CallsOf("CompleteEffect"));
}

// An effect is answered at most once (phi_host.proto, Effect):
// a second done is dropped.
TEST_F(SyncRouterTest, ASecondDoneIsDropped) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  Answer(0, Responded(204));
  Answer(0, Responded(500));
  host_v1::HttpResponse response;
  response.status = 204;
  EXPECT_EQ(Completions({HttpAnswered(1, response)}),
            api_.CallsOf("CompleteEffect"));
}

// A port that calls done inside Send, twice: one answer, the first.
TEST_F(SyncRouterTest, ADoneInsideSendIsAnsweredOnceAfterSendReturned) {
  Open();
  http_.inside = Responded(201, "made");
  http_.inside_times = 2;
  SendOne(HttpEffect(1, HttpMethod::kPost, "/p", "{}", HttpContentType::kJson));
  host_v1::HttpResponse response;
  response.status = 201;
  response.body = "made";
  EXPECT_EQ(Completions({HttpAnswered(1, response)}),
            api_.CallsOf("CompleteEffect"));
}

// An answer too large for the core (every input is at most 16 MiB,
// phi_core.h) is answered no_response once (the data core's rule): the
// kernel refuses to encode it, so the large completion never reaches the
// core.
TEST_F(SyncRouterTest, AnAnswerOverTheLimitIsAnsweredNoResponse) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  Answer(0, Responded(200, std::string(host_v1::kMaxMessageBytes, 'b')));
  EXPECT_EQ(Completions({HttpAnswered(1)}), api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(notes_.refused.empty());
}

// The core's own TOO_LARGE (phi_core.h; the effect still waits):
// the second call is no_response.
TEST_F(SyncRouterTest, TheCoresTooLargeIsFollowedByNoResponse) {
  Open();
  api_.SetStatus("CompleteEffect", CoreStatus::kTooLarge);
  api_.on_complete_effect = [this](std::string_view) {
    api_.SetStatus("CompleteEffect", CoreStatus::kOk);
  };
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  Answer(0, Responded(200, "big"));
  host_v1::HttpResponse response;
  response.status = 200;
  response.body = "big";
  EXPECT_EQ(Completions({HttpAnswered(1, response), HttpAnswered(1)}),
            api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(notes_.refused.empty());
}

// Any other refusal is final (UNKNOWN_EFFECT after the core gave
// up, phi_core.h complete_effect): no second call, one note with the kind
// and the status only.
TEST_F(SyncRouterTest, AFinalRefusalIsNotedOnceAndNotRetried) {
  Open();
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p?secret=1"));
  Answer(0, Responded(200, "body"));
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"http", CoreStatus::kUnknownEffect}}),
            notes_.refused);
  EXPECT_TRUE(host_.answer_failures.empty());
}

// The close rule: an effect with no answer when the mount closes
// is never answered (phi_host.proto, Effect). After Close() a late answer
// does not reach the core.
TEST_F(SyncRouterTest, AnAnswerAfterCloseIsDropped) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  router_->Close();
  router_->Close();  // Idempotent.
  Answer(0, Responded(200));
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(notes_.refused.empty());
}

// The same when the pump took the worker's Closed event (the
// router's sink sees OnEnded) before the answer came.
TEST_F(SyncRouterTest, AnAnswerAfterTheMountEndedIsDropped) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  host_v1::Closed closed;
  closed.report = host_v1::CloseReport::kClean;
  Pump(MakeEvent<Event::kClosed>(closed));
  Answer(0, Responded(200));
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// A request still waiting for the sequence when the router closes
// is never sent.
TEST_F(SyncRouterTest, ARequestNotYetSentWhenClosedIsNeverSent) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/first"));
  PumpEffect(HttpEffect(2, HttpMethod::kGet, "/second"));
  router_->Close();
  sequence_.RunUntilIdle();
  ASSERT_EQ(1u, http_.sent.size());
  EXPECT_EQ("/first", http_.sent[0].call.path);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// The router destroyed while a request is in flight: a later done,
// and a task it had already posted, do nothing (the sanitizer run of
// --check watches the memory).
TEST_F(SyncRouterTest, ADoneAfterTheRouterIsGoneDoesNothing) {
  Open();
  SendOne(HttpEffect(1, HttpMethod::kGet, "/p"));
  SendOne(HttpEffect(2, HttpMethod::kGet, "/p"));
  http_.sent[0].done(Responded(200));  // Posted, not yet run.
  mount_.reset();
  router_.reset();
  http_.sent[1].done(Responded(200));
  sequence_.RunUntilIdle();
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// A sequence that takes no more tasks: the effect is declined at
// once on the pump thread ("A handler that cannot help answers with it",
// effects.h), and the port is never called.
TEST_F(SyncRouterTest, ARefusedPostIsAnsweredNoResponseAtOnce) {
  Open();
  sequence_.refuse = true;
  PumpEffect(HttpEffect(1, HttpMethod::kGet, "/p"));
  EXPECT_EQ(Completions({HttpAnswered(1)}), api_.CallsOf("CompleteEffect"));
  sequence_.refuse = false;
  sequence_.RunUntilIdle();
  EXPECT_TRUE(http_.sent.empty());
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
}

// ---- The other sync effects ---------------------------------------------

// The eight sync effects the router does not answer itself: the seven key
// and cleanup effects and the invalidation stream (declined without a
// StreamPort), each with a member and its token.
std::vector<Effect> OtherSyncEffects() {
  std::vector<Effect> effects;
  Effect e;
  e.kind.emplace<Effect::kReadDeviceKey>();
  effects.push_back(e);
  e.kind.emplace<Effect::kCreateDeviceKey>();
  effects.push_back(e);
  e.kind.emplace<Effect::kQuiesceSync>().reference = "q";
  effects.push_back(e);
  e.kind.emplace<Effect::kSyncArtifacts>().reference = "a";
  effects.push_back(e);
  e.kind.emplace<Effect::kDeviceKeyRotation>().reference = "r";
  effects.push_back(e);
  e.kind.emplace<Effect::kDeviceKeyRemoval>().reference = "d";
  effects.push_back(e);
  e.kind.emplace<Effect::kRemoveAccountData>().reference = "x";
  effects.push_back(e);
  e.kind.emplace<Effect::kOpenInvalidationStream>().path = "/stream?v=1";
  effects.push_back(e);
  for (size_t i = 0; i < effects.size(); ++i) {
    effects[i].token = Token(i + 1);
  }
  return effects;
}

// A delegate that records each effect it was handed, as the Effect it
// stands for, and answers nothing.
class RecordingOthers final : public runtime::SyncEffects {
 public:
  void ReadDeviceKey(const EffectToken& token,
                     const host_v1::Empty& effect,
                     runtime::EffectReply reply) override {
    Add<Effect::kReadDeviceKey>(token, effect, reply);
  }
  void Http(const EffectToken& token,
            const host_v1::HttpRequest& effect,
            runtime::EffectReply reply) override {
    Add<Effect::kHttp>(token, effect, reply);
  }
  void CreateDeviceKey(const EffectToken& token,
                       const host_v1::Empty& effect,
                       runtime::EffectReply reply) override {
    Add<Effect::kCreateDeviceKey>(token, effect, reply);
  }
  void OpenInvalidationStream(const EffectToken& token,
                              const host_v1::OpenInvalidationStream& effect,
                              runtime::EffectReply reply) override {
    Add<Effect::kOpenInvalidationStream>(token, effect, reply);
  }
  void QuiesceSync(const EffectToken& token,
                   const host_v1::QuiesceSync& effect,
                   runtime::EffectReply reply) override {
    Add<Effect::kQuiesceSync>(token, effect, reply);
  }
  void SyncArtifacts(const EffectToken& token,
                     const host_v1::SyncArtifacts& effect,
                     runtime::EffectReply reply) override {
    Add<Effect::kSyncArtifacts>(token, effect, reply);
  }
  void DeviceKeyRotation(const EffectToken& token,
                         const host_v1::DeviceKeyRotation& effect,
                         runtime::EffectReply reply) override {
    Add<Effect::kDeviceKeyRotation>(token, effect, reply);
  }
  void DeviceKeyRemoval(const EffectToken& token,
                        const host_v1::DeviceKeyRemoval& effect,
                        runtime::EffectReply reply) override {
    Add<Effect::kDeviceKeyRemoval>(token, effect, reply);
  }
  void RemoveAccountData(const EffectToken& token,
                         const host_v1::RemoveAccountData& effect,
                         runtime::EffectReply reply) override {
    Add<Effect::kRemoveAccountData>(token, effect, reply);
  }

  std::vector<Effect> handed;

 private:
  template <size_t I, class Member>
  void Add(const EffectToken& token,
           const Member& member,
           const runtime::EffectReply& reply) {
    Effect effect;
    effect.token = token;
    effect.kind.emplace<I>(member);
    handed.push_back(std::move(effect));
    EXPECT_EQ(token, reply.token());
  }
};

// Without a delegate each of them gets the answer the kernel
// gives today (runtime::Declined, Swift Effect.declined()), at once, and
// nothing reaches the sequence or the port.
TEST_F(SyncRouterTest, WithoutADelegateTheOtherEffectsAreDeclinedAsBefore) {
  Open();
  std::vector<Call> expected;
  for (const Effect& effect : OtherSyncEffects()) {
    PumpEffect(effect);
    expected.push_back(
        {"CompleteEffect", kHandle, Encode(runtime::Declined(effect)), 0});
  }
  EXPECT_EQ(expected, api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(0u, sequence_.pending());
  EXPECT_TRUE(http_.sent.empty());
}

// With a delegate the seven key and cleanup effects are handed over with
// their token and member, and the router answers none of them; the stream is
// declined (these tests give no StreamPort).
TEST_F(SyncRouterTest, WithADelegateTheOtherEffectsAreHandedOver) {
  RecordingOthers others;
  Open(&others);
  const std::vector<Effect> effects = OtherSyncEffects();
  for (const Effect& effect : effects) {
    PumpEffect(effect);
  }
  const std::vector<Effect> handed(effects.begin(), effects.end() - 1);
  EXPECT_EQ(handed, others.handed);
  EXPECT_EQ((std::vector<Call>{{"CompleteEffect", kHandle,
                                Encode(runtime::Declined(effects.back())), 0}}),
            api_.CallsOf("CompleteEffect"));
}

// A declined answer the core refuses is told to the host's sink,
// as the kernel tells it of its own (events.h, OnEffectAnswerFailed).
TEST_F(SyncRouterTest, ARefusedDeclineIsToldToTheHost) {
  Open();
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  const Effect effect = OtherSyncEffects().front();
  PumpEffect(effect);
  EXPECT_EQ((std::vector<std::pair<EffectToken, CoreStatus>>{
                {Token(1), CoreStatus::kUnknownEffect}}),
            host_.answer_failures);
}

// ---- The sink ------------------------------------------------------------

struct Route {
  const char* method;
  Event event;
};

// One event of every member of Event but effect and closed
// (phi_host.proto, Event), each with content.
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

// Every event reaches the host's sink through the router's,
// unchanged and once.
TEST_F(SyncRouterTest, EveryEventReachesTheHostUnchangedAndOnce) {
  const std::vector<Route> routes = Routes();
  ASSERT_EQ(15u, routes.size());
  Open();
  std::vector<RecordingSink::Entry> expected;
  for (const Route& route : routes) {
    Pump(route.event);
    expected.push_back({route.method, route.event});
  }
  EXPECT_EQ(expected, host_.entries);
  EXPECT_TRUE(host_.ends.empty());

  host_v1::Closed closed;
  closed.report = host_v1::CloseReport::kUnclean;
  Pump(MakeEvent<Event::kClosed>(closed));
  EXPECT_EQ((std::vector<runtime::EndReport>{
                {false, host_v1::CloseReport::kUnclean,
                 runtime::EndReport::Refused::kNone, 0}}),
            host_.ends);
  EXPECT_EQ(expected, host_.entries);
}

// The kernel's report of a refused answer of its own (an effect of
// a family without a handler) reaches the host too.
TEST_F(SyncRouterTest, TheKernelsRefusedAnswerReachesTheHost) {
  Open();
  api_.SetStatus("CompleteEffect", CoreStatus::kInvalidHandle);
  Effect effect;
  effect.token = Token(5);
  effect.kind.emplace<Effect::kObserveSpace>().space = "s";
  PumpEffect(effect);
  EXPECT_EQ((std::vector<std::pair<EffectToken, CoreStatus>>{
                {Token(5), CoreStatus::kInvalidHandle}}),
            host_.answer_failures);
}

}  // namespace
}  // namespace phi_datacore::sync
