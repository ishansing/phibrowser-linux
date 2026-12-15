// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding window: a shell of kind onboarding, the page's bridge
// (validated at this boundary) and the presenter the access state drives
// (Windows PhiOnboardingWindow).

#include "client/onboarding_window.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_state.h"
#include "client/layout_mode.h"
#include "client/oobe_analytics.h"
#include "client/shell_json.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class FakeActions final : public OnboardingActions {
 public:
  void SignIn() override { calls.push_back("sign_in"); }
  void CancelSignIn() override { calls.push_back("cancel_sign_in"); }
  void ContinueAsGuest(bool share) override {
    calls.push_back(share ? "guest:1" : "guest:0");
  }
  void SubmitName(const std::string& name) override {
    calls.push_back("name:" + name);
  }
  void Finish(bool share) override {
    calls.push_back(share ? "finish:1" : "finish:0");
  }
  void Back() override { calls.push_back("back"); }
  void ChooseLayout(LayoutMode mode) override {
    calls.push_back(std::string("layout:") + LayoutModeName(mode));
  }
  void OpenLink(const std::string& url) override {
    calls.push_back("link:" + url);
  }
  void SetLoginArea(const ContentRect& area) override {
    calls.push_back("area:" + std::to_string(area.x) + "," +
                    std::to_string(area.y) + "," + std::to_string(area.width) +
                    "," + std::to_string(area.height));
  }
  void ClosedByUser() override { calls.push_back("closed_by_user"); }
  bool MetricsDefault() const override { return metrics_default; }

  std::vector<std::string> calls;
  bool metrics_default = true;
};

class OnboardingWindowTest : public testing::Test {
 protected:
  OnboardingWindowTest() : window_(&host_) { window_.SetActions(&actions_); }

  // The window is up and its page has said ready.
  ShellId Up() {
    window_.Show(OnboardingPage::kLogin);
    window_.OnPageReady(window_.shell());
    return window_.shell();
  }
  std::string LastPost() const {
    return host_.posts.empty() ? "" : host_.posts.back().json;
  }

  FakeShellHost host_;
  FakeActions actions_;
  OnboardingWindow window_;
};

TEST_F(OnboardingWindowTest, ShowOpensAnOnboardingShellAndShowsIt) {
  window_.Show(OnboardingPage::kLogin);
  const ShellId shell = window_.shell();
  ASSERT_NE(shell, 0);
  EXPECT_EQ(host_.kinds[shell], phi_framework::kShellKindOnboarding);
  EXPECT_EQ(host_.last_width, OnboardingWindow::kWidth);
  EXPECT_EQ(host_.last_height, OnboardingWindow::kHeight);
  ASSERT_EQ(host_.shows.size(), 1u);
  EXPECT_EQ(host_.shows[0], shell);
  EXPECT_TRUE(host_.last_activate);
  EXPECT_TRUE(window_.Owns(shell));
  EXPECT_FALSE(window_.Owns(shell + 1));
}

TEST_F(OnboardingWindowTest, WithNoProfileTheWindowOpensWhenOneLoads) {
  host_.create_succeeds = false;
  window_.Show(OnboardingPage::kLogin);
  EXPECT_EQ(window_.shell(), 0);
  EXPECT_TRUE(window_.wanted());
  host_.create_succeeds = true;
  window_.OnProfileLoaded();
  EXPECT_NE(window_.shell(), 0);
  EXPECT_EQ(host_.create_calls, 2);
}

TEST_F(OnboardingWindowTest, AProfileLoadWithNoOnboardingWantedOpensNothing) {
  window_.OnProfileLoaded();
  EXPECT_EQ(host_.create_calls, 0);
}

TEST_F(OnboardingWindowTest, ShowTwiceMovesThePageAndOpensOneWindow) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSigningIn);
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(window_.shell(), shell);
  EXPECT_TRUE(JsonEq(R"("signingIn")", Member(LastPost(), "page")))
      << LastPost();
}

