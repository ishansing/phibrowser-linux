// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_KEY_EFFECTS_H_
#define DATACORE_SYNC_KEY_EFFECTS_H_

#include <functional>
#include <memory>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/effects.h"
#include "datacore/sync/cleanup_effects.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::sync {

// The device-key effects of one mount (phi_host.proto, read_device_key and
// create_device_key), given to SyncRouter as its |others|. The key is read from
// the platform's DeviceKeyVault and goes to the core only through the secret
// call (EffectReply::AnswerSecret); its holder is wiped right after. A key of
// 32 bytes is answered; a store without a key, or a key of another size, is
// answered device_key_missing (Mac DataCoreDeviceKey.swift:48-63). While the
// store cannot be read the effect is held unanswered ("missing" only when the
// store was read and holds no key, since the core then enables a new key) and
// the listener is told; RetryHeld() asks the vault again for every held effect,
// on an input of the platform (a Phi window activated, the pane's Retry). There
// is no timer. The vault is asked for one effect at a time, in order, so that
// one mount never races itself into two keys.
//
// quiesce_sync, sync_artifacts and device_key_rotation go to a CleanupEffects
// when the ports give both a CleanupRecordStore and a DeviceKeyRotationVault;
// without them they are declined as below. device_key_removal and
// remove_account_data (this host sends no DeleteAccountData), `http` and the
// invalidation stream are answered at once with the kernel's declined forms
// (runtime::Declined; the router answers `http` and the stream itself).
//
// Threads. The effect methods are called on the pump thread. The two
// device-key effects only post to the SyncSequence; when it refuses the
// task the effect is not answered (a missing answer could make the core
// enable a new key; the effect dies with the mount). The declined forms
// are sent at once on the pump thread (the core's calls are thread-safe)
// and a refusal is noted on the sequence. Everything else happens on the
// sequence. RetryHeld() and Close() may be called from any thread. After
// Close() (or destruction, which closes) nothing is asked or answered any
// more: a late answer of the vault is dropped and its key wiped. Each
// callback given to the vault holds the state weakly. The ports must
// outlive this object, the sequence every callback given to the vault, and
// the mount's CoreApi every effect held here (until Close(): a held effect
// keeps its EffectReply, effects.h).
class KeyEffects final : public runtime::SyncEffects {
 public:
  struct Ports {
    SyncSequence* sequence = nullptr;      // Required.
    DeviceKeyVault* vault = nullptr;       // Required.
    SyncNotes* notes = nullptr;            // Optional.
    KeyStoreListener* listener = nullptr;  // Optional.
    // The cleanup effects (CleanupEffects): given only when |record| and
    // |rotation| are both set; with one of them missing the three effects
    // are declined. |quiesce| is optional.
    CleanupRecordStore* record = nullptr;
    DeviceKeyRotationVault* rotation = nullptr;
    std::function<void()> quiesce = nullptr;
  };

  explicit KeyEffects(const Ports& ports);
  KeyEffects(const KeyEffects&) = delete;
  KeyEffects& operator=(const KeyEffects&) = delete;
  ~KeyEffects() override;

  // Asks the vault again for every effect held while the store was
  // unreadable. Any thread.
  void RetryHeld();
  // Drops every effect waiting, held or in flight. Any thread; idempotent.
  void Close();

  // runtime::SyncEffects:
  void ReadDeviceKey(const host_v1::EffectToken& token,
                     const host_v1::Empty& effect,
                     runtime::EffectReply reply) override;
  void Http(const host_v1::EffectToken& token,
            const host_v1::HttpRequest& effect,
            runtime::EffectReply reply) override;
  void CreateDeviceKey(const host_v1::EffectToken& token,
                       const host_v1::Empty& effect,
                       runtime::EffectReply reply) override;
  void OpenInvalidationStream(const host_v1::EffectToken& token,
                              const host_v1::OpenInvalidationStream& effect,
                              runtime::EffectReply reply) override;
  void QuiesceSync(const host_v1::EffectToken& token,
                   const host_v1::QuiesceSync& effect,
                   runtime::EffectReply reply) override;
  void SyncArtifacts(const host_v1::EffectToken& token,
                     const host_v1::SyncArtifacts& effect,
                     runtime::EffectReply reply) override;
  void DeviceKeyRotation(const host_v1::EffectToken& token,
                         const host_v1::DeviceKeyRotation& effect,
                         runtime::EffectReply reply) override;
  void DeviceKeyRemoval(const host_v1::EffectToken& token,
                        const host_v1::DeviceKeyRemoval& effect,
                        runtime::EffectReply reply) override;
  void RemoveAccountData(const host_v1::EffectToken& token,
                         const host_v1::RemoveAccountData& effect,
                         runtime::EffectReply reply) override;

 private:
  struct State;

  // Posts a device-key read of |reply|'s effect; nothing when refused.
  void Ask(bool create, const runtime::EffectReply& reply);
  // Answers |effect| at once with runtime::Declined; a refusal is noted on
  // the sequence.
  void Decline(const host_v1::Effect& effect,
               const runtime::EffectReply& reply);

  std::shared_ptr<State> state_;
  // Null without the cleanup ports.
  std::unique_ptr<CleanupEffects> cleanup_;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_KEY_EFFECTS_H_
