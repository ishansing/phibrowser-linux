// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The bookmark section through the controller: what the page is told, what
// a press, a menu choice, a rename, a delete and Ctrl+D do. Driven through
// the public interface with
// fake stores and a fake tab backend.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "client/auto_archive.h"
#include "client/bookmark_store.h"
#include "client/pinned_tabs.h"

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/tab_state.h"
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

using phi_framework::ShellId;

class BookmarkTest : public testing::Test {
 protected:
  BookmarkTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100 and three tabs.
  ShellId Start() {
    if (tabs_.windows.count(100) == 0) {
      tabs_.windows[100] = ThreeTabs();
    }
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return first_;
  }
  // Switches `shell` to `space` and answers the Browser request that causes
  // (token = the number of requests so far), as `window`.
  void Visit(ShellId shell,
             const char* space,
             int64_t window,
             const char* profile = "Default") {
    const size_t before = instances_.requested_profiles.size();
    Page(shell,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    tabs_.windows[window] = ThreeTabs();
    framework_.RequestedBrowser(window, before + 1, profile);
    host_.RunTasks();
  }
  // A second Phi window (Ctrl+N): it shows the Space of the window used
  // last, with `window` as that Space's Browser.
  ShellId SecondWindow(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    const ShellId shell = framework_.ChromiumBrowser(window);
    EXPECT_NE(shell, 0);
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  void RightClickTab(ShellId shell, int tab, int x = 30, int y = 40) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":" + std::to_string(tab) +
                    ",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }
  void RightClickArea(ShellId shell, int x = 50, int y = 600) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }

  // The last "open" the overlay was told of for `shell`: its JSON, "" for none.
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
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Press(ShellId shell, const char* button, const char* text = nullptr) {
    const std::string open = LastOpen(shell, "dialog");
    ASSERT_FALSE(open.empty());
    std::string json =
        "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
        ",\"button\":\"" + button + "\"";
    if (text) {
      json += std::string(",\"text\":\"") + text + "\"";
    }
    controller_.OnOverlayMessage(shell, (json + "}").c_str());
    host_.RunTasks();
  }
  void Dismiss(ShellId shell, const char* reason, const char* kind) {
    const std::string open = LastOpen(shell, kind);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"reason\":\"" + reason + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  size_t PostsWith(ShellId shell, const std::string& needle) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  std::string LastPage(ShellId shell, const std::string& needle) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(needle) != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

// --- The section
// --------------------------------------------------------------

BookmarkNode Mark(const char* guid, const char* parent, const char* url) {
  BookmarkNode n;
  n.guid = guid;
  n.parent = parent;
  n.title = std::string("t-") + guid;
  n.url = url;
  return n;
}

BookmarkNode Folder(const char* guid, const char* parent) {
  BookmarkNode n;
  n.guid = guid;
  n.parent = parent;
  n.title = std::string("f-") + guid;
  n.folder = true;
  return n;
}

void Retag(FakeTabBackend& tabs, int64_t window, int32_t id, const char* tag) {
  for (TabItem& t : tabs.windows[window].items) {
    if (t.id == id) {
      t.tag = tag;
    }
  }
}

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;

TEST_F(BookmarkTest, ASpaceWithNothingSavedIsToldToShowNoSection) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"shown\":false"),
            std::string::npos);
}

TEST_F(BookmarkTest, TheSectionHasTheSpacesNameAndItsRowsInOrder) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/"),
                                             Mark("b", "", "https://b/")};
  source_.bookmarks.expanded = {"f"};
  const ShellId shell = Start();
  const std::string state = LastPage(shell, "\"bookmarks\"");
  EXPECT_NE(state.find("\"shown\":true,\"title\":\"Name default-space\""),
            std::string::npos)
      << state;
  const size_t f = state.find("\"guid\":\"f\"");
  const size_t a = state.find("\"guid\":\"a\"");
  const size_t b = state.find("\"guid\":\"b\"");
  ASSERT_NE(f, std::string::npos);
  EXPECT_LT(f, a);
  EXPECT_LT(a, b);
}

TEST_F(BookmarkTest, AnotherSpaceShowsItsOwnTreeAndAnEmptyOneNoSection) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  source_.bookmarks.Tree("s2") = {Mark("z", "", "https://z/")};
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  std::string state = LastPage(shell, "\"bookmarks\"");
  EXPECT_NE(state.find("\"guid\":\"z\""), std::string::npos) << state;
  EXPECT_EQ(state.find("\"guid\":\"a\""), std::string::npos);
  Visit(shell, "s3", 300, "Work");
  state = LastPage(shell, "\"bookmarks\"");
  EXPECT_NE(state.find("\"shown\":false"), std::string::npos) << state;
}

TEST_F(BookmarkTest, ABoundTabLeavesTheNormalListAndOpensItsRow) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  const std::string tabs = LastPage(shell, "\"tabs\"");
  EXPECT_EQ(tabs.find("\"id\":2,"), std::string::npos);
  EXPECT_NE(tabs.find("\"id\":1,"), std::string::npos);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"tab\":2"),
            std::string::npos);
}

TEST_F(BookmarkTest, AMarkOfABookmarkIsNotClearedButAStaleOneIs) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  Retag(tabs_, 100, 3, "gone");
  Start();
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 "), 0);
  EXPECT_EQ(tabs_.CountCalls("tag 100 3 "), 1);
}

TEST_F(BookmarkTest,
       APressOnAClosedBookmarkOpensItBindsItAndKeepsItUnloadable) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"a\"}");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"open 100 https://a/",
                                                   "tag 100 9000 a"}));
}

