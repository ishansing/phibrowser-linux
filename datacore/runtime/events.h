// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_EVENTS_H_
#define DATACORE_RUNTIME_EVENTS_H_

#include <cstddef>
#include <optional>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

// How a mount ended (Swift AccountSession.ending): |closed_by_host| when
// the host had asked for the close (Mount::BeginClose) and the worker's
// Closed event says CLEAN, UNCLEAN or NOT_MOUNTED; |report| is that
// event's report, none when the pump failed or an event did not decode.
// |refused| says why a message the core sent (a polled event or the
// JoinResult) ended the mount, and |refused_bytes| is its size: the host
// logs it. Nothing of the message's content is kept.
struct EndReport {
  enum class Refused {
    kNone,        // A Closed event, or the core refused the call.
    kTooLarge,    // Over host_v1::kMaxMessageBytes; not decoded.
    kNotDecoded,  // No message of this schema.
  };

  bool closed_by_host = false;
  std::optional<host_v1::CloseReport> report;
  Refused refused = Refused::kNone;
  size_t refused_bytes = 0;

  bool operator==(const EndReport&) const = default;
};

// What a mount tells its host, one method per member of the core's Event
// (phi_host.proto, Event) but the effects, which go to the handlers
// (effects.h). Every method is called on the thread that calls
// Mount::PumpOnce (Mount::JoinClose for the events the pump never took)
// and must not block it. The defaults do nothing, so that a host overrides
// only what it needs.
class EventSink {
 public:
  virtual ~EventSink() = default;

  virtual void OnMountReady(const host_v1::MountReady& /*ready*/) {}
  virtual void OnMountRetrying(const host_v1::MountRetrying& /*retrying*/) {}
  virtual void OnMountUnavailable(
      const host_v1::MountUnavailable& /*unavailable*/) {}
  // ScanProgress of the verification scan (Event.verification).
  virtual void OnVerificationProgress(
      const host_v1::ScanProgress& /*progress*/) {}
  // ScanProgress of the close checkpoint (Event.closing).
  virtual void OnClosingProgress(const host_v1::ScanProgress& /*progress*/) {}
  // The result of a submission, by its ticket. It can arrive before
  // Mount::Submit returned that ticket to its caller.
  virtual void OnCompleted(const host_v1::Completed& /*completed*/) {}
  virtual void OnChanged(const host_v1::Changed& /*changed*/) {}
  virtual void OnPinScopeApplied(const host_v1::PinScopeApplied& /*applied*/) {}
  virtual void OnSyncStatus(const host_v1::SyncStatusChanged& /*status*/) {}
  virtual void OnSyncReport(const host_v1::SyncReport& /*report*/) {}
  virtual void OnStreamClosed(const host_v1::StreamClosed& /*closed*/) {}
  virtual void OnChromiumInvalidation(
      const host_v1::ChromiumInvalidation& /*invalidation*/) {}
  virtual void OnChromiumKeysChanged() {}
  virtual void OnStartOverNotice() {}
  virtual void OnMigrationSession(const host_v1::MigrationStatus& /*status*/) {}
  // Once per mount: the worker's Closed event, a failed poll or an event
  // that did not decode. Nothing arrives after it but the events a
  // JoinClose hands over.
  virtual void OnEnded(const EndReport& /*end*/) {}
  // The core refused an answer the kernel itself gave to an effect no
  // handler took (effects.h, Declined).
  virtual void OnEffectAnswerFailed(const host_v1::EffectToken& /*token*/,
                                    CoreStatus /*status*/) {}
};

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_EVENTS_H_
