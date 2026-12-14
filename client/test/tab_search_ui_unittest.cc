// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search's client module with a fake of the narrow host:
// the framework's JSON turned into the page's rows, opening for the Browser
// the window presents, and a row's run switching to the tab or reopening the
// closed one and closing the panel only when that worked (Mac
// SearchTabsViewController.swift:243-251).

#include "client/tab_search_ui.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_port.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/pinned_tabs.h"
#include "client/tab_state.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_space_host.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;
constexpr int64_t kBrowser = 100;

// The framework's document (phi_framework_impl.cc SearchTabsDataJson): ids
// are written as doubles.
const char kFramework[] =
    "{\"openTabs\":["
    "{\"tabId\":12.0,\"windowId\":100.0,\"index\":0,\"title\":\"Docs\","
    "\"url\":\"http://127.0.0.1/d\",\"active\":true,\"hostWindow\":true,"
    "\"lastActiveText\":\"now\"},"
    "{\"tabId\":13,\"windowId\":200,\"index\":2,\"title\":\"Mail \\\"x\\\"\","
    "\"url\":\"http://127.0.0.1/m\",\"active\":false,\"hostWindow\":false,"
    "\"lastActiveText\":\"\"}],"
    "\"recentlyClosed\":["
    "{\"sessionId\":5.0,\"title\":\"Old\",\"url\":\"http://127.0.0.1/o\","
    "\"lastActiveText\":\"2 mins ago\"},"
    "{\"sessionId\":6,\"title\":\"Older\",\"url\":\"http://127.0.0.1/p\","
    "\"lastActiveText\":\"1 hour ago\"}]}";

const char kEntries[] =
    "[{\"active\":true,\"hostWindow\":true,\"index\":0,\"kind\":\"open\","
    "\"lastActiveText\":\"now\",\"tabId\":12,\"title\":\"Docs\","
    "\"url\":\"http://127.0.0.1/d\",\"windowId\":100},"
    "{\"active\":false,\"hostWindow\":false,\"index\":2,\"kind\":\"open\","
    "\"lastActiveText\":\"\",\"tabId\":13,\"title\":\"Mail \\\"x\\\"\","
    "\"url\":\"http://127.0.0.1/m\",\"windowId\":200},"
    "{\"kind\":\"closed\",\"lastActiveText\":\"2 mins ago\",\"sessionId\":5,"
    "\"title\":\"Old\",\"url\":\"http://127.0.0.1/o\"},"
    "{\"kind\":\"closed\",\"lastActiveText\":\"1 hour ago\",\"sessionId\":6,"
    "\"title\":\"Older\",\"url\":\"http://127.0.0.1/p\"}]";

// The open tabs, then the recently closed ones, both in the framework's order.
TEST(TabSearchEntriesJsonTest, TheTabsBecomeThePagesRows) {
  EXPECT_EQ(TabSearchEntriesJson(kFramework), kEntries);
  // With what each row's run does, by the item the page's choose names.
  TabSearchRuns runs;
  EXPECT_EQ(TabSearchEntriesJson(kFramework, &runs), kEntries);
  using Kind = TabSearchRun::Kind;
  EXPECT_EQ(runs, (TabSearchRuns{{"12", {Kind::kOpen, 12, "", 100}},
                                 {"13", {Kind::kOpen, 13, "", 200}},
                                 {"closed:5", {Kind::kClosed, 5, ""}},
                                 {"closed:6", {Kind::kClosed, 6, ""}}}));
}

// Mac SearchTabsChromiumProvider.swift:71-91: a row needs a tab id and a
// window id above 0; what else is missing takes Mac's default.
TEST(TabSearchEntriesJsonTest, BadRowsAreSkippedAndMissingMembersDefault) {
  const char json[] =
      "{\"openTabs\":["
      "{\"tabId\":0,\"windowId\":1},"
      "{\"tabId\":3,\"windowId\":-1},"
      "{\"tabId\":\"4\",\"windowId\":1},"
      "{\"windowId\":1},"
      "{\"tabId\":1.5,\"windowId\":1},"
      "{\"tabId\":2147483648,\"windowId\":1},"
      "7,"
      "{\"tabId\":9,\"windowId\":8}]}";
  EXPECT_EQ(TabSearchEntriesJson(json),
            "[{\"active\":false,\"hostWindow\":false,\"index\":0,"
            "\"kind\":\"open\",\"lastActiveText\":\"\",\"tabId\":9,"
            "\"title\":\"\",\"url\":\"about:blank\",\"windowId\":8}]");
}