// No split of a bookmark's tab for now (Mac would
// unbind the tab and split it, BrowserState+Split.swift:1667-1675).
TEST_F(BookmarkTest, SplitWithNewTabDoesNothingOnABookmarksTab) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 1, "a");  // The active tab.
  const ShellId shell = Start();
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, 100, 0xDC,
                         kCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
  EXPECT_EQ(tabs_.CountCalls("split"), 0);
}

TEST_F(BookmarkTest, APressOnAnOpenBookmarkOnlySwitchesToItsTab) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"a\"}");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"activate 100 2"}));
}

TEST_F(BookmarkTest, APressOnARowThatIsNotInTheSectionIsIgnored) {
  source_.bookmarks.Tree("s2") = {Mark("z", "", "https://z/")};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"z\"}");
  EXPECT_TRUE(tabs_.calls.empty());
  // A row hidden by a folded folder is not pressable either.
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("h", "f", "https://h/")};
  controller_.OnShellPageReady(shell);
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"h\"}");
  EXPECT_TRUE(tabs_.calls.empty());
}

TEST_F(BookmarkTest, APressOnAFolderOpensItsRowsInEveryPhiWindowOfTheSpace) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  const ShellId first = Start();
  const ShellId second = SecondWindow(101);
  EXPECT_EQ(LastPage(second, "\"bookmarks\"").find("\"guid\":\"a\""),
            std::string::npos);
  Page(first, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"f\"}");
  EXPECT_EQ(source_.bookmarks.expanded, (std::set<std::string>{"f"}));
  EXPECT_NE(LastPage(first, "\"bookmarks\"").find("\"guid\":\"a\""),
            std::string::npos);
  EXPECT_NE(LastPage(second, "\"bookmarks\"").find("\"guid\":\"a\""),
            std::string::npos);
  Page(first, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"f\"}");
  EXPECT_EQ(LastPage(second, "\"bookmarks\"").find("\"guid\":\"a\""),
            std::string::npos);
}

TEST_F(BookmarkTest, TheHeaderFoldsTheSectionOfThatSpaceOnly) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  source_.bookmarks.Tree("s2") = {Mark("z", "", "https://z/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_root_toggle\"}");
  EXPECT_EQ(source_.bookmarks.collapsed,
            (std::set<std::string>{"default-space"}));
  std::string state = LastPage(shell, "\"bookmarks\"");
  EXPECT_NE(state.find("\"expanded\":false,\"items\":[]"), std::string::npos)
      << state;
  Visit(shell, "s2", 200);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"guid\":\"z\""),
            std::string::npos);
}

TEST_F(BookmarkTest, AnOpenStateBelongsToItsOwnBrowser) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId first = Start();
  const ShellId second = SecondWindow(101);
  EXPECT_NE(LastPage(first, "\"bookmarks\"").find("\"tab\":2"),
            std::string::npos);
  EXPECT_NE(LastPage(second, "\"bookmarks\"").find("\"tab\":0"),
            std::string::npos);
}

TEST_F(BookmarkTest, RenamingTheSpaceRenamesTheHeader) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Press(shell, "rename", "Fresh");
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"title\":\"Fresh\""),
            std::string::npos);
}

TEST_F(BookmarkTest, ASendInTheGapOfASpaceSwitchJudgesTheOldBrowsersOwnMarks) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  source_.bookmarks.Tree("s2") = {Mark("z", "", "https://z/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  tabs_.calls.clear();
  // While the window is switching to s2 (its spaces slice is out, Browser 100
  // is still the one presented) the old Browser reports a change.
  bool fired = false;
  host_.on_post = [&](ShellId) {
    if (fired || host_.posts.empty() ||
        host_.posts.back().json.find("\"current\":\"s2\"") ==
            std::string::npos) {
      return;
    }
    fired = true;
    ViewOf view(100, tabs_.windows[100]);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kBulk);
  };
  Page(shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  host_.on_post = nullptr;
  ASSERT_TRUE(fired);
  // The tag of Space default-space's bookmark is not stripped for good.
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 "), 0);
}

TEST_F(BookmarkTest, AStoreThatIsNotUsableClearsNoMark) {
  source_.bookmarks.usable = false;  // Its trees read as empty.
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  Start();
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 "), 0);
}

TEST_F(BookmarkTest, TheControllerKeepsTheIconOfAnOpenBookmarkAndOfAHiddenOne) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  tabs_.windows[100] = ThreeTabs("https://a/");
  Retag(tabs_, 100, 2, "a");
  tabs_.favicons[2] = SolidFavicon(16, 16, 7);
  Start();  // Folder f is folded: the row of a is not listed.
  TabsSnapshot now = tabs_.windows[100];
  ViewOf view(100, now);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kFaviconReady);
  ASSERT_TRUE(source_.pins.favicons.count("a"));
  EXPECT_EQ(source_.pins.favicons["a"].bgra, SolidFavicon(16, 16, 7).bgra);
}

TEST_F(BookmarkTest, AnAudibleBookmarkTabShowsOnItsRowAndUnmutedAgainClearsIt) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  TabsSnapshot now = tabs_.windows[100];
  now.items[1].audible = true;
  controller_.OnWindowChanged(ViewOf(100, now).view,
                              phi_framework::WindowChangeReason::kAudio);
  host_.RunTasks();
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"audible\":true,"),
            std::string::npos)
      << LastPage(shell, "\"bookmarks\"");
}

// --- Menus
// ---------------------------------------------------------------------

