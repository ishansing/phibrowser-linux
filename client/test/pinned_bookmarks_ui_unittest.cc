// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pinned and bookmark module alone, driven through its
// interface with the shared fake of the narrow host. What the grid and the
// section do for the user is proved through the controller
// (linux_shell_controller_pinned_unittest.cc, ..._bookmarks_unittest.cc);
// these show the module's own contract: the pass over a window's tabs (the
// cells, the section, what is left; nothing sent when nothing changed; the
// order of the slices), a call out that re-enters, a window that
// keeps no profile data, a forgotten window, and the models going away.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/pin_store.h"
#include "client/pinned_actions.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/pinned_tabs.h"
#include "client/shell_json.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_bookmark_store.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_pin_store.h"
#include "client/test/fake_space_host.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;

TabItem Tab(int id, const char* url, const char* tag = "") {
  TabItem tab;
  tab.id = id;
  tab.url = url;
  tab.title = std::string("title ") + url;
  tab.tag = tag;
  return tab;
}

PinRecord Pin(const char* guid, const char* url) {
  PinRecord record;
  record.guid = guid;
  record.url = url;
  return record;
}

BookmarkNode Mark(const char* guid, const char* url) {
  BookmarkNode node;
  node.guid = guid;
  node.url = url;
  node.title = guid;
  return node;
}

std::vector<int32_t> Ids(const std::vector<TabItem>& tabs) {
  std::vector<int32_t> ids;
  ids.reserve(tabs.size());
  for (const TabItem& tab : tabs) {
    ids.push_back(tab.id);
  }
  return ids;
}

// Stores that count their reads too (the fakes record only the writes).
class CountingPins : public FakePinStore {
 public:
  std::vector<PinRecord> Pins(const std::string& profile,
                              const std::string& space) override {
    ++reads;
    if (on_read) {
      std::function<void()> once = std::move(on_read);
      on_read = nullptr;
      once();
    }
    return FakePinStore::Pins(profile, space);
  }
  bool Favicon(const std::string& guid, FaviconBitmap* out) override {
    ++reads;
    return FakePinStore::Favicon(guid, out);
  }
  int reads = 0;
  // Called once at the next read of the records.
  std::function<void()> on_read;
};
class CountingMarks : public FakeBookmarkStore {
 public:
  std::vector<BookmarkNode> Nodes(const std::string& profile,
                                  const std::string& space) override {
    ++reads;
    return FakeBookmarkStore::Nodes(profile, space);
  }
  bool RootCollapsed(const std::string& space) override {
    ++reads;
    return FakeBookmarkStore::RootCollapsed(space);
  }
  std::set<std::string> ExpandedFolders() override {
    ++reads;
    return FakeBookmarkStore::ExpandedFolders();
  }
  int reads = 0;
};
class CountingSpaces : public FakeSpaceSource {
 public:
  PinStore* Pins() override { return &counted_pins; }
  BookmarkStore* Bookmarks() override { return &counted_marks; }
  CountingPins counted_pins;
  CountingMarks counted_marks;
};

class PinnedBookmarksUiTest : public testing::Test {
 protected:
  PinnedBookmarksUiTest()
      : host_(&port_), module_(std::make_unique<PinnedBookmarksUi>(host_)) {
    host_.presented[kShell] = 100;
    host_.spaces[kShell] = {"S", "P"};
    host_.space_names["S"] = "Home";
    spaces_.counted_pins.records = {Pin("A", "https://a/")};
    spaces_.counted_marks.Tree("S") = {Mark("m", "https://m/")};
    module_->EnsureModels(&spaces_);
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
  }

  // The tabs of Browser 100: one bound to the pin, one to the bookmark, and
  // a normal one.
  static std::vector<TabItem> Tabs() {
    return {Tab(1, "https://a/", "A"), Tab(2, "https://m/", "m"),
            Tab(3, "https://x/")};
  }
  // A whole pass as the controller runs it, its own tabs slice always
  // unchanged.
  PinnedBookmarksUi::Pass RunPass(const std::vector<TabItem>& tabs) {
    PinnedBookmarksUi::Pass pass = module_->ViewTabs(kShell, tabs);
    if (pass.pinned_changed || pass.bookmarks_changed) {
      module_->KeepViews(pass);
      module_->SendViews(pass);
    }
    module_->AfterSend(pass);
    return pass;
  }
  void CloseWindow() {
    host_.presented.erase(kShell);
    module_->ForgetWindow(kShell);
  }
  // Every read and write of the two stores so far.
  size_t StoreCalls() const {
    return spaces_.counted_pins.calls.size() +
           spaces_.counted_marks.calls.size() +
           static_cast<size_t>(spaces_.counted_pins.reads +
                               spaces_.counted_marks.reads);
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  CountingSpaces spaces_;
  std::unique_ptr<PinnedBookmarksUi> module_;
};

TEST_F(PinnedBookmarksUiTest,
       APassSortsTheTabsIntoTheGridTheSectionAndTheRest) {
  const PinnedBookmarksUi::Pass pass = RunPass(Tabs());
  ASSERT_EQ(module_->Pinned(kShell).size(), 1u);
  EXPECT_EQ(module_->Pinned(kShell)[0].record.guid, "A");
  EXPECT_EQ(module_->Pinned(kShell)[0].tab, 1);
  const BookmarkSection section = module_->Bookmarks(kShell);
  EXPECT_TRUE(section.shown);
  EXPECT_EQ(section.title, "Home");
  ASSERT_EQ(section.rows.size(), 1u);
  EXPECT_EQ(section.rows[0].tab, 2);
  // What is left is the controller's tabs slice.
  EXPECT_EQ(Ids(pass.view.normal), (std::vector<int32_t>{3}));
  EXPECT_TRUE(module_->HasPinned(kShell));
  EXPECT_TRUE(module_->HasBookmarks(kShell));
}

// A press on a cell closed here whose tab the host moves here from
// another Space opens nothing (issue #6); without the move it opens the
// saved URL, as before.
TEST_F(PinnedBookmarksUiTest, APressOnAClosedCellMovesItsTabHereWhenAsked) {
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  PageAction press;
  press.kind = PageActionKind::kPinClick;
  press.guid = "A";
  host_.tabs.calls.clear();
  host_.move_pinned_here = true;
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.moved_pinned, (std::vector<std::string>{"7 A"}));
  EXPECT_EQ(host_.tabs.CountCalls("open 100"), 0);
  host_.move_pinned_here = false;
  host_.tabs.calls.clear();
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.tabs.CountCalls("open 100 https://a/"), 1);
}

