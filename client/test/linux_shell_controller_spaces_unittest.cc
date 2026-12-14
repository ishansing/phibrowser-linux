// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Several Space instances in one shell.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

std::vector<ProfileInfo> Profiles() {
  ProfileInfo first;
  first.id = "Default";
  first.name = "Person 1";
  first.loaded = true;
  ProfileInfo second;
  second.id = "Profile 1";
  second.name = "Work";
  return {first, second};
}

// Ctrl+<digit>, Windows virtual keys '1'..'9' (0x31...).
constexpr int32_t kVkDigit1 = 0x31;
constexpr int32_t kVkLeft = 0x25;
constexpr int32_t kVkRight = 0x27;

class SpacesTest : public testing::Test {
 protected:
  SpacesTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3")};
    controller_.SetSpaces(&source_, &instances_);
  }

  // The shell opens, the startup Browser (Chromium's, no token) arrives.
  ShellId Start(int64_t startup_window = 100, const char* profile = "Default") {
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(startup_window, profile);
    return shell_;
  }

  // The tasks the controller posted and no test ran (each owns a context).
  void TearDown() override { host_.RunTasks(); }

  // The user presses `vk` with Ctrl (+Alt): in the page of the presented
  // instance, left to the shared ABI.
  void Key(int64_t window, int32_t vk, bool alt = false) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, /*shift=*/false, alt,
                          &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }

  // The last "state" post that has a spaces slice, its "current" member.
  std::string CurrentInLastSpacesPost() {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::string& json = host_.posts[i].json;
      size_t at = json.find("\"current\":\"");
      if (json.find("\"spaces\"") != std::string::npos &&
          at != std::string::npos) {
        at += 11;
        return json.substr(at, json.find('"', at) - at);
      }
    }
    return "<none>";
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

TEST_F(SpacesTest, StartupTakesTheChromiumBrowserAsTheDefaultSpacesInstance) {
  Start();
  // Without a recorded Space: the default Space. One Browser only.
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].window, 100);
  ASSERT_EQ(instances_.bound.size(), 1u);  // Once.
  EXPECT_EQ(instances_.bound[0].first, 100);
  EXPECT_EQ(instances_.bound[0].second, "default-space");
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(CurrentInLastSpacesPost() == "<none>", true);  // Page not asked.
  controller_.OnShellPageReady(shell_);
  EXPECT_EQ(CurrentInLastSpacesPost(), "default-space");
}

TEST_F(SpacesTest, TheFullStateListsEverySpaceAndTheCurrentOne) {
  Start();
  controller_.OnShellPageReady(shell_);
  const std::string& json = host_.posts.back().json;
  EXPECT_NE(json.find("\"id\":\"s2\",\"name\":\"Name s2\""), std::string::npos);
  EXPECT_NE(json.find("\"id\":\"s3\""), std::string::npos);
  // Each Space's profile id (the New Space form matches it against the
  // profiles).
  EXPECT_NE(json.find("\"profile_id\":\"Default\""), std::string::npos);
}

// Multi-profile 04: the New Space form offers the client's profiles, in the
// client's list order (Mac userAssignableProfiles, ProfileManager.swift:
// 110-115; Linux has no agent profile to leave out).
TEST_F(SpacesTest, TheSpacesSliceListsTheProfilesInTheClientsOrder) {
  Start();
  controller_.SetProfiles(Profiles());
  controller_.OnShellPageReady(shell_);
  const std::string& json = host_.posts.back().json;
  EXPECT_NE(
      json.find("\"profiles\":[{\"id\":\"Default\",\"name\":\"Person 1\"},"
                "{\"id\":\"Profile 1\",\"name\":\"Work\"}]"),
      std::string::npos)
      << json;
}

TEST_F(SpacesTest, EachSpaceCarriesTheDisplayNameOfItsProfile) {
  source_.spaces[1].profile_id = "Profile 1";
  source_.spaces[2].profile_id = "Gone";  // Not in the list: no name.
  Start();
  controller_.SetProfiles(Profiles());
  controller_.OnShellPageReady(shell_);
  const std::string& json = host_.posts.back().json;
  EXPECT_TRUE(
      HasMembers(SliceItem(json, "spaces", "id", "default-space"),
                 R"({"name":"Name default-space","color":"#112233","icon":"",)"
                 R"("theme":"","profile":"Person 1"})"));
  EXPECT_TRUE(HasMembers(SliceItem(json, "spaces", "profile_id", "Profile 1"),
                         R"({"theme":"","profile":"Work"})"));
  EXPECT_NE("", SliceItem(json, "spaces", "id", "s3"));
  EXPECT_TRUE(HasMembers(SliceItem(json, "spaces", "profile_id", "Gone"),
                         R"({"theme":"","profile":""})"));
}

