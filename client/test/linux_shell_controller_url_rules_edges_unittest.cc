// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The edges of a silent Space URL rule: the routing table
// follows the Spaces and the shown Incognito Space (Mac
// pushRoutingTableToChromium's callers, SpaceManager.swift:7906-7914); a
// hit for the generic Incognito target is resolved (:8772-8784); nothing is
// dropped once the framework cancelled the navigation (:8145-8160); a
// stranded new tab the hit came from is reset (:8113-8117, :8273-8292).
// Driven through the controller's public interface with the fake framework.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {
namespace {

constexpr char kUrl[] = "http://localhost:8123/page?name=hit";
constexpr char kIncognitoTarget[] = "space.incognito";

UrlRule Rule(const std::string& space, const std::string& host) {
  UrlRule rule;
  rule.id = "r-" + host;
  rule.space_id = space;
  rule.host = host;
  return rule;
}

// Tab 1 of the window is a new tab the hit was typed into; tab 2 a page.
TabsSnapshot NewTabActive(const char* url = "chrome://newtab/") {
  TabsSnapshot snapshot;
  TabItem fresh;
  fresh.id = 1;
  fresh.title = "New Tab";
  fresh.url = url;
  fresh.active = true;
  TabItem page;
  page.id = 2;
  page.title = "P";
  page.url = "https://p/";
  snapshot.items = {fresh, page};
  return snapshot;
}

// Tab 1 is a tab a link was just opened in: it shows the link, still
// loading, with nothing committed yet.
TabsSnapshot LinkLoadingActive() {
  TabsSnapshot snapshot = NewTabActive("");
  snapshot.items[0].title = "";
  snapshot.items[0].visible_url = "http://127.0.0.1:8123/page?name=first";
  snapshot.items[0].loading = true;
  return snapshot;
}

// Tab 1 is a new tab as the framework reports one: a New Tab page shown,
// `committed` as its committed address ("" before the page commits).
TabsSnapshot NewTabShown(const char* committed) {
  TabsSnapshot snapshot = NewTabActive(committed);
  snapshot.items[0].visible_url = "chrome://newtab/";
  return snapshot;
}

class UrlRuleEdgesTest : public IncognitoSpaceTest {
 protected:
  UrlRuleEdgesTest() {
    source_.url_rules.rules = {Rule("s2", "localhost"),
                               Rule(kIncognitoTarget, "incog.localhost")};
    // The store is set again with its rules in, as the delegate sets it
    // once (the base fixture set it with none).
    controller_.SetSpaces(&source_, &instances_);
  }
  // The last table pushed, parsed.
  base::DictValue LastTable() {
    if (instances_.routing_tables.empty()) {
      ADD_FAILURE() << "no table pushed";
      return base::DictValue();
    }
    std::optional<base::Value> value = base::JSONReader::Read(
        instances_.routing_tables.back(), base::JSON_PARSE_RFC);
    return value && value->is_dict() ? std::move(*value).TakeDict()
                                     : base::DictValue();
  }
  // The window the last table aliases the generic Incognito target to, 0
  // for none.
  int64_t Alias() {
    const base::DictValue table = LastTable();
    const base::DictValue* windows = table.FindDict("spaceWindows");
    const std::optional<double> window =
        windows ? windows->FindDouble(kIncognitoTarget) : std::nullopt;
    return window ? static_cast<int64_t>(*window) : 0;
  }
  bool Pushes(const std::string& host) {
    return instances_.routing_tables.back().find("\"host\":\"" + host + "\"") !=
           std::string::npos;
  }
  void Hit(const std::string& space, int64_t source) {
    controller_.RouteUrlToSpace(space, kUrl, source);
    host_.RunTasks();
  }
  std::vector<std::string> Opens() const {
    std::vector<std::string> opens;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open", 0) == 0 || call.rfind("navigate", 0) == 0 ||
          call.rfind("inplace", 0) == 0) {
        opens.push_back(call);
      }
    }
    return opens;
  }
  static std::string OpenIn(int64_t window) {
    return "open_bypass " + std::to_string(window) + " " + kUrl;
  }
};

// --- The table follows the Spaces ------------------------------------------

// Mac reloads the rules after a Space's cascade delete (SpaceManager.swift:
// 6795-6799): a rule of a deleted Space stops matching at once.
TEST_F(UrlRuleEdgesTest, ADeletedSpacesRulesAreNoLongerPushed) {
  Start();
  ASSERT_TRUE(Pushes("localhost"));
  controller_.DeleteSpaceForSettings("s2");
  host_.RunTasks();
  EXPECT_FALSE(Pushes("localhost"));
  EXPECT_TRUE(Pushes("incog.localhost"));
}