TEST_F(BookmarkTest, AddToBookmarkMakesABookmarkAndLeavesTheTabAlone) {
  const ShellId shell = Start();
  tabs_.calls.clear();
  RightClickTab(shell, 2);
  Choose(shell, "add_bookmark");
  ASSERT_EQ(source_.bookmarks.Tree("default-space").size(), 1u);
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].url, "https://two/");
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
  // The page was told: the section shows, the tab is still a normal tab.
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"shown\":true"),
            std::string::npos);
  EXPECT_NE(LastPage(shell, "\"tabs\"").find("\"id\":2,"), std::string::npos);
}

TEST_F(BookmarkTest, TheTabMenuListsTheFoldersAsASubmenu) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("g", "f")};
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"id\":\"folder:g\""), std::string::npos) << open;
  EXPECT_NE(open.find("\"id\":\"folder_new\""), std::string::npos);
}

TEST_F(BookmarkTest, AddToAFolderPutsTheBookmarkInsideThatFolder) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("g", "f")};
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "folder:g");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 3u);
  EXPECT_EQ(tree[2].parent, "g");
  EXPECT_EQ(tree[2].url, "https://two/");
}

TEST_F(BookmarkTest, TheMenuOffersAFolderWithSubFoldersAsItsOwnFirstItem) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("g", "f")};
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  const std::string open = LastOpen(shell, "menu");
  // folder:f is in the menu twice: the parent item and its own first item.
  const size_t first = open.find("\"id\":\"folder:f\"");
  ASSERT_NE(first, std::string::npos) << open;
  const size_t second = open.find("\"id\":\"folder:f\"", first + 1);
  ASSERT_NE(second, std::string::npos) << open;
  // The own item comes before the sub-folder g.
  const size_t sub = open.find("\"id\":\"folder:g\"");
  ASSERT_NE(sub, std::string::npos) << open;
  EXPECT_LT(second, sub) << open;
}

TEST_F(BookmarkTest, AddToTheFolderItselfPutsTheBookmarkDirectlyInIt) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("g", "f")};
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "folder:f");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 3u);
  EXPECT_EQ(tree[2].parent, "f");
  EXPECT_EQ(tree[2].url, "https://two/");
}

TEST_F(BookmarkTest, AddToTheFolderItselfWithAFailingStoreMakesNothing) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("g", "f")};
  const ShellId shell = Start();
  source_.bookmarks.fail_bookmarks = true;
  RightClickTab(shell, 2);
  Choose(shell, "folder:f");
  EXPECT_EQ(source_.bookmarks.Tree("default-space").size(), 2u);
}

TEST_F(BookmarkTest, NewFolderAsksForANameThenMakesTheFolderAndTheBookmark) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "folder_new");
  Press(shell, "save", "Reading");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 2u);
  EXPECT_EQ(tree[0].title, "Reading");
  EXPECT_TRUE(tree[0].folder);
  EXPECT_EQ(tree[1].parent, tree[0].guid);
}

TEST_F(BookmarkTest, TheNewFolderBoxHasMacsWords) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "folder_new");
  const std::string dialog = LastOpen(shell, "dialog");
  EXPECT_NE(dialog.find("\"title\":\"New Folder\""), std::string::npos);
  EXPECT_NE(dialog.find("Create a new folder to organize your bookmarks."),
            std::string::npos);
  EXPECT_NE(dialog.find("\"placeholder\":\"Folder Name\""), std::string::npos);
  EXPECT_TRUE(JsonEq(R"({"id":"cancel","label":"Cancel"})",
                     OverlayFind(dialog, R"({"id":"cancel"})")));
  EXPECT_TRUE(JsonEq(R"({"id":"save","label":"Save","default":true})",
                     OverlayFind(dialog, R"({"id":"save"})")));
}

TEST_F(BookmarkTest, NewFolderWithAnEmptyNameOrCancelledMakesNothing) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "folder_new");
  Press(shell, "save", "   ");
  RightClickTab(shell, 2);
  Choose(shell, "folder_new");
  Press(shell, "cancel");
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
}

TEST_F(BookmarkTest, AClosedPinnedCellCanBeBookmarkedFromItsSavedUrl) {
  PinRecord r;
  r.guid = "P1";
  r.url = "https://pinned/";
  r.title = "Pinned";
  source_.pins.records = {r};
  const ShellId shell = Start();
  Page(shell,
       "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"P1\",\"x\":3,\"y\":4}");
  Choose(shell, "add_bookmark");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 1u);
  EXPECT_EQ(tree[0].url, "https://pinned/");
}

TEST_F(BookmarkTest, AreaMenuNewFolderMakesAnUntitledFolderAndStartsItsRename) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "new_folder");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 1u);
  EXPECT_EQ(tree[0].title, "Untitled");
  EXPECT_EQ(Member(LastPage(shell, "\"type\":\"bookmark_edit\""), "guid"),
            "\"" + tree[0].guid + "\"");
  // The page document has the keyboard before it is told to edit (the field
  // is typed into with no click).
  ASSERT_GE(host_.focus_log.size(), 2u);
  EXPECT_EQ("shell-page", host_.focus_log[host_.focus_log.size() - 2]);
  EXPECT_EQ("post", host_.focus_log.back());
  // The row was already in the section when the event came.
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"guid\":\"" + tree[0].guid),
            std::string::npos);
}

TEST_F(BookmarkTest, ABookmarkRowsMenuAndItsChoices) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  tabs_.windows[100].items[1].url = "https://a/moved";
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"id\":\"close_tab\""), std::string::npos) << open;
  Choose(shell, "replace_saved_url");
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].url, "https://a/moved");
}

