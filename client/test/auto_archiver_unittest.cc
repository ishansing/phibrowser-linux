// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Auto Archive's archiver through its interface: the
// scan of client/auto_archive.h hands it the due units, over the fake
// framework of auto_archive_fakes.h (no sleeps) and a real archive store in
// a temporary directory. Expected behaviour is Mac's
// TabArchiveCoordinator.swift (TAC) and OverlayToastCenter.swift (OTC) at
// 68ff87a9.

#include "client/auto_archiver.h"

#include <unistd.h>

#include <cstddef>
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

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/auto_archive.h"
#include "client/overlay_content.h"
#include "client/store/tab_archive_store.h"
#include "client/test/auto_archive_fakes.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr int64_t kWindow = 11;
constexpr int64_t kShell = 501;
const char kProfile[] = "Default";
const char kSpace[] = "space-1";
const char kSpaceName[] = "Work";
// Idle long enough for "12 hours".
constexpr int64_t kIdle = 13 * kHour;

// Hands each due unit to the archiver, after `before` (what happens between
// the scan's judgement and the sink).
class RelaySink : public AutoArchiveSink {
 public:
  void OnDue(const AutoArchiveDueUnit& unit) override {
    ++units;
    if (before) {
      before(unit);
    }
    if (archiver) {
      archiver->OnDue(unit);
    }
  }
  void OnScanEnd() override {
    if (archiver) {
      archiver->OnScanEnd();
    }
  }
  AutoArchiver* archiver = nullptr;
  std::function<void(const AutoArchiveDueUnit&)> before;
  int units = 0;
};

class AutoArchiverTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_auto_archiver_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "a");
    fs::create_directories(root_ / "b");
    ASSERT_EQ(store_.Open((root_ / "a").string()),
              TabArchiveStore::OpenResult::kOk);
    port_.store = &store_;
    AddWindow(kWindow, kProfile, kSpace, kShell);
    W().presented = true;
    W().in_front = true;
    // An active tab, which stays.
    AddTab(1, "https://active.test/", "Active", /*idle=*/false);
    W().tabs.back().active = true;
  }
  void TearDown() override {
    if (scanner_) {
      scanner_->Stop();
    }
    if (archiver_) {
      archiver_->Stop();
    }
    scanner_.reset();
    archiver_.reset();
    store_.Close();
    other_.Close();
    fs::remove_all(root_);
  }

  AutoArchiveWindow& W(int64_t id = kWindow) { return port_.windows[id]; }
  void AddWindow(int64_t id,
                 const std::string& profile,
                 const std::string& space,
                 int64_t shell) {
    AutoArchiveWindow window;
    window.window = id;
    window.profile_id = profile;
    window.space_id = space;
    window.space_name = kSpaceName;
    window.stored_space = true;
    port_.windows[id] = window;
    port_.shells[id] = shell;
  }
  // A tab of `window`; an idle one was last used 13 hours ago (Chromium's
  // elapsed time and the stored use agree).
  void AddTab(int32_t id,
              const std::string& url,
              const std::string& title,
              bool idle = true,
              int64_t window = kWindow) {
    AutoArchiveTab tab;
    tab.id = id;
    tab.url = url;
    tab.title = title;
    W(window).tabs.push_back(tab);
    port_.states[id].active_at = port_.mono - (idle ? kIdle : 0);
    if (idle) {
      ASSERT_TRUE(store_.UpsertActivity(
          {{TabArchiveActivityKey(W(window).profile_id, W(window).space_id,
                                  url),
            {W(window).profile_id, port_.wall - kIdle}}}));
    }
  }
  void Split(std::vector<int32_t> panes,
             std::vector<double> fractions,
             bool horizontal = false,
             const std::string& id = "split-1") {
    AutoArchiveSplit split;
    split.id = id;
    split.horizontal = horizontal;
    split.tabs = std::move(panes);
    split.fractions = std::move(fractions);
    W().splits.push_back(std::move(split));
  }
  // The tab leaves its Browser (closed): the window changes.
  void Leave(int32_t id, int64_t window = kWindow) {
    std::vector<AutoArchiveTab>& tabs = W(window).tabs;
    for (auto it = tabs.begin(); it != tabs.end(); ++it) {
      if (it->id == id) {
        tabs.erase(it);
        break;
      }
    }
    for (AutoArchiveSplit& split : W(window).splits) {
      std::erase(split.tabs, id);
    }
    std::erase_if(W(window).splits, [](const AutoArchiveSplit& split) {
      return split.tabs.size() < 2;
    });
    archiver_->OnWindowChanged(window);
  }
  // Every closed tab leaves at once, when the close is asked.
  void CloseAtOnce() {
    port_.on_close = [this](int64_t window, int32_t tab) {
      Leave(tab, window);
    };
  }
  // "Archive tabs after" 12 hours since 13 hours, the module and the
  // archiver started.
  void Start(const std::string& profile = kProfile) {
    ASSERT_TRUE(
        store_.SetPreference(profile, kTwelveHours, port_.wall - kIdle));
    archiver_ = std::make_unique<AutoArchiver>(port_);
    scanner_ = std::make_unique<AutoArchive>(port_, sink_);
    archiver_->SetScanner(scanner_.get());
    sink_.archiver = archiver_.get();
    scanner_->OnStoreChanged();
  }
  void Scan() { scanner_->ScanForTest(); }
  std::vector<int32_t> Closed() const {
    std::vector<int32_t> out;
    out.reserve(port_.closes.size());
    for (const AutoArchiveFakePort::Close& close : port_.closes) {
      out.push_back(close.tab);
    }
    return out;
  }
  std::vector<TabArchiveRecord> Records(bool pending,
                                        TabArchiveStore* store = nullptr) {
    return (store ? store : &store_)->List("", pending);
  }
  std::vector<std::string> NoticeTexts() const {
    std::vector<std::string> out;
    out.reserve(port_.notices.size());
    for (const AutoArchiveFakePort::Notice& notice : port_.notices) {
      out.push_back(notice.text);
    }
    return out;
  }

  fs::path root_;
  TabArchiveStore store_;
  TabArchiveStore other_;
  AutoArchiveFakePort port_;
  RelaySink sink_;
  std::unique_ptr<AutoArchiver> archiver_;
  std::unique_ptr<AutoArchive> scanner_;
};

using Tabs = std::vector<int32_t>;
using Texts = std::vector<std::string>;

// --- Steps 2, 3, 5, 6: draft, close, finalize ---