TEST_F(PinnedBookmarksUiTest, TheSlicesLeavePinnedFirstAndOnlyWhenChanged) {
  RunPass(Tabs());
  EXPECT_EQ(host_.slice_log, (std::vector<std::pair<ShellId, StateSlices>>{
                                 {kShell, StateSlices::kPinned},
                                 {kShell, StateSlices::kBookmarks}}));
  // The same tabs again: nothing changed, nothing sent.
  const PinnedBookmarksUi::Pass again = RunPass(Tabs());
  EXPECT_FALSE(again.pinned_changed);
  EXPECT_FALSE(again.bookmarks_changed);
  EXPECT_EQ(host_.slice_log.size(), 2u);
  // Only the bookmark's tab went: only the bookmarks slice.
  RunPass({Tab(1, "https://a/", "A"), Tab(3, "https://x/")});
  ASSERT_EQ(host_.slice_log.size(), 3u);
  EXPECT_EQ(host_.slice_log[2].second, StateSlices::kBookmarks);
}

TEST_F(PinnedBookmarksUiTest, APassReadsThePresentedSpaceAtThatMoment) {
  RunPass(Tabs());
  // The window shows another Space's Browser now: that Space's records.
  host_.presented[kShell] = 200;
  host_.spaces[kShell] = {"T", "P"};
  host_.space_names["T"] = "Work";
  const PinnedBookmarksUi::Pass pass = RunPass({Tab(5, "https://x/")});
  EXPECT_EQ(pass.where.instance, 200);
  EXPECT_EQ(pass.where.space_id, "T");
  EXPECT_FALSE(module_->Bookmarks(kShell).shown);  // T has no bookmark
}

TEST_F(PinnedBookmarksUiTest, TheWindowGoingDuringTheUpkeepLeavesNothing) {
  // A tab whose mark names no record: the upkeep clears it, a call out.
  std::vector<TabItem> tabs = Tabs();
  tabs.push_back(Tab(4, "https://o/", "gone"));
  host_.tabs.on_call = [this](const std::string& call) {
    if (call.rfind("tag 100 4", 0) == 0) {
      CloseWindow();
    }
  };
  RunPass(tabs);
  EXPECT_EQ(host_.tabs.CountCalls("tag 100 4"), 1);
  // Nothing of the window was kept or written back after it went.
  EXPECT_TRUE(module_->Pinned(kShell).empty());
  host_.presented[kShell] = 100;  // the host answers for the id again
  EXPECT_TRUE(module_->Pinned(kShell).empty());
}

// Tab groups: a tab bound to a pin or a bookmark never shows in the
// normal list, so it never shows a group there, whatever its group id says.
TEST_F(PinnedBookmarksUiTest,
       PinnedAndBookmarkTabsAreNotInTheNormalListGrouped) {
  std::vector<TabItem> tabs = Tabs();
  for (TabItem& tab : tabs) {
    tab.group_id = "g1";
  }
  tabs[2].group_id = "";
  const PinnedBookmarksUi::Pass pass = module_->ViewTabs(kShell, tabs);
  ASSERT_EQ(1u, pass.view.normal.size());
  EXPECT_EQ(3, pass.view.normal[0].id);
  EXPECT_EQ("", pass.view.normal[0].group_id);
}

