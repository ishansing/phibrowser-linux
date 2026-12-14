// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// The group overview: the client's state of which group's
// overview a Browser shows, what the overlay is told, the sidebar's selected
// header and every way it closes. Mac: docs/architecture/group-overview.md,
// States/TabGroup/BrowserState+GroupOverview.swift,
// UserInterface/WebContent/GroupOverview/.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/group_overview_ui.h"
#include "client/linux_shell_controller.h"
#include "client/png_encode.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

// Tabs 1-3, 1 and 2 in the blue group g1 "Work", tab 1 active.
TabsSnapshot Grouped(const char* title = "Work") {
  TabsSnapshot snapshot = ThreeTabs();
  snapshot.items[0].group_id = "g1";
  snapshot.items[1].group_id = "g1";
  TabGroup group;
  group.id = "g1";
  group.title = title;
  group.color = phi_framework::TabGroupColor::kBlue;
  snapshot.groups = {group};
  return snapshot;
}

// Grouped() with all three tabs in g1 and the split s1 of `panes`.
TabsSnapshot GroupedSplit(const std::vector<int32_t>& panes,
                          bool third_in_group = true) {
  TabsSnapshot snapshot = Grouped();
  if (third_in_group) {
    snapshot.items[2].group_id = "g1";
  }
  for (int32_t pane : panes) {
    snapshot.items[pane - 1].split_id = "s1";
  }
  snapshot.splits = {TabSplit{"s1", false, panes}};
  return snapshot;
}

