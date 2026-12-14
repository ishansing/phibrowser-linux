// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Several windows, each with its own current Space and instances.

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/command_host.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t size) override {
    text.append(data, size);
  }
  std::string text;
};

constexpr int32_t kVkDigit1 = 0x31;
constexpr int32_t kVkQ = 0x51;
constexpr int32_t kVkN = 0x4E;

class WindowsTest : public testing::Test {
 protected:
  WindowsTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window opens and Chromium's startup Browser arrives.
  ShellId Start() {
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    return first_;
  }

  // The user presses Ctrl(+Alt)+`vk` with the keyboard in `window`'s page.
  void Key(int64_t window, int32_t vk, bool alt = false) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, /*shift=*/false, alt,
                          &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }

  // The "current" member of the last spaces slice posted to `shell`.
  std::string CurrentPostedTo(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const FakeShellHost::Post& post = host_.posts[i];
      size_t at = post.json.find("\"current\":\"");
      if (post.shell == shell &&
          post.json.find("\"spaces\"") != std::string::npos &&
          at != std::string::npos) {
        at += 11;
        return post.json.substr(at, post.json.find('"', at) - at);
      }
    }
    return "<none>";
  }
  size_t PostsTo(ShellId shell) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      count += post.shell == shell ? 1 : 0;
    }
    return count;
  }
  // The window the last PresentInstance in `shell` named.
  int64_t PresentedIn(ShellId shell) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].shell == shell) {
        return host_.presents[i].window;
      }
    }
    return 0;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

TEST_F(WindowsTest, ABrowserOfChromiumsOwnGetsANewWindowOnTheCurrentSpace) {
  Start();
  Key(100, kVkDigit1 + 1);  // Ctrl+2: the window shows s2 (first visit).
  framework_.RequestedBrowser(200, 1);
  ASSERT_EQ(host_.shows.size(), 1u);
  const int unpresents = host_.unpresents;
  // Ctrl+N makes a Browser of Chromium's own (no token).
  const ShellId second = framework_.ChromiumBrowser(300);
  EXPECT_NE(second, 0);
  EXPECT_NE(second, first_);
  EXPECT_EQ(host_.create_calls, 2);
  ASSERT_EQ(host_.shows.size(), 2u);  // The new window is shown...
  EXPECT_EQ(host_.shows[1], second);
  EXPECT_TRUE(host_.last_activate);  // ...and given the focus.
  // Its instance is a new one of s2, presented there; the first window keeps
  // its instance and shows what it showed.
  EXPECT_EQ(PresentedIn(second), 300);
  EXPECT_EQ(PresentedIn(first_), 200);
  EXPECT_EQ(host_.unpresents, unpresents);
  ASSERT_EQ(instances_.bound.size(), 3u);  // Once per Browser.
  EXPECT_EQ(instances_.bound[2].first, 300);
  EXPECT_EQ(instances_.bound[2].second, "s2");
  controller_.OnShellPageReady(second);
  EXPECT_EQ(CurrentPostedTo(second), "s2");
}

TEST_F(WindowsTest, TheNewWindowTakesTheSpaceOfTheWindowUsedLast) {
  const ShellId a = Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);  // a shows s2.
  const ShellId b = framework_.ChromiumBrowser(300);
  Key(300, kVkDigit1 + 2);  // b shows s3 (first visit).
  framework_.RequestedBrowser(400, 2);
  controller_.OnShellActivated(a);
  const ShellId c = framework_.ChromiumBrowser(500);
  controller_.OnShellPageReady(c);
  EXPECT_EQ(CurrentPostedTo(c), "s2");  // a had the focus last.
  controller_.OnShellActivated(b);
  const ShellId d = framework_.ChromiumBrowser(600);
  controller_.OnShellPageReady(d);
  EXPECT_EQ(CurrentPostedTo(d), "s3");
}