// The Linux Space list has no Incognito Space yet; its profile is the
// off-the-record one under Default, which no list names, so it takes the
// same path as any profile the list does not know. Unit level only.
TEST_F(SpacesTest, ASpaceOfAnOffTheRecordProfileHasNoName) {
  source_.spaces[1].profile_id = "Default::incognito";
  Start();
  controller_.SetProfiles(Profiles());
  controller_.OnShellPageReady(shell_);
  const std::string& json = host_.posts.back().json;
  EXPECT_TRUE(HasMembers(SliceItem(json, "spaces", "id", "s2"),
                         R"({"name":"Name s2","color":"#112233","icon":"",)"
                         R"("theme":"","profile":""})"));
}

TEST_F(SpacesTest, ARenamedProfileReachesEveryOpenWindowAtOnce) {
  Start();
  controller_.SetProfiles(Profiles());
  controller_.OnShellPageReady(shell_);
  const size_t before = host_.posts.size();
  std::vector<ProfileInfo> renamed = Profiles();
  renamed[0].name = "Home";
  controller_.SetProfiles(renamed);
  ASSERT_GT(host_.posts.size(), before);
  const std::string& json = host_.posts.back().json;
  EXPECT_NE(json.find("\"profile\":\"Home\""), std::string::npos);
  EXPECT_EQ(json.find("Person 1"), std::string::npos);
}

TEST_F(SpacesTest, AnUnchangedProfileListSendsNothingAgain) {
  Start();
  controller_.SetProfiles(Profiles());
  controller_.OnShellPageReady(shell_);
  const size_t before = host_.posts.size();
  controller_.SetProfiles(Profiles());
  EXPECT_EQ(host_.posts.size(), before);
}

TEST_F(SpacesTest, StartupShowsTheLastActiveSpaceWhenItStillExists) {
  source_.last_active = "s3";
  Start();
  ASSERT_EQ(instances_.bound.size(), 1u);
  EXPECT_EQ(instances_.bound[0].second, "s3");
  controller_.OnShellPageReady(shell_);
  EXPECT_EQ(CurrentInLastSpacesPost(), "s3");
}

TEST_F(SpacesTest, StartupFallsBackToTheDefaultWhenTheLastSpaceIsGone) {
  source_.last_active = "deleted";
  Start();
  EXPECT_EQ(instances_.bound[0].second, "default-space");
}

// The Browser Chromium brings back first
// at startup is of another profile than the startup Space. As Mac, the window
// is put on a Space of that Browser's profile instead of asking for another
// Browser (PhiChromiumCoordinator.swift:2823-2836 -> fallbackMintSpaceId ->
// spaceId(boundTo:preferring:), SpaceManager.swift:4499-4520).

TEST_F(SpacesTest, AStartupBrowserOfTheStartupSpacesProfileChangesNothing) {
  source_.spaces = {Space("default-space"), Space("s2", "Work"), Space("s3")};
  controller_.SetSpaces(&source_, &instances_);
  source_.last_active = "s3";
  Start(100, "Default");
  // Mac :4510-4512: the preferred Space when it is bound to the profile.
  EXPECT_TRUE(instances_.requested_profiles.empty());
  ASSERT_EQ(instances_.bound.size(), 1u);
  EXPECT_EQ(instances_.bound[0].second, "s3");
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].window, 100);
}

TEST_F(SpacesTest, AStartupBrowserOfAnotherProfileShowsThatProfilesSpace) {
  source_.spaces = {Space("default-space", "Work"), Space("s2")};
  controller_.SetSpaces(&source_, &instances_);
  Start(100, "Default");
  // No second Browser; the window shows s2 with the startup Browser.
  EXPECT_TRUE(instances_.requested_profiles.empty());
  ASSERT_EQ(instances_.bound.size(), 1u);
  EXPECT_EQ(instances_.bound[0].first, 100);
  EXPECT_EQ(instances_.bound[0].second, "s2");
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].window, 100);
  EXPECT_TRUE(host_.forced_closes.empty());
  controller_.OnShellPageReady(shell_);
  EXPECT_EQ(CurrentInLastSpacesPost(), "s2");
  // Mac's mint does not persist the Space it lands on (createSlot,
  // SpaceManager.swift:1300-1313).
  EXPECT_TRUE(source_.saved.empty());
}

