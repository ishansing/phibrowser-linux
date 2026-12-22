// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The tab list, navigation state, page actions and favicons of the shell
// controller, driven through the controller's and the delegate's
// public interface with a fake host and a fake tab backend. The requirements
// behind the expectations are in protocol/README.md ("Slices tabs and nav")
// and the framework's ABI header (OnWindowChanged, rules 1 and 5-6).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/client_delegate.h"
#include "client/linux_shell_controller.h"
#include "client/png_encode.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int64_t kWindow = 42;
constexpr int64_t kOther = 43;

bool NoResources(std::string_view path, std::string_view* data) {
  if (path == "index.html") {
    *data = "<html>index</html>";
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

TabItem Tab(int32_t id,
            const char* title,
            const char* url,
            bool active = false) {
  TabItem item;
  item.id = id;
  item.title = title;
  item.url = url;
  item.active = active;
  return item;
}

TabsSnapshot TwoTabs() {
  TabsSnapshot snapshot;
  snapshot.items = {Tab(101, "One", "https://one/", true),
                    Tab(102, "Two", "https://two/")};
  snapshot.nav.url = "https://one/";
  // What the real Snapshot (CopyWindowSnapshot) fills for the active tab.
  snapshot.nav.copy_url = "https://one/";
  return snapshot;
}

constexpr char kTwoTabsSlices[] =
    R"({"v":1,"type":"state","state":{"tabs":{"items":[{"id":101,)"
    R"("title":"One","url":"https://one/","visible_url":"","active":true,)"
    R"("loading":false,"unloaded":false,"audible":false,"muted":false,"favicon":0},{"id":102,)"
    R"("title":"Two","url":"https://two/","visible_url":"","active":false,)"
    R"("loading":false,)"
    R"("unloaded":false,"audible":false,"muted":false,"favicon":0}]},)"
    R"("nav":{"url":"https://one/","copy_url":"https://one/","title":"","not_secure":"","can_go_back":false,)"
    R"("can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1}}})";

class TabsControllerTest : public testing::Test {
 protected:
  TabsControllerTest() : controller_(&host_, &NoResources, 10, 3) {
    controller_.SetTabBackend(&backend_);
    controller_.SetCommandHost(&commands_);
  }

  // Tasks nobody ran would leak their context under the sanitizers.
  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    EXPECT_EQ(1u, host_.shows.size());
    return host_.shows.empty() ? 0 : host_.shows[0];
  }

  // A Browser is created and presented, as the framework does it.
  void Present(int64_t window) {
    ASSERT_NE(0u, framework_.ChromiumBrowser(window));
  }

  void Change(int64_t window,
              const TabsSnapshot& snapshot,
              WindowChangeReason reason) {
    ViewOf view(window, snapshot);
    controller_.OnWindowChanged(view.view, reason);
  }

  void Send(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
  }
  static std::string Action(const std::string& type,
                            const std::string& members = "") {
    return R"({"v":1,"type":")" + type + "\"" + members + "}";
  }

  // The shell is open with `window` presented showing TwoTabs, the page
  // ready and the posts so far forgotten.
  ShellId OpenWithTwoTabs(const TabsSnapshot& tabs = TwoTabs()) {
    backend_.windows[kWindow] = tabs;
    const ShellId shell = Open();
    Present(kWindow);
    host_.posts.clear();
    backend_.calls.clear();
    return shell;
  }

  std::string LastPost() const {
    return host_.posts.empty() ? "" : host_.posts.back().json;
  }

  void CloseBrowser(int64_t window) {
    host_.KillWindow(window);
    controller_.OnBrowserWindowClosing(window);
  }

  FakeShellHost host_;
  FakeTabBackend backend_;
  FakeCommandHost commands_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// --- What the page is given ------------------------------------------------

TEST_F(TabsControllerTest, PageReadyGetsEmptyTabsAndNavWhenNothingIsPresented) {
  const ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(SliceIs(LastPost(), "tabs", R"({"items":[]})"));
  EXPECT_TRUE(
      HasMembers(SliceOf(LastPost(), "nav"), R"({"url":"","copy_url":""})"));
}

TEST_F(TabsControllerTest, WithoutABackendTheFullStateHasNoTabs) {
  FakeShellHost host;
  LinuxShellController bare(&host, &NoResources, 10, 3);
  bare.OnProfileLoaded();
  bare.OnShellPageReady(host.shows[0]);
  ASSERT_EQ(1u, host.posts.size());
  EXPECT_EQ(std::string::npos, host.posts[0].json.find("\"tabs\""));
  EXPECT_EQ(std::string::npos, host.posts[0].json.find("\"nav\""));
}

TEST_F(TabsControllerTest, PresentingAWindowSendsItsTabsAndNavOnce) {
  backend_.windows[kWindow] = TwoTabs();
  const ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  host_.posts.clear();
  Present(kWindow);
  EXPECT_EQ(1, backend_.CountCalls("snapshot " + std::to_string(kWindow)));
  // The placeholder slice did not change; one message carries tabs and nav.
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kTwoTabsSlices, LastPost()));
}

TEST_F(TabsControllerTest, PageReadyAfterPresentingGetsTheFullState) {
  backend_.windows[kWindow] = TwoTabs();
  const ShellId shell = Open();
  Present(kWindow);
  host_.posts.clear();
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("\"versions\""));
  EXPECT_TRUE(
      JsonEq(SliceOf(kTwoTabsSlices, "tabs"), SliceOf(LastPost(), "tabs")));
  EXPECT_NE(std::string::npos, LastPost().find("\"id\":102"));
}

TEST_F(TabsControllerTest, AWindowChangeOfTheTitleSendsOnlyTheTabsSlice) {
  const ShellId shell = OpenWithTwoTabs();
  (void)shell;
  TabsSnapshot changed = TwoTabs();
  changed.items[1].title = "Two, renamed";
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("Two, renamed"));
  EXPECT_EQ(std::string::npos, LastPost().find("\"nav\""));
}

// The window title follows the active page, which a pinned or
// bookmark tab is not in the tab list: the nav slice carries its title.
TEST_F(TabsControllerTest, ATitleChangeOfTheActivePageSendsOnlyNav) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.nav.title = "New title";
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"nav":{"url":"https://one/",)"
      R"("copy_url":"https://one/",)"
      R"("title":"New title","not_secure":"","can_go_back":false,)"
      R"("can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1}}})",
      LastPost()));
}

// The Not secure cue rides the nav slice.
TEST_F(TabsControllerTest, ANotSecureReadingOfTheActivePageSendsOnlyNav) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  backend_.not_secure[kWindow] = "http";
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"nav":{"url":"https://one/",)"
      R"("copy_url":"https://one/",)"
      R"("title":"","not_secure":"http","can_go_back":false,)"
      R"("can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1}}})",
      LastPost()));
}

TEST_F(TabsControllerTest, AWindowChangeOfOnlyTheNavStateSendsOnlyNav) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.nav.can_go_back = true;
  changed.nav.loading = true;
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"nav":{"url":"https://one/",)"
      R"("copy_url":"https://one/",)"
      R"("title":"","not_secure":"","can_go_back":true,"can_go_forward":false,"loading":true,"reader":false,"page_color":"","progress":1}}})",
      LastPost()));
}

TEST_F(TabsControllerTest, AChangeOfBothSendsBothInOneMessage) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.items.push_back(Tab(103, "Three", "https://three/"));
  changed.nav.loading = true;
  Change(kWindow, changed, WindowChangeReason::kTabs);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("\"id\":103"));
  EXPECT_TRUE(HasMembers(SliceOf(LastPost(), "nav"),
                         R"({"loading":true,"reader":false})"));
}

TEST_F(TabsControllerTest, AnUnchangedSnapshotSendsNothing) {
  OpenWithTwoTabs();
  for (WindowChangeReason reason :
       {WindowChangeReason::kBulk, WindowChangeReason::kTabs,
        WindowChangeReason::kNavigation, WindowChangeReason::kGroups,
        WindowChangeReason::kSplits, WindowChangeReason::kFaviconReady,
        WindowChangeReason::kAudio}) {
    Change(kWindow, TwoTabs(), reason);
  }
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabsControllerTest, APageColorChangeSendsNothingAndReadsNothing) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.items[0].title = "would show if it were read";
  Change(kWindow, changed, WindowChangeReason::kPageColor);
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, AudioChangesSendTheTabsSlice) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.items[1].audible = true;
  changed.items[1].muted = true;
  Change(kWindow, changed, WindowChangeReason::kAudio);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(SliceItemWithId(LastPost(), "tabs", 102),
                         R"({"audible":true,"muted":true})"));
}

// Tab groups: the snapshot's groups reach the page, and a change of any
// one field alone is one send (the comparison covers every field).
TabsSnapshot GroupedTabs() {
  TabsSnapshot snapshot = TwoTabs();
  snapshot.items[1].group_id = "g1";
  TabGroup group;
  group.id = "g1";
  group.title = "Work";
  group.color = phi_framework::TabGroupColor::kBlue;
  group.collapsed = false;
  snapshot.groups = {group};
  return snapshot;
}

TEST_F(TabsControllerTest, TheGroupsOfTheSnapshotReachThePage) {
  OpenWithTwoTabs();
  host_.posts.clear();
  Change(kWindow, GroupedTabs(), WindowChangeReason::kGroups);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(SliceItemWithId(LastPost(), "tabs", 102),
                         R"({"group":"g1"})"));
  EXPECT_TRUE(HasMembers(SliceOf(LastPost(), "tabs"),
                         R"({"groups":[{"id":"g1","title":"Work",)"
                         R"("color":"blue","collapsed":false}]})"));
}

TEST_F(TabsControllerTest, EachGroupFieldAloneIsOneSendAndNoChangeIsNone) {
  OpenWithTwoTabs(GroupedTabs());
  const std::vector<TabsSnapshot> changes = [] {
    std::vector<TabsSnapshot> all;
    TabsSnapshot title = GroupedTabs();
    title.groups[0].title = "Home";
    all.push_back(title);
    TabsSnapshot color = GroupedTabs();
    color.groups[0].color = phi_framework::TabGroupColor::kRed;
    all.push_back(color);
    TabsSnapshot collapsed = GroupedTabs();
    collapsed.groups[0].collapsed = true;
    all.push_back(collapsed);
    TabsSnapshot member = GroupedTabs();
    member.items[1].group_id = "";
    all.push_back(member);
    TabsSnapshot other = GroupedTabs();
    other.items[1].group_id = "g2";
    all.push_back(other);
    return all;
  }();
  for (const TabsSnapshot& changed : changes) {
    // Back to the grouped state, then the one change, with the reason that
    // is not kGroups: the collapsed state comes with kTabs and kBulk too.
    Change(kWindow, GroupedTabs(), WindowChangeReason::kBulk);
    host_.posts.clear();
    Change(kWindow, changed, WindowChangeReason::kTabs);
    EXPECT_EQ(1u, host_.posts.size());
    host_.posts.clear();
    Change(kWindow, changed, WindowChangeReason::kTabs);
    EXPECT_TRUE(host_.posts.empty());
  }
}