TEST_F(AutoArchiverTest, ADueTabIsSavedPendingThenClosedThenFinalized) {
  AddTab(2, "https://a.test/page", "Page A");
  Start();
  Scan();
  // The draft first (TAC:224), then the close (TAC:241).
  ASSERT_EQ(Closed(), Tabs({2}));
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(Records(false).empty());
  EXPECT_TRUE(archiver_->InFlight(2));
  // The tab leaves the Browser: the record is finalized (TAC:246).
  Leave(2);
  ASSERT_EQ(Records(false).size(), 1U);
  EXPECT_FALSE(Records(false)[0].pending);
  EXPECT_FALSE(archiver_->InFlight(2));
}

// Mac closingArchiveIds (TAC:216, :220): the draft's id is closing from the
// draft until the close settled, and its end is told (Mac posts
// tabArchiveChanged then, TAC:221).
TEST_F(AutoArchiverTest, TheDraftIsClosingUntilItsCloseSettles) {
  AddTab(2, "https://a.test/page", "Page A");
  Start();
  EXPECT_TRUE(archiver_->ClosingRecordIds().empty());
  Scan();
  EXPECT_EQ(archiver_->ClosingRecordIds(), (std::set<std::string>{"record-1"}));
  EXPECT_EQ(port_.closing_changes, 0);
  Leave(2);
  EXPECT_TRUE(archiver_->ClosingRecordIds().empty());
  EXPECT_EQ(port_.closing_changes, 1);
}

// A close that ends with nothing written (the quit) is told too: its draft
// stays pending and is no longer hidden.
TEST_F(AutoArchiverTest, ACloseEndingWithoutAWriteIsTold) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  port_.quitting = true;
  archiver_->OnWindowClosed(kWindow);
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(archiver_->ClosingRecordIds().empty());
  EXPECT_EQ(port_.closing_changes, 1);
}

TEST_F(AutoArchiverTest, TheRecordHoldsTheTabsTitleSpaceAndLastUse) {
  AddTab(2, "https://a.test/page", "Page A");
  Start();
  Scan();
  ASSERT_EQ(Records(true).size(), 1U);
  const TabArchiveRecord record = Records(true)[0];
  // TAC:207-213.
  EXPECT_EQ(record.id, "record-1");
  EXPECT_EQ(record.archived_at_ms, port_.wall);
  EXPECT_EQ(record.last_active_at_ms, port_.wall - kIdle);
  EXPECT_EQ(record.source_profile_id, kProfile);
  EXPECT_EQ(record.source_space_id, kSpace);
  EXPECT_EQ(record.source_space_name, kSpaceName);
  EXPECT_FALSE(record.from_kiosk);
  EXPECT_EQ(record.reason, "autoArchived");
  ASSERT_EQ(record.members.size(), 1U);
  EXPECT_EQ(record.members[0].url, "https://a.test/page");
  EXPECT_EQ(record.members[0].title, "Page A");
  EXPECT_EQ(record.split_layout, "");
  EXPECT_FALSE(record.split_ratio.has_value());
  EXPECT_TRUE(record.split_fractions.empty());
}

TEST_F(AutoArchiverTest, ASplitOfTwoKeepsItsLayoutAndRatioInSlotOrder) {
  AddTab(3, "https://b.test/", "B");
  AddTab(2, "https://a.test/", "A");
  Split({2, 3}, {0.3, 0.7}, /*horizontal=*/true);
  Start();
  Scan();
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  ASSERT_EQ(Records(true).size(), 1U);
  const TabArchiveRecord record = Records(true)[0];
  ASSERT_EQ(record.members.size(), 2U);
  EXPECT_EQ(record.members[0].title, "A");
  EXPECT_EQ(record.members[1].title, "B");
  EXPECT_EQ(record.split_layout, "horizontal");
  ASSERT_TRUE(record.split_ratio.has_value());
  EXPECT_DOUBLE_EQ(record.split_ratio.value_or(0), 0.3);
  // Fractions only for three or four panes (TAC:213).
  EXPECT_TRUE(record.split_fractions.empty());
  // Finalized only when both left.
  Leave(2);
  EXPECT_TRUE(Records(false).empty());
  Leave(3);
  EXPECT_EQ(Records(false).size(), 1U);
}

TEST_F(AutoArchiverTest, ASplitOfThreeKeepsItsFractionsAndNoRatio) {
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  AddTab(4, "https://c.test/", "C");
  Split({2, 3, 4}, {0.2, 0.3, 0.5});
  Start();
  Scan();
  ASSERT_EQ(Records(true).size(), 1U);
  const TabArchiveRecord record = Records(true)[0];
  EXPECT_EQ(record.split_layout, "vertical");
  EXPECT_FALSE(record.split_ratio.has_value());
  EXPECT_EQ(record.split_fractions, (std::vector<double>{0.2, 0.3, 0.5}));
}

// --- Step 1: the last-moment skip, before anything is written ---

TEST_F(AutoArchiverTest, AUnitWhoseSplitHasMorePanesNowIsSkipped) {
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  Start();
  // Judged as a single tab, then it became a pane of a split (TAC:199).
  sink_.before = [this](const AutoArchiveDueUnit&) {
    Split({2, 3}, {0.5, 0.5});
  };
  Scan();
  EXPECT_TRUE(Closed().empty());
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverTest, AUnitAlreadyInFlightIsNotWrittenOrClosedAgain) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Scan();
  EXPECT_EQ(sink_.units, 2);
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_EQ(Records(true).size(), 1U);
}