TEST_F(PinnedBookmarksUiTest, TheSpaceChangingDuringTheSendKeepsThePassItsOwn) {
  // The pass was made for S; a re-entering send switches the window to T.
  // The upkeep still acts on the pass's own Browser and Space.
  std::vector<TabItem> tabs = Tabs();
  tabs.push_back(Tab(4, "https://o/", "gone"));
  PinnedBookmarksUi::Pass pass = module_->ViewTabs(kShell, tabs);
  module_->KeepViews(pass);
  host_.presented[kShell] = 200;
  host_.spaces[kShell] = {"T", "P"};
  module_->SendViews(pass);
  module_->AfterSend(pass);
  EXPECT_EQ(host_.tabs.CountCalls("tag 100 4"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("tag 200"), 0);
}

TEST_F(PinnedBookmarksUiTest, TheWindowGoingDuringThePinnedSendLeavesTheRest) {
  std::vector<TabItem> tabs = Tabs();
  tabs.push_back(Tab(4, "https://o/", "gone"));
  host_.on_slice = [this](StateSlices) { CloseWindow(); };
  RunPass(tabs);
  // Both slices were asked for (the host drops the second one: no window),
  // and the upkeep still ran from the pass's copies.
  EXPECT_EQ(host_.slice_log.size(), 2u);
  EXPECT_EQ(host_.tabs.CountCalls("tag 100 4"), 1);
  EXPECT_TRUE(module_->Pinned(kShell).empty());
}

TEST_F(PinnedBookmarksUiTest, TheSpaceChangingInsideTheUpkeepKeepsItsBrowser) {
  std::vector<TabItem> tabs = Tabs();
  tabs.push_back(Tab(4, "https://o/", "gone"));
  host_.tabs.on_call = [this](const std::string& call) {
    if (call.rfind("tag 100 4", 0) == 0) {
      host_.presented[kShell] = 200;
      host_.spaces[kShell] = {"T", "P"};
    }
  };
  RunPass(tabs);
  ASSERT_EQ(host_.tabs.CountCalls("tag 100 4"), 1);
  // Whatever the upkeep did after that call, it did it to Browser 100.
  for (const std::string& call : host_.tabs.calls) {
    EXPECT_EQ(call.find(" 200"), std::string::npos) << call;
  }
}

TEST_F(PinnedBookmarksUiTest, TheWindowGoingDuringTheModelsReadKeepsNothing) {
  spaces_.counted_pins.on_read = [this] { CloseWindow(); };
  const PinnedBookmarksUi::Pass pass = module_->ViewTabs(kShell, Tabs());
  module_->KeepViews(pass);
  EXPECT_TRUE(module_->Pinned(kShell).empty());
  host_.presented[kShell] = 100;  // the host answers for the id again
  EXPECT_TRUE(module_->Pinned(kShell).empty());
}

TEST_F(PinnedBookmarksUiTest, AWindowThatKeepsNoProfileDataTouchesNoStore) {
  host_.keeps_no_data.insert(kShell);
  const size_t before = StoreCalls();
  const PinnedBookmarksUi::Pass pass = RunPass(Tabs());
  EXPECT_EQ(StoreCalls(), before);
  EXPECT_TRUE(host_.slice_log.empty());
  EXPECT_EQ(Ids(pass.view.normal), (std::vector<int32_t>{1, 2, 3}));
  EXPECT_FALSE(module_->HasPinned(kShell));
  EXPECT_FALSE(module_->HasBookmarks(kShell));
  // And Ctrl+D does nothing there.
  host_.raw_tabs[kShell] = Tabs();
  module_->BookmarkActiveTab(kShell, 0);
  EXPECT_EQ(StoreCalls(), before);
}

TEST_F(PinnedBookmarksUiTest, AForgottenWindowsStateIsGone) {
  RunPass(Tabs());
  ASSERT_FALSE(module_->Pinned(kShell).empty());
  module_->ForgetWindow(kShell);  // the host still answers for the id
  EXPECT_TRUE(module_->Pinned(kShell).empty());
  EXPECT_FALSE(module_->Bookmarks(kShell).shown);
}

// The first report with tabs of a Browser that session
// restore rebuilt is the restore's (Mac isRestore, BrowserState.swift:5775,
// :5818): its split takes back the bookmark the account saved for it. The
// same split in a Browser nothing restored stays ordinary.
TEST_F(PinnedBookmarksUiTest, ARestoredBrowsersSplitTakesItsBookmarkBack) {
  BookmarkNode split = Mark("sb", "https://s/");
  split.panes = {{"https://t/", ""}};
  spaces_.counted_marks.Tree("S").push_back(split);
  spaces_.counted_marks.split_bindings = {{"s1", "sb"}};
  std::vector<TabItem> tabs = Tabs();
  for (int32_t id : {41, 42}) {
    TabItem pane = Tab(id, id == 41 ? "https://s/" : "https://t/", "");
    pane.split_id = "s1";
    tabs.push_back(pane);
  }
  module_->NoteRestoredBrowser(100);
  RunPass({});  // Nothing in it yet: not the restore's report.
  std::vector<int32_t> normal;
  for (const TabItem& tab : RunPass(tabs).view.normal) {
    normal.push_back(tab.id);
  }
  EXPECT_EQ(normal, (std::vector<int32_t>{3}));
}

TEST_F(PinnedBookmarksUiTest, ASplitInABrowserNothingRestoredStaysOrdinary) {
  BookmarkNode split = Mark("sb", "https://s/");
  split.panes = {{"https://t/", ""}};
  spaces_.counted_marks.Tree("S").push_back(split);
  spaces_.counted_marks.split_bindings = {{"s1", "sb"}};
  std::vector<TabItem> tabs = Tabs();
  for (int32_t id : {41, 42}) {
    TabItem pane = Tab(id, id == 41 ? "https://s/" : "https://t/", "");
    pane.split_id = "s1";
    tabs.push_back(pane);
  }
  std::vector<int32_t> normal;
  for (const TabItem& tab : RunPass(tabs).view.normal) {
    normal.push_back(tab.id);
  }
  EXPECT_EQ(normal, (std::vector<int32_t>{3, 41, 42}));
}

// --- How a Browser's tabs are filed -----------------------------------------

// Mac agentTabInventory (BrowserState.swift:1312-1338): a tab whose mark
// names a pinned record of the Space is a pinned one, one naming a bookmark
// a bookmark one; the rest is normal. Read for any Browser of the Space,
// presented or not, and nothing is kept or sent.
TEST_F(PinnedBookmarksUiTest, FileTabsSortsByTheMarks) {
  PinnedActions::Where where;
  where.instance = 200;  // Not the presented Browser.
  where.space_id = "S";
  where.profile_id = "P";
  const PinnedBookmarksUi::TabFiling filing = module_->FileTabs(where, Tabs());
  EXPECT_EQ(filing.pinned, (std::set<int32_t>{1}));
  EXPECT_EQ(filing.bookmark, (std::set<int32_t>{2}));
  EXPECT_TRUE(host_.slice_log.empty());
  EXPECT_TRUE(spaces_.counted_pins.calls.empty());
  EXPECT_TRUE(spaces_.counted_marks.calls.empty());
}

// Another Space's marks are not this Space's records.
TEST_F(PinnedBookmarksUiTest, FileTabsKnowsOnlyTheSpacesOwnRecords) {
  spaces_.counted_pins.by_owner["P|T"] = {};
  PinnedActions::Where where;
  where.instance = 200;
  where.space_id = "T";
  where.profile_id = "P";
  const PinnedBookmarksUi::TabFiling filing = module_->FileTabs(where, Tabs());
  EXPECT_TRUE(filing.pinned.empty());
  EXPECT_TRUE(filing.bookmark.empty());
}

// Mac :1329-1334: every pane of a split bound to a bookmark is a bookmark
// tab.
TEST_F(PinnedBookmarksUiTest, FileTabsCountsABoundSplitsPanesAsBookmarks) {
  BookmarkNode split = Mark("sb", "https://s/");
  split.panes = {{"https://t/", ""}};
  spaces_.counted_marks.Tree("S").push_back(split);
  spaces_.counted_marks.split_bindings = {{"s1", "sb"}};
  std::vector<TabItem> tabs = Tabs();
  for (int32_t id : {41, 42}) {
    TabItem pane = Tab(id, id == 41 ? "https://s/" : "https://t/", "");
    pane.split_id = "s1";
    tabs.push_back(pane);
  }
  module_->NoteRestoredBrowser(100);
  RunPass({});
  RunPass(tabs);
  PinnedActions::Where where;
  where.instance = 100;
  where.space_id = "S";
  where.profile_id = "P";
  EXPECT_EQ(module_->FileTabs(where, tabs).bookmark,
            (std::set<int32_t>{2, 41, 42}));
}

// Mac agentTabInventory (BrowserState.swift:1329-1334) asks for a pinned
// record before a bound split: a pinned tab in such a split stays pinned.
TEST_F(PinnedBookmarksUiTest, FileTabsFilesAPinnedTabInABoundSplitAsPinned) {
  BookmarkNode split = Mark("sb", "https://s/");
  split.panes = {{"https://t/", ""}};
  spaces_.counted_marks.Tree("S").push_back(split);
  spaces_.counted_marks.split_bindings = {{"s1", "sb"}};
  std::vector<TabItem> tabs = Tabs();
  for (int32_t id : {41, 42}) {
    TabItem pane = Tab(id, id == 41 ? "https://s/" : "https://t/", "");
    pane.split_id = "s1";
    tabs.push_back(pane);
  }
  module_->NoteRestoredBrowser(100);
  RunPass({});
  RunPass(tabs);
  // The pinned tab joins the bound split afterwards.
  tabs[0].split_id = "s1";
  PinnedActions::Where where;
  where.instance = 100;
  where.space_id = "S";
  where.profile_id = "P";
  const PinnedBookmarksUi::TabFiling filing = module_->FileTabs(where, tabs);
  EXPECT_EQ(filing.pinned, (std::set<int32_t>{1}));
  EXPECT_EQ(filing.bookmark, (std::set<int32_t>{2, 41, 42}));
}

TEST_F(PinnedBookmarksUiTest, FileTabsWithoutTheModelsFilesNothing) {
  module_->DropModels();
  PinnedActions::Where where;
  where.instance = 100;
  where.space_id = "S";
  where.profile_id = "P";
  const PinnedBookmarksUi::TabFiling filing = module_->FileTabs(where, Tabs());
  EXPECT_TRUE(filing.pinned.empty());
  EXPECT_TRUE(filing.bookmark.empty());
}

// --- A pinned split --------------------------------------------------------

class PinnedSplitUiTest : public PinnedBookmarksUiTest {
 protected:
  static TabItem Pane(int id, const char* url, const char* tag = "") {
    TabItem tab = Tab(id, url, tag);
    tab.split_id = "s1";
    return tab;
  }
  static PinRecord Paired(const char* guid, const char* url) {
    PinRecord record = Pin(guid, url);
    record.unit = {"L", "R"};
    record.layout = "vertical";
    return record;
  }
  // A, then the pinned split L | R, both open in split s1.
  void PinnedAndOpen() {
    spaces_.counted_pins.records = {Pin("A", "https://a/"),
                                    Paired("L", "https://l/"),
                                    Paired("R", "https://r/")};
    host_.raw_tabs[kShell] = {Tab(3, "https://x/"), Pane(5, "https://l/", "L"),
                              Pane(6, "https://r/", "R")};
    RunPass(host_.raw_tabs[kShell]);
  }
  // The cell `guid`'s menu, then its row `item`.
  void Choose(const std::string& guid, const std::string& item) {
    PageAction menu;
    menu.kind = PageActionKind::kPinMenu;
    menu.guid = guid;
    menu.x = 10;
    menu.y = 10;
    module_->OnPinAction(kShell, menu);
    const std::string open = port_.posts.back().json;
    ASSERT_NE(OverlayId(open), 0u);
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"choose\",\"id\":" +
                    std::to_string(OverlayId(open)) + ",\"item\":\"" + item +
                    "\"}");
  }
};