TEST_F(OnboardingWindowTest, ThePageGetsItsStateWhenItIsReady) {
  actions_.metrics_default = false;
  window_.Show(OnboardingPage::kLogin);
  EXPECT_TRUE(host_.posts.empty()) << "nothing is posted before ready";
  window_.OnPageReady(window_.shell());
  ASSERT_EQ(host_.posts.size(), 1u);
  EXPECT_EQ(host_.posts[0].shell, window_.shell());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"onb_state","page":"login","sign_in_failed":false,)"
      R"("sign_in_timed_out":false,)"
      R"("prefilled_name":"","name_status":"idle","metrics_default":false,)"
      R"("busy":false,"token_save_failed":false,)"
      R"("session_may_return":false,"guest_offered":true,)"
      R"("close_button":"trailing"})",
      host_.posts[0].json));
}

// A window opened again after a close (a sign-out, a guest's Sign in)
// sends a state the page can read: the same first state as the first
// window's (ui/src/bridge/onboarding-protocol.ts drops a name status it does
// not know, and with it the whole state).
TEST_F(OnboardingWindowTest, AWindowOpenedAgainStartsFromTheFirstState) {
  Up();
  const std::string first = host_.posts.front().json;
  window_.Close();
  window_.Show(OnboardingPage::kLogin);
  window_.OnPageReady(window_.shell());
  EXPECT_EQ(first, LastPost());
}

// Mac LoginViewController.swift:26-30: the
// login page a guest opens offers no "Continue as guest", and the client
// refuses that view whatever the page sends.
TEST_F(OnboardingWindowTest, AGuestsLoginPageOffersNoGuestView) {
  const ShellId shell = Up();
  window_.SetGuestOffered(false);
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "guest_offered")))
      << LastPost();
  const size_t posts = host_.posts.size();
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_guest_view"})");
  EXPECT_EQ(OnboardingPage::kLogin, window_.page());
  EXPECT_EQ(posts, host_.posts.size());
  // Offered again, the view is there as before.
  window_.SetGuestOffered(true);
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_guest_view"})");
  EXPECT_EQ(OnboardingPage::kGuestPrivacy, window_.page());
}

// Mac LoginController.swift:186-189: a window that is up is put in front
// again (makeKeyAndOrderFront), on the page it is on.
TEST_F(OnboardingWindowTest, RaisePutsTheWindowInFrontOnItsPage) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSigningIn);
  const size_t shows = host_.shows.size();
  host_.last_activate = false;
  window_.Raise();
  ASSERT_EQ(shows + 1, host_.shows.size());
  EXPECT_EQ(shell, host_.shows.back());
  EXPECT_TRUE(host_.last_activate);
  EXPECT_EQ(OnboardingPage::kSigningIn, window_.page());
  EXPECT_EQ(1, host_.create_calls);
}

TEST_F(OnboardingWindowTest, RaiseWithNoWindowWantedOpensNothing) {
  window_.Raise();
  EXPECT_EQ(0, host_.create_calls);
  EXPECT_TRUE(host_.shows.empty());
}

// A wanted window whose shell went without the user's close (or never came):
// Raise opens it again on its page, so "Sign in" is never a dead row.
TEST_F(OnboardingWindowTest, RaiseOpensAWantedWindowThatIsGone) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSigningIn);
  host_.Destroy(shell);
  window_.OnShellClosed(shell);
  window_.Raise();
  EXPECT_EQ(2, host_.create_calls);
  ASSERT_NE(0, window_.shell());
  window_.OnPageReady(window_.shell());
  EXPECT_TRUE(JsonEq(R"("signingIn")", Member(LastPost(), "page")))
      << LastPost();
}

TEST_F(OnboardingWindowTest, EachPageOfTheFlowHasItsName) {
  Up();
  const struct {
    OnboardingPage page;
    const char* name;
  } cases[] = {{OnboardingPage::kLogin, "login"},
               {OnboardingPage::kSigningIn, "signingIn"},
               {OnboardingPage::kGuestPrivacy, "guestPrivacy"},
               {OnboardingPage::kSetName, "setName"},
               {OnboardingPage::kNextSteps, "nextSteps"}};
  for (const auto& c : cases) {
    window_.Show(c.page);
    EXPECT_TRUE(
        JsonEq(std::string("\"") + c.name + "\"", Member(LastPost(), "page")))
        << c.name << ": " << LastPost();
  }
}

