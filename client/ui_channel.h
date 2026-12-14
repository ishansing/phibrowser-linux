// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_UI_CHANNEL_H_
#define CLIENT_UI_CHANNEL_H_

#include <functional>
#include <memory>

namespace phi_client {

// What the channel needs from its host: run `task(context)` on the UI thread
// after at least `delay_ms`. The Linux shell interface's PostTask is this
// (phi_linux_shell_api.h PostTask, rule 1 and 7: UI thread only, a task may
// never run if the browser shuts down first). Called on the UI thread only.
class UiPoster {
 public:
  virtual ~UiPoster() = default;
  virtual void PostToUi(void (*task)(void*), void* context, int delay_ms) = 0;
};

// Carries closures from any thread to the UI thread, where the framework
// offers no call that is legal off the UI thread.
//
// Mechanism: the UI thread polls. While the channel is retained (Retain /
// Release, UI thread), a poster task re-arms itself every `poll_ms` and runs
// whatever the queue holds, in the order it was queued. While nothing holds
// it, no timer runs and a task posted from a worker waits until the UI
// thread next touches the channel: whoever starts work that will answer
// from a worker must Retain first and Release when the answer has run.
//
// A task posted from the UI thread is scheduled at once (no wait for the
// poll). Tasks run on the UI thread, never inside Post, in order, one batch
// per poster task; a task queued by a running task runs in the next batch.
// After Shutdown pending tasks are dropped and Post returns false.
//
// Safe against the poster running tasks late or never (the framework's
// rule 7): the poster's context is owned by a shared state that outlives
// the channel object; a task that never runs leaks that state at process
// exit, nothing else.
class UiChannel {
 public:
  // Must be built on the UI thread.
  explicit UiChannel(UiPoster* poster, int poll_ms = 20);
  ~UiChannel();
  UiChannel(const UiChannel&) = delete;
  UiChannel& operator=(const UiChannel&) = delete;

  // Any thread. False when the channel is shut down (the closure is
  // dropped, not run).
  bool Post(std::function<void()> task);

  // UI thread. Keep polling while the count is above zero.
  void Retain();
  void Release();

  // UI thread. Drops what is pending; later Post returns false. Idempotent.
  void Shutdown();

  // Opaque; named here so the implementation's helpers can take it.
  struct State;

 private:
  std::shared_ptr<State> state_;
};

}  // namespace phi_client

#endif  // CLIENT_UI_CHANNEL_H_