TEST_F(WindowsTest, TheSameSpaceInTwoWindowsHasTwoIndependentInstances) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);  // default-space.
  EXPECT_EQ(PresentedIn(a), 100);
  EXPECT_EQ(PresentedIn(b), 300);  // Two Browsers, two tab lists.
  // Switching in b does not touch a.
  const size_t posts_a = PostsTo(a);
  controller_.OnShellActivated(b);
  Key(300, kVkDigit1 + 1);
  framework_.RequestedBrowser(400, 1);
  EXPECT_EQ(PresentedIn(b), 400);
  EXPECT_EQ(PresentedIn(a), 100);
  EXPECT_EQ(PostsTo(a), posts_a);  // Nothing of a's page changed.
  controller_.OnShellPageReady(a);
  controller_.OnShellPageReady(b);
  EXPECT_EQ(CurrentPostedTo(a), "default-space");
  EXPECT_EQ(CurrentPostedTo(b), "s2");
}

TEST_F(WindowsTest, ARequestedBrowserGoesToTheWindowThatAskedForIt) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellActivated(a);
  Key(100, kVkDigit1 + 1);          // a asks for a Browser of s2 (token 1)...
  controller_.OnShellActivated(b);  // ...the user goes to b meanwhile.
  EXPECT_EQ(framework_.RequestedBrowser(200, 1), a);
  EXPECT_EQ(PresentedIn(a), 200);
  EXPECT_EQ(PresentedIn(b), 300);
  EXPECT_EQ(host_.create_calls, 2);  // No third window.
}

TEST_F(WindowsTest, TwoWindowsAskingForTheSameSpaceEachGetTheirOwn) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellActivated(a);
  Key(100, kVkDigit1 + 1);
  controller_.OnShellActivated(b);
  Key(300, kVkDigit1 + 1);
  ASSERT_EQ(instances_.requested_profiles.size(), 2u);  // Per window.
  EXPECT_EQ(framework_.RequestedBrowser(200, 2), b);
  EXPECT_EQ(framework_.RequestedBrowser(400, 1), a);
  EXPECT_EQ(PresentedIn(a), 400);
  EXPECT_EQ(PresentedIn(b), 200);
}

TEST_F(WindowsTest, ABackgroundInstanceAsksInItsOwnWindowNotTheFocusedOne) {
  const ShellId a = Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);  // a shows default-space; s2's Browser is behind.
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellActivated(b);  // The user works in b.
  host_.RunTasks();
  host_.shows.clear();
  bool handled = false;
  controller_.OnHostedWindowShow(200, /*activate=*/true, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(PresentedIn(a), 200);  // a switched to s2,
  EXPECT_EQ(PresentedIn(b), 300);  // b stayed.
  ASSERT_EQ(host_.shows.size(), 1u);
  EXPECT_EQ(host_.shows[0], a);  // and a is asked to come forward.
  controller_.OnShellPageReady(b);
  EXPECT_EQ(CurrentPostedTo(b), "default-space");
}

TEST_F(WindowsTest, ClosingOneWindowLeavesTheOther) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellCloseRequested(b);  // b's close button.
  ASSERT_EQ(host_.close_requests.size(), 1u);
  EXPECT_EQ(host_.close_requests[0], b);
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.Destroy(b);
  controller_.OnShellClosed(b);
  host_.RunTasks();
  EXPECT_EQ(host_.dead_id_calls, 0);
  // a is untouched and still works.
  EXPECT_EQ(host_.close_requests.size(), 1u);
  Key(100, kVkDigit1 + 1);
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  framework_.RequestedBrowser(200, 1);
  EXPECT_EQ(PresentedIn(a), 200);
  // A new window after that works as before: on a's Space.
  const ShellId c = framework_.ChromiumBrowser(500);
  controller_.OnShellPageReady(c);
  EXPECT_EQ(CurrentPostedTo(c), "s2");
}

TEST_F(WindowsTest, AScriptClosingThePresentedInstanceClosesOnlyItsWindow) {
  Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  ASSERT_EQ(host_.close_requests.size(), 1u);
  EXPECT_EQ(host_.close_requests[0], b);
}