// Split view: the snapshot's splits reach the page with the tabs, and a
// change of any one field alone is one send (the comparison covers every
// field, as for the groups).
TabsSnapshot SplitTabs() {
  TabsSnapshot snapshot = TwoTabs();
  snapshot.items[0].split_id = "s1";
  snapshot.items[1].split_id = "s1";
  TabSplit split;
  split.id = "s1";
  split.tabs = {snapshot.items[0].id, snapshot.items[1].id};
  snapshot.splits = {split};
  return snapshot;
}

TEST_F(TabsControllerTest, TheSplitsOfTheSnapshotReachThePage) {
  OpenWithTwoTabs();
  host_.posts.clear();
  Change(kWindow, SplitTabs(), WindowChangeReason::kSplits);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find(R"("split":"s1")"));
  const std::string expected =
      R"("splits":[{"id":"s1","layout":"vertical","tabs":[)" +
      std::to_string(SplitTabs().items[0].id) + "," +
      std::to_string(SplitTabs().items[1].id) + "]}]";
  EXPECT_NE(std::string::npos, LastPost().find(expected)) << LastPost();
}

TEST_F(TabsControllerTest, EachSplitFieldAloneIsOneSendAndNoChangeIsNone) {
  OpenWithTwoTabs(SplitTabs());
  const std::vector<TabsSnapshot> changes = [] {
    std::vector<TabsSnapshot> all;
    TabsSnapshot id = SplitTabs();
    id.splits[0].id = "s2";
    all.push_back(id);
    TabsSnapshot layout = SplitTabs();
    layout.splits[0].horizontal = true;
    all.push_back(layout);
    TabsSnapshot order = SplitTabs();
    std::swap(order.splits[0].tabs[0], order.splits[0].tabs[1]);
    all.push_back(order);
    TabsSnapshot member = SplitTabs();
    member.items[1].split_id = "";
    all.push_back(member);
    TabsSnapshot gone = SplitTabs();
    gone.splits.clear();
    all.push_back(gone);
    return all;
  }();
  for (const TabsSnapshot& changed : changes) {
    Change(kWindow, SplitTabs(), WindowChangeReason::kBulk);
    host_.posts.clear();
    Change(kWindow, changed, WindowChangeReason::kTabs);
    EXPECT_EQ(1u, host_.posts.size());
    host_.posts.clear();
    Change(kWindow, changed, WindowChangeReason::kTabs);
    EXPECT_TRUE(host_.posts.empty());
  }
}

TEST_F(TabsControllerTest, OnlyThePresentedWindowIsRead) {
  OpenWithTwoTabs();
  framework_.ChromiumBrowser(kOther);
  host_.posts.clear();
  backend_.calls.clear();
  TabsSnapshot other;
  other.items = {Tab(900, "Other space", "https://other/")};
  Change(kOther, other, WindowChangeReason::kBulk);
  Change(12345, other, WindowChangeReason::kBulk);  // Not ours at all.
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, ChangesBeforeAnythingIsPresentedAreIgnored) {
  Open();
  host_.posts.clear();
  Change(kWindow, TwoTabs(), WindowChangeReason::kBulk);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabsControllerTest, ChangesWithoutABackendAreIgnored) {
  FakeShellHost host;
  LinuxShellController bare(&host, &NoResources, 10, 3);
  bare.OnProfileLoaded();
  FrameworkDriver framework(&bare, &host);
  framework.ChromiumBrowser(kWindow);
  host.posts.clear();
  ViewOf view(kWindow, TwoTabs());
  bare.OnWindowChanged(view.view, WindowChangeReason::kBulk);
  EXPECT_TRUE(host.posts.empty());
  host.RunTasks();  // The posted tasks own their closures.
}

TEST_F(TabsControllerTest, ClosingThePresentedWindowEmptiesTheList) {
  OpenWithTwoTabs();
  CloseBrowser(kWindow);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"tabs":{"items":[]},"nav":{"url":"",)"
      R"("copy_url":"","title":"","not_secure":"","can_go_back":false,"can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1}}})",
      LastPost()));
  // The id was dead from the moment the Browser closed: no call used it.
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_EQ(0, host_.dead_window_calls);
}

TEST_F(TabsControllerTest, ACancelledCloseRepresentsTheLowestInstance) {
  const ShellId shell = OpenWithTwoTabs();
  backend_.windows[kOther] = TabsSnapshot();
  backend_.windows[kOther].items = {Tab(500, "Fifth", "https://five/", true)};
  framework_.ChromiumBrowser(kOther);
  CloseBrowser(kWindow);  // Empties the list; kOther is not presented yet.
  host_.posts.clear();
  backend_.calls.clear();
  controller_.OnShellCloseCancelled(shell);
  EXPECT_EQ(1, backend_.CountCalls("snapshot " + std::to_string(kOther)));
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("\"id\":500"));
}

TEST_F(TabsControllerTest, ClosingTheShellEndsTheTabTraffic) {
  const ShellId shell = OpenWithTwoTabs();
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  host_.posts.clear();
  backend_.calls.clear();
  TabsSnapshot changed = TwoTabs();
  changed.items[0].title = "late";
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  Send(shell, Action("tab_close", R"(,"id":101)"));
  EXPECT_TRUE(host_.posts.empty());
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_EQ(0, host_.dead_id_calls);
}

TEST_F(TabsControllerTest, ADroppedPostIsNotLostWhenThePageIsReadyLater) {
  backend_.windows[kWindow] = TwoTabs();
  host_.page_ready = false;
  const ShellId shell = Open();
  Present(kWindow);
  EXPECT_TRUE(host_.posts.empty());  // Header rule 9: dropped.
  host_.page_ready = true;
  controller_.OnShellPageReady(shell);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("\"id\":101"));
}

// --- Favicons ---------------------------------------------------------------

TEST_F(TabsControllerTest, FaviconRevisionsAreInTheTabsSliceNotThePixels) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 16, 10);
  Open();
  Present(kWindow);
  EXPECT_TRUE(JsonEq(R"({"id":101,"title":"One","url":"https://one/",)"
                     R"("visible_url":"",)"
                     R"("active":true,"loading":false,"unloaded":false,)"
                     R"("audible":false,"muted":false,"favicon":1})",
                     SliceItemWithId(LastPost(), "tabs", 101)));
  EXPECT_NE(std::string::npos, LastPost().find(R"("id":102,)"));
  EXPECT_TRUE(
      HasMembers(SliceItemWithId(LastPost(), "tabs", 102), R"({"favicon":0})"));
  EXPECT_EQ(std::string::npos, LastPost().find("data:"));
}

TEST_F(TabsControllerTest, ChangedPixelsResendTheTabsWithANewRevision) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 16, 10);
  Open();
  Present(kWindow);
  host_.posts.clear();
  backend_.favicons[101] = SolidFavicon(16, 16, 11);
  Change(kWindow, TwoTabs(), WindowChangeReason::kFaviconReady);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(
      HasMembers(SliceItemWithId(LastPost(), "tabs", 101), R"({"favicon":2})"));
  host_.posts.clear();
  Change(kWindow, TwoTabs(), WindowChangeReason::kFaviconReady);  // Same.
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabsControllerTest, ATitleChangeDoesNotReadAnyFavicon) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 16, 10);
  backend_.favicons[102] = SolidFavicon(16, 16, 20);
  Open();
  Present(kWindow);
  backend_.calls.clear();
  host_.posts.clear();
  TabsSnapshot changed = TwoTabs();
  changed.items[0].title = "renamed";
  Change(kWindow, changed, WindowChangeReason::kNavigation);
  EXPECT_EQ(0, backend_.CountCalls("favicon"));
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("renamed"));
}

std::string Fetch(LinuxShellController* controller,
                  const char* path,
                  bool* found) {
  CollectingSink sink;
  *found = true;  // The controller must set it either way.
  controller->GetShellResource(path, &sink, found);
  return sink.text;
}

TEST_F(TabsControllerTest, TheFaviconResourceIsAPngOfThePresentedTabsPixels) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 8, 10);
  Open();
  Present(kWindow);
  backend_.calls.clear();
  bool found = false;
  const std::string png = Fetch(&controller_, "/favicon/101/1.png", &found);
  ASSERT_TRUE(found);
  EXPECT_EQ(std::string("\x89PNG\r\n\x1a\n", 8), png.substr(0, 8));
  // IHDR: width 16, height 8.
  EXPECT_EQ(std::string("\x00\x00\x00\x10\x00\x00\x00\x08", 8),
            png.substr(16, 8));
  const FaviconBitmap& bitmap = backend_.favicons[101];
  EXPECT_EQ(EncodePngFromBgra(bitmap.bgra.data(), 16, 8), png);
  EXPECT_EQ(1,
            backend_.CountCalls("favicon " + std::to_string(kWindow) + " 101"));
}

TEST_F(TabsControllerTest, TheRevisionInTheFaviconPathIsOnlyAName) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 16, 10);
  Open();
  Present(kWindow);
  bool found = false;
  const std::string current = Fetch(&controller_, "/favicon/101/1.png", &found);
  ASSERT_TRUE(found);
  EXPECT_EQ(current, Fetch(&controller_, "/favicon/101/77.png", &found));
  EXPECT_TRUE(found);
}

