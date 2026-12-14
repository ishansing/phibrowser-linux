// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Session restore: the cold start's plan is armed, only the Space each Phi
// window showed comes
// back at once, the others stay parked in the session and are rebuilt when
// the user switches the window to them (Mac SpaceManager.swift, "SM", at
// phibrowser-mac 10286e03). The fake framework answers MaterializeGhostWindow
// and creates the rebuilt Browser inside the call, as the real one does, as
// measured.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "client/space_host.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using session_restore::RestoreEntry;

constexpr int32_t kVkDigit1 = 0x31;
constexpr int32_t kVkQ = 0x51;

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

class LazyRestoreTest : public testing::Test {
 protected:
  LazyRestoreTest() : controller_(&host_, &NoResource, 10, 7) {
    // Strip order: Ctrl+1 default-space, Ctrl+2 s2, Ctrl+3 s3, Ctrl+4 w1.
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3"),
                      Space("w1", "Profile 1")};
    source_.last_active = "s3";
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetAccessGate(&gate_);
    controller_.SetProfiles(
        {{"Default", "Person 1", true}, {"Profile 1", "Person 2", true}});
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
  // The event loop turns until nothing is posted any more (a key's task
  // posts the rebuild's).
  void Settle() {
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }
  // The user switches the window that shows Browser `window` to the Space at
  // strip position `position` (1-based), and the event loop turns.
  void SwitchTo(int64_t window, int position) {
    Key(window, kVkDigit1 + position - 1);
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
  // Two Phi windows at the last quit. W1 showed s2, with default-space
  // parked behind it (8); W2 showed w1 (Profile 1), with s3 parked behind
  // it (11). Each profile has a window it showed.
  void TwoWindowRecord() {
    source_.record = {
        Entry({{7, "s2"}, {8, "default-space"}}, "s2", /*landing=*/true),
        Entry({{9, "w1"}, {11, "s3"}}, "w1")};
  }
  static constexpr char kBothParked[] =
      R"([{"profile":"Default","windowIds":[8,11]}])";
  // The armed cold start of TwoWindowRecord: the receipt names what parked
  // (the whole registry), then the eager Browsers come (the order as
  // measured).
  void ArmedStart() {
    TwoWindowRecord();
    first_ = Open();
    controller_.OnColdStartParkedWindows(kBothParked);
    second_ = framework_.SessionRestoredBrowser(100, 9, "Profile 1");
    framework_.SessionRestoredBrowser(200, 7);
    Settle();
  }
  // The fake framework rebuilds a parked window inside the call, as a
  // Browser `window` with the ghost's id as restored_from.
  void RebuildAs(int64_t window, const char* profile = "Default") {
    instances_.on_materialize = [this, window, profile](int ghost) {
      framework_.SessionRestoredBrowser(window, ghost, profile);
    };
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

// --- The plan (Mac coldStartClassifiedAnswer, SM:3724-3761) ---

TEST_F(LazyRestoreTest, ThePlanRebuildsOnlyTheSpaceEachWindowShowed) {
  TwoWindowRecord();
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
}

TEST_F(LazyRestoreTest, ThePlanIsTheSameEachTimeItIsAsked) {
  // Asked once per profile, answered from memory (SM:3724).
  TwoWindowRecord();
  Open();
  const auto first = controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(200, 7);
  EXPECT_EQ(controller_.ColdStartPlan(), first);
}

TEST_F(LazyRestoreTest, WithoutARecordThePlanIsNotArmed) {
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), std::nullopt);
}

TEST_F(LazyRestoreTest, BehindTheGateAtAStartThePlanParksEveryWindow) {
  // The account is not open and
  // its record not read, so every saved window parks until the gate opens.
  TwoWindowRecord();
  gate_.open = false;
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
}

TEST_F(LazyRestoreTest, AProfileWhoseWindowsWouldAllParkGetsOneEagerWindow) {
  // Profile 1's only window is parked behind
  // W2's s3, so it is made eager too (it comes back as a sibling).
  source_.record = {Entry({{9, "s3"}, {11, "w1"}}, "s3", true)};
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{9, 11}));
}

TEST_F(LazyRestoreTest, TheExtraEagerWindowComesBackHiddenInItsWindow) {
  source_.record = {Entry({{9, "s3"}, {11, "w1"}}, "s3", true)};
  const ShellId first = Open();
  framework_.SessionRestoredBrowser(100, 9);
  framework_.SessionRestoredBrowser(110, 11, "Profile 1");
  host_.RunTasks();
  EXPECT_EQ(host_.shows.size(), 1u);
  EXPECT_EQ(CurrentPostedTo(first), "s3");
  EXPECT_EQ(PresentedIn(first), 100);
  EXPECT_EQ(BoundSpace(110), "w1");
}

// --- The receipt (SM:3768-3781) ---

TEST_F(LazyRestoreTest, AReceiptKeepsTheParkedWindowsInTheRecord) {
  // The next quit and start still know them (SM:4891-4901).
  ArmedStart();
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_EQ(
      source_.record[0].window_map,
      (std::map<int64_t, std::string>{{200, "s2"}, {8, "default-space"}}));
  EXPECT_EQ(source_.record[1].window_map,
            (std::map<int64_t, std::string>{{100, "w1"}, {11, "s3"}}));
}

TEST_F(LazyRestoreTest, AReceiptThatChangesNothingWritesNothing) {
  ArmedStart();
  const size_t writes = source_.record_writes.size();
  controller_.OnColdStartParkedWindows(kBothParked);
  EXPECT_EQ(source_.record_writes.size(), writes);
}

TEST_F(LazyRestoreTest, AReceiptThatChangesTheParkedWindowsWrites) {
  ArmedStart();
  const size_t writes = source_.record_writes.size();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8]}])");
  EXPECT_GT(source_.record_writes.size(), writes);
  EXPECT_EQ(source_.record[1].window_map.count(11), 0u);
}

TEST_F(LazyRestoreTest, APartialReceiptIsUsedAsItArrives) {
  // The head profile reports before the others (as measured):
  // what a receipt names is recorded at once, the next one replaces it.
  TwoWindowRecord();
  Open();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8]}])");
  framework_.SessionRestoredBrowser(100, 9, "Profile 1");
  Settle();
  const auto names = [this](int64_t id) {
    bool named = false;
    for (const RestoreEntry& entry : source_.record) {
      named = named || entry.window_map.count(id) != 0;
    }
    return named;
  };
  EXPECT_TRUE(names(8));
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  EXPECT_TRUE(names(8));
  EXPECT_TRUE(names(11));
}

TEST_F(LazyRestoreTest, AnEntryWhoseWindowDidNotComeKeepsItsParkedWindows) {
  // W2's eager Browser never arrives; its parked window is still
  // written, as a parked-only entry (SM:4977-5045).
  TwoWindowRecord();
  first_ = Open();
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_TRUE(source_.record[1].parked_only);
  EXPECT_EQ(source_.record[1].window_map,
            (std::map<int64_t, std::string>{{11, "s3"}}));
  EXPECT_EQ(source_.record[1].active_space, "w1");
}

// --- Rebuilt on a switch (SM:10169-10310, 11019-11032) ---

TEST_F(LazyRestoreTest, ASwitchRebuildsTheParkedWindowIntoThatWindow) {
  ArmedStart();
  RebuildAs(300);
  SwitchTo(200, 1);  // W1 to default-space.
  ASSERT_EQ(instances_.materialized.size(), 1u);
  EXPECT_EQ(instances_.materialized[0],
            (std::pair<std::string, int>{"Default", 8}));
  EXPECT_TRUE(instances_.requested_profiles.empty());  // No fresh Browser.
  EXPECT_EQ(PresentedIn(first_), 300);
  EXPECT_EQ(BoundSpace(300), "default-space");
  EXPECT_EQ(CurrentPostedTo(first_), "default-space");
}

