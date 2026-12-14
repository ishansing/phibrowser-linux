// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/access_state.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The name HasSwitch is tested with (a channel decides whether the client
// itself looks for it).
constexpr char kSwitchName[] = "skip-onboarding";

// The cases are the branches of Windows ResolveInitialAccess
// (phi_coordinator.cc:5174-5222), which copies Mac resolveInitialAccess.

TEST(ResolveInitialAccessTest, FinishedAccountIsSignedIn) {
  AccessInputs in;
  in.has_session = true;
  in.phase = kLoginPhaseDone;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kSignedIn, r.access);
  EXPECT_FALSE(r.discard_session);
}

TEST(ResolveInitialAccessTest, FinishedAccountClearsAStaleGuestChoice) {
  AccessInputs in;
  in.has_session = true;
  in.phase = kLoginPhaseDone;
  in.guest_mode_enabled = true;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kSignedIn, r.access);
  EXPECT_TRUE(r.clear_guest_flag);
}

TEST(ResolveInitialAccessTest, UnfinishedSessionIsNotSignedIn) {
  AccessInputs in;
  in.has_session = true;
  in.phase = kLoginPhaseDone - 1;
  EXPECT_EQ(Access::kLoginRequired, ResolveInitialAccess(in).access);
}

TEST(ResolveInitialAccessTest, PersistedGuestChoiceIsGuest) {
  AccessInputs in;
  in.guest_mode_enabled = true;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kGuest, r.access);
  EXPECT_FALSE(r.discard_session);
}

TEST(ResolveInitialAccessTest, GuestChoiceNeverRevivesAnUnfinishedSession) {
  AccessInputs in;
  in.guest_mode_enabled = true;
  in.has_session = true;
  in.phase = 2;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kGuest, r.access);
  EXPECT_TRUE(r.discard_session);
}

TEST(ResolveInitialAccessTest, NothingKnownIsLoginRequiredAtTheLoginPage) {
  const AccessResolution r = ResolveInitialAccess(AccessInputs());
  EXPECT_EQ(Access::kLoginRequired, r.access);
  EXPECT_EQ(OnboardingPage::kLogin, r.page);
  EXPECT_FALSE(r.start_phase_one);
}

TEST(ResolveInitialAccessTest, SessionAtPhaseZeroStartsPhaseOneAtSetName) {
  AccessInputs in;
  in.has_session = true;
  in.phase = 0;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kLoginRequired, r.access);
  EXPECT_TRUE(r.start_phase_one);
  EXPECT_EQ(OnboardingPage::kSetName, r.page);
}

TEST(ResolveInitialAccessTest, SessionResumesAtItsPhase) {
  AccessInputs in;
  in.has_session = true;
  in.phase = 5;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kLoginRequired, r.access);
  EXPECT_FALSE(r.start_phase_one);
  EXPECT_EQ(OnboardingPage::kNextSteps, r.page);
}

TEST(ResolveInitialAccessTest, SkipOnboardingIsGuestWithoutASession) {
  AccessInputs in;
  in.skip_onboarding = true;
  EXPECT_EQ(Access::kGuest, ResolveInitialAccess(in).access);
}

TEST(ResolveInitialAccessTest, SkipOnboardingKeepsAUnfinishedSession) {
  AccessInputs in;
  in.skip_onboarding = true;
  in.has_session = true;
  in.phase = 1;
  EXPECT_EQ(Access::kSignedIn, ResolveInitialAccess(in).access);
}

TEST(ResolveInitialAccessTest, GuestChoiceWinsOverSkipOnboarding) {
  AccessInputs in;
  in.skip_onboarding = true;
  in.guest_mode_enabled = true;
  in.has_session = true;
  const AccessResolution r = ResolveInitialAccess(in);
  EXPECT_EQ(Access::kGuest, r.access);
  EXPECT_TRUE(r.discard_session);
}

// A build without sign-in is always a guest (Mac ApplicationState.swift:
// 152-159; AppController.swift:1565-1567), and leaves what it finds alone:
// a session another build saved is neither used nor discarded, and nothing
// is written (the guest choice is not cleared, no phase is started).
TEST(ResolveInitialAccessTest,
     WithoutSignInEveryStartIsAGuestThatTouchesNothing) {
  for (const bool has_session : {false, true}) {
    for (const int phase : {0, 2, kLoginPhaseDone}) {
      for (const bool guest : {false, true}) {
        for (const bool skip : {false, true}) {
          AccessInputs in;
          in.supports_authentication = false;
          in.has_session = has_session;
          in.phase = phase;
          in.guest_mode_enabled = guest;
          in.skip_onboarding = skip;
          const AccessResolution r = ResolveInitialAccess(in);
          SCOPED_TRACE(testing::Message()
                       << "session " << has_session << " phase " << phase
                       << " guest " << guest << " skip " << skip);
          EXPECT_EQ(Access::kGuest, r.access);
          EXPECT_FALSE(r.discard_session);
          EXPECT_FALSE(r.clear_guest_flag);
          EXPECT_FALSE(r.start_phase_one);
        }
      }
    }
  }
}

