// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Session restore: a profile no Space uses, and a
// window reopened from the undo stack. Mac is phibrowser-mac 10286e03; "SM"
// is Sources/States/Space/SpaceManager.swift, "CO" is
// Sources/ChromiumBridge/PhiChromiumCoordinator.swift.
//
//  - The cold start's receipt retires a parked window that no record entry
//    maps and whose profile no Space uses (SM:2216-2221, 4195-4240).
//  - A window reopened with a stamped Space does not take an Incognito
//    Space's (SM:4569-4586), and its fallback Space steers off a Space that
//    has a parked window (SM:4242-4265).
//  - A restored Browser whose profile no Space uses is closed; the Phi window
//    it leaves empty closes too, or, when it is the only one, is given a
//    Browser of its Space at once (CO:2713-2720 without its timer).

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using session_restore::RestoreEntry;

constexpr int32_t kVkDigit1 = 0x31;

RestoreEntry Entry(std::map<int64_t, std::string> map,
                   std::string active,
                   bool landing = false) {
  RestoreEntry entry;
  entry.window_map = std::move(map);
  entry.active_space = std::move(active);
  entry.landing = landing;
  return entry;
}

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class NoSpaceProfileTest : public testing::Test {
 protected:
  NoSpaceProfileTest() : controller_(&host_, &NoResource, 10, 7) {
    // Strip order: default-space, s2, s3 (profile Default), w1 (Profile 1).
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3"),
                      Space("w1", "Profile 1")};
    source_.last_active = "s3";
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetAccessGate(&gate_);
    controller_.SetProfiles(
        {{"Default", "Person 1", true}, {"Profile 1", "Person 2", true}});
    // The end of a Browser the client closed is announced, as the framework
    // does.
    host_.on_forced_close = [this](int64_t window) {
      controller_.OnBrowserWindowClosing(window);
    };
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    return host_.shows.empty() ? 0 : host_.shows[0];
  }
  void Key(int64_t window, int32_t vk) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, /*shift=*/false,
                          /*alt=*/false, &handled);
    EXPECT_TRUE(handled);
    Settle();
  }
  void Settle() {
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }
  std::string CurrentPostedTo(ShellId shell) {
    controller_.OnShellPageReady(shell);
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const FakeShellHost::Post& post = host_.posts[i];
      size_t at = post.json.find("\"current\":\"");
      if (post.shell == shell &&
          post.json.find("\"spaces\"") != std::string::npos &&
          at != std::string::npos) {
        at += 11;
        return post.json.substr(at, post.json.find('"', at) - at);
      }
    }
    return "<none>";
  }
  int64_t PresentedIn(ShellId shell) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].shell == shell) {
        return host_.presents[i].window;
      }
    }
    return 0;
  }
  std::string BoundSpace(int64_t window) {
    for (const auto& [id, space] : instances_.bound) {
      if (id == window) {
        return space;
      }
    }
    return "<none>";
  }
  // Two Phi windows at the last quit. W1 showed s2 with default-space
  // parked behind it (8); W2 showed w1 (Profile 1) with s3 parked behind it
  // (11).
  void TwoWindowRecord() {
    source_.record = {
        Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true),
        Entry({{9, "w1"}, {11, "s3"}}, "w1")};
  }
  static constexpr char kBothParked[] =
      R"([{"profile":"Default","windowIds":[8,11]}])";
  // The armed cold start of TwoWindowRecord, `receipt` as the receipt.
  void ArmedStart(const char* receipt = kBothParked) {
    TwoWindowRecord();
    first_ = Open();
    controller_.OnColdStartParkedWindows(receipt);
    second_ = framework_.SessionRestoredBrowser(100, 9, "Profile 1");
    framework_.SessionRestoredBrowser(200, 7);
    Settle();
  }
  // W1 shows `position` (1-based strip position) and is the window in use.
  void W1ShowsAndHasTheKeyboard(int position) {
    Key(200, kVkDigit1 + position - 1);
    controller_.OnShellActivated(first_);
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeGate gate_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
  ShellId second_ = 0;
};