class GroupOverviewTest : public testing::Test {
 protected:
  GroupOverviewTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    tabs_.windows[100] = Grouped();
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    // The page lays out its content area: the overlay can cover it.
    Page(R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,)"
         R"("height":560})");
    return shell_;
  }
  void Page(const std::string& json) {
    controller_.OnShellPageMessage(shell_, json.c_str());
    host_.RunTasks();
  }
  void ShowOverview(const char* group = "g1") {
    Page(std::string(R"({"v":1,"type":"group_overview","guid":")") + group +
         "\"}");
  }
  void Snapshot(const TabsSnapshot& now, int64_t window = 100) {
    tabs_.windows[window] = now;
    ViewOf view(window, now);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kTabs);
    host_.RunTasks();
  }
  // The open overview's JSON, "" when the overlay has none open now.
  std::string Open() {
    std::string open;
    uint32_t id = 0;
    for (const FakeOverlayPort::PostCall& post : port_.posts) {
      if (post.shell != shell_) {
        continue;
      }
      if (post.json.find("\"kind\":\"group_overview\"") != std::string::npos) {
        open = post.json;
        id = IdOf(open);
      } else if (id != 0 && IsOverlayClose(post.json, id)) {
        open.clear();
        id = 0;
      }
    }
    return open;
  }
  static uint32_t IdOf(const std::string& json) { return OverlayId(json); }
  void Overlay(const std::string& json) {
    controller_.OnOverlayMessage(shell_, json.c_str());
    host_.RunTasks();
  }
  void Card(const char* action, int tab) {
    Overlay("{\"v\":1,\"type\":\"overview_card\",\"id\":" +
            std::to_string(IdOf(Open())) + ",\"action\":\"" + action +
            "\",\"tab\":" + std::to_string(tab) + "}");
  }
  // The header editor's answers, and the "New Tab" card.
  void Title(const char* action, const std::string& text) {
    Overlay("{\"v\":1,\"type\":\"overview_title\",\"id\":" +
            std::to_string(IdOf(Open())) + ",\"action\":\"" + action +
            "\",\"text\":\"" + text + "\"}");
  }
  void Colour(const char* color) {
    Overlay("{\"v\":1,\"type\":\"overview_color\",\"id\":" +
            std::to_string(IdOf(Open())) + ",\"value\":\"" + color + "\"}");
  }
  void NewTabCard() {
    Overlay("{\"v\":1,\"type\":\"button\",\"id\":" +
            std::to_string(IdOf(Open())) + ",\"button\":\"new_tab\"}");
  }
  // The input panel the overlay was last told to open, "" for none.
  std::string Panel() const {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      if (port_.posts[i].json.find("\"kind\":\"input\"") != std::string::npos) {
        return port_.posts[i].json;
      }
    }
    return "";
  }
  void OpenPanel(const char* text) {
    Page(std::string(R"({"v":1,"type":"address_panel","text":")") + text +
         R"(","x":8,"y":96,"width":460})");
  }
  void SubmitPanel(const std::string& text) {
    Overlay(
        "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(Panel())) +
        ",\"button\":\"submit\",\"text\":\"" + text + "\"}");
  }
  void CloseButton() {
    Overlay("{\"v\":1,\"type\":\"button\",\"id\":" +
            std::to_string(IdOf(Open())) + ",\"button\":\"close\"}");
  }
  // The last tabs slice the shell page got.
  std::string LastTabs() {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell_ &&
          host_.posts[i].json.find("\"tabs\":{") != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }
  // The card of `tab` in the open overview's JSON, "" when there is none.
  std::string CardOf(int tab) {
    return OverlayFind(Open(), R"({"tab":)" + std::to_string(tab) + "}");
  }
  // The card's picture revision; -1 when the card or the key is missing.
  int64_t PictureOf(int tab) {
    const std::string card = CardOf(tab);
    const std::string key = "\"picture\":";
    const size_t at = card.find(key);
    return at == std::string::npos ? -1
                                   : std::stoll(card.substr(at + key.size()));
  }
  // The shell's resource at `path`; `*found` as GetShellResource sets it.
  std::string Fetch(const std::string& path, bool* found) {
    CollectingSink sink;
    *found = true;  // The controller must set it either way.
    controller_.GetShellResource(path.c_str(), &sink, found);
    return sink.text;
  }
  std::string PicturePath(int tab) {
    return "/thumbnail/" + std::to_string(tab) + "/" +
           std::to_string(PictureOf(tab)) + ".png";
  }
  std::vector<std::string> Calls() const {
    std::vector<std::string> calls;
    for (const std::string& call : tabs_.calls) {
      // Reads, not actions.
      if (call.rfind("snapshot", 0) != 0 && call.rfind("favicon", 0) != 0 &&
          call.rfind("thumbnail", 0) != 0) {
        calls.push_back(call);
      }
    }
    return calls;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// Mac GroupOverviewView.swift:113-150 (composeItems, contiguousPanes):
// a split all of whose panes are members at consecutive positions is one item
// with its panes in member order; the other members are tab items.
TEST_F(GroupOverviewTest, ASplitInsideTheGroupIsOneItemOfItsPanes) {
  Start();
  Snapshot(GroupedSplit({2, 1}));
  ShowOverview();
  EXPECT_NE(CardOf(1).find("\"split\":\"s1\""), std::string::npos);
  EXPECT_NE(CardOf(2).find("\"split\":\"s1\""), std::string::npos);
  EXPECT_EQ(CardOf(3).find("\"split\""), std::string::npos);
  EXPECT_LT(Open().find("\"tab\":1,"), Open().find("\"tab\":2,"));
}

// :136-150: a tab between the panes, or a pane outside the group: separate
// cards.
TEST_F(GroupOverviewTest, ASplitThatIsNotOneRunStaysSeparateCards) {
  Start();
  Snapshot(GroupedSplit({1, 3}));
  ShowOverview();
  ASSERT_FALSE(CardOf(3).empty());
  EXPECT_EQ(Open().find("\"split\""), std::string::npos);
  Snapshot(GroupedSplit({2, 3}, /*third_in_group=*/false));
  ASSERT_FALSE(CardOf(2).empty());
  EXPECT_EQ(Open().find("\"split\""), std::string::npos);
}

// :79-84: a split made or dissolved while the overview shows.
TEST_F(GroupOverviewTest, TheItemsFollowTheSplits) {
  Start();
  ShowOverview();
  TabsSnapshot split = GroupedSplit({1, 2}, /*third_in_group=*/false);
  Snapshot(split);
  EXPECT_NE(CardOf(2).find("\"split\":\"s1\""), std::string::npos);
  Snapshot(Grouped());
  ASSERT_FALSE(CardOf(2).empty());
  EXPECT_EQ(Open().find("\"split\""), std::string::npos);
}

// GroupOverviewViewController.swift:52-60: a pane's press and close are the
// tab card's, with the pane's tab.
TEST_F(GroupOverviewTest, APanesPressAndCloseActOnThatPanesTab) {
  Start();
  Snapshot(GroupedSplit({1, 2}));
  ShowOverview();
  tabs_.calls.clear();
  Card("close", 1);
  EXPECT_EQ(Calls(), std::vector<std::string>{"close 100 1"});
  EXPECT_FALSE(Open().empty());
  tabs_.calls.clear();
  Card("select", 2);
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(Calls(), std::vector<std::string>{"activate 100 2"});
}

// Mac BrowserState+GroupOverview.swift showGroupOverview and
// GroupOverviewView.swift:85-112, :323-405: the header's colour and title,
// one card per member in strip order, over the content area.
TEST_F(GroupOverviewTest, AHeaderPressShowsTheGroupsMembersAsCards) {
  Start();
  ShowOverview();
  const std::string open = Open();
  ASSERT_FALSE(open.empty());
  EXPECT_TRUE(OverlayHas(open, R"({"x":260,"y":40,"width":740,"height":560})"));
  EXPECT_NE(open.find("\"title\":\"Work\""), std::string::npos);
  EXPECT_NE(open.find("\"color\":\"blue\""), std::string::npos);
  EXPECT_TRUE(
      JsonEq(OverlayFind(open, R"({"tab":1,"title":"T1"})"),
             WrittenJson((*OverlayMessage(open).FindList("cards"))[0])));
  EXPECT_TRUE(OverlayHas(open, R"({"tab":2,"title":"T2"})"));
  EXPECT_EQ(open.find("\"tab\":3"), std::string::npos);
  EXPECT_TRUE(port_.shows.back().focus);
}

// Mac GroupOverviewView.swift:85-112 (displayTitle): a group without a name
// shows the sidebar header's automatic name.
TEST_F(GroupOverviewTest, AGroupWithoutANameShowsTheAutomaticName) {
  Start();
  Snapshot(Grouped(""));
  ShowOverview();
  EXPECT_NE(Open().find("\"title\":\"Blue \xC2\xB7 2 tabs\""),
            std::string::npos);
}

// Mac SidebarTabListViewController.swift:4193-4194: the shown group's header
// is selected; the page learns it in the tabs slice.
TEST_F(GroupOverviewTest, TheTabsSliceNamesTheShownGroup) {
  Start();
  EXPECT_EQ(LastTabs().find("\"overview\""), std::string::npos);
  ShowOverview();
  EXPECT_NE(LastTabs().find("\"overview\":\"g1\""), std::string::npos);
  CloseButton();
  EXPECT_EQ(LastTabs().find("\"overview\""), std::string::npos);
}

// showGroupOverview: an unknown group, or one without a member in the
// normal list, clears the overview.
TEST_F(GroupOverviewTest, AnUnknownOrEmptyGroupShowsNothing) {
  Start();
  ShowOverview("nope");
  EXPECT_TRUE(Open().empty());
  TabsSnapshot empty = Grouped();
  empty.items[0].group_id.clear();
  empty.items[1].group_id.clear();
  Snapshot(empty);
  ShowOverview("g1");
  EXPECT_TRUE(Open().empty());
}

TEST_F(GroupOverviewTest, AnUnknownGroupClearsTheOneShown) {
  Start();
  ShowOverview();
  ShowOverview("nope");
  EXPECT_TRUE(Open().empty());
}

// docs/architecture/group-overview.md:3-6: members are derived from the tab
// list each time.
TEST_F(GroupOverviewTest, TheCardsFollowTheTabState) {
  Start();
  ShowOverview();
  TabsSnapshot now = Grouped();
  now.items[2].group_id = "g1";
  now.items[1].title = "Renamed";
  Snapshot(now);
  const std::string open = Open();
  EXPECT_NE(open.find("\"title\":\"Renamed\""), std::string::npos);
  EXPECT_NE(open.find("\"tab\":3"), std::string::npos);
}

// BrowserState.swift:6265 and validateActiveGroupOverview: the group gone.
TEST_F(GroupOverviewTest, TheGroupGoneClosesIt) {
  Start();
  ShowOverview();
  Snapshot(ThreeTabs());
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(LastTabs().find("\"overview\""), std::string::npos);
}

// GroupOverviewViewController.swift:52-56: a card's press clears the
// overview and makes the tab the active one.
TEST_F(GroupOverviewTest, ACardsPressClosesItAndActivatesTheTab) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  Card("select", 2);
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(Calls(), std::vector<std::string>{"activate 100 2"});
}