TEST_F(OnboardingWindowTest, TheStateOfThePageFollowsTheSetters) {
  Up();
  window_.SetSignInFailed(true);
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "sign_in_failed")));
  window_.SetSignInTimedOut(true);
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "sign_in_timed_out")));
  window_.SetPrefilledName("Ann");
  EXPECT_TRUE(JsonEq(R"("Ann")", Member(LastPost(), "prefilled_name")));
  window_.SetNameStatus("saving");
  EXPECT_TRUE(JsonEq(R"("saving")", Member(LastPost(), "name_status")));
  window_.SetBusy(true);
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "busy")));
  window_.SetTokenSaveFailed(true);
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "token_save_failed")));
  window_.SetSessionMayReturn(true);
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "session_may_return")));
}

TEST_F(OnboardingWindowTest, TheIntentsOfThePageReachTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_sign_in"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_cancel_sign_in"})");
  window_.Show(OnboardingPage::kSetName);
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_name","text":"Ann"})");
  window_.Show(OnboardingPage::kNextSteps);
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"onb_finish","share_metrics":false})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_back"})");
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"onb_login_area","x":1,"y":2,"width":3,"height":4})");
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"sign_in", "cancel_sign_in", "name:Ann",
                                      "finish:0", "back", "area:1,2,3,4"}));
}

// The layout page's choice reaches the actions only from the
// layout page and only for a layout this client builds.
TEST_F(OnboardingWindowTest, TheLayoutChoiceReachesTheActionsFromItsPageOnly) {
  const ShellId shell = Up();
  constexpr char kPerf[] =
      R"({"v":1,"type":"onb_layout","text":"performance"})";
  for (OnboardingPage page :
       {OnboardingPage::kLogin, OnboardingPage::kSigningIn,
        OnboardingPage::kGuestPrivacy, OnboardingPage::kSetName,
        OnboardingPage::kNextSteps}) {
    window_.Show(page);
    window_.OnPageMessage(shell, kPerf);
  }
  EXPECT_TRUE(actions_.calls.empty());
  window_.Show(OnboardingPage::kLayout);
  EXPECT_TRUE(JsonEq(R"("layout")", Member(LastPost(), "page"))) << LastPost();
  window_.OnPageMessage(shell, kPerf);
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"onb_layout","text":"balanced"})");
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"layout:performance",
                                                      "layout:balanced"}));
}

TEST_F(OnboardingWindowTest, ALayoutThisClientDoesNotBuildChangesNothing) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kLayout);
  for (const char* json : {
           R"({"v":1,"type":"onb_layout","text":"comfortable"})",
           R"({"v":1,"type":"onb_layout","text":""})",
           R"({"v":1,"type":"onb_layout"})",
           R"({"v":1,"type":"onb_layout","text":5})",
       }) {
    window_.OnPageMessage(shell, json);
  }
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(JsonEq(R"("layout")", Member(LastPost(), "page")));
}

TEST_F(OnboardingWindowTest, BackOnTheLayoutPageIsAskedOfTheActions) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kLayout);
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_back"})");
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"back"}));
}

// Windows: the guest page's Begin works only on that page with
// the legal box ticked, phi_onboarding_window.cc:1985-1989): the page asks
// for the guest view, the client puts the page on it, and only then does a
// guest message with the consent count.
TEST_F(OnboardingWindowTest,
       TheGuestChoiceNeedsTheViewTheClientShowedAndConsent) {
  const ShellId shell = Up();
  constexpr char kGuest[] =
      R"({"v":1,"type":"onb_guest","share_metrics":true,"consent":true})";
  window_.OnPageMessage(shell, kGuest);  // The client never showed the view.
  EXPECT_TRUE(actions_.calls.empty());
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_guest_view"})");
  EXPECT_TRUE(JsonEq(R"("guestPrivacy")", Member(LastPost(), "page")))
      << LastPost();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"onb_guest","share_metrics":true,"consent":false})");
  EXPECT_TRUE(actions_.calls.empty()) << "no consent, no guest";
  window_.OnPageMessage(shell, kGuest);
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"guest:1"}));
}

TEST_F(OnboardingWindowTest, TheGuestViewIsAskedForOnlyFromTheLoginPage) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kNextSteps);
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_guest_view"})");
  EXPECT_TRUE(JsonEq(R"("nextSteps")", Member(LastPost(), "page")));
}