using Drops = std::vector<std::pair<std::string, int>>;

// --- The receipt retires the windows of a profile no Space uses -----------

TEST_F(NoSpaceProfileTest, AnUnmappedWindowOfAProfileNoSpaceUsesIsDropped) {
  // SM:2216-2221: per profile row, the windows no record entry maps.
  ArmedStart(R"([{"profile":"Default","windowIds":[8,11]},)"
             R"({"profile":"Gone","windowIds":[21,22]},)"
             R"({"profile":"Other","windowIds":[31]}])");
  EXPECT_EQ(instances_.dropped,
            (Drops{{"Gone", 21}, {"Gone", 22}, {"Other", 31}}));
}

TEST_F(NoSpaceProfileTest, TheDropRunsFromATaskNotInsideTheReceipt) {
  // The receipt comes from inside the replay: a drop there re-enters the
  // session service (phi_session_restore.mm:444-451).
  TwoWindowRecord();
  Open();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,11]},)"
      R"({"profile":"Gone","windowIds":[21]}])");
  EXPECT_TRUE(instances_.dropped.empty());
  Settle();
  EXPECT_EQ(instances_.dropped, (Drops{{"Gone", 21}}));
}

TEST_F(NoSpaceProfileTest, AnUnmappedWindowOfAProfileWithASpaceIsNotDropped) {
  // SM:2233-2236: logged only. A guard: the old code drops nothing.
  ArmedStart(R"([{"profile":"Default","windowIds":[8,11,30]}])");
  EXPECT_TRUE(instances_.dropped.empty());
}

TEST_F(NoSpaceProfileTest, AMappedWindowIsNeverDroppedWhateverItsRowSays) {
  // Only the windows no Space maps. A guard.
  ArmedStart(R"([{"profile":"Default","windowIds":[11]},)"
             R"({"profile":"Gone","windowIds":[8]}])");
  EXPECT_TRUE(instances_.dropped.empty());
}

TEST_F(NoSpaceProfileTest, TheOthersAreLoggedAndTheDroppedAreNamed) {
  testing::internal::CaptureStderr();
  ArmedStart(R"([{"profile":"Default","windowIds":[8,11,30]},)"
             R"({"profile":"Gone","windowIds":[21]}])");
  const std::string log = testing::internal::GetCapturedStderr();
  // 30 is the one window left that no Space maps; 21 was retired.
  EXPECT_NE(log.find("1 no Space maps to"), std::string::npos) << log;
  EXPECT_NE(log.find("parked window 21 of Gone"), std::string::npos) << log;
}

TEST_F(NoSpaceProfileTest, ARefusedDropIsLoggedAndNothingElseHappens) {
  instances_.drop_answer = false;
  testing::internal::CaptureStderr();
  ArmedStart(R"([{"profile":"Default","windowIds":[8,11]},)"
             R"({"profile":"Gone","windowIds":[21]}])");
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(instances_.dropped, (Drops{{"Gone", 21}}));
  EXPECT_NE(log.find("not dropped"), std::string::npos) << log;
  // The parked windows of the record stay as they were.
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_EQ(source_.record[0].window_map.count(8), 1u);
  EXPECT_EQ(source_.record[1].window_map.count(11), 1u);
  // Not asked again by the next receipt (each lists the whole store).
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,11]},)"
      R"({"profile":"Gone","windowIds":[21]}])");
  Settle();
  EXPECT_EQ(instances_.dropped, (Drops{{"Gone", 21}}));
}

TEST_F(NoSpaceProfileTest,
       EachWindowIsAskedForOnceAlthoughEveryReceiptListsIt) {
  const char* receipt = R"([{"profile":"Default","windowIds":[8,11]},)"
                        R"({"profile":"Gone","windowIds":[21]}])";
  ArmedStart(receipt);
  controller_.OnColdStartParkedWindows(receipt);
  Settle();
  EXPECT_EQ(instances_.dropped, (Drops{{"Gone", 21}}));
}

