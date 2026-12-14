// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The invalidation stream of the sync host layer: SyncRouter
// with a StreamPort on a real runtime::Mount over a FakeCoreApi. The
// contract is the data core's phi_host.proto (DC = the lock's source,
// include/phi_host.proto: OpenInvalidationStream, StreamOpened, StreamBytes,
// StreamEnded, StreamDelivery, StreamClosed); the host's rules are Mac's
// data-core branch (phibrowser-mac origin/integration/phi-data-core
// 84ad0715, Sources/DataCore/DataCoreStream.swift, "Mac" below) and the
// Swift binding (DC bindings/swift/.../AccountSession.swift, "SWIFT").

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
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
using host_v1::StreamDeliveryOutcome;
using host_v1::Submission;
using runtime::CoreStatus;
using runtime::FakeCoreApi;
using runtime::Mount;
using Call = FakeCoreApi::Call;

constexpr uint64_t kHandle = 7;  // FakeCoreApi's default handle.
constexpr char kStore[] = "store-of-the-mount";
constexpr char kPath[] = "/v1/stream?device=d1";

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

Effect OpenEffect(uint64_t serial, std::string path = kPath) {
  Effect effect;
  effect.token = Token(serial);
  effect.kind.emplace<Effect::kOpenInvalidationStream>().path = std::move(path);
  return effect;
}

StreamResponseHead Head(uint32_t status) {
  StreamResponseHead head;
  head.status = status;
  head.content_type = {"text/event-stream"};
  head.date = {"Sat, 12 Dec 2026 08:00:00 GMT", "second"};
  head.retry_after = {"5"};
  return head;
}

// The core's answers (phi_host.proto, StreamOpened).
Call HeadAnswered(uint64_t serial, const StreamResponseHead& head) {
  EffectCompletion completion;
  completion.token = Token(serial);
  host_v1::StreamHead& answer =
      completion.result.emplace<EffectCompletion::kStreamOpened>()
          .kind.emplace<host_v1::StreamOpened::kHead>();
  answer.status = head.status;
  answer.content_type = head.content_type;
  answer.date = head.date;
  answer.retry_after = head.retry_after;
  return {"CompleteEffect", kHandle, Encode(completion), 0};
}
Call NoResponseAnswered(uint64_t serial) {
  EffectCompletion completion;
  completion.token = Token(serial);
  completion.result.emplace<EffectCompletion::kStreamOpened>()
      .kind.emplace<host_v1::StreamOpened::kNoResponse>();
  return {"CompleteEffect", kHandle, Encode(completion), 0};
}

// The submissions (phi_host.proto, StreamBytes and StreamEnded): the
// mount's store and the open effect's token (SWIFT :392-394, :412-413).
Call BytesSubmitted(uint64_t serial, std::string data) {
  Submission submission;
  host_v1::StreamBytes& bytes =
      submission.work.emplace<Submission::kStreamBytes>();
  bytes.store = kStore;
  bytes.stream = Token(serial);
  bytes.data = std::move(data);
  return {"Submit", kHandle, Encode(submission), 0};
}
Call EndSubmitted(uint64_t serial) {
  Submission submission;
  host_v1::StreamEnded& ended =
      submission.work.emplace<Submission::kStreamEnded>();
  ended.store = kStore;
  ended.stream = Token(serial);
  return {"Submit", kHandle, Encode(submission), 0};
}

// A sequence the test drains by hand.
class FakeSequence final : public SyncSequence {
 public:
  bool Post(std::function<void()> task) override {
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

 private:
  std::deque<std::function<void()>> tasks_;
};

class UnusedHttpPort final : public HttpPort {
 public:
  void Send(HttpCall /*call*/,
            std::function<void(HttpResult)> /*done*/) override {
    ADD_FAILURE() << "no http effect in these tests";
  }
};

class RecordingNotes final : public SyncNotes {
 public:
  void OnAnswerRefused(std::string_view kind, CoreStatus status) override {
    refused.emplace_back(std::string(kind), status);
  }
  std::vector<std::pair<std::string, CoreStatus>> refused;
};

// Records each Open with its events and each Close; with |inside| set it
// runs it on the events inside Open.
class FakeStreamPort final : public StreamPort {
 public:
  struct Opened {
    HttpCall call;
    std::shared_ptr<StreamEvents> events;
    uint64_t id = 0;
  };
  uint64_t Open(HttpCall call, std::shared_ptr<StreamEvents> events) override {
    const uint64_t id = 100 + opened.size();
    opened.push_back({std::move(call), events, id});
    log.push_back("open " + std::to_string(id));
    if (inside) {
      inside(*events);
    }
    return id;
  }
  void Close(uint64_t id) override {
    closed.push_back(id);
    log.push_back("close " + std::to_string(id));
  }