TEST_F(LazyRestoreTest, TheRebuildRunsFromATaskNotInsideTheSwitch) {
  // Never inside a framework callback.
  ArmedStart();
  RebuildAs(300);
  bool handled = false;
  controller_.OnPageKey(200, kVkDigit1, true, false, false, &handled);
  host_.RunTasks();  // The key's task: the switch.
  EXPECT_TRUE(instances_.materialized.empty());
  host_.RunTasks();  // The rebuild's.
  EXPECT_EQ(instances_.materialized.size(), 1u);
}

TEST_F(LazyRestoreTest, TheRebuiltWindowIsTheLiveOneInTheNextRecord) {
  // Its park record is consumed before the call (SM:10150-10156): the
  // record names the rebuilt Browser, not the parked id.
  ArmedStart();
  RebuildAs(300);
  SwitchTo(200, 1);
  ASSERT_FALSE(source_.record.empty());
  EXPECT_EQ(
      source_.record[0].window_map,
      (std::map<int64_t, std::string>{{200, "s2"}, {300, "default-space"}}));
}

TEST_F(LazyRestoreTest, ARefusalKeepsTheRecordAndTheWindowWhereItWas) {
  // 1, refused for now: no Browser, the window stays on the Space it showed,
  // the next switch tries again (SM:4323-4336).
  ArmedStart();
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  SwitchTo(200, 1);
  EXPECT_EQ(instances_.materialized.size(), 1u);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(CurrentPostedTo(first_), "s2");
  EXPECT_EQ(source_.record[0].window_map.count(8), 1u);
  SwitchTo(200, 1);
  EXPECT_EQ(instances_.materialized.size(), 2u);
}

TEST_F(LazyRestoreTest, NoSuchGhostDropsTheRecordAndTheNextSwitchIsFresh) {
  ArmedStart();
  instances_.materialize_answer = session_restore::kGhostNoSuchGhost;
  SwitchTo(200, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(CurrentPostedTo(first_), "s2");
  EXPECT_EQ(source_.record[0].window_map.count(8), 0u);
  SwitchTo(200, 1);
  EXPECT_EQ(instances_.materialized.size(), 1u);
  EXPECT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
}

TEST_F(LazyRestoreTest, AProfileTheFrameworkNoLongerListsIsNoSuchGhost) {
  // The framework answers 1 there (as measured).
  ArmedStart();
  controller_.SetProfiles({{"Profile 1", "Person 2", true}});
  SwitchTo(200, 1);  // W1 to default-space, a Default Space.
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(source_.record[0].window_map.count(8), 0u);
}

TEST_F(LazyRestoreTest, ASecondSwitchWhileOneIsInFlightStartsNoSecond) {
  ArmedStart();
  RebuildAs(300);
  bool handled = false;
  controller_.OnPageKey(200, kVkDigit1, true, false, false, &handled);
  host_.RunTasks();  // Switched; the rebuild is posted, not run yet.
  controller_.OnPageKey(200, kVkDigit1, true, false, false, &handled);
  Settle();
  EXPECT_EQ(instances_.materialized.size(), 1u);
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(LazyRestoreTest, ABrowserThatArrivesLaterIsStillClaimed) {
  // 0 for a profile that was not loaded: it loads, the Browser comes later
  // (phi_framework_impl.cc:4553-4575).
  ArmedStart();
  SwitchTo(200, 1);
  ASSERT_EQ(instances_.materialized.size(), 1u);
  framework_.SessionRestoredBrowser(300, 8);
  Settle();
  EXPECT_EQ(PresentedIn(first_), 300);
  EXPECT_EQ(BoundSpace(300), "default-space");
}

TEST_F(LazyRestoreTest, AnotherWindowsParkedWindowIsNotRebuiltHere) {
  // Default-space's parked window belongs to W1's entry; W2 opens the
  // Space fresh (SM:4056-4060). W2 is a Profile 1 window; the Space is
  // Default's.
  ArmedStart();
  SwitchTo(100, 1);
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
}

// --- Undo Close of a whole window takes its parked windows along (slice
// 7c; Mac SM:4676-4685, 11387-11400, 13396-13404, 1381-1387 at a3e51aed) ---

// The ids of the parked windows a SetWindowClose call took along.
std::vector<int64_t> GhostIds(const FakeInstanceHost::WindowClose& close) {
  std::vector<int64_t> ids;
  ids.reserve(close.ghosts.size());
  for (const WindowCloseGhost& ghost : close.ghosts) {
    ids.push_back(ghost.window_id);
  }
  return ids;
}

// Mac WindowCloseUndoRoutingTests.swift:322-339: the close record carries
// the window's parked Space, with its Space and profile.
TEST_F(LazyRestoreTest, TheCloseRecordCarriesTheWindowsParkedSpaces) {
  ArmedStart();
  controller_.OnShellCloseRequested(first_);
  ASSERT_EQ(instances_.window_closes.size(), 1u);
  const FakeInstanceHost::WindowClose& close = instances_.window_closes[0];
  EXPECT_EQ(close.members, (std::vector<int64_t>{200}));
  ASSERT_EQ(close.ghosts.size(), 1u);
  EXPECT_EQ(close.ghosts[0].window_id, 8);
  EXPECT_EQ(close.ghosts[0].space, "default-space");
  EXPECT_EQ(close.ghosts[0].profile, "Default");
}

// Mac WindowCloseUndoRoutingTests.swift:333-339, recoverFromVetoedCascade
// (SM:13396-13404): the take-back after a veto carries the same parked
// windows; they stay parked, and a later close takes them along again.
TEST_F(LazyRestoreTest, AVetoTakesTheParkedSpacesBackWithTheRecord) {
  ArmedStart();
  controller_.OnShellCloseRequested(first_);
  controller_.OnShellCloseCancelled(first_);
  ASSERT_EQ(instances_.window_closes.size(), 2u);
  const FakeInstanceHost::WindowClose& back = instances_.window_closes[1];
  EXPECT_EQ(back.close_id, "");
  EXPECT_EQ(back.members, (std::vector<int64_t>{200}));
  EXPECT_EQ(GhostIds(back), (std::vector<int64_t>{8}));
  controller_.OnShellCloseRequested(first_);
  ASSERT_EQ(instances_.window_closes.size(), 3u);
  EXPECT_EQ(GhostIds(instances_.window_closes[2]), (std::vector<int64_t>{8}));
}

// Mac windowCloseGhosts(for:) (SM:4676-4685): a parked window whose Space
// resolves to no profile is left out, the framework could not find it.
TEST_F(LazyRestoreTest, AParkedSpaceWithoutAProfileIsLeftOutOfTheRecord) {
  source_.spaces[2].profile_id = "";  // s3, parked behind the second window.
  ArmedStart();
  controller_.OnShellCloseRequested(second_);
  ASSERT_EQ(instances_.window_closes.size(), 1u);
  EXPECT_TRUE(instances_.window_closes[0].ghosts.empty());
}

// The user closes the first window (s2 shown, default-space parked as 8);
// the close id it was announced under.
std::string CloseFirstWindow(LinuxShellController& controller,
                             FakeShellHost& host,
                             FakeInstanceHost& instances,
                             ShellId first) {
  controller.OnShellCloseRequested(first);
  controller.OnBrowserWindowClosing(200);
  host.KillWindow(200);
  host.Destroy(first);
  controller.OnShellClosed(first);
  return instances.window_closes.empty() ? std::string()
                                         : instances.window_closes[0].close_id;
}

bool RecordNames(const std::vector<RestoreEntry>& record, int64_t id) {
  for (const RestoreEntry& entry : record) {
    if (entry.window_map.count(id) != 0) {
      return true;
    }
  }
  return false;
}

// Undo Close of that window: the framework re-creates the live member, then
// rebuilds the parked window it took along, which arrives with its Space, its
// previous id as restored_from and as the closed window's id, and the close
// id (TRU:221-234, shell header rule 28). It joins the window the first
// member opened, not shown, as Mac's member does (COORD:2889-2915,
// 2984-3004); a switch to its Space shows it, with nothing to rebuild.
TEST_F(LazyRestoreTest, AParkedSpaceComesBackIntoTheWindowItsCloseBroughtBack) {
  ArmedStart();
  const std::string close_id =
      CloseFirstWindow(controller_, host_, instances_, first_);
  ASSERT_FALSE(close_id.empty());
  const ShellId back =
      framework_.UndoCloseMember(600, "s2", close_id.c_str(), true);
  const ShellId ghost = framework_.Create({.window = 700,
                                           .restored_space = "default-space",
                                           .restored_from = 8,
                                           .restored_closed_window = 8,
                                           .close_id = close_id.c_str()});
  controller_.OnWindowCloseSetSettled(close_id.c_str());
  Settle();
  ASSERT_NE(back, 0);
  EXPECT_EQ(ghost, back);
  EXPECT_EQ(PresentedIn(back), 600);
  EXPECT_EQ(BoundSpace(700), "default-space");
  SwitchTo(600, 1);
  EXPECT_EQ(PresentedIn(back), 700);
  EXPECT_EQ(CurrentPostedTo(back), "default-space");
  EXPECT_TRUE(instances_.materialized.empty());
}

// Mac PhiChromiumCoordinator.swift:2700-2719 and SM:4095-4118: a window the
// undo stack rebuilt retires this side's parked record of it first. Here the
// close's write was refused, so the client still held the record.
TEST_F(LazyRestoreTest, AParkedRecordStillHeldIsRetiredWhenItsWindowComesBack) {
  ArmedStart();
  source_.record_write_fails = true;
  const std::string close_id =
      CloseFirstWindow(controller_, host_, instances_, first_);
  source_.record_write_fails = false;
  framework_.UndoCloseMember(600, "s2", close_id.c_str(), true);
  framework_.Create({.window = 700,
                     .restored_space = "default-space",
                     .restored_from = 8,
                     .restored_closed_window = 8,
                     .close_id = close_id.c_str()});
  Settle();
  framework_.ChromiumBrowser(800);  // Another write.
  EXPECT_FALSE(RecordNames(source_.record, 8));
}

// The same for a rebuilt parked window that session restore discards (its
// profile has no Space now): it leaves no parked record behind either.
TEST_F(LazyRestoreTest, ADiscardedParkedSpaceLeavesNoParkedRecord) {
  ArmedStart();
  source_.record_write_fails = true;
  const std::string close_id =
      CloseFirstWindow(controller_, host_, instances_, first_);
  source_.record_write_fails = false;
  framework_.UndoCloseMember(600, "s2", close_id.c_str(), true);
  framework_.Create({.window = 700,
                     .profile = "Profile 9",
                     .restored_space = "default-space",
                     .restored_from = 8,
                     .restored_closed_window = 8,
                     .close_id = close_id.c_str()});
  Settle();
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{700}));
  framework_.ChromiumBrowser(800);
  EXPECT_FALSE(RecordNames(source_.record, 8));
}

