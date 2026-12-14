// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Open new tabs" (Mac PhiPreferences newTabsAtTop,
// default false). The shell pages learn the choice as the slice
// `new_tabs_at_top`; with "At the top" a new tab the user opens as an
// ordinary one is placed before the first tab of the normal list
// (BrowserState.swift:5452-5466, placeOrdinaryNewTabAtStart :5504-5529,
// PlaceNewTabBefore phi_framework_api.h:1884-1896); with "At the bottom" it
// is appended as Chromium does, with no placement call.

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_tabs.h"
#include "client/tab_state.h"
#include "client/test/fake_shell_host.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kCtrl;
using phi_framework::ShellId;

constexpr int32_t kVkT = 0x54;

PinRecord Pin(const char* guid, const char* url) {
  PinRecord record;
  record.guid = guid;
  record.url = url;
  record.title = "Saved";
  return record;
}

class NewTabPositionTest : public IncognitoSpaceTest {
 protected:
  NewTabPositionTest() {
    // The framework appends a tab it opens to the end of the strip, active
    // (OpenTab), before the call returns.
    tabs_.on_call = [this](const std::string& call) {
      if (call.rfind("open ", 0) != 0 || !tabs_.actions_succeed) {
        return;
      }
      const int64_t window = std::stoll(call.substr(5));
      TabItem tab;
      tab.id = tabs_.next_opened;
      tab.title = "New Tab";
      tab.active = true;
      for (TabItem& item : tabs_.windows[window].items) {
        item.active = false;
      }
      tabs_.windows[window].items.push_back(tab);
    };
  }

  // The backend calls after the start, without the reads.
  std::vector<std::string> Acts() const {
    std::vector<std::string> acts;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot ", 0) != 0 && call.rfind("favicon", 0) != 0 &&
          call.rfind("searchtabs", 0) != 0 && call.rfind("favurl", 0) != 0) {
        acts.push_back(call);
      }
    }
    return acts;
  }
  void Forget() {
    tabs_.calls.clear();
    commands_.calls.clear();
  }
  void CtrlT(ShellId shell, int64_t window) { Key(shell, window, kVkT, kCtrl); }
  std::vector<std::string> PostsTo(ShellId shell) const {
    std::vector<std::string> posts;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell) {
        posts.push_back(Canonical(post.json));
      }
    }
    return posts;
  }
};

// --- The placement -----------------------------------------------------------

TEST_F(NewTabPositionTest, ByDefaultCtrlTAppendsWithNoPlacement) {
  const ShellId shell = Start();
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(commands_.calls, std::vector<std::string>{"new_tab 100 ''"});
  EXPECT_EQ(tabs_.CountCalls("place "), 0);
}

TEST_F(NewTabPositionTest, AtTheTopCtrlTPlacesTheTabBeforeTheFirstNormalTab) {
  // Tab 1 is a pinned tab's, tab 3 a bookmark's: the normal list is 2 only.
  source_.pins.records = {Pin("P", "https://t1/")};
  source_.bookmarks.Tree("default-space") = {};
  const ShellId shell = Start();
  tabs_.windows[100].items[0].tag = "P";
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlT(shell, 100);
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(Acts(),
            (std::vector<std::string>{"open 100 ", "place 100 9000 2"}));
}

TEST_F(NewTabPositionTest, TheAnchorSkipsBookmarkTabsBeforeIt) {
  BookmarkNode mark;
  mark.guid = "m";
  mark.url = "https://t1/";
  mark.title = "Mark";
  source_.bookmarks.Tree("default-space") = {mark};
  const ShellId shell = Start();
  tabs_.windows[100].items[0].tag = "m";
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(tabs_.CountCalls("place 100 9000 2"), 1);
}

TEST_F(NewTabPositionTest, AtTheTopTheNewTabRowPlacesItToo) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  Forget();
  Page(shell, R"({"v":1,"type":"tab_new"})");
  EXPECT_EQ(Acts(),
            (std::vector<std::string>{"open 100 ", "place 100 9000 1"}));
}

TEST_F(NewTabPositionTest, AtTheTopTheAreaMenusNewTabPlacesItToo) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  Forget();
  OpenAreaMenu(shell);
  ChooseIn(shell, "new_tab");
  EXPECT_EQ(tabs_.CountCalls("place 100 9000 1"), 1);
}