  std::vector<Opened> opened;
  std::vector<uint64_t> closed;
  std::vector<std::string> log;  // Opens and closes in their order.
  std::function<void(StreamEvents&)> inside;
};

// A fake core, a mount opened with the router as its sink and sync handler
// and attached to it, its MountReady taken, and the fake ports.
class SyncStreamTest : public testing::Test {
 protected:
  void SetUp() override {
    router_ = std::make_unique<SyncRouter>(
        SyncRouter::Ports{&sequence_, &http_, &notes_, &stream_}, host_);
    Mount::OpenResult opened =
        Mount::Open(api_, Request(), router_->sink(),
                    runtime::Handlers{nullptr, nullptr, router_.get()});
    ASSERT_EQ(CoreStatus::kOk, opened.status);
    mount_ = std::move(opened.mount);
    router_->Attach(*mount_);
    host_v1::MountReady ready;
    ready.store = kStore;
    ready.revision = 1;
    Pump(MakeEvent<Event::kMountReady>(ready));
  }

  // Scripts |event| as the next poll answer, pumps once, runs the sequence.
  void Pump(const Event& event) {
    api_.QueuePoll({CoreStatus::kOk, Encode(event)});
    ASSERT_NE(Mount::PumpResult::kFailed, mount_->PumpOnce(0));
    sequence_.RunUntilIdle();
  }
  // Pumps the open effect of |serial|; true when it opened one more
  // connection.
  [[nodiscard]] bool OpenStream(uint64_t serial) {
    const size_t before = stream_.opened.size();
    Pump(MakeEvent<Event::kEffect>(OpenEffect(serial)));
    return stream_.opened.size() == before + 1;
  }
  // The events of the |index|th connection, run through the sequence.
  void Feed(size_t index, const std::function<void(StreamEvents&)>& step) {
    ASSERT_LT(index, stream_.opened.size());
    step(*stream_.opened[index].events);
    sequence_.RunUntilIdle();
  }
  void StreamClosed(uint64_t serial) {
    host_v1::StreamClosed closed;
    closed.stream = Token(serial);
    Pump(MakeEvent<Event::kStreamClosed>(closed));
  }
  // The core's answer to submission |ticket|.
  void Delivered(uint64_t ticket, StreamDeliveryOutcome outcome) {
    host_v1::Completed completed;
    completed.ticket = ticket;
    completed.result.emplace<host_v1::Completed::kStream>().outcome = outcome;
    Pump(MakeEvent<Event::kCompleted>(completed));
  }

  FakeCoreApi api_;
  runtime::EventSink host_;
  FakeSequence sequence_;
  UnusedHttpPort http_;
  RecordingNotes notes_;
  FakeStreamPort stream_;
  std::unique_ptr<SyncRouter> router_;
  std::unique_ptr<Mount> mount_;
};

// The open is a GET of the path and query as given with
// Accept: text/event-stream (phi_host.proto, OpenInvalidationStream; Mac
// DataCoreStream.swift:159-169); a 200 head is answered once with the
// status and the three header lists (StreamHead; Mac :220-228); bytes go
// to the core as StreamBytes with the mount's store and the open effect's
// token (SWIFT :389-395).
TEST_F(SyncStreamTest, AHeadIsAnsweredAndBytesAreSubmitted) {
  ASSERT_TRUE(OpenStream(1));
  EXPECT_EQ(
      (HttpCall{"GET", kPath, std::nullopt, {{"Accept", "text/event-stream"}}}),
      stream_.opened[0].call);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());

  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  EXPECT_EQ(std::vector<Call>{HeadAnswered(1, Head(200))},
            api_.CallsOf("CompleteEffect"));

