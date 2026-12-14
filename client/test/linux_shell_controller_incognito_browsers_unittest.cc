// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Browsers nobody in the client asked for that meet
// an Incognito Space. A Browser Chromium makes on its own in the Incognito
// Spaces' session ("Open Link in New Window" on one of its pages) gets a new
// Phi window that shows an Incognito Space, by Mac's rule for a window
// Chromium opens (PhiChromiumCoordinator.swift:2880-2893,
// SpaceManager.swift:4513-4537: the profile it reports is the Incognito
// Spaces' own, SpaceManager.swift:155-160); Ctrl+N there gets a normal window
// on a Space of the Default profile by the same rule. Driven through the
// controller's public interface with the fake framework.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "client/client_delegate.h"
#include "client/command_host.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {
namespace {

class IncognitoBrowsersTest : public IncognitoSpaceTest {
 protected:
  // Whether Browser `window` was ever bound to a Space (SetWindowSpace), and
  // to which: "" for never.
  std::string BoundTo(int64_t window) {
    std::string space;
    for (const auto& [id, bound] : instances_.bound) {
      if (id == window) {
        space = bound;
      }
    }
    return space;
  }
  // The tab menu of tab `tab` of `shell`'s presented Browser.
  void TabMenu(ShellId shell, int32_t tab) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":" + std::to_string(tab) +
                    ",\"x\":30,\"y\":40}");
  }
  // The tabs opened and closed (and moved) so far, in order.
  std::vector<std::string> OpensAndCloses() {
    std::vector<std::string> found;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open ", 0) == 0 || call.rfind("close ", 0) == 0 ||
          call.rfind("move ", 0) == 0) {
        found.push_back(call);
      }
    }
    return found;
  }
  // A new window opened since `shows_before` shows, 0 for none.
  ShellId NewShellSince(size_t shows_before) {
    return host_.shows.size() > shows_before ? host_.shows.back() : 0;
  }
};

// Mac COORD:2893 createSlot, SM:4520-4528:
// a link opened in a new window from a page of the Incognito Space the key
// window shows: a new Phi window on that Incognito Space, never a stored one.
TEST_F(IncognitoBrowsersTest, ALinkWindowShowsTheIncognitoSpaceTheWindowShows) {
  Start();
  controller_.OnShellActivated(first_);
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  ASSERT_EQ(CurrentOf(first_), kFirst);
  const size_t shows = host_.shows.size();
  const ShellId made = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  ASSERT_NE(made, 0);
  ASSERT_NE(made, first_);
  EXPECT_EQ(NewShellSince(shows), made);
  controller_.OnShellPageReady(made);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(made), kFirst);
  EXPECT_EQ(PresentedIn(made), 300);
  EXPECT_EQ(BoundTo(300), kFirst);
  EXPECT_EQ(CurrentOf(first_), kFirst);  // The first window is unchanged.
  EXPECT_EQ(PresentedIn(first_), 200);
}

// Mac SM:4523-4530: no window shows an Incognito Space, so the first one of
// the strip; one that a window shows comes first when there is one.
TEST_F(IncognitoBrowsersTest, ElseTheOneAnyWindowShowsElseTheFirstInTheStrip) {
  Start();
  controller_.OnShellActivated(first_);
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(201);
  Key(first_, 201, kVk1 + 1, kCtrl);  // s2: no window shows one now.
  Arrives(150);
  const ShellId made = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  ASSERT_NE(made, 0);
  EXPECT_EQ(BoundTo(300), kFirst);
  // A second window shows Incognito 2; the key window (the first) shows s2.
  Key(made, 300, kVk1 + 4, kCtrl);
  Arrives(310);
  controller_.OnShellActivated(first_);
  const ShellId other = framework_.IncognitoSpaceBrowser(400);
  host_.RunTasks();
  ASSERT_NE(other, 0);
  EXPECT_EQ(BoundTo(400), kSecond);
}

// No Incognito Space is left (the last one closed while the Browser was on
// its way). Mac keeps the window on the key window's Space (SM:4530-4533),
// which would put the session's Browser in a stored Space. A Linux
// choice: its window goes, and the Browser with
// it, as for a profile no Space uses (Mac COORD:2777-2783); nothing is bound.
TEST_F(IncognitoBrowsersTest, WithNoIncognitoSpaceLeftItsWindowGoes) {
  Start();
  controller_.OnShellActivated(first_);
  const ShellId made = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  ASSERT_NE(made, 0);
  EXPECT_EQ(BoundTo(300), "");
  EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), made),
            host_.closes.end());
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(PresentedIn(first_), 100);
}