TEST_F(NewTabPositionTest, AtTheBottomAgainCtrlTAppendsWithNoPlacement) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  controller_.SetNewTabsAtTop(false);
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(commands_.calls, std::vector<std::string>{"new_tab 100 ''"});
  EXPECT_EQ(tabs_.CountCalls("place "), 0);
}

TEST_F(NewTabPositionTest, AnOnlyNormalTabIsAlreadyFirst) {
  const ShellId shell = Start();
  source_.pins.records = {Pin("P1", "https://t1/"), Pin("P2", "https://two/"),
                          Pin("P3", "https://t3/")};
  for (TabItem& item : tabs_.windows[100].items) {
    item.tag = "P" + std::to_string(item.id);
  }
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(Acts(), std::vector<std::string>{"open 100 "});
}

TEST_F(NewTabPositionTest, ARefusedPlacementChangesNothingElse) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  tabs_.places_succeed = false;
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(Acts(),
            (std::vector<std::string>{"open 100 ", "place 100 9000 1"}));
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(NewTabPositionTest, ATabThatCouldNotBeOpenedIsNotPlaced) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  tabs_.actions_succeed = false;
  Forget();
  CtrlT(shell, 100);
  EXPECT_EQ(Acts(), std::vector<std::string>{"open 100 "});
}

TEST_F(NewTabPositionTest, OtherNewTabsAreNotPlaced) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  Forget();
  // A tab opened by a link arrives from the framework (Chromium's
  // placement).
  TabsSnapshot linked = tabs_.windows[100];
  TabItem link;
  link.id = 77;
  link.title = "Linked";
  linked.items.insert(linked.items.begin() + 1, link);
  tabs_.windows[100] = linked;
  ViewOf view(100, linked);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  // A duplicate (the tab menu's Duplicate).
  Page(shell, R"({"v":1,"type":"tab_menu","id":3,"x":30,"y":40})");
  ChooseIn(shell, "duplicate");
  EXPECT_EQ(tabs_.CountCalls("open 100 https://t3/"), 1);
  EXPECT_EQ(tabs_.CountCalls("place "), 0);
}

// The same rule in an Incognito Space and an Incognito window.
TEST_F(NewTabPositionTest, AnIncognitoSpacePlacesTheTabToo) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlT(shell, 200);
  EXPECT_EQ(tabs_.CountCalls("place 200 9000 1"), 1);
}

TEST_F(NewTabPositionTest, AnIncognitoWindowPlacesTheTabToo) {
  Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  host_.RunTasks();
  controller_.OnShellPageReady(incognito);
  host_.RunTasks();
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlT(incognito, 300);
  EXPECT_EQ(tabs_.CountCalls("place 300 9000 1"), 1);
}

// --- The slice
// -----------------------------------------------------------------

constexpr char kTop[] =
    R"({"v":1,"type":"state","state":{"new_tabs_at_top":true}})";

TEST_F(NewTabPositionTest, AChangeIsOneSliceToEveryWindow) {
  const ShellId a = Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(b, 0);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  host_.posts.clear();
  controller_.SetNewTabsAtTop(true);
  EXPECT_EQ(PostsTo(a), CanonicalAll({kTop}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({kTop}));
  host_.posts.clear();
  controller_.SetNewTabsAtTop(true);
  EXPECT_TRUE(host_.posts.empty());
  controller_.SetNewTabsAtTop(false);
  EXPECT_EQ(
      PostsTo(a),
      CanonicalAll(
          {R"({"v":1,"type":"state","state":{"new_tabs_at_top":false}})"}));
}

TEST_F(NewTabPositionTest, TheFullStateCarriesTheChoiceOnceKnown) {
  const ShellId a = Start();
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  ASSERT_FALSE(PostsTo(a).empty());
  EXPECT_EQ(PostsTo(a)[0].find("new_tabs_at_top"), std::string::npos);
  controller_.SetNewTabsAtTop(false);  // Mac's default: nothing to send.
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  EXPECT_NE(PostsTo(a)[0].find(R"("new_tabs_at_top":false)"), std::string::npos)
      << PostsTo(a)[0];
  controller_.SetNewTabsAtTop(true);
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  EXPECT_NE(PostsTo(a)[0].find(R"("new_tabs_at_top":true)"), std::string::npos)
      << PostsTo(a)[0];
  EXPECT_TRUE(controller_.NewTabsAtTop());
}

}  // namespace
}  // namespace phi_client
