// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Auto Archive's scan, schedule and record of last use
// through its interface, over a fake framework whose clocks and delayed tasks
// the test drives (no test sleeps) and a real archive store in a temporary
// directory. Expected behaviour is Mac's TabArchiveCoordinator.swift (TAC)
// and TabArchiveRecord.swift (TAR) at 280b18cf.

#include "client/auto_archive.h"

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/store/tab_archive_store.h"
#include "client/tab_archive_state.h"
#include "client/test/auto_archive_fakes.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr int64_t kWindow = 11;
const char kProfile[] = "Default";
const char kSpace[] = "space-1";

AutoArchiveTab Tab(int32_t id, const std::string& url) {
  AutoArchiveTab tab;
  tab.id = id;
  tab.url = url;
  return tab;
}

std::string Key(const std::string& url, const std::string& space = kSpace) {
  return TabArchiveActivityKey(kProfile, space, url);
}

class AutoArchiveTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_auto_archive_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "a");
    fs::create_directories(root_ / "b");
    ASSERT_EQ(store_.Open((root_ / "a").string()),
              TabArchiveStore::OpenResult::kOk);
    port_.store = &store_;
    AutoArchiveWindow window;
    window.window = kWindow;
    window.profile_id = kProfile;
    window.space_id = kSpace;
    window.stored_space = true;
    port_.windows[kWindow] = window;
  }
  void TearDown() override {
    archive_.reset();
    store_.Close();
    fs::remove_all(root_);
  }

  AutoArchiveWindow& W(int64_t id = kWindow) { return port_.windows[id]; }
  // Adds a tab to `window` that was last active `idle_ms` ago.
  AutoArchiveTab& AddTab(int32_t id,
                         const std::string& url,
                         int64_t idle_ms = 0,
                         int64_t window = kWindow) {
    W(window).tabs.push_back(Tab(id, url));
    port_.states[id].active_at = port_.mono - idle_ms;
    return W(window).tabs.back();
  }
  AutoArchiveTab* FindTab(int32_t id) {
    for (auto& [window_id, window] : port_.windows) {
      for (AutoArchiveTab& tab : window.tabs) {
        if (tab.id == id) {
          return &tab;
        }
      }
    }
    return nullptr;
  }
  void Split(std::vector<int32_t> panes, const std::string& id = "split-1") {
    AutoArchiveSplit split;
    split.id = id;
    split.tabs = std::move(panes);
    W().splits.push_back(std::move(split));
  }
  void SetActive(int32_t id) {
    for (AutoArchiveTab& tab : W().tabs) {
      tab.active = tab.id == id;
    }
  }
  // Turns "Archive tabs after" on for `profile` and starts the module.
  void Start(int minutes = kTwelveHours,
             const std::string& profile = kProfile) {
    ASSERT_TRUE(store_.SetPreference(profile, minutes, port_.wall));
    archive_ = std::make_unique<AutoArchive>(port_, sink_);
    archive_->OnStoreChanged();
  }
  // Starts with an ordinary tab 1 that is used now and then left alone, and
  // Runs from the start to just past the interval, which takes in one T1
  // scan after it (they come every 5 minutes): the exclusion tests' tab 1 is
  // due then, once.
  void RunPastTheInterval() { port_.RunFor(12 * kHour + 7 * kMinute); }

  int64_t StoredUse(const std::string& key) {
    const std::map<std::string, int64_t> read = store_.Activity({key});
    const auto it = read.find(key);
    return it == read.end() ? -1 : it->second;
  }

  fs::path root_;
  TabArchiveStore store_;
  AutoArchiveFakePort port_;
  AutoArchiveFakeSink sink_;
  std::unique_ptr<AutoArchive> archive_;
};

using Units = std::vector<std::vector<int32_t>>;

// --- The URL lists (TAR:56-88) ---