// After a restart the session brings both panes back with their marks, in
// their split (the framework keeps the marks, phi_framework_api.h
// SetTabTagById): the pair is the grid's cell again and neither pane is a
// normal tab. Without them (another Space, no session) both records are
// closed cells.
TEST_F(PinnedSplitUiTest, RestoredPanesAreThePairAgainAndClosedOnesStayCells) {
  PinnedAndOpen();
  const PinnedBookmarksUi::Pass pass = RunPass(host_.raw_tabs[kShell]);
  EXPECT_EQ(Ids(pass.view.normal), (std::vector<int32_t>{3}));
  const std::vector<PinCell> cells = module_->Pinned(kShell);
  ASSERT_EQ(cells.size(), 3u);
  EXPECT_EQ(PinnedUnit(cells, cells[2]).size(), 2u);
  EXPECT_EQ(cells[1].tab, 5);
  EXPECT_EQ(cells[2].tab, 6);
  const PinnedBookmarksUi::Pass none = RunPass({Tab(3, "https://x/")});
  EXPECT_EQ(Ids(none.view.normal), (std::vector<int32_t>{3}));
  EXPECT_EQ(module_->Pinned(kShell)[1].tab, 0);
  EXPECT_EQ(
      PinnedUnit(module_->Pinned(kShell), module_->Pinned(kShell)[1]).size(),
      2u);
}

// A pane that closes leaves its record and the
// pair (Mac handleSplitContentsChanged, BrowserState+Split.swift:700-705,
// and handleSplitRemoved, :785-797): the cell stays one, that pane closed.
TEST_F(PinnedSplitUiTest, APaneThatClosesLeavesThePairWithThatPaneClosed) {
  PinnedAndOpen();
  const PinnedBookmarksUi::Pass pass =
      RunPass({Tab(3, "https://x/"), Tab(5, "https://l/", "L")});
  EXPECT_EQ(Ids(pass.view.normal), (std::vector<int32_t>{3}));
  const std::vector<PinCell> cells = module_->Pinned(kShell);
  ASSERT_EQ(cells.size(), 3u);
  EXPECT_EQ(PinnedUnit(cells, cells[1]).size(), 2u);
  EXPECT_EQ(cells[1].tab, 5);
  EXPECT_EQ(cells[2].tab, 0);
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
}