// --- A restored Browser of a profile no Space uses ------------------------

// The profile "Nobody" has no Space: a Browser of it that the record claims
// is closed a turn later (existing), and the Phi window it was put in goes
// with it, or gets a Browser of its Space at once.

TEST_F(NoSpaceProfileTest, TheEmptiedWindowCloses) {
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "w1"}}, "w1")};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  ASSERT_NE(made, 0);
  ASSERT_NE(made, first_);
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110}));
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{made}));
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(NoSpaceProfileTest, TheOnlyWindowGetsABrowserOfItsSpace) {
  // Mac's case. Asked for from the discard's task, once
  // the rest of the replay has arrived (it was asked for at once before).
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true)};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7, "Nobody");
  EXPECT_TRUE(instances_.requested_profiles.empty());
  Settle();
  ASSERT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{100}));
  framework_.RequestedBrowser(200, 1, "Default");
  Settle();
  EXPECT_EQ(BoundSpace(200), "s2");
  EXPECT_EQ(PresentedIn(first_), 200);
}

TEST_F(NoSpaceProfileTest, AWindowThatHasAnotherBrowserStaysAndAsksForNothing) {
  // A guard: the old code closes the Browser only.
  source_.record = {
      Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true)};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  framework_.SessionRestoredBrowser(110, 8, "Nobody");
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110}));
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(PresentedIn(first_), 100);
}

TEST_F(NoSpaceProfileTest, ADiscardedMemberBeforeANormalOneAsksForNothing) {
  // A guard, the other order: the discarded Browser arrives first, alone
  // in its window for a moment; the normal one of the same replay follows
  // before the task runs, so the window keeps it and asks for nothing.
  source_.record = {
      Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true)};
  first_ = Open();
  framework_.SessionRestoredBrowser(110, 8, "Nobody");
  framework_.SessionRestoredBrowser(100, 7);
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110}));
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(PresentedIn(first_), 100);
}

// --- Several windows whose restored Browsers are all discarded ------------

// Two Phi windows, each with a sole restored
// Browser of a profile no Space uses. Each window's close task saw the other
// window as remaining (a window asked to close stays among the windows until
// the shell is gone, shell header rules 17-18), so both closed and the
// program ended. The last one stays and gets a Browser of the Space it
// shows (Mac openPersistedSpaceIfDiscardLeftNoWindow, SpaceManager.swift:
// 4494-4513: a discard never leaves the app with no window).
TEST_F(NoSpaceProfileTest, OfTwoDiscardedWindowsTheLastStays) {
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "w1"}}, "w1")};
  first_ = Open();
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  ASSERT_NE(made, first_);
  framework_.SessionRestoredBrowser(100, 7, "Nobody");
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110, 100}));
  // The window whose task ran first closes; the other stays.
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{made}));
  ASSERT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
  framework_.RequestedBrowser(200, 1, "Default");
  Settle();
  EXPECT_EQ(BoundSpace(200), "s2");
  EXPECT_EQ(PresentedIn(first_), 200);
}

TEST_F(NoSpaceProfileTest, OfTwoDiscardedWindowsTheLastStaysInEitherOrder) {
  // The startup window's Browser first: one window closes, the other stays
  // with one Browser asked for the Space it shows.
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "w1"}}, "w1")};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7, "Nobody");
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  ASSERT_NE(made, first_);
  Settle();
  ASSERT_EQ(host_.close_requests.size(), 1u);
  const ShellId stays = host_.close_requests[0] == first_ ? made : first_;
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  const std::string profile = instances_.requested_profiles[0];
  framework_.RequestedBrowser(210, 1, profile.c_str());
  Settle();
  EXPECT_EQ(PresentedIn(stays), 210);
  EXPECT_EQ(BoundSpace(210), stays == first_ ? "s2" : "w1");
  EXPECT_EQ(host_.close_requests.size(), 1u);
}