TEST_F(AutoArchiverTest, ADraftThatCannotBeWrittenClosesNothing) {
  AddTab(2, "https://a.test/", "A");
  Start();
  // The store refuses the write (a closed store answers false).
  sink_.before = [this](const AutoArchiveDueUnit&) {
    ASSERT_EQ(other_.Open((root_ / "b").string()),
              TabArchiveStore::OpenResult::kOk);
    other_.Close();
    port_.store = &other_;
  };
  Scan();
  EXPECT_TRUE(Closed().empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

// --- Step 4: the re-check after the draft ---

class AutoArchiverRecheckTest : public AutoArchiverTest {
 protected:
  // Archives tab 2 (in a split with 3 when `split`) after `change` ran
  // between the scan and the sink; true when it was closed.
  bool ArchivedAfter(const std::function<void()>& change, bool split = false) {
    AddTab(2, "https://a.test/", "A");
    if (split) {
      AddTab(3, "https://b.test/", "B");
      Split({2, 3}, {0.5, 0.5});
    }
    Start();
    sink_.before = [&change](const AutoArchiveDueUnit&) { change(); };
    Scan();
    // The draft never stays (TAC:232).
    EXPECT_TRUE(Records(true).empty());
    return !Closed().empty();
  }
  AutoArchiveTab& Tab2() { return W().tabs[1]; }
};

TEST_F(AutoArchiverRecheckTest, NothingChangedArchives) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  EXPECT_EQ(Closed(), Tabs({2}));
}

TEST_F(AutoArchiverRecheckTest, AMemberThatBecameActiveStays) {
  EXPECT_FALSE(ArchivedAfter([this] { Tab2().active = true; }));
}

TEST_F(AutoArchiverRecheckTest, AMemberThatNavigatedStays) {
  EXPECT_FALSE(ArchivedAfter([this] { Tab2().url = "https://a.test/next"; }));
}

TEST_F(AutoArchiverRecheckTest, AMemberThatPlaysSoundStays) {
  EXPECT_FALSE(ArchivedAfter([this] { port_.states[2].audible = true; }));
}

TEST_F(AutoArchiverRecheckTest, AMemberAnAgentDrivesStays) {
  EXPECT_FALSE(ArchivedAfter([this] { port_.driven.insert(2); }));
}

TEST_F(AutoArchiverRecheckTest, AMemberThatWasBoundStays) {
  EXPECT_FALSE(ArchivedAfter([this] { Tab2().bound = true; }));
}

TEST_F(AutoArchiverRecheckTest, ASplitWhoseDividerMovesAfterTheDraftStays) {
  // The divider moves while the draft is written: the split is not the
  // record's any more (TAC:228; SplitGroup compares its fractions).
  EXPECT_FALSE(ArchivedAfter(
      [this] {
        port_.on_state_read = [this](int64_t) {
          W().splits[0].fractions = {0.4, 0.6};
        };
      },
      /*split=*/true));
}

TEST_F(AutoArchiverRecheckTest, AUseNotedMeanwhileKeepsTheUnit) {
  // The user switched to tab 2 and back: a use is noted now (TAC:117-130).
  EXPECT_FALSE(ArchivedAfter([this] {
    scanner_->OnActiveTab(kWindow, 2);
    scanner_->OnActiveTab(kWindow, 1);
  }));
}

TEST_F(AutoArchiverRecheckTest, TheSettingIsReadAgain) {
  // Set to a week meanwhile: not due any more (TAC:225).
  EXPECT_FALSE(ArchivedAfter(
      [this] { ASSERT_TRUE(store_.SetPreference(kProfile, 10080, 0)); }));
}

// --- Step 7 and T4 ---

TEST_F(AutoArchiverTest, MembersThatLeaveBeforeT4AreFinalizedOnce) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Leave(2);
  ASSERT_EQ(Records(false).size(), 1U);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs + kSecond);
  ASSERT_EQ(Records(false).size(), 1U);
  EXPECT_EQ(NoticeTexts(), Texts({"1 tab auto archived."}));
}

TEST_F(AutoArchiverTest, T4WithEveryMemberStillThereDeletesTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  ASSERT_EQ(Records(true).size(), 1U);
  // The page refused (beforeunload): the tab stays.
  port_.RunFor(AutoArchiver::kCloseTimeoutMs - 1);
  EXPECT_EQ(Records(true).size(), 1U);
  port_.RunFor(1);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
  EXPECT_TRUE(port_.notices.empty());
  // A later scan hands it over again and archives it then.
  Scan();
  EXPECT_EQ(Closed(), Tabs({2, 2}));
  Leave(2);
  EXPECT_EQ(Records(false).size(), 1U);
}

TEST_F(AutoArchiverTest, ACloseThatCannotStartDropsTheDraftAtOnce) {
  AddTab(2, "https://a.test/", "A");
  port_.close_ok = false;
  Start();
  Scan();
  // No T4 wait for a close that was never started.
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

// --- T4 waits on while a member shows the leave dialog (Mac waitUntil
// paused, TAC:242-245, :577-587; Linux: another 15 s each time T4 runs out
// with a member asking) ---

// The page of `tab` asks "Leave site?" (or shows `dialog`).
void Ask(AutoArchiveFakePort& port,
         int32_t tab,
         int32_t dialog = phi_framework::kTabDialogBeforeUnload,
         int64_t window = kWindow) {
  port.dialogs[{window, tab}] = dialog;
}
// The user answers the dialog of `tab`.
void Answer(AutoArchiveFakePort& port, int32_t tab, int64_t window = kWindow) {
  port.dialogs.erase({window, tab});
}

TEST_F(AutoArchiverTest, ALeaveDialogOf40sThenLeaveFinalizesOnce) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  ASSERT_EQ(Records(true).size(), 1U);
  const std::string draft = Records(true)[0].id;
  // T4 runs out twice with the dialog up: the same draft stays, nothing is
  // shown.
  port_.RunFor(int64_t{2} * AutoArchiver::kCloseTimeoutMs);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_EQ(Records(true)[0].id, draft);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(archiver_->InFlight(2));
  port_.RunFor(10 * kSecond);
  // "Leave" at 40 s, in the third wait.
  Answer(port_, 2);
  Leave(2);
  ASSERT_EQ(Records(false).size(), 1U);
  EXPECT_EQ(Records(false)[0].id, draft);
  EXPECT_FALSE(Records(false)[0].pending);
  EXPECT_FALSE(archiver_->InFlight(2));
  EXPECT_EQ(NoticeTexts(), Texts({"1 tab auto archived."}));
  // The wait that was running ends with nothing more.
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(Records(false).size(), 1U);
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_EQ(port_.notices.size(), 1U);
}

TEST_F(AutoArchiverTest, ALeaveDialogOf40sThenStayDeletesTheDraftAt45s) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(40 * kSecond);
  ASSERT_EQ(Records(true).size(), 1U);
  // "Stay" at 40 s: the tab stays with no dialog.
  Answer(port_, 2);
  port_.RunFor(5 * kSecond - 1);
  EXPECT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(archiver_->InFlight(2));
  // The third T4 runs out at 45 s: as a refused close (TAC:250-254).
  port_.RunFor(1);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
  EXPECT_TRUE(port_.notices.empty());
  // The tab is not closed again by this archive.
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(Closed(), Tabs({2}));
}

