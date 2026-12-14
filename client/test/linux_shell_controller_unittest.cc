// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/linux_shell_controller.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

#include "client/test/fake_shell_host.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

// The state the controller sends first: both ABI versions and the default
// sidebar width.
constexpr char kFullState[] =
    R"({"v":1,"type":"state","state":{"versions":{"framework_abi":10,)"
    R"("shell_abi":1},"sidebar":{"width":240},)"
    R"("placeholder":{"active":false}}})";
constexpr char kWidth320[] =
    R"({"v":1,"type":"set_sidebar_width","width":320})";
constexpr char kSidebar320[] =
    R"({"v":1,"type":"state","state":{"sidebar":{"width":320}}})";

constexpr char kRect[] =
    R"({"v":1,"type":"content_rect","x":240,"y":3,"width":1040,"height":797})";

using phi_framework::WindowKind;

bool FakeLookup(std::string_view path, std::string_view* data) {
  if (path == "index.html") {
    *data = "<html>index</html>";
    return true;
  }
  if (path == "a/b.js") {
    *data = "js";
    return true;
  }
  return false;
}

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

class LinuxShellControllerTest : public testing::Test {
 protected:
  LinuxShellControllerTest() : controller_(&host_, &FakeLookup, 10, 1) {}

  // The tasks the controller posted and no test ran (each owns a context).
  void TearDown() override { host_.RunTasks(); }

  // Opens the shell and returns its id.
  ShellId Open() {
    controller_.OnProfileLoaded();
    EXPECT_EQ(1u, host_.shows.size());
    return host_.shows.empty() ? 0 : host_.shows[0];
  }

  struct Resource {
    bool found;
    std::string body;
  };
  Resource Fetch(const char* path) {
    CollectingSink sink;
    bool found = true;  // The controller must set it either way.
    controller_.GetShellResource(path, &sink, &found);
    return {found, sink.text};
  }

  // What OnHostedWindowShow says for `window` (the framework starts at false).
  bool Handled(int64_t window) {
    bool handled = false;
    controller_.OnHostedWindowShow(window, /*activate=*/true, &handled);
    return handled;
  }

  // The browser closes: the id is dead, then the client is told.
  void CloseBrowser(int64_t window) {
    host_.KillWindow(window);
    controller_.OnBrowserWindowClosing(window);
  }

  // The framework destroyed the shell after a close request (header rule
  // 18): its id is dead, then the client is told.
  void DestroyShell(ShellId shell) {
    host_.Destroy(shell);
    controller_.OnShellClosed(shell);
  }

  // Every host call that used a dead shell, dead window or foreign instance.
  void ExpectNoDeadIds() {
    EXPECT_EQ(0, host_.dead_id_calls);
    EXPECT_EQ(0, host_.dead_window_calls);
    EXPECT_EQ(0, host_.bad_instance_calls);
  }

  FakeShellHost host_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(LinuxShellControllerTest, FirstProfileCreatesAndShowsExactlyOneShell) {
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_GT(host_.last_width, 0);
  EXPECT_GT(host_.last_height, 0);
  ASSERT_EQ(1u, host_.shows.size());
  EXPECT_EQ(1, host_.shows[0]);
  EXPECT_TRUE(host_.last_activate);
}

TEST_F(LinuxShellControllerTest, SecondProfileCreatesNoShell) {
  controller_.OnProfileLoaded();
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_EQ(1u, host_.shows.size());
}

TEST_F(LinuxShellControllerTest,
       RefusedCreateShowsNothingAndNextProfileRetries) {
  host_.create_succeeds = false;
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(host_.shows.empty());

  host_.create_succeeds = true;
  controller_.OnProfileLoaded();
  EXPECT_EQ(2, host_.create_calls);
  ASSERT_EQ(1u, host_.shows.size());

  controller_.OnProfileLoaded();
  EXPECT_EQ(2, host_.create_calls);
}

TEST_F(LinuxShellControllerTest, ProfileLoadedInsideCreateShellCreatesOnlyOne) {
  host_.on_create = [this] {
    host_.on_create = nullptr;
    controller_.OnProfileLoaded();
  };
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_EQ(1u, host_.shows.size());
}

// Guard: a callback delivered from inside CreateShell names an id the
// controller has not been given yet; it is ignored, and the shell still opens.
TEST_F(LinuxShellControllerTest, CallbacksInsideCreateShellAreIgnored) {
  host_.on_create = [this] {
    host_.on_create = nullptr;
    const ShellId coming = host_.next_id;  // What CreateShell will return.
    controller_.OnShellPageReady(coming);
    controller_.OnShellPageMessage(coming, kWidth320);
    controller_.OnShellCloseRequested(coming);
    controller_.OnShellClosed(coming);
    controller_.OnShellCloseCancelled(coming);
  };
  controller_.OnProfileLoaded();
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(1u, host_.shows.size());
  EXPECT_EQ(0, host_.dead_id_calls);
}

// The page says ready (the framework's own message); the client answers with
// the full state, and again after a reload.
TEST_F(LinuxShellControllerTest, FullStateIsPostedWhenThePageIsReady) {
  ShellId shell = Open();
  EXPECT_TRUE(host_.posts.empty());
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kFullState, host_.posts[0].json));
}