// Mac SearchTabsChromiumProvider.swift:92-109: a closed entry needs a session
// id above 0; its title and address default to "".
TEST(TabSearchEntriesJsonTest, BadClosedEntriesAreSkipped) {
  const char json[] =
      "{\"recentlyClosed\":["
      "{\"sessionId\":0},"
      "{\"sessionId\":-4},"
      "{\"sessionId\":\"4\"},"
      "{\"title\":\"x\"},"
      "{\"sessionId\":1.5},"
      "{\"sessionId\":2147483648},"
      "7,"
      "{\"sessionId\":9}]}";
  TabSearchRuns runs;
  EXPECT_EQ(TabSearchEntriesJson(json, &runs),
            "[{\"kind\":\"closed\",\"lastActiveText\":\"\",\"sessionId\":9,"
            "\"title\":\"\",\"url\":\"\"}]");
  EXPECT_EQ(
      runs,
      (TabSearchRuns{{"closed:9", {TabSearchRun::Kind::kClosed, 9, ""}}}));
}

// The current Space's pinned tabs and bookmarks follow the framework's
// rows, each with its guid and what its row and icon need; their runs are by
// guid (Mac SearchTabsNativeProvider.swift:115-171, ids "pin:" and
// "bookmark:").
TEST(TabSearchEntriesJsonTest, PinnedTabsAndBookmarksFollowTheTabs) {
  PinnedBookmarksUi::SearchRow pin;
  pin.guid = "A";
  pin.title = "Alpha \"p\"";
  pin.url = "http://127.0.0.1/a";
  pin.tab = 21;
  pin.active = true;
  pin.favicon = 3;
  PinnedBookmarksUi::SearchRow mark;
  mark.bookmark = true;
  mark.guid = "m";
  mark.title = "Mark";
  mark.url = "http://127.0.0.1/m";
  mark.stored = 4000000000u;
  TabSearchRuns runs;
  EXPECT_EQ(
      TabSearchEntriesJson("{\"openTabs\":[{\"tabId\":9,\"windowId\":8}]}",
                           &runs, {pin, mark}),
      "[{\"active\":false,\"hostWindow\":false,\"index\":0,"
      "\"kind\":\"open\",\"lastActiveText\":\"\",\"tabId\":9,"
      "\"title\":\"\",\"url\":\"about:blank\",\"windowId\":8},"
      "{\"active\":true,\"favicon\":3,\"guid\":\"A\",\"kind\":\"pin\","
      "\"open\":true,\"stored\":0,\"tab\":21,"
      "\"title\":\"Alpha \\\"p\\\"\",\"url\":\"http://127.0.0.1/a\"},"
      "{\"active\":false,\"favicon\":0,\"guid\":\"m\","
      "\"kind\":\"bookmark\",\"open\":false,\"stored\":4000000000,"
      "\"tab\":0,\"title\":\"Mark\",\"url\":\"http://127.0.0.1/m\"}]");
  using Kind = TabSearchRun::Kind;
  EXPECT_EQ(runs, (TabSearchRuns{{"9", {Kind::kOpen, 9, "", 8}},
                                 {"pin:A", {Kind::kPin, 0, "A"}},
                                 {"bookmark:m", {Kind::kBookmark, 0, "m"}}}));
}

TEST(TabSearchEntriesJsonTest, UnreadableTextGivesNoRows) {
  EXPECT_EQ(TabSearchEntriesJson(""), "[]");
  EXPECT_EQ(TabSearchEntriesJson("{"), "[]");
  EXPECT_EQ(TabSearchEntriesJson("[]"), "[]");
  EXPECT_EQ(TabSearchEntriesJson("{\"openTabs\":3}"), "[]");
}