TEST_F(AutoArchiverTest, APageSlowerThanT4WithNoDialogGetsNoExtraWait) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
  // The framework was asked about the member (and answered none).
  EXPECT_GT(port_.dialog_reads, 0);
}

TEST_F(AutoArchiverTest, AJavaScriptDialogOfAMemberGetsNoExtraWait) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2, phi_framework::kTabDialogJavaScript);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

TEST_F(AutoArchiverTest, ALeaveDialogOfAnotherTabGetsNoExtraWait) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  // The active tab of the window asks, and tab 2's id in another Browser.
  Ask(port_, 1);
  Ask(port_, 2, phi_framework::kTabDialogBeforeUnload, /*window=*/kWindow + 1);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

TEST_F(AutoArchiverTest, ATimerThatCannotBePostedAgainEndsAsARefusedClose) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.post_ok = false;
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

TEST_F(AutoArchiverTest, TwoArchivesOfOneScanEachKeepTheirOwnWait) {
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  Start();
  Scan();
  ASSERT_EQ(Records(true).size(), 2U);
  Ask(port_, 2);
  // Tab 3 refused with no dialog: its T4 is not moved by tab 2's.
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_EQ(Records(true)[0].members[0].url, "https://a.test/");
  EXPECT_FALSE(archiver_->InFlight(3));
  EXPECT_TRUE(archiver_->InFlight(2));
  // Tab 2 leaves later: the notice counts it alone, once.
  Answer(port_, 2);
  Leave(2);
  EXPECT_EQ(Records(false).size(), 1U);
  EXPECT_EQ(NoticeTexts(), Texts({"1 tab auto archived."}));
}

TEST_F(AutoArchiverTest, AScanWhileTheDialogStandsDoesNotTakeTheTabAgain) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  // Past the periodic scan's 5 minutes (TAC:102-109).
  port_.RunFor(6 * kMinute);
  Scan();
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_EQ(Records(true).size(), 1U);
  Answer(port_, 2);
  Leave(2);
  EXPECT_EQ(Records(false).size(), 1U);
}

TEST_F(AutoArchiverTest, ACloseListTabThatAsksIsWaitedForToo) {
  AddTab(2, "chrome://newtab/", "New Tab");
  AddTab(3, "https://b.test/", "B");
  Split({2, 3}, {0.5, 0.5});
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(int64_t{2} * AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(archiver_->InFlight(2));
  // It leaves: the other pane is judged alone at once, as without a dialog.
  Answer(port_, 2);
  Leave(2);
  port_.RunFor(0);
  EXPECT_EQ(Closed(), Tabs({2, 3}));
}

// What ends an archive early ends it during a repeated wait too.

TEST_F(AutoArchiverTest, TheBrowserClosingDuringARepeatedWaitDeletesTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(20 * kSecond);
  archiver_->OnWindowClosed(kWindow);
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
  // The wait that was running asks nothing more of the framework.
  const int reads = port_.dialog_reads;
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(port_.dialog_reads, reads);
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, QuittingDuringARepeatedWaitKeepsTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(20 * kSecond);
  port_.quitting = true;
  const int reads = port_.dialog_reads;
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(port_.dialog_reads, reads);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_FALSE(archiver_->InFlight(2));
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, StopDuringARepeatedWaitEndsItKeepingTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(20 * kSecond);
  archiver_->Stop();
  const int reads = port_.dialog_reads;
  port_.RunFor(int64_t{2} * AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(port_.dialog_reads, reads);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_FALSE(archiver_->InFlight(2));
}

TEST_F(AutoArchiverTest, AnAccountChangeDuringARepeatedWaitWritesNothing) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  Ask(port_, 2);
  port_.RunFor(20 * kSecond);
  ASSERT_EQ(other_.Open((root_ / "b").string()),
            TabArchiveStore::OpenResult::kOk);
  port_.store = &other_;
  scanner_->OnStoreChanged();
  archiver_->OnStoreChanged();
  EXPECT_FALSE(archiver_->InFlight(2));
  const int reads = port_.dialog_reads;
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(port_.dialog_reads, reads);
  Answer(port_, 2);
  Leave(2);
  // The draft stays pending in the old account's file; nothing in the new.
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(Records(true, &other_).empty());
  EXPECT_TRUE(port_.notices.empty());
}

// --- What ends a flight without its tabs leaving ---

TEST_F(AutoArchiverTest, AnAccountChangeInFlightWritesNothingNew) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  ASSERT_EQ(other_.Open((root_ / "b").string()),
            TabArchiveStore::OpenResult::kOk);
  port_.store = &other_;
  scanner_->OnStoreChanged();
  archiver_->OnStoreChanged();
  // The close was asked before the change: the tab still goes.
  EXPECT_EQ(Closed(), Tabs({2}));
  Leave(2);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  // The draft stays pending in the old account's file; nothing in the new.
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(Records(true, &other_).empty());
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, AfterStopNothingFiresAndTheDraftStaysPending) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  archiver_->Stop();
  Leave(2);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, WhileQuittingTheBrowsersClosingKeepsTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  port_.quitting = true;
  archiver_->OnWindowClosed(kWindow);
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_TRUE(Records(true)[0].pending);
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, TheBrowserClosingDeletesTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  archiver_->OnWindowClosed(kWindow);
  // Its tabs vanish with it: that is not "the members left".
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, TheBrowserGoneFromTheSnapshotDeletesTheDraft) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  // No closing call yet: the Browser is no longer there to read.
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  EXPECT_TRUE(Records(true).empty());
  EXPECT_FALSE(archiver_->InFlight(2));
}

// --- The close list (TAC:357-361, :396-413) ---

TEST_F(AutoArchiverTest, ACloseListTabIsClosedWithNoRecordAndNoRescan) {
  AddTab(2, "about:blank", "");
  Start();
  const int posted = port_.posted;
  Scan();
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_TRUE(archiver_->InFlight(2));
  Leave(2);
  EXPECT_FALSE(archiver_->InFlight(2));
  EXPECT_TRUE(Records(true).empty());
  EXPECT_TRUE(port_.notices.empty());
  // T4 only; no rescan for a whole unit.
  EXPECT_EQ(port_.posted, posted + 1);
}

TEST_F(AutoArchiverTest, APartlyCloseListSplitClosesThoseThenRescansAtOnce) {
  AddTab(2, "chrome://newtab/", "New Tab");
  AddTab(3, "https://b.test/", "B");
  Split({2, 3}, {0.5, 0.5});
  Start();
  Scan();
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_TRUE(Records(true).empty());
  // The pane leaves; the split's other pane is judged alone at once
  // (TAC:408, scheduleCheck(after: 0)).
  Leave(2);
  port_.RunFor(0);
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  ASSERT_EQ(Records(true).size(), 1U);
  EXPECT_EQ(Records(true)[0].members[0].url, "https://b.test/");
}