TEST(AutoArchiveUrlTest, TheListOfUrlsThatCloseWithoutARecord) {
  for (const char* url :
       {"about:blank", "ABOUT:blank", "blob:https://a.test/x",
        "data:text/plain,", "javascript:void(0)", "chrome://newtab/",
        "phi://newtab", "chrome://conversation/abc", "chrome://quit/",
        "chrome://restart", "chrome://crash", "chrome://gpuhang",
        "CHROME://KILL", "chrome://inducebrowsercrashforrealz",
        "chrome://webuijserror", "chrome://settings/clearBrowserData",
        "phi://settings/resetProfileSettings?origin=x",
        "chrome://settings/triggeredResetProfileSettings"}) {
    EXPECT_TRUE(ClosesWithoutArchive(url)) << url;
    EXPECT_FALSE(IsArchivableTabUrl(url)) << url;
  }
}

TEST(AutoArchiveUrlTest, EveryOtherUrlWithASchemeIsArchived) {
  for (const char* url :
       {"https://a.test/", "http://127.0.0.1:8080/x?y#z", "chrome://history",
        "phi://settings/", "chrome://settings/people", "chrome://extensions",
        "chrome-extension://abcdef/page.html", "file:///tmp/a.html",
        "mailto:a@b.test", "view-source:https://a.test/"}) {
    EXPECT_TRUE(IsArchivableTabUrl(url)) << url;
    EXPECT_FALSE(ClosesWithoutArchive(url)) << url;
  }
}

TEST(AutoArchiveUrlTest, AUrlWithNoSchemeOrAnHttpUrlWithNoHostIsNeither) {
  for (const char* url : {"", "no scheme", "https://", "http:///path"}) {
    EXPECT_FALSE(IsArchivableTabUrl(url)) << url;
    EXPECT_FALSE(ClosesWithoutArchive(url)) << url;
  }
}

// --- TabArchiveStateJson (phi_framework_api.h:2196-2205) ---

TEST(TabArchiveStateTest, ReadsEachRowByTabId) {
  const std::map<int32_t, TabArchiveTabState> rows = ReadTabArchiveStates(
      R"([{"id":3,"lastActiveElapsedMs":6754,"audible":true,"capturing":false,)"
      R"("sharing":true,"fullscreen":false},)"
      R"({"id":4,"lastActiveElapsedMs":-1,"audible":false,"capturing":true,)"
      R"("sharing":false,"fullscreen":true},)"
      R"({"lastActiveElapsedMs":5},{"id":"7"},{"id":8}])");
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows.at(3).elapsed_ms, 6754);
  EXPECT_TRUE(rows.at(3).audible);
  EXPECT_FALSE(rows.at(3).capturing);
  EXPECT_TRUE(rows.at(3).sharing);
  EXPECT_FALSE(rows.at(3).fullscreen);
  EXPECT_EQ(rows.at(4).elapsed_ms, -1);
  EXPECT_TRUE(rows.at(4).capturing);
  EXPECT_TRUE(rows.at(4).fullscreen);
  // A row with only its id: unknown and not protected.
  EXPECT_EQ(rows.at(8).elapsed_ms, -1);
  EXPECT_FALSE(rows.at(8).audible);
}

TEST(TabArchiveStateTest, TextThatIsNotAnArrayGivesNoRows) {
  EXPECT_TRUE(ReadTabArchiveStates("").empty());
  EXPECT_TRUE(ReadTabArchiveStates("{}").empty());
  EXPECT_TRUE(ReadTabArchiveStates("[1,").empty());
}

// --- The judgement ---