// Edit Bookmark > Edit... opens the editor in Mac's
// .bookmark mode (EditPinnedTabView.swift:493, :537, the labels and
// placeholders, :673, :786, :795) with the record's name and saved address
// (BookmarkModel+Sidebar.swift:482-488) and this Space's folders, the root
// "Bookmarks Bar" first and the bookmark's folder selected (EV:1029-1063).
TEST_F(BookmarkTest, EditOpensTheEditorWithTheSpacesFoldersAndSaveStoresIt) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""), Folder("d", "f"),
                                             Mark("a", "f", "https://a/"),
                                             Folder("g", "")};
  source_.bookmarks.Tree("s2") = {Folder("x", "")};
  source_.bookmarks.expanded = {"f", "g"};  // The row is shown.
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  tabs_.windows[100].items[1].url = "https://a/moved";
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "edit_bookmark_item");
  const std::string open = LastOpen(shell, "editor");
  ASSERT_FALSE(open.empty());
  EditorSpec expected;
  expected.icon_url = "https://a/";
  expected.title = "Edit Bookmark";
  expected.subtitle = "Edit the name and address for this bookmark.";
  EditorPane pane;
  pane.name = "t-a";
  pane.url = "https://a/";
  pane.name_label = "Name";
  pane.url_label = "URL";
  pane.name_placeholder = "Bookmark Name";
  pane.url_placeholder = "https://example.com";
  expected.panes = {pane};
  expected.cancel = "Cancel";
  expected.save = "Save";
  expected.folder_label = "Folder";
  expected.folders = {{"", "Bookmarks Bar", 0},
                      {"f", "f-f", 1},
                      {"d", "f-d", 2},
                      {"g", "f-g", 1}};
  expected.folder = "f";
  // The list ends with "New Folder..." and its page's texts (Mac
  // EV:875-946, :1049-1056).
  EditorNewFolder page;
  page.entry = "New Folder\u2026";
  page.title = "New Folder";
  page.subtitle = "Enter a name for the new folder.";
  page.label = "Name";
  page.placeholder = "Folder Name";
  expected.new_folder = page;
  EXPECT_EQ(open, MakeOverlayOpenEditor(IdOf(open), expected));
  tabs_.calls.clear();
  controller_.OnOverlayMessage(
      shell,
      ("{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
       ",\"button\":\"save\",\"panes\":[{\"name\":\"Mail\","
       "\"url\":\"127.0.0.1:8000/c.html\"}],\"folder\":\"g\"}")
          .c_str());
  host_.RunTasks();
  const std::vector<BookmarkNode>& tree =
      source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 4u);
  EXPECT_EQ(tree.back().guid, "a");
  EXPECT_EQ(tree.back().parent, "g");
  EXPECT_EQ(tree.back().title, "Mail");
  EXPECT_EQ(tree.back().url, "https://127.0.0.1:8000/c.html");
  EXPECT_EQ(tabs_.CountCalls("inplace 100 2 https://127.0.0.1:8000/c.html"), 1);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"title\":\"Mail\""),
            std::string::npos);
}

// The new folder's page answers Save with the folder's
// name: the folder is made at the top level of this Space (not inside the
// selected folder), the edit is saved and the bookmark is its only child.
TEST_F(BookmarkTest, SaveFromTheNewFolderPageMakesTheFolderAndMovesTheEdit) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  source_.bookmarks.expanded = {"f"};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "edit_bookmark_item");
  const std::string open = LastOpen(shell, "editor");
  ASSERT_FALSE(open.empty());
  controller_.OnOverlayMessage(
      shell,
      ("{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
       ",\"button\":\"save\",\"panes\":[{\"name\":\"Mail\","
       "\"url\":\"127.0.0.1:8000/c.html\"}],\"folder\":\"f\","
       "\"new_folder\":\"Later\"}")
          .c_str());
  host_.RunTasks();
  const std::vector<BookmarkNode>& tree =
      source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 3u);
  const BookmarkNode* made = nullptr;
  const BookmarkNode* mine = nullptr;
  for (const BookmarkNode& n : tree) {
    if (n.guid == "a") {
      mine = &n;
    } else if (n.folder && n.guid != "f") {
      made = &n;
    }
  }
  ASSERT_NE(made, nullptr);
  ASSERT_NE(mine, nullptr);
  EXPECT_EQ(made->title, "Later");
  EXPECT_EQ(made->parent, "");
  EXPECT_EQ(mine->parent, made->guid);
  EXPECT_EQ(mine->title, "Mail");
  EXPECT_EQ(mine->url, "https://127.0.0.1:8000/c.html");
  EXPECT_EQ(tabs_.CountCalls("inplace 100 2 https://127.0.0.1:8000/c.html"), 1);
}

// A bookmark at the top level has the root selected; an internal page's
// address is shown as phi:// (EV:393-399).
TEST_F(BookmarkTest, TheEditorOfATopLevelChromePageSelectsTheRoot) {
  source_.bookmarks.Tree("default-space") = {
      Folder("f", ""), Mark("a", "", "chrome://version/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "edit_bookmark_item");
  const std::string open = LastOpen(shell, "editor");
  EXPECT_NE(open.find("\"url\":\"phi://version/\""), std::string::npos) << open;
  EXPECT_EQ(OverlayMember(open, "folder"), "\"\"") << open;
  EXPECT_EQ(OverlayMember(open, "new_folder").rfind('{', 0), 0u) << open;
}

TEST_F(BookmarkTest, EscapeInTheBookmarkEditorChangesNothing) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "edit_bookmark_item");
  ASSERT_FALSE(LastOpen(shell, "editor").empty());
  source_.bookmarks.calls.clear();
  tabs_.calls.clear();
  Dismiss(shell, "escape", "editor");
  host_.RunTasks();
  EXPECT_TRUE(source_.bookmarks.calls.empty());
  EXPECT_TRUE(tabs_.calls.empty());
}