TEST_F(LinuxShellControllerTest, ReloadedPageGetsTheFullStateAgain) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kFullState, host_.posts[1].json));
}

TEST_F(LinuxShellControllerTest, ReadyOfAnotherOrNoShellPostsNothing) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell + 5);
  controller_.OnShellPageReady(0);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(LinuxShellControllerTest, SidebarWidthIsKeptAndAnsweredWithThatSlice) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  host_.posts.clear();
  controller_.OnShellPageMessage(shell, kWidth320);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kSidebar320, host_.posts[0].json));
  // A reloaded page is told the kept width.
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"versions":{"framework_abi":10,)"
             R"("shell_abi":1},"sidebar":{"width":320},)"
             R"("placeholder":{"active":false}}})",
             host_.posts[1].json));
}

TEST_F(LinuxShellControllerTest, SidebarWidthIsClampedToMacsRange) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(
      shell, R"({"v":1,"type":"set_sidebar_width","width":100})");
  controller_.OnShellPageMessage(
      shell, R"({"v":1,"type":"set_sidebar_width","width":900})");
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":193}}})",
             host_.posts[0].json));
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":500}}})",
             host_.posts[1].json));
}

// A width set before the page was ready is not lost: the page gets it in the
// full state when it is.
TEST_F(LinuxShellControllerTest, WidthBeforePageReadyIsInTheFirstState) {
  ShellId shell = Open();
  host_.page_ready = false;
  controller_.OnShellPageMessage(shell, kWidth320);
  EXPECT_TRUE(host_.posts.empty());
  host_.page_ready = true;
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, host_.posts[0].json.find(R"("width":320)"));
}

