// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/access_controller.h"
#include <string>
#include <vector>

#include "client/access_state.h"

#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kOnboardingLogin[] = "onboarding=0";
constexpr char kOnboardingSetName[] = "onboarding=3";
constexpr char kGuestAccount[] = "data-account=default-account-id";

class AccessControllerTest : public testing::Test {
 protected:
  AccessController Make(bool skip_switch = false) {
    return AccessController(&prefs_, &effects_, skip_switch,
                            /*supports_authentication=*/true);
  }
  // A build without sign-in (client/build_capabilities.h).
  AccessController MakeWithoutSignIn(bool skip_switch = false) {
    return AccessController(&prefs_, &effects_, skip_switch,
                            /*supports_authentication=*/false);
  }
  FakePreferences prefs_;
  FakeEffects effects_;
};

TEST_F(AccessControllerTest, FirstRunBlocksTheBrowserAndShowsOnboarding) {
  AccessController access = Make();
  access.Resolve();
  EXPECT_EQ(Access::kLoginRequired, access.access());
  EXPECT_FALSE(access.CanUseBrowser());
  EXPECT_TRUE(effects_.onboarding_open);
  EXPECT_EQ(1, effects_.Count(kOnboardingLogin));
  EXPECT_EQ(0, effects_.phi_windows);  // No Phi window is opened by Resolve.
  // The data account is open before anything else (Mac SpaceManager.bind
  // before the first window; Windows OnFrameworkReady).
  EXPECT_EQ(std::string(kGuestDataAccountId), effects_.data_account);
}

// A build without sign-in starts as a guest, never shows onboarding
// (Mac AppController.swift:1565-1567, PhiChromiumCoordinator.swift:2651)
// and leaves the user data directory's account state as another build left
// it: a finished account's session is neither used nor discarded, the guest
// choice is not written, and the data is the guest's.
TEST_F(AccessControllerTest, WithoutSignInAFinishedAccountIsLeftAlone) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = MakeWithoutSignIn();
  access.Resolve();
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(access.CanUseBrowser());
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_EQ(0, effects_.Count("discard-session"));
  EXPECT_EQ(0, effects_.Count("clear-credentials"));
  EXPECT_EQ(std::string(kGuestDataAccountId), effects_.data_account);
  EXPECT_EQ(1, effects_.Count(kGuestAccount));
  EXPECT_TRUE(prefs_.log.empty());
}

TEST_F(AccessControllerTest, WithoutSignInAFirstRunIsAGuestWithoutOnboarding) {
  AccessController access = MakeWithoutSignIn();
  access.Resolve();
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_EQ(0, effects_.Count(kOnboardingLogin));
  EXPECT_EQ(std::string(kGuestDataAccountId), effects_.data_account);
  EXPECT_FALSE(prefs_.guest);
  EXPECT_TRUE(prefs_.log.empty());
}

// Mac AppController.swift:156-162: the open-source build turns Chromium's
// metrics reporting off once at launch. A build with sign-in pushes
// nothing at start.
TEST_F(AccessControllerTest, WithoutSignInTheStartTurnsMetricsReportingOff) {
  prefs_.guest = true;
  AccessController without = MakeWithoutSignIn();
  without.Resolve();
  EXPECT_EQ(1, effects_.Count("metrics=0"));
  EXPECT_EQ(0, effects_.Count("metrics=1"));
  effects_.log.clear();
  AccessController with = Make();
  with.Resolve();
  EXPECT_EQ(0, effects_.Count("metrics=0"));
  EXPECT_EQ(0, effects_.Count("metrics=1"));
}

// Mac LoginController.swift:161-165: no sign-in window in such a build.
TEST_F(AccessControllerTest, WithoutSignInShowSignInDoesNothing) {
  AccessController access = MakeWithoutSignIn();
  access.Resolve();
  effects_.log.clear();
  access.ShowSignIn();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_FALSE(access.SignInAllowed());
}

TEST_F(AccessControllerTest, PersistedGuestChoiceOpensWithoutOnboarding) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(access.CanUseBrowser());
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_EQ(0, effects_.Count(kOnboardingLogin));
}

TEST_F(AccessControllerTest, TheSkipSwitchSkipsTheGate) {
  AccessController by_switch = Make(/*skip_switch=*/true);
  by_switch.Resolve();
  EXPECT_EQ(Access::kGuest, by_switch.access());
  EXPECT_FALSE(effects_.onboarding_open);
}

TEST_F(AccessControllerTest, FinishedAccountResolvesSignedInAndOwnsItsData) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  prefs_.guest = true;  // Stale.
  AccessController access = Make();
  access.Resolve();
  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_FALSE(prefs_.guest);
  EXPECT_EQ("auth0|abc", effects_.data_account);
}

TEST_F(AccessControllerTest, GuestChoiceDiscardsAnUnfinishedSession) {
  prefs_.guest = true;
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = 2;
  AccessController access = Make();
  access.Resolve();
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_EQ(1, effects_.Count("discard-session"));
  // The data account is chosen from the session as it is after the discard.
  EXPECT_EQ(std::string(kGuestDataAccountId), effects_.data_account);
}