// "First" 2 (shell header rule 50): only WindowCreation::incognito tells an
// Incognito Space's Browser in time; the delegate passes it to the
// controller, which binds it as above.
TEST_F(IncognitoBrowsersTest, TheDelegatePassesOffTheRecordOn) {
  Start();
  controller_.OnShellActivated(first_);
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  ClientDelegate delegate;
  delegate.SetShell(&controller_);
  framework_.AnnounceThrough(&delegate);
  const ShellId made = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  framework_.AnnounceThrough(nullptr);
  ASSERT_NE(made, 0);
  EXPECT_EQ(BoundTo(300), kFirst);
}

// Mac COORD:2881-2893, SM:4513-4537:
// Ctrl+N in an Incognito Space has Chromium make a Browser of the original
// profile (browser_commands.cc:1444); its new window shows the Default
// profile's Space another window shows, else the strip's first Default one;
// never an Incognito Space. A guard: this held before Incognito Spaces had
// Browsers of their own.
TEST_F(IncognitoBrowsersTest, CtrlNThereOpensANormalWindowOnADefaultSpace) {
  Start();
  controller_.OnShellActivated(first_);
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVkN, kCtrl);
  ASSERT_FALSE(commands_.calls.empty());
  EXPECT_EQ(commands_.calls.back(),
            "exec 200 " + std::to_string(kIdcNewWindow));
  const ShellId made = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  ASSERT_NE(made, 0);
  EXPECT_EQ(BoundTo(300), "default-space");
  // Another window on s2 (a Default Space it shows) is preferred.
  Key(made, 300, kVk1 + 1, kCtrl);
  Arrives(350);
  controller_.OnShellActivated(first_);
  const ShellId again = framework_.ChromiumBrowser(400);
  host_.RunTasks();
  ASSERT_NE(again, 0);
  EXPECT_EQ(BoundTo(400), "s2");
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

// Mac Tab+Sidebar.swift:924-926: the
// targets are every Space but the tab's own, SpaceManager's `spaces`, which
// lists the Incognito Spaces): a normal Space's tab menu offers them.
TEST_F(IncognitoBrowsersTest, ANormalTabsMoveToSpaceListsTheIncognitoSpaces) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);  // Back to default-space, Browser 100.
  TabMenu(first_, 2);
  const std::string menu = LastMenu(first_);
  EXPECT_TRUE(HasItem(menu, "move:s2"));
  EXPECT_TRUE(HasItem(menu, (std::string("move:") + kFirst).c_str()));
}

// Mac SpaceManager.swift:6241-6243: another profile, so not a live move but
// "reopen there, close here", the address only; the window shows the
// Incognito Space, as Move to Space into another profile's Space does.
TEST_F(IncognitoBrowsersTest, MovingATabInReopensItsAddressThereAndClosesIt) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);
  tabs_.calls.clear();
  TabMenu(first_, 2);
  ChooseIn(first_, (std::string("move:") + kFirst).c_str());
  EXPECT_EQ(OpensAndCloses(),
            (std::vector<std::string>{"open 200 https://two/", "close 100 2"}));
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_EQ(PresentedIn(first_), 200);
}

// A window without a Browser of it yet asks for one (off the record) and the
// tab follows when it comes, as for a Space of another profile.
TEST_F(IncognitoBrowsersTest, IntoAWindowWithoutItsBrowserTheTabFollowsIt) {
  Start();
  controller_.OnShellActivated(first_);
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  tabs_.windows[300] = ThreeTabs();
  const ShellId second = framework_.ChromiumBrowser(300);  // Ctrl+N.
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  controller_.OnOverlayReady(second);
  host_.RunTasks();
  ASSERT_EQ(CurrentOf(second), "default-space");
  const int requests = instances_.incognito_requests;
  tabs_.calls.clear();
  TabMenu(second, 3);
  ChooseIn(second, (std::string("move:") + kFirst).c_str());
  EXPECT_EQ(instances_.incognito_requests, requests + 1);
  EXPECT_EQ(CurrentOf(second), kFirst);
  EXPECT_TRUE(OpensAndCloses().empty());
  Arrives(400);
  EXPECT_EQ(OpensAndCloses(),
            (std::vector<std::string>{"open 400 https://t3/", "close 300 3"}));
  EXPECT_EQ(PresentedIn(second), 400);
  EXPECT_EQ(BoundTo(400), kFirst);
}

// Mac Tab+Sidebar.swift:919-920 (no Move to Space from an off-the-record
// window's tab): an Incognito Space's tab menu has no such row, so nothing
// leaves it this way. A guard (01a made it so).
TEST_F(IncognitoBrowsersTest, AnIncognitoSpacesTabHasNoMoveToSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  TabMenu(first_, 1);
  const std::string menu = LastMenu(first_);
  ASSERT_FALSE(menu.empty());
  EXPECT_FALSE(HasItem(menu, "move_to_space"));
}

}  // namespace
}  // namespace phi_client::incognito_space_test