TEST_F(LinuxShellControllerTest, ShellClosedInsideTheStateOfReadyIsSafe) {
  ShellId shell = Open();
  host_.on_post = [this](ShellId id) { DestroyShell(id); };
  controller_.OnShellPageReady(shell);
  EXPECT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(LinuxShellControllerTest, MessagesItCannotReadGetNoAnswer) {
  ShellId shell = Open();
  const char* const kIgnored[] = {
      R"({"v":1,"type":"other"})",
      "",
      "not json",
      R"({"v":1,"type":"set_sidebar_width")",
      "[1,2",
      R"({"v":1,"type":["set_sidebar_width"],"width":300})",
      R"({"type":"set_sidebar_width","width":300})",
      R"({"v":2,"type":"set_sidebar_width","width":300})",
      R"({"v":1,"type":"hello"})",
      R"({"v":1,"type":"state","state":{}})"};
  for (const char* message : kIgnored) {
    controller_.OnShellPageMessage(shell, message);
  }
  controller_.OnShellPageMessage(shell, nullptr);
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(LinuxShellControllerTest, MessageFromAnotherShellIsIgnored) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell + 5, kWidth320);
  controller_.OnShellPageMessage(0, kWidth320);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(LinuxShellControllerTest, RootIsTheIndexPage) {
  Resource root = Fetch("/");
  EXPECT_TRUE(root.found);
  EXPECT_EQ("<html>index</html>", root.body);
}

TEST_F(LinuxShellControllerTest, KnownFilesAreServedByPath) {
  Resource file = Fetch("/a/b.js");
  EXPECT_TRUE(file.found);
  EXPECT_EQ("js", file.body);
}

TEST_F(LinuxShellControllerTest, UnknownOrOddPathsAreNotFound) {
  for (const char* path : {"/nope", "", "index.html", "//", "/index.html/",
                           "/../index.html", "/a"}) {
    Resource resource = Fetch(path);
    EXPECT_FALSE(resource.found) << path;
    EXPECT_EQ("", resource.body) << path;
  }
  bool found = true;
  CollectingSink sink;
  controller_.GetShellResource(nullptr, &sink, &found);
  EXPECT_FALSE(found);
}

// The user's close (header rules 10, 17-19; Mac SpaceManager.swift
// shellRequestedClose): the client asks for the close and the shell stays
// alive until the framework says OnShellClosed.
TEST_F(LinuxShellControllerTest, CloseRequestAsksTheHostToRequestTheClose) {
  ShellId shell = Open();
  controller_.OnShellCloseRequested(shell);
  ASSERT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(shell, host_.close_requests[0]);
  EXPECT_TRUE(host_.closes.empty());  // Never the forced close.
}

TEST_F(LinuxShellControllerTest, ShellStaysAliveWhileTheCloseIsPending) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnShellCloseRequested(shell);
  EXPECT_TRUE(Handled(100));  // Still presented.
  controller_.OnShellPageMessage(shell, kRect);
  EXPECT_EQ(1u, host_.rects.size());
  controller_.OnShellPageMessage(shell, kWidth320);
  EXPECT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, framework_.ChromiumBrowser(101));
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CloseRequestForAnotherShellIsIgnored) {
  ShellId shell = Open();
  controller_.OnShellCloseRequested(shell + 1);
  controller_.OnShellCloseRequested(0);
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(LinuxShellControllerTest, CloseRequestWithoutAShellIsIgnored) {
  controller_.OnShellCloseRequested(1);
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(LinuxShellControllerTest, ClosedShellIsNeitherUsedNorRecreated) {
  ShellId shell = Open();
  controller_.OnShellCloseRequested(shell);
  DestroyShell(shell);
  controller_.OnShellCloseRequested(shell);
  controller_.OnShellPageMessage(shell, kWidth320);
  controller_.OnShellPageReady(shell);
  controller_.OnShellCloseCancelled(shell);
  controller_.OnProfileLoaded();
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_EQ(1, host_.create_calls);
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ShellClosedForAnotherShellIsIgnored) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnShellClosed(shell + 1);
  controller_.OnShellClosed(0);
  EXPECT_TRUE(Handled(100));
  EXPECT_EQ(shell, framework_.ChromiumBrowser(101));
}

TEST_F(LinuxShellControllerTest, ShellClosedClearsInstancesAndPresented) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  DestroyShell(shell);  // The instances' own closing notices are late or lost.
  EXPECT_FALSE(Handled(100));
  EXPECT_EQ(0, framework_.ChromiumBrowser(102));
  // By hand: a late second announcement of 101 is the point.
  controller_.OnBrowserWindowCreated(101, WindowKind::kUser);
  EXPECT_EQ(1u, host_.presents.size());
  controller_.OnBrowserWindowClosing(100);  // A late notice is harmless.
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ShellClosedDropsAWidthSetBeforeReady) {
  ShellId shell = Open();
  host_.page_ready = false;
  controller_.OnShellPageMessage(shell, kWidth320);
  DestroyShell(shell);
  host_.page_ready = true;
  controller_.OnShellPageReady(shell);
  EXPECT_TRUE(host_.posts.empty());
  ExpectNoDeadIds();
}

// A veto (rule 19): the shell stays, and the client must not leave it with
// nothing in the content area when instances remain.
TEST_F(LinuxShellControllerTest, CancelledPresentsTheLowestInstanceLeft) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(103);  // Presented first.
  framework_.ChromiumBrowser(102);
  framework_.ChromiumBrowser(101);
  controller_.OnShellCloseRequested(shell);
  CloseBrowser(103);  // The presented one closed, the others vetoed.
  ASSERT_EQ(1u, host_.presents.size());
  controller_.OnShellCloseCancelled(shell);
  ASSERT_EQ(2u, host_.presents.size());
  EXPECT_EQ(shell, host_.presents[1].shell);
  EXPECT_EQ(101, host_.presents[1].window);
  EXPECT_TRUE(Handled(101));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CancelledKeepsThePresentedInstance) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(101);
  framework_.ChromiumBrowser(100);  // Lower id, but 101 is presented.
  controller_.OnShellCloseRequested(shell);
  controller_.OnShellCloseCancelled(shell);
  EXPECT_EQ(1u, host_.presents.size());
  EXPECT_TRUE(Handled(101));
  EXPECT_FALSE(Handled(100));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CancelledWithNoInstanceLeftPresentsNothing) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnShellCloseRequested(shell);
  CloseBrowser(100);
  controller_.OnShellCloseCancelled(shell);
  EXPECT_TRUE(host_.presents.size() == 1u);
  EXPECT_EQ(shell, framework_.ChromiumBrowser(101));  // Still usable.
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CancelledForAnotherShellIsIgnored) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  CloseBrowser(100);
  // By hand: 101 attached and never announced is the point.
  host_.Attach(101, shell);
  controller_.OnShellCloseCancelled(shell + 1);
  controller_.OnShellCloseCancelled(0);
  EXPECT_EQ(1u, host_.presents.size());
}

