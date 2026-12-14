// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search in the controller: its entries (Ctrl+Shift+A
// and the "..." menu's "Search Tabs\u2026"), the key's toggle, Ctrl+W with it
// open, the address panel before it, a dialog, and a row's run, driven
// through the controller's public interface with the page's and the overlay
// page's messages.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/app_menu.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::ShellId;

constexpr int32_t kVkA = 0x41;
constexpr int32_t kVkW = 0x57;
constexpr int32_t kVkL = 0x4C;

const char kSearchJson[] =
    "{\"openTabs\":[{\"tabId\":1,\"windowId\":100,\"index\":0,\"title\":"
    "\"one\","
    "\"url\":\"https://one/\",\"active\":true,\"hostWindow\":true},"
    "{\"tabId\":7,\"windowId\":300,\"index\":0,\"title\":\"far\","
    "\"url\":\"https://far/\",\"active\":true,\"hostWindow\":false}],"
    "\"recentlyClosed\":[]}";

class TabSearchControllerTest : public testing::Test {
 protected:
  TabSearchControllerTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    tabs_.search_json[100] = kSearchJson;
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100.
  ShellId Start() {
    tabs_.windows[100] = ThreeTabs();
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return shell;
  }
  void Key(ShellId shell, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, 100, vk, modifiers, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  void CtrlShiftA(ShellId shell) {
    Key(shell, kVkA, kShellKeyCtrl | kShellKeyShift);
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  std::string LastOpen(ShellId shell, const char* kind) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        return json;
      }
    }
    return "";
  }
  static uint32_t IdOf(const std::string& open) { return OverlayId(open); }
  void Choose(ShellId shell, const char* kind, const std::string& item) {
    const std::string open = LastOpen(shell, kind);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  size_t Calls(const std::string& prefix) const {
    size_t n = 0;
    for (const std::string& call : tabs_.calls) {
      n += call.rfind(prefix, 0) == 0 ? 1 : 0;
    }
    return n;
  }
  bool Open(ShellId shell) {
    return controller_.overlay().TabSearchOpen(shell);
  }
  // The head row's Search Tabs button (Balanced), 24 square at (200, 8):
  // its click, the page's word that a press reached it with its box, and a
  // press the framework reports outside the overlay (rule 43).
  void SearchClick(ShellId shell) {
    Page(
        shell,
        R"({"v":1,"type":"search_tabs","x":200,"y":8,"width":24,"height":24})");
  }
  void SearchPress(ShellId shell, bool left = true) {
    Page(shell, std::string(R"({"v":1,"type":"search_tabs_press","left":)") +
                    (left ? "true" : "false") +
                    R"(,"x":200,"y":8,"width":24,"height":24})");
  }
  void OutsidePress(ShellId shell, int x, int y) {
    controller_.OnOverlayOutsidePress(shell, x, y);
    host_.RunTasks();
  }
  // A real press of the button: the framework's report while an overlay
  // item is up, then the page's word, then its click.
  void PressButton(ShellId shell) {
    if (Open(shell)) {
      OutsidePress(shell, 210, 18);
    }
    SearchPress(shell);
    SearchClick(shell);
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// Ctrl+Shift+A opens it with the presented Browser's tabs.
TEST_F(TabSearchControllerTest, CtrlShiftAOpensItWithThePresentedTabs) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  EXPECT_TRUE(Open(shell));
  EXPECT_EQ(Calls("searchtabs 100"), 1u);
  const std::string open = LastOpen(shell, "tab_search");
  EXPECT_NE(open.find("Ctrl+Shift+A"), std::string::npos);
  EXPECT_NE(open.find("far"), std::string::npos);
}

// Mac SSA:240-244: the command again hides it and returns.
TEST_F(TabSearchControllerTest, CtrlShiftAAgainClosesIt) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  ASSERT_TRUE(Open(shell));
  CtrlShiftA(shell);
  EXPECT_FALSE(Open(shell));
  EXPECT_EQ(Calls("searchtabs"), 1u);
}

// Mac SSA:67-71: Ctrl+W with it open only hides it; no tab closes.
TEST_F(TabSearchControllerTest, CtrlWOnlyClosesIt) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  ASSERT_TRUE(Open(shell));
  const size_t closes = Calls("close ") + commands_.calls.size();
  Key(shell, kVkW, kShellKeyCtrl);
  EXPECT_FALSE(Open(shell));
  EXPECT_EQ(Calls("close ") + commands_.calls.size(), closes);
  // Without it, Ctrl+W closes the tab as before.
  Key(shell, kVkW, kShellKeyCtrl);
  EXPECT_GT(Calls("close ") + commands_.calls.size(), closes);
}

// Mac SSA:246-248: an open address panel is hidden first, then it opens.
TEST_F(TabSearchControllerTest, TheAddressPanelClosesFirst) {
  const ShellId shell = Start();
  Page(shell,
       R"({"v":1,"type":"address_panel","text":"","x":8,"y":96,"width":460})");
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  CtrlShiftA(shell);
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell));
  EXPECT_TRUE(Open(shell));
}

// Mac SSA:135-138: the address panel opening hides it (Ctrl+L: every
// shortcut closes it first, then runs).
TEST_F(TabSearchControllerTest, CtrlLClosesIt) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  ASSERT_TRUE(Open(shell));
  Key(shell, kVkL, kShellKeyCtrl);
  EXPECT_FALSE(Open(shell));
}