TEST_F(SpacesTest, OfSeveralSpacesOfTheProfileTheFirstInTheStripIsShown) {
  source_.spaces = {Space("default-space", "Work"), Space("s2"), Space("s3")};
  controller_.SetSpaces(&source_, &instances_);
  source_.last_active = "default-space";
  Start(100, "Default");
  // Mac :4513-4520: no other window shows one, so the strip's first.
  EXPECT_TRUE(instances_.requested_profiles.empty());
  ASSERT_EQ(instances_.bound.size(), 1u);
  EXPECT_EQ(instances_.bound[0].second, "s2");
  controller_.OnShellPageReady(shell_);
  EXPECT_EQ(CurrentInLastSpacesPost(), "s2");
}

TEST_F(SpacesTest, AStartupBrowserOfAProfileNoSpaceUsesIsClosed) {
  // Mac :2776-2783 (hasNoSpace -> discardWindowOnProfileWithoutSpace, closed
  // a turn later) and openPersistedSpaceIfDiscardLeftNoWindow: the startup
  // Space gets a Browser of its own profile.
  source_.spaces = {Space("default-space", "Other"), Space("s2", "Other")};
  controller_.SetSpaces(&source_, &instances_);
  Start(100, "Default");
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_TRUE(instances_.bound.empty());
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_EQ(instances_.requested_profiles[0], "Other");
  EXPECT_TRUE(host_.forced_closes.empty());  // Not inside the creation.
  host_.RunTasks();
  ASSERT_EQ(host_.forced_closes.size(), 1u);
  EXPECT_EQ(host_.forced_closes[0], 100);
  framework_.RequestedBrowser(200, 1, "Other");
  ASSERT_EQ(host_.presents.size(), 1u);
  EXPECT_EQ(host_.presents[0].window, 200);
  ASSERT_EQ(instances_.bound.size(), 1u);
  EXPECT_EQ(instances_.bound[0].second, "default-space");
}

TEST_F(SpacesTest, FirstVisitRequestsABrowserInTheSpacesProfile) {
  source_.spaces = {Space("default-space"), Space("s2", "Work")};
  controller_.SetSpaces(&source_, &instances_);
  Start();
  Key(100, kVkDigit1 + 1);  // Ctrl+2
  // The Space's profile, by id.
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_EQ(instances_.requested_profiles[0], "Work");
  // The sidebar's Space changes first; nothing is saved yet either way.
  EXPECT_EQ(CurrentInLastSpacesPost(), "s2");
  // The Browser arrives: bound once and presented (focus to its page).
  const size_t presents = host_.presents.size();
  host_.focus_log.clear();
  framework_.RequestedBrowser(200, 1, "Work");
  ASSERT_EQ(host_.presents.size(), presents + 1);
  bool focused = false;
  for (const std::string& entry : host_.focus_log) {
    focused = focused || entry == "instance";
  }
  EXPECT_TRUE(focused);  // Focus to its page on a first visit too.
  EXPECT_EQ(host_.presents.back().window, 200);
  ASSERT_EQ(instances_.bound.size(), 2u);
  EXPECT_EQ(instances_.bound[1].first, 200);
  EXPECT_EQ(instances_.bound[1].second, "s2");
}

TEST_F(SpacesTest, AFirstVisitHidesTheLeavingInstanceAtOnce) {
  Start();
  const size_t presents = host_.presents.size();
  Key(100, kVkDigit1 + 1);
  // The old page is hidden when the switch is made, not when the new
  // Browser arrives (it may never); nothing is presented meanwhile.
  EXPECT_EQ(host_.unpresents, 1);
  EXPECT_EQ(host_.presents.size(), presents);
  framework_.RequestedBrowser(200, 1);
  EXPECT_EQ(host_.presents.back().window, 200);
}

TEST_F(SpacesTest, ARefusedRequestDoesNotHideTheShownInstance) {
  Start();
  instances_.next_token_fails = true;
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(host_.unpresents, 0);  // Nothing changed.
}