class TabSearchUiTest : public testing::Test {
 protected:
  TabSearchUiTest() : host_(&port_), sidebar_(host_), search_(host_, sidebar_) {
    host_.presented[kShell] = kBrowser;
    host_.tabs.search_json[kBrowser] = kFramework;
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
  }
  // What the page was told when tab search opened last.
  std::string Told() const {
    std::string last;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"kind\":\"tab_search\"") != std::string::npos) {
        last = post.json;
      }
    }
    return last;
  }
  // The id of the tab search opened last.
  uint32_t OpenedId() const { return OverlayId(Told()); }
  void Run(const std::string& tab) {
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"choose\",\"id\":" +
                    std::to_string(OpenedId()) + ",\"item\":\"" + tab + "\"}");
  }
  int Count(const std::string& call) const {
    int n = 0;
    for (const std::string& c : host_.tabs.calls) {
      n += c == call ? 1 : 0;
    }
    return n;
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  PinnedBookmarksUi sidebar_;
  TabSearchUi search_;
};

// It asks the framework once, for the Browser the window presents, and the
// page gets those rows and the command's key.
TEST_F(TabSearchUiTest, ItOpensWithThePresentedBrowsersTabs) {
  search_.Open(kShell);
  EXPECT_TRUE(search_.IsOpen(kShell));
  EXPECT_EQ(Count("searchtabs 100"), 1);
  TabSearchSpec spec;
  spec.hint = "Ctrl+Shift+A";
  spec.entries_json = kEntries;
  bool told = false;
  for (const auto& post : port_.posts) {
    told = told || post.json == MakeOverlayOpenTabSearch(OpenedId(), spec);
  }
  EXPECT_TRUE(told);
}

// From the head row's button it carries the button's box, so that the
// page hangs it under the button (Mac toggleSearchTabs(attachedTo:),
// SpaceSessionController+Actions.swift:239-241).
TEST_F(TabSearchUiTest, AnAnchorGoesToThePage) {
  search_.Open(kShell, OverlayRect{209, 8, 24, 24});
  ASSERT_TRUE(search_.IsOpen(kShell));
  TabSearchSpec spec;
  spec.hint = "Ctrl+Shift+A";
  spec.entries_json = kEntries;
  spec.anchor = OverlayRect{209, 8, 24, 24};
  EXPECT_EQ(Told(), MakeOverlayOpenTabSearch(OpenedId(), spec));
}

TEST_F(TabSearchUiTest, NothingOpensWithoutAPresentedBrowser) {
  host_.presented[kShell] = 0;
  search_.Open(kShell);
  EXPECT_FALSE(search_.IsOpen(kShell));
  search_.Open(99);
  EXPECT_FALSE(search_.IsOpen(99));
}

// A row's run activates its tab anywhere in the profile (the framework's
// ActivateSearchTab, STP:234-266) and closes the panel when that worked.
TEST_F(TabSearchUiTest, ARowsRunSwitchesToTheTabAndCloses) {
  search_.Open(kShell);
  Run("13");
  EXPECT_EQ(Count("activatesearch 13"), 1);
  EXPECT_FALSE(search_.IsOpen(kShell));
}

TEST_F(TabSearchUiTest, ItStaysWhenTheSwitchFails) {
  host_.tabs.actions_succeed = false;
  search_.Open(kShell);
  Run("13");
  EXPECT_EQ(Count("activatesearch 13"), 1);
  EXPECT_TRUE(search_.IsOpen(kShell));
}

// Only a row the page was given does anything.
TEST_F(TabSearchUiTest, ARowItWasNotGivenDoesNothing) {
  search_.Open(kShell);
  Run("77");
  Run("closed:77");
  Run("closed:12");
  Run("5");
  EXPECT_EQ(Count("activatesearch 77"), 0);
  EXPECT_EQ(Count("activatesearch 5"), 0);
  EXPECT_EQ(Count("openclosed 100 77"), 0);
  EXPECT_EQ(Count("openclosed 100 12"), 0);
  EXPECT_TRUE(search_.IsOpen(kShell));
}

// A closed row's run restores it into the Browser the Phi window presents
// (Mac SearchTabsActionExecutor.swift:47-48) and closes the panel when the
// framework accepted it.
TEST_F(TabSearchUiTest, AClosedRowsRunReopensItInThePresentedBrowserAndCloses) {
  search_.Open(kShell);
  Run("closed:6");
  EXPECT_EQ(Count("openclosed 100 6"), 1);
  EXPECT_EQ(Count("activatesearch 6"), 0);
  EXPECT_FALSE(search_.IsOpen(kShell));
}