TEST_F(BookmarkTest, OpenInNewTabOpensAnUnboundTab) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "open_in_new_tab");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"open 100 https://a/"}));
}

TEST_F(BookmarkTest, CloseTabClosesThePageAndTheBookmarkStays) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "close_tab");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"close 100 2"}));
  EXPECT_EQ(source_.bookmarks.Tree("default-space").size(), 1u);
}

// --- Rename, delete
// -----------------------------------------------------------

TEST_F(BookmarkTest,
       RenameFromTheMenuStartsTheInlineEditAndTheResultIsWritten) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_rename");
  EXPECT_EQ(Member(LastPage(shell, "\"type\":\"bookmark_edit\""), "guid"),
            R"("a")");
  ASSERT_GE(host_.focus_log.size(), 2u);
  EXPECT_EQ("shell-page", host_.focus_log[host_.focus_log.size() - 2]);
  Page(shell,
       "{\"v\":1,\"type\":\"bm_rename\",\"guid\":\"a\",\"text\":\" New \"}");
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].title, "New");
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"title\":\"New\""),
            std::string::npos);
}

TEST_F(BookmarkTest, ARenameThatFindsTheWindowOnAnotherSpaceStartsNothing) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  // The choice, but the delayed start has not run yet ...
  const std::string open = LastOpen(shell, "menu");
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"bm_rename\"}")
                 .c_str());
  // ... and the window goes to another Space (no Browser there yet).
  controller_.OnShellPageMessage(
      shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  host_.focus_log.clear();
  host_.posts.clear();
  host_.RunTasks();
  EXPECT_EQ(0u, PostsWith(shell, "bookmark_edit"));
  for (const std::string& entry : host_.focus_log) {
    EXPECT_NE(entry, "shell-page");
  }
}

TEST_F(BookmarkTest, ARenameOfARowThatWentAwayStartsNothing) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  const std::string open = LastOpen(shell, "menu");
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"bm_rename\"}")
                 .c_str());
  // The row is deleted before the task runs (another window's delete).
  source_.bookmarks.Tree("default-space").clear();
  controller_.OnWindowChanged(ViewOf(100, tabs_.windows[100]).view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.focus_log.clear();
  host_.RunTasks();
  EXPECT_EQ(0u, PostsWith(shell, "bookmark_edit"));
  for (const std::string& entry : host_.focus_log) {
    EXPECT_NE(entry, "shell-page");
  }
}

TEST_F(BookmarkTest, AnEmptyRenameChangesNothing) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  const ShellId shell = Start();
  source_.bookmarks.calls.clear();
  Page(shell,
       "{\"v\":1,\"type\":\"bm_rename\",\"guid\":\"a\",\"text\":\"  \"}");
  EXPECT_TRUE(source_.bookmarks.calls.empty());
}

TEST_F(BookmarkTest, DeletingAnOpenBookmarkAsksNothingAndClosesItsPage) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_delete");
  EXPECT_TRUE(LastOpen(shell, "dialog").empty());
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"shown\":false"),
            std::string::npos);
}

TEST_F(BookmarkTest, DeletingANonEmptyFolderAsksAndEnterIsDelete) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  source_.bookmarks.expanded = {"f"};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"f\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_delete");
  const std::string dialog = LastOpen(shell, "dialog");
  ASSERT_FALSE(dialog.empty());
  EXPECT_NE(dialog.find("f-f"), std::string::npos);
  EXPECT_NE(dialog.find("The folder and its contents will be deleted."),
            std::string::npos);
  EXPECT_TRUE(
      OverlayHas(dialog, R"({"id":"delete","label":"Delete","default":true})"))
      << dialog;
  // Nothing happened yet.
  EXPECT_EQ(source_.bookmarks.Tree("default-space").size(), 2u);
  tabs_.calls.clear();
  Press(shell, "delete");
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
}

TEST_F(BookmarkTest, CancelOnTheFolderDialogKeepsEverything) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"f\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_delete");
  Press(shell, "cancel");
  EXPECT_EQ(source_.bookmarks.Tree("default-space").size(), 2u);
}

TEST_F(BookmarkTest, AnEmptyFolderIsDeletedWithoutAsking) {
  source_.bookmarks.Tree("default-space") = {Folder("f", "")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"f\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_delete");
  EXPECT_TRUE(LastOpen(shell, "dialog").empty());
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
}

TEST_F(BookmarkTest,
       ADeleteThatArrivesAfterTheFolderWasEmptiedElsewhereIsHarmless) {
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"f\",\"x\":3,\"y\":4}");
  Choose(shell, "bm_delete");
  source_.bookmarks.Tree("default-space").clear();  // Gone meanwhile.
  Press(shell, "delete");
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
}

TEST_F(BookmarkTest, AnotherBrowsersTabOfADeletedBookmarkBecomesANormalTab) {
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  const ShellId first = Start();
  SecondWindow(101);
  // The other Browser has a page open for the bookmark.
  Retag(tabs_, 101, 2, "a");
  ViewOf other(101, tabs_.windows[101]);
  controller_.OnWindowChanged(other.view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("tag 101 2 "), 0);
  Page(first, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\",\"x\":3,\"y\":4}");
  Choose(first, "bm_delete");
  // The other Browser's page is still open: its mark names nothing now and
  // is cleared.
  EXPECT_EQ(tabs_.CountCalls("close 101"), 0);
  EXPECT_EQ(tabs_.CountCalls("tag 101 2 "), 1);
}

