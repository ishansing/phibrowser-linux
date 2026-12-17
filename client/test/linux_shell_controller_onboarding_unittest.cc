// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding window inside the shell controller: behind the
// access gate the start-up Browser is held, hidden, in the onboarding window;
// the sign-in Browser is shown there; a link given to the program behind the
// gate opens in the first Phi window; the onboarding window goes only after
// that window shows its Browser. Mac: SpaceSessionControllersManager.swift
// :121-131 (the dangling window), AppController.swift :557-570 and :1491-1520
// (links held until access); Windows: phi_coordinator.cc :2425-2440, :5232-
// 5250.

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_state.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/onboarding_window.h"
#include "client/shell_json.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = false;
};

class FakeActions final : public OnboardingActions {
 public:
  void SignIn() override { calls.push_back("sign_in"); }
  void CancelSignIn() override {}
  void ContinueAsGuest(bool) override {}
  void SubmitName(const std::string&) override {}
  void ChooseLayout(LayoutMode) override {}
  void Finish(bool) override {}
  void Back() override {}
  void OpenLink(const std::string&) override {}
  void SetLoginArea(const ContentRect&) override {}
  void ClosedByUser() override { calls.push_back("closed_by_user"); }
  bool MetricsDefault() const override { return true; }
  std::vector<std::string> calls;
};

class FakeLoginListener final
    : public LinuxShellController::LoginBrowserListener {
 public:
  void OnLoginBrowserReady(int64_t window) override { ready.push_back(window); }
  void OnLoginBrowserShown(int64_t window) override { shown.push_back(window); }
  void OnLoginBrowserClosed(int64_t window) override {
    closed.push_back(window);
  }
  void OpenLoginLink(const std::string& url) override { links.push_back(url); }
  std::vector<int64_t> ready, shown, closed;
  std::vector<std::string> links;
};

class ViewOf {
 public:
  ViewOf(int64_t window, std::vector<std::string> urls)
      : urls_(std::move(urls)) {
    for (const std::string& url : urls_) {
      phi_framework::TabSnapshotView tab;
      tab.url = url.c_str();
      tabs_.push_back(tab);
    }
    view.window = phi_framework::WindowId{window};
    view.tabs = tabs_.data();
    view.tab_count = tabs_.size();
  }
  phi_framework::WindowSnapshotView view;

 private:
  std::vector<std::string> urls_;
  std::vector<phi_framework::TabSnapshotView> tabs_;
};