// The Browser the window presents when the row runs.
TEST_F(TabSearchUiTest, AClosedRowGoesToTheBrowserPresentedNow) {
  search_.Open(kShell);
  host_.presented[kShell] = 300;
  Run("closed:5");
  EXPECT_EQ(Count("openclosed 300 5"), 1);
}

TEST_F(TabSearchUiTest, ItStaysWhenTheReopenFails) {
  host_.tabs.actions_succeed = false;
  search_.Open(kShell);
  Run("closed:5");
  EXPECT_EQ(Count("openclosed 100 5"), 1);
  EXPECT_TRUE(search_.IsOpen(kShell));
}

TEST_F(TabSearchUiTest, AClosedRowDoesNothingWithoutAPresentedBrowser) {
  search_.Open(kShell);
  host_.presented[kShell] = 0;
  Run("closed:5");
  EXPECT_EQ(Count("openclosed 0 5"), 0);
  EXPECT_TRUE(search_.IsOpen(kShell));
}

// The pinned tabs and the bookmarks of the Space the window presents,
// from the sidebar's own module, and a run of one is the sidebar's press.
class TabSearchSidebarTest : public TabSearchUiTest {
 protected:
  TabSearchSidebarTest() {
    host_.spaces[kShell] = {"S", "P"};
    host_.tabs.search_json[kBrowser] = "{}";
    spaces_.pins.records = {Record("A", "Alpha pinned", "http://127.0.0.1/a"),
                            Record("B", "Bravo pinned", "http://127.0.0.1/b")};
    BookmarkNode folder;
    folder.guid = "F";
    folder.title = "Folder";
    folder.folder = true;
    spaces_.bookmarks.trees["S"] = {
        Node("m1", "", "Mark one", "http://127.0.0.1/m1"), folder,
        Node("m2", "F", "Mark two", "http://127.0.0.1/m2")};
    sidebar_.EnsureModels(&spaces_);
    // A bound to the active tab, which shows another page now; m2 (in a
    // folded folder) bound to a background tab.
    host_.raw_tabs[kShell] = {Tab(21, "http://127.0.0.1/a2", "A", true),
                              Tab(22, "http://127.0.0.1/m2", "m2", false),
                              Tab(23, "http://127.0.0.1/x", "", false)};
    Pass();
  }
  static PinRecord Record(const char* guid,
                          const char* title,
                          const char* url) {
    PinRecord record;
    record.guid = guid;
    record.title = title;
    record.url = url;
    return record;
  }
  static BookmarkNode Node(const char* guid,
                           const char* parent,
                           const char* title,
                           const char* url) {
    BookmarkNode node;
    node.guid = guid;
    node.parent = parent;
    node.title = title;
    node.url = url;
    return node;
  }
  static TabItem Tab(int id, const char* url, const char* tag, bool active) {
    TabItem tab;
    tab.id = id;
    tab.url = url;
    tab.title = std::string("live ") + url;
    tab.tag = tag;
    tab.active = active;
    tab.favicon = active ? 5 : 0;
    return tab;
  }
  // The controller's pass, which keeps what the sidebar shows.
  void Pass() {
    const PinnedBookmarksUi::Pass pass =
        sidebar_.ViewTabs(kShell, host_.raw_tabs[kShell]);
    sidebar_.KeepViews(pass);
  }
  FakeSpaceSource spaces_;
};

// Mac SearchTabsNativeProvider.swift:90-171, 216-264: the pinned cells in
// their order, then every bookmark that is not a folder, folded ones too, in
// the store's order. A pinned row has the record's title and saved address
// (Mac storedTitle, pinnedUrl); open and active as its bound tab says.
TEST_F(TabSearchSidebarTest, TheRowsAreTheSidebarsCellsAndBookmarks) {
  const std::vector<PinnedBookmarksUi::SearchRow> rows =
      sidebar_.SearchRows(kShell);
  ASSERT_EQ(rows.size(), 4u);
  EXPECT_FALSE(rows[0].bookmark);
  EXPECT_EQ(rows[0].guid, "A");
  EXPECT_EQ(rows[0].title, "Alpha pinned");
  EXPECT_EQ(rows[0].url, "http://127.0.0.1/a");
  EXPECT_EQ(rows[0].tab, 21);
  EXPECT_TRUE(rows[0].active);
  EXPECT_EQ(rows[0].favicon, 5u);
  EXPECT_EQ(rows[1].guid, "B");
  EXPECT_EQ(rows[1].tab, 0);
  EXPECT_FALSE(rows[1].active);
  EXPECT_TRUE(rows[2].bookmark);
  EXPECT_EQ(rows[2].guid, "m1");
  EXPECT_EQ(rows[2].title, "Mark one");
  EXPECT_EQ(rows[2].url, "http://127.0.0.1/m1");
  EXPECT_EQ(rows[2].tab, 0);
  EXPECT_TRUE(rows[3].bookmark);
  EXPECT_EQ(rows[3].guid, "m2");
  EXPECT_EQ(rows[3].tab, 22);
  EXPECT_FALSE(rows[3].active);
}