// The page's press on the cell of a closed pinned split reopens the pair
// (PinnedActions::Click).
TEST_F(PinnedSplitUiTest, APressOnAClosedPairsCellOpensBothPanes) {
  PinnedAndOpen();
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  PageAction press;
  press.kind = PageActionKind::kPinClick;
  press.guid = "L";
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.tabs.CountCalls("open 100 https://l/"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("open 100 https://r/"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("split 100"), 1);
}

// A pinned split's panes are not moved apart: a press on its closed cell
// never asks the host for the other Space's tab (issue #6).
TEST_F(PinnedSplitUiTest, APressOnAClosedPairsCellNeverMovesAPaneHere) {
  PinnedAndOpen();
  host_.move_pinned_here = true;
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  PageAction press;
  press.kind = PageActionKind::kPinClick;
  press.guid = "L";
  module_->OnPinAction(kShell, press);
  EXPECT_TRUE(host_.moved_pinned.empty());
  EXPECT_EQ(host_.tabs.CountCalls("open 100 https://l/"), 1);
}

TEST_F(PinnedSplitUiTest, PinSplitPinsThePanesOfTheTabsSplit) {
  host_.raw_tabs[kShell] = {Pane(5, "https://l/"), Pane(6, "https://r/")};
  TabSplit split;
  split.id = "s1";
  split.tabs = {5, 6};
  host_.splits[kShell] = {split};
  module_->PinSplit(kShell, 6);
  ASSERT_EQ(spaces_.counted_pins.records.size(), 3u);
  EXPECT_EQ(spaces_.counted_pins.records[1].unit,
            (std::vector<std::string>{spaces_.counted_pins.records[1].guid,
                                      spaces_.counted_pins.records[2].guid}));
  EXPECT_GT(host_.refreshes, 0);
  // A tab in no split pins nothing.
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  module_->PinSplit(kShell, 3);
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
}

TEST_F(PinnedSplitUiTest, TheCellsMenuIsThePinnedSplitsAndUnpinsBoth) {
  PinnedAndOpen();
  Choose("L", "");
  EXPECT_NE(port_.posts.back().json.find("\"unpin_split\""), std::string::npos);
  EXPECT_EQ(port_.posts.back().json.find("\"pin_change_icon\""),
            std::string::npos);
  Choose("R", "unpin_split");
  ASSERT_EQ(spaces_.counted_pins.records.size(), 1u);
  EXPECT_EQ(spaces_.counted_pins.records[0].guid, "A");
}

TEST_F(PinnedSplitUiTest, CloseOnTheCellClosesEveryOpenPane) {
  PinnedAndOpen();
  Choose("R", "close");
  EXPECT_EQ(host_.closed_tabs, (std::vector<std::string>{"100 5", "100 6"}));
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
}

// A middle press on the cell closes every open pane, whichever pane it names
// and also when that one is closed (Mac BrowserState.swift:1514-1523).
TEST_F(PinnedSplitUiTest, AMiddlePressOnTheCellClosesEveryOpenPane) {
  PinnedAndOpen();
  PageAction press;
  press.kind = PageActionKind::kPinClose;
  press.guid = "L";
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.closed_tabs, (std::vector<std::string>{"100 5", "100 6"}));
  host_.closed_tabs.clear();
  host_.raw_tabs[kShell] = {Tab(3, "https://x/"), Tab(6, "https://r/", "R")};
  RunPass(host_.raw_tabs[kShell]);
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.closed_tabs, (std::vector<std::string>{"100 6"}));
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
}

// A drag in the grid: a guid may be any pane of a cell; after the move the
// window gets its pinned slice whether or not the order changed (the page
// shows its own order until then).
TEST_F(PinnedSplitUiTest, AMoveAsksTheStoreOnceAndSendsTheSliceAgain) {
  PinnedAndOpen();
  const auto move = [this](const char* guid, const char* before) {
    spaces_.counted_pins.calls.clear();
    host_.slice_log.clear();
    PageAction action;
    action.kind = PageActionKind::kPinMove;
    action.guid = guid;
    action.before_guid = before;
    module_->OnPinAction(kShell, action);
  };
  const std::vector<std::pair<ShellId, StateSlices>> sent = {
      {kShell, StateSlices::kPinned}};
  move("R", "A");
  EXPECT_EQ(spaces_.counted_pins.calls,
            (std::vector<std::string>{"move unit R before A"}));
  EXPECT_EQ(spaces_.counted_pins.records[0].guid, "L");
  EXPECT_EQ(spaces_.counted_pins.records[2].guid, "A");
  EXPECT_EQ(host_.slice_log, sent);
  EXPECT_GT(host_.refreshes, 0);
  // Refused.
  spaces_.counted_pins.succeed = false;
  move("A", "L");
  EXPECT_EQ(spaces_.counted_pins.calls,
            (std::vector<std::string>{"move unit A before L"}));
  EXPECT_EQ(host_.slice_log, sent);
  // Not a cell of this window's grid: the store is not asked.
  spaces_.counted_pins.succeed = true;
  move("NONE", "A");
  EXPECT_TRUE(spaces_.counted_pins.calls.empty());
  move("A", "NONE");
  EXPECT_TRUE(spaces_.counted_pins.calls.empty());
}

TEST_F(PinnedSplitUiTest, CtrlWInAPaneClosesThePinnedSplit) {
  PinnedAndOpen();
  host_.tabs.calls.clear();
  EXPECT_TRUE(module_->CloseSplitSavedInSidebar(kShell, 100, 6));
  EXPECT_EQ(host_.tabs.calls,
            (std::vector<std::string>{"close 100 5", "close 100 6"}));
  EXPECT_FALSE(module_->CloseSplitSavedInSidebar(kShell, 100, 3));
}

// A pinned split of three, every pane open in split s1, after a tab x.
class PinnedSplitOfThreeUiTest : public PinnedBookmarksUiTest {
 protected:
  static TabItem Pane(int id, const char* url, const char* tag) {
    TabItem tab = Tab(id, url, tag);
    tab.split_id = "s1";
    return tab;
  }
  static PinRecord Member(const char* guid, const char* url) {
    PinRecord record = Pin(guid, url);
    record.unit = {"a", "b", "c"};
    record.layout = "vertical";
    return record;
  }
  void PinnedAndOpen() {
    spaces_.counted_pins.records = {Member("a", "https://a/"),
                                    Member("b", "https://b/"),
                                    Member("c", "https://c/")};
    host_.raw_tabs[kShell] = {Tab(3, "https://x/"), Pane(5, "https://a/", "a"),
                              Pane(6, "https://b/", "b"),
                              Pane(7, "https://c/", "c")};
    RunPass(host_.raw_tabs[kShell]);
  }
  void Choose(const std::string& guid, const std::string& item) {
    PageAction menu;
    menu.kind = PageActionKind::kPinMenu;
    menu.guid = guid;
    menu.x = 10;
    menu.y = 10;
    module_->OnPinAction(kShell, menu);
    const std::string open = port_.posts.back().json;
    ASSERT_NE(OverlayId(open), 0u);
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"choose\",\"id\":" +
                    std::to_string(OverlayId(open)) + ",\"item\":\"" + item +
                    "\"}");
  }
};