// Mac's branch for a member of a window close mints its slot on
// the member's own Space (COORD:2889-2915, slotForTabRestoredWindow ->
// createSlot(initialSpaceId:)); only the last fallback steers off a Space
// another window has parked (fallbackMintSpaceId, :2947). s3 is parked
// behind the second window.
TEST_F(LazyRestoreTest, AWindowCloseMemberLandsOnItsSpaceThoughAnotherParksIt) {
  ArmedStart();
  const ShellId back = framework_.UndoCloseMember(600, "s3", "C1", true);
  Settle();
  ASSERT_NE(back, 0);
  EXPECT_EQ(BoundSpace(600), "s3");
  EXPECT_EQ(CurrentPostedTo(back), "s3");
}

// Undo Close of a single Browser (no close id) takes the same branch
// as a member: Mac's restoredSpaceTarget gives the stamped Space and the
// window gets a new slot there (PhiChromiumCoordinator.swift:2889-2911,
// slotForTabRestoredWindow SM:4595-4597), with no look at parked windows;
// only the last fallback steers (:2933-2947). s3 is parked behind the second
// window.
TEST_F(LazyRestoreTest,
       ASingleReopenedBrowserLandsOnItsSpaceThoughAnotherParksIt) {
  ArmedStart();
  const ShellId back = framework_.TabRestoredBrowser(600, "s3");
  Settle();
  ASSERT_NE(back, 0);
  EXPECT_EQ(BoundSpace(600), "s3");
  EXPECT_EQ(CurrentPostedTo(back), "s3");
}

// Mac ranks restoredSpaceTarget above the session restore's claim
// (PhiChromiumCoordinator.swift:2889-2896): a reopened Browser that also
// names an earlier window, but carries a usable Space, is placed by that
// Space and not steered either.
TEST_F(LazyRestoreTest, AReopenedBrowserWithAnEarlierIdLandsOnItsStampedSpace) {
  ArmedStart();
  const ShellId back = framework_.Create(
      {.window = 600, .restored_space = "s3", .restored_from = 42});
  Settle();
  ASSERT_NE(back, 0);
  EXPECT_EQ(BoundSpace(600), "s3");
  EXPECT_EQ(CurrentPostedTo(back), "s3");
}

// --- Dropped (SM:1319-1389, 6720-6736) ---

// Mac WindowCloseUndoRoutingTests.swift:341-353 and removeSlot
// (SM:1381-1387): the user's close of the window took its parked window
// along, so only the client's record of it goes; the framework keeps its own
// for Undo Close of the window. (This close once dropped both.)
TEST_F(LazyRestoreTest, ClosingTheWindowKeepsChromiumsRecordOfWhatItTookAlong) {
  ArmedStart();
  controller_.OnShellCloseRequested(first_);
  controller_.OnBrowserWindowClosing(200);
  host_.Destroy(first_);
  controller_.OnShellClosed(first_);
  EXPECT_TRUE(instances_.dropped.empty());
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_EQ(source_.record[0].window_map.count(8), 0u);
  EXPECT_EQ(source_.record[0].window_map.count(11), 1u);
  // Not parked here any more: a later write does not name it.
  framework_.ChromiumBrowser(800);
  EXPECT_FALSE(RecordNames(source_.record, 8));
}

// A close the user did not make of the whole window (the page closed the
// instance it showed) took nothing along: its parked windows are dropped
// on both sides (Mac dropParkedGhosts, SM:4152-4181).
TEST_F(LazyRestoreTest, AWindowThePageClosedDropsItsParkedWindowsAsBefore) {
  ArmedStart();
  controller_.OnBrowserWindowClosing(200);
  host_.KillWindow(200);
  Settle();
  ASSERT_EQ(host_.close_requests.size(), 1u);
  EXPECT_TRUE(instances_.window_closes.empty());
  host_.Destroy(first_);
  controller_.OnShellClosed(first_);
  EXPECT_EQ(instances_.dropped,
            (std::vector<std::pair<std::string, int>>{{"Default", 8}}));
}

