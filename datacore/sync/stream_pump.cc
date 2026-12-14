// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/stream_pump.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/mount.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::sync {

namespace {

using runtime::CoreStatus;

constexpr char kStreamKind[] = "open_invalidation_stream";

runtime::EffectResult NoResponse() {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kStreamOpened>()
      .kind.emplace<host_v1::StreamOpened::kNoResponse>();
  return result;
}

runtime::EffectResult Opened(StreamResponseHead head) {
  runtime::EffectResult result;
  host_v1::StreamHead& answer =
      result.emplace<host_v1::EffectCompletion::kStreamOpened>()
          .kind.emplace<host_v1::StreamOpened::kHead>();
  answer.status = head.status;
  answer.content_type = std::move(head.content_type);
  answer.date = std::move(head.date);
  answer.retry_after = std::move(head.retry_after);
  return result;
}

}  // namespace

// The connection of one open effect.
struct StreamPump::Run {
  Run(uint64_t serial,
      const host_v1::EffectToken& token,
      const runtime::EffectReply& reply)
      : serial(serial), token(token), reply(reply) {}

  const uint64_t serial;  // The pump's own, named by the events.
  const host_v1::EffectToken token;
  const runtime::EffectReply reply;
  uint64_t connection = 0;  // The port's id.
  bool headed = false;      // The open effect was answered.
  bool body_open = false;   // With a 200: the body goes to the core.
  // The parts not yet submitted, at most kMaxPart bytes each.
  std::deque<std::string> parts;
  bool ended = false;               // The body ended after a 200.
  std::optional<uint64_t> waiting;  // The ticket of the part in flight.
};

// The events of one connection: each hops to the sequence with the run it
// belongs to. Holds the pump weakly.
class StreamPump::Events final : public StreamEvents {
 public:
  Events(std::weak_ptr<StreamPump> pump, SyncSequence* sequence, uint64_t run)
      : pump_(std::move(pump)), sequence_(sequence), run_(run) {}

  void OnHead(StreamResponseHead head) override {
    Hop([run = run_, head = std::move(head)](StreamPump& pump) mutable {
      pump.Head(run, std::move(head));
    });
  }
  void OnBytes(std::string bytes) override {
    Hop([run = run_, bytes = std::move(bytes)](StreamPump& pump) {
      pump.Bytes(run, bytes);
    });
  }
  void OnEnded() override {
    Hop([run = run_](StreamPump& pump) { pump.Finished(run); });
  }
  void OnNoResponse() override {
    Hop([run = run_](StreamPump& pump) { pump.Finished(run); });
  }

 private:
  template <class F>
  void Hop(F step) {
    if (pump_.expired()) {
      return;
    }
    sequence_->Post([pump = pump_, step = std::move(step)]() mutable {
      if (const std::shared_ptr<StreamPump> locked = pump.lock()) {
        step(*locked);
      }
    });
  }

  const std::weak_ptr<StreamPump> pump_;
  SyncSequence* const sequence_;
  const uint64_t run_;
};

StreamPump::StreamPump(SyncSequence* sequence,
                       StreamPort* port,
                       SyncNotes* notes)
    : sequence_(sequence), port_(port), notes_(notes) {}

StreamPump::~StreamPump() = default;

void StreamPump::Attach(runtime::Mount* mount) {
  mount_.store(mount, std::memory_order_release);
}

void StreamPump::MarkClosed() {
  closed_.store(true, std::memory_order_release);
}

void StreamPump::SetStore(std::string store) {
  store_ = std::move(store);
}

void StreamPump::Open(const host_v1::EffectToken& token,
                      const host_v1::OpenInvalidationStream& effect,
                      const runtime::EffectReply& reply) {
  if (closed_.load(std::memory_order_acquire)) {
    return;
  }
  // One stream at most: a connection still open ends first (phi_host.proto,
  // OpenInvalidationStream; Mac DataCoreStream.swift:171-181). Its effect is
  // not answered: the core took it back when it closed that stream
  // (StreamClosed comes before the next open).
  Drop();
  // The path is the core's, query included; one that does not start with
  // "/" names no request (Mac DataCoreStream.swift:186-191,
  // DataCoreHTTP.swift:20-21).
  if (effect.path.empty() || effect.path.front() != '/') {
    Answer(reply, NoResponse());
    return;
  }
  HttpCall call;
  call.method = "GET";
  call.path = effect.path;
  call.headers.emplace_back("Accept", "text/event-stream");
  const uint64_t serial = next_run_++;
  current_ = std::make_unique<Run>(serial, token, reply);
  current_->connection = port_->Open(
      std::move(call),
      std::make_shared<Events>(weak_from_this(), sequence_, serial));
}

