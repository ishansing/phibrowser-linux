// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/sync_router.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/stream_pump.h"

namespace phi_datacore::sync {

namespace {

using host_v1::Effect;
using host_v1::HttpAnswer;
using runtime::CoreStatus;
using runtime::EffectReply;

constexpr char kHttpKind[] = "http";

// The method's name, or none for one that cannot be sent (Mac
// DataCoreHTTP.swift:107-118).
std::optional<std::string> MethodName(host_v1::HttpMethod method) {
  switch (method) {
    case host_v1::HttpMethod::kGet:
      return "GET";
    case host_v1::HttpMethod::kPut:
      return "PUT";
    case host_v1::HttpMethod::kPost:
      return "POST";
    case host_v1::HttpMethod::kPatch:
      return "PATCH";
    default:
      return std::nullopt;
  }
}

// The Content-Type of a body, or none for a type that cannot be sent (Mac
// DataCoreHTTP.swift:128-135; phi_host.proto, HttpContentType).
std::optional<std::string> ContentTypeName(host_v1::HttpContentType type) {
  switch (type) {
    case host_v1::HttpContentType::kJson:
      return "application/json";
    case host_v1::HttpContentType::kOctetStream:
      return "application/octet-stream";
    default:
      return std::nullopt;
  }
}

// The request the platform sends for |request|, or none when it cannot be
// sent: no method, a path that does not start with "/", or a body without
// a known content type (Mac DataCoreHTTP.swift:20-21,104-139). A content
// type without a body is not looked at (Mac :127, only with a body).
std::optional<HttpCall> CallFor(const host_v1::HttpRequest& request) {
  std::optional<std::string> method = MethodName(request.method);
  if (!method || request.path.empty() || request.path.front() != '/') {
    return std::nullopt;
  }
  HttpCall call;
  call.method = *std::move(method);
  call.path = request.path;
  if (request.method == host_v1::HttpMethod::kGet) {
    // Mac DataCoreHTTP.swift:122-125.
    call.headers.emplace_back("Cache-Control", "no-cache");
  }
  if (request.body) {
    std::optional<std::string> type = ContentTypeName(request.content_type);
    if (!type) {
      return std::nullopt;
    }
    call.headers.emplace_back("Content-Type", *std::move(type));
    call.body = request.body;
  }
  return call;
}

HttpAnswer NoResponse() {
  HttpAnswer answer;
  answer.kind.emplace<HttpAnswer::kNoResponse>();
  return answer;
}

// The answer for |result|: a response with a status of 100..599, else
// no_response (Mac DataCoreHTTP.swift:159-167; phi_host.proto,
// HttpResponse.status).
HttpAnswer AnswerFor(HttpResult result) {
  if (!result.responded || result.status < 100 || result.status > 599) {
    return NoResponse();
  }
  HttpAnswer answer;
  host_v1::HttpResponse& response =
      answer.kind.emplace<HttpAnswer::kResponse>();
  response.status = result.status;
  response.body = std::move(result.body);
  response.date = std::move(result.date);
  response.retry_after = std::move(result.retry_after);
  return answer;
}

runtime::EffectResult HttpResultOf(HttpAnswer answer) {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kHttp>(std::move(answer));
  return result;
}

// The Effect of |token| and member |I|, for runtime::Declined.
template <size_t I, class Member>
Effect EffectOf(const host_v1::EffectToken& token, const Member& member) {
  Effect effect;
  effect.token = token;
  effect.kind.emplace<I>(member);
  return effect;
}

}  // namespace

// The router's state. The ports are fixed and |closed| is set from any
// thread; the rest is touched only in tasks of the sequence. The tasks and
// the ports' callbacks hold it weakly.
struct SyncRouter::State {
  State(SyncSequence* sequence,
        HttpPort* http,
        SyncNotes* notes,
        StreamPort* stream)
      : sequence(sequence),
        http(http),
        notes(notes),
        pump(stream ? std::make_shared<StreamPump>(sequence, stream, notes)
                    : nullptr) {}