TEST_F(LazyRestoreTest, AClosedWindowsParkedWindowsStayWhenTheWriteFails) {
  // They leave both sides together or neither.
  ArmedStart();
  source_.record_write_fails = true;
  controller_.OnShellCloseRequested(first_);
  controller_.OnBrowserWindowClosing(200);
  host_.Destroy(first_);
  controller_.OnShellClosed(first_);
  EXPECT_TRUE(instances_.dropped.empty());
  // Still parked here too: a later write that lands names it.
  source_.record_write_fails = false;
  framework_.ChromiumBrowser(800);
  bool eight = false;
  for (const RestoreEntry& entry : source_.record) {
    eight = eight || entry.window_map.count(8) != 0;
  }
  EXPECT_TRUE(eight);
}

TEST_F(LazyRestoreTest, ADropChromiumRefusesIsAcceptedAndTheRecordGoes) {
  // Mac dropParkedGhosts (SM:4149-4180): the refusal is logged and
  // accepted, the client's record is gone either way.
  ArmedStart();
  instances_.drop_answer = false;
  // The page closed the window's last shown instance: a close that takes
  // nothing along (the user's close keeps Chromium's record).
  controller_.OnBrowserWindowClosing(200);
  host_.KillWindow(200);
  Settle();
  host_.Destroy(first_);
  controller_.OnShellClosed(first_);
  EXPECT_EQ(instances_.dropped.size(), 1u);
  framework_.ChromiumBrowser(800);  // Another write.
  for (const RestoreEntry& entry : source_.record) {
    EXPECT_EQ(entry.window_map.count(8), 0u);
  }
}

TEST_F(LazyRestoreTest, ClosingTheLastWindowKeepsItsParkedWindows) {
  // Closing the last Phi window quits.
  ArmedStart();
  controller_.OnShellCloseRequested(second_);
  controller_.OnBrowserWindowClosing(100);
  host_.Destroy(second_);
  controller_.OnShellClosed(second_);
  instances_.dropped.clear();
  controller_.OnShellCloseRequested(first_);
  controller_.OnBrowserWindowClosing(200);
  host_.Destroy(first_);
  controller_.OnShellClosed(first_);
  EXPECT_TRUE(instances_.dropped.empty());
  EXPECT_EQ(source_.record[0].window_map.count(8), 1u);
  // Only the first close (not the last window) was announced.
  EXPECT_EQ(instances_.window_closes.size(), 1u);
}

TEST_F(LazyRestoreTest, AQuitKeepsEveryParkedWindow) {
  ArmedStart();
  Key(200, kVkQ);  // Ctrl+Q asks ...
  Key(200, kVkQ);  // ... and Ctrl+Q again quits.
  controller_.OnBrowserWindowClosing(100);
  host_.Destroy(second_);
  controller_.OnShellClosed(second_);
  EXPECT_TRUE(instances_.dropped.empty());
  EXPECT_TRUE(instances_.window_closes.empty());  // A quit takes nothing.
  // The record frozen at the quit still names both parked windows.
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_EQ(source_.record[0].window_map.count(8), 1u);
  EXPECT_EQ(source_.record[1].window_map.count(11), 1u);
}

TEST_F(LazyRestoreTest, DeletingASpaceDropsItsParkedWindowAtOnce) {
  // Mac finishDeletingSpace (SM:6725-6736): whichever entry parked it.
  ArmedStart();
  controller_.DeleteSpaceForSettings("s3");
  EXPECT_EQ(instances_.dropped,
            (std::vector<std::pair<std::string, int>>{{"Default", 11}}));
  for (const RestoreEntry& entry : source_.record) {
    EXPECT_EQ(entry.window_map.count(11), 0u);
  }
}

// A Space that keeps a parked window is held
// (the data core's hide_space must not answer HIDDEN while one is left);
// the deletion drops it first, so the store's call finds none.
TEST_F(LazyRestoreTest, AParkedWindowHoldsItsSpaceUntilTheDeletionDropsIt) {
  ArmedStart();
  ASSERT_NE(source_.observer, nullptr);
  EXPECT_EQ(source_.observer->Holds("s3"), SpaceHold::kHeld);
  std::vector<SpaceHold> holds;
  source_.on_delete = [&](const std::string& space_id) {
    holds.push_back(source_.observer->Holds(space_id));
  };
  controller_.DeleteSpaceForSettings("s3");
  EXPECT_EQ(holds, (std::vector<SpaceHold>{SpaceHold::kNone}));
}

// --- No record (Mac SM:3477-3484) ---
//
// The device mark "this installation has written a restore record": without
// it the start is the first one of this version, which opens one Phi window
// and drops the old session's windows; with it a start without a record is
// Mac's full replay.

class NoRecordTest : public LazyRestoreTest {
 protected:
  void Mark(bool marked) {
    controller_.SetRestoreMark(marked, [this] { ++marks_; });
  }
  int marks_ = 0;
};

TEST_F(NoRecordTest, WithoutTheMarkThePlanIsArmedAndEmpty) {
  Mark(false);
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
}

TEST_F(NoRecordTest, WithTheMarkThePlanIsNotArmed) {
  // Mac SM:3731: no record, nothing to gate.
  Mark(true);
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), std::nullopt);
}

TEST_F(NoRecordTest, ARecordIsPlannedAsBeforeWithoutTheMark) {
  Mark(false);
  TwoWindowRecord();
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
}

TEST_F(NoRecordTest, BehindTheGateEverythingParksAndNothingIsDroppedYet) {
  // The first-start rule waits for the gate (GateStartTest).
  Mark(false);
  gate_.open = false;
  Open();
  EXPECT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
  controller_.OnColdStartParkedWindows(kBothParked);
  Settle();
  EXPECT_TRUE(instances_.dropped.empty());
}

TEST_F(NoRecordTest, WithoutSpacesThePlanIsNotArmed) {
  FakeShellHost host;
  LinuxShellController plain(&host, &NoResource, 10, 7);
  plain.SetRestoreMark(false, [] {});
  plain.OnProfileLoaded();
  EXPECT_EQ(plain.ColdStartPlan(), std::nullopt);
}

TEST_F(NoRecordTest, TheFirstStartStaysArmedAfterTheMarkIsWritten) {
  // The second profile's plan is asked after the stand-in Browser's record
  // write landed: this run is still the first
  // start.
  Mark(false);
  Open();
  ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
  framework_.SessionRestoredBrowser(100, 0);
  Settle();
  ASSERT_EQ(marks_, 1);
  EXPECT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
}

TEST_F(NoRecordTest, TheMarkIsSetOnceWithTheFirstWriteThatLands) {
  Mark(false);
  Open();
  controller_.ColdStartPlan();
  source_.record_write_fails = true;
  framework_.SessionRestoredBrowser(100, 0);
  Settle();
  ASSERT_GT(source_.refused_record_writes, 0);
  EXPECT_EQ(marks_, 0);  // A refused write sets nothing.
  source_.record_write_fails = false;
  framework_.ChromiumBrowser(200);  // Ctrl+N: another write.
  Settle();
  EXPECT_EQ(marks_, 1);
  framework_.ChromiumBrowser(300);
  Settle();
  EXPECT_EQ(marks_, 1);  // Once.
}

TEST_F(NoRecordTest, AMarkedDeviceIsNotMarkedAgain) {
  Mark(true);
  Open();
  framework_.SessionRestoredBrowser(100, 0);
  Settle();
  ASSERT_FALSE(source_.record_writes.empty());
  EXPECT_EQ(marks_, 0);
}

// The receipts of a first start: every window of every row is dropped with
// that row's profile, once in the run; none becomes a park record.

