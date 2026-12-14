// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/fresh_sign_in_opener.h"

#include <cstdint>
#include <string>
#include <utility>

#include "client/auth_session.h"

namespace phi_client {

FreshSignInOpener::FreshSignInOpener(FreshSignInPort* port) : port_(port) {}

FreshSignInOpener::~FreshSignInOpener() {
  *alive_ = false;
}

void FreshSignInOpener::Begin(Result result) {
  if (state_ != State::kIdle) {
    // One at a time; the open window stays.
    result(Outcome::kFailed);
    return;
  }
  const uint64_t attempt = ++attempt_;
  std::string url =
      port_->BeginFreshSignIn([this, alive = alive_, attempt](Outcome outcome) {
        if (*alive) {
          OnDone(attempt, outcome);
        }
      });
  if (url.empty()) {
    // The session refused: no Browser is asked for.
    result(Outcome::kFailed);
    return;
  }
  state_ = State::kWaiting;
  url_ = std::move(url);
  result_ = std::move(result);
  const uint64_t token = port_->RequestBrowser();
  if (token == 0) {
    Fail();
    return;
  }
  port_->ExpectBrowserInWindow(token);
}

void FreshSignInOpener::Cancel() {
  if (state_ != State::kIdle) {
    port_->CancelSignIn();  // The session's kCancelled ends it (OnDone).
  }
}

void FreshSignInOpener::OnCallback(AuthSession::CallbackResult result) {
  if (state_ != State::kWaiting) {
    return;
  }
  switch (result) {
    case AuthSession::CallbackResult::kExchanging:
      // The window closes at the callback; the exchange's
      // outcome comes through `done`.
      state_ = State::kExchanging;
      return;
    case AuthSession::CallbackResult::kStateMismatch:
    case AuthSession::CallbackResult::kAcknowledged:
      // Taken, so the window is taken away (HideLoginBrowser), with no code
      // exchanged: the sign-in cannot go on.
      Fail();
      return;
    case AuthSession::CallbackResult::kRefused:
    case AuthSession::CallbackResult::kNotOurs:
      return;  // The session told `done` already, or it was not ours.
  }
}

void FreshSignInOpener::OnWindowReady(int64_t window_id) {
  if (state_ == State::kWaiting) {
    port_->Navigate(window_id, url_);
  }
}

void FreshSignInOpener::OnWindowClosedByUser() {
  if (state_ == State::kWaiting) {
    // The user's close means cancel.
    port_->CancelSignIn();
  }
}

void FreshSignInOpener::OnBrowserGone() {
  if (state_ == State::kWaiting) {
    Fail();
  }
}

void FreshSignInOpener::OnDone(uint64_t attempt, Outcome outcome) {
  if (attempt != attempt_ || state_ == State::kIdle) {
    return;
  }
  Result result = Take();
  port_->CloseWindow();
  result(outcome);
}

void FreshSignInOpener::Fail() {
  Result result = Take();
  port_->CancelSignIn();  // Its `done` lands on an ended attempt.
  port_->CloseWindow();
  result(Outcome::kFailed);
}

FreshSignInOpener::Result FreshSignInOpener::Take() {
  ++attempt_;
  state_ = State::kIdle;
  url_.clear();
  return std::exchange(result_, nullptr);
}

}  // namespace phi_client