// A window whose restored Browsers are all discarded, none
// of them alone in it, was left with no Browser and no tab. It gets one
// Browser of the Space it shows, asked for once (the second discard's task
// sees the request on its way).
TEST_F(NoSpaceProfileTest, AWindowWhoseMembersAreAllDiscardedGetsABrowser) {
  source_.record = {
      Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true)};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7, "Nobody");
  framework_.SessionRestoredBrowser(110, 8, "Nobody");
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{100, 110}));
  EXPECT_TRUE(host_.close_requests.empty());
  ASSERT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
  framework_.RequestedBrowser(200, 1, "Default");
  Settle();
  EXPECT_EQ(BoundSpace(200), "s2");
  EXPECT_EQ(PresentedIn(first_), 200);
}

TEST_F(NoSpaceProfileTest, OfTwoWindowsOfDiscardedMembersOneStaysWithABrowser) {
  // W1 (the landing entry, the startup window) had two members,
  // W2 one; all three are of the profile no Space uses.
  source_.record = {Entry({{9, "w1"}}, "w1"),
                    Entry({{7, "s2"}, {8, "s3"}}, "s2", /*landing=*/true)};
  first_ = Open();
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  ASSERT_NE(made, first_);
  framework_.SessionRestoredBrowser(100, 7, "Nobody");
  framework_.SessionRestoredBrowser(101, 8, "Nobody");
  Settle();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110, 100, 101}));
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{made}));
  ASSERT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
  framework_.RequestedBrowser(200, 1, "Default");
  Settle();
  EXPECT_EQ(PresentedIn(first_), 200);
}

// --- A member of the entry that a later replay brings ---------------------

// Chromium replays each profile's session in a task of its own.
// A window whose restored Browsers were all discarded is asked to close
// but stays among the windows until its shell is gone; a member of
// the same entry that another profile's replay brings afterwards was put
// into it and went away with it. It gets a window of its own instead, as on
// Mac a later sibling finds no slot once the slot's last window has left
// (phibrowser-mac f616b194, unlike the header's 10286e03 above:
// SpaceManager.swift:1341-1359 removeSlot drops it from
// restoredSlotsByIndex; slotForRestoreIndex, :3021-3053, then mints one).

// Entry 1 (W2) showed w1 and held a Browser of "Nobody" (9), one of Default
// (12) and one of Profile 1 (13): three profiles, three replays.
TEST_F(NoSpaceProfileTest, ALateMemberGetsAWindowOfItsOwnNotTheClosingOne) {
  source_.record = {
      Entry({{7, "s2"}}, "s2", /*landing=*/true),
      Entry({{9, "s3"}, {12, "default-space"}, {13, "w1"}}, "w1")};
  source_.record[1].rect = session_restore::WindowRect{1000, 700, true, 50, 60};
  source_.record[1].maximized = true;
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  const ShellId closing = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  ASSERT_NE(closing, first_);
  Settle();  // Nobody's replay is over: W2 holds only the discarded 110.
  ASSERT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  // Default's replay, a task later; W2's shell is not gone yet.
  const ShellId own = framework_.SessionRestoredBrowser(120, 12);
  Settle();
  EXPECT_NE(own, 0);
  EXPECT_NE(own, closing);
  EXPECT_NE(own, first_);
  // It stays and holds the member.
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110}));
  EXPECT_TRUE(instances_.requested_profiles.empty());
  // On the Space the entry showed (its Browser is still to come), the
  // member on its own Space behind it.
  EXPECT_EQ(CurrentPostedTo(own), "w1");
  EXPECT_EQ(BoundSpace(120), "default-space");
  // With the entry's saved rectangle and state, as the entry's first window
  // got them.
  ASSERT_FALSE(host_.creates.empty());
  const FakeShellHost::Creation& made = host_.creates.back();
  EXPECT_TRUE(made.placed);
  EXPECT_EQ(made.x, 50);
  EXPECT_EQ(made.y, 60);
  EXPECT_EQ(made.width, 1000);
  EXPECT_EQ(made.height, 700);
  int maximized = 0;
  for (const auto& [target, action] : host_.window_actions) {
    maximized += target == own && action == phi_framework::kShellWindowMaximize;
  }
  EXPECT_EQ(maximized, 1);
}