TEST_F(SpacesTest, ASwitchToAnExistingInstanceNeedsNoUnpresent) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);
  EXPECT_EQ(host_.unpresents, 1);  // Only the first visit's.
}

TEST_F(SpacesTest, ARefusedRequestLeavesTheWindowWhereItWas) {
  Start();
  instances_.next_token_fails = true;
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(CurrentInLastSpacesPost() == "s2", false);  // No switch.
  controller_.OnShellPageReady(shell_);
  EXPECT_EQ(CurrentInLastSpacesPost(), "default-space");
  EXPECT_TRUE(source_.saved.empty());
}

TEST_F(SpacesTest, ARefusedRequestForTheStartupSpaceSaysSo) {
  source_.spaces = {Space("default-space", "Other")};
  controller_.SetSpaces(&source_, &instances_);
  controller_.SetProfiles(Profiles());
  instances_.next_token_fails = true;
  testing::internal::CaptureStderr();
  Start(100, "Default");
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("no Browser could be requested for Space default-space: "
                     "its profile is not one the client lists"),
            std::string::npos)
      << err;
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, std::vector<int64_t>{100});
}

// A Space whose profile cannot be had. As Mac
// (SpaceManager.swift:10610-10628: a failed spawn goes back to the Space shown
// before; :4331-4346: a log line only, the alert was dropped), the window
// stays, nothing is shown, the Space stays in the strip; the one line says
// which case it was, as Mac's log keeps the two apart.

TEST_F(SpacesTest, ASpaceOfAProfileTheClientDoesNotListStaysUnshownQuietly) {
  source_.spaces = {Space("default-space"), Space("s2", "NoSuchProfile")};
  controller_.SetSpaces(&source_, &instances_);
  controller_.SetProfiles(Profiles());
  Start();
  controller_.OnShellPageReady(shell_);
  host_.overlay_log.clear();
  instances_.next_token_fails = true;  // The framework knows no such id.
  testing::internal::CaptureStderr();
  Key(100, kVkDigit1 + 1);
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("Space s2: its profile is not one the client lists"),
            std::string::npos)
      << err;
  EXPECT_EQ(CurrentInLastSpacesPost(), "default-space");
  EXPECT_EQ(host_.unpresents, 0);
  EXPECT_TRUE(host_.overlay_log.empty());  // No dialog, no notice.
  EXPECT_NE(host_.posts.back().json.find("\"s2\""), std::string::npos);
  EXPECT_TRUE(source_.saved.empty());
}

TEST_F(SpacesTest, ASpaceWhoseBrowserTheFrameworkRefusesSaysSo) {
  source_.spaces = {Space("default-space"), Space("s2", "Profile 1")};
  controller_.SetSpaces(&source_, &instances_);
  controller_.SetProfiles(Profiles());
  Start();
  controller_.OnShellPageReady(shell_);
  host_.overlay_log.clear();
  instances_.next_token_fails = true;
  testing::internal::CaptureStderr();
  Key(100, kVkDigit1 + 1);
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("Space s2: the framework answered 0"), std::string::npos)
      << err;
  EXPECT_EQ(err.find("not one the client lists"), std::string::npos) << err;
  EXPECT_EQ(CurrentInLastSpacesPost(), "default-space");
  EXPECT_TRUE(host_.overlay_log.empty());
}

TEST_F(SpacesTest, ASecondVisitPresentsTheExistingInstance) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);  // Ctrl+1 back to the default Space.
  EXPECT_EQ(host_.presents.back().window, 100);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);  // No new Browser.
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(host_.presents.back().window, 200);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_EQ(instances_.bound.size(), 2u);  // Still once per Browser.
}

TEST_F(SpacesTest, EverySwitchGivesTheKeyboardToThePresentedPage) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  host_.focus_log.clear();
  Key(200, kVkDigit1);
  ASSERT_FALSE(host_.focus_log.empty());
  bool seen = false;
  for (const std::string& entry : host_.focus_log) {
    seen = seen || entry == "instance";
  }
  EXPECT_TRUE(seen);  // Focus to its page.
}

TEST_F(SpacesTest, TheLastActiveSpaceIsSavedOnEverySwitch) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);
  ASSERT_EQ(source_.saved.size(), 2u);
  EXPECT_EQ(source_.saved[0], "s2");
  EXPECT_EQ(source_.saved[1], "default-space");
}