  Feed(0, [](StreamEvents& e) { e.OnBytes("abc"); });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "abc")},
            api_.CallsOf("Submit"));
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_TRUE(stream_.closed.empty());
  EXPECT_TRUE(notes_.refused.empty());
}

// A port that reports the head and bytes inside Open gives the
// same result: the events hop to the sequence and run after the open.
TEST_F(SyncStreamTest, EventsInsideOpenGiveTheSameResult) {
  stream_.inside = [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("abc");
  };
  ASSERT_TRUE(OpenStream(1));
  EXPECT_EQ(std::vector<Call>{HeadAnswered(1, Head(200))},
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "abc")},
            api_.CallsOf("Submit"));
}

// No response before a head: StreamOpened.no_response, once (Mac
// :251-253); the connection is over by itself, no close is asked.
TEST_F(SyncStreamTest, NoResponseBeforeAHeadIsAnsweredOnce) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnNoResponse(); });
  Feed(0, [](StreamEvents& e) { e.OnNoResponse(); });
  EXPECT_EQ(std::vector<Call>{NoResponseAnswered(1)},
            api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
  EXPECT_TRUE(stream_.closed.empty());
}

// A path that does not start with "/" is never requested: no_response at
// once (phi_host.proto, OpenInvalidationStream.path; Mac
// DataCoreStream.swift:186-191 with DataCoreHTTP.swift:20-21).
TEST_F(SyncStreamTest, APathWithoutASlashIsAnsweredNoResponse) {
  Pump(MakeEvent<Event::kEffect>(OpenEffect(1, "v1/stream")));
  EXPECT_TRUE(stream_.opened.empty());
  EXPECT_EQ(std::vector<Call>{NoResponseAnswered(1)},
            api_.CallsOf("CompleteEffect"));
}

// A read over 65,536 bytes goes in parts of at most that size, in
// their order, one submission at a time: the next only after the core took
// the previous (phi_host.proto, StreamBytes; Mac :133, :235-245; SWIFT
// :385-405).
TEST_F(SyncStreamTest, ALargeReadGoesInPartsOneAtATime) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  std::string read(70000, 'x');
  for (size_t i = 0; i < read.size(); ++i) {
    read[i] = static_cast<char>('a' + i % 26);
  }
  Feed(0, [&read](StreamEvents& e) { e.OnBytes(read); });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, read.substr(0, 65536))},
            api_.CallsOf("Submit"));

  Delivered(1, StreamDeliveryOutcome::kTaken);
  EXPECT_EQ((std::vector<Call>{BytesSubmitted(1, read.substr(0, 65536)),
                               BytesSubmitted(1, read.substr(65536))}),
            api_.CallsOf("Submit"));
  EXPECT_EQ(4464u, read.substr(65536).size());
  EXPECT_TRUE(stream_.closed.empty());
}

// The end after a 200 head is sent as StreamEnded only after every
// part before it was taken (phi_host.proto, StreamBytes "in their order";
// Mac :246-250); the connection ended by itself, no close is asked.
TEST_F(SyncStreamTest, TheEndFollowsTheLastPartTaken) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
    e.OnBytes("second");
    e.OnEnded();
  });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));
  Delivered(1, StreamDeliveryOutcome::kTaken);
  EXPECT_EQ((std::vector<Call>{BytesSubmitted(1, "first"),
                               BytesSubmitted(1, "second")}),
            api_.CallsOf("Submit"));
  Delivered(2, StreamDeliveryOutcome::kTaken);
  EXPECT_EQ((std::vector<Call>{BytesSubmitted(1, "first"),
                               BytesSubmitted(1, "second"), EndSubmitted(1)}),
            api_.CallsOf("Submit"));
  Delivered(3, StreamDeliveryOutcome::kTaken);
  EXPECT_EQ(3u, api_.CallsOf("Submit").size());
  EXPECT_TRUE(stream_.closed.empty());
}