// The favicon of any page URL, for rows that name a page and
// not a tab. "/pageicon/<shell>/<epoch>/<percent-encoded url>.png".
TEST_F(TabsControllerTest, ThePageIconResourceIsAPngOfTheUrlsFavicon) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.url_favicons["https://a.example/p?q=1#f"] = SolidFavicon(16, 8, 10);
  const std::string shell = std::to_string(Open());
  Present(kWindow);
  backend_.calls.clear();
  bool found = false;
  const std::string png = Fetch(
      &controller_,
      ("/pageicon/" + shell + "/0/https%3A%2F%2Fa.example%2Fp%3Fq%3D1%23f.png")
          .c_str(),
      &found);
  ASSERT_TRUE(found);
  const FaviconBitmap& bitmap =
      backend_.url_favicons["https://a.example/p?q=1#f"];
  EXPECT_EQ(EncodePngFromBgra(bitmap.bgra.data(), 16, 8), png);
  EXPECT_EQ(1, backend_.CountCalls("favurl " + std::to_string(kWindow) +
                                   " https://a.example/p?q=1#f"));
  // The epoch only names the file.
  EXPECT_EQ(png, Fetch(&controller_,
                       ("/pageicon/" + shell +
                        "/7/https%3A%2F%2Fa.example%2Fp%3Fq%3D1%23f.png")
                           .c_str(),
                       &found));
  EXPECT_TRUE(found);
}

TEST_F(TabsControllerTest, ThePageIconResourceIsRefusedWhenThereIsNoIcon) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.url_favicons["https://a.example/"] = SolidFavicon(16, 16, 10);
  const std::string shell = std::to_string(Open());
  const auto icon = [&shell](const char* rest) {
    return "/pageicon/" + shell + "/0/" + rest;
  };
  bool found = true;
  // Nothing presented: no window to ask.
  EXPECT_EQ("", Fetch(&controller_,
                      icon("https%3A%2F%2Fa.example%2F.png").c_str(), &found));
  EXPECT_FALSE(found);
  Present(kWindow);
  // A URL without an icon (the framework starts fetching it).
  backend_.calls.clear();
  EXPECT_EQ("", Fetch(&controller_,
                      icon("https%3A%2F%2Fb.example%2F.png").c_str(), &found));
  EXPECT_FALSE(found);
  EXPECT_EQ(1, backend_.CountCalls("favurl " + std::to_string(kWindow) +
                                   " https://b.example/"));
  // A bitmap the PNG encoder cannot take.
  backend_.url_favicons["https://c.example/"] = SolidFavicon(16, 16, 1);
  backend_.url_favicons["https://c.example/"].bgra.resize(7);
  EXPECT_EQ("", Fetch(&controller_,
                      icon("https%3A%2F%2Fc.example%2F.png").c_str(), &found));
  EXPECT_FALSE(found);
  // Malformed paths are refused without asking the framework.
  backend_.calls.clear();
  for (const std::string& path :
       {std::string("/pageicon/"), icon(""), icon("x"), icon("x.jpg"),
        icon(".png"), icon("%zz.png"), icon("%2.png"),
        "/pageicon/" + shell + "/x/y.png", "/pageicon/" + shell + "//y.png",
        "/pageicon/" + shell + "/0", std::string("/pageicon/0/0/y.png"),
        std::string("/pageicon/x/0/y.png"),
        std::string("/pageicon//0/y.png")}) {
    found = true;
    EXPECT_EQ("", Fetch(&controller_, path.c_str(), &found)) << path;
    EXPECT_FALSE(found) << path;
  }
  EXPECT_EQ(0, backend_.CountCalls("favurl"));
}

TEST_F(TabsControllerTest, FaviconResourceIsRefusedWhenItCannotBeServed) {
  backend_.windows[kWindow] = TwoTabs();
  backend_.favicons[101] = SolidFavicon(16, 16, 10);
  Open();
  bool found = true;
  // Nothing presented yet.
  EXPECT_EQ("", Fetch(&controller_, "/favicon/101/1.png", &found));
  EXPECT_FALSE(found);
  Present(kWindow);
  // A tab that is not in the list (even if the framework had a favicon).
  backend_.favicons[999] = SolidFavicon(16, 16, 1);
  EXPECT_EQ("", Fetch(&controller_, "/favicon/999/1.png", &found));
  EXPECT_FALSE(found);
  // A listed tab without a favicon.
  EXPECT_EQ("", Fetch(&controller_, "/favicon/102/1.png", &found));
  EXPECT_FALSE(found);
  // A favicon the PNG encoder cannot take.
  backend_.favicons[102] = SolidFavicon(16, 16, 1);
  backend_.favicons[102].bgra.resize(7);
  EXPECT_EQ("", Fetch(&controller_, "/favicon/102/1.png", &found));
  EXPECT_FALSE(found);
  // Malformed paths.
  for (const char* path :
       {"/favicon/", "/favicon/101", "/favicon/101/", "/favicon/101/1",
        "/favicon/101/1.jpg", "/favicon/101/.png", "/favicon/x/1.png",
        "/favicon/101/x.png", "/favicon/-1/1.png", "/favicon//1.png",
        "/favicon/101/1.png/", "/favicon/101/1/2.png",
        "/favicon/99999999999/1.png", "/favicon/101/99999999999.png"}) {
    found = true;
    EXPECT_EQ("", Fetch(&controller_, path, &found)) << path;
    EXPECT_FALSE(found) << path;
  }
}

TEST_F(TabsControllerTest, FaviconResourceDoesNotDisturbTheEmbeddedPage) {
  OpenWithTwoTabs();
  bool found = false;
  EXPECT_EQ("<html>index</html>", Fetch(&controller_, "/", &found));
  EXPECT_TRUE(found);
  EXPECT_EQ("", Fetch(&controller_, "/favicon.ico", &found));
  EXPECT_FALSE(found);
}

TEST_F(TabsControllerTest, FaviconResourceWithoutABackendIsRefused) {
  FakeShellHost host;
  LinuxShellController bare(&host, &NoResources, 10, 3);
  bool found = true;
  EXPECT_EQ("", Fetch(&bare, "/favicon/101/1.png", &found));
  EXPECT_FALSE(found);
}

// --- Actions ----------------------------------------------------------------

TEST_F(TabsControllerTest, EveryActionReachesTheBackendWithThePresentedWindow) {
  const ShellId shell = OpenWithTwoTabs();
  const std::string w = std::to_string(kWindow);
  Send(shell, Action("tab_select", R"(,"id":102)"));
  Send(shell, Action("tab_close", R"(,"id":101)"));
  Send(shell, Action("tab_set_muted", R"(,"id":102,"muted":true)"));
  Send(shell, Action("tab_set_muted", R"(,"id":102,"muted":false)"));
  Send(shell, Action("tab_new"));
  Send(shell, Action("tab_reopen"));
  Send(shell, Action("nav_back"));
  Send(shell, Action("nav_forward"));
  Send(shell, Action("nav_reload"));
  Send(shell, Action("nav_stop"));
  Send(shell, Action("navigate", R"(,"text":"hello \"world\"")"));
  const std::vector<std::string> expected = {
      "activate " + w + " 102",
      "close " + w + " 101",
      "mute " + w + " 102",
      "unmute " + w + " 102",
      "back " + w,
      "forward " + w,
      "reload " + w,
      "stop " + w,
      "navigate " + w + " hello \"world\""};
  EXPECT_EQ(expected, backend_.calls);
  // New tab and reopen go through the command host (the same path as the
  // keys), not the tab backend.
  const std::vector<std::string> expected_commands = {"new_tab " + w + " ''",
                                                      "exec " + w + " 34028"};
  EXPECT_EQ(expected_commands, commands_.calls);
}

// A double click on a normal tab's row closes it when
// "Double-click to close tabs" is on and none of Ctrl, Shift, Alt, Meta is
// held (Mac Tab.swift:753-762 closeOnDoubleClick).
constexpr char kNoKeys[] =
    R"(,"id":101,"ctrl":false,"shift":false,"alt":false,"meta":false)";

TEST_F(TabsControllerTest, ADoubleClickDoesNothingWhileTheSettingIsOff) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, Action("tab_double_click", kNoKeys));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, ADoubleClickClosesTheTabWhileTheSettingIsOn) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.SetDoubleClickClosesTabs(true);
  Send(shell, Action("tab_double_click", kNoKeys));
  EXPECT_EQ(
      (std::vector<std::string>{"close " + std::to_string(kWindow) + " 101"}),
      backend_.calls);
}

TEST_F(TabsControllerTest, TheSettingFollowsAtOnce) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.SetDoubleClickClosesTabs(true);
  controller_.SetDoubleClickClosesTabs(false);
  Send(shell, Action("tab_double_click", kNoKeys));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, AHeldModifierKeepsTheTabOpen) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.SetDoubleClickClosesTabs(true);
  for (const char* held : {"ctrl", "shift", "alt", "meta"}) {
    std::string members = R"(,"id":101)";
    for (const char* key : {"ctrl", "shift", "alt", "meta"}) {
      members += std::string(R"(,")") + key + R"(":)" +
                 (std::string(key) == held ? "true" : "false");
    }
    Send(shell, Action("tab_double_click", members));
    EXPECT_TRUE(backend_.calls.empty()) << held;
  }
}

TEST_F(TabsControllerTest, ADoubleClickOnATabNotInTheListDoesNothing) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.SetDoubleClickClosesTabs(true);
  Send(shell, Action("tab_double_click",
                     R"(,"id":999,"ctrl":false,"shift":false,"alt":false,)"
                     R"("meta":false)"));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, ActionsOnATabNotInTheLastSentListDoNothing) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, Action("tab_select", R"(,"id":999)"));
  Send(shell, Action("tab_close", R"(,"id":999)"));
  Send(shell, Action("tab_set_muted", R"(,"id":999,"muted":true)"));
  Send(shell, Action("tab_select", R"(,"id":0)"));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, AnActionChecksTheListTheDroppedPostsStillBuilt) {
  // The page is not ready: nothing was delivered, but the list the client
  // holds (and would send on ready) is what actions are checked against.
  backend_.windows[kWindow] = TwoTabs();
  host_.page_ready = false;
  const ShellId shell = Open();
  Present(kWindow);
  backend_.calls.clear();
  Send(shell, Action("tab_select", R"(,"id":101)"));
  EXPECT_EQ(1u, backend_.calls.size());
}

TEST_F(TabsControllerTest, ATabThatLeftTheListCannotBeActedOn) {
  const ShellId shell = OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.items.pop_back();
  Change(kWindow, changed, WindowChangeReason::kTabs);
  backend_.calls.clear();  // The change read the favicon of tab 101.
  Send(shell, Action("tab_close", R"(,"id":102)"));
  EXPECT_TRUE(backend_.calls.empty());
  Send(shell, Action("tab_close", R"(,"id":101)"));
  EXPECT_EQ(1u, backend_.calls.size());
}

