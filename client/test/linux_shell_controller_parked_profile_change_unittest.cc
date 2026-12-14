// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Session restore: changing the profile of a Space whose window is parked
// rebuilds that window
// first, under the Space's old profile, and runs the change only once its
// Browser is there, so the parked tabs move with the Space instead of being
// stranded in the old profile's session (Mac SpaceManager.swift, "SM", at
// phibrowser-mac 10286e03: prepareProfileChange SM:7286-7318, the unscoped
// lookup SM:4035-4044). Also the claim of a restored Browser into a Space
// that already has a Browser in that window (Mac registerWindow,
// SM:13068-13079, SM:10491-10496). The fake framework rebuilds a parked
// window inside MaterializeGhostWindow, as the real one does.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using session_restore::RestoreEntry;

RestoreEntry Entry(std::map<int64_t, std::string> map,
                   std::string active,
                   bool landing = false) {
  RestoreEntry entry;
  entry.window_map = std::move(map);
  entry.active_space = std::move(active);
  entry.landing = landing;
  return entry;
}

TabsSnapshot OneTab(const std::string& url) {
  TabItem tab;
  tab.id = 1;
  tab.title = "T";
  tab.url = url;
  tab.active = true;
  TabsSnapshot snapshot;
  snapshot.items = {tab};
  return snapshot;
}