// Mac :216-226: the tab's title and address only when the record has none.
TEST_F(TabSearchSidebarTest, APinnedRowFallsBackToItsTab) {
  spaces_.pins.records[0].title = "";
  spaces_.pins.records[0].url = "";
  Pass();
  const std::vector<PinnedBookmarksUi::SearchRow> rows =
      sidebar_.SearchRows(kShell);
  ASSERT_FALSE(rows.empty());
  EXPECT_EQ(rows[0].title, "live http://127.0.0.1/a2");
  EXPECT_EQ(rows[0].url, "http://127.0.0.1/a2");
}

// Mac :77-80; Linux ShowsPinsAndBookmarks (an Incognito or agent Space).
TEST_F(TabSearchSidebarTest, NoneWhereTheWindowShowsNoPinnedTabsAndBookmarks) {
  host_.shows_no_pins.insert(kShell);
  Pass();
  EXPECT_TRUE(sidebar_.SearchRows(kShell).empty());
  search_.Open(kShell);
  EXPECT_EQ(Told().find("\\\"pin\\\""), std::string::npos);
  EXPECT_EQ(Told().find("\\\"bookmark\\\""), std::string::npos);
}

TEST_F(TabSearchSidebarTest, ThePageGetsTheRows) {
  search_.Open(kShell);
  const std::string told = Told();
  EXPECT_NE(told.find("\\\"guid\\\":\\\"A\\\""), std::string::npos) << told;
  EXPECT_NE(told.find("\\\"guid\\\":\\\"m2\\\""), std::string::npos) << told;
}