// A part that is not taken (NOT_CURRENT) closes the connection
// once, with no retry and nothing more submitted for that stream
// (phi_host.proto, StreamBytes and StreamDelivery; Mac :239-243).
TEST_F(SyncStreamTest, APartNotTakenClosesTheConnection) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
    e.OnBytes("second");
  });
  Delivered(1, StreamDeliveryOutcome::kNotCurrent);
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) {
    e.OnBytes("third");
    e.OnEnded();
  });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
}

// A submission the core refuses closes the connection once, with
// no retry (Mac :238-243: a failed submission is not TAKEN).
TEST_F(SyncStreamTest, ARefusedSubmissionClosesTheConnection) {
  ASSERT_TRUE(OpenStream(1));
  api_.SetStatus("Submit", CoreStatus::kBusy);
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
  });
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) { e.OnBytes("second"); });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
}

// A Completed for the pump's ticket that is not a StreamDelivery
// (here: cancelled) closes the connection once (Mac :238-243).
TEST_F(SyncStreamTest, ACompletedThatIsNoDeliveryClosesTheConnection) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
    e.OnBytes("second");
  });
  host_v1::Completed other;
  other.ticket = 2;  // Not the pump's ticket: nothing happens.
  other.result.emplace<host_v1::Completed::kCancelled>();
  Pump(MakeEvent<Event::kCompleted>(other));
  EXPECT_TRUE(stream_.closed.empty());
  host_v1::Completed cancelled;
  cancelled.ticket = 1;
  cancelled.result.emplace<host_v1::Completed::kCancelled>();
  Pump(MakeEvent<Event::kCompleted>(cancelled));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));
}

// A head answer the core refuses closes the connection (Mac
// :221-226); the refusal is noted with the kind and status only.
TEST_F(SyncStreamTest, ARefusedHeadAnswerClosesTheConnection) {
  ASSERT_TRUE(OpenStream(1));
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
  });
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"open_invalidation_stream", CoreStatus::kUnknownEffect}}),
            notes_.refused);
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
}

// A head other than 200 is answered, the connection closed, and
// nothing of its body or end goes to the core (phi_host.proto, StreamHead:
// "the host reads no body and closes the connection"; Mac :228-232).
TEST_F(SyncStreamTest, AHeadOtherThan200IsAnsweredAndClosed) {
  ASSERT_TRUE(OpenStream(1));
  StreamResponseHead head = Head(503);
  head.retry_after = {"5"};
  Feed(0, [&head](StreamEvents& e) { e.OnHead(head); });
  EXPECT_EQ(std::vector<Call>{HeadAnswered(1, head)},
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) {
    e.OnBytes("body");
    e.OnEnded();
  });
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
}

// The core's StreamClosed naming the current stream closes its
// connection once and nothing more is sent for it; one naming another
// token changes nothing (phi_host.proto, StreamClosed; Mac :258-262).
TEST_F(SyncStreamTest, TheCoresCloseEndsOnlyTheCurrentStream) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  StreamClosed(9);
  EXPECT_TRUE(stream_.closed.empty());
  StreamClosed(1);
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) {
    e.OnBytes("late");
    e.OnEnded();
  });
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
}

// The core's StreamClosed before the head: the core dropped the open effect
// with it (DC crates/phi-runtime/src/worker.rs:252-268, close_stream), so
// it is not answered, also when the connection then reports no response
// (phi_host.proto, StreamClosed: "sends nothing more for it").
TEST_F(SyncStreamTest, AStreamTheCoreClosedBeforeItsHeadIsNotAnswered) {
  ASSERT_TRUE(OpenStream(1));
  StreamClosed(1);
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) { e.OnNoResponse(); });
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// A second open while a stream is open closes the first connection
// before the second Open (phi_host.proto: one stream at most; Mac
// :171-181); the first connection's events are then ignored.
TEST_F(SyncStreamTest, ASecondOpenClosesTheFirstConnectionFirst) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  ASSERT_TRUE(OpenStream(2));
  EXPECT_EQ((std::vector<std::string>{"open 100", "close 100", "open 101"}),
            stream_.log);
  Feed(0, [](StreamEvents& e) { e.OnBytes("old"); });
  Feed(1, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("new");
  });
  EXPECT_EQ((std::vector<Call>{HeadAnswered(1, Head(200)),
                               HeadAnswered(2, Head(200))}),
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(2, "new")},
            api_.CallsOf("Submit"));
}

