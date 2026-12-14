// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space list of the page context menu's "Open Link in Space": which
// Spaces the controller publishes, in which order and under which
// names, with the Browser a Phi window shows for each, and when it publishes
// them again (Mac pushOpenLinkSpaceMenuToChromium, SpaceManager.swift:
// 7979-7996, its map currentSpaceWindowMap, :8305-8325). Driven through the
// controller's public interface with the fake framework.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {
namespace {

class SpaceMenuTest : public IncognitoSpaceTest {
 protected:
  // The list published last, a row as "<id>|<name>|<windowId>".
  std::vector<std::string> Menu() {
    std::vector<std::string> rows;
    if (instances_.space_menus.empty()) {
      ADD_FAILURE() << "no Space list published";
      return rows;
    }
    const std::optional<base::Value> value = base::JSONReader::Read(
        instances_.space_menus.back(), base::JSON_PARSE_RFC);
    if (!value || !value->is_list()) {
      ADD_FAILURE() << "not a list: " << instances_.space_menus.back();
      return rows;
    }
    for (const base::Value& item : value->GetList()) {
      const base::DictValue* row = item.GetIfDict();
      const std::string* id = row ? row->FindString("id") : nullptr;
      const std::string* name = row ? row->FindString("name") : nullptr;
      const std::optional<double> window =
          row ? row->FindDouble("windowId") : std::nullopt;
      if (!id || !name || !window) {
        ADD_FAILURE() << "a row lacks a member";
        continue;
      }
      rows.push_back(*id + "|" + *name + "|" +
                     std::to_string(static_cast<int64_t>(*window)));
    }
    return rows;
  }
  // The window published for Space `id`, -1 when it is not listed.
  int64_t WindowOf(const std::string& id) {
    for (const std::string& row : Menu()) {
      if (row.rfind(id + "|", 0) == 0) {
        return std::stoll(row.substr(row.rfind('|') + 1));
      }
    }
    return -1;
  }
  ShellId SecondWindow() {
    const ShellId second = framework_.ChromiumBrowser(300);
    host_.RunTasks();
    controller_.OnShellPageReady(second);
    host_.RunTasks();
    return second;
  }
};

using Rows = std::vector<std::string>;

// The stored Spaces in their order under their names, the shown one with its
// Browser (Mac :7989-7995).
TEST_F(SpaceMenuTest, TheStoresSpacesAreListedInOrderUnderTheirNames) {
  Start();
  EXPECT_EQ((Rows{"default-space|Name default-space|100", "s2|Name s2|0",
                  "s3|Name s3|0"}),
            Menu());
}

// A Space carries the Browser a Phi window shows for it, and only a shown
// one (Mac :8312-8316: each slot's visible window).
TEST_F(SpaceMenuTest, ASpaceCarriesItsShownBrowserOnly) {
  Start();
  EXPECT_EQ(100, WindowOf("default-space"));
  EXPECT_EQ(0, WindowOf("s2"));
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2: its Browser is not there yet.
  EXPECT_EQ(0, WindowOf("default-space")) << "its Browser left the screen";
  EXPECT_EQ(0, WindowOf("s2"));
  Arrives(200);
  EXPECT_EQ(200, WindowOf("s2"));
  Key(first_, 200, kVk1, kCtrl);  // Back.
  EXPECT_EQ(100, WindowOf("default-space"));
  EXPECT_EQ(0, WindowOf("s2")) << "its Browser lives on, hidden";
}

// Two Phi windows show one Space: the window used last is published (Mac
// takes the key slot first, :8308-8316, and pushes when a slot becomes key,
// :5896-5901).
TEST_F(SpaceMenuTest, TheWindowUsedLastIsTheOnePublished) {
  Start();
  const ShellId second = SecondWindow();
  controller_.OnShellActivated(second);
  host_.RunTasks();
  EXPECT_EQ(300, WindowOf("default-space"));
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  EXPECT_EQ(100, WindowOf("default-space"));
}

// A window that closes shows nothing any more (Mac :13241).
TEST_F(SpaceMenuTest, AClosingWindowsSpaceHasNoWindow) {
  Start();
  const ShellId second = SecondWindow();
  Key(second, 300, kVk1 + 1, kCtrl);
  Arrives(400);
  ASSERT_EQ(400, WindowOf("s2"));
  host_.Destroy(second);
  controller_.OnShellClosed(second);
  host_.RunTasks();
  EXPECT_EQ(0, WindowOf("s2"));
}

// The shown Browser goes: its Space has no window (Mac pushes when a window
// unregisters, :13241).
TEST_F(SpaceMenuTest, AShownBrowserThatGoesLeavesNoWindow) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);
  Arrives(200);
  ASSERT_EQ(200, WindowOf("s2"));
  host_.KillWindow(200);
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(0, WindowOf("s2"));
}