TEST_F(SpacesTest, NextAndPreviousWrapAndAPositionPastTheEndDoesNothing) {
  Start();
  Key(100, kVkLeft, /*alt=*/true);  // Previous from the first: the last.
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  framework_.RequestedBrowser(300, 1);
  EXPECT_EQ(CurrentInLastSpacesPost(), "s3");
  Key(300, kVkRight, /*alt=*/true);  // Next from the last: the first.
  EXPECT_EQ(host_.presents.back().window, 100);
  const size_t requests = instances_.requested_profiles.size();
  Key(100, kVkDigit1 + 8);  // Ctrl+9: there is no ninth Space.
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_EQ(host_.presents.back().window, 100);
}

TEST_F(SpacesTest, SwitchingToTheCurrentSpaceDoesNothing) {
  Start();
  const size_t presents = host_.presents.size();
  Key(100, kVkDigit1);
  EXPECT_EQ(host_.presents.size(), presents);
  EXPECT_TRUE(source_.saved.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(SpacesTest, ARepeatedSwitchWhileTheBrowserIsComingAsksOnce) {
  Start();
  Key(100, kVkDigit1 + 1);
  Key(100, kVkDigit1);      // Back before s2's Browser arrived,
  Key(100, kVkDigit1 + 1);  // and again.
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(SpacesTest, ABrowserForASpaceTheUserLeftIsKeptButNotShown) {
  Start();
  Key(100, kVkDigit1 + 1);
  Key(100, kVkDigit1);  // Left again before the Browser came.
  const size_t presents = host_.presents.size();
  framework_.RequestedBrowser(200, 1);
  EXPECT_EQ(host_.presents.size(), presents);  // Not shown.
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(host_.presents.back().window, 200);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(SpacesTest, ThePageCanSwitchByMessage) {
  Start();
  controller_.OnShellPageMessage(
      shell_, R"({"v":1,"type":"space_select","space_id":"s2"})");
  host_.RunTasks();
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  controller_.OnShellPageMessage(
      shell_, R"({"v":1,"type":"space_select","space_id":"nope"})");
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(SpacesTest, ABackgroundInstanceAskingForActivationSwitchesToItsSpace) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);  // s2 is in the background now.
  // The creation's own calls are over (the task after the creation ran);
  // this one is the page asking for attention.
  host_.RunTasks();
  bool handled = false;
  host_.shows.clear();
  controller_.OnHostedWindowShow(200, /*activate=*/true, &handled);
  EXPECT_EQ(host_.presents.back().window, 200);
  EXPECT_TRUE(handled);
  ASSERT_EQ(host_.shows.size(), 1u);  // And the window asks for activation.
  EXPECT_TRUE(host_.last_activate);
  EXPECT_EQ(CurrentInLastSpacesPost(), "s2");
}

// A beforeunload dialog on quit in a Phi window that is
// covered. Mac raises the window of a presented Space as well
// (SpaceManager.swift:11243-11255, makeKeyAndOrderFront).
TEST_F(SpacesTest, ThePresentedInstanceAskingForActivationRaisesItsWindow) {
  Start();
  host_.RunTasks();  // The creation's own calls are over.
  host_.shows.clear();
  host_.last_activate = false;
  bool handled = false;
  controller_.OnHostedWindowShow(100, /*activate=*/true, &handled);
  EXPECT_TRUE(handled);
  ASSERT_EQ(host_.shows.size(), 1u);
  EXPECT_EQ(host_.shows[0], shell_);
  EXPECT_TRUE(host_.last_activate);
}

// Mac: an inactive show never fronts the window (SpaceManager.swift:11247).
TEST_F(SpacesTest, AnInactiveShowOfThePresentedInstanceRaisesNothing) {
  Start();
  host_.RunTasks();
  host_.shows.clear();
  bool handled = false;
  controller_.OnHostedWindowShow(100, /*activate=*/false, &handled);
  EXPECT_TRUE(handled);
  EXPECT_TRUE(host_.shows.empty());
}

TEST_F(SpacesTest, TheCreationsOwnShowAndActivateDoNotRaiseThePresentedOne) {
  Start();  // 100 is presented inside its creation; no task has run yet.
  host_.shows.clear();
  for (int call = 0; call < 2; ++call) {
    bool handled = false;
    controller_.OnHostedWindowShow(100, /*activate=*/true, &handled);
    EXPECT_TRUE(handled);
  }
  EXPECT_TRUE(host_.shows.empty());
}

TEST_F(SpacesTest, TheCreationsOwnShowAndActivateDoNotSwitchBack) {
  Start();
  Key(100, kVkDigit1 + 1);
  Key(100, kVkDigit1);  // Left before s2's Browser came.
  framework_.RequestedBrowser(200, 1);
  const size_t presents = host_.presents.size();
  // Chromium calls Show and then Activate for each new Browser, inside the
  // same creation (seen on the real binary): neither is a request of the page.
  for (int call = 0; call < 2; ++call) {
    bool handled = false;
    controller_.OnHostedWindowShow(200, true, &handled);
    EXPECT_FALSE(handled);
  }
  EXPECT_EQ(host_.presents.size(), presents);
  host_.RunTasks();
  // After that, a call is the page's.
  bool handled = false;
  controller_.OnHostedWindowShow(200, true, &handled);
  EXPECT_EQ(host_.presents.back().window, 200);
  EXPECT_TRUE(handled);
}

TEST_F(SpacesTest, ABackgroundInstanceClosedByAScriptSimplyVanishes) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);
  host_.KillWindow(200);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty());  // The window stays.
  // The next visit creates a new Browser.
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(instances_.requested_profiles.size(), 2u);
}