// A drag of a tab row (protocol/README.md, tab_move): three ungrouped tabs,
// a group of two, a split of two and one more ungrouped tab, in strip order.
TabsSnapshot TabsToMove() {
  TabsSnapshot snapshot;
  snapshot.items = {
      Tab(101, "A", "https://a/", true), Tab(102, "B", "https://b/"),
      Tab(103, "C", "https://c/"),       Tab(104, "G1", "https://g1/"),
      Tab(105, "G2", "https://g2/"),     Tab(106, "S1", "https://s1/"),
      Tab(107, "S2", "https://s2/"),     Tab(108, "D", "https://d/")};
  snapshot.items[3].group_id = "g1";
  snapshot.items[4].group_id = "g1";
  snapshot.items[5].split_id = "s1";
  snapshot.items[6].split_id = "s1";
  TabSplit split;
  split.id = "s1";
  split.tabs = {106, 107};
  snapshot.splits = {split};
  return snapshot;
}

std::string Move(int32_t id, int32_t before) {
  return R"({"v":1,"type":"tab_move","id":)" + std::to_string(id) +
         R"(,"before":)" + std::to_string(before) + "}";
}

TEST_F(TabsControllerTest, AMoveGoesBeforeTheTabTheDropNamed) {
  const ShellId shell = OpenWithTwoTabs(TabsToMove());
  const std::string w = std::to_string(kWindow);
  Send(shell, Move(101, 103));
  // A group's first tab: before the whole group.
  Send(shell, Move(102, 104));
  // A split's first pane: before the whole split.
  Send(shell, Move(108, 106));
  const std::vector<std::string> expected = {"before " + w + " 101 103",
                                             "before " + w + " 102 104",
                                             "before " + w + " 108 106"};
  EXPECT_EQ(expected, backend_.calls);
}

// Mac places a moved tab after the previous tab when none follows it
// (BrowserState.swift:8175-8193): the end of the list is after its last
// tab, ungrouped, not the end of the strip.
TEST_F(TabsControllerTest, AMoveToTheEndGoesAfterTheLastListedTab) {
  const ShellId shell = OpenWithTwoTabs(TabsToMove());
  const std::string w = std::to_string(kWindow);
  Send(shell, Move(101, 0));
  // The last tab itself: after the one before it, a split's pane.
  Send(shell, Move(108, 0));
  const std::vector<std::string> expected = {"after " + w + " 101 108 ",
                                             "after " + w + " 108 107 "};
  EXPECT_EQ(expected, backend_.calls);
}

TEST_F(TabsControllerTest, AMoveTheListDoesNotAllowDoesNothing) {
  const ShellId shell = OpenWithTwoTabs(TabsToMove());
  Send(shell, Move(999, 103));  // Not listed.
  Send(shell, Move(101, 999));  // The anchor is not listed.
  Send(shell, Move(101, 101));  // Before itself.
  Send(shell, Move(104, 101));  // A group's tab: no group is left by a drag.
  Send(shell, Move(106, 101));  // A split's pane: no split is broken.
  Send(shell, Move(101, 105));  // Inside a group: no group is joined.
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, AMoveToTheEndOfAListOfItselfDoesNothing) {
  TabsSnapshot one = TwoTabs();
  one.items.pop_back();
  const ShellId shell = OpenWithTwoTabs(one);
  Send(shell, Move(101, 0));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabsControllerTest, ActionsWithoutAPresentedInstanceDoNothing) {
  const ShellId shell = Open();
  Send(shell, Action("tab_new"));
  Send(shell, Action("nav_back"));
  Send(shell, Action("navigate", R"(,"text":"x")"));
  Send(shell, Action("tab_select", R"(,"id":101)"));
  Send(shell, Action("tab_reopen"));
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(TabsControllerTest, ActionsAfterThePresentedWindowClosedDoNothing) {
  const ShellId shell = OpenWithTwoTabs();
  CloseBrowser(kWindow);
  backend_.calls.clear();
  Send(shell, Action("tab_new"));
  Send(shell, Action("tab_close", R"(,"id":101)"));
  Send(shell, Action("nav_reload"));
  Send(shell, Action("tab_reopen"));
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(TabsControllerTest, ActionsFromAnotherShellOrWithoutOneAreIgnored) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell + 1, Action("tab_new"));
  Send(0, Action("tab_new"));
  controller_.OnShellPageMessage(shell, nullptr);
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(TabsControllerTest, MalformedActionsAreDropped) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, R"({"v":2,"type":"tab_new"})");
  Send(shell, R"({"v":1,"type":"tab_select"})");
  Send(shell, R"({"v":1,"type":"tab_select","id":"101"})");
  Send(shell, R"({"v":1,"type":"tab_set_muted","id":101})");
  Send(shell, R"({"v":1,"type":"navigate"})");
  Send(shell, R"({"v":1,"type":"tab_new")");
  Send(shell, "not json");
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(TabsControllerTest, ActionsWithoutABackendDoNothing) {
  FakeShellHost host;
  LinuxShellController bare(&host, &NoResources, 10, 3);
  bare.OnProfileLoaded();
  const ShellId shell = host.shows[0];
  FrameworkDriver framework(&bare, &host);
  framework.ChromiumBrowser(kWindow);
  bare.OnShellPageMessage(shell, R"({"v":1,"type":"tab_new"})");  // No crash.
  SUCCEED();
}

TEST_F(TabsControllerTest, AFailingBackendCallChangesNothingElse) {
  const ShellId shell = OpenWithTwoTabs();
  backend_.actions_succeed = false;
  Send(shell, Action("tab_close", R"(,"id":101)"));
  Send(shell, Action("nav_back"));
  EXPECT_EQ(2u, backend_.calls.size());
  EXPECT_TRUE(host_.posts.empty());  // The state moves only on a change.
  backend_.actions_succeed = true;
  Send(shell, Action("tab_select", R"(,"id":102)"));
  EXPECT_EQ(3u, backend_.calls.size());
}

TEST_F(TabsControllerTest, TheSidebarAndContentRectMessagesStillWork) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, R"({"v":1,"type":"set_sidebar_width","width":320})");
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":320}}})",
             LastPost()));
  Send(shell,
       R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4})");
  EXPECT_EQ(1u, host_.rects.size());
  EXPECT_TRUE(backend_.calls.empty());
}

// --- New tab and reopen share the keys' path ---------------------------------

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kShift = phi_framework::kShellKeyShift;

TEST_F(TabsControllerTest, NewTabActionInPlaceholderModeDoesWhatCtrlTDoes) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.OnPlaceholderModeChanged(kWindow, true);
  host_.posts.clear();
  Send(shell, Action("tab_new"));
  const std::vector<std::string> by_action = commands_.calls;
  ASSERT_EQ(1u, by_action.size());
  EXPECT_EQ("new_tab 42 ''", by_action[0]);  // NewTab(window, "") once.
  EXPECT_TRUE(backend_.calls.empty());       // Not IDC_NEW_TAB.

  commands_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, kWindow, 'T', kCtrl, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_EQ(by_action, commands_.calls);
}

TEST_F(TabsControllerTest, NewTabActionOutsidePlaceholderModeMatchesTheKeyToo) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, Action("tab_new"));
  ASSERT_EQ(1u, commands_.calls.size());
  EXPECT_EQ("new_tab 42 ''", commands_.calls[0]);
}

TEST_F(TabsControllerTest, ReopenActionAndCtrlShiftTMakeTheIdenticalCall) {
  const ShellId shell = OpenWithTwoTabs();
  Send(shell, Action("tab_reopen"));
  const std::vector<std::string> by_action = commands_.calls;
  ASSERT_EQ(1u, by_action.size());
  EXPECT_EQ("exec 42 34028", by_action[0]);
  EXPECT_TRUE(backend_.calls.empty());

  commands_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, kWindow, 'T', kCtrl | kShift, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_EQ(by_action, commands_.calls);
}

TEST_F(TabsControllerTest, NewTabAndReopenActionsWithoutACommandHostDoNothing) {
  const ShellId shell = OpenWithTwoTabs();
  controller_.SetCommandHost(nullptr);
  Send(shell, Action("tab_new"));
  Send(shell, Action("tab_reopen"));
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(backend_.calls.empty());
}

// --- Tab switching chords ----------------------------------------------------

TabsSnapshot ThreeTabs(int32_t active) {
  TabsSnapshot snapshot;
  snapshot.items = {Tab(101, "One", "https://one/", active == 101),
                    Tab(102, "Two", "https://two/", active == 102),
                    Tab(103, "Three", "https://three/", active == 103)};
  snapshot.nav.url = "https://one/";
  return snapshot;
}

struct Chord {
  int32_t vk;
  uint32_t mods;
};
constexpr Chord kNext[] = {{0x22, kCtrl}, {0x09, kCtrl}};
constexpr Chord kPrevious[] = {{0x21, kCtrl}, {0x09, kCtrl | kShift}};

class TabSwitchTest : public TabsControllerTest {
 protected:
  // Window kWindow presented with `snapshot`; calls forgotten.
  ShellId OpenWith(const TabsSnapshot& snapshot) {
    backend_.windows[kWindow] = snapshot;
    const ShellId shell = Open();
    Present(kWindow);
    backend_.calls.clear();
    commands_.calls.clear();
    host_.posts.clear();
    return shell;
  }
  // Presses the chord on `window`; true when consumed. Runs the task.
  bool Press(ShellId shell, int64_t window, Chord chord) {
    bool handled = false;
    controller_.OnShellKey(shell, window, chord.vk, chord.mods, &handled);
    host_.RunTasks();
    return handled;
  }
};

TEST_F(TabSwitchTest, NextSelectsTheFollowingTabInStripOrder) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  for (const Chord& chord : kNext) {
    backend_.calls.clear();
    EXPECT_TRUE(Press(shell, kWindow, chord));
    EXPECT_EQ(std::vector<std::string>({"activate 42 102"}), backend_.calls);
  }
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(TabSwitchTest, PreviousSelectsThePrecedingTabInStripOrder) {
  const ShellId shell = OpenWith(ThreeTabs(103));
  for (const Chord& chord : kPrevious) {
    backend_.calls.clear();
    EXPECT_TRUE(Press(shell, kWindow, chord));
    EXPECT_EQ(std::vector<std::string>({"activate 42 102"}), backend_.calls);
  }
}

TEST_F(TabSwitchTest, NextWrapsFromTheLastTabToTheFirst) {
  const ShellId shell = OpenWith(ThreeTabs(103));
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_EQ(std::vector<std::string>({"activate 42 101"}), backend_.calls);
}

