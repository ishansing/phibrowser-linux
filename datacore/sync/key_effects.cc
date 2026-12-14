// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/key_effects.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/sync/cleanup_effects.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"

namespace phi_datacore::sync {

namespace {

using host_v1::Effect;
using runtime::CoreStatus;
using runtime::EffectReply;

// The size of the key the secret call takes (phi_core.h,
// complete_effect_secret; Mac DataCoreDeviceKey.swift:22-23).
constexpr size_t kDeviceKeyBytes = 32;

// The effect's name in phi_host.proto, for the notes.
std::string_view KindName(size_t kind) {
  switch (kind) {
    case Effect::kReadDeviceKey:
      return "read_device_key";
    case Effect::kCreateDeviceKey:
      return "create_device_key";
    case Effect::kHttp:
      return "http";
    case Effect::kOpenInvalidationStream:
      return "open_invalidation_stream";
    case Effect::kQuiesceSync:
      return "quiesce_sync";
    case Effect::kSyncArtifacts:
      return "sync_artifacts";
    case Effect::kDeviceKeyRotation:
      return "device_key_rotation";
    case Effect::kDeviceKeyRemoval:
      return "device_key_removal";
    case Effect::kRemoveAccountData:
      return "remove_account_data";
    default:
      return "effect";
  }
}

// The Effect of |token| and member |I|, for runtime::Declined.
template <size_t I, class Member>
Effect EffectOf(const host_v1::EffectToken& token, const Member& member) {
  Effect effect;
  effect.token = token;
  effect.kind.emplace<I>(member);
  return effect;
}

runtime::EffectResult Missing() {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kDeviceKeyMissing>();
  return result;
}

}  // namespace

// The state of KeyEffects. The ports are fixed and |closed| is set from
// any thread; the rest is touched only in tasks of the sequence, which
// hold it weakly, as do the vault's callbacks.
struct KeyEffects::State {
  // One device-key effect waiting for the vault.
  struct Request {
    bool create = false;
    EffectReply reply;
    bool was_held = false;  // Asked again after the store was unreadable.
  };

  explicit State(const Ports& ports)
      : sequence(ports.sequence),
        vault(ports.vault),
        notes(ports.notes),
        listener(ports.listener) {}

  // Queues |request| and asks the vault when nothing is in flight.
  void Enqueue(const std::weak_ptr<State>& self, const Request& request);
  // Asks the vault for the first queued request, unless one is in flight.
  void Next(const std::weak_ptr<State>& self);
  // The vault's answer to read |id|; any but the first is dropped.
  void Finish(const std::weak_ptr<State>& self, uint64_t id, KeyRead read);
  // Moves the held effects in front of the queue, in their order.
  void Retry(const std::weak_ptr<State>& self);
  bool AnyHeld() const;
  void Tell(bool unreadable);
  void Note(std::string_view kind, CoreStatus status);
  // Marks the state closed (any thread, once) and drops what waits on the
  // sequence.
  void Close(const std::weak_ptr<State>& self);