// A window whose close the user took back shows its Space again (Mac keeps
// the window registered until it closed, :13241).
TEST_F(SpaceMenuTest, ACancelledCloseKeepsTheWindowListed) {
  Start();
  controller_.OnShellCloseRequested(first_);
  controller_.OnShellActivated(first_);  // A push while it is closing.
  host_.RunTasks();
  controller_.OnShellCloseCancelled(first_);
  EXPECT_EQ(100, WindowOf("default-space"));
}

// Sign-out closes every window: the account's list goes with them (Mac
// unbind, :8925-8929).
TEST_F(SpaceMenuTest, SigningOutEmptiesTheList) {
  Start();
  controller_.CloseAllWindows();
  host_.RunTasks();
  EXPECT_EQ(Rows{}, Menu());
}

// A Space added, renamed or deleted is in the list at once (Mac
// handleSpacesUpdate pushes for name, icon and order changes, :9127; a
// delete through its set change).
TEST_F(SpaceMenuTest, TheListFollowsTheSpaces) {
  Start();
  ASSERT_TRUE(controller_.CreateSpaceForSettings(
      "Fresh", "Default", "phi:phi-icon-mail", "mint", "#8AE25A"));
  host_.RunTasks();
  EXPECT_EQ(0, WindowOf("new-1"));
  controller_.RenameSpaceForSettings("s2", "Work");
  host_.RunTasks();
  const Rows rows = Menu();
  EXPECT_NE(std::find(rows.begin(), rows.end(), "s2|Work|0"), rows.end());
  controller_.DeleteSpaceForSettings("s3");
  host_.RunTasks();
  EXPECT_EQ(-1, WindowOf("s3"));
}

// The live Incognito Spaces follow the stored ones under their names; there
// is no generic Incognito row (Mac spaces holds each Incognito Space,
// SpaceManager.swift:9004-9012, named at :353-362; the generic target is a
// rule target only, :400-410).
TEST_F(SpaceMenuTest, TheIncognitoSpacesFollowTheStoredOnes) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  EXPECT_EQ((Rows{"default-space|Name default-space|0", "s2|Name s2|0",
                  "s3|Name s3|0", "space.incognito.1|Incognito|200"}),
            Menu());
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  EXPECT_EQ((Rows{"default-space|Name default-space|0", "s2|Name s2|0",
                  "s3|Name s3|0", "space.incognito.1|Incognito 1|0",
                  "space.incognito.2|Incognito 2|250"}),
            Menu());
}

// Another account's store: the list of the one before goes (Mac :8925-8929).
TEST_F(SpaceMenuTest, AnotherStoreEmptiesTheList) {
  Start();
  host_.Destroy(first_);  // The caller closed every window first.
  controller_.OnShellClosed(first_);
  host_.RunTasks();
  GuardedSource other;
  other.spaces = {Space("default-space")};
  controller_.SetSpaces(&other, &instances_);
  EXPECT_EQ(Rows{}, Menu());
  // |other| outlives its use: the controller is told of no store again.
  controller_.SetSpaces(&source_, &instances_);
}

}  // namespace
}  // namespace phi_client::incognito_space_test