class FirstStartTest : public NoRecordTest {
 protected:
  // The first start: the plan armed and empty, the head profile's receipt.
  void FirstStart() {
    Mark(false);
    first_ = Open();
    ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
  }
  static constexpr char kHead[] =
      R"([{"profile":"Default","windowIds":[3,7]}])";
  static constexpr char kWhole[] =
      R"([{"profile":"Default","windowIds":[3,7]},)"
      R"({"profile":"Profile 1","windowIds":[9]}])";
  using Drops = std::vector<std::pair<std::string, int>>;
};

TEST_F(FirstStartTest, EveryParkedWindowIsDroppedWithItsRowsProfile) {
  FirstStart();
  controller_.OnColdStartParkedWindows(kWhole);
  Settle();
  EXPECT_EQ(instances_.dropped,
            (Drops{{"Default", 3}, {"Default", 7}, {"Profile 1", 9}}));
}

TEST_F(FirstStartTest, NoParkedWindowIsRecorded) {
  FirstStart();
  controller_.OnColdStartParkedWindows(kWhole);
  framework_.SessionRestoredBrowser(100, 0);  // The stand-in.
  Settle();
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_EQ(source_.record[0].window_map,
            (std::map<int64_t, std::string>{{100, "s3"}}));
}

TEST_F(FirstStartTest, EachWindowIsAskedForOnceAlthoughEveryReceiptListsIt) {
  // Each receipt is the whole store (as measured).
  FirstStart();
  controller_.OnColdStartParkedWindows(kHead);
  Settle();
  framework_.SessionRestoredBrowser(100, 0);
  controller_.OnColdStartParkedWindows(kWhole);
  controller_.OnColdStartParkedWindows(kWhole);
  Settle();
  EXPECT_EQ(instances_.dropped,
            (Drops{{"Default", 3}, {"Default", 7}, {"Profile 1", 9}}));
}

TEST_F(FirstStartTest, ARefusedDropIsNotAskedAgain) {
  FirstStart();
  instances_.drop_answer = false;
  controller_.OnColdStartParkedWindows(kHead);
  Settle();
  controller_.OnColdStartParkedWindows(kHead);
  Settle();
  EXPECT_EQ(instances_.dropped, (Drops{{"Default", 3}, {"Default", 7}}));
}

TEST_F(FirstStartTest, ARowWithoutAProfileOrABadIdIsSkipped) {
  FirstStart();
  controller_.OnColdStartParkedWindows(
      R"([{"windowIds":[4]},{"profile":"","windowIds":[5]},)"
      R"({"profile":7,"windowIds":[8]},)"
      R"({"profile":"Default","windowIds":["6",-2,0,6]}])");
  Settle();
  EXPECT_EQ(instances_.dropped, (Drops{{"Default", 6}}));
}

TEST_F(FirstStartTest, NothingIsDroppedInsideTheReceipt) {
  // The receipt comes from inside the replay (session_restore.cc): a drop
  // re-enters the session service, so it runs from a task.
  FirstStart();
  controller_.OnColdStartParkedWindows(kHead);
  EXPECT_TRUE(instances_.dropped.empty());
  Settle();
  EXPECT_EQ(instances_.dropped.size(), 2u);
}

TEST_F(FirstStartTest, WithARecordTheReceiptsAreParkRecordsAsBefore) {
  // Not a first start: the record's own path, nothing dropped.
  Mark(false);
  ArmedStart();
  EXPECT_TRUE(instances_.dropped.empty());
  EXPECT_EQ(source_.record[1].window_map.count(11), 1u);
}

// --- The shell decision without a record ---

TEST_F(NoRecordTest, WithTheMarkTheFirstRestoredBrowserTakesTheStartupWindow) {
  // Mac's full replay: the first one into the startup window, every
  // further one into a Phi window of its own on a Space, shown, none
  // hidden (SM:2810-2828; CO:2879-2890).
  Mark(true);
  first_ = Open();
  EXPECT_EQ(framework_.SessionRestoredBrowser(100, 5), first_);
  const ShellId other = framework_.SessionRestoredBrowser(200, 6);
  Settle();
  EXPECT_NE(other, 0);
  EXPECT_NE(other, first_);
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_EQ(PresentedIn(other), 200);
  EXPECT_EQ(BoundSpace(200), "s3");  // The Space of the window in use.
}

TEST_F(FirstStartTest, TheStandInTakesTheStartupWindowAndNothingElseOpens) {
  FirstStart();
  controller_.OnColdStartParkedWindows(kWhole);
  // Chromium's new tab window for the head profile: restored_from 0
  // (as measured).
  EXPECT_EQ(framework_.SessionRestoredBrowser(100, 0), first_);
  Settle();
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_EQ(BoundSpace(100), "s3");  // The Space selected last.
  EXPECT_EQ(host_.create_calls, 1);
}

// --- A start behind the closed gate ---
// Behind the gate every saved window parks (the plan is armed and empty).
// When the gate opens the entering account's record is read and the parked
// windows come back by it, as at an ordinary armed start: each on-screen
// entry gets a Phi window with its landing Space's parked window rebuilt,
// the other Spaces stay parked and are rebuilt when switched to; a parked
// window the record does not claim is retired and never shown.

class GateStartTest : public NoRecordTest {
 protected:
  // The start: the gate shut, no Phi window, the plan parks everything and
  // the receipt names it.
  void GateStart(const char* receipt) {
    gate_.open = false;
    Open();
    ASSERT_TRUE(host_.shows.empty());
    ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
    if (receipt) {
      controller_.OnColdStartParkedWindows(receipt);
    }
    Settle();
  }
  // A guest choice or a sign-in: access granted (AccessController::Grant).
  void Enter() {
    gate_.open = true;
    controller_.OpenPhiWindow();
    Settle();
  }
  // The fake framework rebuilds parked window N as Browser 1000 + N.
  void RebuildAll() {
    instances_.on_materialize = [this](int ghost) {
      framework_.SessionRestoredBrowser(1000 + ghost, ghost,
                                        ghost == 9 ? "Profile 1" : "Default");
    };
  }
  ShellId ShellOf(int64_t window) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].window == window) {
        return host_.presents[i].shell;
      }
    }
    return 0;
  }
  std::vector<int> Materialized() {
    std::vector<int> ids;
    ids.reserve(instances_.materialized.size());
    for (const auto& [profile, id] : instances_.materialized) {
      ids.push_back(id);
    }
    return ids;
  }
  // TwoWindowRecord with every window parked (8 and 11 are the siblings).
  static constexpr char kAllParked[] =
      R"([{"profile":"Default","windowIds":[7,8,11]},)"
      R"({"profile":"Profile 1","windowIds":[9]}])";
};

TEST_F(GateStartTest, EachEntryComesBackInItsOwnWindowOnTheSpaceItShowed) {
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  // Only the landing Space of each entry is rebuilt at once.
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9}));
  const ShellId first = ShellOf(1007);
  const ShellId second = ShellOf(1009);
  ASSERT_NE(first, 0);
  ASSERT_NE(second, 0);
  EXPECT_NE(first, second);
  EXPECT_EQ(host_.create_calls, 2);
  EXPECT_EQ(CurrentPostedTo(first), "s2");
  EXPECT_EQ(CurrentPostedTo(second), "w1");
  EXPECT_EQ(BoundSpace(1007), "s2");
  EXPECT_EQ(BoundSpace(1009), "w1");
  // No new Browser is asked for: the windows are the record's.
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(GateStartTest, ASiblingStaysParkedAndIsRebuiltInItsWindowOnASwitch) {
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  const ShellId first = ShellOf(1007);
  SwitchTo(1007, 1);  // default-space: entry 0's parked sibling, 8.
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9, 8}));
  EXPECT_EQ(ShellOf(1008), first);
  EXPECT_EQ(PresentedIn(first), 1008);
}