class OnboardingControllerTest : public testing::Test {
 protected:
  OnboardingControllerTest()
      : controller_(&host_, &NoResource, 10, 13), window_(&host_) {
    source_.spaces = {Space("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetAccessGate(&gate_);
    controller_.SetOnboarding(&window_);
    controller_.SetLoginBrowserListener(&listener_);
    window_.SetActions(&actions_);
  }
  void TearDown() override { host_.RunTasks(); }

  // Gate shut, first profile loaded: the onboarding window is up.
  ShellId OnboardingUp() {
    window_.Show(OnboardingPage::kLogin);
    controller_.OnProfileLoaded();
    return window_.shell();
  }

  // A snapshot of `window` whose only, active tab last committed `url`.
  void Committed(int64_t window, const char* url, bool loading = false) {
    phi_framework::TabSnapshotView tab;
    tab.url = url;
    tab.active = true;
    tab.loading = loading;
    phi_framework::WindowSnapshotView view;
    view.window = phi_framework::WindowId{window};
    view.tabs = &tab;
    view.tab_count = 1;
    controller_.OnWindowChanged(view,
                                phi_framework::WindowChangeReason::kNavigation);
  }

  // The "open <window> <url>" calls of the tab backend.
  std::vector<std::string> Opened() const {
    std::vector<std::string> out;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open ", 0) == 0) {
        out.push_back(call);
      }
    }
    return out;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeGate gate_;
  FakeActions actions_;
  FakeLoginListener listener_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  OnboardingWindow window_;
};

TEST_F(OnboardingControllerTest, TheFirstProfileOpensOnlyTheOnboardingWindow) {
  const ShellId onboarding = OnboardingUp();
  ASSERT_NE(onboarding, 0);
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(host_.kinds[onboarding], phi_framework::kShellKindOnboarding);
}

TEST_F(OnboardingControllerTest, AProfileThatLoadsAfterTheRequestOpensIt) {
  host_.create_succeeds = false;
  window_.Show(OnboardingPage::kLogin);
  host_.create_succeeds = true;
  controller_.OnProfileLoaded();
  EXPECT_NE(window_.shell(), 0);
  EXPECT_EQ(host_.kinds[window_.shell()], phi_framework::kShellKindOnboarding);
}

TEST_F(OnboardingControllerTest, TheStartupBrowserIsHeldHiddenInTheWindow) {
  const ShellId onboarding = OnboardingUp();
  EXPECT_EQ(framework_.ChromiumBrowser(100), onboarding);
  EXPECT_TRUE(controller_.IsParked(100));
  EXPECT_TRUE(host_.presents.empty()) << "a held Browser is never shown";
  EXPECT_EQ(host_.create_calls, 1) << "and it makes no Phi window";
}

TEST_F(OnboardingControllerTest,
       EveryBrowserBehindTheGateIsHeldNotJustTheFirst) {
  const ShellId onboarding = OnboardingUp();
  framework_.ChromiumBrowser(100);
  EXPECT_EQ(framework_.ChromiumBrowser(101), onboarding);
  EXPECT_TRUE(controller_.IsParked(101));
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_EQ(host_.create_calls, 1);
}

TEST_F(OnboardingControllerTest, ABrowserThatClosesIsNoLongerHeld) {
  OnboardingUp();
  framework_.ChromiumBrowser(100);
  controller_.OnBrowserWindowClosing(100);
  EXPECT_FALSE(controller_.IsParked(100));
  EXPECT_FALSE(controller_.OwnsInstance(100));
}

TEST_F(OnboardingControllerTest, WithoutAnOnboardingWindowTheBrowserIsBare) {
  controller_.SetOnboarding(nullptr);
  controller_.OnProfileLoaded();
  EXPECT_EQ(framework_.ChromiumBrowser(100), 0);
}

TEST_F(OnboardingControllerTest,
       ABrowserBeforeTheWindowExistsOpensTheWindowFirst) {
  host_.create_succeeds = false;
  window_.Show(OnboardingPage::kLogin);  // No profile when asked.
  host_.create_succeeds = true;
  // No OnProfileLoaded yet reached the window: the Browser comes first.
  const ShellId shell = framework_.ChromiumBrowser(100);
  EXPECT_EQ(shell, window_.shell());
  EXPECT_NE(shell, 0);
  EXPECT_TRUE(controller_.IsParked(100));
}

TEST_F(OnboardingControllerTest, ThePageOfTheOnboardingWindowReachesIt) {
  const ShellId onboarding = OnboardingUp();
  controller_.OnShellPageReady(onboarding);
  ASSERT_EQ(host_.posts.size(), 1u);
  EXPECT_EQ(host_.posts[0].shell, onboarding);
  controller_.OnShellPageMessage(onboarding, R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"sign_in"}));
  controller_.OnShellCloseRequested(onboarding);
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"sign_in", "closed_by_user"}));
  EXPECT_TRUE(host_.close_requests.empty())
      << "the user's close of this window is the access state's to answer";
}

// The page draws the close button on the side where the desktop's
// layout puts close, so the window's frame reaches it.
TEST_F(OnboardingControllerTest, TheFrameOfTheOnboardingWindowReachesItsPage) {
  const ShellId onboarding = OnboardingUp();
  controller_.OnShellPageReady(onboarding);
  controller_.OnShellFrame(onboarding, 0, "close:minimize");
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_EQ(host_.posts.back().shell, onboarding);
  EXPECT_EQ(Member(host_.posts.back().json, "close_button"), R"("leading")")
      << host_.posts.back().json;
  EXPECT_EQ(host_.create_calls, 1) << "and it makes no Phi window";
}

TEST_F(OnboardingControllerTest, OnlyTheQuitChordMeansAnythingInTheWindow) {
  const ShellId onboarding = OnboardingUp();
  bool handled = false;
  controller_.OnShellKey(onboarding, 0, 0x4E, 1 /*ctrl*/, &handled);
  EXPECT_TRUE(handled) << "swallowed, like any reserved chord";
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_EQ(host_.create_calls, 1) << "Ctrl+N opens no Phi window";
  handled = false;
  controller_.OnShellKey(onboarding, 0, 0x51, 1, &handled);
  EXPECT_EQ(actions_.calls, (std::vector<std::string>{"closed_by_user"}));
}

