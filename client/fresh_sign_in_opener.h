// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FRESH_SIGN_IN_OPENER_H_
#define CLIENT_FRESH_SIGN_IN_OPENER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "client/auth_session.h"

namespace phi_client {

// What the opener needs of the auth session, the framework and the shell
// controller. A seam: the unit test needs neither.
class FreshSignInPort {
 public:
  using Outcome = AuthSession::FreshLoginOutcome;
  virtual ~FreshSignInPort() = default;
  // AuthSession::BeginFreshSignIn: the authorize URL, or "" (refused, and
  // `done` is never called).
  virtual std::string BeginFreshSignIn(std::function<void(Outcome)> done) = 0;
  // AuthSession::CancelSignIn: a running fresh sign-in's `done` hears
  // kCancelled.
  virtual void CancelSignIn() = 0;
  // An off-the-record Browser (the onboarding sign-in's kind of Browser,
  // FrameworkPort::RequestIncognitoSpaceBrowser); 0 when refused.
  virtual uint64_t RequestBrowser() = 0;
  // LinuxShellController::ExpectSignInWindowBrowser.
  virtual void ExpectBrowserInWindow(uint64_t token) = 0;
  // Loads `url` into the Browser's tab.
  virtual void Navigate(int64_t window_id, const std::string& url) = 0;
  // LinuxShellController::CloseSignInWindow.
  virtual void CloseWindow() = 0;
};

// The fresh interactive sign-in of the signed-in account: the sync
// service's start over asks for an access token whose
// sign-in time is new (Mac AuthManager.reauthenticateInteractively,
// Mac's data-core branch AuthManager.swift:1018-1066). Mac shows the
// identity page in the system's browser (AuthManager+Provider.swift:11-29);
// Linux shows it in a Phi window of its own that holds only the sign-in
// Browser. Never touches the onboarding's sign-in (the
// Account's authorize_url, its 90 s wait): no timer, no deadline.
// UI thread.
class FreshSignInOpener {
 public:
  using Outcome = AuthSession::FreshLoginOutcome;
  using Result = std::function<void(Outcome)>;

  explicit FreshSignInOpener(FreshSignInPort* port);
  ~FreshSignInOpener();
  FreshSignInOpener(const FreshSignInOpener&) = delete;
  FreshSignInOpener& operator=(const FreshSignInOpener&) = delete;

  // Starts it. `result` is called exactly once: with the session's outcome,
  // or kFailed at once while one runs (the running one goes on), when the
  // session refuses (signed out, a guest, another sign-in under way,
  // re-authentication), or when no Browser can be had. The window closes
  // before `result` is called.
  void Begin(Result result);
  // The flow gave up: the session's sign-in is cancelled (kCancelled).
  void Cancel();
  bool running() const { return state_ != State::kIdle; }

  // The framework handed a callback to the session (ClientDelegate::
  // OnAuthCallbackUrl) and the session answered `result`.
  void OnCallback(AuthSession::CallbackResult result);
  // The window's Browser has its tab: the identity page is loaded.
  void OnWindowReady(int64_t window_id);
  // The user closed the window: cancel.
  void OnWindowClosedByUser();
  // The window's Browser is gone without the user's close.
  void OnBrowserGone();

 private:
  enum class State { kIdle, kWaiting, kExchanging };
  // The session's `done` of attempt `attempt`.
  void OnDone(uint64_t attempt, Outcome outcome);
  // Ends the running attempt as kFailed: the session's sign-in is cancelled
  // without its outcome reaching the caller.
  void Fail();
  // Leaves the running state; a later `done` of it is dropped.
  Result Take();

  FreshSignInPort* const port_;
  State state_ = State::kIdle;
  uint64_t attempt_ = 0;
  std::string url_;
  Result result_;
  // Read by the session's `done`, which may outlive the opener.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_FRESH_SIGN_IN_OPENER_H_