TEST_F(BookmarkTest, ADeleteClosesThePageOnlyInTheBrowserItRanIn) {
  // Mac: BookmarkModel.swift:766-771 closes the open tabs of the state that
  // deletes; the other windows' tabs stay (only the Library's Space
  // management closes them in every state, LibrarySpaceManagementView
  // .swift:612-622, which is not part of the milestone).
  source_.bookmarks.Tree("default-space") = {Folder("f", ""),
                                             Mark("a", "f", "https://a/")};
  source_.bookmarks.expanded = {"f"};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId first = Start();
  SecondWindow(101);
  Retag(tabs_, 101, 3, "a");
  ViewOf other(101, tabs_.windows[101]);
  controller_.OnWindowChanged(other.view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  tabs_.calls.clear();
  Page(first, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"f\",\"x\":3,\"y\":4}");
  Choose(first, "bm_delete");
  Press(first, "delete");
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 101"), 0);
  // The other Browser's page stays, no longer a bookmark's.
  EXPECT_EQ(tabs_.CountCalls("tag 101 3 "), 1);
}

// --- Ctrl+D -----------------------------------------------------------------

void PressCtrlD(LinuxShellController& controller,
                FakeShellHost& host,
                ShellId shell,
                int64_t window) {
  bool handled = false;
  controller.OnShellKey(shell, window, 'D', kCtrl, &handled);
  EXPECT_TRUE(handled);
  host.RunTasks();
}

TEST_F(BookmarkTest, CtrlDBookmarksTheActivePageOnceAndNeverBinds) {
  const ShellId shell = Start();
  PressCtrlD(controller_, host_, shell, 100);
  ASSERT_EQ(source_.bookmarks.Tree("default-space").size(), 1u);
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].url, "https://t1/");
  PressCtrlD(controller_, host_, shell, 100);
  EXPECT_EQ(source_.bookmarks.Tree("default-space").size(), 1u);
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"shown\":true"),
            std::string::npos);
}

TEST_F(BookmarkTest, CtrlDOpensNoEditorAndNoDialog) {
  const ShellId shell = Start();
  PressCtrlD(controller_, host_, shell, 100);
  EXPECT_TRUE(LastOpen(shell, "dialog").empty());
}

TEST_F(BookmarkTest, CtrlDIsPerSpace) {
  const ShellId shell = Start();
  PressCtrlD(controller_, host_, shell, 100);
  Visit(shell, "s2", 200);
  PressCtrlD(controller_, host_, shell, 200);  // The same URL, another tree.
  EXPECT_EQ(source_.bookmarks.Tree("s2").size(), 1u);
}

TEST_F(BookmarkTest, AFailingStoreMakesNothingAndTheSectionStaysHidden) {
  source_.bookmarks.succeed = false;
  const ShellId shell = Start();
  PressCtrlD(controller_, host_, shell, 100);
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  EXPECT_NE(LastPage(shell, "\"bookmarks\"").find("\"shown\":false"),
            std::string::npos);
}

// --- A split as one bookmark -------------------------------------------------

// ThreeTabs with tabs 1 and 2 the panes of the split s1, side by side.
TabsSnapshot ThreeTabsWithASplit() {
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].split_id = "s1";
  tabs.items[1].split_id = "s1";
  TabSplit split;
  split.id = "s1";
  split.tabs = {1, 2};
  tabs.splits = {split};
  return tabs;
}

// Mac addSplitToBookmarks (Tab+Sidebar.swift:1139-1145): one bookmark of the
// whole split at the top level; the split on screen stays as it is.
TEST_F(BookmarkTest, AddSplitToBookmarkStoresTheSplitAsOneBookmark) {
  tabs_.windows[100] = ThreeTabsWithASplit();
  const ShellId shell = Start();
  tabs_.calls.clear();
  RightClickTab(shell, 2);
  Choose(shell, "add_split_bookmark");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 1u);
  EXPECT_EQ(tree[0].url, "https://t1/");
  EXPECT_EQ(tree[0].title, "T1");
  EXPECT_EQ(tree[0].panes, (std::vector<SplitPane>{{"https://two/", "T2"}}));
  EXPECT_EQ(tree[0].layout, "vertical");
  // Nothing is closed, moved, taken out of the split or bound (Mac
  // bindLiveSplit false, BrowserState+Bookmark.swift:120-125).
  for (const char* call : {"tag", "close", "move", "unsplit", "unpane", "toend",
                           "open", "layout", "reverse"}) {
    EXPECT_EQ(tabs_.CountCalls(call), 0) << call;
  }
}

TEST_F(BookmarkTest, AddSplitToAFolderPutsTheSplitInsideThatFolder) {
  source_.bookmarks.Tree("default-space") = {Folder("f", "")};
  tabs_.windows[100] = ThreeTabsWithASplit();
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  Choose(shell, "split_folder:f");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 2u);
  EXPECT_EQ(tree[1].parent, "f");
  EXPECT_EQ(tree[1].panes.size(), 1u);
}

// Mac createFolderAndBookmarkSplit (Tab+Sidebar.swift:643-662): the name is
// asked as for a tab's New Folder; an empty one makes nothing.
TEST_F(BookmarkTest, NewFolderOfAddSplitToFolderMakesTheFolderAndTheSplit) {
  tabs_.windows[100] = ThreeTabsWithASplit();
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "split_folder_new");
  Press(shell, "save", "  ");
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  RightClickTab(shell, 2);
  Choose(shell, "split_folder_new");
  Press(shell, "save", "Reading");
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 2u);
  EXPECT_EQ(tree[0].title, "Reading");
  EXPECT_TRUE(tree[0].folder);
  EXPECT_EQ(tree[1].parent, tree[0].guid);
  EXPECT_EQ(tree[1].panes.size(), 1u);
}