TEST_F(WindowsTest, QuitIsOneFrameworkQuitNotAClosePerWindow) {
  Start();
  framework_.ChromiumBrowser(300);
  Key(100, kVkQ);  // Ctrl+Q asks ...
  Key(100, kVkQ);  // ... and Ctrl+Q again quits.
  EXPECT_EQ(1, host_.quit_requests);
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(WindowsTest, TheNewWindowKeyActsOnTheWindowThatHadTheKey) {
  Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  commands_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(b, 300, kVkN, phi_framework::kShellKeyCtrl, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  ASSERT_EQ(commands_.calls.size(), 1u);
  EXPECT_EQ(commands_.calls[0], "exec 300 " + std::to_string(kIdcNewWindow));
}

TEST_F(WindowsTest, ARestoredWindowComesBackOnTheSpaceItWasClosedIn) {
  const ShellId a = Start();
  controller_.OnShellActivated(a);  // The window used last shows default.
  const ShellId b = framework_.TabRestoredBrowser(300, "s3");
  EXPECT_NE(b, a);
  controller_.OnShellPageReady(b);
  EXPECT_EQ(CurrentPostedTo(b),
            "s3");  // Not the Space of the window used last.
  ASSERT_EQ(instances_.bound.size(), 2u);
  EXPECT_EQ(instances_.bound[1].second, "s3");
  EXPECT_EQ(PresentedIn(b), 300);
}

TEST_F(WindowsTest, ARestoredSpaceThatIsGoneFallsBackToTheUsedWindowsSpace) {
  const ShellId a = Start();
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, 1);
  controller_.OnShellActivated(a);
  const ShellId b = framework_.TabRestoredBrowser(300, "deleted");
  controller_.OnShellPageReady(b);
  EXPECT_EQ(CurrentPostedTo(b), "s2");
}

TEST_F(WindowsTest, TheRestoredSpaceOfOneBrowserDoesNotLeakIntoTheNext) {
  const ShellId a = Start();
  controller_.OnShellActivated(a);
  framework_.TabRestoredBrowser(300, "s3");
  controller_.OnShellActivated(a);
  const ShellId c = framework_.ChromiumBrowser(400);
  controller_.OnShellPageReady(c);
  EXPECT_EQ(CurrentPostedTo(c), "default-space");
}

TEST_F(WindowsTest, ANewWindowShowsASpaceOfTheBrowsersOwnProfile) {
  source_.spaces = {Space("default-space"), Space("work", "Work")};
  controller_.SetSpaces(&source_, &instances_);
  Start();
  // The window used last shows a Space of "Default"; the new Browser (a
  // second profile's) is shown on that profile's Space (Mac fallbackMint).
  const ShellId b = framework_.ChromiumBrowser(300, "Work");
  controller_.OnShellPageReady(b);
  EXPECT_EQ(CurrentPostedTo(b), "work");
  EXPECT_EQ(instances_.bound.back().second, "work");
}

TEST_F(WindowsTest, ANewWindowForAProfileWithoutASpaceIsClosed) {
  Start();
  const ShellId b = framework_.ChromiumBrowser(300, "Nobody");
  // Mac: no Space on that profile, so no slot (COORD:2777-2783); the shell
  // that was made for it goes again, and its Browser with it.
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], b);
}