class ParkedProfileChangeTest : public testing::Test {
 protected:
  ParkedProfileChangeTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3"),
                      Space("w1", "Profile 1")};
    source_.last_active = "s2";
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetProfiles(
        {{"Default", "Person 1", true}, {"Profile 1", "Person 2", true}});
  }
  void TearDown() override { host_.RunTasks(); }

  void Settle() {
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }
  // The cold start of `record`: the receipt names `parked`, then the eager
  // Browsers come: W1 (the landing entry's) as 200 from 7, W2 as 100 from 9
  // on Profile 1.
  void ArmedStart(std::vector<RestoreEntry> record, const char* parked) {
    source_.record = std::move(record);
    tabs_.windows[200] = OneTab("https://w1-s2/");
    tabs_.windows[100] = OneTab("https://w2-w1/");
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnColdStartParkedWindows(parked);
    second_ = framework_.SessionRestoredBrowser(100, 9, "Profile 1");
    framework_.SessionRestoredBrowser(200, 7);
    Settle();
    controller_.OnOverlayReady(first_);
    controller_.OnOverlayReady(second_);
    Settle();
  }
  // W1 showed s2 with default-space parked (8); W2 showed w1 with s3 parked
  // (11).
  void StandardStart() {
    ArmedStart({Entry({{7, "s2"}, {8, "default-space"}}, "s2", true),
                Entry({{9, "w1"}, {11, "s3"}}, "w1")},
               R"([{"profile":"Default","windowIds":[8,11]}])");
  }
  // The fake framework rebuilds each parked window inside the call as the
  // next of `windows`, with `url` as its one tab.
  void RebuildAs(std::vector<int64_t> windows, std::vector<std::string> urls) {
    rebuilds_ = std::move(windows);
    for (size_t i = 0; i < rebuilds_.size(); ++i) {
      tabs_.windows[rebuilds_[i]] = OneTab(urls[i]);
    }
    instances_.on_materialize = [this](int ghost) {
      if (next_rebuild_ < rebuilds_.size()) {
        framework_.SessionRestoredBrowser(rebuilds_[next_rebuild_++], ghost);
      }
    };
  }
  std::vector<int> MaterializedGhosts() {
    std::vector<int> ghosts;
    ghosts.reserve(instances_.materialized.size());
    for (const auto& [profile, ghost] : instances_.materialized) {
      ghosts.push_back(ghost);
    }
    return ghosts;
  }
  std::vector<int64_t> Closed() {
    std::vector<int64_t> closed = host_.forced_closes;
    std::sort(closed.begin(), closed.end());
    return closed;
  }
  const SpaceInfo* Stored(const char* id) {
    for (const SpaceInfo& space : source_.spaces) {
      if (space.id == id) {
        return &space;
      }
    }
    return nullptr;
  }
  bool Parked(int64_t ghost) {
    for (const RestoreEntry& entry : source_.record) {
      if (entry.window_map.count(ghost) != 0) {
        return true;
      }
    }
    return false;
  }
  std::vector<std::string> CallsOn(int64_t window, const std::string& verb) {
    std::vector<std::string> found;
    const std::string prefix = verb + " " + std::to_string(window);
    for (const std::string& call : tabs_.calls) {
      if (call.rfind(prefix, 0) == 0) {
        found.push_back(call);
      }
    }
    return found;
  }
  // The strip's Change Profile: the area menu's row, then the dialog's
  // Change Profile button, as the overlay page answers.
  void StripChange(ShellId shell, const std::string& profile) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
    Answer(shell, "menu", "\"item\":\"change_profile:" + profile + "\"",
           "choose");
    Answer(shell, "dialog", "\"button\":\"change\"", "button");
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    Settle();
  }
  void Answer(ShellId shell,
              const char* kind,
              const std::string& field,
              const char* type) {
    std::string open;
    for (size_t i = port_.posts.size(); i-- > 0 && open.empty();) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        open = json;
      }
    }
    ASSERT_FALSE(open.empty()) << kind;
    const std::string id = std::to_string(OverlayId(open));
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"" + std::string(type) + "\",\"id\":" + id +
                "," + field + "}")
                   .c_str());
    Settle();
  }
  // Shows `space` in `shell`; a Browser request it causes is answered as
  // `window` on `profile`.
  void ShowAnswered(ShellId shell,
                    const char* space,
                    int64_t window,
                    const char* profile) {
    const size_t before = instances_.requested_profiles.size();
    Page(shell,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    tabs_.windows[window] = OneTab("chrome://newtab/");
    framework_.RequestedBrowser(window, before + 1, profile);
    Settle();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
  ShellId second_ = 0;
  std::vector<int64_t> rebuilds_;
  size_t next_rebuild_ = 0;
};

// --- The settings' change, a Space no window shows ---------------------

// SM:7294-7318: the parked window is rebuilt first, under the Space's
// profile as it is still stored, and the store is not written while its
// Browser has not come.
TEST_F(ParkedProfileChangeTest, ASettingsChangeRebuildsTheParkedWindowFirst) {
  StandardStart();
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_EQ(instances_.materialized,
            (std::vector<std::pair<std::string, int>>{{"Default", 11}}));
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(Stored("s3")->profile_id, "Default");
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

// After its Browser came the change runs as for a Space with a hidden
// Browser: the rebuilt one's tabs are taken, the store names the new
// profile, the rebuilt Browser closes, and the next Browser of the Space,
// in the new profile, gets its tabs (SM:7312-7315, then :7326-7349).
TEST_F(ParkedProfileChangeTest,
       AfterTheRebuildTheParkedTabsMoveToTheNewProfile) {
  StandardStart();
  RebuildAs({300}, {"https://parked-s3/"});
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s3|Profile 1"}));
  EXPECT_EQ(Closed(), (std::vector<int64_t>{300}));
  EXPECT_FALSE(Parked(11));
  // Never shown: neither window shows s3.
  EXPECT_NE(host_.presented_instance(first_), 300);
  EXPECT_NE(host_.presented_instance(second_), 300);
  controller_.OnBrowserWindowClosing(300);
  Settle();
  ShowAnswered(first_, "s3", 400, "Profile 1");
  EXPECT_EQ(instances_.requested_profiles.back(), "Profile 1");
  EXPECT_EQ(CallsOn(400, "open"),
            (std::vector<std::string>{"open 400 https://parked-s3/"}));
}

// Answer 1 (refused for now): the change does not happen, the parked
// record stays for a later switch, and a later change is not refused as
// one under way (SM:7308-7311, SM:10249-10262).
TEST_F(ParkedProfileChangeTest, ARefusedRebuildLeavesTheProfileAndTheRecord) {
  StandardStart();
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_EQ(MaterializedGhosts(), (std::vector<int>{11}));
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(Stored("s3")->profile_id, "Default");
  EXPECT_TRUE(Parked(11));
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_EQ(MaterializedGhosts(), (std::vector<int>{11, 11}));
  EXPECT_TRUE(source_.profile_changes.empty());
}

// No such ghost: the record goes as the restore drops it, and the
// change still does not happen (SM:7308-7311).
TEST_F(ParkedProfileChangeTest, ANoSuchGhostAnswerDropsTheRecordOnly) {
  StandardStart();
  instances_.materialize_answer = session_restore::kGhostNoSuchGhost;
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(Stored("s3")->profile_id, "Default");
  // Retired: the next switch to s3 asks for a fresh Browser of its profile.
  ShowAnswered(first_, "s3", 400, "Default");
  EXPECT_EQ(MaterializedGhosts(), (std::vector<int>{11}));
  EXPECT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Default"}));
}

// While the rebuild is under way, a second change is refused as one under
// way (Linux's one change at a time, SpaceProfileRefusal).
TEST_F(ParkedProfileChangeTest, ASecondChangeDuringTheRebuildIsRefused) {
  StandardStart();
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  controller_.ChangeSpaceProfileForSettings("s2", "Profile 1");
  Settle();
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

// The window the rebuild went to closes before its Browser came: the change
// ends refused, and a later change is not blocked by it.
TEST_F(ParkedProfileChangeTest, AClosedHostWindowEndsTheChange) {
  StandardStart();
  controller_.OnShellActivated(second_);
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  ASSERT_EQ(MaterializedGhosts(), (std::vector<int>{11}));
  controller_.OnShellClosed(second_);
  Settle();
  controller_.ChangeSpaceProfileForSettings("s2", "Profile 1");
  Settle();
  EXPECT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Profile 1"}));
}

// --- Several parked windows, any entry --------------------------------

// Both entries parked a window of s3: each is rebuilt, the lowest id first,
// in a window that holds no Browser of s3, before the change runs once
// (the re-entry, SM:7312-7315, finds the next one).
TEST_F(ParkedProfileChangeTest, TwoParkedWindowsAreBothRebuiltFirst) {
  ArmedStart({Entry({{7, "s2"}, {8, "default-space"}, {13, "s3"}}, "s2", true),
              Entry({{9, "w1"}, {11, "s3"}}, "w1")},
             R"([{"profile":"Default","windowIds":[8,11,13]}])");
  RebuildAs({300, 301}, {"https://first/", "https://second/"});
  controller_.ChangeSpaceProfileForSettings("s3", "Profile 1");
  Settle();
  EXPECT_EQ(MaterializedGhosts(), (std::vector<int>{11, 13}));
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s3|Profile 1"}));
  EXPECT_EQ(Closed(), (std::vector<int64_t>{300, 301}));
  controller_.OnBrowserWindowClosing(300);
  controller_.OnBrowserWindowClosing(301);
  Settle();
  ShowAnswered(first_, "s3", 400, "Profile 1");
  std::vector<std::string> opened = CallsOn(400, "open");
  std::sort(opened.begin(), opened.end());
  EXPECT_EQ(opened, (std::vector<std::string>{"open 400 https://first/",
                                              "open 400 https://second/"}));
}

// --- The strip's change, a shown Space --------------------------------

// W1 shows s2; W2's entry parked a window of s2 (12). The strip's change
// finds it although W1's own entry has none (SM:4035-4044) and writes
// nothing before its Browser came.
TEST_F(ParkedProfileChangeTest, AStripChangeFindsAnotherEntrysParkedWindow) {
  ArmedStart({Entry({{7, "s2"}, {8, "default-space"}}, "s2", true),
              Entry({{9, "w1"}, {12, "s2"}}, "w1")},
             R"([{"profile":"Default","windowIds":[8,12]}])");
  StripChange(first_, "Profile 1");
  EXPECT_EQ(instances_.materialized,
            (std::vector<std::pair<std::string, int>>{{"Default", 12}}));
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(host_.presented_instance(first_), 200);
}

// Then the strip's change as today: the shown Browser's and the rebuilt
// one's tabs reopen in the new profile's Browser, which takes W1's place;
// both old ones close.
TEST_F(ParkedProfileChangeTest, AStripChangeCarriesTheShownAndTheParkedTabs) {
  ArmedStart({Entry({{7, "s2"}, {8, "default-space"}}, "s2", true),
              Entry({{9, "w1"}, {12, "s2"}}, "w1")},
             R"([{"profile":"Default","windowIds":[8,12]}])");
  RebuildAs({300}, {"https://parked-s2/"});
  StripChange(first_, "Profile 1");
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s2|Profile 1"}));
  ASSERT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Profile 1"}));
  tabs_.windows[401] = OneTab("chrome://newtab/");
  framework_.RequestedBrowser(401, 1, "Profile 1");
  Settle();
  EXPECT_EQ(host_.presented_instance(first_), 401);
  EXPECT_EQ(CallsOn(401, "open"),
            (std::vector<std::string>{"open 401 https://w1-s2/",
                                      "open 401 https://parked-s2/"}));
  EXPECT_EQ(Closed(), (std::vector<int64_t>{200, 300}));
}

TEST_F(ParkedProfileChangeTest,
       AStripChangeWhoseRebuildIsRefusedChangesNothing) {
  ArmedStart({Entry({{7, "s2"}, {8, "default-space"}}, "s2", true),
              Entry({{9, "w1"}, {12, "s2"}}, "w1")},
             R"([{"profile":"Default","windowIds":[8,12]}])");
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  StripChange(first_, "Profile 1");
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_TRUE(Parked(12));
  EXPECT_EQ(host_.presented_instance(first_), 200);
  EXPECT_TRUE(host_.forced_closes.empty());
}

// A Linux choice (no Mac counterpart that keeps the shown window): with no Phi
// window that holds no Browser of the Space, the parked window has nowhere
// to go and the change is refused. Here W2's window never came back, and
// W1 shows s2, whose window W2's entry parked.
TEST_F(ParkedProfileChangeTest,
       WithNoWindowToHoldTheParkedOneTheChangeIsRefused) {
  source_.record = {Entry({{7, "s2"}, {8, "default-space"}}, "s2", true),
                    Entry({{9, "w1"}, {12, "s2"}}, "w1")};
  tabs_.windows[200] = OneTab("https://w1-s2/");
  controller_.OnProfileLoaded();
  first_ = host_.shows.empty() ? 0 : host_.shows[0];
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8,12]}])");
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  controller_.OnOverlayReady(first_);
  StripChange(first_, "Profile 1");
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(host_.presented_instance(first_), 200);
}