TEST_F(GroupOverviewTest, ACardOfATabNotInTheGroupDoesNothing) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  Card("select", 3);
  Card("close", 3);
  EXPECT_FALSE(Open().empty());
  EXPECT_TRUE(Calls().empty());
}

// :58-60: a card's close button closes that tab; the overview stays and the
// next snapshot takes the card away; the last member gone closes it.
TEST_F(GroupOverviewTest, ACardsCloseButtonClosesTheTabAndTheOverviewStays) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  Card("close", 2);
  EXPECT_EQ(Calls(), std::vector<std::string>{"close 100 2"});
  TabsSnapshot now = Grouped();
  now.items.erase(now.items.begin() + 1);
  Snapshot(now);
  std::string open = Open();
  ASSERT_FALSE(open.empty());
  EXPECT_EQ(open.find("\"tab\":2"), std::string::npos);
  Card("close", 1);
  now.items.erase(now.items.begin());
  now.items[0].active = true;
  now.groups.clear();
  Snapshot(now);
  EXPECT_TRUE(Open().empty());
}

// :64-66 and :79-91: the header's close button and Escape.
TEST_F(GroupOverviewTest, TheCloseButtonClosesIt) {
  Start();
  ShowOverview();
  CloseButton();
  EXPECT_TRUE(Open().empty());
}

