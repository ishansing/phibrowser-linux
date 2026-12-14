// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which tab a window showing a user Space covers, and where (Mac
// WebContentViewController.swift:4157-4319 at
// f616b194: the mask and the pill mount per tab, on the pane that shows it).

#include "client/agent_user_tab_cover.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "client/overlay_content.h"
#include "client/tab_state.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

class UserTabCoverTest : public testing::Test {
 protected:
  void AddTab(int32_t id, bool active = false, const std::string& split = "") {
    TabItem item;
    item.id = id;
    item.active = active;
    item.split_id = split;
    tabs_.items.push_back(item);
  }
  void AddSplit(const std::string& id,
                std::vector<int32_t> panes,
                bool horizontal,
                std::vector<double> fractions) {
    TabSplit split;
    split.id = id;
    split.tabs = std::move(panes);
    split.horizontal = horizontal;
    tabs_.splits.push_back(split);
    tabs_.split_fractions.push_back(std::move(fractions));
  }
  UserTabCover Cover(const std::string& name = "") {
    return CoverOfShownTabs(
        tabs_,
        [this](int32_t tab) {
          const auto it = drives_.find(tab);
          return it == drives_.end() ? TabDrive() : it->second;
        },
        name);
  }

  TabsSnapshot tabs_;
  std::map<int32_t, TabDrive> drives_;
};

// Mac :4279-4289, :4188-4196: the driven tab wears the mask and the pill
// offering Take control; alone it is the whole content area, and as the
// focused tab its mask takes the keyboard (:4317-4318).
TEST_F(UserTabCoverTest, AShownDrivenTabWearsTheMaskAndThePill) {
  AddTab(1);
  AddTab(2, /*active=*/true);
  drives_[2] = {.driven = true, .held = true};
  const UserTabCover cover = Cover("claude");
  EXPECT_EQ(cover.tab, 2);
  EXPECT_TRUE(cover.mask);
  EXPECT_TRUE(cover.focused);
  EXPECT_EQ(cover.part, ContentShare());
  EXPECT_FALSE(cover.pill.user);
  EXPECT_EQ(cover.pill.name, "Claude Code");
}

// Mac REG:257-270 and :4202-4237: taken back, the hold stays without the
// mask and the pill offers Hand back and Finish.
TEST_F(UserTabCoverTest, ATakenBackTabKeepsThePillWithoutTheMask) {
  AddTab(2, /*active=*/true);
  drives_[2] = {.driven = false, .held = true};
  const UserTabCover cover = Cover();
  EXPECT_EQ(cover.tab, 2);
  EXPECT_FALSE(cover.mask);
  EXPECT_TRUE(cover.pill.user);
}

// A driven tab that is not shown draws nothing (Mac mounts per shown tab).
TEST_F(UserTabCoverTest, ADrivenTabNotShownDrawsNothing) {
  AddTab(1, /*active=*/true);
  AddTab(2);
  drives_[2] = {.driven = true, .held = true};
  EXPECT_EQ(Cover().tab, 0);
}

TEST_F(UserTabCoverTest, NoHoldDrawsNothing) {
  AddTab(1, /*active=*/true);
  EXPECT_EQ(Cover().tab, 0);
}

// The driven pane of a split: its own pane only, by its share; the other
// pane is focused, so the keyboard stays with it.
TEST_F(UserTabCoverTest, ADrivenPaneIsCoveredAloneByItsShare) {
  AddTab(3, /*active=*/true, "s");
  AddTab(4, /*active=*/false, "s");
  AddSplit("s", {3, 4}, /*horizontal=*/false, {0.4, 0.6});
  drives_[4] = {.driven = true, .held = true};
  const UserTabCover cover = Cover();
  EXPECT_EQ(cover.tab, 4);
  EXPECT_TRUE(cover.mask);
  EXPECT_FALSE(cover.focused);
  EXPECT_EQ(cover.part, (ContentShare{0.4, 0, 1, 1}));
  EXPECT_EQ(cover.pill.part, cover.part);
}

TEST_F(UserTabCoverTest, AStackedSplitSharesTheHeight) {
  AddTab(3, /*active=*/true, "s");
  AddTab(4, /*active=*/false, "s");
  AddSplit("s", {3, 4}, /*horizontal=*/true, {0.25, 0.75});
  drives_[3] = {.driven = true, .held = true};
  const UserTabCover cover = Cover();
  EXPECT_EQ(cover.tab, 3);
  EXPECT_TRUE(cover.focused);
  EXPECT_EQ(cover.part, (ContentShare{0, 0, 1, 0.25}));
}

// No shares that fit the panes: equal ones.
TEST_F(UserTabCoverTest, WithoutSharesThePanesAreEqual) {
  AddTab(3, /*active=*/true, "s");
  AddTab(4, /*active=*/false, "s");
  AddSplit("s", {3, 4}, /*horizontal=*/false, {});
  drives_[4] = {.driven = true, .held = true};
  EXPECT_EQ(Cover().part, (ContentShare{0.5, 0, 1, 1}));
}

// Both panes held: the focused one is covered.
TEST_F(UserTabCoverTest, OfTwoHeldPanesTheFocusedOneIsCovered) {
  AddTab(3, /*active=*/false, "s");
  AddTab(4, /*active=*/true, "s");
  AddSplit("s", {3, 4}, /*horizontal=*/false, {0.5, 0.5});
  drives_[3] = {.driven = true, .held = true};
  drives_[4] = {.driven = true, .held = true};
  EXPECT_EQ(Cover().tab, 4);
}

// A tab of another split, or a pane of a split not shown, is not shown.
TEST_F(UserTabCoverTest, APaneOfASplitNotShownDrawsNothing) {
  AddTab(1, /*active=*/true);
  AddTab(3, /*active=*/false, "s");
  AddTab(4, /*active=*/false, "s");
  AddSplit("s", {3, 4}, /*horizontal=*/false, {0.5, 0.5});
  drives_[4] = {.driven = true, .held = true};
  EXPECT_EQ(Cover().tab, 0);
}

}  // namespace
}  // namespace phi_client