TEST_F(AccessControllerTest, UnfinishedSessionResumesOnboardingAtItsPage) {
  effects_.session = {true, "auth0|abc"};
  AccessController access = Make();
  access.Resolve();
  EXPECT_EQ(Access::kLoginRequired, access.access());
  EXPECT_EQ(1, prefs_.phases["auth0|abc"]);  // Phase 0 becomes 1.
  EXPECT_EQ(1, effects_.Count(kOnboardingSetName));
  // The account being set up owns the data meanwhile.
  EXPECT_EQ("auth0|abc", effects_.data_account);
}

TEST_F(AccessControllerTest, ContinueAsGuestSequence) {
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.ContinueAsGuest(/*share_metrics=*/true);

  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(prefs_.guest);
  EXPECT_TRUE(prefs_.analytics);
  EXPECT_EQ(1, effects_.phi_windows);
  EXPECT_FALSE(effects_.onboarding_open);
  // Mac LoginController.swift:306-372: credentials cleared and the sign-out
  // discard consumed before guest mode is entered and the metrics written.
  EXPECT_TRUE(effects_.Before("clear-credentials", "consume-discard"));
  EXPECT_TRUE(effects_.Before("consume-discard", "metrics=1"));
  EXPECT_TRUE(effects_.Before("metrics=1", "open-phi-window"));
  // The new Phi window is up before the onboarding window goes
  // (Windows phi_coordinator.cc:5322-5328: the last Browser must not close).
  EXPECT_TRUE(effects_.Before("open-phi-window", "close-onboarding"));
  EXPECT_TRUE(effects_.Before(kGuestAccount, "open-phi-window"));
}

// A guest finishing onboarding gets the Omnibox new-tab behaviour
// (Mac OnboardingWindowController.swift:236-240 completeGuestOOBE; the
// layout half has no Linux counterpart), applied before the window opens.
TEST_F(AccessControllerTest, ContinueAsGuestChoosesTheOmniboxNewTab) {
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.ContinueAsGuest(true);
  EXPECT_FALSE(prefs_.Setting(kOpenNewTabPageOnCmdT));
  EXPECT_EQ(1, effects_.Count("settings-changed"));
  EXPECT_TRUE(effects_.Before("settings-changed", "open-phi-window"));
}

TEST_F(AccessControllerTest, ASignedInUserKeepsTheNewTabBehaviour) {
  AccessController access = Make();
  access.Resolve();
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  access.FinishOnboarding(false);
  EXPECT_TRUE(prefs_.Setting(kOpenNewTabPageOnCmdT));
  EXPECT_EQ(0, effects_.Count("settings-changed"));
}

TEST_F(AccessControllerTest, ContinueAsGuestWithMetricsOffSavesOff) {
  AccessController access = Make();
  access.Resolve();
  access.ContinueAsGuest(false);
  EXPECT_FALSE(prefs_.analytics);
  EXPECT_EQ(1, effects_.Count("metrics=0"));
}

TEST_F(AccessControllerTest, ContinueAsGuestIsIgnoredOnceAccessIsGranted) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.ContinueAsGuest(true);
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_EQ(0, effects_.phi_windows);
}

// Guard: the first login's path, unchanged.
TEST_F(AccessControllerTest, SignedInUserFinishesOnboardingInThreeSteps) {
  AccessController access = Make();
  access.Resolve();
  effects_.session = {true, "auth0|abc"};  // Sign-in completed.
  access.OnSignedIn();
  EXPECT_EQ(1, prefs_.phases["auth0|abc"]);
  EXPECT_EQ(1, effects_.Count(kOnboardingSetName));
  EXPECT_EQ(0, effects_.phi_windows);

  access.SetOnboardingPhase(5);
  EXPECT_EQ(5, prefs_.phases["auth0|abc"]);
  EXPECT_FALSE(access.CanUseBrowser());

  access.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_EQ(kLoginPhaseDone, prefs_.phases["auth0|abc"]);
  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_FALSE(prefs_.guest);
  EXPECT_EQ("auth0|abc", effects_.data_account);
  EXPECT_EQ(1, effects_.phi_windows);
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_TRUE(effects_.Before("consume-discard", "open-phi-window"));
  EXPECT_EQ(0, effects_.Count("close-all-phi-windows"));
  EXPECT_EQ(0, effects_.Count("wait-phi-windows-closed"));
}

TEST_F(AccessControllerTest, AGuestsPhaseIsNotSaved) {
  AccessController access = Make();
  access.Resolve();
  access.SetOnboardingPhase(5);
  EXPECT_TRUE(prefs_.phases.empty());
}