// A Space that appears re-arms its rules (Mac handleSpacesUpdate reloads
// when the set of Spaces changes, :9117-9122).
TEST_F(UrlRuleEdgesTest, ANewSpacesRulesArePushed) {
  source_.url_rules.rules.push_back(Rule("new-1", "fresh.localhost"));
  Start();
  ASSERT_FALSE(Pushes("fresh.localhost"));
  ASSERT_TRUE(controller_.CreateSpaceForSettings(
      "Fresh", "Default", "phi:phi-icon-mail", "mint", "#8AE25A"));
  host_.RunTasks();
  EXPECT_TRUE(Pushes("fresh.localhost"));
}

// The generic Incognito target's rules are pushed (Mac :7896-7903).
TEST_F(UrlRuleEdgesTest, TheIncognitoTargetsRulesArePushed) {
  Start();
  EXPECT_TRUE(Pushes("incog.localhost"));
  EXPECT_EQ(0, Alias()) << "no Incognito Space is shown";
}

// The alias follows the shown Incognito Space (Mac currentSpaceWindowMap
// :8305-8325, re-pushed when a slot's visible window changes, :9478-9483,
// and when one is made or removed, :8756, :8858): its Browser once it is
// shown, none once the window shows another Space or it is closed.
TEST_F(UrlRuleEdgesTest, TheAliasFollowsTheShownIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  EXPECT_EQ(0, Alias()) << "its Browser is not there yet";
  Arrives(200);
  EXPECT_EQ(200, Alias());
  Key(first_, 200, kVk1, kCtrl);  // Back to the default Space: swapped out.
  EXPECT_EQ(0, Alias());
  Key(first_, 100, kVk1 + 3, kCtrl);  // Shown again.
  EXPECT_EQ(200, Alias());
  // Closed by the tab area's row, with no question asked.
  controller_.SetCloseIncognitoWarning([] { return true; }, [] {});
  OpenAreaMenu(first_);
  ChooseIn(first_, "close_incognito_space");
  ASSERT_NE(CurrentOf(first_), kFirst);
  EXPECT_EQ(0, Alias());
}

// Only the first Incognito Space in strip order is aliased; shown by no
// window, the id stays out (Mac :8318-8323).
TEST_F(UrlRuleEdgesTest, OnlyTheFirstIncognitoSpaceIsAliased) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  EXPECT_EQ(0, Alias()) << "the first one is not shown";
  Key(first_, 250, kVk1 + 3, kCtrl);  // The first one.
  EXPECT_EQ(200, Alias());
}

// Two Phi windows show the first Incognito Space: the window used last wins
// (Mac takes the key slot first, :8310-8316; re-pushed when it becomes key,
// :5896-5901).
TEST_F(UrlRuleEdgesTest, TheWindowUsedLastWinsTheAlias) {
  Start();
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(second, 300, kVk1 + 3, kCtrl);
  Arrives(400);
  controller_.OnShellActivated(second);
  host_.RunTasks();
  EXPECT_EQ(400, Alias());
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  EXPECT_EQ(200, Alias());
}

// The only window that shows it closes while another keeps its Browser
// hidden (so the Space stays): the alias goes (Mac re-pushes when a window
// unregisters, :13241).
TEST_F(UrlRuleEdgesTest, TheAliasGoesWithTheWindowThatShowedIt) {
  Start();
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);  // The first window keeps 200 hidden.
  Key(second, 300, kVk1 + 3, kCtrl);
  Arrives(400);
  ASSERT_EQ(400, Alias());
  controller_.OnShellClosed(second);
  host_.RunTasks();
  EXPECT_EQ(0, Alias());
}

// --- A hit for the generic Incognito target --------------------------------

// No Incognito Space: one is made in the source Phi window, which goes to
// it, and the URL opens there once its Browser comes (Mac :8783,
// createIncognitoSpace, then :8137-8160).
TEST_F(UrlRuleEdgesTest, AnIncognitoHitWithNoneMakesOneInTheSourceWindow) {
  Start();
  Hit(kIncognitoTarget, 100);
  EXPECT_EQ(1, instances_.incognito_requests);
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_TRUE(Opens().empty());
  Arrives(200);
  EXPECT_EQ(std::vector<std::string>{OpenIn(200)}, Opens());
}