TEST_F(OnboardingWindowTest, BackLeavesTheGuestViewForTheLoginPage) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kGuestPrivacy);
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_back"})");
  EXPECT_TRUE(JsonEq(R"("login")", Member(LastPost(), "page")));
  EXPECT_TRUE(actions_.calls.empty()) << "the signed-in Back is not asked";
}

// A step the client has not shown cannot be skipped (Windows has the pages in
// order and each button only on its page).
TEST_F(OnboardingWindowTest, AStepTheClientHasNotShownIsNotSkipped) {
  const ShellId shell = Up();
  constexpr char kFinish[] =
      R"({"v":1,"type":"onb_finish","share_metrics":true})";
  constexpr char kName[] = R"({"v":1,"type":"onb_name","text":"Ann"})";
  constexpr char kBack[] = R"({"v":1,"type":"onb_back"})";
  for (OnboardingPage page :
       {OnboardingPage::kLogin, OnboardingPage::kSigningIn,
        OnboardingPage::kSetName}) {
    window_.Show(page);
    window_.OnPageMessage(shell, kFinish);
    window_.OnPageMessage(shell, kBack);
  }
  for (OnboardingPage page :
       {OnboardingPage::kLogin, OnboardingPage::kSigningIn,
        OnboardingPage::kNextSteps, OnboardingPage::kGuestPrivacy}) {
    window_.Show(page);
    window_.OnPageMessage(shell, kName);
  }
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(OnboardingWindowTest, OnlyTheTwoConsentLinksMayBeOpened) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/privacy/"})");
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/terms/"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"onb_link","text":"file:///etc/passwd"})");
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/privacy/x"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"onb_link","text":"http://evil.example/"})");
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"link:http://phibrowser.com/privacy/",
                                      "link:http://phibrowser.com/terms/"}));
}

TEST_F(OnboardingWindowTest, AMalformedOrForeignMessageDoesNothing) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, "");
  window_.OnPageMessage(shell, "not json");
  window_.OnPageMessage(shell, R"({"v":2,"type":"onb_sign_in"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"tab_new"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_guest"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"onb_guest","share_metrics":true})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_name"})");
  window_.OnPageMessage(shell, nullptr);
  // Another shell's message is not ours.
  window_.OnPageMessage(shell + 5, R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(OnboardingWindowTest, ClosingByTheUserIsAskedOfTheAccessStateNotDone) {
  const ShellId shell = Up();
  window_.OnCloseRequested(shell);
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"closed_by_user"}));
  EXPECT_TRUE(host_.closes.empty()) << "the window waits for the answer";
}

// The page's close button is the user's close of rule 10, the same
// path as the frame's close button (OnCloseRequested), also after the grant.
TEST_F(OnboardingWindowTest, ThePagesCloseButtonIsTheUsersClose) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_close"})");
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"closed_by_user"}));
  EXPECT_TRUE(host_.closes.empty()) << "the window waits for the answer";
  window_.HoldClose();
  window_.Close();
  window_.OnPageMessage(shell, R"({"v":1,"type":"onb_close"})");
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"closed_by_user", "closed_by_user"}));
  window_.OnPageMessage(shell + 1, R"({"v":1,"type":"onb_close"})");
  EXPECT_EQ(actions_.calls.size(), 2u) << "another shell's is not ours";
}

// The close button goes on the side where the desktop's layout puts close;
// the right side when the layout names no close; none with the
// system's frame (--phi-system-frame), whose own button closes it.
TEST_F(OnboardingWindowTest, TheCloseButtonFollowsTheDesktopsLayout) {
  const ShellId shell = Up();
  const auto close_button = [&] {
    const std::optional<base::DictValue> post =
        base::JSONReader::ReadDict(LastPost(), base::JSON_PARSE_RFC);
    const std::string* side = post ? post->FindString("close_button") : nullptr;
    return side ? *side : std::string("?");
  };
  EXPECT_EQ(close_button(), "trailing");
  window_.OnFrame(shell, MakeWindowFrame(0, "close:minimize"));
  EXPECT_EQ(close_button(), "leading");
  window_.OnFrame(shell, MakeWindowFrame(0, "minimize:maximize,close"));
  EXPECT_EQ(close_button(), "trailing");
  window_.OnFrame(shell, MakeWindowFrame(0, ":"));
  EXPECT_EQ(close_button(), "trailing");
  window_.OnFrame(shell, MakeWindowFrame(0, "close:minimize"));
  window_.OnFrame(shell, MakeWindowFrame(phi_framework::kShellFrameSystem,
                                         "close:minimize"));
  EXPECT_EQ(close_button(), "none");
}

