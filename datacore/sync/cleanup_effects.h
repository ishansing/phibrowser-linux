// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_CLEANUP_EFFECTS_H_
#define DATACORE_SYNC_CLEANUP_EFFECTS_H_

#include <functional>
#include <memory>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/effects.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::sync {

// The three effects of the cleanup of an account's sync state
// (phi_host.proto, ABI 1.43: quiesce_sync, sync_artifacts,
// device_key_rotation), answered as Mac answers them
// (DataCoreSyncCleanup.swift:135-294, DataCoreCleanupEffects) from the
// CleanupRecordStore and the DeviceKeyRotationVault. KeyEffects owns one.
//
// - quiesce_sync: the barrier {reference, epoch} is recorded durably, then
//   the |quiesce| hook runs (it stops what the host runs for sync on this
//   mount: the client's sync host binds it to
//   SyncRouter::CloseStream()), then the answer is
//   quiesced. A barrier not recorded answers not quiesced and runs nothing.
// - sync_artifacts: this host holds none of the eleven artifacts, so every
// listed one counts as removed, once each, in the effect's
//   order; REMOVE needs the barrier and records the receipt before the
//   answer. A value outside the allowlist, an unreadable record or a
//   failed write answers unavailable.
// - device_key_rotation: LOOKUP, STAGE (the new key taken with the
//   handover ticket as 64 lowercase hexadecimal characters), ACTIVATE and
//   RETIRE with Mac's guards; every step answers what the store holds
//   afterwards, anything that fails answers UNAVAILABLE.
//
// Threads. The effect methods are called on the pump thread and only post
// to the SyncSequence (a refused task answers nothing: the effect dies with
// the mount); every step and answer then happens on the sequence. Each port
// callback holds the state weakly and its first call counts. After Close()
// (any thread, idempotent; the destructor closes) nothing is asked or
// answered any more, and a late callback is dropped. A refused answer is
// told to |notes| (kind and status only). Nothing of a key, a reference or
// a ticket goes to a note. The ports must outlive this object, the sequence
// every callback given to a port, and the mount's CoreApi every effect
// waiting here until Close().
class CleanupEffects {
 public:
  struct Ports {
    SyncSequence* sequence = nullptr;            // Required.
    CleanupRecordStore* record = nullptr;        // Required.
    DeviceKeyRotationVault* rotation = nullptr;  // Required.
    SyncNotes* notes = nullptr;                  // Optional.
    std::function<void()> quiesce = nullptr;     // Optional; on the sequence.
  };

  explicit CleanupEffects(Ports ports);
  CleanupEffects(const CleanupEffects&) = delete;
  CleanupEffects& operator=(const CleanupEffects&) = delete;
  ~CleanupEffects();

  void Close();

  // Pump thread.
  void QuiesceSync(const host_v1::QuiesceSync& effect,
                   runtime::EffectReply reply);
  void SyncArtifacts(const host_v1::SyncArtifacts& effect,
                     runtime::EffectReply reply);
  void DeviceKeyRotation(const host_v1::DeviceKeyRotation& effect,
                         runtime::EffectReply reply);

 private:
  struct State;

  // Posts |handle| of |effect| to the sequence; it runs while the state
  // lives and is open.
  template <class Member>
  void PostToState(const Member& effect,
                   runtime::EffectReply reply,
                   void (State::*handle)(const std::weak_ptr<State>&,
                                         const Member&,
                                         const runtime::EffectReply&));

  std::shared_ptr<State> state_;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_CLEANUP_EFFECTS_H_