TEST_F(NoSpaceProfileTest, TheMembersAfterItJoinTheNewWindow) {
  source_.record = {
      Entry({{7, "s2"}}, "s2", /*landing=*/true),
      Entry({{9, "s3"}, {12, "default-space"}, {13, "w1"}}, "w1")};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  const ShellId closing = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  Settle();
  ASSERT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  const ShellId own = framework_.SessionRestoredBrowser(120, 12);
  Settle();
  ASSERT_NE(own, closing);
  // The closing window's shell goes; Profile 1's replay, later still: the
  // entry's window is the new one.
  controller_.OnShellClosed(closing);
  EXPECT_EQ(framework_.SessionRestoredBrowser(130, 13, "Profile 1"), own);
  Settle();
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{110}));
  EXPECT_EQ(PresentedIn(own), 130);  // The Space the entry showed.
}

TEST_F(NoSpaceProfileTest,
       ALateLandingMemberDoesNotTakeTheClosingStartupWindow) {
  // The landing entry took the startup window; its only member so far was
  // discarded and the startup window asked to close (W2 stays). Default's
  // later replay brings the landing entry's other member: neither the
  // entry's window nor the startup window, both the same closing one.
  source_.record = {
      Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true),
      Entry({{9, "w1"}}, "w1")};
  first_ = Open();
  ASSERT_EQ(framework_.SessionRestoredBrowser(100, 7, "Nobody"), first_);
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Profile 1");
  ASSERT_NE(made, first_);
  Settle();
  ASSERT_EQ(host_.close_requests, (std::vector<ShellId>{first_}));
  const ShellId own = framework_.SessionRestoredBrowser(120, 8);
  Settle();
  EXPECT_NE(own, 0);
  EXPECT_NE(own, first_);
  EXPECT_NE(own, made);
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{first_}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{100}));
  EXPECT_EQ(CurrentPostedTo(own), "s2");
  EXPECT_EQ(BoundSpace(120), "default-space");
}

TEST_F(NoSpaceProfileTest, ALateMemberJoinsTheEntrysWindowWhileItStays) {
  // A guard (the old code does it): a window not asked to close keeps
  // taking its entry's members, whatever replay brings them (Mac
  // slotForRestoreIndex reuses restoredSlotsByIndex[index], f616b194
  // :3021-3024).
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "w1"}, {12, "default-space"}}, "w1")};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  const ShellId made = framework_.SessionRestoredBrowser(110, 9, "Profile 1");
  ASSERT_NE(made, first_);
  Settle();
  EXPECT_EQ(framework_.SessionRestoredBrowser(120, 12), made);
  Settle();
  EXPECT_EQ(host_.create_calls, 2);  // The startup window and W2.
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ(PresentedIn(made), 110);
  EXPECT_EQ(BoundSpace(120), "default-space");
}

TEST_F(NoSpaceProfileTest, ALateMemberThatCannotHaveAWindowIsNotPlaced) {
  // A guard of the path the late member now takes: no window can be made,
  // so the claim is dropped and the member is put nowhere, least of all
  // into the closing window.
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "s3"}, {12, "default-space"}}, "w1")};
  first_ = Open();
  framework_.SessionRestoredBrowser(100, 7);
  const ShellId closing = framework_.SessionRestoredBrowser(110, 9, "Nobody");
  Settle();
  ASSERT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  host_.create_succeeds = false;
  EXPECT_EQ(framework_.SessionRestoredBrowser(120, 12), 0);
  Settle();
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{closing}));
  EXPECT_EQ(BoundSpace(120), "<none>");
}