// A pane whose tab goes away by itself keeps the unit (Mac
// handleSplitContentsChanged, BrowserState+Split.swift:703-705): one cell
// of three, that pane read as not open, and no write.
TEST_F(PinnedSplitOfThreeUiTest, APaneThatGoesAwayLeavesTheUnitWhole) {
  PinnedAndOpen();
  const size_t writes = spaces_.counted_pins.calls.size();
  RunPass({Tab(3, "https://x/"), Pane(5, "https://a/", "a"),
           Pane(7, "https://c/", "c")});
  const std::vector<PinCell> cells = module_->Pinned(kShell);
  ASSERT_EQ(cells.size(), 3u);
  EXPECT_EQ(PinnedUnit(cells, cells[0]).size(), 3u);
  EXPECT_EQ(cells[1].tab, 0);
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
  EXPECT_EQ(spaces_.counted_pins.calls.size(), writes);
}

// The cell's Close (Mac closeTab(_:), SpaceSessionController+Actions.swift:
// 616-656) and Ctrl+W in a pane (CommandDispatcher.swift:229-239) close
// every open pane; the unit stays.
TEST_F(PinnedSplitOfThreeUiTest, CloseAndCtrlWCloseEveryPane) {
  PinnedAndOpen();
  Choose("b", "close");
  EXPECT_EQ(host_.closed_tabs,
            (std::vector<std::string>{"100 5", "100 6", "100 7"}));
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
  host_.tabs.calls.clear();
  EXPECT_TRUE(module_->CloseSplitSavedInSidebar(kShell, 100, 7));
  EXPECT_EQ(
      host_.tabs.calls,
      (std::vector<std::string>{"close 100 5", "close 100 6", "close 100 7"}));
  EXPECT_EQ(spaces_.counted_pins.records.size(), 3u);
}

// The page's press on the closed cell reopens all three as one split.
TEST_F(PinnedSplitOfThreeUiTest, APressOnTheClosedCellOpensItsSplit) {
  PinnedAndOpen();
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  PageAction press;
  press.kind = PageActionKind::kPinClick;
  press.guid = "a";
  module_->OnPinAction(kShell, press);
  EXPECT_EQ(host_.tabs.CountCalls("open 100"), 3);
  EXPECT_EQ(host_.tabs.CountCalls("split 100"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("join 100"), 1);
}

// Unpin Split on the closed cell: the unit goes in one write and the pages
// open as one normal split.
TEST_F(PinnedSplitOfThreeUiTest, UnpinSplitOnTheClosedCell) {
  PinnedAndOpen();
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  Choose("a", "unpin_split");
  EXPECT_TRUE(spaces_.counted_pins.records.empty());
  EXPECT_EQ(host_.tabs.CountCalls("open 100"), 3);
  EXPECT_EQ(host_.tabs.CountCalls("split 100"), 1);
}

// Convert on the cell of a live pinned split of three (Mac
// Tab+Sidebar.swift:255-263): the row reads the live split's layout; the
// choice writes the unit, then lays the split out; the pass after it does
// neither again.
TEST_F(PinnedSplitOfThreeUiTest, ConvertOnTheCellOfALiveSplit) {
  PinnedAndOpen();
  TabSplit split;
  split.id = "s1";
  split.tabs = {5, 6, 7};
  host_.splits[kShell] = {split};
  host_.tabs.windows[100].items = host_.raw_tabs[kShell];
  host_.tabs.windows[100].splits = {split};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  Choose("a", "");
  EXPECT_NE(port_.posts.back().json.find("Convert to Vertical Split"),
            std::string::npos);
  Choose("a", "convert_split");
  for (const PinRecord& record : spaces_.counted_pins.records) {
    EXPECT_EQ(record.layout, "horizontal");
  }
  EXPECT_EQ(host_.tabs.CountCalls("layout 100 s1 horizontal"), 1);
  host_.tabs.windows[100].splits[0].horizontal = true;
  host_.splits[kShell][0].horizontal = true;
  RunPass(host_.raw_tabs[kShell]);
  EXPECT_EQ(host_.tabs.CountCalls("layout"), 1);
  Choose("a", "");
  EXPECT_NE(port_.posts.back().json.find("Convert to Horizontal Split"),
            std::string::npos);
}

// The records of a live pinned split come to hold another layout (another
// device converted it): the pass lays the split out that way and writes
// nothing (Mac reconcilePinnedSplitPartners, BrowserState+Split.swift:
// 1432-1443).
TEST_F(PinnedSplitOfThreeUiTest, APassAdoptsALayoutThatLanded) {
  PinnedAndOpen();
  TabSplit split;
  split.id = "s1";
  split.tabs = {5, 6, 7};
  host_.tabs.windows[100].items = host_.raw_tabs[kShell];
  host_.tabs.windows[100].splits = {split};
  RunPass(host_.raw_tabs[kShell]);
  for (PinRecord& record : spaces_.counted_pins.records) {
    record.layout = "horizontal";
  }
  const size_t writes = spaces_.counted_pins.calls.size();
  host_.tabs.calls.clear();
  RunPass(host_.raw_tabs[kShell]);
  EXPECT_EQ(host_.tabs.CountCalls("layout 100 s1 horizontal"), 1);
  EXPECT_EQ(spaces_.counted_pins.calls.size(), writes);
}

// Convert on the closed cell changes only the records (Mac
// convertClosedPinnedSplitLayout, Tab+Sidebar.swift:1257-1262).
TEST_F(PinnedSplitOfThreeUiTest, ConvertOnTheClosedCell) {
  PinnedAndOpen();
  host_.raw_tabs[kShell] = {Tab(3, "https://x/")};
  RunPass(host_.raw_tabs[kShell]);
  host_.tabs.calls.clear();
  Choose("b", "convert_split");
  EXPECT_EQ(spaces_.counted_pins.records[0].layout, "horizontal");
  EXPECT_EQ(host_.tabs.CountCalls("layout"), 0);
}

TEST_F(PinnedBookmarksUiTest, ALateMenuResultOfAGoneWindowDoesNothing) {
  RunPass(Tabs());
  PageAction menu;
  menu.kind = PageActionKind::kPinMenu;
  menu.guid = "A";
  menu.x = 10;
  menu.y = 10;
  module_->OnPinAction(kShell, menu);
  const std::string open = port_.posts.back().json;
  ASSERT_NE(OverlayId(open), 0u);
  const std::string id = std::to_string(OverlayId(open));
  CloseWindow();
  const size_t before = spaces_.counted_pins.calls.size();
  host_.Overlay().OnOverlayMessage(
      kShell,
      "{\"v\":1,\"type\":\"choose\",\"id\":" + id + ",\"item\":\"unpin\"}");
  EXPECT_EQ(spaces_.counted_pins.calls.size(), before);
  EXPECT_EQ(host_.refreshes, 0);
}

TEST_F(PinnedBookmarksUiTest, ALateRenameTaskOfAGoneWindowDoesNothing) {
  RunPass(Tabs());
  // New Folder (the empty area's menu) makes the folder and posts the rename.
  module_->NewFolderWithRename(kShell, "");
  ASSERT_EQ(host_.tasks.size(), 1u);
  CloseWindow();
  host_.RunTasks();
  EXPECT_TRUE(host_.focused.empty());
}

TEST_F(PinnedBookmarksUiTest, TheRenameTaskEditsARowTheWindowStillShows) {
  RunPass(Tabs());
  module_->NewFolderWithRename(kShell, "");
  ASSERT_EQ(host_.tasks.size(), 1u);
  // The controller's refresh would send the new section: the pass does it.
  RunPass(Tabs());
  host_.RunTasks();
  EXPECT_EQ(host_.focused, (std::vector<ShellId>{kShell}));
}

TEST_F(PinnedBookmarksUiTest, WithTheModelsGoneNothingIsPinnedOrRead) {
  RunPass(Tabs());
  module_->DropModels();
  EXPECT_FALSE(module_->HasPinned(kShell));
  EXPECT_FALSE(module_->HasBookmarks(kShell));
  EXPECT_FALSE(module_->HasBookmarkStore());
  const size_t before = StoreCalls();
  const PinnedBookmarksUi::Pass pass = module_->ViewTabs(kShell, Tabs());
  EXPECT_FALSE(pass.pins);
  EXPECT_EQ(Ids(pass.view.normal), (std::vector<int32_t>{1, 2, 3}));
  host_.raw_tabs[kShell] = Tabs();
  module_->PinTab(kShell, 3);
  EXPECT_EQ(StoreCalls(), before);
  // Made again from another account's stores.
  FakeSpaceSource other;
  module_->EnsureModels(&other);
  EXPECT_TRUE(module_->HasPinned(kShell));
}

// --- The pinned cell's icon picker -----------------------------------------
// Mac Tab+Sidebar.swift:425-432, :504-515, IconPicker.swift:75-81,
// PinnedTabItem.swift:407-424.

namespace {

class PinIconPickerTest : public PinnedBookmarksUiTest {
 protected:
  PinIconPickerTest() {
    host_.Overlay().SetContentArea(kShell, {193, 40, 807, 660});
    RunPass(Tabs());
  }

  // The page's pin_icon_picker answer: the cell `guid`'s box, 36 square.
  static PageAction Anchor(const std::string& guid,
                           int x,
                           int view_width = 1000) {
    PageAction anchor;
    anchor.kind = PageActionKind::kPinIconPicker;
    anchor.guid = guid;
    anchor.x = x;
    anchor.y = 70;
    anchor.width = 36;
    anchor.height = 36;
    anchor.view_width = view_width;
    anchor.view_height = 700;
    return anchor;
  }
  uint32_t LastId() const {
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"type\":\"open\"") != std::string::npos) {
        id = OverlayId(post.json);
      }
    }
    return id;
  }
  // The cell's menu, then its Change Icon... row.
  void ChooseChangeIcon(const std::string& guid = "A") {
    PageAction menu;
    menu.kind = PageActionKind::kPinMenu;
    menu.guid = guid;
    menu.x = 10;
    menu.y = 10;
    module_->OnPinAction(kShell, menu);
    host_.Overlay().OnOverlayMessage(
        kShell,
        "{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(LastId()) +
            ",\"item\":\"pin_change_icon\"}");
  }
  void Ask(const std::string& guid = "A") { ChooseChangeIcon(guid); }
  uint32_t OpenAt(int x, int view_width = 1000) {
    Ask();
    module_->OnPinAction(kShell, Anchor("A", x, view_width));
    return host_.Overlay().IconPickerOpen(kShell) ? LastId() : 0;
  }
  void Send(uint32_t id, const std::string& body) {
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"id\":" + std::to_string(id) + "," + body + "}");
  }
  size_t PostsWith(const std::string& text) const {
    size_t n = 0;
    for (const std::string& post : host_.page_posts) {
      n += post.find(text) != std::string::npos ? 1 : 0;
    }
    return n;
  }
  const std::string& Icon() { return spaces_.counted_pins.records[0].icon; }
};

}  // namespace

