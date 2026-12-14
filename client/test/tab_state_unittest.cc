// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_state.h"

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_ids.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::TabId;
using phi_framework::TabSnapshotView;
using phi_framework::WindowSnapshotView;

TabSnapshotView View(int id, const char* title, const char* url, bool active) {
  TabSnapshotView tab;
  tab.id = TabId(id);
  tab.title = title;
  tab.url = url;
  tab.active = active;
  return tab;
}

TEST(TabStateTest, CopiesEveryFieldTheRowsShow) {
  TabSnapshotView a = View(101, "Example", "https://example.com/", true);
  TabSnapshotView b = View(102, "Playing", "https://example.org/", false);
  b.loading = true;
  b.audible = true;
  TabSnapshotView c = View(103, "", "https://example.net/", false);
  c.unloaded = true;
  c.audio_muted = true;
  const std::vector<TabSnapshotView> tabs = {a, b, c};
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.nav.url = "https://example.com/";
  view.nav.title = "Example";
  view.nav.can_go_back = true;
  view.nav.loading = true;

  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(3u, copy.items.size());
  EXPECT_EQ(101, copy.items[0].id);
  EXPECT_EQ("Example", copy.items[0].title);
  EXPECT_EQ("https://example.com/", copy.items[0].url);
  EXPECT_TRUE(copy.items[0].active);
  EXPECT_FALSE(copy.items[0].loading);
  EXPECT_FALSE(copy.items[0].audible);
  EXPECT_FALSE(copy.items[0].muted);
  EXPECT_EQ(102, copy.items[1].id);
  EXPECT_FALSE(copy.items[1].active);
  EXPECT_TRUE(copy.items[1].loading);
  EXPECT_TRUE(copy.items[1].audible);
  EXPECT_FALSE(copy.items[1].muted);
  EXPECT_EQ(103, copy.items[2].id);
  EXPECT_EQ("", copy.items[2].title);
  EXPECT_TRUE(copy.items[2].unloaded);
  EXPECT_FALSE(copy.items[2].audible);
  EXPECT_TRUE(copy.items[2].muted);  // muted is audio_muted
  for (const TabItem& item : copy.items) {
    EXPECT_EQ(0u, item.favicon);
  }
  EXPECT_EQ("https://example.com/", copy.nav.url);
  EXPECT_EQ("Example", copy.nav.title);
  EXPECT_TRUE(copy.nav.can_go_back);
  EXPECT_FALSE(copy.nav.can_go_forward);
  EXPECT_TRUE(copy.nav.loading);
}

TEST(TabStateTest, CopiesTheGroupsAndEachTabsGroupId) {
  TabSnapshotView a = View(101, "A", "https://a/", true);
  TabSnapshotView b = View(102, "B", "https://b/", false);
  b.group_id = "g1";
  const std::vector<TabSnapshotView> tabs = {a, b};
  phi_framework::GroupSnapshotView g;
  g.id = "g1";
  g.title = "Work";
  g.color = phi_framework::TabGroupColor::kPurple;
  g.collapsed = true;
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.groups = &g;
  view.group_count = 1;
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  EXPECT_EQ("", copy.items[0].group_id);
  EXPECT_EQ("g1", copy.items[1].group_id);
  ASSERT_EQ(1u, copy.groups.size());
  EXPECT_EQ("g1", copy.groups[0].id);
  EXPECT_EQ("Work", copy.groups[0].title);
  EXPECT_EQ(phi_framework::TabGroupColor::kPurple, copy.groups[0].color);
  EXPECT_TRUE(copy.groups[0].collapsed);
}

