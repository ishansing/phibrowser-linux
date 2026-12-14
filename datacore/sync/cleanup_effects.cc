// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/cleanup_effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"

namespace phi_datacore::sync {

namespace {

using host_v1::DeviceKeyRotationStep;
using host_v1::EffectCompletion;
using host_v1::SyncArtifact;
using host_v1::SyncArtifactsStep;
using runtime::CoreStatus;
using runtime::EffectReply;
using runtime::EffectResult;

// The effects' names in phi_host.proto, for the notes.
constexpr std::string_view kQuiesceKind = "quiesce_sync";
constexpr std::string_view kArtifactsKind = "sync_artifacts";
constexpr std::string_view kRotationKind = "device_key_rotation";

// The size of a device key, private or public (phi_core.h, "Secrets").
constexpr size_t kKeyBytes = 32;

// quiesce_sync answered "cannot hold the barrier now" (Swift
// syncNotQuiesced).
EffectResult NotQuiesced() {
  EffectResult result;
  result.emplace<EffectCompletion::kSyncQuiesced>();
  return result;
}

// sync_artifacts answered "cannot say" (Swift syncArtifactsUnavailable).
EffectResult ArtifactsUnavailable() {
  EffectResult result;
  result.emplace<EffectCompletion::kSyncArtifacts>();
  return result;
}

// device_key_rotation answered UNAVAILABLE (Swift
// deviceKeyRotationUnavailable).
EffectResult RotationUnavailable() {
  EffectResult result;
  result.emplace<EffectCompletion::kDeviceKeyRotation>().result =
      host_v1::DeviceKeyRotationResult::kUnavailable;
  return result;
}

// Whether |public_key| is the 32 bytes of |bytes| (a public key of the
// effect, phi_host.proto DeviceKeyRotation: bytes).
bool SameKey(const std::array<uint8_t, kKeyBytes>& public_key,
             const std::string& bytes) {
  return bytes.size() == public_key.size() &&
         std::equal(
             public_key.begin(), public_key.end(), bytes.begin(),
             [](uint8_t a, char b) { return a == static_cast<uint8_t>(b); });
}

void WipeArray(std::array<uint8_t, kKeyBytes>& bytes) {
  volatile uint8_t* const storage = bytes.data();
  for (size_t i = 0; i < bytes.size(); ++i) {
    storage[i] = 0;
  }
}

// The value of one lowercase hexadecimal character; -1 for any other.
int HexValue(uint8_t c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return -1;
}

// Exactly 64 lowercase hexadecimal characters to their 32 bytes; empty
// otherwise (Mac DataCoreSyncCleanup.swift:274-293). The work copy is
// wiped.
SecretBytes DecodeHex(std::span<const uint8_t> hex) {
  if (hex.size() != 2 * kKeyBytes) {
    return {};
  }
  std::array<uint8_t, kKeyBytes> raw{};
  for (size_t i = 0; i < kKeyBytes; ++i) {
    const int high = HexValue(hex[2 * i]);
    const int low = HexValue(hex[(2 * i) + 1]);
    if (high < 0 || low < 0) {
      WipeArray(raw);
      return {};
    }
    raw[i] = static_cast<uint8_t>((high << 4) | low);
  }
  SecretBytes key(raw);
  WipeArray(raw);
  return key;
}

}  // namespace

// The state of CleanupEffects. The ports are fixed and |closed| is set from
// any thread; everything else happens in tasks of the sequence, which hold
// the state weakly, as do the ports' callbacks.
struct CleanupEffects::State {
  explicit State(Ports p) : ports(std::move(p)) {}

  bool open() const { return !closed.load(std::memory_order_acquire); }

  // A callback for a port: its first call posts |next| with the value to
  // the sequence, where it runs while the state lives and is open; later
  // calls are dropped.
  template <class T>
  std::function<void(T)> Then(
      const std::weak_ptr<State>& self,
      std::function<void(State&, const std::weak_ptr<State>&, T)> next) {
    auto called = std::make_shared<std::atomic<bool>>(false);
    SyncSequence* const on = ports.sequence;
    return [self, on, called, next = std::move(next)](T value) {
      if (called->exchange(true, std::memory_order_acq_rel) || self.expired()) {
        return;
      }
      on->Post([self, next, value = std::move(value)] {
        if (const std::shared_ptr<State> state = self.lock();
            state && state->open()) {
          next(*state, self, value);
        }
      });
    };
  }