TEST_F(TabSwitchTest, PreviousWrapsFromTheFirstTabToTheLast) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  EXPECT_TRUE(Press(shell, kWindow, kPrevious[1]));
  EXPECT_EQ(std::vector<std::string>({"activate 42 103"}), backend_.calls);
}

TEST_F(TabSwitchTest, TwoTabsToggleBothWays) {
  const ShellId shell = OpenWith(TwoTabs());
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(Press(shell, kWindow, kPrevious[0]));
  EXPECT_EQ(std::vector<std::string>({"activate 42 102", "activate 42 102"}),
            backend_.calls);
}

TEST_F(TabSwitchTest, PageKeysSwitchTabsToo) {
  OpenWith(ThreeTabs(102));
  bool handled = false;
  controller_.OnPageKey(kWindow, 0x22, true, false, false, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>({"activate 42 103"}), backend_.calls);
}

TEST_F(TabSwitchTest, ASingleTabIsLeftAlone) {
  TabsSnapshot one;
  one.items = {Tab(101, "One", "https://one/", true)};
  const ShellId shell = OpenWith(one);
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(Press(shell, kWindow, kPrevious[0]));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, NoTabsOrNoActiveTabOrTwoActiveTabsDoNothing) {
  TabsSnapshot none;
  const ShellId shell = OpenWith(none);
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(backend_.calls.empty());

  TabsSnapshot no_active = ThreeTabs(0);
  Change(kWindow, no_active, WindowChangeReason::kTabs);
  backend_.calls.clear();
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(Press(shell, kWindow, kPrevious[0]));
  EXPECT_TRUE(backend_.calls.empty());

  TabsSnapshot two_active = ThreeTabs(101);
  two_active.items[1].active = true;
  Change(kWindow, two_active, WindowChangeReason::kTabs);
  backend_.calls.clear();
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, PlaceholderModeDoesNothing) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  controller_.OnPlaceholderModeChanged(kWindow, true);
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, AWindowThatIsNotPresentedDoesNothing) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  Present(kOther);  // Another instance; the first stays presented.
  backend_.calls.clear();
  bool handled = false;
  controller_.OnPageKey(kOther, 0x22, true, false, false, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_TRUE(backend_.calls.empty());
  // And no window at all (a shell key with none presented).
  EXPECT_TRUE(Press(shell, 0, kNext[0]));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, NoPresentedInstanceDoesNothing) {
  const ShellId shell = Open();
  EXPECT_TRUE(Press(shell, 0, kNext[0]));
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, TheWindowClosedBeforeTheTaskRunsDoesNothing) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  bool handled = false;
  controller_.OnShellKey(shell, kWindow, 0x22, kCtrl, &handled);
  EXPECT_TRUE(handled);
  CloseBrowser(kWindow);
  host_.RunTasks();
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(TabSwitchTest, WithoutABackendItDoesNothing) {
  FakeShellHost host;
  LinuxShellController bare(&host, &NoResources, 10, 3);
  bare.OnProfileLoaded();
  FrameworkDriver framework(&bare, &host);
  framework.ChromiumBrowser(kWindow);
  bool handled = false;
  bare.OnShellKey(host.shows[0], kWindow, 0x22, kCtrl, &handled);
  EXPECT_TRUE(handled);
  host.RunTasks();  // No crash.
}

// The activation may call back before it returns (rules 1 and 5-6): here the
// framework reports the new strip synchronously. One activation only, and the
// next press starts from the list the callback delivered.
TEST_F(TabSwitchTest, ASynchronousCallbackFromActivateDoesNotRepeatOrCrash) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  backend_.on_call = [&](const std::string& call) {
    if (call.compare(0, 8, "activate") == 0) {
      backend_.on_call = nullptr;
      Change(kWindow, ThreeTabs(102), WindowChangeReason::kTabs);
    }
  };
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_EQ(1, backend_.CountCalls("activate"));
  backend_.calls.clear();
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_EQ(std::vector<std::string>({"activate 42 103"}), backend_.calls);
}

TEST_F(TabSwitchTest, AFailingActivationChangesNothingElse) {
  const ShellId shell = OpenWith(ThreeTabs(101));
  backend_.actions_succeed = false;
  EXPECT_TRUE(Press(shell, kWindow, kNext[0]));
  EXPECT_EQ(1u, backend_.calls.size());
  EXPECT_TRUE(host_.posts.empty());
}

// --- The backend may call back (header rules 1, 5, 6) ------------------------

TEST_F(TabsControllerTest, AnActionThatChangesTheWindowSynchronouslyIsSent) {
  const ShellId shell = OpenWithTwoTabs();
  backend_.on_call = [&](const std::string& call) {
    if (call.compare(0, 5, "close") == 0) {
      TabsSnapshot after = TwoTabs();
      after.items.erase(after.items.begin());
      backend_.on_call = nullptr;
      Change(kWindow, after, WindowChangeReason::kTabs);
    }
  };
  Send(shell, Action("tab_close", R"(,"id":101)"));
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(std::string::npos, LastPost().find("\"id\":101"));
  EXPECT_NE(std::string::npos, LastPost().find("\"id\":102"));
}

TEST_F(TabsControllerTest, ASnapshotReadReEnteredByTheBackendKeepsTheNewest) {
  backend_.windows[kWindow] = TwoTabs();
  Open();
  bool reentered = false;
  backend_.on_call = [&](const std::string& call) {
    if (call.compare(0, 8, "snapshot") == 0 && !reentered) {
      reentered = true;
      TabsSnapshot newer = TwoTabs();
      newer.items[0].title = "newer";
      Change(kWindow, newer, WindowChangeReason::kNavigation);
    }
  };
  Present(kWindow);
  ASSERT_TRUE(reentered);
  // The newer snapshot was sent from inside the read; the older one the read
  // returned later did not replace it or send again.
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_NE(std::string::npos, LastPost().find("newer"));
  EXPECT_EQ(std::string::npos, LastPost().find("\"title\":\"One\""));
}

// --- The web header's page colour and the load progress -------------------

// A page colour change (kPageColor) reaches the page as one nav slice with
// the active tab's colour, and nothing else of the snapshot is read or sent
// (phi_framework_api.h kPageColor: "nothing structural"; Mac
// WebContentHeader.swift:416-423 follows the tab's pageColor).
TEST_F(TabsControllerTest, APageColorChangeSendsTheNavSliceWithTheColour) {
  OpenWithTwoTabs();
  TabsSnapshot changed = TwoTabs();
  changed.items[1].title = "would show if it were read";
  ViewOf view(kWindow, changed);
  view.SetPageColor(101, 0xFF1E3A5F);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kPageColor);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ("", SliceOf(LastPost(), "tabs"));
  EXPECT_TRUE(HasMembers(SliceOf(LastPost(), "nav"),
                         R"({"page_color":"#1e3a5f","url":"https://one/"})"))
      << LastPost();
  EXPECT_TRUE(backend_.calls.empty());
  // The same colour again sends nothing.
  host_.posts.clear();
  controller_.OnWindowChanged(view.view, WindowChangeReason::kPageColor);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabsControllerTest, ABackgroundTabsColourIsNotTheHeaders) {
  OpenWithTwoTabs();
  ViewOf view(kWindow, TwoTabs());
  view.SetPageColor(102, 0xFF1E3A5F);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kPageColor);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabsControllerTest, AWindowNotPresentedSendsNoColour) {
  OpenWithTwoTabs();
  ViewOf view(kOther, TwoTabs());
  view.SetPageColor(101, 0xFF1E3A5F);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kPageColor);
  EXPECT_TRUE(host_.posts.empty());
}

// Any other snapshot carries the colour too (CopyWindowSnapshot).
TEST_F(TabsControllerTest, ATabSwitchTakesTheNewActiveTabsColour) {
  OpenWithTwoTabs();
  TabsSnapshot switched = TwoTabs();
  switched.items[0].active = false;
  switched.items[1].active = true;
  switched.nav.url = "https://two/";
  ViewOf view(kWindow, switched);
  view.SetPageColor(102, 0xFFF0F0F0);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(
      HasMembers(SliceOf(LastPost(), "nav"), R"({"page_color":"#f0f0f0"})"))
      << LastPost();
}

std::string NavOfPost(const std::string& post) {
  return SliceOf(post, "nav");
}

// The load progress (Mac Tab.loadingProgress, Tab.swift:76, default 1;
// WebContentHeader.swift:425-435 reads the current tab's): the active tab's
// last value is nav.progress.
TEST_F(TabsControllerTest, TheActiveTabsLoadProgressIsTheNavsProgress) {
  OpenWithTwoTabs();
  controller_.OnTabLoadProgress(kWindow, 101, 0.4);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(NavOfPost(LastPost()), R"({"progress":0.4})"))
      << LastPost();
  host_.posts.clear();
  controller_.OnTabLoadProgress(kWindow, 101, 0.4);
  EXPECT_TRUE(host_.posts.empty());
  controller_.OnTabLoadProgress(kWindow, 101, 1.0);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(NavOfPost(LastPost()), R"({"progress":1})"));
}

TEST_F(TabsControllerTest, ABackgroundTabsProgressShowsWhenItBecomesActive) {
  OpenWithTwoTabs();
  controller_.OnTabLoadProgress(kWindow, 102, 0.3);
  EXPECT_TRUE(host_.posts.empty());
  TabsSnapshot switched = TwoTabs();
  switched.items[0].active = false;
  switched.items[1].active = true;
  Change(kWindow, switched, WindowChangeReason::kTabs);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(NavOfPost(LastPost()), R"({"progress":0.3})"))
      << LastPost();
}

TEST_F(TabsControllerTest, WithoutAReportTheProgressIsOne) {
  OpenWithTwoTabs();
  // A tab of a Browser that is not presented (tab ids are unique across
  // Browsers: a report of 101 in kOther would be 101 moved there).
  controller_.OnTabLoadProgress(kOther, 900, 0.5);
  EXPECT_TRUE(host_.posts.empty());
  Change(kWindow, TwoTabs(), WindowChangeReason::kTabs);
  controller_.OnShellPageReady(host_.shows[0]);
  EXPECT_TRUE(HasMembers(NavOfPost(LastPost()), R"({"progress":1})"))
      << LastPost();
}