// TAC:311-333 with TAR:130-133: first seen now, idle since, due once the
// interval has passed since then.
TEST_F(AutoArchiveTest, AnOrdinaryTabIsDueTheIntervalAfterItsLastUse) {
  AddTab(1, "https://a.test/", 0);
  AddTab(2, "https://active.test/", 0);
  SetActive(2);
  Start();
  port_.RunFor(12 * kHour - kMinute);
  EXPECT_TRUE(sink_.units.empty());
  port_.RunFor(10 * kMinute);
  ASSERT_EQ(sink_.Tabs(), (Units{{1}}));
  const AutoArchiveDueUnit& unit = sink_.units[0];
  EXPECT_EQ(unit.window, kWindow);
  EXPECT_EQ(unit.profile_id, kProfile);
  EXPECT_EQ(unit.space_id, kSpace);
  EXPECT_EQ(unit.members[0].url, "https://a.test/");
  EXPECT_FALSE(unit.members[0].closes_without_archive);
  // First seen at the first scan, 30 s after the start, and idle since.
  EXPECT_EQ(unit.last_active_at_ms, kWallStart + 30 * kSecond);
}

// TAC:301-303: a profile that is Off is not judged.
TEST_F(AutoArchiveTest, AProfileThatIsOffIsNotJudged) {
  AddTab(1, "https://a.test/");
  AutoArchiveWindow other;
  other.window = 12;
  other.profile_id = "Profile 2";
  other.space_id = "space-2";
  other.stored_space = true;
  port_.windows[12] = other;
  AddTab(5, "https://b.test/", 0, 12);
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:145: not Incognito, not an agent Space (Linux: only a stored Space's
// Browser).
TEST_F(AutoArchiveTest, ABrowserOfNoStoredSpaceIsNotJudged) {
  AddTab(1, "https://a.test/");
  AutoArchiveWindow incognito;
  incognito.window = 12;
  incognito.profile_id = kProfile;
  incognito.space_id = "space.incognito.1";
  incognito.stored_space = false;
  port_.windows[12] = incognito;
  AddTab(5, "https://b.test/", 0, 12);
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:149 with BrowserState.swift:1310-1336: pinned and bookmark tabs are not
// ordinary.
TEST_F(AutoArchiveTest, ABoundTabIsNotJudged) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://pinned.test/").bound = true;
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:146: a URL on neither list is not eligible.
TEST_F(AutoArchiveTest, ATabWithNoArchivableUrlIsNotJudged) {
  AddTab(1, "https://a.test/");
  AddTab(2, "");
  AddTab(3, "http:///nohost");
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:146, :357-361: a tab on the close list is judged; the sink is told it
// closes without a record.
TEST_F(AutoArchiveTest, ATabOnTheCloseListIsDueAndMarked) {
  AddTab(1, "chrome://newtab/");
  Start();
  RunPastTheInterval();
  ASSERT_EQ(sink_.Tabs(), (Units{{1}}));
  EXPECT_TRUE(sink_.units[0].members[0].closes_without_archive);
}

// TAC:173-182, one test per protection.
class AutoArchiveProtectionTest : public AutoArchiveTest {
 protected:
  // Tab 1 is a reference that becomes due; tab 2 is idle as long but is
  // protected by `protect` for the whole time.
  void ExpectProtected(const std::function<void()>& protect) {
    AddTab(1, "https://a.test/");
    AddTab(2, "https://b.test/");
    protect();
    Start();
    RunPastTheInterval();
    EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
  }
};

TEST_F(AutoArchiveProtectionTest, TheActiveTabIsProtected) {
  ExpectProtected([this] { SetActive(2); });
}
TEST_F(AutoArchiveProtectionTest, AnAudibleTabIsProtected) {
  ExpectProtected([this] { port_.states[2].audible = true; });
}
TEST_F(AutoArchiveProtectionTest, ACapturingTabIsProtected) {
  ExpectProtected([this] { port_.states[2].capturing = true; });
}
TEST_F(AutoArchiveProtectionTest, ASharingTabIsProtected) {
  ExpectProtected([this] { port_.states[2].sharing = true; });
}
TEST_F(AutoArchiveProtectionTest, AFullscreenTabIsProtected) {
  ExpectProtected([this] { port_.states[2].fullscreen = true; });
}
TEST_F(AutoArchiveProtectionTest, ATabAnAgentDrivesIsProtected) {
  ExpectProtected([this] { port_.driven.insert(2); });
}
// TAC:325-330: an unknown elapsed time is no evidence of idleness.
TEST_F(AutoArchiveProtectionTest, ATabWhoseIdleTimeIsUnknownCountsAsUsed) {
  ExpectProtected([this] { port_.states[2].active_at.reset(); });
}

// TAC:168-171, :199-213: a split of two, three or four panes is
// one unit, its members in slot order.
TEST_F(AutoArchiveTest, ASplitOfTwoThreeOrFourIsOneUnit) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  AddTab(3, "https://c.test/");
  AddTab(4, "https://d.test/");
  AddTab(5, "https://e.test/");
  AddTab(6, "https://f.test/");
  AddTab(7, "https://g.test/");
  AddTab(8, "https://h.test/");
  AddTab(9, "https://i.test/");
  Split({2, 1}, "two");
  Split({5, 3, 4}, "three");
  Split({9, 6, 8, 7}, "four");
  Start();
  RunPastTheInterval();
  ASSERT_EQ(sink_.units.size(), 3u);
  std::vector<std::vector<int32_t>> in_order;
  in_order.reserve(sink_.units.size());
  for (const AutoArchiveDueUnit& unit : sink_.units) {
    std::vector<int32_t> tabs;
    tabs.reserve(unit.members.size());
    for (const AutoArchiveDueUnit::Member& member : unit.members) {
      tabs.push_back(member.tab);
    }
    in_order.push_back(tabs);
  }
  std::sort(in_order.begin(), in_order.end(),
            [](const auto& a, const auto& b) { return a.size() < b.size(); });
  EXPECT_EQ(in_order, (Units{{2, 1}, {5, 3, 4}, {9, 6, 8, 7}}));
}

// TAC:300-310: a split with a pane that is not eligible stays whole.
TEST_F(AutoArchiveTest, ASplitWithABoundPaneIsLeftAlone) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  AddTab(3, "https://c.test/").bound = true;
  Split({2, 3});
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:354-356: a split with a protected pane stays whole.
TEST_F(AutoArchiveTest, ASplitWithAProtectedPaneIsLeftAlone) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  AddTab(3, "https://c.test/");
  Split({2, 3});
  port_.states[3].audible = true;
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAR:169-177, TAC:351-352: two tabs of a Space with one URL share their
// last use, so the active one keeps the other.
TEST_F(AutoArchiveTest, TwoTabsWithOneUrlShareTheirLastUse) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://same.test/");
  AddTab(3, "https://same.test/");
  SetActive(3);
  Start();
  RunPastTheInterval();
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
  EXPECT_GT(StoredUse(Key("https://same.test/")),
            StoredUse(Key("https://a.test/")));
}

// TAC:117-119: a use of a tab that is not eligible is not noted, so using a
// pinned tab does not keep an ordinary tab with its URL.
TEST_F(AutoArchiveTest, UsingABoundTabDoesNotKeepAnOrdinaryOneWithItsUrl) {
  AddTab(1, "https://same.test/");
  AddTab(2, "https://same.test/").bound = true;
  AddTab(3, "https://other.test/");
  Start();
  port_.RunFor(6 * kHour);
  // The user switches to the pinned tab and away again.
  SetActive(2);
  archive_->OnActiveTab(kWindow, 2);
  port_.RunFor(kMinute);
  SetActive(3);
  archive_->OnActiveTab(kWindow, 3);
  port_.RunFor(6 * kHour + 5 * kMinute);
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// TAC:117-130: switching tabs notes a use of the tab left and the one
// shown; the use is written 1 s after the last one (T3).
TEST_F(AutoArchiveTest, AUseIsWrittenOneSecondAfterTheLastOfABurst) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  port_.RunFor(kHour);
  const int64_t first = port_.wall;
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  port_.RunFor(600);
  SetActive(2);
  archive_->OnActiveTab(kWindow, 2);
  const int64_t last = port_.wall;
  port_.RunFor(900);
  // The first use's second has passed, but a later use came within it.
  EXPECT_LT(StoredUse(Key("https://a.test/")), first);
  port_.RunFor(100);
  EXPECT_EQ(StoredUse(Key("https://a.test/")), last);
  EXPECT_EQ(StoredUse(Key("https://b.test/")), last);
}

// Mac guards noteUse on the profile's setting (TAC:118).
TEST_F(AutoArchiveTest, AUseInAProfileThatIsOffIsNotNoted) {
  AddTab(1, "https://a.test/");
  ASSERT_TRUE(store_.SetPreference("Other", kTwelveHours, port_.wall));
  archive_ = std::make_unique<AutoArchive>(port_, sink_);
  archive_->OnStoreChanged();
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  port_.RunFor(2 * kSecond);
  EXPECT_EQ(StoredUse(Key("https://a.test/")), -1);
}

// --- Hazards ---

// The store changes to another account while a use waits to be written:
// it is written to neither, and the new account's scan does not use it.
TEST_F(AutoArchiveTest, AnAccountChangeDropsTheOldAccountsUnwrittenUses) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  port_.RunFor(kHour);
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  TabArchiveStore other;
  ASSERT_EQ(other.Open((root_ / "b").string()),
            TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(other.SetPreference(kProfile, kTwelveHours, port_.wall));
  port_.store = &other;
  archive_->OnStoreChanged();
  port_.RunFor(2 * kSecond);
  EXPECT_LT(StoredUse(Key("https://a.test/")), port_.wall - kHour + kMinute);
  EXPECT_TRUE(other.Activity({Key("https://a.test/")}).empty());
  // The new account's first scan sees tab 1 for the first time.
  port_.RunFor(30 * kSecond);
  const std::map<std::string, int64_t> seen =
      other.Activity({Key("https://a.test/")});
  ASSERT_EQ(seen.size(), 1u);
  EXPECT_EQ(seen.begin()->second, port_.wall - 2 * kSecond);
  port_.store = &store_;
  archive_.reset();
  other.Close();
}

// A timer that fires while there is no open store reads, writes and
// judges nothing.
TEST_F(AutoArchiveTest, ATimerWithNoOpenStoreDoesNothing) {
  AddTab(1, "https://a.test/");
  Start();
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  // The store goes before the use's write (T3) and the scans fire.
  port_.store = nullptr;
  port_.RunFor(13 * kHour);
  EXPECT_TRUE(sink_.units.empty());
  EXPECT_EQ(port_.live_reads, 0);
  EXPECT_EQ(StoredUse(Key("https://a.test/")), -1);
}

// With nothing to post to (no shell), nothing counts as armed.
TEST_F(AutoArchiveTest, ARefusedPostArmsNothing) {
  AddTab(1, "https://a.test/");
  port_.post_ok = false;
  Start();
  EXPECT_FALSE(archive_->armed());
  port_.post_ok = true;
  archive_->OnPreferenceChanged();
  EXPECT_TRUE(archive_->armed());
}

// A scan asked for from inside a scan (the sink's) does not run in it.
TEST_F(AutoArchiveTest, AScanDoesNotRunInsideAScan) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  int nested = 0;
  sink_.on_due = [&] {
    ++nested;
    archive_->ScanForTest();
  };
  RunPastTheInterval();
  // One scan found both due; each was handed over once.
  EXPECT_EQ(sink_.Tabs(), (Units{{1}, {2}}));
  EXPECT_EQ(nested, 2);
}

// After Stop nothing fires, and a use not yet written is dropped (Mac
// stop() cancels it, TAC:92-101).
TEST_F(AutoArchiveTest, AfterStopNothingRunsAndAPendingUseIsDropped) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  port_.RunFor(kHour);
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  const int reads = port_.live_reads;
  archive_->Stop();
  port_.RunFor(13 * kHour);
  EXPECT_LT(StoredUse(Key("https://a.test/")), port_.wall - 13 * kHour);
  EXPECT_EQ(port_.live_reads, reads);
  EXPECT_TRUE(sink_.units.empty());
  EXPECT_FALSE(archive_->armed());
}

