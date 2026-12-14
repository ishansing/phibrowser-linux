// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_SYNC_ROUTER_H_
#define DATACORE_SYNC_SYNC_ROUTER_H_

#include <memory>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::runtime {
class Mount;
}  // namespace phi_datacore::runtime

namespace phi_datacore::sync {

// The sync effects of one mount (phi_host.proto, Effect): it answers the
// `http` effect through the platform's HttpPort, runs the invalidation
// stream through its StreamPort (StreamPump; declined without one) and
// hands the device-key and cleanup effects to |others| (declined as the
// kernel declines them when there is none).
//
// The host opens the mount with sink() as its EventSink and the router as
// Handlers.sync, then calls Attach before the first PumpOnce. sink() hands
// every event on to the host's sink unchanged (the Completed of the
// stream's own submissions included) and also gives the stream pump the
// mount's store, each Completed and each StreamClosed; when the mount ends
// (OnEnded), it closes the router.
//
// Threads. The effect methods and sink() are called on the pump thread and
// only post work to the SyncSequence: every request in flight is kept and
// answered there, and the core is called from there. Close() may be called
// from any thread. An answer that arrives after Close() (or after the mount
// ended) is dropped without calling the core: the effect died with the
// mount (phi_host.proto, Effect). Only an answer a sequence task is sending
// while Close() runs on another thread can still reach the core, which
// refuses it as of a closed mount (phi_core.h, complete_effect). The
// platform's request is not cancelled (Mac DataCoreEffects.swift:80-84
// neither). Each callback given to a port holds the router's state weakly:
// after the router is destroyed (which closes it) it does nothing. The
// ports, the host's sink and |others| must outlive the router; the
// sequence must outlive every callback given to a port; the ports, the
// mount and the CoreApi must outlive a sequence task that runs while the
// router is destroyed on another thread. The task that Close() (or the
// destructor) posts ends an open stream even after the router is gone: the
// stream port must outlive the sequence's tasks.
class SyncRouter final : public runtime::SyncEffects {
 public:
  struct Ports {
    SyncSequence* sequence = nullptr;  // Required.
    HttpPort* http = nullptr;          // Required.
    SyncNotes* notes = nullptr;        // Optional.
    StreamPort* stream = nullptr;      // Optional: the stream is declined.
  };

  SyncRouter(Ports ports,
             runtime::EventSink& host,
             runtime::SyncEffects* others = nullptr);
  SyncRouter(const SyncRouter&) = delete;
  SyncRouter& operator=(const SyncRouter&) = delete;
  ~SyncRouter() override;

  // The EventSink to open the mount with.
  runtime::EventSink& sink();

  // The mount the stream's parts are submitted to: after Mount::Open, before
  // the first PumpOnce.
  void Attach(runtime::Mount& mount);

  // Voids every effect in flight: later answers are dropped, and the
  // stream's connection is closed. Idempotent.
  void Close();

  // Closes the stream's connection without closing the router (the cleanup's
  // quiesce barrier); any thread.
  void CloseStream();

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
  class ForwardingSink;
  struct State;

  // Answers |effect| on the calling thread with the kernel's declined form
  // (runtime::Declined), telling the host's sink when the core refuses it.
  void Decline(const host_v1::Effect& effect,
               const runtime::EffectReply& reply);

  runtime::EventSink& host_;
  runtime::SyncEffects* const others_;
  std::shared_ptr<State> state_;
  std::unique_ptr<ForwardingSink> sink_;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_SYNC_ROUTER_H_