TEST_F(AccessControllerTest, SignOutClosesEveryWindowAndReturnsToOnboarding) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  // Three Phi windows are up (more than one).
  effects_.phi_windows = 3;
  effects_.log.clear();

  access.SignOut();

  EXPECT_EQ(Access::kLoginRequired, access.access());
  EXPECT_FALSE(access.CanUseBrowser());
  EXPECT_EQ(0, effects_.phi_windows);
  EXPECT_EQ(1, effects_.Count("close-all-phi-windows"));
  EXPECT_TRUE(effects_.onboarding_open);
  EXPECT_FALSE(prefs_.guest);
  // Mac AccountSettingViewController.swift:610-628: credentials first, then
  // the discard mark, then the windows, then the login window.
  EXPECT_TRUE(effects_.Before("clear-credentials", "mark-discard"));
  EXPECT_TRUE(effects_.Before("mark-discard", "close-all-phi-windows"));
  // The onboarding window is up before the last Phi window goes: closing the
  // last Browser first would start the framework's shutdown (the same
  // hazard Grant avoids the other way round).
  EXPECT_TRUE(effects_.Before(kOnboardingLogin, "close-all-phi-windows"));
  // The old account's store is closed: the data account is the guest one
  // again until the next access is granted.
  EXPECT_EQ(std::string(kGuestDataAccountId), effects_.data_account);
  // The finished phase stays: signing in again goes straight in.
  EXPECT_EQ(kLoginPhaseDone, prefs_.phases["auth0|abc"]);
  // Guard: the next grant is much later, nothing waits here.
  EXPECT_EQ(0, effects_.Count("wait-phi-windows-closed"));
}

// Mac OnboardingWindowController.swift:176-186: an account whose phase is
// done goes straight in (finish()), whatever page the phase would resume at.
TEST_F(AccessControllerTest, SigningInAgainAsAFinishedAccountGoesStraightIn) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  effects_.phi_windows = 1;
  access.SignOut();
  effects_.log.clear();

  effects_.session = {true, "auth0|abc"};  // The same account signs in again.
  access.OnSignedIn();

  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_EQ(1, effects_.phi_windows);
  EXPECT_FALSE(effects_.onboarding_open);
  EXPECT_EQ("auth0|abc", effects_.data_account);
  // No onboarding page was shown on the way.
  for (const std::string& entry : effects_.log) {
    EXPECT_FALSE(entry.rfind("onboarding=", 0) == 0) << entry;
  }
  EXPECT_TRUE(effects_.Before("consume-discard", "open-phi-window"));
}

TEST_F(AccessControllerTest, SignOutThenSignInAgainAsAnotherAccount) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  effects_.phi_windows = 2;
  access.SignOut();
  effects_.session = {true, "auth0|xyz"};
  access.OnSignedIn();
  access.FinishOnboarding(false);
  EXPECT_EQ("auth0|xyz", effects_.data_account);
  EXPECT_EQ(1, effects_.phi_windows);  // Only the new account's window.
}

TEST_F(AccessControllerTest, SignOutIsIgnoredWhenNotSignedIn) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.SignOut();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_EQ(Access::kGuest, access.access());
}

TEST_F(AccessControllerTest, ClosingOnboardingWhileBlockedQuits) {
  AccessController access = Make();
  access.Resolve();
  access.OnOnboardingClosedByUser();
  EXPECT_EQ(1, effects_.Count("quit"));
}

TEST_F(AccessControllerTest, ClosingOnboardingAfterGrantDoesNotQuit) {
  AccessController access = Make();
  access.Resolve();
  access.ContinueAsGuest(false);
  access.OnOnboardingClosedByUser();
  EXPECT_EQ(0, effects_.Count("quit"));
}

// --- A guest signs in from the avatar menu (Mac
// AppController+Menu.swift:2472-2482 -> LoginController.showLoginWindow,
// LoginController.swift:159-203). ---

class GuestSignInTest : public AccessControllerTest {
 protected:
  // A guest with `windows` Phi windows up and an empty log.
  AccessController Guest(int windows = 2) {
    prefs_.guest = true;
    AccessController access = Make();
    access.Resolve();
    effects_.phi_windows = windows;
    effects_.log.clear();
    prefs_.log.clear();
    return access;
  }
};

TEST_F(GuestSignInTest, SignInShowsTheLoginPageAndChangesNothing) {
  AccessController access = Guest();
  access.ShowSignIn();
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(access.CanUseBrowser());
  EXPECT_TRUE(prefs_.guest);
  EXPECT_TRUE(prefs_.log.empty());  // Nothing is written.
  EXPECT_EQ((std::vector<std::string>{kOnboardingLogin}), effects_.log);
  EXPECT_EQ(2, effects_.phi_windows);
  EXPECT_TRUE(access.SignInAllowed());
}

TEST_F(GuestSignInTest, NoSignInIsAllowedToAGuestWhoDidNotAskForIt) {
  AccessController access = Guest();
  EXPECT_FALSE(access.SignInAllowed());
}

TEST_F(GuestSignInTest, ASecondSignInRaisesTheWindowWithoutMovingItsPage) {
  AccessController access = Guest();
  access.ShowSignIn();
  effects_.log.clear();
  access.ShowSignIn();
  EXPECT_EQ((std::vector<std::string>{"raise-onboarding"}), effects_.log);
  EXPECT_EQ(Access::kGuest, access.access());
}

