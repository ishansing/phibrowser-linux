// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The fresh sign-in's opener: one fresh sign-in of
// the session at a time, its identity page in a window of its own,
// the window closed before the outcome is told, the user's close of
// the window a cancel. Outcome semantics: Mac AuthManager.swift:1018-1066
// (the Mac client's data-core branch), as AuthSession copied them.

#include "client/fresh_sign_in_opener.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/auth_session.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Outcome = AuthSession::FreshLoginOutcome;
using CallbackResult = AuthSession::CallbackResult;

// The session, the framework and the controller as the opener sees them.
// Like the session, CancelSignIn calls a running `done` with kCancelled at
// once.
class FakePort final : public FreshSignInPort {
 public:
  std::string BeginFreshSignIn(std::function<void(Outcome)> done) override {
    log.push_back("begin");
    if (refuse_begin || this->done) {
      return "";
    }
    this->done = std::move(done);
    return "https://auth.example.test/authorize?prompt=login";
  }
  void CancelSignIn() override {
    log.push_back("cancel");
    Finish(Outcome::kCancelled);
  }
  uint64_t RequestBrowser() override {
    log.push_back("request");
    return token;
  }
  void ExpectBrowserInWindow(uint64_t expected) override {
    log.push_back("expect:" + std::to_string(expected));
  }
  void Navigate(int64_t window, const std::string& url) override {
    log.push_back("navigate:" + std::to_string(window) + ":" + url);
  }
  void CloseWindow() override { log.push_back("close-window"); }

  // The session ends its fresh sign-in with `outcome`.
  void Finish(Outcome outcome) {
    if (done) {
      std::function<void(Outcome)> call = std::move(done);
      done = nullptr;
      call(outcome);
    }
  }

  bool refuse_begin = false;
  uint64_t token = 77;
  std::function<void(Outcome)> done;
  std::vector<std::string> log;
};

class FreshSignInOpenerTest : public testing::Test {
 protected:
  // Begins; the outcomes land in `outcomes_`.
  void Begin() {
    opener_.Begin([this](Outcome outcome) {
      outcomes_.push_back(outcome);
      log_at_result_ = port_.log;
    });
  }

  FakePort port_;
  FreshSignInOpener opener_{&port_};
  std::vector<Outcome> outcomes_;
  std::vector<std::string> log_at_result_;
};

// Linux differs: the identity page is in a window of its own. Mac: the
// fresh URL is BeginSignIn's with prompt=login and max_age=0
// (AuthManager.swift:1037-1041).
TEST_F(FreshSignInOpenerTest, BeginRequestsAndLoads) {
  Begin();
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"begin", "request", "expect:77"}));
  EXPECT_TRUE(opener_.running());
  opener_.OnWindowReady(200);
  EXPECT_EQ(port_.log.back(),
            "navigate:200:https://auth.example.test/authorize?prompt=login");
  EXPECT_TRUE(outcomes_.empty()) << "no timer, no deadline (D-11)";
}

// Refused while signed out, as a guest, while another sign-in
// runs or in re-authentication (the session says ""): no Browser is asked for.
TEST_F(FreshSignInOpenerTest, RefusedWithoutABrowser) {
  port_.refuse_begin = true;
  Begin();
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
  EXPECT_EQ(port_.log, (std::vector<std::string>{"begin"}));
  EXPECT_FALSE(opener_.running());
}

// Choice: a Browser refused ends it as kFailed (not the user's cancel): the
// session's sign-in is cancelled quietly.
TEST_F(FreshSignInOpenerTest, ABrowserRefusalIsAFailure) {
  port_.token = 0;
  Begin();
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
  EXPECT_FALSE(port_.done) << "the session's sign-in ended";
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "cancel"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "expect:0"), 0);
  EXPECT_FALSE(opener_.running());
}

// Mac: the outcome is the session's (AuthManager.swift:1018-1066); the
// window is closed before it is told.
TEST_F(FreshSignInOpenerTest, EachOutcomeClosesTheWindow) {
  for (Outcome outcome : {Outcome::kSignedIn, Outcome::kCancelled,
                          Outcome::kWrongAccount, Outcome::kFailed}) {
    outcomes_.clear();
    port_.log.clear();
    Begin();
    opener_.OnWindowReady(200);
    opener_.OnCallback(CallbackResult::kExchanging);
    port_.Finish(outcome);
    EXPECT_EQ(outcomes_, (std::vector<Outcome>{outcome}));
    ASSERT_FALSE(log_at_result_.empty());
    EXPECT_EQ(log_at_result_.back(), "close-window");
    EXPECT_FALSE(opener_.running());
  }
}

// Linux differs: the user closing the window means cancel.
TEST_F(FreshSignInOpenerTest, UserCloseCancels) {
  Begin();
  opener_.OnWindowReady(200);
  opener_.OnWindowClosedByUser();
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kCancelled}));
  EXPECT_EQ(log_at_result_.back(), "close-window");
  // The Browser's close follows the window's: nothing more.
  opener_.OnBrowserGone();
  EXPECT_EQ(outcomes_.size(), 1u);
}

