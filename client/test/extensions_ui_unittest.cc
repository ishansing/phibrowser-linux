// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The extensions module alone, driven through its interface
// with a fake of the narrow host it is given: that it stands without the
// shell controller. What the row, the popup and the menus do for the user
// is proved through the controller
// (linux_shell_controller_extensions_unittest.cc); these show the module's
// own contract: the list comes from the Browser presented at that moment
// and is sent as the page's slice, a call out that re-enters
// leaves nothing dangling, a read asked for during a read comes after it, a
// forgotten window's state is gone and late answers do nothing, and the two
// toggles.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/extension_list.h"
#include "client/extensions_ui.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;
constexpr ShellId kOther = 8;
const char kA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const char kB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

// One row of ListExtensionsJson (the header's format).
std::string Row(const char* id, bool enabled = true) {
  return std::string("{\"id\":\"") + id +
         "\",\"name\":\"N\",\"version\":\"1.0\",\"pinned\":true,"
         "\"pinnedIndex\":0,\"forcePinned\":false,\"badgeText\":\"\","
         "\"badgeBackground\":\"#FFFF0000\",\"badgeTextColor\":\"#FF202124\","
         "\"visible\":true,\"enabled\":" +
         (enabled ? "true" : "false") + ",\"grayscale\":false}";
}

class ExtensionsUiTest : public testing::Test {
 protected:
  ExtensionsUiTest()
      : host_(&port_), extensions_(std::make_unique<ExtensionsUi>(host_)) {
    host_.presented[kShell] = 100;
    host_.tabs.extensions_json[100] = "[" + Row(kA) + "]";
    host_.tabs.extensions_json[200] = "[" + Row(kB) + "]";
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
  }