TEST_F(GuestSignInTest, SignInIsRefusedWhenSignedInOrBehindTheGate) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController signed_in = Make();
  signed_in.Resolve();
  effects_.log.clear();
  signed_in.ShowSignIn();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_FALSE(signed_in.SignInAllowed());  // Signed in: nothing to sign in.

  effects_.session = SessionView();
  AccessController blocked = Make();
  blocked.Resolve();
  effects_.log.clear();
  blocked.ShowSignIn();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_TRUE(blocked.SignInAllowed());  // The first login, as before.
}

TEST_F(GuestSignInTest, ClosingTheLoginWindowCancelsAndChangesNothing) {
  AccessController access = Guest();
  access.ShowSignIn();
  effects_.log.clear();
  access.OnOnboardingClosedByUser();
  // Mac LoginController.swift:194-203: the web sign-in is cancelled and the
  // window goes; the guest state is untouched.
  EXPECT_EQ((std::vector<std::string>{"abandon-sign-in", "close-onboarding"}),
            effects_.log);
  EXPECT_EQ(0, effects_.Count("quit"));
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(prefs_.guest);
  EXPECT_EQ(2, effects_.phi_windows);
  EXPECT_FALSE(access.SignInAllowed());
  // And it can be chosen again.
  effects_.log.clear();
  access.ShowSignIn();
  EXPECT_EQ((std::vector<std::string>{kOnboardingLogin}), effects_.log);
}

TEST_F(GuestSignInTest, AFinishedAccountReplacesTheGuestsWindows) {
  AccessController access = Guest(/*windows=*/2);
  access.ShowSignIn();
  effects_.log.clear();
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  access.OnSignedIn();
  // The guest's Browsers close from later tasks: the account waits for them
  // behind the gate meanwhile.
  EXPECT_TRUE(
      effects_.Before("close-all-phi-windows", "wait-phi-windows-closed"));
  EXPECT_EQ(0, effects_.Count("consume-discard"));
  EXPECT_FALSE(access.CanUseBrowser());
  access.OnPhiWindowsClosed();

  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_FALSE(prefs_.guest);
  EXPECT_EQ("auth0|abc", effects_.data_account);
  EXPECT_EQ(1, effects_.phi_windows);  // Only the account's.
  EXPECT_FALSE(effects_.onboarding_open);
  // The guest's windows close under the discard mark, with the onboarding
  // window still up (as SignOut orders it: the process keeps a window);
  // the discard is consumed before the account's window opens, so nothing
  // of the guest's session or Undo Close reaches it (phi_framework_api.h:
  // 906-923).
  EXPECT_TRUE(effects_.Before("mark-discard", "close-all-phi-windows"));
  EXPECT_TRUE(effects_.Before("close-all-phi-windows", "consume-discard"));
  EXPECT_TRUE(effects_.Before("consume-discard", "data-account=auth0|abc"));
  EXPECT_TRUE(effects_.Before("data-account=auth0|abc", "open-phi-window"));
  EXPECT_TRUE(effects_.Before("open-phi-window", "close-onboarding"));
  EXPECT_EQ(1, effects_.Count("close-onboarding"));
  EXPECT_EQ(0, effects_.Count("clear-credentials"));
  EXPECT_FALSE(access.SignInAllowed());
}

// Mac LoginController.swift:511-560 (completeCurrentLogin
// runs only when the flow is complete, OnboardingWindowController.swift:
// 359-366; until then ApplicationState.isGuest stays true and the account is
// only prepared, :703-714): a guest who signs in to a NEW account is still a
// guest, with the guest's windows and data, on every onboarding page.
TEST_F(GuestSignInTest, ANewAccountLeavesTheGuestAGuestOnItsPages) {
  AccessController access = Guest(/*windows=*/2);
  access.ShowSignIn();
  effects_.log.clear();
  prefs_.log.clear();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();

  // The sign-in's analytics event, then only the page.
  EXPECT_EQ(
      (std::vector<std::string>{"event=user_logged_in", kOnboardingSetName}),
      effects_.log);
  EXPECT_EQ((std::vector<std::string>{"phase=1"}), prefs_.log);
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(access.CanUseBrowser());
  EXPECT_TRUE(prefs_.guest);
  EXPECT_EQ(2, effects_.phi_windows);
  EXPECT_EQ(kGuestDataAccountId, effects_.data_account);

  // The name page done: the terms page, still a guest.
  access.SetOnboardingPhase(2);
  EXPECT_EQ(2, prefs_.phases["auth0|new"]);
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(prefs_.guest);
  EXPECT_EQ(2, effects_.phi_windows);
  EXPECT_EQ(0, effects_.Count("mark-discard"));
  EXPECT_EQ(0, effects_.Count("close-all-phi-windows"));
  EXPECT_TRUE(access.SignInAllowed());
}