// While the quit is under way nothing is scanned or written; a quit
// that was taken back goes on as before.
TEST_F(AutoArchiveTest, WhileQuittingNothingIsScannedOrWritten) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  port_.RunFor(kHour);
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  port_.quitting = true;
  const int reads = port_.live_reads;
  port_.RunFor(12 * kHour);
  EXPECT_EQ(port_.live_reads, reads);
  EXPECT_TRUE(sink_.units.empty());
  port_.quitting = false;
  port_.RunFor(5 * kMinute);
  EXPECT_GT(port_.live_reads, reads);
  EXPECT_EQ(sink_.Tabs(), (Units{{2}}));
}

// The first scan comes 30 s after the start (T2), and a tab seen for the
// first time counts from then, however long the framework says it has been
// idle (a restored tab).
TEST_F(AutoArchiveTest, TheFirstScanIs30SecondsAfterTheStart) {
  AddTab(1, "https://a.test/", int64_t{40} * 24 * kHour);
  Start();
  port_.RunFor(29 * kSecond);
  EXPECT_EQ(port_.live_reads, 0);
  EXPECT_EQ(StoredUse(Key("https://a.test/")), -1);
  port_.RunFor(kSecond);
  EXPECT_EQ(port_.live_reads, 1);
  EXPECT_EQ(StoredUse(Key("https://a.test/")), port_.wall);
  EXPECT_TRUE(sink_.units.empty());
  port_.RunFor(11 * kHour);
  EXPECT_TRUE(sink_.units.empty());
}