// Mac toggleBookmark (SpaceSessionController+Actions.swift:290-306).
TEST_F(BookmarkTest, CtrlDOnAPaneStoresTheWholeSplitOnce) {
  tabs_.windows[100] = ThreeTabsWithASplit();
  const ShellId shell = Start();
  PressCtrlD(controller_, host_, shell, 100);
  PressCtrlD(controller_, host_, shell, 100);
  const auto& tree = source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 1u);
  EXPECT_EQ(tree[0].url, "https://t1/");
  EXPECT_EQ(tree[0].panes.size(), 1u);
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
}

// --- A press on a split bookmark ---------------------------------------------

// The whole path: the row's press opens the split, the framework's next report
// shows it, the row stands for it (open, active, its panes off the normal
// list), and the menu's Close Tab closes every pane (Mac openBookmark,
// closeBookmark, BrowserState+Bookmark.swift:245-260, :409-424).
TEST_F(BookmarkTest, APressOpensTheSplitTheRowStandsForItAndCloseClosesIt) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}};
  source_.bookmarks.Tree("default-space") = {split};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"sb\"}");
  EXPECT_EQ(tabs_.CountCalls("split 100 9001 9000"), 1)
      << testing::PrintToString(tabs_.calls);
  TabsSnapshot now = ThreeTabs();
  now.items[0].active = false;
  for (int32_t id : {9000, 9001}) {
    TabItem pane;
    pane.id = id;
    pane.url = id == 9000 ? "https://a/" : "https://b/";
    pane.split_id = "s1";
    pane.active = id == 9001;
    now.items.push_back(pane);
  }
  TabSplit made;
  made.id = "s1";
  made.tabs = {9000, 9001};
  made.horizontal = true;
  now.splits = {made};
  now.split_fractions = {{0.25, 0.75}};
  now.items[0].title = "First";
  tabs_.windows[100] = now;
  controller_.OnWindowChanged(ViewOf(100, now).view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  const std::string bookmarks = LastPage(shell, "\"bookmarks\"");
  EXPECT_NE(bookmarks.find("\"tab\":9000"), std::string::npos) << bookmarks;
  EXPECT_NE(bookmarks.find("\"active\":true"), std::string::npos) << bookmarks;
  const std::string tabs = LastPage(shell, "\"tabs\":{");
  EXPECT_EQ(tabs.find("\"id\":9000"), std::string::npos) << tabs;
  EXPECT_EQ(tabs.find("\"id\":9001"), std::string::npos) << tabs;
  EXPECT_NE(tabs.find("\"id\":3"), std::string::npos) << tabs;
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"sb\",\"x\":3,\"y\":4}");
  Choose(shell, "close_tab");
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"close 100 9000", "close 100 9001"}));
}

// Ctrl+W on a pane of a split bound to a bookmark closes
// every pane and asks Chromium for nothing (Mac CommandDispatcher.swift:
// 229-239, closeSplitSavedInSidebar BrowserState+Split.swift:885-895); on a
// tab outside it Chromium closes the active tab as before.
TEST_F(BookmarkTest, CtrlWOnABoundSplitClosesItWholeAndElsewhereAsBefore) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}};
  source_.bookmarks.Tree("default-space") = {split};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"sb\"}");
  TabsSnapshot now = ThreeTabs();
  now.items[0].active = false;
  for (int32_t id : {9000, 9001}) {
    TabItem pane;
    pane.id = id;
    pane.url = id == 9000 ? "https://a/" : "https://b/";
    pane.split_id = "s1";
    pane.active = id == 9001;
    now.items.push_back(pane);
  }
  TabSplit made;
  made.id = "s1";
  made.tabs = {9000, 9001};
  made.horizontal = true;
  now.splits = {made};
  now.split_fractions = {{0.25, 0.75}};
  now.items[0].title = "First";
  tabs_.windows[100] = now;
  controller_.OnWindowChanged(ViewOf(100, now).view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  tabs_.calls.clear();
  commands_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, 100, 'W', kCtrl, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"close 100 9000", "close 100 9001"}));
  EXPECT_EQ(std::count(commands_.calls.begin(), commands_.calls.end(),
                       "exec 100 34015"),
            0)
      << testing::PrintToString(commands_.calls);
  // An ordinary tab active: Chromium's Close Tab.
  now = ThreeTabs();
  tabs_.windows[100] = now;
  controller_.OnWindowChanged(ViewOf(100, now).view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  tabs_.calls.clear();
  commands_.calls.clear();
  controller_.OnShellKey(shell, 100, 'W', kCtrl, &handled);
  host_.RunTasks();
  EXPECT_EQ(std::count(commands_.calls.begin(), commands_.calls.end(),
                       "exec 100 34015"),
            1)
      << testing::PrintToString(commands_.calls);
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
}

// A split bookmark's row opens its own menu (Mac
// BookmarkModel+Sidebar.swift:66-216); Open in New Tab opens an unbound split
// of every saved pane, Convert stores the other layout (Mac :339-357).
TEST_F(BookmarkTest, ASplitBookmarksMenuHasItsOwnItemsAndNoRename) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}};
  split.layout = "horizontal";
  source_.bookmarks.Tree("default-space") = {split};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"sb\",\"x\":3,\"y\":4}");
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("Copy Top URL"), std::string::npos) << open;
  EXPECT_NE(open.find("Copy Bottom URL"), std::string::npos) << open;
  EXPECT_NE(open.find("Convert to Horizontal Split"), std::string::npos)
      << open;
  EXPECT_EQ(open.find("\"id\":\"bm_rename\""), std::string::npos) << open;
  EXPECT_EQ(open.find("replace_saved_url"), std::string::npos) << open;
  EXPECT_EQ(open.find("copy_link"), std::string::npos) << open;
}