TEST_F(GuestSignInTest, AtTheLastPageTheGuestsWindowsGiveWayToTheAccount) {
  AccessController access = Guest(/*windows=*/2);
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.SetOnboardingPhase(2);
  effects_.log.clear();

  access.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_TRUE(
      effects_.Before("close-all-phi-windows", "wait-phi-windows-closed"));
  EXPECT_EQ(0, effects_.Count("consume-discard"));
  EXPECT_EQ(0, effects_.Count("open-phi-window"));
  EXPECT_FALSE(access.CanUseBrowser());
  // A second press of the last page's button meanwhile does nothing.
  access.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_EQ(1, effects_.Count("close-all-phi-windows"));
  EXPECT_EQ(0, effects_.Count("open-phi-window"));
  access.OnPhiWindowsClosed();

  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_FALSE(prefs_.guest);
  EXPECT_EQ(kLoginPhaseDone, prefs_.phases["auth0|new"]);
  EXPECT_EQ("auth0|new", effects_.data_account);
  EXPECT_EQ(1, effects_.phi_windows);  // Only the account's.
  EXPECT_FALSE(effects_.onboarding_open);
  // As at the sign-in, now at the end: the guest's windows close
  // under the discard mark with the onboarding window still up, and the
  // mark is consumed before the account's window opens.
  EXPECT_TRUE(effects_.Before("mark-discard", "close-all-phi-windows"));
  EXPECT_TRUE(effects_.Before("close-all-phi-windows", "consume-discard"));
  EXPECT_TRUE(effects_.Before("consume-discard", "data-account=auth0|new"));
  EXPECT_TRUE(effects_.Before("data-account=auth0|new", "open-phi-window"));
  EXPECT_TRUE(effects_.Before("open-phi-window", "close-onboarding"));
  EXPECT_EQ(0, effects_.Count("clear-credentials"));
  EXPECT_EQ(0, effects_.Count("discard-session"));
  EXPECT_FALSE(access.SignInAllowed());
}

// Mac LoginController.swift:194-203: closing the window cancels the web
// sign-in only; the guest stays, the prepared account is not published.
TEST_F(GuestSignInTest, ClosingAtAnAccountsPageIsACancel) {
  for (int phase : {1, 2}) {
    SCOPED_TRACE(phase);
    prefs_.phases.clear();
    effects_.session = SessionView();
    AccessController access = Guest(/*windows=*/2);
    access.ShowSignIn();
    effects_.session = {true, "auth0|new"};
    access.OnSignedIn();
    access.SetOnboardingPhase(phase);
    effects_.log.clear();
    prefs_.log.clear();

    access.OnOnboardingClosedByUser();

    EXPECT_EQ((std::vector<std::string>{"abandon-sign-in", "close-onboarding"}),
              effects_.log);
    EXPECT_TRUE(prefs_.log.empty());
    EXPECT_EQ(Access::kGuest, access.access());
    EXPECT_TRUE(prefs_.guest);
    EXPECT_EQ(2, effects_.phi_windows);
    EXPECT_EQ(kGuestDataAccountId, effects_.data_account);
    EXPECT_FALSE(access.SignInAllowed());
    // The session is kept, uncommitted (Mac keeps currentCredentials and the
    // pending account).
    EXPECT_TRUE(effects_.session.signed_in);
  }
}

// Mac OnboardingWindowController.swift:173-198: a new login window finds the
// credentials and shows the account's page; no new web sign-in.
TEST_F(GuestSignInTest, ALaterSignInResumesAtTheAccountsPage) {
  const struct {
    int phase;
    const char* page;
  } cases[] = {{1, kOnboardingSetName},
               {3, "onboarding=4"},   // The layout page.
               {5, "onboarding=5"}};  // The last page.
  for (const auto& c : cases) {
    SCOPED_TRACE(c.phase);
    prefs_.phases.clear();
    effects_.session = SessionView();
    AccessController access = Guest(/*windows=*/1);
    access.ShowSignIn();
    effects_.session = {true, "auth0|new"};
    access.OnSignedIn();
    access.SetOnboardingPhase(c.phase);
    access.OnOnboardingClosedByUser();
    effects_.log.clear();

    access.ShowSignIn();

    // The name field starts as it did at the web sign-in (Mac
    // OnboardingWindowController.swift:300-303 hands the credentials to the
    // name page).
    EXPECT_EQ((std::vector<std::string>{"prefill-name", c.page}), effects_.log);
    EXPECT_EQ(Access::kGuest, access.access());
    EXPECT_TRUE(access.SignInAllowed());
    // And the end works from there.
    access.FinishOnboarding(/*share_metrics=*/false);
    access.OnPhiWindowsClosed();
    EXPECT_EQ(Access::kSignedIn, access.access());
    EXPECT_EQ("auth0|new", effects_.data_account);
    EXPECT_EQ(1, effects_.phi_windows);
  }
}