TEST_F(OnboardingWindowTest, AFrameThatChangesNothingPostsNothing) {
  const ShellId shell = Up();
  const size_t posts = host_.posts.size();
  window_.OnFrame(shell, MakeWindowFrame(0, "minimize:close"));
  EXPECT_EQ(host_.posts.size(), posts);
  window_.OnFrame(shell + 1, MakeWindowFrame(0, "close:"));
  EXPECT_EQ(host_.posts.size(), posts) << "another shell's frame is not ours";
}

TEST_F(OnboardingWindowTest, CloseClosesTheShellAndForgetsIt) {
  const ShellId shell = Up();
  window_.Close();
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], shell);
  EXPECT_EQ(window_.shell(), 0);
  EXPECT_FALSE(window_.wanted());
  // Nothing is posted to a closed window.
  const size_t posts = host_.posts.size();
  window_.SetBusy(true);
  EXPECT_EQ(host_.posts.size(), posts);
}

TEST_F(OnboardingWindowTest, ShowAfterCloseOpensANewWindow) {
  Up();
  window_.Close();
  window_.Show(OnboardingPage::kLogin);
  EXPECT_EQ(host_.create_calls, 2);
  EXPECT_NE(window_.shell(), 0);
}

TEST_F(OnboardingWindowTest, AHeldCloseWaitsForTheRelease) {
  const ShellId shell = Up();
  window_.HoldClose();
  window_.Close();
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(window_.shell(), shell);
  window_.ReleaseClose();
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(window_.shell(), 0);
}

// Access was granted and the window waits for the Phi window's Browser: the
// page is still there for a moment, and what it sends must not undo the
// close (a Show from an intent would cancel it).
TEST_F(OnboardingWindowTest,
       EveryIntentAfterTheGrantIsIgnoredAndTheCloseHolds) {
  const ShellId shell = Up();
  window_.HoldClose();
  window_.Close();
  for (
      const char* json : {
          R"({"v":1,"type":"onb_sign_in"})",
          R"({"v":1,"type":"onb_cancel_sign_in"})",
          R"({"v":1,"type":"onb_guest","share_metrics":true})",
          R"({"v":1,"type":"onb_name","text":"Ann"})",
          R"({"v":1,"type":"onb_finish","share_metrics":true})",
          R"({"v":1,"type":"onb_back"})",
          R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/terms/"})",
          R"({"v":1,"type":"onb_login_area","x":1,"y":2,"width":3,"height":4})",
      }) {
    window_.OnPageMessage(shell, json);
  }
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.size() << " reached";
  window_.ReleaseClose();
  EXPECT_EQ(host_.closes.size(), 1u) << "the pending close survived";
  EXPECT_EQ(window_.shell(), 0);
}

TEST_F(OnboardingWindowTest, AReleaseWithNoCloseWaitingClosesNothing) {
  Up();
  window_.HoldClose();
  window_.ReleaseClose();
  EXPECT_TRUE(host_.closes.empty());
  // The hold is gone: the next Close is at once.
  window_.Close();
  EXPECT_EQ(host_.closes.size(), 1u);
}

TEST_F(OnboardingWindowTest, TheEventsOfAnotherShellAreNotOurs) {
  const ShellId shell = Up();
  window_.OnCloseRequested(shell + 3);
  window_.OnPageReady(shell + 3);
  window_.OnShellClosed(shell + 3);
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_EQ(window_.shell(), shell);
}

TEST_F(OnboardingWindowTest, AShellThatDiedOnItsOwnIsForgotten) {
  const ShellId shell = Up();
  window_.OnShellClosed(shell);
  EXPECT_EQ(window_.shell(), 0);
}

