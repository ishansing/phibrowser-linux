// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search as an item of the overlay manager: opened,
// replaced and closed as the popups are, over the whole client area with the
// keyboard, taking the pointer only in the panel's box once the page reported
// it (shell rule 52), so that a press beside it reaches what is below (Mac
// SearchTabsContainerViewController.swift:136-161).

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/test/fake_overlay_port.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr phi_framework::ShellId kShell = 1;
constexpr phi_framework::ShellId kOther = 2;
const OverlayRect kFull{0, 0, 100000, 100000};

std::string Choose(uint32_t id, const std::string& item) {
  return "{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(id) +
         ",\"item\":\"" + item + "\"}";
}
std::string Dismiss(uint32_t id, const std::string& reason) {
  return "{\"v\":1,\"type\":\"dismiss\",\"id\":" + std::to_string(id) +
         ",\"reason\":\"" + reason + "\"}";
}
std::string Box(uint32_t id, int x, int y, int width, int height) {
  return "{\"v\":1,\"type\":\"pill_box\",\"id\":" + std::to_string(id) +
         ",\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y) +
         ",\"width\":" + std::to_string(width) +
         ",\"height\":" + std::to_string(height) + "}";
}

TabSearchSpec Sample() {
  TabSearchSpec spec;
  spec.hint = "Ctrl+Shift+A";
  spec.entries_json = "[]";
  return spec;
}

class TabSearchOverlayTest : public testing::Test {
 protected:
  TabSearchOverlayTest() : manager_(&port_) {
    manager_.SetContentArea(kShell, {260, 40, 740, 560});
    manager_.OnOverlayReady(kShell);
  }
  uint32_t Open() {
    return manager_.OpenTabSearch(
        kShell, Sample(),
        [this](const OverlayResult& result) { results_.push_back(result); },
        {[this](phi_framework::ShellId shell, const std::string& item) {
           runs_.emplace_back(shell, item);
         },
         [this](phi_framework::ShellId, const std::string& item) {
           closes_.push_back(item);
           return close_answer_;
         }});
  }
  bool Posted(const std::string& json) const {
    for (const auto& post : port_.posts) {
      if (post.json == json) {
        return true;
      }
    }
    return false;
  }

  // The close handler's calls and what it answers.
  std::vector<std::string> closes_;
  bool close_answer_ = true;
  FakeOverlayPort port_;
  OverlayManager manager_;
  std::vector<OverlayResult> results_;
  std::vector<std::pair<phi_framework::ShellId, std::string>> runs_;
};

// Mac adds it over the whole window, the sidebar included (SSA:258-275), with
// the keyboard in its field (SearchTabsViewController.swift:133-141): the
// overlay is the client area, with the focus, no shadow margin (the shadow is
// inside it); the page is told what to draw.
TEST_F(TabSearchOverlayTest, ItCoversTheClientAreaWithTheKeyboard) {
  const uint32_t id = Open();
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_TRUE(Posted(MakeOverlayOpenTabSearch(id, Sample())));
  EXPECT_TRUE(Posted(MakeOverlayLayout(0, 0)));
}

// Once the page reports the panel's box, the overlay takes the pointer there
// only: a press beside it is a press outside (rule 43) and reaches the page
// below. Until then it takes the whole area (the page reports a press there).
TEST_F(TabSearchOverlayTest, ThePanelsBoxIsWhereItTakesThePointer) {
  const uint32_t id = Open();
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  manager_.OnOverlayMessage(kShell, Box(id, 300, 241, 680, 57));
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{300, 241, 680, 57}}));
  const size_t shows = port_.shows.size();
  manager_.OnOverlayMessage(kShell, Box(id, 300, 241, 680, 57));
  EXPECT_EQ(port_.shows.size(), shows);
  manager_.OnOverlayMessage(kShell, Box(id, 300, 241, 680, 300));
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{300, 241, 680, 300}}));
  // Another item's id changes nothing.
  manager_.OnOverlayMessage(kShell, Box(id + 1, 1, 1, 1, 1));
  EXPECT_EQ(port_.shows.size(), shows + 1);
}

// A row's run goes to the channel with the row's item and the panel stays: the
// opener closes it when the action worked (Mac SearchTabsViewController.swift:
// 243-251). The opener knows which items it gave.
TEST_F(TabSearchOverlayTest, ARowsRunGoesToTheChannelAndItStays) {
  const uint32_t id = Open();
  manager_.OnOverlayMessage(kShell, Choose(id, "12"));
  manager_.OnOverlayMessage(kShell, Choose(id, "closed:7"));
  ASSERT_EQ(runs_.size(), 2u);
  EXPECT_EQ(runs_[0].first, kShell);
  EXPECT_EQ(runs_[0].second, "12");
  EXPECT_EQ(runs_[1].second, "closed:7");
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
  EXPECT_TRUE(results_.empty());
}

// The opener closes it: kClosed, and the overlay hides.
TEST_F(TabSearchOverlayTest, TheOpenerClosesIt) {
  manager_.CloseTabSearch(kShell);
  EXPECT_TRUE(results_.empty());
  Open();
  manager_.CloseTabSearch(kShell);
  ASSERT_EQ(results_.size(), 1u);
  EXPECT_EQ(results_.back().reason, DismissReason::kClosed);
  EXPECT_FALSE(manager_.TabSearchOpen(kShell));
  EXPECT_FALSE(port_.hides.empty());
}