// Mac's Escape is a window-wide monitor: with the keyboard in the shell page
// (the sidebar was pressed) Escape reaches OnShellKey and closes it there.
TEST_F(GroupOverviewTest, EscapeInTheShellPageClosesIt) {
  Start();
  ShowOverview();
  bool handled = false;
  controller_.OnShellKey(shell_, 100, 0x1B, 0, &handled);
  EXPECT_TRUE(handled);
  EXPECT_TRUE(Open().empty());
  // Without an overview Escape is not taken.
  handled = false;
  controller_.OnShellKey(shell_, 100, 0x1B, 0, &handled);
  EXPECT_FALSE(handled);
}

// BrowserState.swift:1786-1788: a normal tab becoming the focused one, by
// any way (here a snapshot: Ctrl+Tab, a new tab, an agent).
TEST_F(GroupOverviewTest, AnotherActiveTabClosesIt) {
  Start();
  ShowOverview();
  TabsSnapshot now = Grouped();
  now.items[0].active = false;
  now.items[2].active = true;
  Snapshot(now);
  EXPECT_TRUE(Open().empty());
}

// Tab+Sidebar.swift:45: a press on a tab row clears it, also on the row of
// the tab that is already active.
TEST_F(GroupOverviewTest, APressOnATabRowClosesIt) {
  Start();
  ShowOverview();
  Page(R"({"v":1,"type":"tab_select","id":1})");
  EXPECT_TRUE(Open().empty());
}

// PinnedTabViewController.swift:1082 and BrowserState+Bookmark.swift:234: a
// pinned cell's press and a bookmark row's press.
TEST_F(GroupOverviewTest, APinnedOrBookmarkPressClosesIt) {
  Start();
  ShowOverview();
  Page(R"({"v":1,"type":"pin_click","guid":"nope"})");
  EXPECT_TRUE(Open().empty());
  ShowOverview();
  Page(R"({"v":1,"type":"bm_click","guid":"nope"})");
  EXPECT_TRUE(Open().empty());
}

// Mac's state belongs to the Browser (BrowserState.groupOverviewState): the
// Space switched away takes it down, switched back shows it again.
TEST_F(GroupOverviewTest, TheOverviewBelongsToTheBrowser) {
  Start();
  ShowOverview();
  Page(R"({"v":1,"type":"space_select","space_id":"s2"})");
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, 1, "Default");
  host_.RunTasks();
  EXPECT_TRUE(Open().empty());
  Page(R"({"v":1,"type":"space_select","space_id":"default-space"})");
  EXPECT_FALSE(Open().empty());
}

// Mac GroupOverviewView.swift:194-212: a member with Chromium's cached
// thumbnail shows it, one without the placeholder. A card carries the
// picture's revision, 0 for none; the pixels never travel in the JSON.
TEST_F(GroupOverviewTest, ACardCarriesItsPicturesRevisionOrNone) {
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  Start();
  ShowOverview();
  EXPECT_EQ(0, PictureOf(1));
  EXPECT_GT(PictureOf(2), 0);
  EXPECT_EQ(Open().find("\"bgra\""), std::string::npos);
}