// The onboarding's usage events, Mac's
// OnboardingWindowController (OW) and LoginController (LC) calls of its
// OOBEAnalyticsSession, made by the window. The sink writes into the
// actions' log, so the order against the actions shows.
class OnboardingOobeTest : public OnboardingWindowTest {
 protected:
  OnboardingOobeTest() {
    window_.SetOobeSink([this](const OobeAnalyticsSession::Event& event) {
      events_.push_back(event);
      std::string entry = std::string("oobe:") + event.name;
      if (event.step) {
        entry += std::string(":") + event.step;
      }
      actions_.calls.push_back(entry);
    });
  }
  // The events as "name:step" (step left out where the event has none).
  std::vector<std::string> Log() const {
    std::vector<std::string> log;
    for (const std::string& call : actions_.calls) {
      if (call.rfind("oobe:", 0) == 0) {
        log.push_back(call.substr(5));
      }
    }
    return log;
  }
  void Sends(ShellId shell, const char* json) {
    window_.OnPageMessage(shell, json);
  }

  std::vector<OobeAnalyticsSession::Event> events_;
};

// Mac OW:224-231, LC:199: viewed only once the window shows its page; here
// when the page is ready.
TEST_F(OnboardingOobeTest, TheFirstPageIsViewedWhenThePageIsReady) {
  window_.Show(OnboardingPage::kLogin);
  EXPECT_TRUE(Log().empty());
  window_.OnPageReady(window_.shell());
  ASSERT_EQ(Log(), std::vector<std::string>({"oobe_step_viewed:login"}));
  EXPECT_EQ(events_[0].step_index, 1);
  EXPECT_FALSE(events_[0].is_guest);
  // The state is sent again for many reasons: the step is viewed once.
  window_.SetBusy(true);
  window_.SetSignInFailed(true);
  EXPECT_EQ(Log().size(), 1u);
}

// Test 3, the account path. Forward moves complete the step (OW:213-222,
// :22-25, :116-123, :68-103); Back does not (OW:337-343); the last page's
// Finish completes it and finishes (OW:359-366, :233-235).
TEST_F(OnboardingOobeTest, TheAccountPath) {
  Up();
  window_.Show(OnboardingPage::kSigningIn);  // Still the login step.
  window_.Show(OnboardingPage::kLogin);      // A retry: the same step.
  window_.Show(OnboardingPage::kSigningIn);
  window_.Show(OnboardingPage::kSetName);
  window_.Show(OnboardingPage::kLayout);
  window_.Show(OnboardingPage::kSetName);  // Back.
  window_.Show(OnboardingPage::kLayout);
  window_.Show(OnboardingPage::kNextSteps);
  window_.Show(OnboardingPage::kLayout);  // Back.
  window_.Show(OnboardingPage::kNextSteps);
  window_.FinishOobe(/*guest=*/false);
  ASSERT_EQ(Log(), std::vector<std::string>({
                       "oobe_step_viewed:login",
                       "oobe_step_completed:login",
                       "oobe_step_viewed:set_name",
                       "oobe_step_completed:set_name",
                       "oobe_step_viewed:layout_selection",
                       "oobe_step_viewed:set_name",
                       "oobe_step_completed:set_name",
                       "oobe_step_viewed:layout_selection",
                       "oobe_step_completed:layout_selection",
                       "oobe_step_viewed:next_step",
                       "oobe_step_viewed:layout_selection",
                       "oobe_step_completed:layout_selection",
                       "oobe_step_viewed:next_step",
                       "oobe_step_completed:next_step",
                       "oobe_finished",
                   }));
  EXPECT_FALSE(events_.back().is_guest);
  EXPECT_EQ(events_.back().steps_completed, 6);
  EXPECT_EQ(events_[3].step_index, 2);
  EXPECT_EQ(events_[4].step_index, 4);
  EXPECT_EQ(events_[9].step_index, 6);
  for (const OobeAnalyticsSession::Event& event : events_) {
    EXPECT_GE(event.duration_seconds, 0);
    EXPECT_GE(event.total_duration_seconds, 0);
  }
}