TEST_F(GateStartTest, AParkedWindowTheRecordDoesNotClaimIsRetiredNotShown) {
  // A Linux choice: it may be another account's;
  // Mac shows every dangling window (phibrowser-mac 10286e03
  // SpaceSessionControllersManager.swift:308-420).
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(R"([{"profile":"Default","windowIds":[7,8,11,50]},)"
            R"({"profile":"Profile 1","windowIds":[9]}])");
  Enter();
  EXPECT_EQ(instances_.dropped,
            (std::vector<std::pair<std::string, int>>{{"Default", 50}}));
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9}));
}

TEST_F(GateStartTest, NothingIsWrittenWhileTheGateIsShut) {
  Mark(true);
  TwoWindowRecord();
  const session_restore::RestoreRecord before = source_.record;
  GateStart(kAllParked);
  framework_.SessionRestoredBrowser(400, 0);  // Chromium's stand-in.
  Settle();
  EXPECT_TRUE(source_.record_writes.empty());
  EXPECT_EQ(source_.record, before);
  EXPECT_TRUE(instances_.dropped.empty());
}

TEST_F(GateStartTest, TheFirstWriteAfterEnteringDescribesTheClaimedWindows) {
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  // Each write holds both entries, never the single new window of today's
  // run (the analysis' measurement); the first lands while the second
  // window's rebuild is still to come.
  ASSERT_FALSE(source_.record_writes.empty());
  for (const session_restore::RestoreRecord& written : source_.record_writes) {
    EXPECT_EQ(written.size(), 2u);
  }
  const session_restore::RestoreRecord& first = source_.record_writes.front();
  ASSERT_EQ(first.size(), 2u);
  EXPECT_EQ(first[0].window_map, (std::map<int64_t, std::string>{
                                     {1007, "s2"}, {8, "default-space"}}));
  EXPECT_EQ(first[1].window_map,
            (std::map<int64_t, std::string>{{9, "w1"}, {11, "s3"}}));
  EXPECT_TRUE(first[0].landing);
  const session_restore::RestoreRecord& last = source_.record_writes.back();
  ASSERT_EQ(last.size(), 2u);
  EXPECT_EQ(last[1].window_map,
            (std::map<int64_t, std::string>{{1009, "w1"}, {11, "s3"}}));
}

TEST_F(GateStartTest, AFirstStartBehindTheGateDropsEverythingAndOpensOne) {
  // No record and no device mark.
  Mark(false);
  RebuildAll();
  GateStart(R"([{"profile":"Default","windowIds":[3,7]}])");
  Enter();
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(instances_.dropped, (std::vector<std::pair<std::string, int>>{
                                    {"Default", 3}, {"Default", 7}}));
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(GateStartTest, AnAccountWithoutARecordGetsOneWindowAndNothingOfThem) {
  // The marked device, an account with no record (another account's
  // windows are parked): nothing claims them.
  Mark(true);
  RebuildAll();
  GateStart(R"([{"profile":"Default","windowIds":[3,7]}])");
  Enter();
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(instances_.dropped, (std::vector<std::pair<std::string, int>>{
                                    {"Default", 3}, {"Default", 7}}));
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(GateStartTest, AGateThatOpensBeforeTheReceiptWaitsForIt) {
  // An event, not a timer: the receipt says what parked.
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(nullptr);
  Enter();
  EXPECT_EQ(host_.create_calls, 0);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  controller_.OnColdStartParkedWindows(kAllParked);
  Settle();
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9}));
  EXPECT_EQ(host_.create_calls, 2);
}

TEST_F(GateStartTest, AReceiptAfterTheClaimClaimsNothingTwice) {
  // A later receipt naming what is still parked (the whole store again):
  // nothing is claimed twice and no window opens.
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,11]}])");
  Settle();
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9}));
  EXPECT_EQ(host_.create_calls, 2);
}

TEST_F(GateStartTest, ALaterProfilesReceiptBringsItsEntryBack) {
  // The gate opened between two profiles' receipts: the first is partial
  // (session_restore.cc: "an incomplete answer while other profiles are
  // still replaying"). Entry 1 lands on w1, Profile 1's, once that reports;
  // never on another of its Spaces meanwhile.
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  GateStart(R"([{"profile":"Default","windowIds":[7,8,11]}])");
  Enter();
  EXPECT_EQ(Materialized(), (std::vector<int>{7}));
  EXPECT_EQ(host_.create_calls, 1);
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,11]},)"
      R"({"profile":"Profile 1","windowIds":[9,60]}])");
  Settle();
  EXPECT_EQ(Materialized(), (std::vector<int>{7, 9}));
  EXPECT_EQ(host_.create_calls, 2);
  EXPECT_EQ(CurrentPostedTo(ShellOf(1009)), "w1");
  EXPECT_EQ(instances_.dropped,
            (std::vector<std::pair<std::string, int>>{{"Profile 1", 60}}));
}

TEST_F(GateStartTest, APlanAskedBeforeTheClaimParksEverything) {
  // The gate opened before any receipt; another profile's replay asks now:
  // no record is read yet, so it parks too.
  Mark(true);
  TwoWindowRecord();
  GateStart(nullptr);
  Enter();
  EXPECT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
}

TEST_F(GateStartTest, AGateShutDuringARunClaimsNothingWhenItOpensAgain) {
  // A sign-out (or a guest's sign-in) closes every Phi
  // window and discards the session; entering again opens one new window.
  // A guard: green before the gate held windows too.
  Mark(true);
  TwoWindowRecord();
  RebuildAll();
  Open();
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(100, 9, "Profile 1");
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  gate_.open = false;
  controller_.CloseAllWindows();
  EXPECT_EQ(controller_.ColdStartPlan(), std::nullopt);
  const size_t asked = instances_.requested_profiles.size();
  const int created = host_.create_calls;
  Enter();
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(host_.create_calls, created + 1);
  EXPECT_EQ(instances_.requested_profiles.size(), asked + 1);
}

// --- The cold-start repair (Mac applyColdStartReplayReceipt,
// settleColdStartRepairs and performColdStartRepair, SM:3889-4019) ---
//
// The case "c5a": the window showed
// default-space on its placeholder page at the last quit, so its Browser was
// written with no tab and the replay drops it; s2 parked behind it. The
// replay half of the receipt names nothing for Default, and Chromium's own
// new tab window arrives after the receipt (as measured).

class ColdStartRepairTest : public GateStartTest {
 protected:
  static constexpr char kC5aParked[] =
      R"([{"profile":"Default","windowIds":[6]}])";
  void C5aRecord() {
    source_.record = {Entry({{5, "default-space"}, {6, "s2"}}, "default-space",
                            /*landing=*/true)};
  }
  // The start up to the receipt's two halves; `stand_in`: Chromium's new tab
  // window 300 comes after them.
  void C5aStart(bool stand_in) {
    C5aRecord();
    first_ = Open();
    ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{5});
    controller_.OnColdStartParkedWindows(kC5aParked);
    controller_.OnColdStartReplayedWindows("Default", {});
    if (stand_in) {
      framework_.ChromiumBrowser(300);
    }
    Settle();
  }
  // TwoWindowRecord where Profile 1's file lost W2's shown window 9: Default
  // replays 7, Profile 1 replays nothing.
  void SecondEntryLost() {
    TwoWindowRecord();
    first_ = Open();
    ASSERT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
    controller_.OnColdStartParkedWindows(kBothParked);
    controller_.OnColdStartReplayedWindows("Default", {7});
    framework_.SessionRestoredBrowser(200, 7);
    controller_.OnColdStartParkedWindows(kBothParked);
    controller_.OnColdStartReplayedWindows("Profile 1", {});
    Settle();
  }
  void ExpectNoRepairOn(const char* space) {
    source_.record = {Entry({{5, space}, {6, "s2"}}, space, /*landing=*/true)};
    first_ = Open();
    controller_.ColdStartPlan();
    controller_.OnColdStartParkedWindows(kC5aParked);
    controller_.OnColdStartReplayedWindows("Default", {});
    Settle();
    EXPECT_EQ(host_.create_calls, 1);
    EXPECT_TRUE(instances_.requested_profiles.empty());
  }
  ShellId LastShown() { return host_.shows.empty() ? 0 : host_.shows.back(); }
};