// Mac LoginController.swift:442-452: a guest's start discards a login that
// was never committed. Guard: Resolve once did so.
TEST_F(GuestSignInTest, TheNextStartDiscardsTheUncommittedSession) {
  AccessController access = Guest();
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.OnOnboardingClosedByUser();
  effects_.log.clear();

  AccessController next = Make();
  next.Resolve();

  EXPECT_EQ(Access::kGuest, next.access());
  EXPECT_EQ(1, effects_.Count("discard-session"));
  EXPECT_FALSE(effects_.session.signed_in);
  EXPECT_EQ(kGuestDataAccountId, effects_.data_account);
  EXPECT_EQ(0, effects_.Count("onboarding=0"));
  next.ShowSignIn();  // Starts over.
  EXPECT_EQ(1, effects_.Count(kOnboardingLogin));
}

// The last page was confirmed and the guest's windows are going: closing
// the onboarding window now neither quits nor stops the account (nothing is
// quit); Grant closes the window anyway.
TEST_F(GuestSignInTest, ClosingTheWindowWhileTheGuestsWindowsGoIsIgnored) {
  AccessController access = Guest(/*windows=*/1);
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.FinishOnboarding(/*share_metrics=*/false);
  effects_.log.clear();
  access.OnOnboardingClosedByUser();
  EXPECT_TRUE(effects_.log.empty());
  access.OnPhiWindowsClosed();
  EXPECT_EQ(Access::kSignedIn, access.access());
  EXPECT_EQ(0, effects_.Count("quit"));
  EXPECT_EQ(1, effects_.phi_windows);
}

TEST_F(GuestSignInTest, TheEndOfAWaitNobodyStartedIsIgnored) {
  AccessController access = Guest();
  access.OnPhiWindowsClosed();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_EQ(Access::kGuest, access.access());
}

TEST_F(GuestSignInTest, TheLastPageOfAGuestWhoDidNotSignInIsIgnored) {
  AccessController access = Guest();
  access.FinishOnboarding(/*share_metrics=*/true);
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_EQ(Access::kGuest, access.access());
}

TEST_F(GuestSignInTest, ASignInTheGuestDidNotAskForIsIgnored) {
  AccessController access = Guest();
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  access.OnSignedIn();
  EXPECT_TRUE(effects_.log.empty());
  EXPECT_EQ(Access::kGuest, access.access());
  EXPECT_TRUE(prefs_.guest);
}

TEST_F(GuestSignInTest, ClosingTheWindowOfAGuestWhoDidNotAskDoesNothing) {
  AccessController access = Guest();
  access.OnOnboardingClosedByUser();
  EXPECT_TRUE(effects_.log.empty());
}

// --- The account events. Each is one effect,
// CaptureAccountEvent, logged as "event=<name>". ---

constexpr char kLoggedIn[] = "event=user_logged_in";
constexpr char kLoggedOut[] = "event=user_logged_out";
constexpr char kGuestEntered[] = "event=guest_mode_entered";

// Mac LoginViewController.swift:418-421: an interactive sign-in that
// returned credentials, before the onboarding goes on.
TEST_F(AccessControllerTest, ASignInSendsUserLoggedIn) {
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  EXPECT_EQ(1, effects_.Count(kLoggedIn));
  EXPECT_TRUE(effects_.Before(kLoggedIn, kOnboardingSetName));
}

// A finished account goes straight in: the event comes before the grant.
TEST_F(AccessControllerTest, AFinishedAccountsSignInSendsUserLoggedIn) {
  AccessController access = Make();
  access.Resolve();
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  EXPECT_EQ(1, effects_.Count(kLoggedIn));
  EXPECT_TRUE(effects_.Before(kLoggedIn, "open-phi-window"));
}

// A refused sign-in (not allowed, no session, no sub) sends nothing; nor
// does a session restored at the start (Resolve), which is no sign-in.
TEST_F(AccessControllerTest, NoUserLoggedInWithoutAnAllowedSignIn) {
  prefs_.guest = true;
  AccessController guest = Make();
  guest.Resolve();
  effects_.session = {true, "auth0|abc"};
  guest.OnSignedIn();  // A guest who did not ask to sign in.
  EXPECT_EQ(0, effects_.Count(kLoggedIn));

  prefs_.guest = false;
  effects_.session = SessionView();
  AccessController blocked = Make();
  blocked.Resolve();
  blocked.OnSignedIn();  // No session.
  effects_.session = {true, ""};
  blocked.OnSignedIn();  // No sub.
  EXPECT_EQ(0, effects_.Count(kLoggedIn));

  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController restored = Make();
  restored.Resolve();
  EXPECT_EQ(Access::kSignedIn, restored.access());
  EXPECT_EQ(0, effects_.Count(kLoggedIn));
}

// Mac AuthManager.swift:1391-1399: the sign-out's event before the
// local clear (and so before the identity reset that follows it).
TEST_F(AccessControllerTest, ASignOutSendsUserLoggedOutBeforeTheClear) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.SignOut();
  EXPECT_EQ(1, effects_.Count(kLoggedOut));
  EXPECT_TRUE(effects_.Before(kLoggedOut, "clear-credentials"));
}

TEST_F(AccessControllerTest, AnIgnoredSignOutSendsNothing) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  access.SignOut();
  EXPECT_EQ(0, effects_.Count(kLoggedOut));
}