// The History rows' icons (/pageicon) are
// asked of the window whose overlay asked, so of its profile, as Mac's history
// menu is the key window's profile's (HistoryMenuBridge per profile). The
// overlay page learns its window when it is ready and names it in the path.
TEST_F(WindowsTest, APageIconIsAskedOfTheWindowWhoseOverlayAsked) {
  source_.spaces = {Space("default-space"), Space("s2", "Work")};
  controller_.SetSpaces(&source_, &instances_);
  FakeTabBackend backend;
  backend.url_favicons["https://a.example/"] = SolidFavicon(16, 16, 10);
  controller_.SetTabBackend(&backend);
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellActivated(b);
  Key(300, kVkDigit1 + 1);  // b shows s2, of Work.
  framework_.RequestedBrowser(400, 1, "Work");
  ASSERT_EQ(PresentedIn(a), 100);
  ASSERT_EQ(PresentedIn(b), 400);
  host_.overlay_log.clear();
  controller_.OnOverlayReady(a);
  ASSERT_FALSE(host_.overlay_log.empty());
  const std::string head = "post:" + std::to_string(a) + ":";
  ASSERT_EQ(host_.overlay_log.front().rfind(head, 0), 0u);
  EXPECT_TRUE(
      JsonEq("{\"v\":1,\"type\":\"shell\",\"shell\":" + std::to_string(a) + "}",
             host_.overlay_log.front().substr(head.size())));
  const std::string tail = "/0/https%3A%2F%2Fa.example%2F.png";
  for (const auto& [shell, instance] : {std::pair<ShellId, int64_t>{a, 100},
                                        std::pair<ShellId, int64_t>{b, 400}}) {
    backend.calls.clear();
    CollectingSink sink;
    bool found = false;
    const std::string path = "/pageicon/" + std::to_string(shell) + tail;
    controller_.GetShellResource(path.c_str(), &sink, &found);
    EXPECT_TRUE(found) << path;
    EXPECT_EQ(backend.calls,
              std::vector<std::string>{"favurl " + std::to_string(instance) +
                                       " https://a.example/"})
        << path;
  }
  // A window that is not there (or none named): nothing is asked.
  for (const std::string& path :
       {std::string("/pageicon/9999") + tail, std::string("/pageicon/0") + tail,
        std::string("/pageicon") + tail}) {
    backend.calls.clear();
    CollectingSink sink;
    bool found = true;
    controller_.GetShellResource(path.c_str(), &sink, &found);
    EXPECT_FALSE(found) << path;
    EXPECT_TRUE(backend.calls.empty()) << path;
  }
}

TEST_F(WindowsTest, ActivationOfAnUnknownOrClosedShellIsIgnored) {
  Start();
  controller_.OnShellActivated(999);
  controller_.OnShellActivated(0);
  const ShellId b = framework_.ChromiumBrowser(300);
  host_.Destroy(b);
  controller_.OnShellClosed(b);
  controller_.OnShellActivated(b);
  const ShellId c = framework_.ChromiumBrowser(400);
  EXPECT_NE(c, 0);
  EXPECT_EQ(host_.dead_id_calls, 0);
}

TEST_F(WindowsTest, ABrowserASessionRestoreMakesGetsAWindowOfItsOwn) {
  // No session restore record on a device that has written one before
  // (the hidden placement is gone): Mac's full replay, every
  // restored Browser no record holds gets a fresh Phi window
  // (SpaceManager.swift:2810-2828, PhiChromiumCoordinator.swift:2879-2890).
  const ShellId a = Start();
  const ShellId b = framework_.SessionRestoredBrowser(300, 9);
  const ShellId c = framework_.SessionRestoredBrowser(400, -1);
  EXPECT_NE(b, 0);
  EXPECT_NE(c, 0);
  EXPECT_NE(b, a);
  EXPECT_NE(c, a);
  EXPECT_NE(c, b);
  EXPECT_EQ(host_.create_calls, 3);
  EXPECT_EQ(instances_.bound.size(), 3u);  // Each an instance of a Space.
  // The next Browser of Chromium's own is a window again.
  EXPECT_NE(framework_.ChromiumBrowser(500), a);
}

TEST_F(WindowsTest, TheStartupBrowserDoesNotMakeAWindowOfItsOwn) {
  Start();
  EXPECT_EQ(host_.create_calls, 1);
}

TEST_F(WindowsTest, WithoutSpacesABrowserOfChromiumsOwnStaysInTheOneShell) {
  FakeShellHost host;
  LinuxShellController plain(&host, &NoResource, 10, 7);
  plain.OnProfileLoaded();
  const ShellId shell = host.shows[0];
  FrameworkDriver framework(&plain, &host);
  EXPECT_EQ(framework.ChromiumBrowser(1), shell);
  EXPECT_EQ(framework.ChromiumBrowser(2), shell);
  EXPECT_EQ(host.create_calls, 1);
}

}  // namespace
}  // namespace phi_client