// Windows' map over Mac's numbers (phi_onboarding_window.cc:338-366): 2-3
// the layout page, 4-5 the last page. Phase 2 was "next steps"
// in earlier Linux builds: it now resumes at the layout page, not chosen yet.
TEST(PageForPhaseTest, MapsThePhasesOfTheFourSteps) {
  EXPECT_EQ(OnboardingPage::kLogin, PageForPhase(0));
  EXPECT_EQ(OnboardingPage::kSetName, PageForPhase(1));
  EXPECT_EQ(OnboardingPage::kLayout, PageForPhase(2));
  EXPECT_EQ(OnboardingPage::kLayout, PageForPhase(3));
  EXPECT_EQ(OnboardingPage::kNextSteps, PageForPhase(4));
  EXPECT_EQ(OnboardingPage::kNextSteps, PageForPhase(5));
  EXPECT_EQ(OnboardingPage::kLogin, PageForPhase(-3));
}

// Windows PhiDataAccountFor (phi_account_storage.cc:47-63).
TEST(DataAccountForTest, FinishedAccountOwnsItsData) {
  EXPECT_EQ("auth0|abc", DataAccountFor(true, "auth0|abc", 6, false));
  EXPECT_EQ("auth0|abc", DataAccountFor(true, "auth0|abc", 6, true));
}

TEST(DataAccountForTest, GuestChoiceIsTheGuestAccount) {
  EXPECT_EQ(kGuestDataAccountId, DataAccountFor(false, "", 0, true));
  EXPECT_EQ(kGuestDataAccountId, DataAccountFor(true, "auth0|abc", 2, true));
}

TEST(DataAccountForTest, UnfinishedAccountIsTheOneBeingSetUp) {
  EXPECT_EQ("auth0|abc", DataAccountFor(true, "auth0|abc", 1, false));
}

TEST(DataAccountForTest, NothingKnownIsTheGuestAccount) {
  EXPECT_EQ(kGuestDataAccountId, DataAccountFor(false, "", 0, false));
  EXPECT_EQ(kGuestDataAccountId, DataAccountFor(true, "", 6, false));
}

TEST(HasSwitchTest, FindsTheBareSwitch) {
  EXPECT_TRUE(HasSwitch({"chrome", "--skip-onboarding"}, kSwitchName));
}

// The switch is the test rig's: only the bare form counts.
// Windows reads it with CommandLine::HasSwitch, which also takes a value;
// a value here would only invite "--skip-onboarding=0" meaning off.
TEST(HasSwitchTest, ASwitchWithAValueDoesNotCount) {
  EXPECT_FALSE(HasSwitch({"chrome", "--skip-onboarding=1"}, kSwitchName));
  EXPECT_FALSE(HasSwitch({"chrome", "--skip-onboarding=0"}, kSwitchName));
}

TEST(HasSwitchTest, DoesNotMatchOtherSwitchesOrPrefixes) {
  EXPECT_FALSE(HasSwitch({"chrome"}, kSwitchName));
  EXPECT_FALSE(HasSwitch({"chrome", "--skip-onboarding-extra"}, kSwitchName));
  EXPECT_FALSE(HasSwitch({"chrome", "skip-onboarding"}, kSwitchName));
  EXPECT_FALSE(
      HasSwitch({"chrome", "--user-data-dir=--skip-onboarding"}, kSwitchName));
}

TEST(HasSwitchTest, StopsAtTheDoubleDash) {
  EXPECT_FALSE(HasSwitch({"chrome", "--", "--skip-onboarding"}, kSwitchName));
}

// What the framework hands over (rule 39 of the Linux shell interface): each
// argument followed by a NUL, exactly as Chromium parsed it.
TEST(SplitNulSeparatedTest, EachArgumentEndsInANul) {
  static constexpr char kRaw[] = "chrome\0--a=b c\0--skip-onboarding\0";
  EXPECT_EQ(
      (std::vector<std::string>{"chrome", "--a=b c", "--skip-onboarding"}),
      SplitNulSeparated(std::string(kRaw, sizeof(kRaw) - 1)));
}

// No bypass: an argument that holds
// " --skip-onboarding" is one argument, not a switch.
TEST(SplitNulSeparatedTest, ASwitchInsideAUrlOrAFileNameIsNotASwitch) {
  static constexpr char kRaw[] =
      "chrome\0http://x/ --skip-onboarding\0/tmp/my --skip-onboarding f\0";
  const auto args = SplitNulSeparated(std::string(kRaw, sizeof(kRaw) - 1));
  EXPECT_EQ(args.size(), 3u);
  EXPECT_FALSE(HasSwitch(args, kSwitchName));
}

TEST(SplitNulSeparatedTest, ARealSwitchNextToAnArgumentWithSpacesIsFound) {
  static constexpr char kRaw[] =
      "chrome\0--user-data-dir=/a b\0--skip-onboarding\0";
  EXPECT_TRUE(HasSwitch(SplitNulSeparated(std::string(kRaw, sizeof(kRaw) - 1)),
                        kSwitchName));
}

TEST(SplitNulSeparatedTest, AnEmptyArgumentIsKept) {
  static constexpr char kRaw[] = "chrome\0\0x\0";
  EXPECT_EQ((std::vector<std::string>{"chrome", "", "x"}),
            SplitNulSeparated(std::string(kRaw, sizeof(kRaw) - 1)));
}

TEST(SplitNulSeparatedTest, ALastArgumentWithNoNulCounts) {
  EXPECT_EQ((std::vector<std::string>{"a", "b"}),
            SplitNulSeparated(std::string("a\0b", 3)));
}

TEST(SplitNulSeparatedTest, NothingIsNothing) {
  EXPECT_TRUE(SplitNulSeparated("").empty());
}

}  // namespace
}  // namespace phi_client