TEST_F(SpacesTest, ThePresentedInstanceClosedByAScriptClosesTheWindow) {
  Start();
  host_.KillWindow(100);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  ASSERT_EQ(host_.close_requests.size(), 1u);
  EXPECT_EQ(host_.close_requests[0], shell_);
}

TEST_F(SpacesTest, TheUsersCloseDoesNotAskForASecondClose) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  bool handled = false;
  controller_.OnShellCloseRequested(shell_);  // The close button.
  ASSERT_EQ(host_.close_requests.size(), 1u);
  host_.KillWindow(200);  // The presented instance goes first.
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(host_.close_requests.size(), 1u);
  (void)handled;
}

// A menu closes whenever the window's Space changes, also when a vetoed
// close leaves the Space the window shows without its Browser (found in
// review: only SelectSpace told the overlay).
TEST_F(SpacesTest, AVetoedCloseThatChangesTheSpaceClosesAMenu) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);  // s2 presented.
  controller_.OnOverlayReady(shell_);
  controller_.OnShellCloseRequested(shell_);
  host_.KillWindow(200);
  controller_.OnBrowserWindowClosing(200);
  MenuItem item;
  item.id = "a";
  item.label = "A";
  MenuSpec menu;
  menu.items = {item};
  std::vector<DismissReason> reasons;
  controller_.overlay().OpenMenu(shell_, menu, [&](const OverlayResult& r) {
    reasons.push_back(r.reason);
  });
  controller_.OnShellCloseCancelled(shell_);  // The window shows s1 again.
  EXPECT_EQ(reasons, std::vector<DismissReason>{DismissReason::kSpaceSwitch});
}

TEST_F(SpacesTest, AVetoedCloseShowsAnInstanceThatIsLeft) {
  Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);  // s2 presented.
  controller_.OnShellCloseRequested(shell_);
  host_.KillWindow(200);  // s2 closed, s1's page vetoed.
  controller_.OnBrowserWindowClosing(200);
  controller_.OnShellCloseCancelled(shell_);
  EXPECT_EQ(host_.presents.back().window, 100);
  EXPECT_EQ(CurrentInLastSpacesPost(), "default-space");
}

TEST_F(SpacesTest, ClosingTheShellForgetsTheInstances) {
  Start();
  host_.Destroy(shell_);
  controller_.OnShellClosed(shell_);
  EXPECT_EQ(0, host_.dead_id_calls);
  host_.RunTasks();
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(SpacesTest, WithoutSpacesTheSpaceKeysAreStillOnlyRecorded) {
  FakeShellHost host;
  LinuxShellController plain(&host, &NoResource, 10, 5);
  plain.OnProfileLoaded();
  bool handled = false;
  plain.OnPageKey(0, kVkDigit1 + 1, true, false, false, &handled);
  // No instance known: not ours, not handled (as before).
  EXPECT_FALSE(handled);
}

}  // namespace
}  // namespace phi_client