// Test 4: a finished account's sign-in goes straight in (OW:278-284): the
// login step is completed and the last step is login.
TEST_F(OnboardingOobeTest, AFinishedAccountsSignIn) {
  Up();
  window_.Show(OnboardingPage::kSigningIn);
  window_.FinishOobe(/*guest=*/false);
  ASSERT_EQ(Log(), std::vector<std::string>({"oobe_step_viewed:login",
                                             "oobe_step_completed:login",
                                             "oobe_finished"}));
  EXPECT_EQ(events_.back().steps_completed, 1);
}

// Test 5, the guest path: the guest view completes login (OW:26-28,
// :355-357), its Back does not (OW:33-37), the confirmation finishes with
// two steps (OW:237-241).
TEST_F(OnboardingOobeTest, TheGuestPath) {
  const ShellId shell = Up();
  Sends(shell, R"({"v":1,"type":"onb_guest_view"})");
  Sends(shell, R"({"v":1,"type":"onb_back"})");
  Sends(shell, R"({"v":1,"type":"onb_guest_view"})");
  window_.FinishOobe(/*guest=*/true);
  ASSERT_EQ(Log(), std::vector<std::string>({
                       "oobe_step_viewed:login",
                       "oobe_step_completed:login",
                       "oobe_step_viewed:guest_privacy",
                       "oobe_step_viewed:login",
                       "oobe_step_completed:login",
                       "oobe_step_viewed:guest_privacy",
                       "oobe_step_completed:guest_privacy",
                       "oobe_finished",
                   }));
  EXPECT_TRUE(events_[2].is_guest);
  EXPECT_EQ(events_[2].step_index, 2);
  EXPECT_TRUE(events_.back().is_guest);
  EXPECT_EQ(events_.back().steps_completed, 2);
}

// Test 6: the user's close (LC:200-209) interrupts, before the access side
// hears of it; the client's close afterwards adds nothing (LC:641-653).
TEST_F(OnboardingOobeTest, TheUsersCloseInterrupts) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSetName);
  window_.OnCloseRequested(shell);
  ASSERT_GE(actions_.calls.size(), 2u);
  EXPECT_EQ(actions_.calls[actions_.calls.size() - 2],
            "oobe:oobe_interrupted:set_name");
  EXPECT_EQ(actions_.calls.back(), "closed_by_user");
  const OobeAnalyticsSession::Event& event = events_.back();
  EXPECT_EQ(event.step_index, 2);
  EXPECT_FALSE(event.is_guest);
  EXPECT_EQ(std::string(event.reason), "window_closed");
  const size_t count = events_.size();
  window_.Close();
  window_.RecordAppTermination();
  EXPECT_EQ(events_.size(), count);
}

// The page's own close button is the user's close too: the same path as
// the frame's (Mac LoginController.swift:200-209).
TEST_F(OnboardingOobeTest, ThePagesCloseButtonInterrupts) {
  const ShellId shell = Up();
  Sends(shell, R"({"v":1,"type":"onb_close"})");
  ASSERT_EQ(Log().back(), "oobe_interrupted:login");
}

// LC:641-653: a close by the client ends the session silently.
TEST_F(OnboardingOobeTest, TheClientsCloseEndsSilently) {
  const ShellId shell = Up();
  window_.Close();
  window_.OnShellClosed(shell);
  window_.RecordAppTermination();
  window_.FinishOobe(/*guest=*/false);
  ASSERT_EQ(Log(), std::vector<std::string>({"oobe_step_viewed:login"}));
}

// Test 7 (the window's half): quitting mid-onboarding is app_terminated
// (AppController.swift:402, LC:655-658, OW:247-249); once.
TEST_F(OnboardingOobeTest, TheAppsTerminationInterrupts) {
  Up();
  window_.Show(OnboardingPage::kSetName);
  window_.RecordAppTermination();
  window_.RecordAppTermination();
  ASSERT_EQ(Log().back(), "oobe_interrupted:set_name");
  EXPECT_EQ(Log().size(), 4u);
  EXPECT_EQ(std::string(events_.back().reason), "app_terminated");
}