  // The window goes, as the controller's ForgetWindow tells it.
  void CloseWindow(ShellId shell = kShell) {
    host_.presented.erase(shell);
    extensions_->ForgetWindow(shell);
  }
  // The ids of the window's slice.
  std::vector<std::string> Ids(ShellId shell = kShell) {
    std::vector<std::string> ids;
    for (const ExtensionItem& item : extensions_->List(shell)) {
      ids.push_back(item.id);
    }
    return ids;
  }
  int Reads(int64_t browser) {
    return host_.tabs.CountCalls("extensions " + std::to_string(browser));
  }
  // The page's extensions menu action: the button's box, 24 square.
  void OpenPopup() {
    PageAction anchor;
    anchor.kind = PageActionKind::kExtensionsMenu;
    anchor.x = 200;
    anchor.y = 32;
    anchor.width = 24;
    anchor.height = 24;
    anchor.view_width = 1000;
    anchor.view_height = 600;
    extensions_->OpenPopup(kShell, anchor);
  }
  // A click on the row's icon of `id`.
  void Click(const char* id) {
    PageAction action;
    action.kind = PageActionKind::kExtensionAction;
    action.extension = id;
    action.x = 10;
    action.y = 10;
    action.width = 24;
    action.height = 24;
    extensions_->OnAction(kShell, action);
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  std::unique_ptr<ExtensionsUi> extensions_;
};

TEST_F(ExtensionsUiTest, TheListIsReadFromTheBrowserPresentedAtThatMoment) {
  extensions_->SyncIfStale(kShell);
  EXPECT_EQ(Ids(), (std::vector<std::string>{kA}));
  EXPECT_TRUE(extensions_->HasList(kShell));
  EXPECT_EQ(host_.slices_sent, (std::vector<ShellId>{kShell}));
  // Read for that Browser: nothing is read again for it.
  extensions_->SyncIfStale(kShell);
  EXPECT_EQ(Reads(100), 1);
  // The window switched Spaces: the new Browser's list, sent again.
  host_.presented[kShell] = 200;
  extensions_->SyncIfStale(kShell);
  EXPECT_EQ(Ids(), (std::vector<std::string>{kB}));
  EXPECT_EQ(host_.slices_sent, (std::vector<ShellId>{kShell, kShell}));
  // The menu's answer is for the Browser it was read for only.
  EXPECT_EQ(extensions_->ListFor(kShell, 100).size(), 0u);
  EXPECT_EQ(extensions_->ListFor(kShell, 200).size(), 1u);
}

TEST_F(ExtensionsUiTest, WhatWasReadForABrowserNoLongerPresentedIsDropped) {
  host_.tabs.on_call = [this](const std::string& call) {
    if (call == "extensions 100") {
      host_.presented[kShell] = 200;
    }
  };
  extensions_->SyncIfStale(kShell);
  // Not kept and not sent: the list of 100 is not the presented one's.
  EXPECT_FALSE(extensions_->HasList(kShell));
  EXPECT_TRUE(host_.slices_sent.empty());
  host_.tabs.on_call = nullptr;
  extensions_->SyncIfStale(kShell);
  EXPECT_EQ(Ids(), (std::vector<std::string>{kB}));
}

TEST_F(ExtensionsUiTest, TheWindowGoingDuringTheReadLeavesNothingBehind) {
  host_.tabs.on_call = [this](const std::string& call) {
    if (call == "extensions 100") {
      CloseWindow();
    }
  };
  extensions_->SyncIfStale(kShell);
  EXPECT_TRUE(host_.slices_sent.empty());
  EXPECT_FALSE(extensions_->HasList(kShell));
}

TEST_F(ExtensionsUiTest, TheWindowGoingWhileItsPopupClosesAsksNoMenu) {
  extensions_->SyncIfStale(kShell);
  host_.tabs.on_closing = [this](const std::string& call) {
    if (call == "close_extension_popup 100") {
      CloseWindow();
    }
  };
  extensions_->OnContext(kShell, kA, 5, 5);
  EXPECT_TRUE(host_.menus.empty());
}

TEST_F(ExtensionsUiTest, AReadAskedForDuringAReadComesAfterIt) {
  host_.presented[kOther] = 300;
  host_.tabs.extensions_json[300] = "[" + Row(kB) + "]";
  int reads_of_300_inside = -1;
  host_.tabs.on_call = [&](const std::string& call) {
    if (call == "extensions 100") {
      host_.tabs.on_call = nullptr;
      extensions_->OnExtensionsChanged({kOther, kShell});
      reads_of_300_inside = Reads(300);
    }
  };
  extensions_->SyncIfStale(kShell);
  EXPECT_EQ(reads_of_300_inside, 0);
  // Afterwards: the other window once, and this one once more.
  EXPECT_EQ(Reads(300), 1);
  EXPECT_EQ(Reads(100), 2);
  EXPECT_EQ(Ids(kOther), (std::vector<std::string>{kB}));
}

TEST_F(ExtensionsUiTest, AForgottenWindowsStateIsGone) {
  extensions_->SyncIfStale(kShell);
  extensions_->OnButtonReported(kShell, {1, 2, 3, 4});
  ASSERT_TRUE(extensions_->HasList(kShell));
  // Forgotten while the host still answers for the shell.
  extensions_->ForgetWindow(kShell);
  EXPECT_FALSE(extensions_->HasList(kShell));
  EXPECT_TRUE(extensions_->List(kShell).empty());
  OverlayRect box;
  EXPECT_FALSE(extensions_->ReportedButton(kShell, &box));
}

TEST_F(ExtensionsUiTest, LateAnswersOfAGoneWindowOrModuleDoNothing) {
  extensions_->SyncIfStale(kShell);
  extensions_->OnContext(kShell, kA, 5, 5);
  ASSERT_EQ(host_.menus.size(), 1u);
  OpenPopup();
  const std::string open = port_.posts.back().json;
  ASSERT_NE(OverlayId(open), 0u);
  const std::string id = std::to_string(OverlayId(open));
  CloseWindow();
  const size_t page_posts = host_.page_posts.size();
  // The popup's "manage" button answers after the window went: nothing is
  // told to the gone window's page and no tab opens.
  host_.Overlay().OnOverlayMessage(
      kShell,
      "{\"v\":1,\"type\":\"button\",\"id\":" + id + ",\"button\":\"manage\"}");
  EXPECT_EQ(host_.page_posts.size(), page_posts);
  EXPECT_EQ(host_.tabs.CountCalls("open 100 chrome://extensions"), 0);
  // The menu's completion after the window went, and after the module went.
  ExtensionsUi::OnMenuClosed(host_.menus[0]);
  host_.presented[kShell] = 100;
  extensions_->SyncIfStale(kShell);
  extensions_->OnContext(kShell, kA, 5, 5);
  ASSERT_EQ(host_.menus.size(), 2u);
  extensions_.reset();
  ExtensionsUi::OnMenuClosed(host_.menus[1]);
}

TEST_F(ExtensionsUiTest, ThePressOnTheButtonThatClosedThePopupOpensNone) {
  OpenPopup();
  ASSERT_TRUE(host_.Overlay().ExtensionsOpen(kShell));
  extensions_->NotePress(kShell, 210, 40);  // on the button
  host_.Overlay().OnOutsidePress(kShell);
  ASSERT_FALSE(host_.Overlay().ExtensionsOpen(kShell));
  extensions_->OnButtonPress(kShell, true);
  OpenPopup();  // that press's click
  EXPECT_FALSE(host_.Overlay().ExtensionsOpen(kShell));
  OpenPopup();  // the next click
  EXPECT_TRUE(host_.Overlay().ExtensionsOpen(kShell));
}

TEST_F(ExtensionsUiTest, TheClickOfThePressThatClosedAnIconsPopupRunsNothing) {
  extensions_->SyncIfStale(kShell);
  Click(kA);
  ASSERT_EQ(host_.triggers.size(), 1u);
  // Chromium's popup took the keyboard, and a press on the icon closed it.
  host_.now_ms += 60;
  extensions_->OnShellActivation(kShell, false);
  host_.now_ms += 500;
  extensions_->OnShellActivation(kShell, true);
  host_.now_ms += 60;
  Click(kA);  // that press's click
  EXPECT_EQ(host_.triggers.size(), 1u);
  Click(kA);  // the next click
  EXPECT_EQ(host_.triggers.size(), 2u);
  // A click later than 1 s after the close is a new one.
  host_.now_ms += 60;
  extensions_->OnShellActivation(kShell, false);
  extensions_->OnShellActivation(kShell, true);
  host_.now_ms += 1001;
  Click(kA);
  EXPECT_EQ(host_.triggers.size(), 3u);
}

TEST_F(ExtensionsUiTest, ADeactivationInsideTheTriggerIsThatActionsPopup) {
  extensions_->SyncIfStale(kShell);
  // Chromium's popup may take the keyboard before the trigger returns: what
  // the toggle needs is recorded before the call.
  host_.on_trigger = [this] { extensions_->OnShellActivation(kShell, false); };
  Click(kA);
  ASSERT_EQ(host_.triggers.size(), 1u);
  host_.now_ms += 500;
  extensions_->OnShellActivation(kShell, true);
  host_.now_ms += 60;
  Click(kA);  // the click of the press that closed it
  EXPECT_EQ(host_.triggers.size(), 1u);
}

TEST_F(ExtensionsUiTest, TheWindowGoingDuringATriggerKeepsNothingOfIt) {
  extensions_->SyncIfStale(kShell);
  host_.on_trigger = [this] {
    CloseWindow();
    host_.presented[kShell] = 100;  // the host answers for the id again
  };
  Click(kA);
  ASSERT_EQ(host_.triggers.size(), 1u);
  // Nothing was written back after the call: the state is a new one.
  EXPECT_FALSE(extensions_->HasList(kShell));
}

TEST_F(ExtensionsUiTest, AMenuThatClosedIsNotCancelledAgain) {
  extensions_->SyncIfStale(kShell);
  extensions_->OnContext(kShell, kA, 5, 5);
  ASSERT_EQ(host_.menus.size(), 1u);
  const std::string cancel =
      "cancel_extension_menu 100 " + std::to_string(host_.menus[0]);
  ExtensionsUi::OnMenuClosed(host_.menus[0]);
  extensions_->CloseChromiumUi(kShell);
  EXPECT_EQ(host_.tabs.CountClosing(cancel), 0);
  // One still open is cancelled.
  extensions_->OnContext(kShell, kA, 5, 5);
  ASSERT_EQ(host_.menus.size(), 2u);
  extensions_->CloseChromiumUi(kShell);
  EXPECT_EQ(host_.tabs.CountClosing("cancel_extension_menu 100 " +
                                    std::to_string(host_.menus[1])),
            1);
}

// The module, not the controller, registers for the overlay's notice that
// an item of ours opens, and only while it lives.
TEST_F(ExtensionsUiTest, AnOverlayItemOpeningClosesChromiumsUiWhileItLives) {
  MenuSpec menu;
  MenuItem item;
  item.id = "a";
  item.label = "a";
  menu.items = {item};
  host_.Overlay().OpenMenu(kShell, menu, {});
  EXPECT_EQ(host_.tabs.CountClosing("close_extension_popup 100"), 1);
  extensions_.reset();
  host_.Overlay().OpenMenu(kShell, menu, {});
  EXPECT_EQ(host_.tabs.CountClosing("close_extension_popup 100"), 1);
}

}  // namespace
}  // namespace phi_client