TEST_F(LinuxShellControllerTest, CancelledWithARefusedPresentLeavesNothing) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  CloseBrowser(100);
  host_.present_succeeds = false;
  controller_.OnShellCloseCancelled(shell);
  EXPECT_EQ(2u, host_.presents.size());
  EXPECT_FALSE(Handled(101));
  host_.present_succeeds = true;
  controller_.OnShellCloseCancelled(shell);  // Tries again.
  EXPECT_EQ(3u, host_.presents.size());
  EXPECT_TRUE(Handled(101));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ShowInsideThePresentOfACancelIsHandled) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  CloseBrowser(100);
  bool handled = false;
  host_.on_present = [&](ShellId, int64_t window) {
    controller_.OnHostedWindowShow(window, true, &handled);
  };
  controller_.OnShellCloseCancelled(shell);
  EXPECT_TRUE(handled);
}

TEST_F(LinuxShellControllerTest, ShellClosedInsideThePresentOfACancelIsSafe) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  CloseBrowser(100);
  host_.on_present = [this](ShellId id, int64_t) { DestroyShell(id); };
  controller_.OnShellCloseCancelled(shell);
  EXPECT_FALSE(Handled(101));
  controller_.OnShellCloseCancelled(shell);
  EXPECT_EQ(2u, host_.presents.size());
  ExpectNoDeadIds();
}

// Re-entrancy (header rules 5-7): the host calls back from inside the call
// the client made, here by delivering the user's close request.
TEST_F(LinuxShellControllerTest, CloseInsideShowShellIsSafe) {
  host_.on_show = [this](ShellId shell) {
    controller_.OnShellCloseRequested(shell);
    DestroyShell(shell);
    controller_.OnShellCloseRequested(shell);
    DestroyShell(shell);
  };
  controller_.OnProfileLoaded();
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(0, host_.dead_id_calls);
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
}

