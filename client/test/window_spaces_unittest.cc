// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The two answers to "which Space, which profile does this act on" for a Phi
// window (client/window_spaces.h), in the three states a window is in: settled,
// a switch under way to a Space whose Browser exists (the sidebar has
// switched, the old Browser is still presented: SelectSpace before it presents
// the new one), and a switch to a Space whose Browser is still being made
// (nothing presented). Mac: activeSpaceId (SpaceManager.swift:9076, flipped at
// once, :9990) and the visible session's own BrowserState.spaceId (:9357,
// BrowserState.swift:630).

#include "client/window_spaces.h"

#include <cstdint>

#include "client/space_model.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kShell = 7;
constexpr int64_t kHomeBrowser = 100;
constexpr int64_t kWorkBrowser = 200;

class WindowSpacesTest : public testing::Test {
 protected:
  WindowSpacesTest() {
    model_.SetSpaces({Space("home", "Default"), Space("work", "Work"),
                      Space("new", "Other")});
    model_.AddInstance(kShell, "home", kHomeBrowser);
    model_.AddInstance(kShell, "work", kWorkBrowser);
  }
  SpaceModel model_;
};

TEST_F(WindowSpacesTest, SettledBothAreTheSpaceItShows) {
  const WindowSpaces spaces = SpacesOf(model_, "home", kHomeBrowser);
  EXPECT_EQ(spaces.current.id, "home");
  EXPECT_EQ(spaces.current.profile_id, "Default");
  EXPECT_EQ(spaces.presented.id, "home");
  EXPECT_EQ(spaces.presented.profile_id, "Default");
}

TEST_F(WindowSpacesTest, MidSwitchToALiveSpaceThePresentedIsStillTheOld) {
  // SelectSpace set the new Space; the old Space's Browser is presented until
  // PresentSpaceInstance.
  const WindowSpaces spaces = SpacesOf(model_, "work", kHomeBrowser);
  EXPECT_EQ(spaces.current.id, "work");
  EXPECT_EQ(spaces.current.profile_id, "Work");
  EXPECT_EQ(spaces.presented.id, "home");
  EXPECT_EQ(spaces.presented.profile_id, "Default");
}

TEST_F(WindowSpacesTest, MidSwitchToASpaceBeingMadeBothAreTheNewSpace) {
  // Nothing is presented while the Browser is made (UnpresentInstance): the
  // presented answer is the Space shown (WhereOf's rule).
  const WindowSpaces spaces = SpacesOf(model_, "new", 0);
  EXPECT_EQ(spaces.current.id, "new");
  EXPECT_EQ(spaces.presented.id, "new");
  EXPECT_EQ(spaces.presented.profile_id, "Other");
}

TEST_F(WindowSpacesTest, ABrowserOfNoSpaceAnswersTheCurrentSpace) {
  // An incognito window's or a T2 window's Browser is held by no Space.
  const WindowSpaces spaces = SpacesOf(model_, "", 300);
  EXPECT_EQ(spaces.current.id, "");
  EXPECT_EQ(spaces.current.profile_id, "");
  EXPECT_EQ(spaces.presented.id, "");
  EXPECT_EQ(spaces.presented.profile_id, "");
}

TEST_F(WindowSpacesTest, AnUnknownSpaceImpliesNoProfile) {
  const WindowSpaces spaces = SpacesOf(model_, "gone", 0);
  EXPECT_EQ(spaces.current.id, "gone");
  EXPECT_EQ(spaces.current.profile_id, "");
}

}  // namespace
}  // namespace phi_client
