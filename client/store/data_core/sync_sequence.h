// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SYNC_SEQUENCE_H_
#define CLIENT_STORE_DATA_CORE_SYNC_SEQUENCE_H_

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "datacore/sync/ports.h"

namespace phi_client::data_core {

// The SyncSequence of the data core's sync (datacore/sync/ports.h) on one
// thread of its own: tasks run there one after another, in the order they were
// posted. The thread starts with the first Post. Stop() ends the taking: Post
// answers false from then on, the task in hand finishes, and the tasks still
// queued are neither run nor destroyed (they go with the process, as the
// mounts' threads do at exit).
class ThreadSyncSequence final : public phi_datacore::sync::SyncSequence {
 public:
  ThreadSyncSequence() = default;
  ThreadSyncSequence(const ThreadSyncSequence&) = delete;
  ThreadSyncSequence& operator=(const ThreadSyncSequence&) = delete;
  // Tests only (the process's is never destroyed): stops, joins and
  // destroys the tasks still queued without running them.
  ~ThreadSyncSequence() override;

  // Any thread; never runs |task| inside the call.
  bool Post(std::function<void()> task) override;
  // Any thread: takes no more tasks. Idempotent.
  void Stop();

 private:
  void Run();

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::function<void()>> tasks_;
  bool stopped_ = false;
  std::thread thread_;
};

// The process's sequence, shared by every mount's sync (the kernel needs it
// to outlive every callback given to a port, and a port's callback can come
// after its mount is gone): made at the first call, never destroyed.
ThreadSyncSequence& ProcessSyncSequence();

// At the process's exit, before the mounts close: the process's sequence
// takes no more tasks (nothing when it was never made). A port or vault a
// closing mount would release on it is then left to the process.
void StopProcessSyncSequence();

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_SYNC_SEQUENCE_H_