// A T1 tick that comes late after a sleep only asks for a scan 30 s
// later (as a wake does, TAC:86-88).
TEST_F(AutoArchiveTest, ALateTickAfterASleepScansThirtySecondsLater) {
  AddTab(1, "https://a.test/");
  Start();
  port_.RunFor(kHour);
  port_.Sleep(12 * kHour);
  const int reads = port_.live_reads;
  // The tick that was due during the sleep comes now.
  port_.RunFor(5 * kMinute);
  EXPECT_EQ(port_.live_reads, reads);
  EXPECT_TRUE(sink_.units.empty());
  port_.RunFor(30 * kSecond);
  EXPECT_EQ(port_.live_reads, reads + 1);
  EXPECT_EQ(sink_.Tabs(), (Units{{1}}));
}

// The wall clock is set back: a last use is never kept in the future, so
// a tab used just before is due the interval after the new now, not later.
TEST_F(AutoArchiveTest, AClockSetBackKeepsNoLastUseInTheFuture) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  // Six hours on, so that the moment the setting was turned on (which is
  // stored and not moved, as on Mac) is still behind the clock set back.
  port_.RunFor(6 * kHour);
  SetActive(1);
  archive_->OnActiveTab(kWindow, 1);
  port_.states[1].active_at = port_.mono;
  SetActive(2);
  archive_->OnActiveTab(kWindow, 2);
  port_.RunFor(2 * kSecond);
  port_.wall -= 5 * kHour;
  port_.RunFor(12 * kHour + 10 * kMinute);
  // Due at least once by then (12 hours after the first scan after the
  // jump), not 17 hours after it.
  std::set<std::vector<int32_t>> due;
  for (const std::vector<int32_t>& tabs : sink_.Tabs()) {
    due.insert(tabs);
  }
  EXPECT_EQ(due, (std::set<std::vector<int32_t>>{{1}}));
}