TEST_F(AutoArchiverTest, ACloseListCloseThatDoesNotSettleDoesNotRescan) {
  AddTab(2, "chrome://newtab/", "New Tab");
  AddTab(3, "https://b.test/", "B");
  Split({2, 3}, {0.5, 0.5});
  Start();
  Scan();
  port_.RunFor(AutoArchiver::kCloseTimeoutMs + kSecond);
  EXPECT_EQ(Closed(), Tabs({2}));
  EXPECT_FALSE(archiver_->InFlight(2));
}

// --- The notice (TAC:372-390, OTC:316-329) ---

TEST_F(AutoArchiverTest, OneNoticeCountsATabAndASplitOfTwo) {
  CloseAtOnce();
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  AddTab(4, "https://c.test/", "C");
  Split({3, 4}, {0.5, 0.5});
  Start();
  Scan();
  ASSERT_EQ(port_.notices.size(), 1U);
  EXPECT_EQ(port_.notices[0].text, "3 tabs auto archived.");
  EXPECT_EQ(port_.notices[0].timeout_ms, 3000);
  EXPECT_EQ(port_.notices[0].shell, kShell);
  EXPECT_EQ(Records(false).size(), 2U);
}

TEST_F(AutoArchiverTest, TheNoticeWaitsForEveryUnitOfTheProfile) {
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  Start();
  Scan();
  Leave(2);
  EXPECT_TRUE(port_.notices.empty());
  Leave(3);
  EXPECT_EQ(NoticeTexts(), Texts({"2 tabs auto archived."}));
}

TEST_F(AutoArchiverTest, ARefusedUnitIsNotCountedAndNoneShowsForZero) {
  AddTab(2, "https://a.test/", "A");
  AddTab(3, "https://b.test/", "B");
  Start();
  Scan();
  Leave(2);
  // Tab 3's page refused: after T4 the notice counts tab 2 only.
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_EQ(NoticeTexts(), Texts({"1 tab auto archived."}));
}

TEST_F(AutoArchiverTest, NoNoticeWhenNothingWasArchived) {
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  port_.RunFor(AutoArchiver::kCloseTimeoutMs);
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverTest, ARefusalInOneProfileDoesNotHoldBackAnother) {
  AddWindow(21, "Profile 2", "space-2", 502);
  AddTab(2, "https://a.test/", "A");
  AddTab(22, "https://b.test/", "B", /*idle=*/true, 21);
  ASSERT_TRUE(
      store_.SetPreference("Profile 2", kTwelveHours, port_.wall - kIdle));
  Start();
  Scan();
  // Profile 2's tab leaves; profile Default's page refuses.
  Leave(22, 21);
  ASSERT_EQ(port_.notices.size(), 1U);
  EXPECT_EQ(port_.notices[0].shell, 502);
  // The next scan is not blocked: a new idle tab is archived meanwhile.
  AddTab(5, "https://e.test/", "E");
  Scan();
  EXPECT_EQ(Closed(), Tabs({2, 22, 5}));
}

TEST_F(AutoArchiverTest, TheNoticeGoesToTheActiveWindowOfTheProfile) {
  CloseAtOnce();
  W().in_front = false;
  W().presented = false;
  // Another Browser of the profile, in front; one of another profile; an
  // Incognito one.
  AddWindow(31, kProfile, "space-3", 503);
  W(31).presented = true;
  AddWindow(41, "Profile 2", "space-4", 504);
  W(41).in_front = true;
  W(41).presented = true;
  AddWindow(51, kProfile, "", 505);
  W(51).stored_space = false;
  W(51).in_front = true;
  W(51).presented = true;
  AddTab(2, "https://a.test/", "A");
  Start();
  // A presented one when none of the profile's is in front.
  Scan();
  ASSERT_EQ(port_.notices.size(), 1U);
  EXPECT_EQ(port_.notices[0].shell, 503);
  // The one in front, before a presented one.
  AddWindow(61, kProfile, "space-6", 506);
  W(61).presented = true;
  W(61).in_front = true;
  AddTab(3, "https://b.test/", "B");
  Scan();
  ASSERT_EQ(port_.notices.size(), 2U);
  EXPECT_EQ(port_.notices[1].shell, 506);
}

TEST_F(AutoArchiverTest, TheNoticeFallsBackToTheUnitsWindow) {
  CloseAtOnce();
  W().in_front = false;
  W().presented = false;
  AddWindow(31, kProfile, "space-3", 503);
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  ASSERT_EQ(port_.notices.size(), 1U);
  EXPECT_EQ(port_.notices[0].shell, kShell);
}

TEST_F(AutoArchiverTest, ANewNoticeReplacesTheArchiversLastInThatWindow) {
  CloseAtOnce();
  AddTab(2, "https://a.test/", "A");
  Start();
  Scan();
  AddTab(3, "https://b.test/", "B");
  Scan();
  ASSERT_EQ(port_.notices.size(), 2U);
  ASSERT_EQ(port_.closed_notices.size(), 1U);
  EXPECT_EQ(port_.closed_notices[0].first, kShell);
  EXPECT_EQ(port_.closed_notices[0].second, port_.notices[0].id);
}

// --- The notice's "View Archive" button (OverlayToastCenter.swift:316-329):
// a press opens chrome://history/archived in that window, when it still
// shows the same profile ---

class AutoArchiverViewArchiveTest : public AutoArchiverTest {
 protected:
  // One tab is archived: the notice is up.
  void ArchiveOne() {
    CloseAtOnce();
    AddTab(2, "https://a.test/", "A");
    Start();
    Scan();
    ASSERT_EQ(port_.notices.size(), 1U);
  }
  void Answer(OverlayResult::Kind kind, const std::string& id) {
    OverlayResult result;
    result.kind = kind;
    result.id = id;
    port_.notices.back().callback(result);
  }
  void Press() { Answer(OverlayResult::Kind::kButton, "action"); }
  using Opened = std::vector<std::pair<int64_t, std::string>>;
};

TEST_F(AutoArchiverViewArchiveTest, TheNoticeHasTheButtonAndOpensTheArchive) {
  ArchiveOne();
  EXPECT_EQ(port_.notices[0].action, "View Archive");
  EXPECT_EQ(port_.opened_tabs, Opened{});
  Press();
  EXPECT_EQ(port_.opened_tabs,
            (Opened{{kWindow, "chrome://history/archived"}}));
}

