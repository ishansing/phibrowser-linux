// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_STREAM_PUMP_H_
#define DATACORE_SYNC_STREAM_PUMP_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/effects.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::runtime {
class Mount;
}  // namespace phi_datacore::runtime

namespace phi_datacore::sync {

// The account's invalidation stream on the host side (phi_host.proto,
// OpenInvalidationStream, StreamBytes, StreamEnded, StreamClosed; Mac
// DataCoreStream.swift, DataCoreStreams): at most one connection, opened for
// the core's effect, its head answered once, its body handed to the core in
// parts of at most 65,536 bytes, one submission at a time, its end after
// the last part was taken. The connection is closed, with no retry, when a
// part is not taken, when the core closes the stream and when the mount
// closes.
//
// Threads. Every method but Attach and MarkClosed runs on the sequence
// (SyncRouter posts them); the events of a connection hop to the sequence
// themselves. The pump keeps no clock: a silent stream is the core's
// (its watchdog), the connect limit the platform's.
class StreamPump : public std::enable_shared_from_this<StreamPump> {
 public:
  static constexpr size_t kMaxPart = 65536;  // phi_host.proto, StreamBytes.

  StreamPump(SyncSequence* sequence, StreamPort* port, SyncNotes* notes);
  StreamPump(const StreamPump&) = delete;
  StreamPump& operator=(const StreamPump&) = delete;
  ~StreamPump();

  // Any thread, before the first effect: the mount the parts are submitted
  // to.
  void Attach(runtime::Mount* mount);
  // Any thread: the mount closes. Nothing is submitted or answered after
  // it; Close() then ends the connection on the sequence.
  void MarkClosed();

  // The mount's store (MountReady.store), named by every submission.
  void SetStore(std::string store);
  // The core's OpenInvalidationStream effect.
  void Open(const host_v1::EffectToken& token,
            const host_v1::OpenInvalidationStream& effect,
            const runtime::EffectReply& reply);
  // A Completed event for |ticket|: its StreamDelivery outcome, or none
  // when it holds something else (failed, cancelled, ...).
  void OnCompleted(uint64_t ticket,
                   std::optional<host_v1::StreamDeliveryOutcome> outcome);
  // The core's StreamClosed event.
  void OnStreamClosed(const host_v1::EffectToken& stream);
  // Ends the current connection (the quiesce barrier, Mac
  // AccountDataCore.swift:320-326); an open not yet answered is answered
  // no_response. Later opens work.
  void CloseStream();
  // The mount's close: ends the current connection, answers nothing.
  void Close();

 private:
  class Events;
  struct Run;

  // The current run if it is |run| and the mount is not closed, else null.
  Run* Live(uint64_t run);
  // Answers the open effect; a refusal is told to the notes.
  runtime::CoreStatus Answer(const runtime::EffectReply& reply,
                             runtime::EffectResult result);
  void Head(uint64_t run, StreamResponseHead head);
  void Bytes(uint64_t run, const std::string& bytes);
  // The connection is over by itself: OnEnded or OnNoResponse.
  void Finished(uint64_t run);
  // Submits the next part, or the end after the last, unless one waits for
  // its delivery.
  void Next();
  // Closes the current connection and forgets it; nothing more is
  // submitted or answered for it.
  void Drop();

  SyncSequence* const sequence_;
  StreamPort* const port_;
  SyncNotes* const notes_;
  std::atomic<runtime::Mount*> mount_{nullptr};
  std::atomic<bool> closed_{false};
  std::string store_;
  std::unique_ptr<Run> current_;
  uint64_t next_run_ = 1;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_STREAM_PUMP_H_