// Mac: Escape (SearchTabsViewController.swift:311-314), the command again
// (SSA:240-244), a press outside (:136-161), the window resized (:184-225),
// no longer key (:227-239), the focused tab changed (:241-248), a Space
// switch (SpaceSessionController.swift:1280-1297). A shortcut: Linux's menu
// rule (a Linux choice).
TEST_F(TabSearchOverlayTest, ItClosesForEachReason) {
  uint32_t id = Open();
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(results_.back().reason, DismissReason::kEscape);

  id = Open();
  manager_.OnOverlayMessage(kShell, Dismiss(id, "key"));
  EXPECT_EQ(results_.back().reason, DismissReason::kKey);

  id = Open();
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  EXPECT_EQ(results_.back().reason, DismissReason::kOutsideClick);

  Open();
  manager_.OnOutsidePress(kOther);
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
  manager_.OnOutsidePress(kShell);
  EXPECT_EQ(results_.back().reason, DismissReason::kOutsideClick);

  Open();
  manager_.OnShellDeactivated(kShell);
  EXPECT_EQ(results_.back().reason, DismissReason::kDeactivated);

  Open();
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(results_.back().reason, DismissReason::kSpaceSwitch);

  Open();
  manager_.OnFocusedTabChanged(kShell);
  EXPECT_EQ(results_.back().reason, DismissReason::kTabChanged);

  Open();
  manager_.SetContentArea(kShell, {260, 40, 740, 560});  // the same
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
  manager_.SetContentArea(kShell, {260, 40, 800, 560});
  EXPECT_EQ(results_.back().reason, DismissReason::kResize);

  Open();
  manager_.OnShortcut(kShell);
  EXPECT_EQ(results_.back().reason, DismissReason::kKey);

  EXPECT_EQ(results_.size(), 9u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// The address panel opening closes it (Mac SSA:135-138): it replaces it, as
// a menu does; a dialog open refuses it.
TEST_F(TabSearchOverlayTest, OtherItemsReplaceItAndADialogRefusesIt) {
  Open();
  InputPanelSpec panel;
  panel.width = 600;
  ASSERT_GT(manager_.OpenInputPanel(kShell, panel, {}), 0u);
  EXPECT_EQ(results_.back().reason, DismissReason::kReplaced);
  EXPECT_FALSE(manager_.TabSearchOpen(kShell));

  Open();
  MenuSpec menu;
  MenuItem item;
  item.id = "a";
  item.label = "A";
  menu.items = {item};
  ASSERT_GT(manager_.OpenMenu(kShell, menu, {}), 0u);
  EXPECT_EQ(results_.back().reason, DismissReason::kReplaced);

  DialogSpec dialog;
  DialogButton ok;
  ok.id = "ok";
  dialog.buttons = {ok};
  ASSERT_GT(manager_.OpenDialog(kShell, dialog, {}), 0u);
  EXPECT_EQ(Open(), 0u);
  EXPECT_FALSE(manager_.TabSearchOpen(kShell));
}

// It replaces a menu the same way.
TEST_F(TabSearchOverlayTest, ItReplacesAMenu) {
  MenuSpec menu;
  MenuItem item;
  item.id = "a";
  item.label = "A";
  menu.items = {item};
  std::vector<OverlayResult> menu_results;
  ASSERT_GT(manager_.OpenMenu(kShell, menu,
                              [&menu_results](const OverlayResult& result) {
                                menu_results.push_back(result);
                              }),
            0u);
  ASSERT_GT(Open(), 0u);
  ASSERT_EQ(menu_results.size(), 1u);
  EXPECT_EQ(menu_results[0].reason, DismissReason::kReplaced);
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
}

// The window closing and the page reloading end it as every item.
TEST_F(TabSearchOverlayTest, TheWindowClosingAndAReloadEndIt) {
  Open();
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedShellClosing);
  EXPECT_EQ(results_.back().reason, DismissReason::kWindowClosing);
  manager_.OnOverlayReady(kShell);
  Open();
  manager_.OnOverlayDismissed(kShell, 2);
  EXPECT_EQ(results_.back().reason, DismissReason::kPageReloaded);
}

// A row's close button reaches the handler by its item; when the
// handler closed the tab the page is told, and the item stays either way.
TEST_F(TabSearchOverlayTest, ACloseRequestGoesToTheHandlerAndIsAnswered) {
  const uint32_t id = Open();
  manager_.OnOverlayMessage(kShell,
                            "{\"v\":1,\"type\":\"tab_search_close\",\"id\":" +
                                std::to_string(id) + ",\"item\":\"12\"}");
  EXPECT_EQ(closes_, std::vector<std::string>{"12"});
  EXPECT_TRUE(Posted(MakeOverlayTabSearchClosed(id, "12")));
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
}

TEST_F(TabSearchOverlayTest, ARefusedCloseIsNotAnswered) {
  close_answer_ = false;
  const uint32_t id = Open();
  manager_.OnOverlayMessage(kShell,
                            "{\"v\":1,\"type\":\"tab_search_close\",\"id\":" +
                                std::to_string(id) + ",\"item\":\"12\"}");
  EXPECT_EQ(closes_.size(), 1u);
  EXPECT_FALSE(Posted(MakeOverlayTabSearchClosed(id, "12")));
  EXPECT_TRUE(manager_.TabSearchOpen(kShell));
}

}  // namespace
}  // namespace phi_client