// A guest signs in in the same window beside the Phi window: the quit chord
// there is the application's quit (Mac phi_app_controller_mac.mm:1233-1271),
// and every other reserved chord still does nothing.
TEST_F(OnboardingControllerTest, BesideAPhiWindowTheQuitChordAsksToQuit) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  const ShellId phi = host_.shows.back();
  framework_.ChromiumBrowser(100);
  controller_.OnOverlayReady(phi);
  window_.Show(OnboardingPage::kLogin);
  const ShellId sign_in = window_.shell();
  ASSERT_NE(sign_in, 0);
  host_.RunTasks();
  const int creates = host_.create_calls;
  const size_t shows = host_.shows.size();
  const size_t overlay = host_.overlay_log.size();
  bool handled = false;
  controller_.OnShellKey(sign_in, 0, 0x4E, 1 /*ctrl*/, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates) << "Ctrl+N opens no Phi window";
  EXPECT_EQ(host_.shows.size(), shows);
  EXPECT_EQ(host_.overlay_log.size(), overlay);
  handled = false;
  controller_.OnShellKey(sign_in, 0, 0x51, 1, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty()) << "nobody closed the window";
  EXPECT_EQ(host_.shows.back(), phi) << "the question is on the Phi window";
  const std::string prefix = "post:" + std::to_string(phi) + ":";
  int questions = 0;
  for (const std::string& line : host_.overlay_log) {
    questions += line.rfind(prefix, 0) == 0 &&
                 OverlayHas(line.substr(prefix.size()), R"({"kind":"dialog"})");
  }
  EXPECT_EQ(questions, 1);
  EXPECT_EQ(host_.quit_requests, 0) << "asked first";
}

TEST_F(OnboardingControllerTest, TheSignInBrowserIsShownInTheWindow) {
  const ShellId onboarding = OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  EXPECT_EQ(framework_.RequestedBrowser(200, 77), onboarding);
  EXPECT_EQ(controller_.login_browser(), 200);
  EXPECT_FALSE(controller_.IsParked(200));
  EXPECT_TRUE(listener_.ready.empty())
      << "the Browser has no tab yet: the page is loaded from a task";
  host_.RunTasks();
  EXPECT_EQ(listener_.ready, (std::vector<int64_t>{200}));
  // Shown once its page has committed (LoginViewTest).
  Committed(200, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].shell, onboarding);
  EXPECT_EQ(host_.presents[0].window, 200);
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(listener_.closed, (std::vector<int64_t>{200}));
  EXPECT_EQ(controller_.login_browser(), 0);
}

// A new-tab request of the sign-in Browser goes to the system's browser.
class NewTabRequestTest : public OnboardingControllerTest {
 protected:
  // The sign-in Browser 200 is up, the page says it is signing in.
  ShellId SigningIn() {
    const ShellId onboarding = OnboardingUp();
    controller_.ExpectLoginBrowser(77);
    framework_.RequestedBrowser(200, 77);
    window_.Show(OnboardingPage::kSigningIn);
    host_.RunTasks();
    return onboarding;
  }
};

TEST_F(NewTabRequestTest, ALinkOfTheSignInBrowserIsHandedToTheSystemBrowser) {
  const ShellId onboarding = SigningIn();
  EXPECT_TRUE(controller_.OnNewTabRequest(onboarding, 200,
                                          "https://example.com/terms", true));
  EXPECT_TRUE(controller_.OnNewTabRequest(onboarding, 200,
                                          "http://example.com/help", true));
  EXPECT_EQ(listener_.links,
            (std::vector<std::string>{"https://example.com/terms",
                                      "http://example.com/help"}));
}

// A script's window.open or click() is taken (no tab over the sign-in page)
// but starts no program.
TEST_F(NewTabRequestTest, ARequestWithoutAUserGestureIsTakenAndOpensNothing) {
  const ShellId onboarding = SigningIn();
  EXPECT_TRUE(controller_.OnNewTabRequest(onboarding, 200,
                                          "https://example.com/terms", false));
  EXPECT_TRUE(listener_.links.empty());
}