// The wall clock jumps forward: a tab the framework says was used a
// minute ago is not due.
TEST_F(AutoArchiveTest, AClockSetForwardDoesNotMakeARecentTabDue) {
  AddTab(1, "https://a.test/");
  Start();
  port_.RunFor(kHour);
  port_.states[1].active_at = port_.mono;
  port_.RunFor(kMinute);
  port_.wall += 13 * kHour;
  port_.RunFor(5 * kMinute);
  EXPECT_TRUE(sink_.units.empty());
}

// With every profile Off nothing is armed (Mac keeps its timer: a
// difference nobody can see).
TEST_F(AutoArchiveTest, WithEveryProfileOffNoTimerIsArmed) {
  AddTab(1, "https://a.test/");
  archive_ = std::make_unique<AutoArchive>(port_, sink_);
  archive_->OnStoreChanged();
  EXPECT_FALSE(archive_->armed());
  EXPECT_EQ(port_.posted, 0);
  ASSERT_TRUE(store_.SetPreference(kProfile, kTwelveHours, port_.wall));
  archive_->OnPreferenceChanged();
  EXPECT_TRUE(archive_->armed());
  port_.RunFor(kHour);
  ASSERT_TRUE(store_.SetPreference(kProfile, 0, port_.wall));
  archive_->OnPreferenceChanged();
  EXPECT_FALSE(archive_->armed());
  const int reads = port_.live_reads;
  port_.RunFor(13 * kHour);
  EXPECT_EQ(port_.live_reads, reads);
  EXPECT_TRUE(port_.tasks.empty());
}

