// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Who owns a Phi window's fullscreen, as Mac SpaceManager.swift:11319-11322
// (owner set when a session's request puts the shell into fullscreen, none for
// the user's), :11405-11500 (sessionRequestedShellFullscreen) and :11513 (a
// background owner's exit).

#include "client/window_fullscreen.h"

#include <cstdint>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Action = WindowFullscreen::Action;

constexpr int64_t kA = 101;  // A Space instance of the window.
constexpr int64_t kB = 102;  // Another one.

TEST(WindowFullscreenTest, APageRequestPutsTheWindowIntoFullscreenOnce) {
  WindowFullscreen model;
  EXPECT_EQ(model.OnInstanceRequest(kA, /*presented=*/true, true).shell,
            Action::kEnter);
  EXPECT_TRUE(model.fullscreen());
  // Chromium's own echo of the state it is in is not a second request.
  EXPECT_EQ(model.OnInstanceRequest(kA, true, true).shell, Action::kNone);
}

TEST(WindowFullscreenTest, TheEndOfThePageFullscreenTakesTheWindowOutAgain) {
  WindowFullscreen model;
  model.OnInstanceRequest(kA, true, true);
  model.OnShellReported(true);
  EXPECT_EQ(model.OnInstanceRequest(kA, true, false).shell, Action::kExit);
  EXPECT_FALSE(model.fullscreen());
}

TEST(WindowFullscreenTest,
     APresentedInstanceFollowsTheOppositeStateEvenInAUserFullscreen) {
  WindowFullscreen model;
  EXPECT_EQ(model.OnUserToggle(), Action::kEnter);
  model.OnShellReported(true);
  // The page finds the window fullscreen: Chromium asks for nothing, and if
  // it did ask for the state it already is in, nothing happens.
  EXPECT_EQ(model.OnInstanceRequest(kA, true, true).shell, Action::kNone);
  EXPECT_EQ(model.OnInstanceRequest(kA, true, false).shell, Action::kExit)
      << "Mac too: a presented session's request for the opposite state is "
         "followed (SpaceManager.swift:11520-11529)";
}

TEST(WindowFullscreenTest, F11TogglesAndTheUserOwnsWhatItEntered) {
  WindowFullscreen model;
  EXPECT_EQ(model.OnUserToggle(), Action::kEnter);
  model.OnShellReported(true);
  EXPECT_EQ(model.OnUserToggle(), Action::kExit);
  model.OnShellReported(false);
  EXPECT_FALSE(model.fullscreen());
}

TEST(WindowFullscreenTest,
     ALeavingSpaceThatOwnedTheFullscreenTakesTheWindowOut) {
  WindowFullscreen model;
  model.OnInstanceRequest(kA, true, true);
  model.OnShellReported(true);
  // The Space was left: its instance is no longer the presented one when
  // Chromium ends its page fullscreen.
  EXPECT_EQ(model.OnInstanceRequest(kA, /*presented=*/false, false).shell,
            Action::kExit);
}

TEST(WindowFullscreenTest, ALeavingSpaceDoesNotTakeAUserFullscreenOut) {
  WindowFullscreen model;
  model.OnUserToggle();
  model.OnShellReported(true);
  EXPECT_EQ(model.OnInstanceRequest(kA, false, false).shell, Action::kNone);
  EXPECT_TRUE(model.fullscreen());
}

TEST(WindowFullscreenTest, OnlyTheOwnersExitFromTheBackgroundCounts) {
  WindowFullscreen model;
  model.OnInstanceRequest(kA, true, true);
  model.OnShellReported(true);
  EXPECT_EQ(model.OnInstanceRequest(kB, false, false).shell, Action::kNone);
  EXPECT_TRUE(model.fullscreen());
}

TEST(WindowFullscreenTest, ABackgroundPageThatEntersFullscreenIsReleased) {
  WindowFullscreen model;
  const WindowFullscreen::Decision decision =
      model.OnInstanceRequest(kB, /*presented=*/false, true);
  EXPECT_EQ(decision.shell, Action::kNone);
  EXPECT_TRUE(decision.release_instance);
  EXPECT_FALSE(model.fullscreen());
}

TEST(WindowFullscreenTest, TheWindowManagerChangingTheStateIsFollowed) {
  WindowFullscreen model;
  model.OnShellReported(true);  // Not asked for by us.
  EXPECT_TRUE(model.fullscreen());
  // It is nobody's page's: a page ending later leaves it.
  EXPECT_EQ(model.OnInstanceRequest(kA, false, false).shell, Action::kNone);
  model.OnShellReported(false);
  EXPECT_FALSE(model.fullscreen());
  // And a later page fullscreen is again the page's own.
  EXPECT_EQ(model.OnInstanceRequest(kA, true, true).shell, Action::kEnter);
}

TEST(WindowFullscreenTest, TheOwnerLeavesWithItsInstance) {
  WindowFullscreen model;
  model.OnInstanceRequest(kA, true, true);
  model.OnShellReported(true);
  model.OnInstanceGone(kA);
  // Its page can no longer end it, so it is nobody's: a user's now.
  EXPECT_EQ(model.OnInstanceRequest(kB, false, false).shell, Action::kNone);
  EXPECT_TRUE(model.fullscreen());
  // F11 still leaves it.
  EXPECT_EQ(model.OnUserToggle(), Action::kExit);
}

TEST(WindowFullscreenTest, AReportOfTheOldStateAfterARequestIsStale) {
  // The framework's report of the state before an exit can still be on its
  // way when the client has asked for the exit: it must not undo the ask, or a
  // page's next request finds the window "already fullscreen" and nothing
  // enters it.
  WindowFullscreen model;
  model.OnInstanceRequest(kA, true, true);
  model.OnShellReported(true);
  EXPECT_EQ(model.OnInstanceRequest(kA, true, false).shell, Action::kExit);
  model.OnShellReported(true);  // Stale: sent before the exit was asked.
  EXPECT_FALSE(model.fullscreen());
  model.OnShellReported(false);  // The window's own answer.
  EXPECT_EQ(model.OnInstanceRequest(kA, true, true).shell, Action::kEnter);
}

TEST(WindowFullscreenTest,
     AReportThatDiffersWithNothingAskedIsTheWindowManagers) {
  WindowFullscreen model;
  model.OnShellReported(true);
  EXPECT_TRUE(model.fullscreen());
  model.OnShellReported(false);
  EXPECT_FALSE(model.fullscreen());
}

}  // namespace
}  // namespace phi_client