// Each tab's split id and the window's splits (id, layout, the
// panes in slot order: two to four), from the snapshot (phi_framework_api.h:
// 221, :245-259, :284-285).
TEST(TabStateTest, CopiesTheSplitsAndEachTabsSplitId) {
  TabSnapshotView a = View(101, "A", "https://a/", true);
  TabSnapshotView b = View(102, "B", "https://b/", false);
  TabSnapshotView c = View(103, "C", "https://c/", false);
  TabSnapshotView d = View(104, "D", "https://d/", false);
  TabSnapshotView e = View(105, "E", "https://e/", false);
  a.split_id = "s1";
  b.split_id = "s1";
  c.split_id = "s2";
  d.split_id = "s2";
  e.split_id = "s2";
  const std::vector<TabSnapshotView> tabs = {a, b, c, d, e};
  const TabId pair[] = {TabId(101), TabId(102)};
  const TabId triple[] = {TabId(105), TabId(103), TabId(104)};
  phi_framework::SplitSnapshotView splits[2];
  splits[0].id = "s1";
  splits[0].tabs = pair;
  splits[0].tab_count = 2;
  splits[1].id = "s2";
  splits[1].layout = phi_framework::SplitLayout::kHorizontal;
  splits[1].tabs = triple;
  splits[1].tab_count = 3;
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.splits = splits;
  view.split_count = 2;
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  EXPECT_EQ("s1", copy.items[0].split_id);
  EXPECT_EQ("s2", copy.items[4].split_id);
  ASSERT_EQ(2u, copy.splits.size());
  EXPECT_EQ("s1", copy.splits[0].id);
  EXPECT_FALSE(copy.splits[0].horizontal);
  EXPECT_EQ((std::vector<int32_t>{101, 102}), copy.splits[0].tabs);
  EXPECT_EQ("s2", copy.splits[1].id);
  EXPECT_TRUE(copy.splits[1].horizontal);
  EXPECT_EQ((std::vector<int32_t>{105, 103, 104}), copy.splits[1].tabs);
}

// Each split's pane shares, beside the splits and kept out of
// TabSplit (a divider drag must not change the window's state): the view's
// fractions in slot order, or the pair of its ratio when it carries none
// (phi_framework_api.h:245-259).
TEST(TabStateTest, CopiesEachSplitsPaneShares) {
  const TabId pair[] = {TabId(101), TabId(102)};
  const double shares[] = {0.3, 0.7};
  phi_framework::SplitSnapshotView splits[2];
  splits[0].id = "s1";
  splits[0].tabs = pair;
  splits[0].tab_count = 2;
  splits[0].ratio = 0.3;
  splits[0].fractions = shares;
  splits[0].fraction_count = 2;
  splits[1].id = "s2";
  splits[1].tabs = pair;
  splits[1].tab_count = 2;
  splits[1].ratio = 0.25;
  WindowSnapshotView view;
  view.splits = splits;
  view.split_count = 2;
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(2u, copy.split_fractions.size());
  EXPECT_EQ((std::vector<double>{0.3, 0.7}), copy.split_fractions[0]);
  EXPECT_EQ((std::vector<double>{0.25, 0.75}), copy.split_fractions[1]);
}

TEST(TabStateTest, KeepsStripOrderNotIdOrder) {
  const std::vector<TabSnapshotView> tabs = {View(9, "z", "", false),
                                             View(3, "a", "", true)};
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(2u, copy.items.size());
  EXPECT_EQ(9, copy.items[0].id);
  EXPECT_EQ(3, copy.items[1].id);
}

// phi_framework_api.h, TabSnapshotView::visible_url: shown, while url stays
// what is stored and compared. A tab opened on a link has only the first
// before the server answers.
TEST(TabStateTest, TheVisibleUrlIsCopiedBesideTheUrl) {
  std::string visible = "http://slow.test/page";
  TabSnapshotView tab = View(1, "", "", false);
  tab.visible_url = visible.c_str();
  TabSnapshotView other = View(2, "B", "https://b/", true);
  other.visible_url = nullptr;
  const std::vector<TabSnapshotView> tabs = {tab, other};
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  visible.assign("overwritten");
  ASSERT_EQ(2u, copy.items.size());
  EXPECT_EQ("http://slow.test/page", copy.items[0].visible_url);
  EXPECT_EQ("", copy.items[0].url);
  EXPECT_EQ("", copy.items[1].visible_url);
}

TEST(TabStateTest, TheCopyOwnsItsStrings) {
  std::string title = "first";
  std::string url = "https://one/";
  TabSnapshotView tab = View(1, title.c_str(), url.c_str(), true);
  WindowSnapshotView view;
  view.tabs = &tab;
  view.tab_count = 1;
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  title.assign("overwritten by the framework's next call");
  url.assign("https://overwritten/");
  EXPECT_EQ("first", copy.items[0].title);
  EXPECT_EQ("https://one/", copy.items[0].url);
}

TEST(TabStateTest, EmptyWindowAndNullPointersGiveAnEmptyList) {
  WindowSnapshotView view;  // No tabs, nav strings "".
  TabsSnapshot copy = CopyWindowSnapshot(view);
  EXPECT_TRUE(copy.items.empty());
  EXPECT_EQ("", copy.nav.url);

  view.tab_count = 5;  // A count with a null array is not read.
  EXPECT_TRUE(CopyWindowSnapshot(view).items.empty());
}