  // Sends |result|; a refusal is noted with |kind| and the status.
  void Answer(const EffectReply& reply,
              EffectResult result,
              std::string_view kind) const {
    if (!open()) {
      return;
    }
    const CoreStatus status = reply.Answer(std::move(result));
    if (status != CoreStatus::kOk && ports.notes) {
      ports.notes->OnAnswerRefused(kind, status);
    }
  }

  void Quiesce(const std::weak_ptr<State>& self,
               const host_v1::QuiesceSync& ask,
               const EffectReply& reply);
  void Artifacts(const std::weak_ptr<State>& self,
                 const host_v1::SyncArtifacts& ask,
                 const EffectReply& reply);
  void Rotation(const std::weak_ptr<State>& self,
                const host_v1::DeviceKeyRotation& ask,
                const EffectReply& reply);
  void Stage(const std::weak_ptr<State>& self,
             const host_v1::DeviceKeyRotation& ask,
             const EffectReply& reply);
  void Activate(const std::weak_ptr<State>& self,
                const host_v1::DeviceKeyRotation& ask,
                const EffectReply& reply,
                const RotationView& view);
  void Retire(const std::weak_ptr<State>& self,
              const host_v1::DeviceKeyRotation& ask,
              const EffectReply& reply,
              const RotationView& view);
  // Answers |ask| with what the store holds now (Mac :255-267).
  void Report(const std::weak_ptr<State>& self,
              const host_v1::DeviceKeyRotation& ask,
              const EffectReply& reply);
  // Runs |step| on the rotation vault, then Report; UNAVAILABLE when the
  // step answers false.
  void StepThenReport(
      const std::weak_ptr<State>& self,
      const host_v1::DeviceKeyRotation& ask,
      const EffectReply& reply,
      const std::function<void(DeviceKeyRotationVault&,
                               std::function<void(bool)>)>& step);