TEST_F(ColdStartRepairTest, TheStartupWindowClaimsTheEntryWithItsNewTab) {
  // SM:4006-4007: the repaired window takes the entry's slot, so the record
  // holds the entry once, with its parked window (not a new entry beside a
  // parked-only one, the measured c5a).
  C5aStart(/*stand_in=*/true);
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_FALSE(source_.record[0].parked_only);
  EXPECT_EQ(
      source_.record[0].window_map,
      (std::map<int64_t, std::string>{{300, "default-space"}, {6, "s2"}}));
}

TEST_F(ColdStartRepairTest, ASwitchToTheSiblingsSpaceRebuildsItsParkedWindow) {
  // SM:3961-3962: its parked siblings materialize on a switch exactly as if
  // the window had been replayed.
  C5aStart(/*stand_in=*/true);
  RebuildAs(400);
  SwitchTo(300, 2);  // s2.
  EXPECT_EQ(instances_.materialized,
            (std::vector<std::pair<std::string, int>>{{"Default", 6}}));
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(PresentedIn(first_), 400);
}

TEST_F(ColdStartRepairTest, NothingIsOpenedInsideTheReceipt) {
  // API OnColdStartReplayedWindows: synchronous, from inside the replay
  // (guard: green on the code before the repair, which did nothing).
  C5aRecord();
  first_ = Open();
  controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(kC5aParked);
  controller_.OnColdStartReplayedWindows("Default", {});
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(ColdStartRepairTest, AnEmptyStartupWindowGetsANewTabOfTheShownSpace) {
  // SM:4006-4008: a window on the active Space with a new tab page.
  C5aStart(/*stand_in=*/false);
  EXPECT_EQ(host_.create_calls, 1);
  ASSERT_EQ(instances_.requested_profiles, std::vector<std::string>{"Default"});
  framework_.RequestedBrowser(300, 1);
  Settle();
  EXPECT_EQ(PresentedIn(first_), 300);
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_EQ(
      source_.record[0].window_map,
      (std::map<int64_t, std::string>{{300, "default-space"}, {6, "s2"}}));
}

TEST_F(ColdStartRepairTest, AnotherEntryComesBackInAWindowOfItsOwn) {
  // SM:4006-4008 (a window on the active Space with a new tab, in the
  // entry's slot); a Linux choice: the startup window stands for the
  // landing entry only, so another entry gets a new one.
  SecondEntryLost();
  EXPECT_EQ(host_.create_calls, 2);
  const ShellId second = LastShown();
  ASSERT_NE(second, first_);
  EXPECT_EQ(CurrentPostedTo(second), "w1");
  ASSERT_EQ(instances_.requested_profiles,
            std::vector<std::string>{"Profile 1"});
  framework_.RequestedBrowser(500, 1, "Profile 1");
  Settle();
  EXPECT_EQ(PresentedIn(second), 500);
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_FALSE(source_.record[1].parked_only);
  EXPECT_EQ(source_.record[1].window_map,
            (std::map<int64_t, std::string>{{500, "w1"}, {11, "s3"}}));
  // Its sibling comes back in it on a switch.
  RebuildAs(600);
  SwitchTo(500, 3);  // s3.
  EXPECT_EQ(instances_.materialized,
            (std::vector<std::pair<std::string, int>>{{"Default", 11}}));
  EXPECT_EQ(PresentedIn(second), 600);
}

TEST_F(ColdStartRepairTest, AnEntryIsRepairedOncePerStart) {
  // SM:3967: marked repaired first; a later receipt adjudicates again.
  SecondEntryLost();
  controller_.OnColdStartParkedWindows(kBothParked);
  controller_.OnColdStartReplayedWindows("Profile 1", {});
  Settle();
  EXPECT_EQ(host_.create_calls, 2);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(ColdStartRepairTest, NothingOpensWhenAnotherWindowHasTheSpace) {
  // SM:3994-3998: never a Space another window already surfaces.
  source_.record = {Entry({{7, "s2"}}, "s2", /*landing=*/true),
                    Entry({{9, "s2"}, {11, "s3"}}, "s2")};
  first_ = Open();
  controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[11]}])");
  controller_.OnColdStartReplayedWindows("Default", {7});
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(ColdStartRepairTest, AnUnrepairedLandingEntryLeavesNoStartupWindow) {
  // As Mac SM:4014-4019: two windows on
  // default-space, the landing one (9) had no tab and is lost on read; its
  // repair is refused, so the startup window made for it does not stay:
  // one window, and the record (what the next start reads) one entry.
  source_.record = {Entry({{7, "default-space"}}, "default-space"),
                    Entry({{9, "default-space"}}, "default-space",
                          /*landing=*/true)};
  first_ = Open();
  ASSERT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
  controller_.OnColdStartParkedWindows("[]");
  controller_.OnColdStartReplayedWindows("Default", {7});
  framework_.SessionRestoredBrowser(200, 7);
  const ShellId restored = ShellOf(200);
  ASSERT_NE(restored, 0);
  ASSERT_NE(restored, first_);
  Settle();
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(host_.closes, std::vector<ShellId>{first_});
  EXPECT_EQ(LastShown(), restored);
  EXPECT_TRUE(host_.last_activate);
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_EQ(source_.record[0].window_map,
            (std::map<int64_t, std::string>{{200, "default-space"}}));
}

TEST_F(ColdStartRepairTest, AStartupWindowHoldingABrowserIsNotClosed) {
  // Only a startup window that holds no Browser is closed: here a Browser
  // the record does not know (Chromium's stand-in, 300) went into it before
  // the repair ran, and stays.
  source_.record = {Entry({{7, "default-space"}}, "default-space"),
                    Entry({{9, "default-space"}}, "default-space",
                          /*landing=*/true)};
  first_ = Open();
  ASSERT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
  controller_.OnColdStartParkedWindows("[]");
  controller_.OnColdStartReplayedWindows("Default", {7});
  framework_.SessionRestoredBrowser(200, 7);
  framework_.ChromiumBrowser(300);
  ASSERT_EQ(ShellOf(300), first_);
  Settle();
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(PresentedIn(first_), 300);
}

TEST_F(ColdStartRepairTest, AnEmptyWindowAloneOnItsSpaceStays) {
  // A guard: one window that
  // quit on its empty Space; nothing else has the Space, so the startup
  // window takes the entry and is not closed.
  source_.record = {Entry({{5, "default-space"}}, "default-space",
                          /*landing=*/true)};
  first_ = Open();
  ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{5});
  controller_.OnColdStartParkedWindows("[]");
  controller_.OnColdStartReplayedWindows("Default", {});
  Settle();
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(instances_.requested_profiles, std::vector<std::string>{"Default"});
}