// The picture is a resource beside the favicon one: a PNG of the pixels the
// overview read, served without asking the framework again.
TEST_F(GroupOverviewTest, ThePictureResourceIsAPngOfTheMembersPixels) {
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  Start();
  ShowOverview();
  tabs_.calls.clear();
  bool found = false;
  const std::string png = Fetch(PicturePath(2), &found);
  ASSERT_TRUE(found);
  const FaviconBitmap& bitmap = tabs_.thumbnails[2];
  EXPECT_EQ(EncodePngFromBgra(bitmap.bgra.data(), 32, 20), png);
  EXPECT_EQ(0, tabs_.CountCalls("thumbnail"));
}

// A tab that is no member of a shown overview, a member without a picture and
// a malformed address are not found.
TEST_F(GroupOverviewTest, NoPictureIsFoundForAnUnknownTabOrOneWithout) {
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  tabs_.thumbnails[3] = SolidFavicon(32, 20, 50);
  Start();
  ShowOverview();
  bool found = true;
  EXPECT_EQ("", Fetch("/thumbnail/3/1.png", &found));
  EXPECT_FALSE(found);
  Fetch("/thumbnail/1/1.png", &found);
  EXPECT_FALSE(found);
  Fetch("/thumbnail/99/1.png", &found);
  EXPECT_FALSE(found);
  Fetch("/thumbnail/2.png", &found);
  EXPECT_FALSE(found);
  Fetch("/thumbnail/2/x.png", &found);
  EXPECT_FALSE(found);
}

// Mac rebuilds the pictures whenever the members change (refresh(),
// :90-104): the revision moves when the picture does, and only then, so the
// page loads a newer picture and keeps an unchanged one.
TEST_F(GroupOverviewTest, TheRevisionChangesWhenThePictureDoes) {
  Start();
  ShowOverview();
  EXPECT_EQ(0, PictureOf(2));
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  TabsSnapshot now = Grouped();
  now.items[1].title = "Seen";
  Snapshot(now);
  const int64_t first = PictureOf(2);
  EXPECT_GT(first, 0);
  now.items[1].title = "Seen again";
  Snapshot(now);
  EXPECT_EQ(first, PictureOf(2));
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 60);
  now.items[1].title = "Changed";
  Snapshot(now);
  EXPECT_GT(PictureOf(2), first);
  bool found = false;
  EXPECT_EQ(EncodePngFromBgra(tabs_.thumbnails[2].bgra.data(), 32, 20),
            Fetch(PicturePath(2), &found));
}

// Pictures are read while an overview shows, for its members only; closed,
// its pictures are gone.
TEST_F(GroupOverviewTest, NothingIsReadWhileNoOverviewShows) {
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  tabs_.thumbnails[3] = SolidFavicon(32, 20, 50);
  Start();
  Snapshot(Grouped());
  EXPECT_EQ(0, tabs_.CountCalls("thumbnail"));
  ShowOverview();
  EXPECT_EQ(0, tabs_.CountCalls("thumbnail 100 3"));
  EXPECT_GT(tabs_.CountCalls("thumbnail 100 2"), 0);
  const std::string path = PicturePath(2);
  CloseButton();
  ASSERT_TRUE(Open().empty());
  tabs_.calls.clear();
  Snapshot(Grouped());
  bool found = true;
  Fetch(path, &found);
  EXPECT_FALSE(found);
  EXPECT_EQ(0, tabs_.CountCalls("thumbnail"));
}

// Mac refreshes the pictures when a member or its title, url or favicon
// changes (GroupOverviewView.swift:62-84, :214-245), not for a change of a
// tab outside the group: such a snapshot reads nothing again.
TEST_F(GroupOverviewTest, AChangeOutsideTheGroupReadsNoPicture) {
  tabs_.thumbnails[2] = SolidFavicon(32, 20, 40);
  Start();
  ShowOverview();
  const int64_t first = PictureOf(2);
  tabs_.calls.clear();
  TabsSnapshot now = Grouped();
  now.items[2].title = "Elsewhere";
  Snapshot(now);
  EXPECT_EQ(0, tabs_.CountCalls("thumbnail"));
  EXPECT_EQ(first, PictureOf(2));
  bool found = false;
  Fetch(PicturePath(2), &found);
  EXPECT_TRUE(found);
}