TEST(TabStateTest, NullStringsReadAsEmpty) {
  TabSnapshotView tab = View(4, nullptr, nullptr, false);
  WindowSnapshotView view;
  view.tabs = &tab;
  view.tab_count = 1;
  view.nav.url = nullptr;
  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(1u, copy.items.size());
  EXPECT_EQ("", copy.items[0].title);
  EXPECT_EQ("", copy.items[0].url);
  EXPECT_EQ("", copy.nav.url);
}

// The "Not secure" cue, as the Windows client reads the site menu
// (phibrowser-win phi_shell_window.cc RefreshPageSecurity): "insecure" is the
// cue, red for an https page (a certificate error), neutral for plain http;
// "partial", "secure", "unknown", "" and an unknown window have none.
TEST(NotSecureTest, PlainHttpIsTheNeutralCue) {
  EXPECT_EQ("http",
            NotSecureFromSiteMenu(
                R"({"url":"http://192.168.1.5/","security":"insecure"})"));
}

TEST(NotSecureTest, AnHttpsPageThatIsNotSecureIsACertificateError) {
  EXPECT_EQ("cert",
            NotSecureFromSiteMenu(
                R"({"url":"https://bad.example/","security":"insecure",)"
                R"("hasCertificate":true})"));
}

TEST(NotSecureTest, OtherReadingsHaveNoCue) {
  for (const char* json :
       {R"({"url":"https://a/","security":"secure"})",
        R"({"url":"http://127.0.0.1/","security":"partial"})",
        R"({"url":"chrome://version/","security":""})",
        R"({"url":"x","security":"unknown"})", "{}", ""}) {
    EXPECT_EQ("", NotSecureFromSiteMenu(json)) << json;
  }
  EXPECT_EQ("", NotSecureFromSiteMenu(nullptr));
}

TEST(NotSecureTest, AnAddressThatQuotesTheReadingIsNotTheReading) {
  EXPECT_EQ("", NotSecureFromSiteMenu(
                    R"({"url":"http://a/?x=\"security\":\"insecure\"",)"
                    R"("security":"secure"})"));
}

// Text that is no site menu object answers no cue.
TEST(NotSecureTest, TextThatIsNoSiteMenuHasNoCue) {
  for (const char* json :
       {"not json", R"(["insecure"])", "null", R"("insecure")"}) {
    EXPECT_EQ("", NotSecureFromSiteMenu(json)) << json;
  }
}

// Text cut off after the reading is no site menu, and neither is a reading
// nested in another member: the framework writes both at the top.
TEST(NotSecureTest, OnlyAWholeMenuWithTheReadingAtTheTopAnswers) {
  EXPECT_EQ("", NotSecureFromSiteMenu(
                    R"({"url":"https://a/","security":"insecure")"));
  EXPECT_EQ("", NotSecureFromSiteMenu(
                    R"({"x":{"security":"insecure"},"url":"http://a/"})"));
}

// An insecure page without an address is not an https page.
TEST(NotSecureTest, AnInsecureReadingWithoutAnAddressIsPlainHttp) {
  EXPECT_EQ("http", NotSecureFromSiteMenu(R"({"security":"insecure"})"));
}

// The framework writes the members in the site menu's own order and with
// more members (phi_site_menu.cc SiteMenuInfo); their order is not read.
TEST(NotSecureTest, TheOrderAndTheOtherMembersDoNotMatter) {
  EXPECT_EQ("cert",
            NotSecureFromSiteMenu(
                R"({"certificateValid":false,"contentBlocking":{"domain":)"
                R"("bad.example","blocking":true},"hasCertificate":true,)"
                R"("security":"insecure","url":"https://bad.example/"})"));
  EXPECT_EQ("http",
            NotSecureFromSiteMenu(
                R"({"url":"http://a/","contentBlocking":{"domain":"a"},)"
                R"("security":"insecure"})"));
}

// The address row's Copy Link (extensions 02): what the tab row menu copies
// for the active tab, from its committed url and not the visible one. Mac
// BrowserState.copyURLString (BrowserState.swift:2139-2145) of Tab.url, with
// chrome:// as phi:// (URLProcessor.swift:79-83).
TEST(TabStateTest, NavCarriesWhatCopyLinkCopiesForTheActiveTab) {
  const std::vector<TabSnapshotView> tabs = {
      View(1, "a", "https://other/", false),
      View(2, "New Tab", "chrome://newtab/", true)};
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.nav.url = "https://pending.example/";

  EXPECT_EQ("phi://newtab/", CopyWindowSnapshot(view).nav.copy_url);
}

TEST(TabStateTest, NavHasNothingToCopyWithoutAnActiveTab) {
  const std::vector<TabSnapshotView> tabs = {
      View(1, "a", "https://other/", false)};
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.nav.url = "https://other/";

  EXPECT_EQ("", CopyWindowSnapshot(view).nav.copy_url);
}

// phi_framework_impl.cc:986-991: the Reader
// page the framework has not moved out yet is no row; while it is the
// active tab its origin is, and the navigation state is the origin row's.
TEST(TabStateTest, AReaderPageIsNoRowAndItsOriginIsTheActiveOne) {
  std::vector<TabSnapshotView> tabs = {
      View(1, "Article", "https://a.test/post", false),
      View(2, "b", "https://b.test/", false),
      View(50, "Reader", "chrome-extension://x/reader.html#tab=1", true)};
  tabs[2].surface = phi_framework::TabSurface::kReader;
  tabs[2].origin = TabId(1);
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.nav.url = "chrome-extension://x/reader.html#tab=1";
  view.nav.can_go_back = true;

  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(2u, copy.items.size());
  EXPECT_EQ(1, copy.items[0].id);
  EXPECT_TRUE(copy.items[0].active);
  EXPECT_EQ(2, copy.items[1].id);
  EXPECT_TRUE(copy.nav_of_surface);
  EXPECT_EQ("https://a.test/post", copy.nav.url);
  EXPECT_EQ("Article", copy.nav.title);
  EXPECT_EQ("https://a.test/post", copy.nav.copy_url);
  EXPECT_FALSE(copy.nav.can_go_back);
}

// An inactive Reader page is no row either, and changes nothing else.
TEST(TabStateTest, AnInactiveReaderPageIsNoRow) {
  std::vector<TabSnapshotView> tabs = {
      View(1, "Article", "https://a.test/post", true),
      View(50, "Reader", "chrome-extension://x/reader.html#tab=1", false)};
  tabs[1].surface = phi_framework::TabSurface::kReader;
  tabs[1].origin = TabId(1);
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  view.nav.url = "https://a.test/post";
  view.nav.can_go_back = true;

  const TabsSnapshot copy = CopyWindowSnapshot(view);
  ASSERT_EQ(1u, copy.items.size());
  EXPECT_FALSE(copy.nav_of_surface);
  EXPECT_TRUE(copy.nav.can_go_back);
}

// The name of a tab of an Incognito Space that is on the
// new tab page and has no title of its own (Mac Tab.swift:524-540, :721-741:
// the title Chromium reports is empty or the raw address, a title the user
// stored or a real page title wins). Chromium's NewTabUI titles this page
// "New Tab" for a profile that is not IsIncognitoProfile() (new_tab_ui.cc:
// 90-100), which an Incognito Space's off-the-record profile is not.
TabItem Item(int32_t id, const char* title, const char* url) {
  TabItem item;
  item.id = id;
  item.title = title;
  item.url = url;
  return item;
}

// The two titles are catalog keys now (Mac HistoryRoute.swift:17,
// AllDownloadsListView.swift:286).
TEST(NameRouteTabsTest, HistoryAndDownloadsTabsAreNamedAsMacDoes) {
  TabsSnapshot snapshot;
  snapshot.items = {Item(1, "chrome://history/", "chrome://history/"),
                    Item(2, "Downloads", "chrome://downloads/"),
                    Item(3, "Example", "https://example.com/")};
  snapshot.items[0].visible_url = "chrome://history/";
  snapshot.items[1].visible_url = "chrome://downloads/";
  NameHistoryTabs(&snapshot);
  NameDownloadsTabs(&snapshot);
  EXPECT_EQ("History", snapshot.items[0].title);
  EXPECT_EQ("All Downloads", snapshot.items[1].title);
  EXPECT_EQ("Example", snapshot.items[2].title);
}

TEST(NameIncognitoNewTabsTest, ANewTabPageWithNoTitleOfItsOwnIsNamedAsMacDoes) {
  TabsSnapshot snapshot;
  snapshot.items = {Item(1, "New Tab", "chrome://newtab/"),
                    Item(2, "", "chrome://newtab/"),
                    Item(3, "chrome://newtab/", "chrome://newtab"),
                    Item(4, "phi://newtab/", "phi://newtab/")};
  NameIncognitoNewTabs(&snapshot);
  for (const TabItem& item : snapshot.items) {
    EXPECT_EQ("New Incognito Tab", item.title) << item.id;
  }
}

TEST(NameIncognitoNewTabsTest, ARealTitleOrAnotherPageIsLeftAlone) {
  TabsSnapshot snapshot;
  snapshot.items = {Item(1, "My start page", "chrome://newtab/"),
                    Item(2, "New Tab", "https://example.com/"),
                    Item(3, "", "https://example.com/"),
                    Item(4, "Settings", "chrome://settings/")};
  const TabsSnapshot before = snapshot;
  NameIncognitoNewTabs(&snapshot);
  EXPECT_EQ(before.items, snapshot.items);
}

TEST(NameIncognitoNewTabsTest, TheNavTitleOfTheActiveNewTabPageFollows) {
  TabsSnapshot snapshot;
  snapshot.nav.url = "chrome://newtab/";
  snapshot.nav.title = "New Tab";
  NameIncognitoNewTabs(&snapshot);
  EXPECT_EQ("New Incognito Tab", snapshot.nav.title);

  TabsSnapshot other;
  other.nav.url = "https://example.com/";
  other.nav.title = "New Tab";
  NameIncognitoNewTabs(&other);
  EXPECT_EQ("New Tab", other.nav.title);
}

// The web header's page colour (Mac WebContentHeader.swift:567-583): the
// active tab's colour as the framework reports it (TabSnapshotView::
// has_page_color, opaque 0xFFRRGGBB), "" for none, for a tab in a split
// (:572), for the new tab page (:573-578, Tab.swift:1238-1244) and while
// the active tab is a surface (its origin's colour is not the surface's).
WindowSnapshotView WithTabs(const std::vector<TabSnapshotView>& tabs) {
  WindowSnapshotView view;
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  return view;
}

TabSnapshotView Coloured(int id, const char* url, bool active, uint32_t argb) {
  TabSnapshotView tab = View(id, "t", url, active);
  tab.has_page_color = true;
  tab.page_color_argb = argb;
  return tab;
}

TEST(PageColorTest, TheActiveTabsColourAsHex) {
  const std::vector<TabSnapshotView> tabs = {
      Coloured(1, "https://a/", false, 0xFF00FF00),
      Coloured(2, "https://b/", true, 0xFF1E3A5F)};
  EXPECT_EQ("#1e3a5f", ActivePageColor(WithTabs(tabs)));
  EXPECT_EQ("#1e3a5f", CopyWindowSnapshot(WithTabs(tabs)).nav.page_color);
}

TEST(PageColorTest, NoColourReportedIsNone) {
  const std::vector<TabSnapshotView> tabs = {
      Coloured(1, "https://a/", false, 0xFF00FF00),
      View(2, "t", "https://b/", true)};
  EXPECT_EQ("", ActivePageColor(WithTabs(tabs)));
  EXPECT_EQ("", ActivePageColor(WindowSnapshotView()));
}

TEST(PageColorTest, ATabInASplitHasNone) {
  std::vector<TabSnapshotView> tabs = {
      Coloured(1, "https://a/", true, 0xFF1E3A5F)};
  tabs[0].split_id = "s1";
  EXPECT_EQ("", ActivePageColor(WithTabs(tabs)));
}

TEST(PageColorTest, TheNewTabPageHasNone) {
  const std::vector<TabSnapshotView> tabs = {
      Coloured(1, "chrome://newtab/", true, 0xFF1E3A5F),
      Coloured(2, "phi://newtab/", false, 0xFF1E3A5F)};
  EXPECT_EQ("", ActivePageColor(WithTabs(tabs)));
  const std::vector<TabSnapshotView> phi = {
      Coloured(2, "phi://newtab/", true, 0xFF1E3A5F)};
  EXPECT_EQ("", ActivePageColor(WithTabs(phi)));
}

TEST(PageColorTest, ASurfaceAndItsOriginHaveNone) {
  std::vector<TabSnapshotView> tabs = {
      Coloured(1, "https://a/", false, 0xFF1E3A5F),
      Coloured(2, "chrome://reader/", true, 0xFFFFFFFF)};
  tabs[1].surface = phi_framework::TabSurface::kReader;
  tabs[1].origin = TabId(1);
  EXPECT_EQ("", ActivePageColor(WithTabs(tabs)));
  const TabsSnapshot copy = CopyWindowSnapshot(WithTabs(tabs));
  EXPECT_TRUE(copy.nav_of_surface);
  EXPECT_EQ("", copy.nav.page_color);
}

TEST(PageColorTest, OnlyTheRgbOfTheArgbIsWritten) {
  const std::vector<TabSnapshotView> tabs = {
      Coloured(1, "https://a/", true, 0x80F0F0F0)};
  EXPECT_EQ("#f0f0f0", ActivePageColor(WithTabs(tabs)));
}

}  // namespace
}  // namespace phi_client