TEST_F(LinuxShellControllerTest, CloseInsidePostToShellPageIsSafe) {
  ShellId shell = Open();
  host_.on_post = [this](ShellId id) {
    controller_.OnShellCloseRequested(id);
    DestroyShell(id);
  };
  controller_.OnShellPageMessage(shell, kWidth320);
  controller_.OnShellPageMessage(shell, kWidth320);
  EXPECT_EQ(1u, host_.posts.size());
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(LinuxShellControllerTest, WidthInsidePostToShellPageIsAnsweredAgain) {
  ShellId shell = Open();
  int depth = 0;
  host_.on_post = [&](ShellId id) {
    if (++depth < 3) {
      controller_.OnShellPageMessage(id, kWidth320);
    }
  };
  controller_.OnShellPageMessage(shell, kWidth320);
  EXPECT_EQ(3u, host_.posts.size());
  EXPECT_EQ(0, host_.dead_id_calls);
  for (const auto& post : host_.posts) {
    EXPECT_TRUE(JsonEq(kSidebar320, post.json));
  }
}

TEST_F(LinuxShellControllerTest, CloseRequestInsideTheStateOfReadyIsSafe) {
  ShellId shell = Open();
  host_.on_post = [this](ShellId id) { controller_.OnShellCloseRequested(id); };
  controller_.OnShellPageReady(shell);
  EXPECT_EQ(1u, host_.posts.size());
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(LinuxShellControllerTest, NeedsShellAnswersWithTheOpenShell) {
  // By hand: the shell question alone is the point.
  EXPECT_EQ(0, controller_.OnBrowserNeedsShell(100));  // No shell yet.
  ShellId shell = Open();
  EXPECT_EQ(shell, controller_.OnBrowserNeedsShell(101));
  EXPECT_EQ(shell, controller_.OnBrowserNeedsShell(102));
}

TEST_F(LinuxShellControllerTest, NeedsShellAnswersZeroAfterTheShellClosed) {
  ShellId shell = Open();
  DestroyShell(shell);
  // By hand: the shell question alone is the point.
  EXPECT_EQ(0, controller_.OnBrowserNeedsShell(100));
}

TEST_F(LinuxShellControllerTest, NeedsShellInsideCreateShellAnswersZero) {
  // By hand: the shell question alone is the point.
  host_.on_create = [this] {
    host_.on_create = nullptr;
    EXPECT_EQ(0, controller_.OnBrowserNeedsShell(100));
  };
  controller_.OnProfileLoaded();
  EXPECT_EQ(0u, host_.presents.size());
}

TEST_F(LinuxShellControllerTest, NeedsShellRefusesAnInvalidWindowId) {
  Open();
  // By hand: the shell question alone is the point.
  EXPECT_EQ(0, controller_.OnBrowserNeedsShell(0));
  EXPECT_EQ(0, controller_.OnBrowserNeedsShell(-3));
}

TEST_F(LinuxShellControllerTest, UserAndSpaceWindowsArePresentedInTheirShell) {
  ShellId shell = Open();
  EXPECT_EQ(shell, framework_.ChromiumBrowser(100));
  ASSERT_EQ(1u, host_.presents.size());
  EXPECT_EQ(shell, host_.presents[0].shell);
  EXPECT_EQ(100, host_.presents[0].window);
}

TEST_F(LinuxShellControllerTest, SpaceWindowIsPresented) {
  ShellId shell = Open();
  // A kSpace Browser comes with a request token; 1 stands for one (without
  // Spaces this controller asks for none itself).
  framework_.RequestedBrowser(100, 1);
  ASSERT_EQ(1u, host_.presents.size());
  EXPECT_EQ(shell, host_.presents[0].shell);
  EXPECT_EQ(100, host_.presents[0].window);
}

TEST_F(LinuxShellControllerTest, OtherKindsAreNeverPresented) {
  Open();
  int64_t window = 100;
  for (WindowKind kind :
       {WindowKind::kPopup, WindowKind::kAgent, WindowKind::kShadow,
        WindowKind::kKiosk, WindowKind::kPeek, WindowKind::kReaderPanel}) {
    // Not an instance (the framework never asked): nothing to present. By
    // hand: the announcement without an attach is the point.
    controller_.OnBrowserWindowCreated(window, kind);
    // Even if the framework attached it, the kind keeps it hidden.
    framework_.Create({.window = window + 1, .kind = kind});
    window += 2;
  }
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_EQ(0, host_.bad_instance_calls);
}

TEST_F(LinuxShellControllerTest, WindowTheFrameworkDidNotAttachIsNotPresented) {
  Open();
  // By hand: the announcement without an attach is the point.
  controller_.OnBrowserWindowCreated(100, WindowKind::kUser);
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_EQ(0, host_.bad_instance_calls);
}

TEST_F(LinuxShellControllerTest, WindowCreatedBeforeTheShellIsNotPresented) {
  EXPECT_EQ(0, framework_.ChromiumBrowser(100));
  Open();
  // The announcement of that window arrives again once a shell exists (by
  // hand: that second announcement is the point).
  controller_.OnBrowserWindowCreated(100, WindowKind::kUser);
  EXPECT_TRUE(host_.presents.empty());
  EXPECT_FALSE(Handled(100));
  EXPECT_EQ(0, host_.bad_instance_calls);
}

TEST_F(LinuxShellControllerTest, OnlyTheFirstInstanceIsPresented) {
  Open();
  framework_.ChromiumBrowser(100);
  // Token 1: as in SpaceWindowIsPresented.
  framework_.RequestedBrowser(101, 1);
  framework_.ChromiumBrowser(102);
  ASSERT_EQ(1u, host_.presents.size());
  EXPECT_EQ(100, host_.presents[0].window);
}

TEST_F(LinuxShellControllerTest, TheSameWindowAnnouncedTwiceIsPresentedOnce) {
  Open();
  framework_.ChromiumBrowser(100);
  // By hand: the second announcement is the point.
  controller_.OnBrowserWindowCreated(100, WindowKind::kUser);
  EXPECT_EQ(1u, host_.presents.size());
}

TEST_F(LinuxShellControllerTest, ShowIsHandledOnlyForThePresentedInstance) {
  Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  EXPECT_TRUE(Handled(100));
  EXPECT_FALSE(Handled(101));  // Attached, not presented.
  EXPECT_FALSE(Handled(999));  // Unknown.
  EXPECT_FALSE(Handled(0));
}

TEST_F(LinuxShellControllerTest, ShowIsNotHandledWhenNothingWasPresented) {
  Open();
  // By hand: announced without an attach.
  controller_.OnBrowserWindowCreated(100, WindowKind::kUser);  // Not attached.
  EXPECT_FALSE(Handled(100));
  framework_.Create({.window = 101, .kind = WindowKind::kPopup});
  EXPECT_FALSE(Handled(101));
}

TEST_F(LinuxShellControllerTest, ShowAnswersTheSameWhetherOrNotItActivates) {
  Open();
  framework_.ChromiumBrowser(100);
  bool handled = false;
  controller_.OnHostedWindowShow(100, /*activate=*/false, &handled);
  EXPECT_TRUE(handled);
}

TEST_F(LinuxShellControllerTest, ShowToleratesANullHandledPointer) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnHostedWindowShow(100, true, nullptr);
  EXPECT_TRUE(Handled(100));  // Still the presented instance afterwards.
}

TEST_F(LinuxShellControllerTest, ClosingThePresentedInstanceForgetsIt) {
  Open();
  framework_.ChromiumBrowser(100);
  CloseBrowser(100);
  EXPECT_FALSE(Handled(100));
  EXPECT_EQ(1u, host_.presents.size());  // Nothing else was presented.
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ClosingAnInstanceDoesNotPresentAnother) {
  Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  CloseBrowser(100);
  EXPECT_EQ(1u, host_.presents.size());
  EXPECT_FALSE(Handled(101));
}

TEST_F(LinuxShellControllerTest, ClosingAHiddenInstanceKeepsThePresentedOne) {
  Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  CloseBrowser(101);
  EXPECT_TRUE(Handled(100));
  EXPECT_FALSE(Handled(101));
}

TEST_F(LinuxShellControllerTest, ClosingAnUnknownWindowIsHarmless) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnBrowserWindowClosing(555);
  controller_.OnBrowserWindowClosing(0);
  EXPECT_TRUE(Handled(100));
}