TEST_F(NewTabRequestTest, OnlyWebAddressesAreHandedOver) {
  const ShellId onboarding = SigningIn();
  for (const char* url : {"about:blank", "javascript:alert(1)", "file:///x",
                          "chrome://settings/", ""}) {
    EXPECT_FALSE(controller_.OnNewTabRequest(onboarding, 200, url, true))
        << url;
  }
  EXPECT_TRUE(listener_.links.empty());
}

TEST_F(NewTabRequestTest, ABrowserThatIsNotTheSignInBrowserIsNotTaken) {
  const ShellId onboarding = SigningIn();
  framework_.ChromiumBrowser(300);  // A held Browser.
  EXPECT_FALSE(controller_.OnNewTabRequest(onboarding, 300,
                                           "https://example.com/", true));
  EXPECT_FALSE(
      controller_.OnNewTabRequest(onboarding, 0, "https://example.com/", true));
  EXPECT_TRUE(listener_.links.empty());
}

TEST_F(NewTabRequestTest, NothingIsTakenWhenThePageIsNotSigningIn) {
  const ShellId onboarding = SigningIn();
  window_.Show(OnboardingPage::kLogin);
  EXPECT_FALSE(controller_.OnNewTabRequest(onboarding, 200,
                                           "https://example.com/", true));
  EXPECT_TRUE(listener_.links.empty());
}

TEST_F(NewTabRequestTest, WithoutAnOnboardingWindowNothingIsTaken) {
  SigningIn();
  controller_.SetOnboarding(nullptr);
  EXPECT_FALSE(
      controller_.OnNewTabRequest(1, 200, "https://example.com/", true));
}

// Once the client took the code, the framework puts a new tab page
// into the tab it came in, the sign-in Browser's only one
// (phi_auth_callback_navigation_throttle.cc RetireCallbackTab). The Browser
// is hidden first, from a task, and the waiting state shows until it closes
// (Mac's waiting view stays until the sign-in ends,
// LoginViewController.swift:147-170, :569-584).
TEST_F(OnboardingControllerTest, AtTheCallbackTheSignInBrowserIsHidden) {
  const ShellId onboarding = OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  framework_.RequestedBrowser(200, 77);
  host_.RunTasks();
  Committed(200, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presented_instance(onboarding), 200);
  controller_.HideLoginBrowser();
  EXPECT_EQ(host_.unpresents, 0) << "not inside the framework's callback";
  host_.RunTasks();
  EXPECT_EQ(host_.unpresents, 1);
  EXPECT_EQ(host_.presented_instance(onboarding), 0);
  EXPECT_EQ(controller_.login_browser(), 200) << "closed by the sign-in's end";
}

// From the press on Sign in until the identity page has committed, the
// area shows the signing-in page's waiting state, never the Browser's own
// first page (the new tab page), as Mac shows its waiting view
// (LoginViewController.swift:395-397, :569-584). The Browser loads unseen
// (the framework lets the client's off-the-record sign-in Browser load while
// not presented) and is presented once its active tab has committed a web
// page.
class LoginViewTest : public OnboardingControllerTest {
 protected:
  // The onboarding window is up, the sign-in Browser 200 arrived and its
  // page is being loaded.
  ShellId SignInBrowserArrives() {
    const ShellId onboarding = OnboardingUp();
    controller_.ExpectLoginBrowser(77);
    framework_.RequestedBrowser(200, 77);
    host_.RunTasks();
    return onboarding;
  }
};

TEST_F(LoginViewTest, TheSignInBrowserLoadsUnseen) {
  const ShellId onboarding = SignInBrowserArrives();
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_EQ(host_.presented_instance(onboarding), 0);
  EXPECT_EQ(listener_.ready, (std::vector<int64_t>{200}))
      << "its page is loaded meanwhile";
}

TEST_F(LoginViewTest, TheIdentityPagesCommitPresentsIt) {
  const ShellId onboarding = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].shell, onboarding);
  EXPECT_EQ(host_.presents[0].window, 200);
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_EQ(host_.presents.size(), 1u) << "presented once";
}