TEST_F(AutoArchiverViewArchiveTest, ANoticeThatEndsByItselfOpensNothing) {
  ArchiveOne();
  Answer(OverlayResult::Kind::kDismissed, "");
  EXPECT_EQ(port_.opened_tabs, Opened{});
}

// The Phi window shows another Space of the same profile by the press.
TEST_F(AutoArchiverViewArchiveTest, TheTabGoesToWhatThePhiWindowShows) {
  ArchiveOne();
  W().presented = false;
  AddWindow(31, kProfile, "space-3", kShell);
  W(31).presented = true;
  // Another Phi window of the profile is not "that window".
  AddWindow(41, kProfile, "space-4", 504);
  W(41).presented = true;
  Press();
  EXPECT_EQ(port_.opened_tabs, (Opened{{31, "chrome://history/archived"}}));
}

TEST_F(AutoArchiverViewArchiveTest,
       AWindowThatShowsAnotherProfileOpensNothing) {
  ArchiveOne();
  W().profile_id = "Profile 2";
  Press();
  EXPECT_EQ(port_.opened_tabs, Opened{});
}

// An Incognito or agent Space reports no stored Space.
TEST_F(AutoArchiverViewArchiveTest, AWindowThatShowsNoStoredSpaceOpensNothing) {
  ArchiveOne();
  W().stored_space = false;
  Press();
  EXPECT_EQ(port_.opened_tabs, Opened{});
}

TEST_F(AutoArchiverViewArchiveTest, AWindowThatIsGoneOpensNothing) {
  ArchiveOne();
  port_.windows.erase(kWindow);
  Press();
  EXPECT_EQ(port_.opened_tabs, Opened{});
}

TEST_F(AutoArchiverViewArchiveTest, APressAfterTheArchiverStoppedOpensNothing) {
  ArchiveOne();
  archiver_->Stop();
  Press();
  EXPECT_EQ(port_.opened_tabs, Opened{});
}

// --- Step 7: the repair of a split that was only partly closed
// (TAC:255-274, create :470-479, formSplit :481-506) ---

// Partly closed splits: the archive's close took the panes in `gone`, the
// others refused (a page asked before leaving). New tabs get ids from 101.
class AutoArchiverRepairTest : public AutoArchiverTest {
 protected:
  // A split of `count` panes (tabs 2, 3, ...) with `fractions`, archived;
  // the panes in `gone` leave, the rest stay.
  void ArchiveSplit(int count,
                    std::vector<double> fractions,
                    const Tabs& gone,
                    bool horizontal = false) {
    Tabs panes;
    for (int i = 0; i < count; ++i) {
      const int32_t id = 2 + i;
      AddTab(id, Url(id), "T" + std::to_string(id));
      panes.push_back(id);
    }
    Split(panes, std::move(fractions), horizontal);
    Start();
    Scan();
    ASSERT_EQ(Records(true).size(), 1U);
    for (int32_t id : gone) {
      Leave(id);
    }
  }
  static std::string Url(int32_t id) {
    return "https://t" + std::to_string(id) + ".test/";
  }
  // T4 runs out.
  void RunOutT4() { port_.RunFor(AutoArchiver::kCloseTimeoutMs); }
  // The panes of the split that holds `tab` ({} for none).
  Tabs SplitWith(int32_t tab) {
    const int index = port_.SplitIndexOf(kWindow, tab);
    return index < 0 ? Tabs() : W().splits[static_cast<size_t>(index)].tabs;
  }
  std::vector<double> FractionsWith(int32_t tab) {
    const int index = port_.SplitIndexOf(kWindow, tab);
    return index < 0 ? std::vector<double>()
                     : W().splits[static_cast<size_t>(index)].fractions;
  }
  std::vector<std::string> OpenedUrls() const {
    std::vector<std::string> out;
    out.reserve(port_.opens.size());
    for (const AutoArchiveFakePort::Open& open : port_.opens) {
      out.push_back(open.url);
    }
    return out;
  }
  // The repair's tabs appear late (the framework is slow), then the window
  // changes.
  void Appear() {
    port_.hold_open = false;
    port_.hold_split = false;
    port_.Release();
    archiver_->OnWindowChanged(kWindow);
  }
  // The draft is kept, pending, and nothing else is in the store.
  void ExpectDraftKept() {
    ASSERT_EQ(Records(true).size(), 1U);
    EXPECT_TRUE(Records(true)[0].pending);
  }
};

TEST_F(AutoArchiverRepairTest, APairWithItsFirstPaneGoneIsWholeAgain) {
  ArchiveSplit(2, {0.3, 0.7}, {2}, /*horizontal=*/true);
  RunOutT4();
  // The pane comes back in slot 0, after the tab before the survivor, as a
  // background tab (TAC:475, focusAfterCreate false).
  ASSERT_EQ(OpenedUrls(), Texts({Url(2)}));
  EXPECT_EQ(port_.opens[0].after_tab, 1);
  // A split of the record's layout again, its ratio back (TAC:500-505;
  // TabArchiveRecord.swift:37-41 paneFractions for a pair).
  EXPECT_EQ(SplitWith(3), Tabs({101, 3}));
  EXPECT_TRUE(W().splits[0].horizontal);
  EXPECT_EQ(FractionsWith(3), (std::vector<double>{0.3, 0.7}));
  // Nothing was archived: the draft goes, no notice (TAC:273, :275).
  EXPECT_TRUE(Records(true).empty());
  EXPECT_TRUE(port_.notices.empty());
  EXPECT_FALSE(archiver_->InFlight(3));
  EXPECT_FALSE(archiver_->InFlight(101));
  // The user's active tab is active again (the framework's pairing
  // activated a pane; Mac's TabsProxy::CreateSplit restores it).
  EXPECT_TRUE(W().tabs[0].active);
  EXPECT_EQ(W().tabs[0].id, 1);
}