// Guard: a Space with no parked window takes today's path, no rebuild.
TEST_F(ParkedProfileChangeTest, ASpaceWithoutAParkedWindowIsChangedAsBefore) {
  StandardStart();
  StripChange(first_, "Profile 1");
  EXPECT_TRUE(instances_.materialized.empty());
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s2|Profile 1"}));
  EXPECT_EQ(instances_.requested_profiles,
            (std::vector<std::string>{"Profile 1"}));
}

// --- A claim into a Space the window already has a Browser of ---------

// The measured case: s2 moved to Profile 1 while
// its window was parked; the old window (8) comes back on Default, is put
// right to default-space and shown; then default-space's own Browser (7)
// is claimed there too. Mac's registerWindow: the one that registers last
// takes the place, the earlier one is closed a turn later (SM:13068-13079,
// SM:10491-10496). Before: 200 was added nowhere and listed by nothing.
TEST_F(ParkedProfileChangeTest,
       AClaimIntoATakenSpaceReplacesTheEarlierBrowser) {
  source_.spaces[1].profile_id = "Profile 1";
  source_.record = {
      Entry({{7, "default-space"}, {8, "s2"}}, "default-space", true)};
  tabs_.windows[300] = OneTab("https://pc-beta/");
  tabs_.windows[200] = OneTab("https://pc-def/");
  controller_.OnProfileLoaded();
  first_ = host_.shows.empty() ? 0 : host_.shows[0];
  framework_.SessionRestoredBrowser(300, 8);
  Settle();
  ASSERT_EQ(host_.presented_instance(first_), 300);
  framework_.SessionRestoredBrowser(200, 7);
  Settle();
  EXPECT_EQ(host_.presented_instance(first_), 200);
  EXPECT_EQ(Closed(), (std::vector<int64_t>{300}));
  ASSERT_FALSE(source_.record.empty());
  EXPECT_EQ(source_.record[0].window_map.count(200), 1u);
  EXPECT_EQ(source_.record[0].window_map.count(300), 0u);
}

}  // namespace
}  // namespace phi_client