// The menu row asks the shell page for the cell's box; nothing opens before
// the page answers.
TEST_F(PinIconPickerTest, TheRowAsksThePageForTheCellsBox) {
  Ask();
  EXPECT_EQ(PostsWith(MakeOpenPinIconPickerMessage("A")), 1u);
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// Under the cell, centred, 2 below, 8 inside the client area: a cell at the
// grid's left end, and the right end at the default sidebar width (240) and
// the narrowest (193).
TEST_F(PinIconPickerTest, ThePickerSitsCentredUnderTheCell) {
  ASSERT_GT(OpenAt(150), 0u);  // centre 168: 37; right end at width 193
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{37, 108, 262, 280}));
  host_.Overlay().CloseIconPicker(kShell);
  ASSERT_GT(OpenAt(198), 0u);  // right end at width 240: centre 216 -> 85
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{85, 108, 262, 280}));
  host_.Overlay().CloseIconPicker(kShell);
  ASSERT_GT(OpenAt(8), 0u);  // the left end: centred is left of the edge
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{8, 108, 262, 280}));
  host_.Overlay().CloseIconPicker(kShell);
  ASSERT_GT(OpenAt(980, 1000), 0u);  // kept 8 inside on the right
  EXPECT_EQ(port_.shows.back().rect.x, 1000 - 8 - 262);
}

TEST_F(PinIconPickerTest, ThePickerHasTheResetButtonAndTheCellsOwnIcon) {
  spaces_.counted_pins.records[0].icon = "phi:phi-icon-bell";
  RunPass({Tab(1, "https://a/", "A"), Tab(2, "https://m/", "m"),
           Tab(3, "https://x/", "x")});
  const uint32_t id = OpenAt(150);
  ASSERT_GT(id, 0u);
  bool found = false;
  for (const auto& post : port_.posts) {
    found =
        found || OverlayHas(post.json,
                            R"({"selected":"phi:phi-icon-bell","reset":true})");
  }
  EXPECT_TRUE(found);
}