// Mac SearchTabsActionExecutor.swift:50-51, 76-87: a pinned row's run is the
// press on its cell (PinnedActions::Click for the presented Browser): an open
// one is activated; then the panel closes (SearchTabsViewController.swift:
// 243-251).
TEST_F(TabSearchSidebarTest, APinnedRowsRunIsThePressOnItsCell) {
  search_.Open(kShell);
  Run("pin:A");
  EXPECT_EQ(Count("activate 100 21"), 1);
  EXPECT_FALSE(search_.IsOpen(kShell));
  // A closed one opens its saved address and binds the new tab.
  search_.Open(kShell);
  Run("pin:B");
  EXPECT_EQ(Count("open 100 http://127.0.0.1/b"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("tag 100"), 1);
  EXPECT_FALSE(search_.IsOpen(kShell));
}

// Mac SearchTabsActionExecutor.swift:52-57: a bookmark row's run is the press
// on the bookmark (BookmarkActions::Click), also for one in a folded folder.
TEST_F(TabSearchSidebarTest, ABookmarkRowsRunIsThePressOnTheBookmark) {
  search_.Open(kShell);
  Run("bookmark:m2");
  EXPECT_EQ(Count("activate 100 22"), 1);
  EXPECT_FALSE(search_.IsOpen(kShell));
  search_.Open(kShell);
  Run("bookmark:m1");
  EXPECT_EQ(Count("open 100 http://127.0.0.1/m1"), 1);
  EXPECT_FALSE(search_.IsOpen(kShell));
}

// Mac SearchTabsActionExecutor.swift:53-55, 81-83: looked up again at the
// run; a record that went does nothing and the panel stays.
TEST_F(TabSearchSidebarTest, ARecordThatWentDoesNothingAndThePanelStays) {
  search_.Open(kShell);
  spaces_.pins.records.erase(spaces_.pins.records.begin());
  spaces_.bookmarks.trees["S"].erase(spaces_.bookmarks.trees["S"].begin());
  Pass();
  Run("pin:A");
  Run("bookmark:m1");
  EXPECT_TRUE(search_.IsOpen(kShell));
  EXPECT_EQ(Count("activate 100 21"), 0);
  EXPECT_EQ(Count("open 100 http://127.0.0.1/a"), 0);
  EXPECT_EQ(Count("open 100 http://127.0.0.1/m1"), 0);
}

// The store is asked at the run, not the cells of the last pass: a record
// deleted before the sidebar was refreshed does nothing and the panel stays.
TEST_F(TabSearchSidebarTest, APinGoneFromTheStoreBeforeARefreshKeepsThePanel) {
  search_.Open(kShell);
  spaces_.pins.records.erase(spaces_.pins.records.begin() + 1);
  Run("pin:B");
  EXPECT_TRUE(search_.IsOpen(kShell));
  EXPECT_EQ(Count("open 100 http://127.0.0.1/b"), 0);
}

// Only a guid the page was given, of the kind it was given as.
TEST_F(TabSearchSidebarTest, AGuidItWasNotGivenDoesNothing) {
  search_.Open(kShell);
  const size_t calls = host_.tabs.calls.size();
  Run("pin:m1");
  Run("bookmark:A");
  Run("pin:F");
  Run("bookmark:F");
  Run("pin:Z");
  EXPECT_TRUE(search_.IsOpen(kShell));
  EXPECT_EQ(host_.tabs.calls.size(), calls);
  EXPECT_TRUE(spaces_.bookmarks.calls.empty());
}

// Whether an open tab's row can be closed is the client's to say. The
// page is given "closable":true on such a row only.
TEST(TabSearchEntriesJsonTest, ClosableRowsCarryTheFlagAndTheirRunsKnowIt) {
  TabSearchRuns runs;
  const std::string json = TabSearchEntriesJson(
      kFramework, &runs, {},
      [](int64_t window, int32_t tab) { return window == 200 && tab == 13; });
  EXPECT_NE(json.find("\"closable\":true,\"hostWindow\":false"),
            std::string::npos);
  EXPECT_EQ(json.find("\"closable\":true"), json.rfind("\"closable\":true"));
  EXPECT_TRUE(runs.at("13").closable);
  EXPECT_FALSE(runs.at("12").closable);
  EXPECT_EQ(runs.at("13").window, 200);
  // A closed entry has neither.
  EXPECT_FALSE(runs.at("closed:5").closable);
}

// Closing a row of the open tabs section (Mac SearchTabsActionExecutor.
// swift:63-74, SearchTabsModels.swift:134-142). The row is closable when its
// tab is found in the snapshot of its own Browser and is not a pane of a
// split; Phi never pins a tab in Chromium, so a tab bound to a pinned cell or
// a bookmark is closable like any other.
class TabSearchCloseTest : public TabSearchUiTest {
 protected:
  TabSearchCloseTest() {
    host_.tabs.search_json[kBrowser] =
        "{\"openTabs\":["
        "{\"tabId\":12,\"windowId\":100,\"title\":\"Plain\"},"
        "{\"tabId\":13,\"windowId\":200,\"title\":\"Other\"},"
        "{\"tabId\":14,\"windowId\":100,\"title\":\"Pane\"},"
        "{\"tabId\":15,\"windowId\":100,\"title\":\"Bound\"},"
        "{\"tabId\":16,\"windowId\":300,\"title\":\"Unknown Browser\"},"
        "{\"tabId\":17,\"windowId\":100,\"title\":\"Not in snapshot\"}],"
        "\"recentlyClosed\":[{\"sessionId\":5,\"title\":\"Old\"}]}";
    host_.tabs.windows[100].items = {Tab(12, ""), Tab(14, "", "split-1"),
                                     Tab(15, "pin-guid")};
    host_.tabs.windows[200].items = {Tab(13, "")};
    host_.presented[8] = 200;
    host_.attached[200] = 8;
  }
  static TabItem Tab(int id, const char* tag, const char* split = "") {
    TabItem tab;
    tab.id = id;
    tab.tag = tag;
    tab.split_id = split;
    return tab;
  }
  void Close(const std::string& item) {
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"tab_search_close\",\"id\":" +
                    std::to_string(OpenedId()) + ",\"item\":\"" + item + "\"}");
  }
  // The "tab_search_closed" messages the page got.
  std::vector<std::string> Answers() const {
    std::vector<std::string> out;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"type\":\"tab_search_closed\"") !=
          std::string::npos) {
        out.push_back(post.json);
      }
    }
    return out;
  }
  bool Closable(const std::string& id) const {
    const std::string told = Told();
    const auto at = told.find("\\\"tabId\\\":" + id + ",");
    if (at == std::string::npos) {
      return false;
    }
    const auto start = told.rfind('{', at);
    return told.substr(start, at - start).find("closable\\\":true") !=
           std::string::npos;
  }
};