// While a dialog is open every key is taken and nothing runs.
TEST_F(TabSearchControllerTest, NothingOpensUnderADialog) {
  const ShellId shell = Start();
  DialogSpec dialog;
  DialogButton ok;
  ok.id = "ok";
  dialog.buttons = {ok};
  ASSERT_GT(controller_.overlay().OpenDialog(shell, dialog, {}), 0u);
  CtrlShiftA(shell);
  EXPECT_FALSE(Open(shell));
  EXPECT_EQ(Calls("searchtabs"), 0u);
}

// The "..." menu's row opens the same panel (a Linux choice).
TEST_F(TabSearchControllerTest, TheMenuRowOpensIt) {
  const ShellId shell = Start();
  Page(shell,
       R"({"v":1,"type":"app_menu","x":250,"y":32,"width":24,"height":24})");
  // The menu reads it too, for History > Recently Closed (app_menu_ui.cc).
  const size_t before = Calls("searchtabs 100");
  Choose(shell, "menu", app_menu_id::kSearchTabs);
  EXPECT_TRUE(Open(shell));
  EXPECT_EQ(Calls("searchtabs 100"), before + 1);
}

// A row's run switches to its tab anywhere in the profile and the panel
// closes when that worked.
TEST_F(TabSearchControllerTest, ARowsRunSwitchesAndCloses) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  Choose(shell, "tab_search", "7");
  EXPECT_EQ(Calls("activatesearch 7"), 1u);
  EXPECT_FALSE(Open(shell));
}

// The head row's Search Tabs button opens tab search
// through the entry the menu row uses (TabSearchUi::Open), for its window.
TEST_F(TabSearchControllerTest, TheHeadRowButtonOpensItForItsWindowOnly) {
  const ShellId shell = Start();
  tabs_.windows[300] = ThreeTabs();
  tabs_.search_json[300] = kSearchJson;
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  ASSERT_NE(second, 0);
  ASSERT_NE(second, shell);
  controller_.OnOverlayReady(second);
  PressButton(second);
  EXPECT_TRUE(Open(second));
  EXPECT_FALSE(Open(shell));
  EXPECT_EQ(Calls("searchtabs 300"), 1u);
  EXPECT_EQ(Calls("searchtabs 100"), 0u);
}

// Mac SidebarHeaderView.swift:959-961 toggles: the press on the button that
// closed it (the framework's press outside the overlay comes first) does not
// open it again with its click (as the downloads button does).
TEST_F(TabSearchControllerTest, ASecondPressClosesItAndKeepsItClosed) {
  const ShellId shell = Start();
  PressButton(shell);
  ASSERT_TRUE(Open(shell));
  PressButton(shell);
  EXPECT_FALSE(Open(shell));
  EXPECT_EQ(Calls("searchtabs 100"), 1u);
}

TEST_F(TabSearchControllerTest, APressElsewhereClosesItAndTheButtonOpensIt) {
  const ShellId shell = Start();
  PressButton(shell);
  ASSERT_TRUE(Open(shell));
  OutsidePress(shell, 600, 400);
  EXPECT_FALSE(Open(shell));
  PressButton(shell);
  EXPECT_TRUE(Open(shell));
}

// A press that closed it and was let go off the button has no click; the
// next click of the button, with its own press, opens it.
TEST_F(TabSearchControllerTest, APressWithoutAClickDoesNotSwallowTheNextClick) {
  const ShellId shell = Start();
  PressButton(shell);
  ASSERT_TRUE(Open(shell));
  OutsidePress(shell, 210, 18);
  SearchPress(shell);
  ASSERT_FALSE(Open(shell));
  PressButton(shell);
  EXPECT_TRUE(Open(shell));
}

// Opened by the key (or the menu row): the button's first press closes it
// and its click does not open it again (Mac toggles whatever opened it).
TEST_F(TabSearchControllerTest, TheButtonClosesItWhenTheKeyOpenedIt) {
  const ShellId shell = Start();
  CtrlShiftA(shell);
  ASSERT_TRUE(Open(shell));
  PressButton(shell);
  EXPECT_FALSE(Open(shell));
}

// The button hangs it under its box (Mac toggleSearchTabs(attachedTo:),
// SpaceSessionController+Actions.swift:239-241); the key keeps it centred
// (:235-237), with no anchor.
TEST_F(TabSearchControllerTest, TheButtonAnchorsItAndTheKeyDoesNot) {
  const ShellId shell = Start();
  PressButton(shell);
  ASSERT_TRUE(Open(shell));
  EXPECT_TRUE(JsonEq(R"({"x":200,"y":8,"width":24,"height":24})",
                     Member(LastOpen(shell, "tab_search"), "anchor")));
  PressButton(shell);
  ASSERT_FALSE(Open(shell));
  CtrlShiftA(shell);
  ASSERT_TRUE(Open(shell));
  EXPECT_EQ("(absent)", Member(LastOpen(shell, "tab_search"), "anchor"));
}

// A right press on the button while it is open closes it (a press outside)
// and clicks nothing; a click from the keyboard, with no press, opens it.
TEST_F(TabSearchControllerTest, ARightPressArmsNothing) {
  const ShellId shell = Start();
  PressButton(shell);
  OutsidePress(shell, 210, 18);
  SearchPress(shell, /*left=*/false);
  ASSERT_FALSE(Open(shell));
  SearchClick(shell);
  EXPECT_TRUE(Open(shell));
}

}  // namespace
}  // namespace phi_client