  SyncSequence* const sequence;
  DeviceKeyVault* const vault;
  SyncNotes* const notes;
  KeyStoreListener* const listener;
  std::atomic<bool> closed{false};
  std::deque<Request> queue;
  std::optional<Request> in_flight;
  uint64_t in_flight_id = 0;
  uint64_t next_id = 1;
  std::vector<Request> held;
  bool told_unreadable = false;
};

void KeyEffects::State::Enqueue(const std::weak_ptr<State>& self,
                                const Request& request) {
  if (closed.load(std::memory_order_acquire)) {
    return;
  }
  queue.push_back(request);
  Next(self);
}

void KeyEffects::State::Next(const std::weak_ptr<State>& self) {
  if (in_flight || queue.empty()) {
    return;
  }
  in_flight = queue.front();
  queue.pop_front();
  const uint64_t id = next_id++;
  in_flight_id = id;
  SyncSequence* const on = sequence;
  vault->Read(in_flight->create, [self, on, id](KeyRead read) {
    if (self.expired()) {
      return;  // |read| and its key are wiped here.
    }
    // A move-only answer in a copyable task: shared, wiped with the last
    // owner (when the task ran, or when the sequence dropped it).
    auto answer = std::make_shared<KeyRead>(std::move(read));
    on->Post([self, id, answer] {
      if (const std::shared_ptr<State> state = self.lock()) {
        state->Finish(self, id, std::move(*answer));
      }
    });
  });
}

void KeyEffects::State::Finish(const std::weak_ptr<State>& self,
                               uint64_t id,
                               KeyRead read) {
  if (!in_flight || in_flight_id != id ||
      closed.load(std::memory_order_acquire)) {
    return;
  }
  const Request request = *in_flight;
  in_flight.reset();
  const std::string_view kind = KindName(
      request.create ? Effect::kCreateDeviceKey : Effect::kReadDeviceKey);
  if (read.status == KeyRead::Status::kUnreadable) {
    // No answer while the store cannot be read.
    held.push_back(request);
    Tell(true);
  } else {
    CoreStatus status = CoreStatus::kOk;
    if (read.status == KeyRead::Status::kFound &&
        read.key.size() == kDeviceKeyBytes) {
      status = request.reply.AnswerSecret(read.key.bytes());
    } else {
      // No key, or one of another size (Mac DataCoreDeviceKey.swift:48-63).
      status = request.reply.Answer(Missing());
    }
    read.key.Wipe();
    if (status != CoreStatus::kOk) {
      Note(kind, status);
    }
    if (!AnyHeld()) {
      Tell(false);
    }
  }
  Next(self);
}

void KeyEffects::State::Retry(const std::weak_ptr<State>& self) {
  if (closed.load(std::memory_order_acquire) || held.empty()) {
    return;
  }
  for (Request& request : held) {
    request.was_held = true;
  }
  queue.insert(queue.begin(), held.begin(), held.end());
  held.clear();
  Next(self);
}

bool KeyEffects::State::AnyHeld() const {
  if (!held.empty() || (in_flight && in_flight->was_held)) {
    return true;
  }
  for (const Request& request : queue) {
    if (request.was_held) {
      return true;
    }
  }
  return false;
}

void KeyEffects::State::Tell(bool unreadable) {
  if (told_unreadable == unreadable) {
    return;
  }
  told_unreadable = unreadable;
  if (listener) {
    listener->OnKeyStoreUnreadable(unreadable);
  }
}

void KeyEffects::State::Note(std::string_view kind, CoreStatus status) {
  if (notes) {
    notes->OnAnswerRefused(kind, status);
  }
}

void KeyEffects::State::Close(const std::weak_ptr<State>& self) {
  if (closed.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  // Frees what the dropped effects held; nothing is answered.
  sequence->Post([self] {
    if (const std::shared_ptr<State> state = self.lock()) {
      state->queue.clear();
      state->in_flight.reset();
      state->held.clear();
    }
  });
}

KeyEffects::KeyEffects(const Ports& ports)
    : state_(std::make_shared<State>(ports)),
      cleanup_(ports.record && ports.rotation
                   ? std::make_unique<CleanupEffects>(CleanupEffects::Ports{
                         ports.sequence, ports.record, ports.rotation,
                         ports.notes, ports.quiesce})
                   : nullptr) {}

KeyEffects::~KeyEffects() {
  Close();
}

void KeyEffects::RetryHeld() {
  const std::weak_ptr<State> weak = state_;
  state_->sequence->Post([weak] {
    if (const std::shared_ptr<State> state = weak.lock()) {
      state->Retry(weak);
    }
  });
}

void KeyEffects::Close() {
  state_->Close(state_);
  if (cleanup_) {
    cleanup_->Close();
  }
}

void KeyEffects::Ask(bool create, const EffectReply& reply) {
  const std::weak_ptr<State> weak = state_;
  // A refused task answers nothing (the class comment).
  state_->sequence->Post([weak, create, reply] {
    if (const std::shared_ptr<State> state = weak.lock()) {
      state->Enqueue(weak, State::Request{create, reply, false});
    }
  });
}

void KeyEffects::Decline(const Effect& effect, const EffectReply& reply) {
  if (state_->closed.load(std::memory_order_acquire)) {
    return;  // The effect died with the mount.
  }
  const CoreStatus status = reply.Answer(runtime::Declined(effect).result);
  if (status == CoreStatus::kOk) {
    return;
  }
  const std::weak_ptr<State> weak = state_;
  const std::string_view kind = KindName(effect.kind.index());
  state_->sequence->Post([weak, kind, status] {
    if (const std::shared_ptr<State> state = weak.lock()) {
      state->Note(kind, status);
    }
  });
}

void KeyEffects::ReadDeviceKey(const host_v1::EffectToken& /*token*/,
                               const host_v1::Empty& /*effect*/,
                               EffectReply reply) {
  Ask(false, reply);
}

void KeyEffects::CreateDeviceKey(const host_v1::EffectToken& /*token*/,
                                 const host_v1::Empty& /*effect*/,
                                 EffectReply reply) {
  Ask(true, reply);
}

void KeyEffects::Http(const host_v1::EffectToken& token,
                      const host_v1::HttpRequest& effect,
                      EffectReply reply) {
  Decline(EffectOf<Effect::kHttp>(token, effect), reply);
}

void KeyEffects::OpenInvalidationStream(
    const host_v1::EffectToken& token,
    const host_v1::OpenInvalidationStream& effect,
    EffectReply reply) {
  Decline(EffectOf<Effect::kOpenInvalidationStream>(token, effect), reply);
}

void KeyEffects::QuiesceSync(const host_v1::EffectToken& token,
                             const host_v1::QuiesceSync& effect,
                             EffectReply reply) {
  if (cleanup_) {
    cleanup_->QuiesceSync(effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kQuiesceSync>(token, effect), reply);
}

void KeyEffects::SyncArtifacts(const host_v1::EffectToken& token,
                               const host_v1::SyncArtifacts& effect,
                               EffectReply reply) {
  if (cleanup_) {
    cleanup_->SyncArtifacts(effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kSyncArtifacts>(token, effect), reply);
}

void KeyEffects::DeviceKeyRotation(const host_v1::EffectToken& token,
                                   const host_v1::DeviceKeyRotation& effect,
                                   EffectReply reply) {
  if (cleanup_) {
    cleanup_->DeviceKeyRotation(effect, reply);
    return;
  }
  Decline(EffectOf<Effect::kDeviceKeyRotation>(token, effect), reply);
}

void KeyEffects::DeviceKeyRemoval(const host_v1::EffectToken& token,
                                  const host_v1::DeviceKeyRemoval& effect,
                                  EffectReply reply) {
  // This host sends no DeleteAccountData.
  Decline(EffectOf<Effect::kDeviceKeyRemoval>(token, effect), reply);
}

void KeyEffects::RemoveAccountData(const host_v1::EffectToken& token,
                                   const host_v1::RemoveAccountData& effect,
                                   EffectReply reply) {
  // This host sends no DeleteAccountData.
  Decline(EffectOf<Effect::kRemoveAccountData>(token, effect), reply);
}

}  // namespace phi_datacore::sync