// One exists but is not shown: the first one in strip order (Mac :8780).
TEST_F(UrlRuleEdgesTest, AnIncognitoHitGoesToTheFirstIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  Key(first_, 250, kVk1, kCtrl);
  tabs_.calls.clear();
  Hit(kIncognitoTarget, 100);
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_EQ(std::vector<std::string>{OpenIn(200)}, Opens());
  EXPECT_EQ(2, instances_.incognito_requests) << "none made";
}

// The source is in an Incognito Space already: that one, with no switch
// (Mac :8776-8779; every Incognito Space shares one session). The framework
// itself never routes an off-the-record navigation (throttle :706), so
// this is the chooser's path on Mac; the resolution is the same.
TEST_F(UrlRuleEdgesTest, AnIncognitoHitFromAnIncognitoSpaceStaysThere) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  tabs_.calls.clear();
  Hit(kIncognitoTarget, 250);
  EXPECT_EQ(CurrentOf(first_), kSecond);
  EXPECT_EQ(std::vector<std::string>{OpenIn(250)}, Opens());
}

// A live Incognito Space's own id routes to itself (Mac :8773-8775).
TEST_F(UrlRuleEdgesTest, AnIncognitoSpacesOwnIdRoutesToIt) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  Key(first_, 250, kVk1, kCtrl);
  tabs_.calls.clear();
  Hit(kSecond, 100);
  EXPECT_EQ(CurrentOf(first_), kSecond);
  EXPECT_EQ(std::vector<std::string>{OpenIn(250)}, Opens());
}

// --- Never silently dropped ------------------------------------------------

// The rule's Space is gone: the URL opens in the source Browser by the
// bypassing open (Mac's last retry, :8152-8158).
TEST_F(UrlRuleEdgesTest, AGoneTargetOpensInTheSourceBrowser) {
  Start();
  Hit("gone-space", 100);
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(std::vector<std::string>{OpenIn(100)}, Opens());
  EXPECT_TRUE(commands_.calls.empty()) << "never the routed NewTab";
}

// The framework refuses the target Space's Browser: the same.
TEST_F(UrlRuleEdgesTest, ARefusedRequestOpensInTheSourceBrowser) {
  Start();
  instances_.next_token_fails = true;
  Hit("s2", 100);
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(std::vector<std::string>{OpenIn(100)}, Opens());
}

// No Incognito Space could be made (its Browser refused): the same.
TEST_F(UrlRuleEdgesTest, ARefusedIncognitoSpaceOpensInTheSourceBrowser) {
  Start();
  instances_.next_incognito_fails = true;
  Hit(kIncognitoTarget, 100);
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(std::vector<std::string>{OpenIn(100)}, Opens());
}

// The source Browser went before the task ran: the Phi window used last
// takes the hit (Mac: keySlot when the source window's slot is gone,
// :8119-8120).
TEST_F(UrlRuleEdgesTest, AGoneSourceGoesToTheWindowUsedLast) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);
  tabs_.calls.clear();
  Hit("s2", 999);
  EXPECT_EQ(CurrentOf(first_), "s2");
  EXPECT_EQ(std::vector<std::string>{OpenIn(150)}, Opens());
}

// --- The stranded new tab --------------------------------------------------

// A hit typed into a new tab, for another Space: the new tab is reset to a
// clean New Tab page before the window leaves (Mac :8113-8117,
// resetToCleanNewTab navigates it to chrome://newtab,
// WebContentViewController.swift:1817-1824), and the URL opens in the
// target.
TEST_F(UrlRuleEdgesTest, AStrandedNewTabIsResetWhenTheHitGoesElsewhere) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);
  tabs_.windows[100] = NewTabActive();
  tabs_.calls.clear();
  Hit("s2", 100);
  EXPECT_EQ(
      (std::vector<std::string>{"inplace 100 1 chrome://newtab", OpenIn(150)}),
      Opens());
}

// The hit is for the Space the source shows: in that new tab itself (Mac
// :8101-8106, navigateActiveTabBypassingSpaceRouting).
TEST_F(UrlRuleEdgesTest, AStrandedNewTabTakesAHitForItsOwnSpaceInPlace) {
  Start();
  tabs_.windows[100] = NewTabActive("");
  tabs_.calls.clear();
  Hit("default-space", 100);
  EXPECT_EQ(
      std::vector<std::string>{std::string("navigate_bypass 100 ") + kUrl},
      Opens());
}

