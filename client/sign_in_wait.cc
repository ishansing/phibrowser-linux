// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/sign_in_wait.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace phi_client {

SignInWait::SignInWait(
    std::function<void(int, std::function<void()>)> post_delayed,
    std::function<void(bool)> show_hint)
    : post_delayed_(std::move(post_delayed)),
      show_hint_(std::move(show_hint)) {}

SignInWait::~SignInWait() {
  *alive_ = false;
}

void SignInWait::SetWaiting(bool waiting) {
  if (waiting == waiting_) {
    return;  // Still waiting: the count goes on (or the hint stays).
  }
  waiting_ = waiting;
  ++generation_;  // The task of the phase before is void.
  if (waiting) {
    const std::shared_ptr<bool> alive = alive_;
    const uint64_t generation = generation_;
    post_delayed_(kTimeoutMs, [this, alive, generation] {
      if (*alive) {
        Fire(generation);
      }
    });
    return;
  }
  if (hint_shown_) {
    hint_shown_ = false;
    show_hint_(false);
  }
}

void SignInWait::Fire(uint64_t generation) {
  // Mac :404-407: only for the phase it was posted for.
  if (generation != generation_ || !waiting_ || hint_shown_) {
    return;
  }
  hint_shown_ = true;
  show_hint_(true);
}

}  // namespace phi_client
