// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/window_fullscreen.h"

#include <cstdint>

namespace phi_client {

WindowFullscreen::Decision WindowFullscreen::OnInstanceRequest(
    int64_t window_id,
    bool presented,
    bool fullscreen) {
  Decision decision;
  if (!presented) {
    if (!fullscreen && window_id == owner_ && target_) {
      // The owner's page ended while its Space was left: the window follows
      // (SpaceManager.swift:11513-11517).
      owner_ = 0;
      target_ = false;
      pending_ = true;
      decision.shell = Action::kExit;
    } else if (fullscreen) {
      // A background page has no window of its own to fill
      // (SpaceManager.swift:11518-11525).
      decision.release_instance = true;
    }
    return decision;
  }
  if (fullscreen == target_) {
    return decision;
  }
  target_ = fullscreen;
  pending_ = true;
  owner_ = fullscreen ? window_id : 0;
  decision.shell = fullscreen ? Action::kEnter : Action::kExit;
  return decision;
}

WindowFullscreen::Action WindowFullscreen::OnUserToggle() {
  target_ = !target_;
  pending_ = true;
  owner_ = 0;
  return target_ ? Action::kEnter : Action::kExit;
}

void WindowFullscreen::OnShellReported(bool fullscreen) {
  if (pending_ && fullscreen != target_) {
    // The state from before the request, still on its way: not the window's
    // answer.
    return;
  }
  pending_ = false;
  target_ = fullscreen;
  if (!fullscreen) {
    owner_ = 0;
  }
}

void WindowFullscreen::OnInstanceGone(int64_t window_id) {
  if (window_id == owner_) {
    owner_ = 0;
  }
}

}  // namespace phi_client