  const Ports ports;
  std::atomic<bool> closed{false};
};

// The barrier is recorded durably before anything is stopped, so that a
// relaunch keeps it (Mac DataCoreSyncCleanup.swift:171-189).
void CleanupEffects::State::Quiesce(const std::weak_ptr<State>& self,
                                    const host_v1::QuiesceSync& ask,
                                    const EffectReply& reply) {
  const CleanupRecord::Barrier barrier{ask.reference, ask.enrollment_epoch};
  ports.record->Update(
      [barrier](CleanupRecord& record) { record.barrier = barrier; },
      Then<bool>(self, [reference = ask.reference, reply](
                           State& state, const std::weak_ptr<State>& /*self*/,
                           bool recorded) {
        if (!recorded) {
          state.Answer(reply, NotQuiesced(), kQuiesceKind);
          return;
        }
        if (state.ports.quiesce) {
          state.ports.quiesce();
        }
        EffectResult result;
        auto& quiesced = result.emplace<EffectCompletion::kSyncQuiesced>();
        quiesced.quiesced = true;
        quiesced.reference = reference;
        state.Answer(reply, std::move(result), kQuiesceKind);
      }));
}

// Mac DataCoreSyncCleanup.swift:191-212. This host holds none of the artifacts
// (Mac's only held one is the Chromium passphrases), so each listed one is
// absent, which counts as removed.
void CleanupEffects::State::Artifacts(const std::weak_ptr<State>& self,
                                      const host_v1::SyncArtifacts& ask,
                                      const EffectReply& reply) {
  std::vector<host_v1::SyncArtifactEntry> removed;
  for (const host_v1::SyncArtifactEntry& entry : ask.artifacts) {
    // The version-1 allowlist (Swift requestedSyncArtifacts): the values
    // 1 to 11 of phi_host.proto SyncArtifact, without a gap.
    if (entry.artifact < SyncArtifact::kEnrollment ||
        entry.artifact > SyncArtifact::kLegacyMarker) {
      Answer(reply, ArtifactsUnavailable(), kArtifactsKind);
      return;
    }
    // Each once (phi_host.proto, SyncArtifactsState.removed).
    if (std::find(removed.begin(), removed.end(), entry) == removed.end()) {
      removed.push_back(entry);
    }
  }
  // The answer, the four fields echoed (Swift syncArtifactsState).
  auto state_of = [ask, removed](bool barrier_intact, bool receipt) {
    EffectResult result;
    auto& state = result.emplace<EffectCompletion::kSyncArtifacts>();
    state.available = true;
    state.reference = ask.reference;
    state.enrollment_epoch = ask.enrollment_epoch;
    state.retired_revision = ask.retired_revision;
    state.manifest_version = ask.manifest_version;
    state.barrier_intact = barrier_intact;
    state.receipt = receipt;
    state.removed = removed;
    return result;
  };
  ports.record->Read(Then<std::optional<CleanupRecord>>(
      self,
      [ask, reply, state_of](State& state, const std::weak_ptr<State>& weak,
                             const std::optional<CleanupRecord>& record) {
        if (!record) {
          state.Answer(reply, ArtifactsUnavailable(), kArtifactsKind);
          return;
        }
        const bool barrier_intact =
            record->barrier ==
            CleanupRecord::Barrier{ask.reference, ask.enrollment_epoch};
        if (ask.step != SyncArtifactsStep::kRemove) {
          const bool receipt =
              std::find(record->receipts.begin(), record->receipts.end(),
                        ask.reference) != record->receipts.end();
          state.Answer(reply, state_of(barrier_intact, receipt),
                       kArtifactsKind);
          return;
        }
        if (!barrier_intact) {
          state.Answer(reply, ArtifactsUnavailable(), kArtifactsKind);
          return;
        }
        // The receipt, once, before the answer (Mac :201-203).
        state.ports.record->Update(
            [reference = ask.reference](CleanupRecord& changed) {
              if (std::find(changed.receipts.begin(), changed.receipts.end(),
                            reference) == changed.receipts.end()) {
                changed.receipts.push_back(reference);
              }
            },
            state.Then<bool>(
                weak, [reply, state_of](State& after,
                                        const std::weak_ptr<State>& /*self*/,
                                        bool written) {
                  after.Answer(
                      reply,
                      written ? state_of(true, true) : ArtifactsUnavailable(),
                      kArtifactsKind);
                }));
      }));
}

// Mac DataCoreSyncCleanup.swift:214-272.
void CleanupEffects::State::Rotation(const std::weak_ptr<State>& self,
                                     const host_v1::DeviceKeyRotation& ask,
                                     const EffectReply& reply) {
  switch (ask.step) {
    case DeviceKeyRotationStep::kLookup:
      Report(self, ask, reply);
      return;
    case DeviceKeyRotationStep::kStage:
      Stage(self, ask, reply);
      return;
    case DeviceKeyRotationStep::kActivate:
    case DeviceKeyRotationStep::kRetire:
      // Both first read what the store holds.
      ports.rotation->Rotation(
          ask.reference,
          Then<std::optional<RotationView>>(
              self, [ask, reply](State& state, const std::weak_ptr<State>& weak,
                                 const std::optional<RotationView>& view) {
                if (!view) {
                  state.Answer(reply, RotationUnavailable(), kRotationKind);
                } else if (ask.step == DeviceKeyRotationStep::kActivate) {
                  state.Activate(weak, ask, reply, *view);
                } else {
                  state.Retire(weak, ask, reply, *view);
                }
              }));
      return;
    default:  // UNSPECIFIED (Mac :254-255).
      Answer(reply, RotationUnavailable(), kRotationKind);
      return;
  }
}

// The new key, taken once with the handover ticket as 64 lowercase
// hexadecimal characters (the core wipes its buffer when it frees it,
// phi_core.h take_secret), staged under the reference (Mac :220-229).
void CleanupEffects::State::Stage(const std::weak_ptr<State>& self,
                                  const host_v1::DeviceKeyRotation& ask,
                                  const EffectReply& reply) {
  SecretBytes key;
  const CoreStatus taken = reply.TakeSecret(
      ask.handover_ticket,
      [&key](std::span<const uint8_t> hex) { key = DecodeHex(hex); });
  if (taken != CoreStatus::kOk || key.size() != kKeyBytes) {
    Answer(reply, RotationUnavailable(), kRotationKind);
    return;
  }
  // Shared so that the step stays copyable; moved out (and so emptied)
  // by the one call of the step.
  auto held = std::make_shared<SecretBytes>(std::move(key));
  StepThenReport(
      self, ask, reply,
      [reference = ask.reference, held](DeviceKeyRotationVault& vault,
                                        std::function<void(bool)> done) {
        vault.Stage(reference, std::move(*held), std::move(done));
      });
}

// The staged candidate must be the effect's; it replaces the expected old
// key, or takes the place of a key that is gone; any other active key is
// never replaced (Mac :230-248; phi_host.proto, DeviceKeyRotation).
void CleanupEffects::State::Activate(const std::weak_ptr<State>& self,
                                     const host_v1::DeviceKeyRotation& ask,
                                     const EffectReply& reply,
                                     const RotationView& view) {
  if (!view.candidate_public ||
      !SameKey(*view.candidate_public, ask.candidate)) {
    Answer(reply, RotationUnavailable(), kRotationKind);
    return;
  }
  if (view.current_public && SameKey(*view.current_public, ask.candidate)) {
    Report(self, ask, reply);  // Active already.
    return;
  }
  if (view.current_public && !SameKey(*view.current_public, ask.expected_old)) {
    Answer(reply, RotationUnavailable(), kRotationKind);
    return;
  }
  StepThenReport(self, ask, reply,
                 [reference = ask.reference](DeviceKeyRotationVault& vault,
                                             std::function<void(bool)> done) {
                   vault.Activate(reference, std::move(done));
                 });
}

// Only once the candidate is the active key (Mac :249-253).
void CleanupEffects::State::Retire(const std::weak_ptr<State>& self,
                                   const host_v1::DeviceKeyRotation& ask,
                                   const EffectReply& reply,
                                   const RotationView& view) {
  if (!view.current_public || !SameKey(*view.current_public, ask.candidate)) {
    Answer(reply, RotationUnavailable(), kRotationKind);
    return;
  }
  StepThenReport(self, ask, reply,
                 [reference = ask.reference](DeviceKeyRotationVault& vault,
                                             std::function<void(bool)> done) {
                   vault.Retire(reference, std::move(done));
                 });
}

void CleanupEffects::State::StepThenReport(
    const std::weak_ptr<State>& self,
    const host_v1::DeviceKeyRotation& ask,
    const EffectReply& reply,
    const std::function<void(DeviceKeyRotationVault&,
                             std::function<void(bool)>)>& step) {
  step(*ports.rotation,
       Then<bool>(self,
                  [ask, reply](State& state, const std::weak_ptr<State>& weak,
                               bool done) {
                    if (!done) {
                      state.Answer(reply, RotationUnavailable(), kRotationKind);
                      return;
                    }
                    state.Report(weak, ask, reply);
                  }));
}

void CleanupEffects::State::Report(const std::weak_ptr<State>& self,
                                   const host_v1::DeviceKeyRotation& ask,
                                   const EffectReply& reply) {
  ports.rotation->Rotation(
      ask.reference,
      Then<std::optional<RotationView>>(
          self, [ask, reply](State& state, const std::weak_ptr<State>& /*w*/,
                             const std::optional<RotationView>& view) {
            if (!view) {
              state.Answer(reply, RotationUnavailable(), kRotationKind);
              return;
            }
            // Swift deviceKeyRotationState.
            EffectResult result;
            auto& answer =
                result.emplace<EffectCompletion::kDeviceKeyRotation>();
            if (view->current_public) {
              answer.has_current = true;
              answer.current.assign(view->current_public->begin(),
                                    view->current_public->end());
            }
            if (view->candidate_public) {
              answer.result = host_v1::DeviceKeyRotationResult::kPresent;
              answer.reference = ask.reference;
              answer.expected_old = ask.expected_old;
              answer.candidate.assign(view->candidate_public->begin(),
                                      view->candidate_public->end());
              // The candidate is active and no old key is kept (Mac
              // :258-264).
              answer.old_retired =
                  view->current_public == view->candidate_public &&
                  !view->old_kept;
            } else {
              answer.result = host_v1::DeviceKeyRotationResult::kAbsent;
            }
            state.Answer(reply, std::move(result), kRotationKind);
          }));
}

CleanupEffects::CleanupEffects(Ports ports)
    : state_(std::make_shared<State>(std::move(ports))) {}

CleanupEffects::~CleanupEffects() {
  Close();
}

void CleanupEffects::Close() {
  state_->closed.store(true, std::memory_order_release);
}

template <class Member>
void CleanupEffects::PostToState(
    const Member& effect,
    EffectReply reply,
    void (State::*handle)(const std::weak_ptr<State>&,
                          const Member&,
                          const EffectReply&)) {
  const std::weak_ptr<State> weak = state_;
  // A refused task answers nothing (the class comment).
  state_->ports.sequence->Post([weak, effect, reply, handle] {
    if (const std::shared_ptr<State> state = weak.lock();
        state && state->open()) {
      ((*state).*handle)(weak, effect, reply);
    }
  });
}

void CleanupEffects::QuiesceSync(const host_v1::QuiesceSync& effect,
                                 EffectReply reply) {
  PostToState(effect, reply, &State::Quiesce);
}

void CleanupEffects::SyncArtifacts(const host_v1::SyncArtifacts& effect,
                                   EffectReply reply) {
  PostToState(effect, reply, &State::Artifacts);
}

void CleanupEffects::DeviceKeyRotation(const host_v1::DeviceKeyRotation& effect,
                                       EffectReply reply) {
  PostToState(effect, reply, &State::Rotation);
}

}  // namespace phi_datacore::sync