// The access side stops the signing-in page's 90 s when the
// identity page becomes visible over it, so it is told, once, and can ask.
TEST_F(LoginViewTest, TheListenerIsToldWhenTheSignInBrowserIsShown) {
  SignInBrowserArrives();
  Committed(200, "chrome://newtab/");
  EXPECT_TRUE(listener_.shown.empty());
  EXPECT_FALSE(controller_.login_browser_shown());
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_EQ(listener_.shown, (std::vector<int64_t>{200}));
  EXPECT_TRUE(controller_.login_browser_shown());
  Committed(200, "https://auth.example.test/u/login");
  EXPECT_EQ(listener_.shown.size(), 1u) << "told once";
  controller_.HideLoginBrowser();  // The callback: waiting again.
  EXPECT_FALSE(controller_.login_browser_shown());
}

TEST_F(LoginViewTest, ARefusedPresentIsNotShown) {
  host_.present_succeeds = false;
  SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_TRUE(listener_.shown.empty());
  EXPECT_FALSE(controller_.login_browser_shown());
}

TEST_F(LoginViewTest, AClosedSignInBrowserIsNotShown) {
  SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  controller_.OnBrowserWindowClosing(200);
  EXPECT_FALSE(controller_.login_browser_shown());
}

// The case the rule is about: the new tab page commits first,
// as it may under load; the Browser stays unseen.
TEST_F(LoginViewTest, TheNewTabPageCommittingFirstKeepsItUnseen) {
  SignInBrowserArrives();
  Committed(200, "", /*loading=*/true);  // Nothing committed yet.
  Committed(200, "chrome://newtab/");
  Committed(200, "chrome://newtab/", /*loading=*/true);  // The identity page
                                                         // is on its way.
  Committed(200, "about:blank");
  EXPECT_TRUE(host_.presents.empty());
  Committed(200, "http://127.0.0.1:8000/authorize", /*loading=*/true);
  EXPECT_EQ(host_.presents.size(), 1u) << "a commit, loading or not";
}

// Only the sign-in Browser's own active tab counts.
TEST_F(LoginViewTest, OtherWindowsAndTabsDoNotPresentIt) {
  SignInBrowserArrives();
  Committed(201, "https://auth.example.test/authorize");
  phi_framework::TabSnapshotView tabs[2];
  tabs[0].url = "https://auth.example.test/authorize";
  tabs[1].url = "chrome://newtab/";
  tabs[1].active = true;
  phi_framework::WindowSnapshotView view;
  view.window = phi_framework::WindowId{200};
  view.tabs = tabs;
  view.tab_count = 2;
  controller_.OnWindowChanged(view, phi_framework::WindowChangeReason::kBulk);
  EXPECT_TRUE(host_.presents.empty());
}

// The callback came while the Browser was never shown (an identity server
// that redirects at once): it is never shown afterwards.
TEST_F(LoginViewTest, ACallbackBeforeAnyCommitKeepsItUnseen) {
  const ShellId onboarding = SignInBrowserArrives();
  controller_.HideLoginBrowser();
  host_.RunTasks();
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_TRUE(host_.presents.empty()) << "its job is done";
  EXPECT_EQ(host_.presented_instance(onboarding), 0);
}

// A second attempt (after "Go back and try again", or a cancel): the new
// Browser is unseen again until its own commit.
TEST_F(LoginViewTest, ASecondAttemptIsUnseenUntilItsCommit) {
  const ShellId onboarding = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  controller_.OnBrowserWindowClosing(200);
  controller_.ExpectLoginBrowser(78);
  framework_.RequestedBrowser(210, 78);
  host_.RunTasks();
  ASSERT_EQ(host_.presents.size(), 1u);
  Committed(210, "chrome://newtab/");
  EXPECT_EQ(host_.presents.size(), 1u);
  Committed(210, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presents.size(), 2u);
  EXPECT_EQ(host_.presents[1].shell, onboarding);
  EXPECT_EQ(host_.presents[1].window, 210);
}

// Closed while unseen (cancelled, abandoned): a late snapshot of it presents
// nothing.
TEST_F(LoginViewTest, AClosedSignInBrowserIsNotPresented) {
  SignInBrowserArrives();
  controller_.OnBrowserWindowClosing(200);
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_TRUE(host_.presents.empty());
}

