// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SIGN_IN_WAIT_H_
#define CLIENT_SIGN_IN_WAIT_H_

#include <cstdint>
#include <functional>
#include <memory>

namespace phi_client {

// The signing-in page's 90 seconds: while the sign-in area shows the waiting
// state, a timer runs; when it fires, the page offers the way back ("Something
// went wrong?" and "Go back and try again") and the waiting state stays, so a
// sign-in that completes later still succeeds (Mac
// LoginViewController.swift:40-42, :400-409, :589-597).
//
// Linux difference: the time counts only while the waiting state is what the
// area shows. When the embedded identity page becomes visible the timer is
// stopped and a hint that shows goes away; each entry into the waiting
// state starts a fresh 90 s (Mac's sign-in runs in the system browser, so
// its page never covers the hint).
//
// The posted task cannot be taken back (PostDelayed, the client's one timer
// seam: client/agent_drive_table.h): a fire that belongs to an earlier
// waiting phase, or comes after this object is gone, does nothing. UI thread.
class SignInWait {
 public:
  static constexpr int kTimeoutMs = 90 * 1000;

  // `post_delayed` runs a task on the UI thread after at least `delay_ms`
  // (LinuxShellController::PostClosure); `show_hint` tells the page to show
  // (true) or drop (false) the way back.
  SignInWait(std::function<void(int, std::function<void()>)> post_delayed,
             std::function<void(bool)> show_hint);
  ~SignInWait();
  SignInWait(const SignInWait&) = delete;
  SignInWait& operator=(const SignInWait&) = delete;

  // Whether the sign-in area shows the waiting state now. A change from
  // false to true starts a fresh 90 s; true again changes nothing; false
  // stops the timer and drops a hint that shows.
  void SetWaiting(bool waiting);

  bool hint_shown() const { return hint_shown_; }

 private:
  void Fire(uint64_t generation);

  const std::function<void(int, std::function<void()>)> post_delayed_;
  const std::function<void(bool)> show_hint_;
  // False once this object is gone: a posted task then does nothing.
  const std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool waiting_ = false;
  bool hint_shown_ = false;
  // Raised at each entry into and exit from the waiting state: a posted
  // task of another generation does nothing.
  uint64_t generation_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_SIGN_IN_WAIT_H_