TEST_F(TabsControllerTest, AClosedTabsProgressIsForgotten) {
  OpenWithTwoTabs();
  controller_.OnTabLoadProgress(kWindow, 102, 0.3);
  TabsSnapshot one = TwoTabs();
  one.items.pop_back();
  Change(kWindow, one, WindowChangeReason::kTabs);
  // Kept until the Browser's next snapshot (it may have moved to a
  // Browser whose snapshot comes later); that one drops it.
  Change(kWindow, one, WindowChangeReason::kTabs);
  // Tab 102 again (ids are not reused; this only shows nothing was kept).
  TabsSnapshot back = TwoTabs();
  back.items[0].active = false;
  back.items[1].active = true;
  host_.posts.clear();
  Change(kWindow, back, WindowChangeReason::kTabs);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(HasMembers(NavOfPost(LastPost()), R"({"progress":1})"))
      << LastPost();
}

TEST_F(TabsControllerTest, AClosedBrowsersProgressIsForgotten) {
  OpenWithTwoTabs();
  controller_.OnTabLoadProgress(kWindow, 101, 0.3);
  CloseBrowser(kWindow);
  EXPECT_EQ(0u, controller_.LoadProgressCountForTest());
}

// --- ClientDelegate ---------------------------------------------------------

TEST(ClientDelegateTabsTest, OnWindowChangedReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  backend.windows[kWindow] = TwoTabs();
  LinuxShellController shell(&host, &NoResources, 10, 3);
  shell.SetTabBackend(&backend);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kWindow);
  host.posts.clear();

  TabsSnapshot changed = TwoTabs();
  changed.items[1].title = "via delegate";
  ViewOf view(kWindow, changed);
  delegate.OnWindowChanged(view.view, WindowChangeReason::kNavigation);
  ASSERT_EQ(1u, host.posts.size());
  EXPECT_NE(std::string::npos, host.posts[0].json.find("via delegate"));
  host.RunTasks();  // The posted tasks own their closures.
}

TEST(ClientDelegateTabsTest, OnTabLoadProgressReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  backend.windows[kWindow] = TwoTabs();
  LinuxShellController shell(&host, &NoResources, 10, 3);
  shell.SetTabBackend(&backend);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kWindow);
  host.posts.clear();

  delegate.OnTabLoadProgress(kWindow, 101, 0.25);
  ASSERT_EQ(1u, host.posts.size());
  EXPECT_TRUE(
      HasMembers(SliceOf(host.posts[0].json, "nav"), R"({"progress":0.25})"));
  host.RunTasks();
}

TEST(ClientDelegateTabsTest, OnTabLoadProgressWithoutAShellIsHarmless) {
  ClientDelegate delegate;
  delegate.OnTabLoadProgress(kWindow, 101, 0.25);
}

TEST(ClientDelegateTabsTest, OnOmniboxResultsReachTheOpenInputPanel) {
  FakeShellHost host;
  FakeTabBackend backend;
  FakeOverlayPort port;
  backend.windows[kWindow] = TwoTabs();
  LinuxShellController shell(&host, &NoResources, 10, 3);
  shell.SetTabBackend(&backend);
  shell.SetOverlayPort(&port);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  const ShellId id = framework.ChromiumBrowser(kWindow);
  shell.OnOverlayReady(id);
  shell.OnShellPageMessage(
      id,
      R"({"v":1,"type":"address_panel","text":"","x":8,"y":96,"width":460})");
  shell.OnOverlayMessage(
      id, R"({"v":1,"type":"omnibox_query","id":1,"text":"goo"})");
  port.posts.clear();
  delegate.OnOmniboxResults(kWindow, R"({"input":"goo","matches":[]})");
  ASSERT_EQ(1u, port.posts.size());
  EXPECT_NE(std::string::npos, port.posts[0].json.find("omnibox_results"));
  host.RunTasks();  // The posted tasks own their closures.
}

TEST(ClientDelegateTabsTest, OnOmniboxResultsWithoutAShellIsHarmless) {
  ClientDelegate delegate;
  delegate.OnOmniboxResults(kWindow, "{}");
}

TEST(ClientDelegateTabsTest, OnWindowChangedWithoutAShellIsHarmless) {
  ClientDelegate delegate;
  ViewOf view(kWindow, TwoTabs());
  delegate.OnWindowChanged(view.view, WindowChangeReason::kBulk);
}

// --- The address bar's input panel ------------------------------------------

class AddressPanelTest : public TabsControllerTest {
 protected:
  AddressPanelTest() { controller_.SetOverlayPort(&port_); }
  ShellId OpenReady(const TabsSnapshot& tabs = TwoTabs()) {
    const ShellId shell = OpenWithTwoTabs(tabs);
    controller_.OnOverlayReady(shell);
    return shell;
  }
  std::string Panel(const std::string& text, int x, int y, int width) {
    return Action("address_panel", ",\"text\":\"" + text +
                                       "\",\"x\":" + std::to_string(x) +
                                       ",\"y\":" + std::to_string(y) +
                                       ",\"width\":" + std::to_string(width));
  }
  static std::string Answer(uint32_t id,
                            const std::string& button,
                            const std::string& text) {
    return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
           ",\"button\":\"" + button + "\",\"text\":\"" + text + "\"}";
  }
  bool PostedOpenInput(const std::string& member) const {
    for (const auto& post : port_.posts) {
      if (OverlayHas(post.json, R"({"kind":"input"})") &&
          OverlayHas(post.json, "{" + member + "}")) {
        return true;
      }
    }
    return false;
  }
  uint32_t PanelId(ShellId shell) {
    // The one modal item: ids are handed out from 1.
    EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
    return 1;
  }
  FakeOverlayPort port_;
};

TEST_F(AddressPanelTest, AClickOnTheBarOpensTheRowUnderItWithThePrefill) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("https://one/", 8, 96, 460));
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
  EXPECT_TRUE(PostedOpenInput("\"x\":8,\"y\":96,\"width\":460"));
  EXPECT_TRUE(PostedOpenInput("\"text\":\"https://one/\""));
}

TEST_F(AddressPanelTest, CtrlLOpensItCentredInThePageArea) {
  const ShellId shell = OpenReady();
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  Send(shell, Panel("", 0, 0, 0));
  EXPECT_TRUE(PostedOpenInput("\"x\":290,\"y\":291,\"width\":680"));
}

TEST_F(AddressPanelTest,
       SubmittingNavigatesTheActiveTabAndGivesTheKeyboardBack) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("", 8, 96, 460));
  host_.focus_log.clear();
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  EXPECT_EQ(std::vector<std::string>{"navigate " + std::to_string(kWindow) +
                                     " example.com"},
            backend_.calls);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  // A later task, after the overlay's hide, which would take it back.
  EXPECT_EQ(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
  host_.RunTasks();
  EXPECT_NE(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
}

// From a pinned or bookmark-bound tab the text opens in a new tab.
TEST_F(AddressPanelTest, ABoundActiveTabOpensTheTextInANewTab) {
  TabsSnapshot bound = TwoTabs();
  bound.items[0].tag = "pin-guid-1";
  const ShellId shell = OpenReady(bound);
  Send(shell, Panel("", 8, 96, 460));
  commands_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"new_tab " + std::to_string(kWindow) +
                                     " 'about:blank'"},
            commands_.calls);
  EXPECT_EQ(std::vector<std::string>{"navigate " + std::to_string(kWindow) +
                                     " example.com"},
            backend_.calls);
}

TEST_F(AddressPanelTest, AnOrdinaryActiveTabNavigatesInPlace) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("", 8, 96, 460));
  commands_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  ASSERT_EQ(1u, backend_.calls.size());
}

TEST_F(AddressPanelTest, APeekMarkedActiveTabIsNotBound) {
  TabsSnapshot peek = TwoTabs();
  peek.items[0].tag = "phi-peek-1";
  const ShellId shell = OpenReady(peek);
  Send(shell, Panel("", 8, 96, 460));
  commands_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(AddressPanelTest, EmptyTextFromABoundTabOpensNothing) {
  TabsSnapshot bound = TwoTabs();
  bound.items[0].tag = "pin-guid-1";
  const ShellId shell = OpenReady(bound);
  Send(shell, Panel("", 8, 96, 460));
  commands_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               Answer(PanelId(shell), "submit", "  ").c_str());
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(AddressPanelTest, PhiSchemeGoesToTheFrameworkAsChrome) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("", 8, 96, 460));
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "phi://settings").c_str());
  ASSERT_EQ(1u, backend_.calls.size());
  EXPECT_EQ("navigate " + std::to_string(kWindow) + " chrome://settings",
            backend_.calls[0]);
}

TEST_F(AddressPanelTest, EmptyTextClosesThePanelAndDoesNothing) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("x", 8, 96, 460));
  controller_.OnOverlayMessage(shell,
                               Answer(PanelId(shell), "submit", "   ").c_str());
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
}

TEST_F(AddressPanelTest, EscapeClosesWithoutNavigatingAndGivesTheKeyboardBack) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("x", 8, 96, 460));
  host_.focus_log.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
              std::to_string(PanelId(shell)) + ",\"reason\":\"escape\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  EXPECT_NE(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
}

// Linux-differs: a press that takes no keyboard
// closes the panel and the keyboard goes to the web page, as Escape. The
// client cannot see where the press put the keyboard: a press in the page
// area (the web page, or the corner island over it) is asked of the shell
// page after the hide, which then has the keyboard only if the hide gave it
// back (rule 31: the press took none).
constexpr char kClosedByPress[] =
    "{\"v\":1,\"type\":\"address_panel_closed_by_press\"}";

int CountPosts(const FakeShellHost& host, const std::string& json) {
  return static_cast<int>(std::count_if(host.posts.begin(), host.posts.end(),
                                        [&](const FakeShellHost::Post& post) {
                                          return Rewritten(post.json) ==
                                                 Rewritten(json);
                                        }));
}