// The header's editor starts with the group's own title, empty when it
// has none (Mac GroupOverviewView.swift:623-626, rawTitle).
TEST_F(GroupOverviewTest, TheOverlayIsToldTheGroupAndItsOwnTitle) {
  Start();
  ShowOverview();
  EXPECT_TRUE(OverlayHas(Open(), R"({"group":"g1","name":"Work"})"));
  Snapshot(Grouped(""));
  EXPECT_TRUE(OverlayHas(Open(), R"({"group":"g1","name":""})"));
}

// Mac GroupOverviewView.swift:155-167: the trimmed title, nothing when it did
// not change; an empty one is allowed.
TEST_F(GroupOverviewTest, ACommittedTitleRenamesTheGroup) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  Title("commit", "  Work ");
  EXPECT_TRUE(Calls().empty());
  Title("commit", "  Reading  ");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_rename 100 g1 Reading"});
  tabs_.calls.clear();
  Snapshot(Grouped("Reading"));
  Title("commit", "");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_rename 100 g1 "});
}

// :627, :644-649 (.onDisappear): the draft is committed when the overview
// goes with the editor open.
TEST_F(GroupOverviewTest, ADraftIsCommittedWhenTheOverviewCloses) {
  Start();
  ShowOverview();
  Title("draft", "Later");
  tabs_.calls.clear();
  TabsSnapshot now = Grouped();
  now.items[0].active = false;
  now.items[2].active = true;
  Snapshot(now);
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_rename 100 g1 Later"});
}

TEST_F(GroupOverviewTest, ADraftOfAGroupThatIsGoneIsDropped) {
  Start();
  ShowOverview();
  Title("draft", "Later");
  tabs_.calls.clear();
  Snapshot(ThreeTabs());
  EXPECT_TRUE(Calls().empty());
}

TEST_F(GroupOverviewTest, ADraftCommittedByTheEditorIsNotSentAgain) {
  Start();
  ShowOverview();
  Title("draft", "Late");
  Title("commit", "Later");
  tabs_.calls.clear();
  CloseButton();
  EXPECT_TRUE(Calls().empty());
}

// The editor goes with the view when the window shows another Space.
TEST_F(GroupOverviewTest, ASpaceSwitchCommitsTheDraft) {
  Start();
  ShowOverview();
  Title("draft", "Later");
  tabs_.calls.clear();
  Page(R"({"v":1,"type":"space_select","space_id":"s2"})");
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, 1, "Default");
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("group_rename 100 g1 Later"), 1);
}

// :171-183: a colour applies at once; nothing for the colour it has.
TEST_F(GroupOverviewTest, AColourPressRecoloursTheGroup) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  Colour("blue");
  Colour("nonsense");
  EXPECT_TRUE(Calls().empty());
  Colour("red");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_color 100 g1 red"});
  EXPECT_FALSE(Open().empty());
}

// BrowserState+GroupOverview.swift createNewTabAtEndOfCurrentOverviewGroup:
// the overview is cleared, a new tab page joins as the last member.
TEST_F(GroupOverviewTest, TheNewTabCardOpensTheGroupsLastTab) {
  Start();
  ShowOverview();
  tabs_.calls.clear();
  const int32_t tab = tabs_.next_opened;
  NewTabCard();
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 ", "place 100 " + std::to_string(tab) + " 3",
                         "group_add 100 g1 " + std::to_string(tab)}));
}

TEST_F(GroupOverviewTest, ThePanelOpensEmptyOverTheOverview) {
  Start();
  OpenPanel("example.com/behind");
  EXPECT_NE(Panel().find("example.com/behind"), std::string::npos);
  Overlay("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
          std::to_string(IdOf(Panel())) + ",\"reason\":\"escape\"}");
  ShowOverview();
  OpenPanel("example.com/behind");
  EXPECT_EQ(Panel().find("example.com/behind"), std::string::npos);
}

// createTabInCurrentOverviewGroup (groupIndex 0): the new tab stands before
// the first member, then joins; no other tab is navigated.
TEST_F(GroupOverviewTest, ASubmissionMakesATabTheFirstMember) {
  Start();
  ShowOverview();
  OpenPanel("");
  tabs_.calls.clear();
  const int32_t tab = tabs_.next_opened;
  SubmitPanel("example.com");
  EXPECT_TRUE(Open().empty());
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 about:blank", "navigate 100 example.com",
                         "place 100 " + std::to_string(tab) + " 1",
                         "group_add 100 g1 " + std::to_string(tab)}));
}