TEST_F(PinIconPickerTest, ThePageIsToldOpenAndClosedWithTheGuid) {
  const uint32_t id = OpenAt(150);
  ASSERT_GT(id, 0u);
  EXPECT_EQ(PostsWith(MakePinIconPickerStateMessage("A", true)), 1u);
  EXPECT_EQ(PostsWith(MakePinIconPickerStateMessage("A", false)), 0u);
  Send(id, "\"type\":\"dismiss\",\"reason\":\"escape\"");
  EXPECT_EQ(PostsWith(MakePinIconPickerStateMessage("A", false)), 1u);
}

// An answer nobody asked for, or for another cell, opens nothing; an answer
// is used up.
TEST_F(PinIconPickerTest, AnAnswerForAnotherGuidOrAnUnaskedOneOpensNothing) {
  module_->OnPinAction(kShell, Anchor("A", 150));  // not asked
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  Ask();
  module_->OnPinAction(kShell, Anchor("B", 150));  // another cell
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  module_->OnPinAction(kShell, Anchor("A", 150));  // used up by the wrong one
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  Ask();
  module_->OnPinAction(kShell, Anchor("A", 150));
  EXPECT_TRUE(host_.Overlay().IconPickerOpen(kShell));
  host_.Overlay().CloseIconPicker(kShell);
  module_->OnPinAction(kShell, Anchor("A", 150));  // used up
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
}

TEST_F(PinIconPickerTest, ACellThatIsGoneBeforeTheAnswerOpensNothing) {
  Ask();
  spaces_.counted_pins.records.clear();
  RunPass({Tab(3, "https://x/")});
  module_->OnPinAction(kShell, Anchor("A", 150));
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
}

// The choice and the reset land on the guid recorded at open.
TEST_F(PinIconPickerTest,
       TheChoiceLandsOnTheCellAndTheResetPutsTheFaviconBack) {
  uint32_t id = OpenAt(150);
  ASSERT_GT(id, 0u);
  const int refreshed = host_.refreshes;
  Send(id, "\"type\":\"choose\",\"item\":\"phi:phi-icon-mail\"");
  EXPECT_EQ(Icon(), "phi:phi-icon-mail");
  EXPECT_GT(host_.refreshes, refreshed);
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
  id = OpenAt(150);
  ASSERT_GT(id, 0u);
  Send(id, "\"type\":\"button\",\"button\":\"reset\"");
  EXPECT_EQ(Icon(), "");
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// A catalog emoji is a choice too (Mac Tab+Sidebar.swift:515 stores
// selection.storageValue, IconPickerSelection.swift:40-56); only the ids of
// the catalog, as a Space's icon (IsSpaceIconValue).
TEST_F(PinIconPickerTest, ACatalogEmojiLandsOnTheCell) {
  const uint32_t id = OpenAt(150);
  ASSERT_GT(id, 0u);
  Send(id, "\"type\":\"choose\",\"item\":\"emoji:1F680\"");
  EXPECT_EQ(Icon(), "emoji:1F680");
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

TEST_F(PinIconPickerTest, ASkinFormAndASequenceLandToo) {
  uint32_t id = OpenAt(150);
  Send(id, "\"type\":\"choose\",\"item\":\"emoji:1F44D-1F3FB\"");
  EXPECT_EQ(Icon(), "emoji:1F44D-1F3FB");
  id = OpenAt(150);
  Send(id, "\"type\":\"choose\",\"item\":\"emoji:1F469-200D-1F4BB\"");
  EXPECT_EQ(Icon(), "emoji:1F469-200D-1F4BB");
}

TEST_F(PinIconPickerTest, AnEmojiThatIsNotAnIdOfTheCatalogChangesNothing) {
  const uint32_t id = OpenAt(150);
  for (const char* value :
       {"emoji:1f680", "emoji:2764", "emoji:", "emoji:1F680-", "emoji:zz",
        "Emoji:1F680", "emoji:\xF0\x9F\x9A\x80"}) {
    Send(id, std::string("\"type\":\"choose\",\"item\":\"") + value + "\"");
    EXPECT_EQ(Icon(), "") << value;
    EXPECT_TRUE(host_.Overlay().IconPickerOpen(kShell)) << value;
  }
}

// What is no icon value changes nothing and the picker stays; Escape and a
// press outside change nothing either.
TEST_F(PinIconPickerTest, AnInvalidValueEscapeAndAPressOutsideChangeNothing) {
  uint32_t id = OpenAt(150);
  Send(id, "\"type\":\"choose\",\"item\":\"x:y\"");
  EXPECT_TRUE(host_.Overlay().IconPickerOpen(kShell));
  EXPECT_EQ(Icon(), "");
  Send(id, "\"type\":\"dismiss\",\"reason\":\"escape\"");
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  OpenAt(150);
  host_.Overlay().OnOutsidePress(kShell);
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  EXPECT_EQ(Icon(), "");
}

// A cell unpinned meanwhile gets nothing, and the picker closes with it.
TEST_F(PinIconPickerTest, ThePickerClosesWhenItsCellLeavesThePinnedList) {
  ASSERT_GT(OpenAt(150), 0u);
  spaces_.counted_pins.records.clear();
  RunPass({Tab(3, "https://x/")});
  EXPECT_FALSE(host_.Overlay().IconPickerOpen(kShell));
  EXPECT_EQ(PostsWith(MakePinIconPickerStateMessage("A", false)), 1u);
}

TEST_F(PinIconPickerTest, ACellStillPinnedKeepsThePickerOpen) {
  ASSERT_GT(OpenAt(150), 0u);
  RunPass({Tab(1, "https://a/", "A"), Tab(3, "https://x/")});
  EXPECT_TRUE(host_.Overlay().IconPickerOpen(kShell));
}

TEST_F(PinIconPickerTest, AGoneWindowAndItsLateResultDoNothing) {
  const uint32_t id = OpenAt(150);
  ASSERT_GT(id, 0u);
  CloseWindow();
  Send(id, "\"type\":\"choose\",\"item\":\"phi:phi-icon-mail\"");
  EXPECT_EQ(Icon(), "");
}

}  // namespace
}  // namespace phi_client