// Choice: the window closes at the callback, so the Browser's close while
// the code is exchanged changes nothing; the outcome is the exchange's.
TEST_F(FreshSignInOpenerTest, AClosedBrowserAfterTheCallbackChangesNothing) {
  Begin();
  opener_.OnWindowReady(200);
  opener_.OnCallback(CallbackResult::kExchanging);
  opener_.OnBrowserGone();
  opener_.OnWindowClosedByUser();
  EXPECT_TRUE(outcomes_.empty());
  EXPECT_TRUE(port_.done) << "the exchange still runs";
  port_.Finish(Outcome::kSignedIn);
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kSignedIn}));
}

// Choice: the Browser gone before the callback without the user's close (it
// closed itself, no window could be made for it) is a failure.
TEST_F(FreshSignInOpenerTest, ABrowserGoneWhileWaitingIsAFailure) {
  Begin();
  opener_.OnBrowserGone();
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
  EXPECT_FALSE(port_.done);
}

// Choice: a callback the session took without exchanging a code (another
// attempt's state, a logout return) ends it as kFailed: the window is taken
// away at every taken callback.
TEST_F(FreshSignInOpenerTest, ACallbackWithoutAnExchangeIsAFailure) {
  for (CallbackResult result :
       {CallbackResult::kStateMismatch, CallbackResult::kAcknowledged}) {
    outcomes_.clear();
    Begin();
    opener_.OnCallback(result);
    EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
    EXPECT_FALSE(port_.done);
  }
}

// Mac: an error from the tenant is a failure (AuthManager.swift:1055-1062):
// the session's own kFailed, told once.
TEST_F(FreshSignInOpenerTest, ARefusedCallbackIsTheSessionsFailure) {
  Begin();
  port_.Finish(Outcome::kFailed);  // Inside HandleCallbackUrl.
  opener_.OnCallback(CallbackResult::kRefused);
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
}

// Mac: a cancelled interactive sign-in is kCancelled
// (AuthManager.swift:1058-1060); the start over's own cancel (a retry
// cancels first).
TEST_F(FreshSignInOpenerTest, CancelFromTheFlow) {
  Begin();
  opener_.OnWindowReady(200);
  opener_.Cancel();
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kCancelled}));
  EXPECT_EQ(log_at_result_.back(), "close-window");
  opener_.Cancel();  // Nothing runs: nothing happens.
  EXPECT_EQ(outcomes_.size(), 1u);
}

// Choice: a second request while one runs gets kFailed; the open window
// stays.
TEST_F(FreshSignInOpenerTest, ASecondRequestFails) {
  Begin();
  const std::vector<std::string> before = port_.log;
  std::optional<Outcome> second;
  opener_.Begin([&second](Outcome outcome) { second = outcome; });
  EXPECT_EQ(second, Outcome::kFailed);
  EXPECT_EQ(port_.log, before) << "nothing asked, nothing closed";
  EXPECT_TRUE(opener_.running());
  EXPECT_TRUE(outcomes_.empty());
}

// SignOut ends a fresh sign-in with kFailed: the window closed,
// the outcome told.
TEST_F(FreshSignInOpenerTest, SignOutWhileWaiting) {
  Begin();
  port_.Finish(Outcome::kFailed);  // SignOut.
  EXPECT_EQ(outcomes_, (std::vector<Outcome>{Outcome::kFailed}));
  EXPECT_EQ(log_at_result_.back(), "close-window");
  // A Browser that arrives later loads nothing.
  opener_.OnWindowReady(200);
  EXPECT_EQ(port_.log.back(), "close-window");
}

// Choice: the result may start the next one at once (a retry).
TEST_F(FreshSignInOpenerTest, TheResultMayBeginAgain) {
  bool again = false;
  opener_.Begin([this, &again](Outcome) {
    again = true;
    Begin();
  });
  port_.Finish(Outcome::kCancelled);
  EXPECT_TRUE(again);
  EXPECT_TRUE(opener_.running());
  EXPECT_TRUE(port_.done);
}

// Nothing of the sign-in (its address, code, state
// or token) is logged; the opener logs nothing at all.
TEST_F(FreshSignInOpenerTest, NothingLogged) {
  testing::internal::CaptureStderr();
  testing::internal::CaptureStdout();
  Begin();
  opener_.OnWindowReady(200);
  opener_.OnCallback(CallbackResult::kExchanging);
  port_.Finish(Outcome::kSignedIn);
  Begin();
  opener_.OnBrowserGone();
  const std::string out = testing::internal::GetCapturedStdout();
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_EQ(outcomes_,
            (std::vector<Outcome>{Outcome::kSignedIn, Outcome::kFailed}));
  EXPECT_EQ(out, "");
  EXPECT_EQ(err, "");
}

// Choice: an opener that goes while its sign-in runs: the session's later
// `done` reaches nothing. Guard (never red on the stub; ASan in --check
// would catch a use after free).
TEST_F(FreshSignInOpenerTest, ALateOutcomeAfterTheOpenerWent) {
  FakePort port;
  std::vector<Outcome> outcomes;
  {
    FreshSignInOpener opener(&port);
    opener.Begin([&outcomes](Outcome outcome) { outcomes.push_back(outcome); });
  }
  port.Finish(Outcome::kSignedIn);
  EXPECT_TRUE(outcomes.empty());
}

}  // namespace
}  // namespace phi_client