TEST_F(GroupOverviewTest, WithoutAnOverviewASubmissionNavigatesAsBefore) {
  Start();
  OpenPanel("");
  tabs_.calls.clear();
  SubmitPanel("example.com");
  EXPECT_EQ(Calls(), std::vector<std::string>{"navigate 100 example.com"});
}

// Mac BrowserState+Split.swift:1834: no "Split with New Tab" while the
// overview shows. Tab 3, the group's non-member, stays the active one.
TEST_F(GroupOverviewTest, SplitWithNewTabDoesNothingWhileTheOverviewShows) {
  Start();
  ShowOverview();
  ASSERT_FALSE(Open().empty());
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell_, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_TRUE(Calls().empty());
  Page(R"({"v":1,"type":"app_menu","x":250,"y":32,"width":24,"height":24})");
  const std::string menu = port_.posts.back().json;
  EXPECT_NE(
      OverlayMenuRow(menu, "app_split_with_new_tab").find("\"enabled\":false"),
      std::string::npos);
}

// A pane of a split with room gets no new pane either while
// the overview shows (Mac BrowserState+Split.swift:1834 comes before the
// room check, :1836-1837).
TEST_F(GroupOverviewTest,
       SplitWithNewTabOnAPaneDoesNothingWhileTheOverviewShows) {
  Start();
  Snapshot(GroupedSplit({1, 2}));
  ShowOverview();
  ASSERT_FALSE(Open().empty());
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell_, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_TRUE(Calls().empty());
}

// The agent's lock (agent_lock.cc: Rename Group, Change Color and New Tab in
// Group are disabled): the module alone, as the controller gives it a host.
TEST(GroupOverviewLockTest, TheLockRefusesTheEditorAndTheNewTabCard) {
  FakeOverlayPort port;
  FakeFeatureHost host(&port);
  constexpr ShellId kShell = 7;
  host.presented[kShell] = 100;
  host.normal_tabs[kShell] = Grouped().items;
  host.groups[kShell] = Grouped().groups;
  host.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
  host.Overlay().OnOverlayReady(kShell);
  GroupOverviewUi overview(host);
  overview.Show(kShell, "g1");
  uint32_t id = 0;
  for (const auto& post : port.posts) {
    if (post.json.find("\"kind\":\"group_overview\"") != std::string::npos) {
      id = OverlayId(post.json);
    }
  }
  ASSERT_NE(id, 0u);
  host.agent_locked.insert(kShell);
  const auto send = [&](const std::string& type, const std::string& rest) {
    host.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"" + type +
                    "\",\"id\":" + std::to_string(id) + "," + rest + "}");
  };
  send("overview_title", R"("action":"commit","text":"Mine")");
  send("overview_title", R"("action":"draft","text":"Mine")");
  send("overview_color", R"("value":"red")");
  send("button", R"("button":"new_tab")");
  EXPECT_EQ(overview.ShownGroup(kShell), "g1");
  overview.Clear(kShell);
  for (const std::string& call : host.tabs.calls) {
    EXPECT_NE(call.rfind("group_", 0), 0u) << call;
  }
  EXPECT_TRUE(host.group_calls.empty());
}

// The same for the "New Tab" card.
TEST(GroupOverviewReentryTest, AnotherBrowserAfterTheClearGetsNoNewTab) {
  FakeOverlayPort port;
  FakeFeatureHost host(&port);
  constexpr ShellId kShell = 7;
  host.presented[kShell] = 100;
  host.normal_tabs[kShell] = Grouped().items;
  host.groups[kShell] = Grouped().groups;
  host.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
  host.Overlay().OnOverlayReady(kShell);
  GroupOverviewUi overview(host);
  overview.Show(kShell, "g1");
  uint32_t id = 0;
  for (const auto& post : port.posts) {
    if (post.json.find("\"kind\":\"group_overview\"") != std::string::npos) {
      id = OverlayId(post.json);
    }
  }
  ASSERT_NE(id, 0u);
  host.on_slice = [&](auto&&...) { host.presented[kShell] = 200; };
  host.Overlay().OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
                  ",\"button\":\"new_tab\"}");
  EXPECT_TRUE(host.group_calls.empty());
}

// --- A sidebar field over the overview ------------------------------------