TEST_F(OnboardingControllerTest, HidingWithoutASignInBrowserDoesNothing) {
  OnboardingUp();
  controller_.HideLoginBrowser();
  controller_.ExpectLoginBrowser(77);
  controller_.HideLoginBrowser();  // Asked for, not here yet.
  host_.RunTasks();
  EXPECT_EQ(host_.unpresents, 0);
  framework_.RequestedBrowser(200, 77);
  host_.RunTasks();
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_EQ(host_.presents.size(), 1u) << "a later sign-in is shown";
  controller_.HideLoginBrowser();
  controller_.OnBrowserWindowClosing(200);  // Gone before the task.
  host_.RunTasks();
  EXPECT_EQ(host_.unpresents, 0);
}

TEST_F(OnboardingControllerTest,
       ASignInBrowserThatClosedBeforeTheTaskIsNotAnnounced) {
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  framework_.RequestedBrowser(200, 77);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(listener_.ready.empty());
}

TEST_F(OnboardingControllerTest, ABrowserForAForgottenSignInIsClosedNotShown) {
  const ShellId onboarding = OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  EXPECT_EQ(framework_.RequestedBrowser(200, 77), onboarding);
  EXPECT_TRUE(host_.presents.empty()) << "never shown";
  EXPECT_EQ(controller_.login_browser(), 0);
  EXPECT_TRUE(host_.forced_closes.empty()) << "not inside the callback";
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_TRUE(listener_.ready.empty());
}

TEST_F(OnboardingControllerTest,
       AForgottenBrowserAfterTheWindowIsGoneIsStillNotShown) {
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  window_.Close();  // The grant: the onboarding window is gone...
  host_.RunTasks();
  gate_.open = true;
  controller_.OpenPhiWindow();
  const ShellId phi = host_.shows.back();
  // ...and the Browser of the sign-in arrives late: held in the Phi window,
  // never presented, closed from a task (not a bare window, not shown).
  const ShellId shell = framework_.RequestedBrowser(200, 77);
  EXPECT_EQ(shell, phi);
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_FALSE(controller_.IsParked(200)) << "not a link to carry";
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
}

TEST_F(OnboardingControllerTest,
       AForgottenBrowserWithNoWindowAtAllIsClosedFromATask) {
  std::vector<int64_t> closed;
  controller_.SetStrayCloser(
      [&closed](int64_t window) { closed.push_back(window); });
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  window_.Close();
  host_.RunTasks();
  // No shell at all: the Browser gets none (a bare window for the moment) and
  // is closed from a task, never inside the announcement (shared ABI rule 2).
  EXPECT_EQ(framework_.RequestedBrowser(200, 77), 0);
  EXPECT_TRUE(closed.empty()) << "not inside the callback";
  host_.RunTasks();
  EXPECT_EQ(closed, (std::vector<int64_t>{200}));
}

TEST_F(OnboardingControllerTest,
       AStrayThatClosedBeforeTheTaskIsNotClosedAgain) {
  std::vector<int64_t> closed;
  controller_.SetStrayCloser(
      [&closed](int64_t window) { closed.push_back(window); });
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  window_.Close();
  host_.RunTasks();
  framework_.RequestedBrowser(200, 77);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(closed.empty());
}

// The stray is held in the onboarding shell and that shell closes before the
// 0 ms task: closing a shell closes what it holds (rule 16), so the task has
// nothing left to do and must not call the dead shell.
TEST_F(OnboardingControllerTest, AStrayWhoseShellClosedFirstIsLeftToTheShell) {
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  framework_.RequestedBrowser(200, 77);
  window_.Close();
  host_.RunTasks();
  EXPECT_EQ(host_.closes.size(), 1u);
  EXPECT_TRUE(host_.forced_closes.empty());
}

// Without Spaces (a client with no store) the first instance of a window is
// presented as it comes; a stray held there must not be.
TEST(OnboardingControllerNoSpacesTest, AStrayHeldInAPhiWindowIsNeverPresented) {
  FakeShellHost host;
  FakeGate gate;
  gate.open = true;
  LinuxShellController controller(&host, &NoResource, 10, 13);
  OnboardingWindow window(&host);
  controller.SetAccessGate(&gate);
  controller.SetOnboarding(&window);
  controller.OnProfileLoaded();
  const ShellId phi = host.shows.back();
  controller.ExpectLoginBrowser(77);
  controller.ForgetLoginBrowser();
  FrameworkDriver framework(&controller, &host);
  ASSERT_EQ(framework.RequestedBrowser(200, 77), phi);
  EXPECT_TRUE(host.presents.empty());
  host.RunTasks();  // The close task frees its context.
}