// A scan that finds every profile Off (the setting changed without a
// notice, another process's write) posts nothing more.
TEST_F(AutoArchiveTest, AScanThatFindsEveryProfileOffPostsNothingMore) {
  AddTab(1, "https://a.test/");
  Start();
  port_.RunFor(kMinute);
  ASSERT_TRUE(store_.SetPreference(kProfile, 0, port_.wall));
  port_.RunFor(5 * kMinute);
  EXPECT_FALSE(archive_->armed());
  EXPECT_TRUE(port_.tasks.empty());
}

// A setting change while a T2 scan waits replaces it.
TEST_F(AutoArchiveTest, ASettingChangeReplacesAPendingScan) {
  AddTab(1, "https://a.test/");
  Start();
  port_.RunFor(20 * kSecond);
  ASSERT_TRUE(store_.SetPreference(kProfile, 1440, port_.wall));
  archive_->OnPreferenceChanged();
  port_.RunFor(15 * kSecond);
  EXPECT_EQ(port_.live_reads, 0);
  port_.RunFor(15 * kSecond);
  EXPECT_EQ(port_.live_reads, 1);
  port_.RunFor(4 * kMinute);
  EXPECT_EQ(port_.live_reads, 1);
}

// The window closed (or a tab left) after the windows were read and
// before its state was: its tabs count as used now, nothing is due.
TEST_F(AutoArchiveTest, AWindowThatClosesDuringTheScanIsNotDue) {
  AddTab(1, "https://a.test/");
  AddTab(2, "https://b.test/");
  Start();
  port_.RunFor(12 * kHour);
  port_.on_state_read = [this](int64_t window) {
    port_.states.erase(1);  // Tab 1 left before the state was read.
  };
  port_.RunFor(5 * kMinute);
  EXPECT_EQ(sink_.Tabs(), (Units{{2}}));
  port_.on_state_read = [this](int64_t window) { port_.windows.erase(window); };
  sink_.units.clear();
  port_.RunFor(5 * kMinute);
  EXPECT_TRUE(sink_.units.empty());
}

// --- A restart. Mac's last use is the same max(kept, now - elapsed)
// (TAC:323-327). On both, Chromium's session restore gives a tab back the
// last active time it had (session_restore.cc RestoreTab), and a tab made
// visible counts as active then (web_contents_impl.cc
// UpdateVisibilityAndNotifyPageAndView). The framework makes every pane of a
// restored split that holds the active tab visible at once, on Mac as here
// (tabs_proxy.cc OnSplitTabChanged): such a split is used at the start, and
// its time runs from when the user leaves it. A split that does not hold the
// active tab is not shown and keeps its time, as a background tab does. ---

