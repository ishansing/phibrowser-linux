// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_EFFECTS_H_
#define DATACORE_RUNTIME_EFFECTS_H_

#include <cstdint>
#include <functional>
#include <span>
#include <string>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

// Encodes |message| into |*bytes| for the core: kTooLarge over the core's
// limit, kInvalidArgument when the bytes do not decode back (an enum value
// its enum lacks: Encode writes it as it is, host_v1.h), else kOk.
template <class M>
CoreStatus EncodeForCore(const M& message, std::string* bytes) {
  *bytes = host_v1::Encode(message);
  if (bytes->size() > host_v1::kMaxMessageBytes) {
    return CoreStatus::kTooLarge;
  }
  return host_v1::Decode<M>(*bytes).has_value() ? CoreStatus::kOk
                                                : CoreStatus::kInvalidArgument;
}

// Sends |completion| to mount |handle| (phi_core_complete_effect_v1);
// kInvalidArgument without a call when no result is set or EncodeForCore
// refuses it.
CoreStatus SendCompletion(CoreApi& api,
                          uint64_t handle,
                          const host_v1::EffectCompletion& completion);

// The answer of an effect: one member of EffectCompletion.result.
using EffectResult = decltype(host_v1::EffectCompletion::result);

// Where a handler sends the answer of one effect (phi_core.h,
// phi_core_complete_effect_v1: each effect is answered exactly once, with
// its token). A small value: keep it, answer later, from any thread, while
// the CoreApi lives; after the mount was joined the core answers
// kInvalidHandle. The status comes back to the caller; the kernel does not
// retry it.
class EffectReply {
 public:
  EffectReply(CoreApi* api, uint64_t handle, host_v1::EffectToken token);

  // Sends |result| under this effect's token. kInvalidArgument without a
  // call when |result| is unset or holds an enum value its enum lacks.
  CoreStatus Answer(EffectResult result) const;

  // Answers this read_device_key or create_device_key effect with the
  // device private key (phi_core_complete_effect_secret_v1, with the
  // token's mount and serial). kInvalidArgument without a call unless
  // |key| is 32 bytes. The caller wipes its own copy afterwards.
  CoreStatus AnswerSecret(std::span<const uint8_t> key) const;
  // Takes the secret that |ticket| announced (for a DeviceKeyRotation
  // effect its handover_ticket): CoreApi::TakeSecret on this mount.
  CoreStatus TakeSecret(
      uint64_t ticket,
      const std::function<void(std::span<const uint8_t>)>& use) const;

  const host_v1::EffectToken& token() const { return token_; }

 private:
  CoreApi* api_;
  uint64_t handle_;
  host_v1::EffectToken token_;
};

// The answer that does nothing and promises nothing, for every kind of
// effect (Swift Effect.declined(), AccountSession.swift): "unavailable",
// "no response", "unresolved" or UNKNOWN, with the effect's token. An
// effect with no kind gets space_observed.unavailable as in Swift; the
// core refuses it as of another kind. A handler that cannot help answers
// with it.
host_v1::EffectCompletion Declined(const host_v1::Effect& effect);

// The handlers of the effects, one interface per family; a family without
// one is answered Declined by the kernel. Called on the pump thread
// (events.h, EventSink), each with the effect's token, its member and the
// reply to answer it with; a handler must not block (Swift
// AccountSession.swift, onEffect).
class SpaceEffects {
 public:
  virtual ~SpaceEffects() = default;
  virtual void ObserveSpace(const host_v1::EffectToken& token,
                            const host_v1::ObserveSpace& effect,
                            EffectReply reply) = 0;
  virtual void HideSpace(const host_v1::EffectToken& token,
                         const host_v1::HideSpace& effect,
                         EffectReply reply) = 0;
};

class ProfileEffects {
 public:
  virtual ~ProfileEffects() = default;
  virtual void ObserveProfiles(const host_v1::EffectToken& token,
                               const host_v1::Empty& effect,
                               EffectReply reply) = 0;
  virtual void CheckProfileNames(const host_v1::EffectToken& token,
                                 const host_v1::CheckProfileNames& effect,
                                 EffectReply reply) = 0;
  virtual void CreateProfile(const host_v1::EffectToken& token,
                             const host_v1::CreateProfile& effect,
                             EffectReply reply) = 0;
  virtual void CompareProfileNames(const host_v1::EffectToken& token,
                                   const host_v1::CompareProfileNames& effect,
                                   EffectReply reply) = 0;
  virtual void RenameProfile(const host_v1::EffectToken& token,
                             const host_v1::RenameProfile& effect,
                             EffectReply reply) = 0;
  virtual void ObserveProfile(const host_v1::EffectToken& token,
                              const host_v1::ObserveProfile& effect,
                              EffectReply reply) = 0;
  virtual void DeleteProfile(const host_v1::EffectToken& token,
                             const host_v1::DeleteProfile& effect,
                             EffectReply reply) = 0;
};

class SyncEffects {
 public:
  virtual ~SyncEffects() = default;
  virtual void ReadDeviceKey(const host_v1::EffectToken& token,
                             const host_v1::Empty& effect,
                             EffectReply reply) = 0;
  virtual void Http(const host_v1::EffectToken& token,
                    const host_v1::HttpRequest& effect,
                    EffectReply reply) = 0;
  virtual void CreateDeviceKey(const host_v1::EffectToken& token,
                               const host_v1::Empty& effect,
                               EffectReply reply) = 0;
  virtual void OpenInvalidationStream(
      const host_v1::EffectToken& token,
      const host_v1::OpenInvalidationStream& effect,
      EffectReply reply) = 0;
  virtual void QuiesceSync(const host_v1::EffectToken& token,
                           const host_v1::QuiesceSync& effect,
                           EffectReply reply) = 0;
  virtual void SyncArtifacts(const host_v1::EffectToken& token,
                             const host_v1::SyncArtifacts& effect,
                             EffectReply reply) = 0;
  virtual void DeviceKeyRotation(const host_v1::EffectToken& token,
                                 const host_v1::DeviceKeyRotation& effect,
                                 EffectReply reply) = 0;
  virtual void DeviceKeyRemoval(const host_v1::EffectToken& token,
                                const host_v1::DeviceKeyRemoval& effect,
                                EffectReply reply) = 0;
  virtual void RemoveAccountData(const host_v1::EffectToken& token,
                                 const host_v1::RemoveAccountData& effect,
                                 EffectReply reply) = 0;
};

// The handlers a mount is opened with (none: every effect is declined).
// They must outlive the mount.
struct Handlers {
  SpaceEffects* spaces = nullptr;
  ProfileEffects* profiles = nullptr;
  SyncEffects* sync = nullptr;
};

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_EFFECTS_H_