// Mac LoginController.swift:375-390: after the consent is pushed,
// before completeGuestOOBE (the guest's new-tab setting) and the window.
TEST_F(AccessControllerTest, ContinueAsGuestSendsGuestModeEntered) {
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  prefs_.log.clear();
  access.ContinueAsGuest(/*share_metrics=*/false);
  EXPECT_EQ(1, effects_.Count(kGuestEntered));
  EXPECT_TRUE(effects_.Before("metrics=0", kGuestEntered));
  EXPECT_TRUE(effects_.Before(kGuestEntered, "settings-changed"));
  EXPECT_TRUE(effects_.Before(kGuestEntered, "open-phi-window"));
}

TEST_F(AccessControllerTest, AnIgnoredContinueAsGuestSendsNothing) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  access.ContinueAsGuest(/*share_metrics=*/true);
  EXPECT_EQ(0, effects_.Count(kGuestEntered));
}

// A guest's sign-in from the profile menu
// (ShowSignIn) sets no trigger on Mac (AppController+Menu.swift:2476-2480),
// so its completion sends no guest_mode_exited
// (LoginController.swift:576-583). Linux has no other entry. The sign-in
// itself sends user_logged_in.
TEST_F(GuestSignInTest, AProfileMenuSignInSendsNoGuestModeExited) {
  AccessController access = Guest(/*windows=*/1);
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.FinishOnboarding(/*share_metrics=*/false);
  access.OnPhiWindowsClosed();
  ASSERT_EQ(Access::kSignedIn, access.access());
  EXPECT_EQ(1, effects_.Count(kLoggedIn));
  for (const std::string& entry : effects_.log) {
    EXPECT_NE(entry, "event=guest_mode_exited");
  }
}

// The onboarding's usage session finishes when access
// is granted from the onboarding, before the onboarding window closes
// (whose client close ends the session silently). Mac: completeGuestOOBE
// after guest_mode_entered (LoginController.swift:389-390),
// completeAuthenticatedOOBE before closeLoginWindow (:986-987).
constexpr char kCompletedGuest[] = "onboarding-completed=guest";
constexpr char kCompletedAccount[] = "onboarding-completed=account";

TEST_F(AccessControllerTest, ContinueAsGuestCompletesTheOnboardingAsAGuest) {
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.ContinueAsGuest(/*share_metrics=*/true);
  EXPECT_EQ(1, effects_.Count(kCompletedGuest));
  EXPECT_EQ(0, effects_.Count(kCompletedAccount));
  EXPECT_TRUE(effects_.Before("settings-changed", kCompletedGuest));
  // Mac LoginController.swift:389-390: guest_mode_entered, then
  // completeGuestOOBE.
  EXPECT_TRUE(effects_.Before("event=guest_mode_entered", kCompletedGuest));
  EXPECT_TRUE(effects_.Before(kCompletedGuest, "open-phi-window"));
  EXPECT_TRUE(effects_.Before(kCompletedGuest, "close-onboarding"));
}

TEST_F(AccessControllerTest, TheLastPageCompletesTheOnboardingAsAnAccount) {
  AccessController access = Make();
  access.Resolve();
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  access.SetOnboardingPhase(5);
  EXPECT_EQ(0, effects_.Count(kCompletedAccount));
  access.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_EQ(1, effects_.Count(kCompletedAccount));
  EXPECT_EQ(0, effects_.Count(kCompletedGuest));
  EXPECT_TRUE(effects_.Before(kCompletedAccount, "open-phi-window"));
  EXPECT_TRUE(effects_.Before(kCompletedAccount, "close-onboarding"));
}

// Mac OnboardingWindowController.swift:278-284: a finished account's
// sign-in finishes at once.
TEST_F(AccessControllerTest, AFinishedAccountsSignInCompletesTheOnboarding) {
  AccessController access = Make();
  access.Resolve();
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  access.OnSignedIn();
  EXPECT_EQ(1, effects_.Count(kCompletedAccount));
  EXPECT_TRUE(effects_.Before(kCompletedAccount, "close-onboarding"));
}

// A last page confirmed without a session
// grants guest access (FinishOnboarding) but is no guest choice: only the
// guest privacy page reports a guest's finish (Mac completeGuestOOBE is
// called from continueAsGuest alone, LoginController.swift:390).
TEST_F(AccessControllerTest, TheLastPageWithoutASessionIsNoGuestsFinish) {
  AccessController access = Make();
  access.Resolve();
  access.FinishOnboarding(/*share_metrics=*/false);
  ASSERT_EQ(Access::kGuest, access.access());
  EXPECT_EQ(1, effects_.Count(kCompletedAccount));
  EXPECT_EQ(0, effects_.Count(kCompletedGuest));
}

// No grant from the onboarding, no completion: a start that resolves to
// access, a sign-out (Mac finishes only from the window,
// OnboardingWindowController.swift:233-241; a guard).
TEST_F(AccessControllerTest, AccessWithoutTheOnboardingCompletesNothing) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  access.SignOut();
  EXPECT_EQ(0, effects_.Count(kCompletedAccount));
  EXPECT_EQ(0, effects_.Count(kCompletedGuest));
}