TEST_F(BookmarkTest, ASplitBookmarksOpenInNewTabOpensAnUnboundSplit) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}, {"https://c/", ""}};
  source_.bookmarks.Tree("default-space") = {split};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"sb\",\"x\":3,\"y\":4}");
  Choose(shell, "open_in_new_tab");
  EXPECT_EQ(tabs_.CountCalls("open 100 https://a/"), 1)
      << testing::PrintToString(tabs_.calls);
  EXPECT_EQ(tabs_.CountCalls("open 100 https://b/"), 1);
  EXPECT_EQ(tabs_.CountCalls("open 100 https://c/"), 1);
  EXPECT_EQ(tabs_.CountCalls("split 100 9001 9000"), 1);
  EXPECT_EQ(tabs_.CountCalls("join 100 s1 9002 2"), 1);
}

TEST_F(BookmarkTest, ASplitBookmarksConvertItemStoresTheOtherLayout) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}};
  source_.bookmarks.Tree("default-space") = {split};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"sb\",\"x\":3,\"y\":4}");
  Choose(shell, "convert_split");
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].layout, "horizontal");
  Page(shell, "{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"sb\",\"x\":3,\"y\":4}");
  EXPECT_NE(LastOpen(shell, "menu").find("Convert to Horizontal Split"),
            std::string::npos);
  Choose(shell, "convert_split");
  EXPECT_EQ(source_.bookmarks.Tree("default-space")[0].layout, "vertical");
}

// --- What Auto Archive reads -------------------------------------------------

TEST_F(BookmarkTest, AutoArchiveAsksTheHostForATabsDialog) {
  tabs_.windows[100] = ThreeTabs();
  Start();
  host_.tab_dialogs[{100, 2}] = phi_framework::kTabDialogBeforeUnload;
  host_.tab_dialogs[{100, 3}] = phi_framework::kTabDialogJavaScript;
  EXPECT_EQ(controller_.AutoArchiveTabDialog(100, 2),
            phi_framework::kTabDialogBeforeUnload);
  EXPECT_EQ(controller_.AutoArchiveTabDialog(100, 3),
            phi_framework::kTabDialogJavaScript);
  // A tab or a Browser the framework does not know: none (rule 61).
  EXPECT_EQ(controller_.AutoArchiveTabDialog(100, 1),
            phi_framework::kTabDialogNone);
  EXPECT_EQ(controller_.AutoArchiveTabDialog(4242, 2),
            phi_framework::kTabDialogNone);
}

// The Linux rule for an ordinary tab: a tab with a tag (a
// bookmark's or a pinned record's) and the panes of a split bound to a split
// bookmark are bound; the rest are ordinary. Mac agentTabInventory,
// BrowserState.swift:1310-1336.
TEST_F(BookmarkTest, AutoArchiveSeesTaggedTabsAndABoundSplitsPanesAsBound) {
  BookmarkNode split = Mark("sb", "", "https://a/");
  split.panes = {{"https://b/", "B"}};
  source_.bookmarks.Tree("default-space") = {Mark("a", "", "https://a/"),
                                             split};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "a");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"bm_click\",\"guid\":\"sb\"}");
  TabsSnapshot now = tabs_.windows[100];
  for (int32_t id : {9000, 9001}) {
    TabItem pane;
    pane.id = id;
    pane.url = id == 9000 ? "https://a/" : "https://b/";
    pane.split_id = "s1";
    now.items.push_back(pane);
  }
  TabSplit made;
  made.id = "s1";
  made.tabs = {9000, 9001};
  made.horizontal = true;
  now.splits = {made};
  now.split_fractions = {{0.25, 0.75}};
  now.items[0].title = "First";
  tabs_.windows[100] = now;
  controller_.OnWindowChanged(ViewOf(100, now).view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();

  ASSERT_TRUE(controller_.AutoArchiveWindowOf(100).has_value());
  EXPECT_FALSE(controller_.AutoArchiveWindowOf(100)
                   .value_or(AutoArchiveWindow())
                   .in_front);
  controller_.OnShellActivated(shell);
  const AutoArchiveWindow window =
      controller_.AutoArchiveWindowOf(100).value_or(AutoArchiveWindow());
  EXPECT_EQ(window.space_id, "default-space");
  EXPECT_EQ(window.profile_id, source_.spaces[0].profile_id);
  EXPECT_TRUE(window.stored_space);
  std::vector<std::pair<int32_t, bool>> bound;
  bound.reserve(window.tabs.size());
  for (const AutoArchiveTab& tab : window.tabs) {
    bound.emplace_back(tab.id, tab.bound);
  }
  EXPECT_EQ(
      bound,
      (std::vector<std::pair<int32_t, bool>>{
          {1, false}, {2, true}, {3, false}, {9000, true}, {9001, true}}));
  // What a record is made of: titles, the Space's
  // name, each split's id, layout and fractions, and where it is shown.
  EXPECT_EQ(window.tabs[0].title, "First");
  EXPECT_EQ(window.space_name, "Name default-space");
  AutoArchiveSplit expected;
  expected.id = "s1";
  expected.horizontal = true;
  expected.tabs = {9000, 9001};
  expected.fractions = {0.25, 0.75};
  EXPECT_EQ(window.splits, (std::vector<AutoArchiveSplit>{expected}));
  EXPECT_TRUE(window.presented);
  EXPECT_TRUE(window.in_front);
  ASSERT_EQ(controller_.AutoArchiveWindows().size(), 1u);
  // A Browser that is no Space instance is not listed.
  EXPECT_FALSE(controller_.AutoArchiveWindowOf(4242).has_value());
}

}  // namespace
}  // namespace phi_client