TEST_F(AddressPanelTest, APressInThePageAreaAsksTheShellPageAfterTheHide) {
  const ShellId shell = OpenReady();
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  Send(shell, Panel("x", 8, 96, 460));
  host_.posts.clear();
  host_.focus_log.clear();
  backend_.calls.clear();
  port_.hides.clear();
  controller_.OnOverlayOutsidePress(shell, 990, 45);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  // Not yet: the hide (rule 31) comes first.
  EXPECT_EQ(0, CountPosts(host_, kClosedByPress));
  EXPECT_EQ(std::vector<ShellId>{shell}, port_.hides);
  host_.RunTasks();
  EXPECT_EQ(1, CountPosts(host_, kClosedByPress));
  // The press is the page's own (a real one): the client plays nothing, and
  // the keyboard moves only when the shell page asks (focus_content).
  for (const auto& post : host_.posts) {
    EXPECT_EQ(std::string::npos, post.json.find("replay_click"));
  }
  EXPECT_EQ(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(AddressPanelTest, APressOnTheSidebarIsLeftToTheShellPage) {
  const ShellId shell = OpenReady();
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  Send(shell, Panel("x", 8, 96, 460));
  host_.posts.clear();
  host_.focus_log.clear();
  // Left of the page area, then just outside its left and bottom edges.
  controller_.OnOverlayOutsidePress(shell, 120, 64);
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  Send(shell, Panel("x", 8, 96, 460));
  controller_.OnOverlayOutsidePress(shell, 259, 300);
  host_.RunTasks();
  Send(shell, Panel("x", 8, 96, 460));
  controller_.OnOverlayOutsidePress(shell, 600, 600);
  host_.RunTasks();
  // The shell page saw the press itself and decides after it.
  EXPECT_EQ(0, CountPosts(host_, kClosedByPress));
  EXPECT_EQ(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
}

TEST_F(AddressPanelTest, OnlyAnOutsidePressAsksTheShellPage) {
  const ShellId shell = OpenReady();
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  // A press in the page area while no panel is open is not remembered for
  // the next close.
  controller_.OnOverlayOutsidePress(shell, 600, 300);
  Send(shell, Panel("x", 8, 96, 460));
  host_.posts.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
              std::to_string(PanelId(shell)) + ",\"reason\":\"escape\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_EQ(0, CountPosts(host_, kClosedByPress));
}

TEST_F(AddressPanelTest, AnOutsidePressWithNoPanelOpenDoesNothing) {
  const ShellId shell = OpenReady();
  host_.posts.clear();
  controller_.OnOverlayOutsidePress(shell, 1, 2);
  controller_.OnOverlayOutsidePress(shell + 100, 1, 2);
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(AddressPanelTest, ThePageIsToldWhenThePanelOpensAndWhenItCloses) {
  const ShellId shell = OpenReady();
  host_.posts.clear();
  Send(shell, Panel("x", 8, 96, 460));
  const auto told = [this](const std::string& state) {
    int count = 0;
    for (const auto& post : host_.posts) {
      count += Rewritten(post.json) ==
               Rewritten("{\"v\":1,\"type\":\"address_panel_state\",\"open\":" +
                         state + "}");
    }
    return count;
  };
  EXPECT_EQ(1, told("true"));
  EXPECT_EQ(0, told("false"));
  controller_.OnOverlayOutsidePress(shell, 120, 64);
  EXPECT_EQ(1, told("false"));
}

TEST_F(AddressPanelTest, ANewFocusedTabClosesItButATitleChangeDoesNot) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("x", 8, 96, 460));
  TabsSnapshot retitled = TwoTabs();
  retitled.items[0].title = "One again";
  Change(kWindow, retitled, WindowChangeReason::kNavigation);
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
  TabsSnapshot switched = TwoTabs();
  switched.items[0].active = false;
  switched.items[1].active = true;
  Change(kWindow, switched, WindowChangeReason::kTabs);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
}

TEST_F(AddressPanelTest, CtrlLWithThePanelOpenClosesItAndOpensNothing) {
  const ShellId shell = OpenReady();
  Send(shell, Panel("x", 8, 96, 460));
  host_.posts.clear();
  bool handled = false;
  controller_.OnShellKey(shell, kWindow, 'L', phi_framework::kShellKeyCtrl,
                         &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  for (const auto& post : host_.posts) {
    EXPECT_EQ(std::string::npos, post.json.find("focus_address_bar"));
  }
}

TEST_F(AddressPanelTest, ARequestWithoutAPresentedInstanceOpensNothing) {
  const ShellId shell = Open();
  controller_.OnOverlayReady(shell);
  Send(shell, Panel("x", 8, 96, 460));
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
}

// --- The input panel's suggestions ------------------------------------------

class OmniboxPanelTest : public AddressPanelTest {
 protected:
  static std::string Query(uint32_t id,
                           const std::string& text,
                           bool prevent_inline = false) {
    return "{\"v\":1,\"type\":\"omnibox_query\",\"id\":" + std::to_string(id) +
           ",\"text\":\"" + text +
           "\",\"prevent_inline\":" + (prevent_inline ? "true" : "false") + "}";
  }
  static std::string Plain(uint32_t id, const std::string& type) {
    return "{\"v\":1,\"type\":\"" + type + "\",\"id\":" + std::to_string(id) +
           "}";
  }
  static std::string Pick(uint32_t id, int line, bool switch_tab) {
    return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
           ",\"button\":\"submit\",\"text\":\"goo\",\"line\":" +
           std::to_string(line) +
           ",\"switch_tab\":" + (switch_tab ? "true" : "false") + "}";
  }
  ShellId OpenPanel(const TabsSnapshot& tabs = TwoTabs()) {
    const ShellId shell = OpenReady(tabs);
    Send(shell, Panel("https://one/", 8, 96, 460));
    port_.posts.clear();
    return shell;
  }
  int ResultPosts() const {
    int count = 0;
    for (const auto& post : port_.posts) {
      if (post.json.find("omnibox_results") != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  std::string W() const { return std::to_string(kWindow); }
};

TEST_F(OmniboxPanelTest, AQueryRunsInTheBrowserOfThePresentedInstance) {
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               Query(PanelId(shell), "goo", true).c_str());
  EXPECT_EQ(std::vector<std::string>{"omnibox_start " + W() + " 'goo' 1"},
            backend_.calls);
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
}

TEST_F(OmniboxPanelTest, ResultsOfTheQueryReachThePanelOnceAndNewerOnesToo) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  const char* first = R"({"input":"goo","matches":[]})";
  controller_.OnOmniboxResults(kWindow, first);
  controller_.OnOmniboxResults(kWindow, first);  // The framework says it twice.
  EXPECT_EQ(1, ResultPosts());
  controller_.OnOmniboxResults(kWindow,
                               R"({"input":"goo","matches":[{"line":0}]})");
  EXPECT_EQ(2, ResultPosts());
}

TEST_F(OmniboxPanelTest, ResultsForAnotherWindowOrWithoutAPanelAreDropped) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  controller_.OnOmniboxResults(kWindow + 1, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(0, ResultPosts());
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":1,\"reason\":\"escape\"}");
  controller_.OnOmniboxResults(kWindow, nullptr);
  controller_.OnOmniboxResults(kWindow, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(0, ResultPosts());
}

TEST_F(OmniboxPanelTest, ASecondPanelDoesNotInheritTheLastSetsDuplicateFilter) {
  const ShellId shell = OpenPanel();
  const char* set = R"({"input":"goo","matches":[]})";
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  controller_.OnOmniboxResults(kWindow, set);
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":1,\"reason\":\"escape\"}");
  host_.RunTasks();
  Send(shell, Panel("", 8, 96, 460));
  controller_.OnOverlayMessage(shell, Query(2, "goo").c_str());
  port_.posts.clear();
  controller_.OnOmniboxResults(kWindow, set);
  EXPECT_EQ(1, ResultPosts());
}

TEST_F(OmniboxPanelTest, ClosingThePanelStopsARunningQueryOnly) {
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":1,\"reason\":\"escape\"}");
  EXPECT_TRUE(backend_.calls.empty());  // No query was started.

  Send(shell, Panel("", 8, 96, 460));
  controller_.OnOverlayMessage(shell, Query(2, "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":2,\"reason\":\"escape\"}");
  EXPECT_EQ(std::vector<std::string>{"omnibox_stop " + W()}, backend_.calls);
}

TEST_F(OmniboxPanelTest,
       TheStopMessageEndsTheQueryAndTheClosingDoesNotRepeatIt) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               Plain(PanelId(shell), "omnibox_stop").c_str());
  EXPECT_EQ(std::vector<std::string>{"omnibox_stop " + W()}, backend_.calls);
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":1,\"reason\":\"escape\"}");
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(OmniboxPanelTest, APickedRowIsOpenedInTheCurrentTabThenTheQueryStops) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  commands_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 2, false).c_str());
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"omnibox_open " + W() + " 2 current",
                                      "omnibox_stop " + W()}),
            backend_.calls);
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(OmniboxPanelTest, APickedRowOpensInANewTabFromABoundTab) {
  TabsSnapshot bound = TwoTabs();
  bound.items[0].tag = "pin-guid-1";
  const ShellId shell = OpenPanel(bound);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  commands_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 0, false).c_str());
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{"omnibox_open " + W() + " 0 new_foreground",
                                "omnibox_stop " + W()}),
      backend_.calls);
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(OmniboxPanelTest, ASwitchRowSwitchesEvenFromABoundTab) {
  TabsSnapshot bound = TwoTabs();
  bound.items[0].tag = "pin-guid-1";
  const ShellId shell = OpenPanel(bound);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 1, true).c_str());
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"omnibox_open " + W() + " 1 switch",
                                      "omnibox_stop " + W()}),
            backend_.calls);
}

TEST_F(OmniboxPanelTest, ATypedSubmitAfterAQueryNavigatesAsBeforeAndStops) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"navigate " + W() + " example.com",
                                      "omnibox_stop " + W()}),
            backend_.calls);
}

TEST_F(OmniboxPanelTest, ADeleteRequestRemovesTheRowAndKeepsThePanel) {
  const ShellId shell = OpenPanel();
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               ("{\"v\":1,\"type\":\"omnibox_delete\",\"id\":" +
                                std::to_string(PanelId(shell)) + ",\"line\":4}")
                                   .c_str());
  EXPECT_EQ(std::vector<std::string>{"omnibox_delete " + W() + " 4"},
            backend_.calls);
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
}

// --- Keyword search in the input panel -------------------------------------

class KeywordPanelTest : public OmniboxPanelTest {
 protected:
  static std::string Keyword(uint32_t id,
                             const std::string& keyword,
                             const std::string& text,
                             bool site = false) {
    return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
           ",\"button\":\"submit\",\"text\":\"" + text + "\",\"keyword\":\"" +
           keyword + "\"" + (site ? ",\"site\":true" : "") + "}";
  }
};

TEST_F(KeywordPanelTest, OpeningThePanelAsksWhetherSpaceChoosesAnEngine) {
  backend_.space_shortcut = true;
  const ShellId shell = OpenReady();
  Send(shell, Panel("", 8, 96, 460));
  EXPECT_TRUE(PostedOpenInput("\"keyword_space\":true"));
  EXPECT_EQ(1, backend_.space_asked);
}