// The quit chord in the onboarding window closes it as the user's close
// does, and the session ends as app_terminated: on Mac Cmd+Q ends it in
// applicationWillTerminate (AppController.swift:392-403, OW:247-249), the
// window's close observer never runs first.
TEST_F(OnboardingOobeTest, TheQuitChordInterruptsAsAppTerminated) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSetName);
  window_.OnQuitRequested(shell);
  ASSERT_GE(actions_.calls.size(), 2u);
  EXPECT_EQ(actions_.calls[actions_.calls.size() - 2],
            "oobe:oobe_interrupted:set_name");
  EXPECT_EQ(actions_.calls.back(), "closed_by_user");
  EXPECT_EQ(std::string(events_.back().reason), "app_terminated");
  const size_t count = events_.size();
  window_.RecordAppTermination();
  EXPECT_EQ(events_.size(), count);
}

// A close that comes while a quit is under way (the shell closes the window
// when the last Phi window of the quit goes) is the quit's: app_terminated.
// Without a quit the same close stays window_closed.
TEST_F(OnboardingOobeTest, ACloseDuringAQuitIsAppTerminated) {
  bool quitting = false;
  window_.SetQuitUnderWay([&quitting] { return quitting; });
  ShellId shell = Up();
  window_.OnCloseRequested(shell);
  EXPECT_EQ(std::string(events_.back().reason), "window_closed");
  window_.OnShellClosed(shell);
  quitting = true;
  window_.Show(OnboardingPage::kLogin);
  shell = Up();
  window_.OnCloseRequested(shell);
  EXPECT_EQ(std::string(events_.back().reason), "app_terminated");
}

// After the finish nothing more: neither the close nor the exit (Mac
// OOBEAnalyticsSession.swift:98, :113, :147-151).
TEST_F(OnboardingOobeTest, NothingAfterTheFinish) {
  const ShellId shell = Up();
  window_.FinishOobe(/*guest=*/false);
  const size_t count = events_.size();
  window_.OnCloseRequested(shell);
  window_.RecordAppTermination();
  EXPECT_EQ(events_.size(), count);
}

// Each opening of the window is a new session (Mac: a new window
// controller per showLoginWindow, LC:180-199), e.g. a
// guest's later sign-in or a sign-out.
TEST_F(OnboardingOobeTest, AWindowOpenedAgainIsANewSession) {
  const ShellId shell = Up();
  window_.FinishOobe(/*guest=*/true);
  window_.Close();
  window_.OnShellClosed(shell);
  Up();
  ASSERT_EQ(Log().back(), "oobe_step_viewed:login");
  window_.RecordAppTermination();
  ASSERT_EQ(Log().back(), "oobe_interrupted:login");
}

// The same while a held close has not closed the window yet: a new flow
// shown in it is a new session (a Linux choice for the held
// window; Mac makes a new window controller, LoginController.swift:180-199).
TEST_F(OnboardingOobeTest, ANewFlowInAWindowWhoseCloseIsHeldIsANewSession) {
  Up();
  window_.HoldClose();
  window_.FinishOobe(/*guest=*/true);
  window_.Close();
  window_.Show(OnboardingPage::kLogin);
  ASSERT_EQ(Log().back(), "oobe_step_viewed:login");
  EXPECT_EQ(Log().size(), 4u);
}

// A window that went without the user's close and is raised again keeps
// its session (a Linux choice: it is the same flow on the same page).
TEST_F(OnboardingOobeTest, AWindowRaisedAgainKeepsItsSession) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kGuestPrivacy);
  window_.OnShellClosed(shell);
  window_.Raise();
  window_.OnPageReady(window_.shell());
  ASSERT_EQ(Log(), std::vector<std::string>(
                       {"oobe_step_viewed:login", "oobe_step_completed:login",
                        "oobe_step_viewed:guest_privacy"}));
}

// No sink: nothing to report to, and nothing breaks (a guard; a Linux choice:
// the window works without analytics, as with an unconfigured uploader).
TEST_F(OnboardingWindowTest, WithoutASinkNothingBreaks) {
  const ShellId shell = Up();
  window_.Show(OnboardingPage::kSetName);
  window_.FinishOobe(/*guest=*/false);
  window_.OnCloseRequested(shell);
  window_.RecordAppTermination();
  EXPECT_EQ(actions_.calls, std::vector<std::string>({"closed_by_user"}));
}

}  // namespace
}  // namespace phi_client