// A page is no stranded tab: nothing is reset (Mac isStrandedNewTab,
// :8273-8276).
TEST_F(UrlRuleEdgesTest, APageIsNotReset) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);
  tabs_.calls.clear();
  Hit("s2", 100);
  EXPECT_EQ(std::vector<std::string>{OpenIn(150)}, Opens());
}

// A link a second start opened in a new tab: the framework hands the
// claimed link over before it opens the others, so when the hand-over runs
// the active tab is the first link's, still loading, nothing committed
// (framework linux_shell/external_open.cc:24-62; Mac
// phi_app_controller_mac.mm:3154-3217). It shows its
// link, which is what Mac's tab address is (Tab.swift:558-562, the visible
// URL, tabs_proxy.cc:872): no stranded new tab, so it is not reset (Mac
// isStrandedNewTab, SpaceManager.swift:8302-8304).
TEST_F(UrlRuleEdgesTest, ATabLoadingALinkIsNotResetWhenTheHitGoesElsewhere) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);
  tabs_.windows[100] = LinkLoadingActive();
  tabs_.calls.clear();
  Hit("s2", 100);
  EXPECT_EQ(std::vector<std::string>{OpenIn(150)}, Opens());
}

// A new tab whose New Tab page has not committed yet is still a stranded
// new tab (Mac isStrandedNewTab: the NTP shown, or no address).
TEST_F(UrlRuleEdgesTest, ANewTabNotYetCommittedIsResetWhenTheHitGoesElsewhere) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);
  tabs_.windows[100] = NewTabShown("");
  tabs_.calls.clear();
  Hit("s2", 100);
  EXPECT_EQ(
      (std::vector<std::string>{"inplace 100 1 chrome://newtab", OpenIn(150)}),
      Opens());
}

// A New Tab page not yet committed takes a hit for its own Space in place
// (Mac :8110-8113 with isStrandedNewTab).
TEST_F(UrlRuleEdgesTest, ANewTabNotYetCommittedTakesAHitForItsOwnSpace) {
  Start();
  tabs_.windows[100] = NewTabShown("");
  tabs_.calls.clear();
  Hit("default-space", 100);
  EXPECT_EQ(
      std::vector<std::string>{std::string("navigate_bypass 100 ") + kUrl},
      Opens());
}

// The hit for the source's own Space with a tab loading a link active: a
// tab of its own, the loading one is left alone (Mac :8101-8110).
TEST_F(UrlRuleEdgesTest, ATabLoadingALinkDoesNotTakeAHitForItsOwnSpace) {
  Start();
  tabs_.windows[100] = LinkLoadingActive();
  tabs_.calls.clear();
  Hit("default-space", 100);
  EXPECT_EQ(std::vector<std::string>{OpenIn(100)}, Opens());
}

// The framework's own direct route (the Incognito alias) asks the client to
// reset the new tab it left (OnRefreshNewTab, throttle :423-427): the same
// reset, from a task, and only for a stranded new tab (Mac
// refreshActiveNewTab's gate, :8283-8288).
TEST_F(UrlRuleEdgesTest, RefreshNewTabResetsOnlyAStrandedNewTab) {
  Start();
  tabs_.windows[100] = NewTabActive();
  tabs_.calls.clear();
  controller_.RefreshNewTab(100);
  EXPECT_TRUE(Opens().empty()) << "not inside the framework's callback";
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"inplace 100 1 chrome://newtab"}, Opens());
  tabs_.windows[100] = ThreeTabs();
  tabs_.calls.clear();
  controller_.RefreshNewTab(100);
  host_.RunTasks();
  EXPECT_TRUE(Opens().empty());
}

// The refresh's gate reads the same tab: a tab loading a link is not reset
// (Mac refreshActiveNewTab, SpaceManager.swift:8311-8320).
TEST_F(UrlRuleEdgesTest, RefreshNewTabLeavesATabLoadingALink) {
  Start();
  tabs_.windows[100] = LinkLoadingActive();
  tabs_.calls.clear();
  controller_.RefreshNewTab(100);
  host_.RunTasks();
  EXPECT_TRUE(Opens().empty());
}

// A New Tab page as the framework reports it (shown, committed under
// Chromium's own address) is still reset (the same gate).
TEST_F(UrlRuleEdgesTest, RefreshNewTabResetsANewTabPageShown) {
  Start();
  tabs_.windows[100] = NewTabShown("chrome://new-tab-page/");
  tabs_.calls.clear();
  controller_.RefreshNewTab(100);
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"inplace 100 1 chrome://newtab"}, Opens());
}

}  // namespace
}  // namespace phi_client::incognito_space_test