class AutoArchiveRestartTest : public AutoArchiveTest {
 protected:
  // A first run of six hours: a split of tabs 1 and 2 and a background tab 4
  // left alone, tab 3 active; with `split_last`, the user then goes to the
  // split. Then the quit, and the start a minute later on the same store,
  // with the setting as it was.
  void RunThenQuit(bool split_last) {
    AddTab(1, "https://a.test/");
    AddTab(2, "https://b.test/");
    AddTab(3, "https://active.test/");
    AddTab(4, "https://background.test/");
    Split({1, 2});
    SetActive(3);
    Start();
    first_seen_ = port_.wall + AutoArchive::kSettleDelayMs;
    port_.RunFor(6 * kHour);
    ASSERT_TRUE(sink_.units.empty());
    // Written by the first run's scans.
    ASSERT_EQ(StoredUse(Key("https://a.test/")), first_seen_);
    ASSERT_EQ(StoredUse(Key("https://b.test/")), first_seen_);
    if (split_last) {
      Activate(1);
      port_.RunFor(2 * kSecond);
    }
    archive_.reset();
    port_.tasks.clear();
    port_.mono += kMinute;
    port_.wall += kMinute;
  }
  // The start: the window shows the active tab, and both panes of a split
  // that holds it.
  void StartAgain(int32_t active) {
    SetActive(active);
    port_.states[active].active_at = port_.mono;
    if (active == 1 || active == 2) {
      port_.states[1].active_at = port_.mono;
      port_.states[2].active_at = port_.mono;
    }
    archive_ = std::make_unique<AutoArchive>(port_, sink_);
    archive_->OnStoreChanged();
    // Every change of the restored window names its active tab
    // (ClientDelegate::OnWindowChanged).
    archive_->OnActiveTab(kWindow, active);
  }
  // The user switches to `tab`.
  void Activate(int32_t tab) {
    SetActive(tab);
    port_.states[tab].active_at = port_.mono;
    archive_->OnActiveTab(kWindow, tab);
  }
  // The units handed over so far, each once (the fake sink closes nothing, so
  // a due unit is handed over again by every later scan).
  std::set<std::vector<int32_t>> Due() const {
    const Units tabs = sink_.Tabs();
    return {tabs.begin(), tabs.end()};
  }
  // When the first run's first scan saw the tabs: their last use.
  int64_t first_seen_ = 0;
};

TEST_F(AutoArchiveRestartTest,
       ASplitShownAtTheStartRunsFromWhenTheUserLeavesIt) {
  RunThenQuit(/*split_last=*/true);
  StartAgain(/*active=*/1);
  // The user goes back to tab 3 a minute after the start.
  port_.RunFor(kMinute);
  const int64_t left = port_.wall;
  Activate(3);
  // Six hours and a few minutes on: the background tab's twelve hours from
  // the run before have passed, the split's have not.
  port_.RunFor(6 * kHour + 6 * kMinute);
  EXPECT_EQ(Due(), (std::set<std::vector<int32_t>>{{4}}));
  // Not until twelve hours after the user left it, a minute before.
  port_.RunFor(5 * kHour + 53 * kMinute);
  EXPECT_EQ(Due(), (std::set<std::vector<int32_t>>{{4}}));
  // Due by the scan after it, its last use the moment it was left.
  sink_.units.clear();
  port_.RunFor(8 * kMinute);
  ASSERT_EQ(Due(), (std::set<std::vector<int32_t>>{{1, 2}, {4}}));
  for (const AutoArchiveDueUnit& unit : sink_.units) {
    if (unit.members.size() == 2) {
      EXPECT_EQ(unit.last_active_at_ms, left);
    }
  }
}

TEST_F(AutoArchiveRestartTest, ASplitNotShownAtTheStartKeepsItsLastUse) {
  RunThenQuit(/*split_last=*/false);
  StartAgain(/*active=*/3);
  port_.RunFor(6 * kHour + 7 * kMinute);
  ASSERT_EQ(Due(), (std::set<std::vector<int32_t>>{{1, 2}, {4}}));
  for (const AutoArchiveDueUnit& unit : sink_.units) {
    EXPECT_EQ(unit.last_active_at_ms, first_seen_);
  }
}

}  // namespace
}  // namespace phi_client