TEST_F(OnboardingControllerTest, ASignInStartedAgainForgetsTheOldBrowser) {
  const ShellId onboarding = OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  controller_.ExpectLoginBrowser(78);  // A retry; 77 never arrived.
  EXPECT_EQ(framework_.RequestedBrowser(200, 77), onboarding);
  EXPECT_TRUE(host_.presents.empty()) << "the old one is not the sign-in";
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
}

TEST_F(OnboardingControllerTest, ForgettingWithNoSignInUnderWayChangesNothing) {
  OnboardingUp();
  controller_.ForgetLoginBrowser();
  framework_.RequestedBrowser(200, 78);
  host_.RunTasks();
  EXPECT_TRUE(host_.forced_closes.empty());
}

TEST_F(OnboardingControllerTest, OtherRequestedBrowsersAreNotTheSignInBrowser) {
  OnboardingUp();
  controller_.ExpectLoginBrowser(77);
  framework_.RequestedBrowser(201, 78);
  EXPECT_NE(controller_.login_browser(), 201);
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_TRUE(controller_.IsParked(201));
}

TEST_F(OnboardingControllerTest, TheLoginAreaIsTheWindowsContentRectangle) {
  const ShellId onboarding = OnboardingUp();
  controller_.SetLoginArea({10, 20, 300, 400});
  ASSERT_EQ(host_.rects.size(), 1u);
  EXPECT_EQ(host_.rects[0].shell, onboarding);
  EXPECT_EQ(host_.rects[0].x, 10);
  EXPECT_EQ(host_.rects[0].height, 400);
}

TEST_F(OnboardingControllerTest, TheLoginAreaIsCutToTheWindowTheFrameworkMade) {
  const ShellId onboarding = OnboardingUp();
  // Larger than the window: cut to it (the framework passes a rectangle on as
  // it is, and the Browser would cover what the page keeps for itself).
  controller_.SetLoginArea({0, 100, 5000, 5000});
  ASSERT_EQ(host_.rects.size(), 1u);
  EXPECT_EQ(host_.rects[0].shell, onboarding);
  EXPECT_EQ(host_.rects[0].x, 0);
  EXPECT_EQ(host_.rects[0].y, 100);
  EXPECT_EQ(host_.rects[0].width, OnboardingWindow::kWidth);
  EXPECT_EQ(host_.rects[0].height, OnboardingWindow::kHeight - 100);
  controller_.SetLoginArea({600, 700, 100, 200});
  ASSERT_EQ(host_.rects.size(), 2u);
  EXPECT_EQ(host_.rects[1].width, OnboardingWindow::kWidth - 600);
  EXPECT_EQ(host_.rects[1].height, OnboardingWindow::kHeight - 700);
}

TEST_F(OnboardingControllerTest, ALoginAreaOutsideTheWindowIsDropped) {
  OnboardingUp();
  controller_.SetLoginArea({OnboardingWindow::kWidth, 0, 10, 10});
  controller_.SetLoginArea({0, OnboardingWindow::kHeight, 10, 10});
  controller_.SetLoginArea({0, 0, 0, 10});
  controller_.SetLoginArea({0, 0, 10, 0});
  EXPECT_TRUE(host_.rects.empty());
}

TEST_F(OnboardingControllerTest,
       GrantOpensThePhiWindowBeforeTheOnboardingGoes) {
  const ShellId onboarding = OnboardingUp();
  framework_.ChromiumBrowser(100);
  gate_.open = true;
  controller_.OpenPhiWindow();
  window_.Close();  // The access state's CloseOnboarding.
  EXPECT_TRUE(host_.closes.empty())
      << "the window the user is let into has no Browser yet";
  ASSERT_EQ(host_.create_calls, 2);
  const ShellId phi = host_.shows.back();
  EXPECT_NE(phi, onboarding);
  EXPECT_EQ(host_.kinds.count(phi) == 0 ||
                host_.kinds[phi] == phi_framework::kShellKindPhi,
            true);
  // The Browser it asked for arrives and is shown: now the onboarding goes.
  EXPECT_EQ(framework_.RequestedBrowser(300, 1), phi);
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], onboarding);
}