TEST_F(TabSearchCloseTest, ClosableIsReadFromTheTabsOwnBrowser) {
  search_.Open(kShell);
  EXPECT_TRUE(Closable("12"));   // a normal tab
  EXPECT_TRUE(Closable("13"));   // a tab of another Phi window
  EXPECT_FALSE(Closable("14"));  // a pane of a split
  EXPECT_TRUE(Closable("15"));   // bound to a pinned record: Mac closes it
  EXPECT_FALSE(Closable("16"));  // its Browser is unknown
  EXPECT_FALSE(Closable("17"));  // not in its Browser's snapshot
}

TEST_F(TabSearchCloseTest,
       PressingCloseClosesThatTabInItsBrowserAndTellsThePage) {
  search_.Open(kShell);
  Close("13");
  EXPECT_EQ(Count("close 200 13"), 1);
  EXPECT_EQ(Count("activatesearch 13"), 0);
  ASSERT_EQ(Answers().size(), 1u);
  EXPECT_EQ(Answers()[0], MakeOverlayTabSearchClosed(OpenedId(), "13"));
  EXPECT_TRUE(search_.IsOpen(kShell));
}

TEST_F(TabSearchCloseTest, OnlyAClosableRowTheClientSentIsClosed) {
  search_.Open(kShell);
  Close("14");        // a pane of a split
  Close("16");        // unknown Browser
  Close("17");        // not in the snapshot
  Close("77");        // never sent
  Close("closed:5");  // another kind
  Close("pin:A");
  EXPECT_EQ(Count("close 100 14"), 0);
  EXPECT_EQ(Count("close 300 16"), 0);
  EXPECT_EQ(Count("close 100 17"), 0);
  for (const std::string& call : host_.tabs.calls) {
    EXPECT_NE(call.rfind("close ", 0), 0u) << call;
  }
  EXPECT_TRUE(Answers().empty());
}

// Looked up again at the press: a tab that went, or became a pane of a split,
// in the meantime is not closed and the row stays.
TEST_F(TabSearchCloseTest, ATabGoneOrSplitMeanwhileIsNotClosed) {
  search_.Open(kShell);
  host_.tabs.windows[100].items = {Tab(12, "", "split-2")};
  Close("12");
  host_.tabs.windows[200].items.clear();
  Close("13");
  EXPECT_EQ(Count("close 100 12"), 0);
  EXPECT_EQ(Count("close 200 13"), 0);
  EXPECT_TRUE(Answers().empty());
  EXPECT_TRUE(search_.IsOpen(kShell));
}

TEST_F(TabSearchCloseTest, ARefusedCloseKeepsTheRow) {
  host_.tabs.actions_succeed = false;
  search_.Open(kShell);
  Close("12");
  EXPECT_EQ(Count("close 100 12"), 1);
  EXPECT_TRUE(Answers().empty());
  EXPECT_TRUE(search_.IsOpen(kShell));
}

// Mac Tab.swift:765-773: a tab of an agent Space the agent controls is not
// closed by the user. Mac then removes the row although the tab stays; here
// the row stays too (a Linux choice).
TEST_F(TabSearchCloseTest, ATabOfAnAgentLockedWindowIsNotClosed) {
  host_.agent_locked.insert(8);
  search_.Open(kShell);
  Close("13");
  EXPECT_EQ(Count("close 200 13"), 0);
  EXPECT_TRUE(Answers().empty());
  // The tabs of the window that is not locked still close.
  Close("12");
  EXPECT_EQ(Count("close 100 12"), 1);
}

}  // namespace
}  // namespace phi_client
