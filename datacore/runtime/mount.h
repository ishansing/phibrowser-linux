// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_MOUNT_H_
#define DATACORE_RUNTIME_MOUNT_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"

namespace phi_datacore::runtime {

// One mounted account of the data core (phi_core.h, account runtime): the
// handle, the pump that takes its events one at a time and hands them to
// the sink and the effect handlers, and the calls that take work and close.
//
// Threads. The kernel starts none and takes no lock. One thread, the pump
// thread, calls PumpOnce; every sink and handler call happens on it. Any
// thread may call Submit, CompleteEffect, Cancel, CancelMount, BeginClose
// and EffectReply::Answer: they go straight to the core, whose calls are
// thread-safe (phi_core.h). JoinClose belongs after the pump returned
// kEnded or kFailed; called while a PumpOnce runs it does nothing. The
// kernel keeps no table of tickets: a Completed can reach the sink before
// Submit returned its ticket, and matching the two is the host's.
// The CoreApi, the sink and the handlers must outlive the mount.
class Mount {
 public:
  struct OpenResult {
    CoreStatus status = CoreStatus::kOk;
    std::unique_ptr<Mount> mount;  // Set when |status| is kOk.
  };
  enum class PumpResult {
    kEvent,  // One event was handed on.
    kIdle,   // Nothing arrived within wait_ms, or a JoinClose runs (the
             // contract above is broken) and nothing was asked.
    kEnded,  // The worker's Closed event was taken (now or before).
    kFailed  // A poll failed or an event did not decode; the pump is over.
  };
  struct SubmitResult {
    CoreStatus status = CoreStatus::kOk;
    uint64_t ticket = 0;  // Set when |status| is kOk.
  };
  enum class JoinStatus {
    kRunning,      // The worker still runs; call again later.
    kJoined,       // Ended; the events nobody took went to the sink.
    kPumpRunning,  // A PumpOnce is in progress: nothing was done.
    kFailed        // The core refused the call or its answer.
  };

  // Starts mounting |request|'s account. The mount status arrives through
  // PumpOnce. A mount that fails to become ready still needs JoinClose.
  static OpenResult Open(CoreApi& api,
                         const host_v1::OpenRequest& request,
                         EventSink& sink,
                         Handlers handlers);

  Mount(const Mount&) = delete;
  Mount& operator=(const Mount&) = delete;
  ~Mount() = default;

  // Takes at most one event, waiting at most |wait_ms|, and hands it on.
  // After kEnded or kFailed it returns the same at once without asking
  // the core again (the core answers an ended worker's poll at once:
  // calling it again would spin).
  PumpResult PumpOnce(uint32_t wait_ms);

  // Accepts |submission| into the core's mailbox. kInvalidArgument without
  // a call when no work is set or an enum value is out of its enum.
  SubmitResult Submit(const host_v1::Submission& submission);
  // Submit for confirm_recovery or join_with_recovery with the recovery
  // code the user typed (phi_core_submit_secret_v1). kInvalidArgument
  // without a call as for Submit. The caller wipes its own copy.
  SubmitResult SubmitSecret(const host_v1::Submission& submission,
                            std::string_view secret);
  // Takes the secret that the Completed of |ticket| announced
  // (phi_core_take_secret_v1; CoreApi::TakeSecret).
  CoreStatus TakeSecret(
      uint64_t ticket,
      const std::function<void(std::span<const uint8_t>)>& use);
  // Sends an effect's answer (EffectReply does the same for one token).
  CoreStatus CompleteEffect(const host_v1::EffectCompletion& completion);
  CoreStatus Cancel(uint64_t ticket, bool* cancelled);
  CoreStatus CancelMount();
  // Asks the core to close; 0 is the core's own deadline. Recorded as
  // asked whatever the core answers. Only the first call reaches the core
  // (which keeps the first deadline anyway, and whose answer to a second
  // call phi_core.h leaves open); a later one returns the first call's
  // answer, or kOk while that call is still in the core.
  CoreStatus BeginClose(uint32_t deadline_ms);
  // Waits at most |wait_ms| for the worker to end; when it has, hands the
  // events nobody took to the sink, on this thread, in order (but the
  // effects, which are never answered after a close). A refusal of the
  // core ends the mount like a failed poll.
  JoinStatus JoinClose(uint32_t wait_ms);

 private:
  Mount(CoreApi& api, uint64_t handle, EventSink& sink, Handlers handlers);

  // Hands one event on; false when the event has no kind.
  bool Dispatch(const host_v1::Event& event);
  void RouteEffect(const host_v1::Effect& effect);
  void Decline(const host_v1::Effect& effect);
  // The pump is over without a Closed event. |refused| and its size say which
  // message of the core was refused, when one was.
  void Fail(EndReport::Refused refused = EndReport::Refused::kNone,
            size_t refused_bytes = 0);
  // Tells the sink how the mount ended, once.
  void End(std::optional<host_v1::CloseReport> report,
           EndReport::Refused refused = EndReport::Refused::kNone,
           size_t refused_bytes = 0);

  CoreApi& api_;
  const uint64_t handle_;
  EventSink& sink_;
  const Handlers handlers_;
  // Set by BeginClose on any thread; |close_answer_| is the core's answer
  // to it.
  std::atomic<bool> close_asked_{false};
  std::atomic<CoreStatus> close_answer_{CoreStatus::kOk};
  // Held by PumpOnce or JoinClose while it runs: the two never overlap, and
  // the members below are touched only by its holder.
  std::atomic<bool> busy_{false};
  // The pump is over: kEnded or kFailed.
  std::optional<PumpResult> over_;
  bool end_reported_ = false;
};

// The IDs an execute submission will create (phi_core.h,
// phi_core_planned_ids_v1): stateless, no mount. |ids| is set when
// |status| is kOk.
struct PlanResult {
  CoreStatus status = CoreStatus::kOk;
  std::optional<host_v1::PlannedIds> ids;
};
PlanResult PlanIds(CoreApi& api, const host_v1::Submission& submission);

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_MOUNT_H_