// --- The fallback of a window reopened from the undo stack ---------------

TEST_F(NoSpaceProfileTest, AReopenedWindowSteersOffASpaceThatHasAParkedWindow) {
  // W1 shows s3, which W2's entry has parked (11): the fallback is s3, a
  // second window there would stand beside the parked one (SM:4252-4265);
  // the first Space of the profile with no parked window takes its place:
  // default-space is parked (8), s2 is not.
  ArmedStart();
  W1ShowsAndHasTheKeyboard(3);
  const ShellId b = framework_.TabRestoredBrowser(300, "deleted");
  ASSERT_NE(b, 0);
  Settle();
  EXPECT_EQ(CurrentPostedTo(b), "s2");
  EXPECT_EQ(BoundSpace(300), "s2");
}

TEST_F(NoSpaceProfileTest, AFallbackThatIsNotParkedStands) {
  // A guard.
  ArmedStart();
  controller_.OnShellActivated(first_);  // W1 shows s2.
  const ShellId b = framework_.TabRestoredBrowser(300, "deleted");
  Settle();
  EXPECT_EQ(CurrentPostedTo(b), "s2");
  EXPECT_EQ(BoundSpace(300), "s2");
}

TEST_F(NoSpaceProfileTest, WithNoClearAlternativeTheFallbackStandsAndIsLogged) {
  // Every Space of the profile has a parked window (SM:4290-4294).
  source_.record = {
      Entry({{7, "default-space"}, {8, "s2"}, {10, "s3"}}, "default-space",
            /*landing=*/true),
      Entry({{9, "w1"}, {11, "default-space"}}, "w1")};
  first_ = Open();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,10,11]}])");
  framework_.SessionRestoredBrowser(100, 9, "Profile 1");
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  controller_.OnShellActivated(first_);
  testing::internal::CaptureStderr();
  const ShellId b = framework_.TabRestoredBrowser(300, "deleted");
  Settle();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(CurrentPostedTo(b), "default-space");
  EXPECT_NE(log.find("no clear alternative"), std::string::npos) << log;
}

}  // namespace

namespace incognito_space_test {
namespace {

// A window closed in an Incognito Space comes back stamped with it; Mac does
// not take that stamp (SM:4574-4575: not a Space an automatic switch may go
// to): the window falls back and is put on an Incognito Space by its
// profile, the first one, not the stamped one.
TEST_F(IncognitoSpaceTest, AReopenedWindowDoesNotTakeAnIncognitoSpacesStamp) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(210);
  Key(first_, 210, kVk1 + 1, kCtrl);  // The window in use shows s2.
  controller_.OnShellActivated(first_);
  const ShellId made = framework_.Create(
      {.window = 300, .restored_space = kSecond, .off_the_record = true});
  host_.RunTasks();
  ASSERT_NE(made, 0);
  bool bound_first = false;
  for (const auto& [window, space] : instances_.bound) {
    if (window == 300) {
      bound_first = space == kFirst;
      EXPECT_NE(space, kSecond);
    }
  }
  EXPECT_TRUE(bound_first);
}

// An agent Space is never a stamp either (it is not in the Space list at
// all). A guard: the old code declines it too.
TEST_F(IncognitoSpaceTest, AReopenedWindowDoesNotTakeAnAgentSpacesStamp) {
  Start();
  controller_.OnShellActivated(first_);
  const ShellId made = framework_.TabRestoredBrowser(300, "agentspace-1");
  host_.RunTasks();
  ASSERT_NE(made, 0);
  for (const auto& [window, space] : instances_.bound) {
    if (window == 300) {
      EXPECT_EQ(space, "default-space");
    }
  }
}

}  // namespace
}  // namespace incognito_space_test
}  // namespace phi_client