// A Linux choice: with nothing presented, the next normal
// window that arrives is presented (otherwise Ctrl+N after the last instance
// closed would stay hidden for good). It is not an automatic switch.
TEST_F(LinuxShellControllerTest,
       NewWindowAfterThePresentedOneClosedIsPresented) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  CloseBrowser(100);
  framework_.ChromiumBrowser(101);
  ASSERT_EQ(2u, host_.presents.size());
  EXPECT_EQ(shell, host_.presents[1].shell);
  EXPECT_EQ(101, host_.presents[1].window);
  EXPECT_TRUE(Handled(101));
}

TEST_F(LinuxShellControllerTest, RefusedPresentLeavesNothingPresented) {
  Open();
  host_.present_succeeds = false;
  framework_.ChromiumBrowser(100);
  EXPECT_EQ(1u, host_.presents.size());
  EXPECT_FALSE(Handled(100));
}

TEST_F(LinuxShellControllerTest,
       WindowCreatedAfterTheShellClosedIsNotPresented) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  DestroyShell(shell);
  // By hand: a second announcement after the shell closed is the point.
  controller_.OnBrowserWindowCreated(100, WindowKind::kUser);
  framework_.ChromiumBrowser(101);
  EXPECT_EQ(1u, host_.presents.size());
  EXPECT_FALSE(Handled(100));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ClosingTheShellUnpresentsItsInstance) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  DestroyShell(shell);
  EXPECT_FALSE(Handled(100));
  CloseBrowser(100);  // A late notice, as the instances close with the shell.
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ContentRectIsForwardedWithExactIntegers) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell, kRect);
  ASSERT_EQ(1u, host_.rects.size());
  EXPECT_EQ(shell, host_.rects[0].shell);
  EXPECT_EQ(240, host_.rects[0].x);
  EXPECT_EQ(3, host_.rects[0].y);
  EXPECT_EQ(1040, host_.rects[0].width);
  EXPECT_EQ(797, host_.rects[0].height);
  EXPECT_TRUE(host_.posts.empty());  // It is not answered.
}

TEST_F(LinuxShellControllerTest, EveryContentRectIsForwardedInOrder) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4})");
  controller_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"content_rect","x":5,"y":6,"width":7,"height":8})");
  ASSERT_EQ(2u, host_.rects.size());
  EXPECT_EQ(1, host_.rects[0].x);
  EXPECT_EQ(5, host_.rects[1].x);
  EXPECT_EQ(8, host_.rects[1].height);
}

TEST_F(LinuxShellControllerTest, BadContentRectsAreIgnored) {
  ShellId shell = Open();
  const char* const kBad[] = {
      R"({"v":1,"type":"content_rect","x":-1,"y":2,"width":3,"height":4})",
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":-4})",
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3})",
      R"({"v":1,"type":"content_rect","x":1.5,"y":2,"width":3,"height":4})",
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":2147483648})",
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":100001})",
      R"({"v":1,"type":"content_rect","x":"1","y":2,"width":3,"height":4})",
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4)",
      R"({"type":"rect","x":1,"y":2,"width":3,"height":4})",
      "not json",
      ""};
  for (const char* message : kBad) {
    controller_.OnShellPageMessage(shell, message);
  }
  controller_.OnShellPageMessage(shell, nullptr);
  EXPECT_TRUE(host_.rects.empty());
}