// A link given to the program behind the gate is dropped (the
// framework's page guard stops a held Browser loading it); the client does
// not carry what a held Browser shows into the first Phi window.
TEST_F(OnboardingControllerTest,
       ALinkAHeldBrowserShowsIsNeverOpenedAfterTheGrant) {
  OnboardingUp();
  framework_.ChromiumBrowser(100);
  ViewOf view(100, {"chrome://newtab/", "https://example.test/a",
                    "https://example.test/b"});
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kBulk);
  gate_.open = true;
  controller_.OpenPhiWindow();
  window_.Close();
  framework_.RequestedBrowser(300, 1);
  framework_.ChromiumBrowser(301);
  EXPECT_TRUE(Opened().empty());
}

// A guest's login window
// (opened from the avatar menu while access is granted) goes with the last
// Phi window, as the user's own close of it (the access side cancels the
// sign-in and closes it); a sign-out's onboarding window does not (the gate
// is shut then).
TEST_F(OnboardingControllerTest, TheLastPhiWindowTakesAGuestsLoginWindowAlong) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  const ShellId phi = host_.shows.back();
  window_.Show(OnboardingPage::kLogin);
  ASSERT_NE(window_.shell(), 0);
  controller_.OnShellClosed(phi);
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"closed_by_user"});
}

TEST_F(OnboardingControllerTest, ASignOutsOnboardingWindowStaysWhenAllClose) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  window_.Show(OnboardingPage::kLogin);
  gate_.open = false;  // Sign-out: the gate shuts before the windows close.
  controller_.CloseAllWindows();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_NE(window_.shell(), 0);
}

TEST_F(OnboardingControllerTest, AGrantBeforeAnyProfileKeepsTheOnboardingUp) {
  // The window was shown, then the profile "unloaded" cannot happen; the
  // case is a grant that finds no Phi window made: the onboarding window
  // must outlive it, or the program would have no Browser at all.
  const ShellId onboarding = OnboardingUp();
  host_.create_succeeds = false;  // The Phi window cannot be made now.
  gate_.open = true;
  controller_.OpenPhiWindow();
  window_.Close();
  EXPECT_TRUE(host_.closes.empty());
  host_.create_succeeds = true;
  controller_.OnProfileLoaded();  // The window comes with the next profile.
  EXPECT_NE(host_.shows.back(), onboarding);
  framework_.ChromiumBrowser(300);  // Chromium's own first Browser.
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], onboarding);
}

TEST_F(OnboardingControllerTest,
       AGrantBeforeTheControllerSawAProfileKeepsTheOnboarding) {
  window_.Show(OnboardingPage::kLogin);  // Up, but OnProfileLoaded not seen.
  gate_.open = true;
  controller_.OpenPhiWindow();
  window_.Close();
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(OnboardingControllerTest, TheOnboardingGoesAnywayWhenNoBrowserComes) {
  const ShellId onboarding = OnboardingUp();
  gate_.open = true;
  controller_.OpenPhiWindow();
  window_.Close();
  EXPECT_TRUE(host_.closes.empty());
  host_.RunTasks();  // The wait ends.
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], onboarding);
}

TEST_F(OnboardingControllerTest, QuitIsOneFrameworkQuitAndClosesNoShellItself) {
  OnboardingUp();
  framework_.ChromiumBrowser(100);
  controller_.RequestQuit();
  EXPECT_EQ(host_.quit_requests, 1);
  // The framework asks every page first and closes the shells after it: a
  // refused quit must leave every window as it was (rule 40).
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(OnboardingControllerTest,
       AfterSignOutTheWindowOpensAgainWithNoHeldBrowser) {
  OnboardingUp();
  window_.Close();
  gate_.open = true;
  controller_.OnProfileLoaded();
  controller_.CloseAllWindows();
  gate_.open = false;
  window_.Show(OnboardingPage::kLogin);
  EXPECT_NE(window_.shell(), 0);
  EXPECT_TRUE(host_.closes.size() >= 1u);
  EXPECT_EQ(host_.kinds[window_.shell()], phi_framework::kShellKindOnboarding);
}

}  // namespace
}  // namespace phi_client