void StreamPump::OnCompleted(
    uint64_t ticket,
    std::optional<host_v1::StreamDeliveryOutcome> outcome) {
  if (closed_.load(std::memory_order_acquire) || !current_ ||
      current_->waiting != ticket) {
    return;
  }
  current_->waiting.reset();
  if (outcome != host_v1::StreamDeliveryOutcome::kTaken) {
    // NOT_CURRENT, or no delivery at all (failed, cancelled, ...): no
    // retry (Mac DataCoreStream.swift:238-243).
    Drop();
    return;
  }
  Next();
}

void StreamPump::OnStreamClosed(const host_v1::EffectToken& stream) {
  // Only the current stream (Mac DataCoreStream.swift:258-262). Its open
  // effect, if not answered yet, left the core with the close (DC
  // phi-runtime worker.rs, close_stream): nothing is sent for it.
  if (current_ && current_->token == stream) {
    Drop();
  }
}

void StreamPump::CloseStream() {
  if (closed_.load(std::memory_order_acquire) || !current_) {
    return;
  }
  if (!current_->headed) {
    // The core still waits for this effect; Mac's cancelled connection
    // reports no response (DataCoreStream.swift:120-125, :251-253).
    Answer(current_->reply, NoResponse());
  }
  Drop();
}

void StreamPump::Close() {
  // The mount's effects die with it: nothing is answered (phi_host.proto,
  // StreamClosed: "When the mount closes ... the host closes the stream of
  // that mount itself").
  Drop();
}

StreamPump::Run* StreamPump::Live(uint64_t run) {
  if (closed_.load(std::memory_order_acquire) || !current_ ||
      current_->serial != run) {
    return nullptr;
  }
  return current_.get();
}

CoreStatus StreamPump::Answer(const runtime::EffectReply& reply,
                              runtime::EffectResult result) {
  const CoreStatus status = reply.Answer(std::move(result));
  if (status != CoreStatus::kOk && notes_) {
    notes_->OnAnswerRefused(kStreamKind, status);
  }
  return status;
}

void StreamPump::Head(uint64_t run, StreamResponseHead head) {
  Run* const current = Live(run);
  if (!current || current->headed) {
    return;
  }
  current->headed = true;
  current->body_open = head.status == 200;
  const CoreStatus answered = Answer(current->reply, Opened(std::move(head)));
  // A refused answer (Mac DataCoreStream.swift:221-226) or a head other
  // than 200, whose body the core does not read (phi_host.proto,
  // StreamHead; Mac :228-232), ends the connection.
  if (answered != CoreStatus::kOk || !current->body_open) {
    Drop();
  }
}

void StreamPump::Bytes(uint64_t run, const std::string& bytes) {
  Run* const current = Live(run);
  if (!current || !current->body_open) {
    return;
  }
  // phi_host.proto, StreamBytes: parts of at most 65,536 bytes, in order.
  for (size_t at = 0; at < bytes.size(); at += kMaxPart) {
    current->parts.push_back(bytes.substr(at, kMaxPart));
  }
  Next();
}

void StreamPump::Next() {
  // MarkClosed may come from another thread while a task runs: nothing is
  // submitted after it.
  Run* const current = current_.get();
  if (closed_.load(std::memory_order_acquire) || !current || current->waiting) {
    return;
  }
  host_v1::Submission submission;
  if (!current->parts.empty()) {
    host_v1::StreamBytes& part =
        submission.work.emplace<host_v1::Submission::kStreamBytes>();
    part.store = store_;
    part.stream = current->token;
    part.data = std::move(current->parts.front());
    current->parts.pop_front();
  } else if (current->ended) {
    host_v1::StreamEnded& end =
        submission.work.emplace<host_v1::Submission::kStreamEnded>();
    end.store = store_;
    end.stream = current->token;
  } else {
    return;
  }
  runtime::Mount* const mount = mount_.load(std::memory_order_acquire);
  const runtime::Mount::SubmitResult submitted =
      mount ? mount->Submit(submission)
            : runtime::Mount::SubmitResult{CoreStatus::kInvalidHandle, 0};
  if (submitted.status != CoreStatus::kOk) {
    // Refused (busy, retired, ...): not taken, no retry (Mac
    // DataCoreStream.swift:238-243).
    Drop();
    return;
  }
  if (std::holds_alternative<host_v1::StreamEnded>(submission.work)) {
    // The stream is over; the answer to its end changes nothing (Mac
    // DataCoreStream.swift:246-250 does not read it).
    current_.reset();
    return;
  }
  current->waiting = submitted.ticket;
}

void StreamPump::Drop() {
  if (!current_) {
    return;
  }
  const uint64_t connection = current_->connection;
  current_.reset();
  port_->Close(connection);
}

void StreamPump::Finished(uint64_t run) {
  Run* const current = Live(run);
  if (!current) {
    return;
  }
  if (!current->headed) {
    // Mac DataCoreStream.swift:251-253.
    Answer(current->reply, NoResponse());
  } else if (current->body_open) {
    current->ended = true;
    Next();
    return;
  }
  current_.reset();
}

}  // namespace phi_datacore::sync