TEST_F(LinuxShellControllerTest,
       ContentRectFromAnotherOrUnknownShellIsIgnored) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell + 1, kRect);
  controller_.OnShellPageMessage(0, kRect);
  EXPECT_TRUE(host_.rects.empty());
}

TEST_F(LinuxShellControllerTest, ContentRectBeforeTheShellIsKnownIsIgnored) {
  host_.on_create = [this] {
    host_.on_create = nullptr;
    controller_.OnShellPageMessage(host_.next_id, kRect);
  };
  controller_.OnProfileLoaded();
  EXPECT_TRUE(host_.rects.empty());
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(LinuxShellControllerTest, ContentRectAfterTheShellClosedIsIgnored) {
  ShellId shell = Open();
  DestroyShell(shell);
  controller_.OnShellPageMessage(shell, kRect);
  EXPECT_TRUE(host_.rects.empty());
  ExpectNoDeadIds();
}

// Re-entrancy: the host calls back from inside PresentInstance.
TEST_F(LinuxShellControllerTest, ShowInsidePresentInstanceIsHandled) {
  Open();
  bool handled = false;
  host_.on_present = [&](ShellId, int64_t window) {
    controller_.OnHostedWindowShow(window, true, &handled);
  };
  framework_.ChromiumBrowser(100);
  EXPECT_TRUE(handled);  // Chromium's Show runs inside the present.
}

TEST_F(LinuxShellControllerTest, CloseInsidePresentInstanceIsSafe) {
  ShellId shell = Open();
  host_.on_present = [this](ShellId id, int64_t) {
    controller_.OnShellCloseRequested(id);
    DestroyShell(id);
  };
  framework_.ChromiumBrowser(100);
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_FALSE(Handled(100));
  controller_.OnShellPageMessage(shell, kRect);
  framework_.ChromiumBrowser(101);
  EXPECT_TRUE(host_.rects.empty());
  EXPECT_EQ(1u, host_.presents.size());
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, WindowClosingInsidePresentInstanceIsSafe) {
  Open();
  host_.on_present = [this](ShellId, int64_t window) {
    host_.on_present = nullptr;
    CloseBrowser(window);
  };
  framework_.ChromiumBrowser(100);
  EXPECT_FALSE(Handled(100));
  framework_.ChromiumBrowser(101);  // Nothing is presented, so this one is.
  EXPECT_TRUE(Handled(101));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CloseInsideSetShellContentRectIsSafe) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  host_.on_rect = [this](ShellId id) {
    controller_.OnShellCloseRequested(id);
    DestroyShell(id);
    controller_.OnShellPageMessage(id, kRect);  // Nested: ignored, id is dead.
  };
  controller_.OnShellPageMessage(shell, kRect);
  controller_.OnShellPageMessage(shell, kRect);
  EXPECT_EQ(1u, host_.rects.size());
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_FALSE(Handled(100));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, NestedContentRectInsideRectIsForwarded) {
  ShellId shell = Open();
  int depth = 0;
  host_.on_rect = [&](ShellId id) {
    if (++depth < 3) {
      controller_.OnShellPageMessage(id, kRect);
    }
  };
  controller_.OnShellPageMessage(shell, kRect);
  EXPECT_EQ(3u, host_.rects.size());
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, CloseShellInsideShowShellKeepsInstancesOut) {
  host_.on_show = [this](ShellId shell) {
    // A Browser is created while ShowShell runs, then the shell is closed.
    framework_.ChromiumBrowser(100);
    controller_.OnShellCloseRequested(shell);
    DestroyShell(shell);
    framework_.ChromiumBrowser(101);
  };
  controller_.OnProfileLoaded();
  EXPECT_EQ(1u, host_.presents.size());
  EXPECT_EQ(100, host_.presents[0].window);
  ExpectNoDeadIds();
}

// Placeholder mode (shared ABI OnPlaceholderModeChanged; Mac
// windowDidEnterPlaceholderMode): the page is told about the presented
// instance only.
constexpr char kPlaceholderOn[] =
    R"({"v":1,"type":"state","state":{"placeholder":{"active":true}}})";
constexpr char kPlaceholderOff[] =
    R"({"v":1,"type":"state","state":{"placeholder":{"active":false}}})";

TEST_F(LinuxShellControllerTest, EnteringPlaceholderOnThePresentedPostsActive) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(100, true);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kPlaceholderOn, host_.posts[0].json));
}

TEST_F(LinuxShellControllerTest, LeavingPlaceholderPostsInactive) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(100, true);
  controller_.OnPlaceholderModeChanged(100, false);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kPlaceholderOff, host_.posts[1].json));
}