// A guest's sign-in completes as an account once the guest's windows
// are gone (Grant), not at the last page's press.
TEST_F(GuestSignInTest, AGuestsSignInCompletesWhenTheAccountComes) {
  AccessController access = Guest(/*windows=*/2);
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.SetOnboardingPhase(5);
  access.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_EQ(0, effects_.Count(kCompletedAccount));
  access.OnPhiWindowsClosed();
  EXPECT_EQ(1, effects_.Count(kCompletedAccount));
  EXPECT_EQ(0, effects_.Count(kCompletedGuest));
  EXPECT_TRUE(effects_.Before(kCompletedAccount, "close-onboarding"));
}

// --- The analytics identity follows the access
// state (Mac Account.swift:104-110, :151-154, :169-178). Each change is one
// effect, SyncTelemetryIdentity, logged as "telemetry-identity=<access>";
// the delegate decides identify or reset (telemetry_identity.h). ---

constexpr char kIdentitySignedIn[] = "telemetry-identity=2";
constexpr char kIdentityGuest[] = "telemetry-identity=1";
constexpr char kIdentityLoggedOut[] = "telemetry-identity=0";

// The start does not call it: the delegate's launch decides, once the
// uploader exists.
TEST_F(AccessControllerTest, TelemetryIdentityIsNotSyncedByTheStart) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  ASSERT_EQ(Access::kSignedIn, access.access());
  EXPECT_EQ(0, effects_.Count(kIdentitySignedIn));
}

// The last page as an account: synced once, signed in, after the consent
// was pushed and before the Phi window opens.
TEST_F(AccessControllerTest, TelemetryIdentityFollowsAnAccountsFinish) {
  AccessController access = Make();
  access.Resolve();
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  access.FinishOnboarding(/*share_metrics=*/true);
  EXPECT_EQ(1, effects_.Count(kIdentitySignedIn));
  EXPECT_TRUE(effects_.Before("metrics=1", kIdentitySignedIn));
  EXPECT_TRUE(effects_.Before(kIdentitySignedIn, "open-phi-window"));
}

// A finished account's sign-in goes straight in: synced once.
TEST_F(AccessControllerTest, TelemetryIdentityFollowsAFinishedAccount) {
  AccessController access = Make();
  access.Resolve();
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  effects_.session = {true, "auth0|abc"};
  access.OnSignedIn();
  EXPECT_EQ(1, effects_.Count(kIdentitySignedIn));
}

// A guest (the privacy page, or the last page without a session): synced
// as a guest (Linux-differs: Mac resets only at an anonymous launch; here
// every grant syncs, a no-op unless identified).
TEST_F(AccessControllerTest, TelemetryIdentityFollowsAGuest) {
  AccessController access = Make();
  access.Resolve();
  access.ContinueAsGuest(/*share_metrics=*/true);
  EXPECT_EQ(1, effects_.Count(kIdentityGuest));
  EXPECT_TRUE(effects_.Before("metrics=1", kIdentityGuest));

  prefs_.guest = false;  // A first run again.
  AccessController no_session = Make();
  no_session.Resolve();
  effects_.log.clear();
  no_session.FinishOnboarding(/*share_metrics=*/false);
  EXPECT_EQ(1, effects_.Count(kIdentityGuest));
}

// Sign-out: synced as logged out AFTER user_logged_out was captured (Mac
// AuthManager.swift:1393, :1399), so that event still carries the account.
TEST_F(AccessControllerTest, TelemetryIdentityResetsAfterUserLoggedOut) {
  effects_.session = {true, "auth0|abc"};
  prefs_.phases["auth0|abc"] = kLoginPhaseDone;
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.SignOut();
  EXPECT_EQ(1, effects_.Count(kIdentityLoggedOut));
  EXPECT_TRUE(effects_.Before(kLoggedOut, kIdentityLoggedOut));
}

// An ignored sign-out syncs nothing.
TEST_F(AccessControllerTest, TelemetryIdentityIsNotSyncedByAnIgnoredSignOut) {
  prefs_.guest = true;
  AccessController access = Make();
  access.Resolve();
  effects_.log.clear();
  access.SignOut();
  EXPECT_TRUE(effects_.log.empty());
}

// A guest's sign-in is synced once the account takes over (the grant
// after the guest's windows are gone), not at the last page's press.
TEST_F(GuestSignInTest, TelemetryIdentityFollowsTheAccountThatTakesOver) {
  AccessController access = Guest(/*windows=*/2);
  access.ShowSignIn();
  effects_.session = {true, "auth0|new"};
  access.OnSignedIn();
  access.SetOnboardingPhase(5);
  access.FinishOnboarding(/*share_metrics=*/true);
  EXPECT_EQ(0, effects_.Count(kIdentitySignedIn));
  access.OnPhiWindowsClosed();
  EXPECT_EQ(1, effects_.Count(kIdentitySignedIn));
}

}  // namespace
}  // namespace phi_client