TEST_F(ColdStartRepairTest, NothingOpensForASpaceTheStoreNoLongerHolds) {
  // SM:3985-3988 (a Space no store holds is left unrepaired; on Linux its
  // profile is never known, so the decision stays pending).
  source_.record = {Entry({{5, "gone"}, {6, "s2"}}, "gone", /*landing=*/true)};
  first_ = Open();
  controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(kC5aParked);
  controller_.OnColdStartReplayedWindows("Default", {});
  Settle();
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(ColdStartRepairTest, AnIncognitoSpaceIsNeverRepaired) {
  // SM:3923-3927, :520-522 (guard: green on the code before the repair).
  ExpectNoRepairOn("space.incognito-1");
}

TEST_F(ColdStartRepairTest, AnAgentSpaceIsNeverRepaired) {
  // SM:3923-3927, :520-522 (guard: green on the code before the repair).
  ExpectNoRepairOn("agentspace-1");
}

TEST_F(ColdStartRepairTest, AFailedNewTabTakesTheStartupWindowsClaimBack) {
  // SM:4003-4018: the claim made for this attempt is taken back, so a
  // Browser that comes later finds the entry as before.
  instances_.next_token_fails = true;
  C5aStart(/*stand_in=*/false);
  EXPECT_EQ(instances_.requested_profiles, std::vector<std::string>{"Default"});
  framework_.ChromiumBrowser(300);
  Settle();
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_TRUE(source_.record[1].parked_only);
}

TEST_F(ColdStartRepairTest, AFailedNewTabClosesTheWindowOpenedForIt) {
  // SM:4003-4018: the window minted for this attempt is reclaimed.
  instances_.next_token_fails = true;
  SecondEntryLost();
  EXPECT_EQ(host_.create_calls, 2);
  EXPECT_EQ(host_.closes.size(), 1u);
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_TRUE(source_.record[1].parked_only);
}

TEST_F(ColdStartRepairTest, BehindTheGateNothingIsRepairedUntilTheClaim) {
  // A Linux choice: nothing while the gate
  // is shut; after the entering account's record is claimed, the
  // same decision with the receipts kept since the start.
  Mark(true);
  C5aRecord();
  gate_.open = false;
  Open();
  ASSERT_EQ(controller_.ColdStartPlan(), std::vector<int64_t>{});
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[6]}])");
  controller_.OnColdStartReplayedWindows("Default", {});
  Settle();
  EXPECT_EQ(host_.create_calls, 0);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  Enter();
  EXPECT_EQ(host_.create_calls, 1);
  const ShellId shell = LastShown();
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
  ASSERT_EQ(instances_.requested_profiles, std::vector<std::string>{"Default"});
  framework_.RequestedBrowser(300, 1);
  Settle();
  ASSERT_EQ(source_.record.size(), 1u);
  EXPECT_EQ(
      source_.record[0].window_map,
      (std::map<int64_t, std::string>{{300, "default-space"}, {6, "s2"}}));
}

// --- The window's own state on the other ways a window comes back:
// a window held behind the closed gate, a window opened by the cold start
// repair, and an entry no window speaks for. ---

constexpr int32_t kMaximize = phi_framework::kShellWindowMaximize;
constexpr int32_t kEnterFullscreen = phi_framework::kShellWindowEnterFullscreen;

TEST_F(GateStartTest, TheWindowsHeldBehindTheGateComeBackInTheirOwnState) {
  Mark(true);
  TwoWindowRecord();
  source_.record[0].maximized = true;
  source_.record[1].fullscreen = true;
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  const ShellId first = ShellOf(1007);
  const ShellId second = ShellOf(1009);
  ASSERT_NE(first, 0);
  ASSERT_NE(second, 0);
  std::vector<std::pair<ShellId, int32_t>> want{{first, kMaximize},
                                                {second, kEnterFullscreen}};
  EXPECT_EQ(host_.window_actions, want);
}

TEST_F(ColdStartRepairTest, ARepairedWindowComesBackInItsEntrysState) {
  TwoWindowRecord();
  source_.record[1].fullscreen = true;
  first_ = Open();
  ASSERT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
  controller_.OnColdStartParkedWindows(kBothParked);
  controller_.OnColdStartReplayedWindows("Default", {7});
  framework_.SessionRestoredBrowser(200, 7);
  controller_.OnColdStartParkedWindows(kBothParked);
  controller_.OnColdStartReplayedWindows("Profile 1", {});
  Settle();
  ASSERT_EQ(host_.create_calls, 2);
  std::vector<std::pair<ShellId, int32_t>> want{
      {host_.shows.back(), kEnterFullscreen}};
  EXPECT_EQ(host_.window_actions, want);
}

TEST_F(ColdStartRepairTest, AnEntryNoWindowSpeaksForKeepsItsStateInTheRecord) {
  // Mac writes a parked-only entry with the state it had (SM:5473).
  TwoWindowRecord();
  source_.record[1].maximized = true;
  first_ = Open();
  controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  controller_.OnShellFrame(first_, phi_framework::kShellFrameFullscreen, ":");
  Settle();
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_TRUE(source_.record[0].fullscreen);
  EXPECT_TRUE(source_.record[1].parked_only);
  EXPECT_TRUE(source_.record[1].maximized);
}

// --- The windowed rectangle on the other creation paths ---

TEST_F(GateStartTest, TheWindowsHeldBehindTheGateAreCreatedAtTheirRects) {
  Mark(true);
  TwoWindowRecord();
  source_.record[0].rect = session_restore::WindowRect{900, 500, true, 11, 12};
  source_.record[1].rect = session_restore::WindowRect{700, 450, false, 0, 0};
  RebuildAll();
  GateStart(kAllParked);
  Enter();
  ASSERT_EQ(host_.creates.size(), 2u);
  EXPECT_TRUE(host_.creates[0].placed);
  EXPECT_EQ(host_.creates[0].x, 11);
  EXPECT_EQ(host_.creates[0].width, 900);
  EXPECT_FALSE(host_.creates[1].placed);
  EXPECT_EQ(host_.creates[1].width, 700);
  EXPECT_EQ(host_.creates[1].height, 450);
}

TEST_F(ColdStartRepairTest, ARepairedWindowIsCreatedAtItsEntrysRect) {
  TwoWindowRecord();
  source_.record[1].rect = session_restore::WindowRect{700, 450, true, 21, 22};
  first_ = Open();
  ASSERT_EQ(controller_.ColdStartPlan(), (std::vector<int64_t>{7, 9}));
  controller_.OnColdStartParkedWindows(kBothParked);
  controller_.OnColdStartReplayedWindows("Default", {7});
  framework_.SessionRestoredBrowser(200, 7);
  controller_.OnColdStartParkedWindows(kBothParked);
  controller_.OnColdStartReplayedWindows("Profile 1", {});
  Settle();
  ASSERT_EQ(host_.creates.size(), 2u);
  EXPECT_TRUE(host_.creates[1].placed);
  EXPECT_EQ(host_.creates[1].x, 21);
  EXPECT_EQ(host_.creates[1].y, 22);
  EXPECT_EQ(host_.creates[1].width, 700);
  EXPECT_EQ(host_.creates[1].height, 450);
}

TEST_F(ColdStartRepairTest, AnEntryNoWindowSpeaksForKeepsItsRectInTheRecord) {
  TwoWindowRecord();
  source_.record[1].rect = session_restore::WindowRect{700, 450, true, 21, 22};
  first_ = Open();
  controller_.ColdStartPlan();
  controller_.OnColdStartParkedWindows(kBothParked);
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  controller_.OnShellFrame(first_, phi_framework::kShellFrameMaximized, ":");
  Settle();
  ASSERT_EQ(source_.record.size(), 2u);
  EXPECT_TRUE(source_.record[1].parked_only);
  EXPECT_EQ(source_.record[1].rect,
            (session_restore::WindowRect{700, 450, true, 21, 22}));
}

}  // namespace
}  // namespace phi_client
