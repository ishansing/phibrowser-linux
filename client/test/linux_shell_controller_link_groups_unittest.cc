// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell controller's OnUserOpenedLinkTab (Mac
// BrowserState.swift:3783-3897): the setting, the window kinds, and that the
// tab list the controller shows decides pinned openers from normal ones.

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/pinned_tabs.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;

class LinkGroupsTest : public IncognitoSpaceTest {
 protected:
  // A link of tab 1 opened as tab 2 (ThreeTabs: ids 1 to 3, all normal).
  void Link(int64_t window) {
    controller_.OnUserOpenedLinkTab(window, 2, 1, "");
  }
  // A record for tab 1: tagged with it (Starts), the tab leaves the normal
  // list, which is then 2, 3.
  void PinTabOne() {
    PinRecord record;
    record.guid = "P";
    record.url = "https://t1/";
    record.title = "Saved";
    source_.pins.records = {record};
  }
  void Starts() {
    Start();
    tabs_.windows[100].items[0].tag = "P";
    ViewOf view(100, tabs_.windows[100]);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kBulk);
    host_.RunTasks();
    tabs_.calls.clear();
  }
  // A link of that tab, opened as tab 3.
  void LinkOfPin() { controller_.OnUserOpenedLinkTab(100, 3, 1, ""); }
  // The calls that change the window.
  std::vector<std::string> Acts() const {
    std::vector<std::string> acts;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("place ", 0) == 0 || call.rfind("after ", 0) == 0 ||
          call.rfind("group", 0) == 0) {
        acts.push_back(call);
      }
    }
    return acts;
  }
};

TEST_F(LinkGroupsTest, SettingOffCallsNothing) {
  Start();
  tabs_.calls.clear();
  Link(100);
  EXPECT_TRUE(tabs_.calls.empty());
}

TEST_F(LinkGroupsTest, SettingOnGroupsTheOpenerAndTheNewTabInASpace) {
  Start();
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.calls.clear();
  Link(100);
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"group_of 100 1,2",
                                                   "group_rename 100 g1 T1"}));
}

TEST_F(LinkGroupsTest, AWindowThatIsNotPresentedCallsNothing) {
  Start();
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.calls.clear();
  Link(555);
  EXPECT_TRUE(tabs_.calls.empty());
}

TEST_F(LinkGroupsTest, AnIncognitoSpaceGroupsToo) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.calls.clear();
  Link(200);
  EXPECT_EQ(tabs_.calls.front(), "group_of 200 1,2");
}

// A link of a pinned tab is placed as Mac places it, grouping
// on or off (NativeTabDecisionEngine.swift:411-421, :515-526).
TEST_F(LinkGroupsTest, ALinkOfAPinnedTabIsPlacedWithTheSettingOffToo) {
  PinTabOne();
  Starts();
  LinkOfPin();
  EXPECT_EQ(Acts(), std::vector<std::string>{"place 100 3 2"});
}

TEST_F(LinkGroupsTest, ALinkOfAPinnedTabIsPlacedBeforeItIsGrouped) {
  PinTabOne();
  Starts();
  controller_.SetGroupTabsOpenedFromLinks(true);
  LinkOfPin();
  EXPECT_EQ(Acts(), (std::vector<std::string>{"place 100 3 2", "group_of 100 3",
                                              "group_rename 100 g1 T1"}));
}

// A placement the framework refuses changes nothing else: the tab is grouped
// where it is (Mac groups it "where the tab already landed",
// BrowserState.swift:3838-3866).
TEST_F(LinkGroupsTest, ARefusedPlacementStillGroups) {
  PinTabOne();
  Starts();
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.places_succeed = false;
  LinkOfPin();
  EXPECT_EQ(Acts(), (std::vector<std::string>{"place 100 3 2", "group_of 100 3",
                                              "group_rename 100 g1 T1"}));
}

// The placement call may bring the next snapshot before it returns: the
// grouping reads that one (here: tab 3 is in a group by then).
TEST_F(LinkGroupsTest, TheGroupingReadsWhatThePlacementCallBrought) {
  PinTabOne();
  Starts();
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.on_call = [this](const std::string& call) {
    if (call.rfind("place ", 0) != 0) {
      return;
    }
    tabs_.windows[100].items[2].group_id = "g9";
    ViewOf view(100, tabs_.windows[100]);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kBulk);
  };
  LinkOfPin();
  EXPECT_EQ(Acts(), std::vector<std::string>{"place 100 3 2"});
}

// Whatever "Open new tabs" says (the Mac's "At the top" is for typed tabs).
TEST_F(LinkGroupsTest, ALinkOfAPinnedTabIsPlacedWithNewTabsAtTheTopToo) {
  PinTabOne();
  Starts();
  controller_.SetNewTabsAtTop(true);
  tabs_.calls.clear();
  LinkOfPin();
  EXPECT_EQ(Acts(), std::vector<std::string>{"place 100 3 2"});
}

TEST_F(LinkGroupsTest, ALinkOfAnOrdinaryTabIsNotPlaced) {
  PinTabOne();
  Starts();
  controller_.OnUserOpenedLinkTab(100, 3, 2, "");
  EXPECT_TRUE(Acts().empty());
}

// An Incognito Space shows no pinned tabs (Mac hiddenOpenerTabIds is empty
// there, BrowserState.swift:5846-5847): every tab is in the normal list.
TEST_F(LinkGroupsTest, ALinkInAnIncognitoSpaceIsNotPlaced) {
  PinTabOne();
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  tabs_.windows[200].items[0].tag = "P";
  ViewOf view(200, tabs_.windows[200]);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  tabs_.calls.clear();
  controller_.OnUserOpenedLinkTab(200, 3, 1, "");
  EXPECT_TRUE(Acts().empty());
}

}  // namespace
}  // namespace phi_client