TEST_F(KeywordPanelTest, ASpaceSettingOfFalseIsPosted) {
  backend_.space_shortcut = false;
  const ShellId shell = OpenReady();
  Send(shell, Panel("", 8, 96, 460));
  EXPECT_TRUE(PostedOpenInput("\"keyword_space\":false"));
}

TEST_F(KeywordPanelTest, AChipSubmitNavigatesTheEnginesSearchUrl) {
  backend_.keyword_urls["bing.com|phi browser"] =
      "https://www.bing.com/search?q=phi+browser";
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Keyword(PanelId(shell), "bing.com", "phi browser").c_str());
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{
          "keyword_url " + W() + " bing.com 'phi browser'",
          "navigate " + W() + " https://www.bing.com/search?q=phi+browser"}),
      backend_.calls);
}

TEST_F(KeywordPanelTest, AChipSubmitFromABoundTabOpensANewTab) {
  backend_.keyword_urls["bing.com|x"] = "https://www.bing.com/search?q=x";
  TabsSnapshot bound = TwoTabs();
  bound.items[0].tag = "pin-guid-1";
  const ShellId shell = OpenPanel(bound);
  commands_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Keyword(PanelId(shell), "bing.com", "x").c_str());
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"new_tab " + W() + " 'about:blank'"},
            commands_.calls);
}

TEST_F(KeywordPanelTest, AnEngineWithoutAUrlOpensNothing) {
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Keyword(PanelId(shell), "post.example", "x").c_str());
  host_.RunTasks();
  EXPECT_EQ(
      std::vector<std::string>{"keyword_url " + W() + " post.example 'x'"},
      backend_.calls);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
}

TEST_F(KeywordPanelTest, AnEngineRowOpensTheRootOfTheEnginesSite) {
  backend_.keyword_urls["bing.com|bing.com"] =
      "https://www.bing.com:8443/search?q=bing.com&PC=U316#frag";
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Keyword(PanelId(shell), "bing.com", "bing.com", true).c_str());
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{
                "keyword_url " + W() + " bing.com 'bing.com'",
                "navigate " + W() + " https://www.bing.com:8443/"}),
            backend_.calls);
}

TEST_F(KeywordPanelTest, AnEngineSiteThatIsNotHttpIsNotOpened) {
  backend_.keyword_urls["x|x"] = "javascript:alert(1)";
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               Keyword(PanelId(shell), "x", "x", true).c_str());
  host_.RunTasks();
  EXPECT_EQ(1, backend_.CountCalls("keyword_url"));
  EXPECT_EQ(0, backend_.CountCalls("navigate"));
}

TEST_F(KeywordPanelTest, ABlankChipQueryOpensNothing) {
  const ShellId shell = OpenPanel();
  backend_.calls.clear();
  controller_.OnOverlayMessage(
      shell, Keyword(PanelId(shell), "bing.com", "  ").c_str());
  host_.RunTasks();
  EXPECT_TRUE(backend_.calls.empty());
}

// --- "New tab behavior": Omnibox ----------------------------------------
// Mac SpaceSessionController+Actions.swift:20-35: with Omnibox, every new
// tab request (Cmd+T, the menu's New Tab, the sidebar's +) opens the omnibox
// centred instead of a tab; OmniBoxViewModel.swift:702-735: a submission of
// an omnibox opened outside the address bar opens a new tab; :37-63: an
// emptied window (placeholder mode) gets the omnibox over it.

class NewTabOmniboxTest : public OmniboxPanelTest {
 protected:
  ShellId OpenOmniboxMode() {
    controller_.SetNewTabOpensOmnibox(true);
    const ShellId shell = OpenReady();
    Send(
        shell,
        R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
    port_.posts.clear();
    commands_.calls.clear();
    backend_.calls.clear();
    return shell;
  }
  void CtrlT(ShellId shell) {
    bool handled = false;
    controller_.OnShellKey(shell, kWindow, 'T', phi_framework::kShellKeyCtrl,
                           &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
};

TEST_F(NewTabOmniboxTest, CtrlTOpensTheEmptyPanelCentredAndNoTab) {
  const ShellId shell = OpenOmniboxMode();
  CtrlT(shell);
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
  EXPECT_TRUE(PostedOpenInput("\"x\":290,\"y\":291,\"width\":680"));
  EXPECT_TRUE(PostedOpenInput("\"text\":\"\""));
}

TEST_F(NewTabOmniboxTest, ASubmittedTextOpensANewTab) {
  const ShellId shell = OpenOmniboxMode();
  CtrlT(shell);
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"new_tab " + W() + " 'about:blank'"},
            commands_.calls);
  EXPECT_EQ(std::vector<std::string>{"navigate " + W() + " example.com"},
            backend_.calls);
}

TEST_F(NewTabOmniboxTest, APickedRowOpensInANewForegroundTab) {
  const ShellId shell = OpenOmniboxMode();
  CtrlT(shell);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 0, false).c_str());
  EXPECT_EQ(backend_.calls.front(),
            "omnibox_open " + W() + " 0 new_foreground");
}

TEST_F(NewTabOmniboxTest, EscapeLeavesEverythingAsItWas) {
  const ShellId shell = OpenOmniboxMode();
  CtrlT(shell);
  controller_.OnOverlayMessage(
      shell, "{\"v\":1,\"type\":\"dismiss\",\"id\":1,\"reason\":\"escape\"}");
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(backend_.calls.empty() ||
              backend_.calls.back().rfind("omnibox_stop", 0) == 0);
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell));
}

TEST_F(NewTabOmniboxTest, TheSidebarsNewTabOpensThePanelToo) {
  const ShellId shell = OpenOmniboxMode();
  Send(shell, Action("tab_new"));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
}

TEST_F(NewTabOmniboxTest, AnEmptiedWindowOpensThePanelOverItsPlaceholder) {
  const ShellId shell = OpenOmniboxMode();
  controller_.OnPlaceholderModeChanged(kWindow, true);
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell))
      << "not inside the framework's callback";
  host_.RunTasks();
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
  EXPECT_TRUE(PostedOpenInput("\"text\":\"\""));
}

// A new window (the first after a guest's onboarding, Ctrl+N) is empty
// before its page has laid out the content area: the panel waits for it
// and opens centred (Mac: a window not yet on screen owes the open,
// SpaceSessionController+Actions.swift:50-53).
TEST_F(NewTabOmniboxTest, AnEmptyNewWindowOpensThePanelOnceItsAreaIsKnown) {
  controller_.SetNewTabOpensOmnibox(true);
  const ShellId shell = OpenReady();
  controller_.OnPlaceholderModeChanged(kWindow, true);
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell))
      << "opened before the area is known";
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  host_.RunTasks();
  EXPECT_TRUE(controller_.overlay().InputPanelOpen(shell));
  EXPECT_TRUE(PostedOpenInput("\"x\":290,\"y\":291,\"width\":680"));
  // Only once.
  port_.posts.clear();
  Send(
      shell,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":741,"height":560})");
  host_.RunTasks();
  EXPECT_FALSE(PostedOpenInput("\"kind\":\"input\""));
}

TEST_F(NewTabOmniboxTest, WithNewTabPageCtrlTStillOpensATab) {
  controller_.SetNewTabOpensOmnibox(false);
  const ShellId shell = OpenReady();
  commands_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, kWindow, 'T', phi_framework::kShellKeyCtrl,
                         &handled);
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"new_tab " + W() + " ''"},
            commands_.calls);
  controller_.OnPlaceholderModeChanged(kWindow, true);
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell));
}

// With "Open new tabs" at the top, the tab a panel for
// a new tab opens goes first too (Mac: the submission is createOrdinaryTab,
// OmniBoxViewModel.swift:726-736, a typedNavigation, BrowserState.swift:
// 5452-5466).
class NewTabAtTopOmniboxTest : public NewTabOmniboxTest {
 protected:
  // The framework appends the tab it opens, active: `id`, after `call`.
  void Opens(const std::string& call, int32_t id) {
    backend_.on_call = [this, call, id](const std::string& made) {
      if (made != call) {
        return;
      }
      TabItem tab;
      tab.id = id;
      tab.active = true;
      for (TabItem& item : backend_.windows[kWindow].items) {
        item.active = false;
      }
      backend_.windows[kWindow].items.push_back(tab);
    };
  }
  std::vector<std::string> Acts() const {
    std::vector<std::string> acts;
    for (const std::string& call : backend_.calls) {
      if (call.rfind("snapshot ", 0) != 0) {
        acts.push_back(call);
      }
    }
    return acts;
  }
};

TEST_F(NewTabAtTopOmniboxTest, ASubmittedTextOpensTheNewTabFirst) {
  const ShellId shell = OpenOmniboxMode();
  controller_.SetNewTabsAtTop(true);
  Opens("open " + W() + " about:blank", 9000);
  CtrlT(shell);
  controller_.OnOverlayMessage(
      shell, Answer(PanelId(shell), "submit", "example.com").c_str());
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ((std::vector<std::string>{"open " + W() + " about:blank",
                                      "place " + W() + " 9000 101",
                                      "navigate " + W() + " example.com"}),
            Acts());
}

TEST_F(NewTabAtTopOmniboxTest, APickedRowsNewTabGoesFirst) {
  const ShellId shell = OpenOmniboxMode();
  controller_.SetNewTabsAtTop(true);
  Opens("omnibox_open " + W() + " 0 new_foreground", 555);
  CtrlT(shell);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 0, false).c_str());
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{
                "omnibox_open " + W() + " 0 new_foreground",
                "place " + W() + " 555 101", "omnibox_stop " + W()}),
            Acts());
}

TEST_F(NewTabAtTopOmniboxTest, APickedRowThatOpenedNoTabMovesNothing) {
  const ShellId shell = OpenOmniboxMode();
  controller_.SetNewTabsAtTop(true);
  CtrlT(shell);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 0, false).c_str());
  host_.RunTasks();
  EXPECT_EQ(backend_.CountCalls("place "), 0);
}

TEST_F(NewTabAtTopOmniboxTest, APickedRowInTheCurrentTabMovesNothing) {
  const ShellId shell = OpenPanel();
  controller_.SetNewTabsAtTop(true);
  Opens("omnibox_open " + W() + " 0 current", 555);
  controller_.OnOverlayMessage(shell, Query(PanelId(shell), "goo").c_str());
  controller_.OnOverlayMessage(shell, Pick(PanelId(shell), 0, false).c_str());
  host_.RunTasks();
  EXPECT_EQ(backend_.CountCalls("place "), 0);
}

}  // namespace
}  // namespace phi_client