// Mac: the field becomes the first responder with the overview up
// (BookmarkCellView.swift:911-928); Escape closes the overview
// (GroupOverviewViewController.swift:83-92). The row's menu, then the field.
class OverviewFieldTest : public GroupOverviewTest {
 protected:
  void AreaMenuChoose(const char* item) {
    Page(R"({"v":1,"type":"area_menu","x":50,"y":600})");
    uint32_t id = 0;
    for (const FakeOverlayPort::PostCall& post : port_.posts) {
      if (post.json.find("\"kind\":\"menu\"") != std::string::npos) {
        id = IdOf(post.json);
      }
    }
    ASSERT_NE(id, 0u);
    Overlay("{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(id) +
            ",\"item\":\"" + item + "\"}");
  }
  // The overlay was hidden and shown again without the keyboard, in the
  // overview's window, and the shell page was given the keyboard.
  void ExpectLent(size_t hides_before) {
    ASSERT_EQ(port_.hides.size(), hides_before + 1);
    ASSERT_EQ(port_.hide_at.back(), port_.shows.size() - 1);
    EXPECT_FALSE(port_.shows.back().focus);
    EXPECT_EQ(port_.shows.back().rect,
              port_.shows[port_.shows.size() - 2].rect);
    EXPECT_EQ(port_.shows.back().regions,
              port_.shows[port_.shows.size() - 2].regions);
    EXPECT_NE(
        std::find(host_.focus_log.begin(), host_.focus_log.end(), "shell-page"),
        host_.focus_log.end());
  }
};

TEST_F(OverviewFieldTest, NewFolderOverTheOverviewGivesTheFieldTheKeyboard) {
  Start();
  ShowOverview();
  ASSERT_FALSE(Open().empty());
  const size_t hides = port_.hides.size();
  AreaMenuChoose("new_folder");
  ExpectLent(hides);
  EXPECT_FALSE(Open().empty());
}

TEST_F(OverviewFieldTest, TheNewSpaceFormOverTheOverviewGetsTheKeyboard) {
  Start();
  ShowOverview();
  const size_t hides = port_.hides.size();
  AreaMenuChoose("new_space");
  ExpectLent(hides);
}

// The field's end (the page's bm_edit_end): the overview has the keyboard
// again, in the same window, not hidden first.
TEST_F(OverviewFieldTest, TheFieldsEndGivesTheOverviewTheKeyboardBack) {
  Start();
  ShowOverview();
  AreaMenuChoose("new_folder");
  const size_t hides = port_.hides.size();
  const FakeOverlayPort::ShowCall lent = port_.shows.back();
  ASSERT_FALSE(lent.focus);
  Page(R"({"v":1,"type":"bm_edit_end"})");
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().rect, lent.rect);
  EXPECT_EQ(port_.shows.back().regions, lent.regions);
  EXPECT_EQ(port_.hides.size(), hides);
  EXPECT_FALSE(Open().empty());
}

// Escape in the shell page while the overview shows (the page's
// group_overview_close): the overview closes; the overlay hides without
// the keyboard, so the field keeps it (rule 31).
TEST_F(OverviewFieldTest, TheShellPagesEscapeClosesTheOverview) {
  Start();
  ShowOverview();
  AreaMenuChoose("new_folder");
  const size_t shows = port_.shows.size();
  const size_t focus = host_.focus_log.size();
  Page(R"({"v":1,"type":"group_overview_close"})");
  EXPECT_TRUE(Open().empty());
  for (size_t i = shows; i < port_.shows.size(); ++i) {
    EXPECT_FALSE(port_.shows[i].focus) << "call " << i;
  }
  // Nothing gives the keyboard elsewhere.
  for (size_t i = focus; i < host_.focus_log.size(); ++i) {
    EXPECT_NE(host_.focus_log[i], "instance") << "call " << i;
  }
}

// Without the overview the field's way is as before: no hide, no show.
TEST_F(OverviewFieldTest, WithoutTheOverviewNewFolderOnlyFocusesThePage) {
  Start();
  AreaMenuChoose("new_folder");
  const size_t hides = port_.hides.size();
  const size_t shows = port_.shows.size();
  host_.RunTasks();
  EXPECT_EQ(port_.hides.size(), hides);
  EXPECT_EQ(port_.shows.size(), shows);
  EXPECT_NE(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "shell-page"),
      host_.focus_log.end());
  Page(R"({"v":1,"type":"bm_edit_end"})");
  EXPECT_EQ(port_.shows.size(), shows);
}

}  // namespace
}  // namespace phi_client
