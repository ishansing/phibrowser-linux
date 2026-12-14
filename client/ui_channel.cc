// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/ui_channel.h"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace phi_client {

struct UiChannel::State {
  State(UiPoster* host, int poll, std::thread::id ui_thread)
      : poster(host), poll_ms(poll), ui(ui_thread) {}

  std::mutex mutex;
  std::deque<std::function<void()>> queue;
  UiPoster* poster;  // Null after Shutdown: a late poster task touches nothing.
  const int poll_ms;
  const std::thread::id ui;
  int retained = 0;
  std::atomic<bool> shutdown{false};  // Written under the lock, read freely.
  bool poll_armed = false;
  bool kick_armed = false;
};

namespace {

using StatePtr = std::shared_ptr<UiChannel::State>;

void RunPoll(void* context);
void RunKick(void* context);

// What to post after the lock is released.
struct Arm {
  UiPoster* poster = nullptr;
  int delay_ms = 0;
  bool kick = false;
};

// The poster's context owns one reference to the state; the task releases it.
void PostRun(const StatePtr& state, const Arm& arm) {
  if (!arm.poster) {
    return;
  }
  arm.poster->PostToUi(arm.kick ? &RunKick : &RunPoll, new StatePtr(state),
                       arm.delay_ms);
}

// Under the lock, UI thread only. Poll timer: armed while retained.
Arm ArmPollLocked(UiChannel::State& s) {
  if (s.shutdown || s.retained == 0 || s.poll_armed) {
    return {};
  }
  s.poll_armed = true;
  return {s.poster, s.poll_ms, false};
}

// One batch. `kick` says which of the two kinds of task this is: each kind
// has its own flag so that at most one of each is pending.
void RunBatch(void* context, bool kick) {
  std::unique_ptr<StatePtr> owner(static_cast<StatePtr*>(context));
  const StatePtr& state = *owner;
  std::deque<std::function<void()>> batch;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    (kick ? state->kick_armed : state->poll_armed) = false;
    if (state->shutdown) {
      return;
    }
    batch.swap(state->queue);
  }
  while (!batch.empty()) {
    if (state->shutdown.load()) {
      break;
    }
    std::function<void()> task = std::move(batch.front());
    batch.pop_front();
    task();
  }
  Arm arm;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    arm = ArmPollLocked(*state);
  }
  PostRun(state, arm);
}

void RunPoll(void* context) {
  RunBatch(context, false);
}
void RunKick(void* context) {
  RunBatch(context, true);
}

}  // namespace

UiChannel::UiChannel(UiPoster* poster, int poll_ms)
    : state_(std::make_shared<State>(poster,
                                     poll_ms,
                                     std::this_thread::get_id())) {}

UiChannel::~UiChannel() {
  Shutdown();
}

bool UiChannel::Post(std::function<void()> task) {
  Arm arm;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->shutdown) {
      return false;
    }
    state_->queue.push_back(std::move(task));
    if (std::this_thread::get_id() == state_->ui && !state_->kick_armed) {
      state_->kick_armed = true;
      arm = {state_->poster, 0, true};
    }
  }
  PostRun(state_, arm);
  return true;
}

void UiChannel::Retain() {
  Arm arm;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->shutdown) {
      return;
    }
    ++state_->retained;
    arm = ArmPollLocked(*state_);
  }
  PostRun(state_, arm);
}

void UiChannel::Release() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  if (state_->retained > 0) {
    --state_->retained;
  }
}

void UiChannel::Shutdown() {
  std::deque<std::function<void()>> dropped;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->shutdown = true;
    state_->poster = nullptr;
    dropped.swap(state_->queue);
  }
  // The dropped closures are destroyed here, outside the lock: a closure's
  // destructor may itself call into the channel.
}

}  // namespace phi_client