TEST_F(AutoArchiverRepairTest, APairWithItsSecondPaneGoneIsWholeAgain) {
  ArchiveSplit(2, {0.6, 0.4}, {3});
  RunOutT4();
  ASSERT_EQ(OpenedUrls(), Texts({Url(3)}));
  EXPECT_EQ(port_.opens[0].after_tab, 2);
  EXPECT_EQ(SplitWith(2), Tabs({2, 101}));
  EXPECT_FALSE(W().splits[0].horizontal);
  EXPECT_EQ(FractionsWith(2), (std::vector<double>{0.6, 0.4}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, AFailedRepairClosesWhatItReopenedKeepsDraft) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.split_ok = false;
  RunOutT4();
  // TAC:268-271: the reopened tab is closed, the draft of the closed pane
  // stays.
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
  ExpectDraftKept();
  EXPECT_FALSE(archiver_->InFlight(3));
  EXPECT_FALSE(archiver_->InFlight(101));
  EXPECT_TRUE(port_.notices.empty());
}

TEST_F(AutoArchiverRepairTest, AThreePaneSplitWithOnePaneGoneGrowsBack) {
  ArchiveSplit(3, {0.2, 0.3, 0.5}, {3});
  RunOutT4();
  // The surviving split takes the pane back in its slot (TAC:487-498).
  ASSERT_EQ(OpenedUrls(), Texts({Url(3)}));
  EXPECT_TRUE(port_.creates.empty());
  ASSERT_EQ(port_.joins.size(), 1U);
  EXPECT_EQ(port_.joins[0].split, "split-1");
  EXPECT_EQ(port_.joins[0].slot, 1);
  EXPECT_EQ(SplitWith(2), Tabs({2, 101, 4}));
  EXPECT_EQ(FractionsWith(2), (std::vector<double>{0.2, 0.3, 0.5}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, AThreePaneSplitWithTwoPanesGoneIsFormedAgain) {
  ArchiveSplit(3, {0.2, 0.3, 0.5}, {2, 3});
  RunOutT4();
  // No split survives: a new one of the record's panes (TAC:500-503; the
  // framework makes a pair and grows it).
  EXPECT_EQ(OpenedUrls(), Texts({Url(2), Url(3)}));
  EXPECT_EQ(SplitWith(4), Tabs({101, 102, 4}));
  EXPECT_EQ(FractionsWith(4), (std::vector<double>{0.2, 0.3, 0.5}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, AFourPaneSplitWithOnePaneGoneGrowsBack) {
  ArchiveSplit(4, {0.1, 0.2, 0.3, 0.4}, {5});
  RunOutT4();
  ASSERT_EQ(port_.joins.size(), 1U);
  EXPECT_EQ(port_.joins[0].slot, 3);
  EXPECT_EQ(SplitWith(2), Tabs({2, 3, 4, 101}));
  EXPECT_EQ(FractionsWith(2), (std::vector<double>{0.1, 0.2, 0.3, 0.4}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, AFourPaneSplitWithTwoPanesGoneGrowsBack) {
  ArchiveSplit(4, {0.1, 0.2, 0.3, 0.4}, {2, 4});
  RunOutT4();
  EXPECT_EQ(OpenedUrls(), Texts({Url(2), Url(4)}));
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_EQ(SplitWith(3), Tabs({101, 3, 102, 5}));
  EXPECT_EQ(FractionsWith(3), (std::vector<double>{0.1, 0.2, 0.3, 0.4}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, ASurvivingSplitDissolvedMeanwhileIsFormedAnew) {
  ArchiveSplit(3, {0.2, 0.3, 0.5}, {3});
  // The user ends the pair that was left before T4 runs out.
  W().splits.clear();
  archiver_->OnWindowChanged(kWindow);
  RunOutT4();
  EXPECT_FALSE(port_.creates.empty());
  EXPECT_EQ(SplitWith(2), Tabs({2, 101, 4}));
  EXPECT_EQ(FractionsWith(2), (std::vector<double>{0.2, 0.3, 0.5}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, ASurvivorGoneMeanwhileFailsTheRepair) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  ASSERT_EQ(port_.opens.size(), 1U);
  // The surviving pane goes while the repair waits for its new tab.
  Leave(3);
  ExpectDraftKept();
  EXPECT_FALSE(archiver_->InFlight(101));
  // The tab nobody waits for any more is closed when it appears
  // (TAC:462-468).
  Appear();
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
  EXPECT_TRUE(port_.creates.empty());
  ExpectDraftKept();
}

TEST_F(AutoArchiverRepairTest, ALateTabWithinT5IsWaitedFor) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  port_.RunFor(AutoArchiver::kOpenTimeoutMs - 1);
  EXPECT_TRUE(port_.creates.empty());
  Appear();
  EXPECT_EQ(SplitWith(3), Tabs({101, 3}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, T5RunsOutAndATabThatAppearsLaterIsClosed) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  port_.RunFor(AutoArchiver::kOpenTimeoutMs - 1);
  ExpectDraftKept();
  EXPECT_TRUE(archiver_->InFlight(3));
  // T5 (TAC:476) runs out: the draft stays, nothing is formed.
  port_.RunFor(1);
  ExpectDraftKept();
  EXPECT_FALSE(archiver_->InFlight(3));
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  // The tab appears after T5 gave up: it is closed, not left behind
  // (TAC:462-468), and no split is formed.
  Appear();
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
  EXPECT_TRUE(port_.creates.empty());
  // Once only.
  archiver_->OnWindowChanged(kWindow);
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
}

TEST_F(AutoArchiverRepairTest, AnOpenThatIsRefusedFailsAtOnce) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.open_ok = false;
  RunOutT4();
  // No tab was made: nothing to wait for or to close; the draft stays.
  EXPECT_EQ(port_.opens.size(), 1U);
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_FALSE(archiver_->InFlight(3));
  ExpectDraftKept();
}

TEST_F(AutoArchiverRepairTest, T6RunsOutJoiningTheSurvivingSplit) {
  ArchiveSplit(3, {0.2, 0.3, 0.5}, {3});
  port_.hold_split = true;
  RunOutT4();
  ASSERT_EQ(port_.joins.size(), 1U);
  port_.RunFor(AutoArchiver::kSplitTimeoutMs - 1);
  ExpectDraftKept();
  EXPECT_EQ(Closed(), Tabs({2, 3, 4}));
  // T6 (TAC:497) runs out: the reopened tab is closed, the draft stays.
  port_.RunFor(1);
  EXPECT_EQ(Closed(), Tabs({2, 3, 4, 101}));
  ExpectDraftKept();
  EXPECT_TRUE(port_.fraction_calls.empty());
}

TEST_F(AutoArchiverRepairTest, T6RunsOutFormingANewSplit) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_split = true;
  RunOutT4();
  ASSERT_EQ(port_.creates.size(), 1U);
  port_.RunFor(AutoArchiver::kSplitTimeoutMs - 1);
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  // T6 (TAC:503) runs out.
  port_.RunFor(1);
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
  ExpectDraftKept();
  EXPECT_TRUE(port_.fraction_calls.empty());
}

TEST_F(AutoArchiverRepairTest, ASplitThatFormsWithinT6Succeeds) {
  ArchiveSplit(3, {0.2, 0.3, 0.5}, {3});
  port_.hold_split = true;
  RunOutT4();
  port_.RunFor(AutoArchiver::kSplitTimeoutMs - 1);
  Appear();
  EXPECT_EQ(SplitWith(2), Tabs({2, 101, 4}));
  EXPECT_TRUE(Records(true).empty());
  // The deadline that was not needed does nothing.
  port_.RunFor(AutoArchiver::kSplitTimeoutMs);
  EXPECT_EQ(Closed(), Tabs({2, 3, 4}));
}

TEST_F(AutoArchiverRepairTest, ARepairInFlightIsNotTakenAgainByAScan) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  // The surviving pane, now a tab of its own, is due: handed over, not
  // taken.
  Scan();
  EXPECT_EQ(sink_.units, 2);
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  ExpectDraftKept();
  Appear();
  EXPECT_EQ(SplitWith(3), Tabs({101, 3}));
  EXPECT_TRUE(Records(true).empty());
}

TEST_F(AutoArchiverRepairTest, AtStopNothingOfTheRepairRuns) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  ASSERT_EQ(port_.opens.size(), 1U);
  archiver_->Stop();
  Appear();
  port_.RunFor(AutoArchiver::kOpenTimeoutMs);
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  ExpectDraftKept();
}

TEST_F(AutoArchiverRepairTest, WhileQuittingNothingOfTheRepairRuns) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  ASSERT_EQ(port_.opens.size(), 1U);
  port_.quitting = true;
  Appear();
  EXPECT_TRUE(archiver_->InFlight(3));
  port_.RunFor(AutoArchiver::kOpenTimeoutMs);
  EXPECT_FALSE(archiver_->InFlight(3));
  // The quit takes the Browser and its tabs; the draft stays pending.
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  ExpectDraftKept();
}

TEST_F(AutoArchiverRepairTest, AnAccountChangeEndsTheRepairWritingNothing) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  ASSERT_EQ(other_.Open((root_ / "b").string()),
            TabArchiveStore::OpenResult::kOk);
  port_.store = &other_;
  scanner_->OnStoreChanged();
  archiver_->OnStoreChanged();
  // The tab it opened is closed once it is there; no split is formed.
  Appear();
  EXPECT_EQ(Closed(), Tabs({2, 3, 101}));
  EXPECT_TRUE(port_.creates.empty());
  // The draft stays in the old account's file; nothing in the new one.
  ExpectDraftKept();
  EXPECT_TRUE(Records(true, &other_).empty());
}

TEST_F(AutoArchiverRepairTest, TheBrowserClosingEndsTheRepairKeepingTheDraft) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  archiver_->OnWindowClosed(kWindow);
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  ASSERT_EQ(port_.opens.size(), 1U);
  port_.RunFor(AutoArchiver::kOpenTimeoutMs);
  // Some panes were closed by the archive: their draft stays (TAC:268-271).
  ExpectDraftKept();
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_EQ(Closed(), Tabs({2, 3}));
  EXPECT_FALSE(archiver_->InFlight(3));
}

TEST_F(AutoArchiverRepairTest, TheBrowserGoneFromTheSnapshotEndsTheRepair) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  port_.hold_open = true;
  RunOutT4();
  ASSERT_EQ(port_.opens.size(), 1U);
  // No closing call: the Browser is no longer there to read.
  port_.windows.erase(kWindow);
  archiver_->OnWindowChanged(kWindow);
  ExpectDraftKept();
  EXPECT_FALSE(archiver_->InFlight(3));
  EXPECT_TRUE(port_.creates.empty());
  EXPECT_EQ(Closed(), Tabs({2, 3}));
}

TEST_F(AutoArchiverRepairTest, TheNoticeWaitsForTheRepairAndCountsNoPane) {
  AddTab(6, "https://single.test/", "Single");
  AddTab(2, Url(2), "T2");
  AddTab(3, Url(3), "T3");
  Split({2, 3}, {0.5, 0.5});
  // Tab 6 and pane 2 close; pane 3 refuses.
  port_.on_close = [this](int64_t window, int32_t tab) {
    if (tab != 3) {
      Leave(tab, window);
    }
  };
  Start();
  Scan();
  EXPECT_TRUE(port_.notices.empty());
  RunOutT4();
  EXPECT_EQ(SplitWith(3), Tabs({101, 3}));
  // Only the single tab was archived (a repair returns 0, TAC:275).
  EXPECT_EQ(NoticeTexts(), Texts({"1 tab auto archived."}));
}

// A split, one pane closed, the other asking "Leave site?".

TEST_F(AutoArchiverRepairTest, ASplitWhosePaneAsksWaitsThenLeaveFinalizes) {
  ArchiveSplit(2, {0.5, 0.5}, {2});
  Ask(port_, 3);
  RunOutT4();
  RunOutT4();
  // No repair while the pane asks.
  EXPECT_TRUE(port_.opens.empty());
  ASSERT_EQ(Records(true).size(), 1U);
  Answer(port_, 3);
  Leave(3);
  ASSERT_EQ(Records(false).size(), 1U);
  EXPECT_FALSE(Records(false)[0].pending);
  EXPECT_EQ(Records(false)[0].members.size(), 2U);
  EXPECT_EQ(NoticeTexts(), Texts({"2 tabs auto archived."}));
  RunOutT4();
  EXPECT_TRUE(port_.opens.empty());
}

TEST_F(AutoArchiverRepairTest, ASplitWhosePaneAsksThenStaysIsRepairedAfter) {
  ArchiveSplit(2, {0.3, 0.7}, {2});
  Ask(port_, 3);
  RunOutT4();
  EXPECT_TRUE(port_.opens.empty());
  // "Stay": the next T4 that runs out repairs the split (TAC:255-274).
  Answer(port_, 3);
  RunOutT4();
  ASSERT_EQ(OpenedUrls(), Texts({Url(2)}));
  EXPECT_EQ(SplitWith(3), Tabs({101, 3}));
  EXPECT_TRUE(Records(true).empty());
  EXPECT_TRUE(port_.notices.empty());
}

}  // namespace
}  // namespace phi_client