  // Sends one request (a sequence task).
  void StartHttp(const std::weak_ptr<State>& self,
                 const host_v1::HttpRequest& request,
                 const EffectReply& reply);
  // Answers request |id| with |result| unless it was answered already or
  // the router is closed (a sequence task).
  void FinishHttp(uint64_t id, HttpResult result);
  // Sends |answer|; a too large one becomes no_response (phi_core.h:
  // every input is at most 16 MiB; the data core's rule for an answer over
  // it, SYNC-QUESTIONS-REPLIES-2026-12-11). Any other refusal is final.
  void AnswerHttp(const EffectReply& reply, HttpAnswer answer);
  void Note(CoreStatus status);
  // Marks the router closed (any thread, once), drops what is in flight
  // and closes the stream on the sequence.
  void Close(const std::weak_ptr<State>& self);
  // Runs |step| on the pump in a sequence task; false when there is no
  // pump or the sequence refused the task.
  template <class F>
  bool ToPump(F step);

  SyncSequence* const sequence;
  HttpPort* const http;
  SyncNotes* const notes;
  // Null without a stream port. Its tasks hold it weakly, but for the
  // close.
  const std::shared_ptr<StreamPump> pump;
  std::atomic<bool> closed{false};
  // The requests in flight, by an id of the router's own.
  std::map<uint64_t, EffectReply> in_flight;
  uint64_t next_id = 1;
};

void SyncRouter::State::StartHttp(const std::weak_ptr<State>& self,
                                  const host_v1::HttpRequest& request,
                                  const EffectReply& reply) {
  if (closed.load(std::memory_order_acquire)) {
    return;
  }
  std::optional<HttpCall> call = CallFor(request);
  if (!call) {
    AnswerHttp(reply, NoResponse());
    return;
  }
  const uint64_t id = next_id++;
  in_flight.emplace(id, reply);
  SyncSequence* const on = sequence;
  http->Send(*std::move(call), [self, on, id](HttpResult result) {
    if (self.expired()) {
      return;
    }
    on->Post([self, id, result = std::move(result)]() mutable {
      if (const std::shared_ptr<State> state = self.lock()) {
        state->FinishHttp(id, std::move(result));
      }
    });
  });
}

void SyncRouter::State::FinishHttp(uint64_t id, HttpResult result) {
  const auto found = in_flight.find(id);
  if (found == in_flight.end()) {
    return;
  }
  const EffectReply reply = found->second;
  in_flight.erase(found);
  if (closed.load(std::memory_order_acquire)) {
    return;
  }
  AnswerHttp(reply, AnswerFor(std::move(result)));
}

void SyncRouter::State::AnswerHttp(const EffectReply& reply,
                                   HttpAnswer answer) {
  CoreStatus status = reply.Answer(HttpResultOf(std::move(answer)));
  if (status == CoreStatus::kTooLarge) {
    status = reply.Answer(HttpResultOf(NoResponse()));
  }
  if (status != CoreStatus::kOk) {
    Note(status);
  }
}

void SyncRouter::State::Note(CoreStatus status) {
  if (notes) {
    notes->OnAnswerRefused(kHttpKind, status);
  }
}

void SyncRouter::State::Close(const std::weak_ptr<State>& self) {
  if (closed.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  if (pump) {
    pump->MarkClosed();
  }
  // Frees what the dropped requests held; nothing is answered. The pump is
  // held strongly so that the connection ends also when the router is
  // destroyed before the task runs.
  sequence->Post([self, pump = pump] {
    if (const std::shared_ptr<State> state = self.lock()) {
      state->in_flight.clear();
    }
    if (pump) {
      pump->Close();
    }
  });
}

template <class F>
bool SyncRouter::State::ToPump(F step) {
  if (!pump) {
    return false;
  }
  return sequence->Post(
      [weak = std::weak_ptr<StreamPump>(pump), step = std::move(step)] {
        if (const std::shared_ptr<StreamPump> locked = weak.lock()) {
          step(*locked);
        }
      });
}

// Hands every event on to the host's sink as it came; the mount's end also
// closes the router.
class SyncRouter::ForwardingSink final : public runtime::EventSink {
 public:
  ForwardingSink(runtime::EventSink& host, std::weak_ptr<State> state)
      : host_(host), state_(std::move(state)) {}

  void OnMountReady(const host_v1::MountReady& ready) override {
    if (const std::shared_ptr<State> state = state_.lock()) {
      state->ToPump(
          [store = ready.store](StreamPump& pump) { pump.SetStore(store); });
    }
    host_.OnMountReady(ready);
  }
  void OnMountRetrying(const host_v1::MountRetrying& retrying) override {
    host_.OnMountRetrying(retrying);
  }
  void OnMountUnavailable(
      const host_v1::MountUnavailable& unavailable) override {
    host_.OnMountUnavailable(unavailable);
  }
  void OnVerificationProgress(const host_v1::ScanProgress& progress) override {
    host_.OnVerificationProgress(progress);
  }
  void OnClosingProgress(const host_v1::ScanProgress& progress) override {
    host_.OnClosingProgress(progress);
  }
  void OnCompleted(const host_v1::Completed& completed) override {
    if (const std::shared_ptr<State> state = state_.lock()) {
      std::optional<host_v1::StreamDeliveryOutcome> outcome;
      if (const auto* delivery =
              std::get_if<host_v1::Completed::kStream>(&completed.result)) {
        outcome = delivery->outcome;
      }
      state->ToPump([ticket = completed.ticket, outcome](StreamPump& pump) {
        pump.OnCompleted(ticket, outcome);
      });
    }
    host_.OnCompleted(completed);
  }
  void OnChanged(const host_v1::Changed& changed) override {
    host_.OnChanged(changed);
  }
  void OnPinScopeApplied(const host_v1::PinScopeApplied& applied) override {
    host_.OnPinScopeApplied(applied);
  }
  void OnSyncStatus(const host_v1::SyncStatusChanged& status) override {
    host_.OnSyncStatus(status);
  }
  void OnSyncReport(const host_v1::SyncReport& report) override {
    host_.OnSyncReport(report);
  }
  void OnStreamClosed(const host_v1::StreamClosed& closed) override {
    const std::shared_ptr<State> state = state_.lock();
    if (state && closed.stream) {
      state->ToPump([stream = *closed.stream](StreamPump& pump) {
        pump.OnStreamClosed(stream);
      });
    }
    host_.OnStreamClosed(closed);
  }
  void OnChromiumInvalidation(
      const host_v1::ChromiumInvalidation& invalidation) override {
    host_.OnChromiumInvalidation(invalidation);
  }
  void OnChromiumKeysChanged() override { host_.OnChromiumKeysChanged(); }
  void OnStartOverNotice() override { host_.OnStartOverNotice(); }
  void OnMigrationSession(const host_v1::MigrationStatus& status) override {
    host_.OnMigrationSession(status);
  }
  void OnEffectAnswerFailed(const host_v1::EffectToken& token,
                            CoreStatus status) override {
    host_.OnEffectAnswerFailed(token, status);
  }
  void OnEnded(const runtime::EndReport& end) override {
    if (const std::shared_ptr<State> state = state_.lock()) {
      state->Close(state_);
    }
    host_.OnEnded(end);
  }

 private:
  runtime::EventSink& host_;
  const std::weak_ptr<State> state_;
};

SyncRouter::SyncRouter(Ports ports,
                       runtime::EventSink& host,
                       runtime::SyncEffects* others)
    : host_(host),
      others_(others),
      state_(std::make_shared<State>(ports.sequence,
                                     ports.http,
                                     ports.notes,
                                     ports.stream)),
      sink_(std::make_unique<ForwardingSink>(host, state_)) {}

SyncRouter::~SyncRouter() {
  Close();
}

runtime::EventSink& SyncRouter::sink() {
  return *sink_;
}

void SyncRouter::Attach(runtime::Mount& mount) {
  if (state_->pump) {
    state_->pump->Attach(&mount);
  }
}

void SyncRouter::Close() {
  state_->Close(state_);
}

void SyncRouter::CloseStream() {
  state_->ToPump([](StreamPump& pump) { pump.CloseStream(); });
}

void SyncRouter::Decline(const Effect& effect, const EffectReply& reply) {
  const CoreStatus status = reply.Answer(runtime::Declined(effect).result);
  if (status != CoreStatus::kOk) {
    host_.OnEffectAnswerFailed(reply.token(), status);
  }
}

void SyncRouter::Http(const host_v1::EffectToken& token,
                      const host_v1::HttpRequest& effect,
                      EffectReply reply) {
  const std::weak_ptr<State> weak = state_;
  const bool posted = state_->sequence->Post([weak, effect, reply] {
    if (const std::shared_ptr<State> state = weak.lock()) {
      state->StartHttp(weak, effect, reply);
    }
  });
  if (!posted) {
    Decline(EffectOf<Effect::kHttp>(token, effect), reply);
  }
}

void SyncRouter::ReadDeviceKey(const host_v1::EffectToken& token,
                               const host_v1::Empty& effect,
                               EffectReply reply) {
  if (others_) {
    others_->ReadDeviceKey(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kReadDeviceKey>(token, effect), reply);
}

void SyncRouter::CreateDeviceKey(const host_v1::EffectToken& token,
                                 const host_v1::Empty& effect,
                                 EffectReply reply) {
  if (others_) {
    others_->CreateDeviceKey(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kCreateDeviceKey>(token, effect), reply);
}

void SyncRouter::OpenInvalidationStream(
    const host_v1::EffectToken& token,
    const host_v1::OpenInvalidationStream& effect,
    EffectReply reply) {
  const bool posted = state_->ToPump([token, effect, reply](StreamPump& pump) {
    pump.Open(token, effect, reply);
  });
  if (!posted) {
    Decline(EffectOf<Effect::kOpenInvalidationStream>(token, effect), reply);
  }
}

void SyncRouter::QuiesceSync(const host_v1::EffectToken& token,
                             const host_v1::QuiesceSync& effect,
                             EffectReply reply) {
  if (others_) {
    others_->QuiesceSync(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kQuiesceSync>(token, effect), reply);
}

void SyncRouter::SyncArtifacts(const host_v1::EffectToken& token,
                               const host_v1::SyncArtifacts& effect,
                               EffectReply reply) {
  if (others_) {
    others_->SyncArtifacts(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kSyncArtifacts>(token, effect), reply);
}

void SyncRouter::DeviceKeyRotation(const host_v1::EffectToken& token,
                                   const host_v1::DeviceKeyRotation& effect,
                                   EffectReply reply) {
  if (others_) {
    others_->DeviceKeyRotation(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kDeviceKeyRotation>(token, effect), reply);
}

void SyncRouter::DeviceKeyRemoval(const host_v1::EffectToken& token,
                                  const host_v1::DeviceKeyRemoval& effect,
                                  EffectReply reply) {
  if (others_) {
    others_->DeviceKeyRemoval(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kDeviceKeyRemoval>(token, effect), reply);
}

void SyncRouter::RemoveAccountData(const host_v1::EffectToken& token,
                                   const host_v1::RemoveAccountData& effect,
                                   EffectReply reply) {
  if (others_) {
    others_->RemoveAccountData(token, effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kRemoveAccountData>(token, effect), reply);
}

}  // namespace phi_datacore::sync