TEST_F(LinuxShellControllerTest, RepeatedStateIsNotPostedAgain) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(100, false);
  EXPECT_TRUE(host_.posts.empty());
  controller_.OnPlaceholderModeChanged(100, true);
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_EQ(1u, host_.posts.size());
}

TEST_F(LinuxShellControllerTest, PlaceholderOfAHiddenInstancePostsNothing) {
  Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  controller_.OnPlaceholderModeChanged(101, true);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(LinuxShellControllerTest, UnknownWindowPlaceholderIsIgnored) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(999, true);
  controller_.OnPlaceholderModeChanged(0, true);
  EXPECT_TRUE(host_.posts.empty());
  // And it left no trace that a later presented window could inherit.
  CloseBrowser(100);
  framework_.ChromiumBrowser(999);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(LinuxShellControllerTest, PresentingAnInstanceInPlaceholderPostsActive) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  controller_.OnPlaceholderModeChanged(101, true);  // Hidden: nothing yet.
  controller_.OnShellCloseRequested(shell);
  CloseBrowser(100);
  controller_.OnShellCloseCancelled(shell);  // Presents 101.
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kPlaceholderOn, host_.posts[0].json));
}

TEST_F(LinuxShellControllerTest, PresentedInstanceClosingClearsThePage) {
  Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(100, true);
  CloseBrowser(100);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kPlaceholderOff, host_.posts[1].json));
  // A fresh instance is not in placeholder mode.
  framework_.ChromiumBrowser(101);
  EXPECT_EQ(2u, host_.posts.size());
}

TEST_F(LinuxShellControllerTest, PresentingAnotherInstanceFollowsItsState) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  controller_.OnShellCloseRequested(shell);
  controller_.OnPlaceholderModeChanged(100, true);  // Posts on.
  CloseBrowser(100);                                // Posts off.
  controller_.OnShellCloseCancelled(shell);         // 101 is not in it.
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kPlaceholderOn, host_.posts[0].json));
  EXPECT_TRUE(JsonEq(kPlaceholderOff, host_.posts[1].json));
}

TEST_F(LinuxShellControllerTest, DroppedPlaceholderMessageIsSentOnReady) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  host_.page_ready = false;
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_EQ(1, host_.post_attempts);
  host_.page_ready = true;
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(
      SliceIs(host_.posts[0].json, "placeholder", R"({"active":true})"));
}

TEST_F(LinuxShellControllerTest, ReadyBeforeAnyPlaceholderSaysItIsOff) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnShellPageReady(shell);
  EXPECT_TRUE(JsonEq(kFullState, host_.posts.at(0).json));
}

TEST_F(LinuxShellControllerTest, PageReloadGetsTheStateAgain) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnPlaceholderModeChanged(100, true);
  controller_.OnShellPageReady(shell);  // The page reloaded and is ready.
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(
      SliceIs(host_.posts[1].json, "placeholder", R"({"active":true})"));
}

TEST_F(LinuxShellControllerTest, PlaceholderAfterTheShellClosedPostsNothing) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  DestroyShell(shell);
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(host_.posts.empty());
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ModeChangeInsideThePostIsSafe) {
  Open();
  framework_.ChromiumBrowser(100);
  int depth = 0;
  host_.on_post = [&](ShellId) {
    if (++depth == 1) {
      controller_.OnPlaceholderModeChanged(100, false);
    }
  };
  controller_.OnPlaceholderModeChanged(100, true);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kPlaceholderOn, host_.posts[0].json));
  EXPECT_TRUE(JsonEq(kPlaceholderOff, host_.posts[1].json));
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, ShellClosedInsideThePlaceholderPostIsSafe) {
  ShellId shell = Open();
  framework_.ChromiumBrowser(100);
  host_.on_post = [this](ShellId id) { DestroyShell(id); };
  controller_.OnPlaceholderModeChanged(100, true);
  controller_.OnPlaceholderModeChanged(100, false);
  controller_.OnShellPageReady(shell);
  EXPECT_EQ(1u, host_.posts.size());
  ExpectNoDeadIds();
}

TEST_F(LinuxShellControllerTest, PlaceholderInsidePresentInstanceIsSafe) {
  Open();
  host_.on_present = [this](ShellId, int64_t window) {
    controller_.OnPlaceholderModeChanged(window, true);
  };
  framework_.ChromiumBrowser(100);
  // Whatever order the host used, the page ends up knowing the instance is
  // in placeholder mode.
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_TRUE(JsonEq(kPlaceholderOn, host_.posts.back().json));
  ExpectNoDeadIds();
}

}  // namespace
}  // namespace phi_client
