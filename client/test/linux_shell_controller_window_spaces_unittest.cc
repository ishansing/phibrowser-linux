// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which of the two answers of client/window_spaces.h a call site uses, in the
// one state where they differ: a switch under way to a Space whose Browser
// exists. SelectSpace has set the window's current Space (the sidebar is
// sent first) and has not yet presented the new Space's Browser, so the
// old Space's Browser is still the presented one. Each test re-enters the
// controller from the page post of that moment (any callback may re-enter,
// shell header rules 5-7) and checks the answer the site uses today. These
// pin today's behaviour; they are not requirements of a new one.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int32_t kVk1 = 0x31;
constexpr int32_t kVk2 = 0x32;
constexpr int32_t kVk3 = 0x33;

ProfileInfo Profile(const char* id, const char* name) {
  ProfileInfo info;
  info.id = id;
  info.name = name;
  return info;
}

BookmarkNode Mark(const char* guid, const char* url) {
  BookmarkNode node;
  node.guid = guid;
  node.title = guid;
  node.url = url;
  return node;
}

class WindowSpacesControllerTest : public testing::Test {
 protected:
  WindowSpacesControllerTest() : controller_(&host_, &NoResource, 10, 21) {
    // home and third share a profile, work has its own.
    source_.spaces = {Space("default-space", "Default"), Space("s2", "Work"),
                      Space("s3", "Default")};
    source_.bookmarks.Tree("default-space") = {Mark("m1", "https://m1/")};
    source_.bookmarks.Tree("s2") = {Mark("m2", "https://m2/")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetOverlayPort(&port_);
    controller_.SetProfiles(
        {Profile("Default", "Your Phi"), Profile("Work", "Work")});
  }
  void TearDown() override { host_.RunTasks(); }

  // One window whose three Spaces all have a Browser (100, 200, 300),
  // showing default-space with Browser 100 again.
  ShellId Start() {
    tabs_.windows[100] = ThreeTabs();
    tabs_.windows[200] = ThreeTabs();
    tabs_.windows[300] = ThreeTabs();
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    controller_.OnShellPageReady(shell_);
    host_.RunTasks();
    Key(100, kVk2);
    framework_.RequestedBrowser(200, 1, "Work");
    host_.RunTasks();
    Key(200, kVk3);
    framework_.RequestedBrowser(300, 2);
    host_.RunTasks();
    Key(300, kVk1);
    EXPECT_EQ(host_.presents.back().window, 100);
    return shell_;
  }
  void Key(int64_t window, int32_t vk) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, /*shift=*/false,
                          /*alt=*/false, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  void Page(const std::string& json) {
    controller_.OnShellPageMessage(shell_, json.c_str());
  }
  // The page's press on s2 in the strip (default-space to s2, whose Browser
  // 200 exists; not a key, which would close an open menu first); `act`
  // runs once, from the first page post of the switch: s2 is the current
  // Space, Browser 100 (default-space) still the presented one.
  void DuringTheSwitchToS2(const std::function<void()>& act) {
    bool fired = false;
    host_.on_post = [&](ShellId shell) {
      if (fired || shell != shell_) {
        return;
      }
      fired = true;
      // Not presented yet: this is the moment in the middle.
      EXPECT_EQ(host_.presents.back().window, 100);
      act();
    };
    Page("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
    host_.RunTasks();
    host_.on_post = nullptr;
    EXPECT_TRUE(fired);
  }
  void ChooseInLastMenu(const char* item) {
    std::string open;
    for (size_t i = port_.posts.size(); i-- > 0;) {
      if (port_.posts[i].json.find("\"kind\":\"menu\"") != std::string::npos) {
        open = port_.posts[i].json;
        break;
      }
    }
    ASSERT_FALSE(open.empty());
    const std::string id = std::to_string(OverlayId(open));
    controller_.OnOverlayMessage(
        shell_, ("{\"v\":1,\"type\":\"choose\",\"id\":" + id + ",\"item\":\"" +
                 item + "\"}")
                    .c_str());
  }
  bool Called(const std::string& call) const {
    for (const std::string& made : tabs_.calls) {
      if (made == call) {
        return true;
      }
    }
    return false;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// (b) The bookmark section, like the pinned cells, is the presented
// Browser's Space's (WhereOf, linux_shell_pinned.cc:89-106; Mac: the
// session's own BrowserState): a press on its header in the middle of the
// switch toggles the section the page shows, default-space's.
TEST_F(WindowSpacesControllerTest, MidSwitchTheBookmarkHeaderIsThePresented) {
  Start();
  const size_t before = source_.bookmarks.calls.size();
  DuringTheSwitchToS2([&] { Page("{\"v\":1,\"type\":\"bm_root_toggle\"}"); });
  ASSERT_EQ(source_.bookmarks.calls.size(), before + 1);
  EXPECT_EQ(source_.bookmarks.calls.back(), "collapse default-space");
}

// (c) Move to Space takes the Space a tab leaves from the current Space
// (linux_shell_menus.cc:540), though the tab is the presented Browser's.
// Pinned as it is: from default-space's Browser to s3, the same profile, the
// live page is not moved (Default to Default) but reopened, because s2
// (Work) is taken as the source. Mac's source is the session's own state
// (Tab+Sidebar.swift:918-926). A known finding, not fixed here.
TEST_F(WindowSpacesControllerTest,
       MidSwitchMoveToSpaceTakesTheCurrentAsSource) {
  Start();
  Page("{\"v\":1,\"type\":\"tab_menu\",\"id\":1,\"x\":30,\"y\":40}");
  host_.RunTasks();
  DuringTheSwitchToS2([&] { ChooseInLastMenu("move:s3"); });
  EXPECT_TRUE(Called("open 300 https://t1/"));
  EXPECT_FALSE(Called("move 100 1 300"));
}

// (a) A new Space goes after the current one (CreateSpace's source).
TEST_F(WindowSpacesControllerTest, MidSwitchANewSpaceGoesAfterTheCurrent) {
  Start();
  DuringTheSwitchToS2([&] {
    Page(
        "{\"v\":1,\"type\":\"space_create\",\"name\":\"X\",\"icon\":\"\","
        "\"theme\":\"mint\",\"color\":\"#112233\",\"profile\":\"Default\"}");
  });
  ASSERT_EQ(source_.created.size(), 1U);
  EXPECT_EQ(source_.created[0].second, "s2");
}

}  // namespace
}  // namespace phi_client