// Bytes before a head are ignored (Mac :234); bytes and an end
// after the router closed are not submitted.
TEST_F(SyncStreamTest, BytesBeforeAHeadOrAfterTheCloseAreIgnored) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnBytes("early");
    e.OnHead(Head(200));
    e.OnBytes("in time");
  });
  Delivered(1, StreamDeliveryOutcome::kTaken);
  router_->Close();
  sequence_.RunUntilIdle();
  Feed(0, [](StreamEvents& e) {
    e.OnBytes("late");
    e.OnEnded();
  });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "in time")},
            api_.CallsOf("Submit"));
}

// The mount's close with a stream open ends the connection once
// and nothing is submitted or opened afterwards: no StreamClosed comes
// (phi_host.proto, StreamClosed; Mac AccountDataCore.swift:986-989,
// DataCoreStream.swift:264-269).
TEST_F(SyncStreamTest, TheMountsCloseEndsTheStream) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
    e.OnBytes("second");
  });
  router_->Close();
  router_->Close();
  sequence_.RunUntilIdle();
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Delivered(1, StreamDeliveryOutcome::kTaken);
  Feed(0, [](StreamEvents& e) { e.OnBytes("third"); });
  Pump(MakeEvent<Event::kEffect>(OpenEffect(2)));
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));
  EXPECT_EQ(1u, stream_.opened.size());
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
}

// The same when the pump took the worker's Closed event.
TEST_F(SyncStreamTest, TheMountsEndEndsTheStream) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  host_v1::Closed closed;
  closed.report = host_v1::CloseReport::kClean;
  Pump(MakeEvent<Event::kClosed>(closed));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Feed(0, [](StreamEvents& e) { e.OnBytes("late"); });
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
}

// The router destroyed with a stream open: the close it posts still ends
// the connection.
TEST_F(SyncStreamTest, TheRoutersEndEndsTheStream) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) { e.OnHead(Head(200)); });
  std::shared_ptr<StreamEvents> events = stream_.opened[0].events;
  router_.reset();
  sequence_.RunUntilIdle();
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  events->OnBytes("late");
  sequence_.RunUntilIdle();
  EXPECT_TRUE(api_.CallsOf("Submit").empty());
}

// CloseStream() ends the connection without closing the router:
// a later open works (Mac AccountDataCore.swift:320-326 closes the stream
// at the quiesce barrier; the mount goes on).
TEST_F(SyncStreamTest, CloseStreamEndsTheConnectionButNotTheRouter) {
  ASSERT_TRUE(OpenStream(1));
  Feed(0, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("first");
  });
  router_->CloseStream();
  sequence_.RunUntilIdle();
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
  Delivered(1, StreamDeliveryOutcome::kTaken);
  Feed(0, [](StreamEvents& e) { e.OnBytes("second"); });
  EXPECT_EQ(std::vector<Call>{BytesSubmitted(1, "first")},
            api_.CallsOf("Submit"));

  ASSERT_TRUE(OpenStream(2));
  Feed(1, [](StreamEvents& e) {
    e.OnHead(Head(200));
    e.OnBytes("again");
  });
  EXPECT_EQ((std::vector<Call>{BytesSubmitted(1, "first"),
                               BytesSubmitted(2, "again")}),
            api_.CallsOf("Submit"));
}

// CloseStream() before the head: the open effect, which the core still
// holds, is answered no_response once, as Mac's cancelled connection
// reports it (DataCoreStream.swift:120-125, :251-253).
TEST_F(SyncStreamTest, CloseStreamBeforeTheHeadAnswersNoResponse) {
  ASSERT_TRUE(OpenStream(1));
  router_->CloseStream();
  sequence_.RunUntilIdle();
  Feed(0, [](StreamEvents& e) { e.OnNoResponse(); });
  EXPECT_EQ(std::vector<Call>{NoResponseAnswered(1)},
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(std::vector<uint64_t>{100}, stream_.closed);
}

}  // namespace
}  // namespace phi_datacore::sync
