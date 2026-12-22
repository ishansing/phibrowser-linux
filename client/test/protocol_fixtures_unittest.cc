// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's side of the shell page protocol, checked against the shared
// samples in protocol/fixtures/ (the page's side is
// ui/src/bridge/protocol.test.ts). A protocol change starts in
// protocol/fixtures/ and protocol/README.md; both tests then go red until
// both sides follow.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/archive_pages.h"
#include "client/archive_pages_json.h"
#include "client/archive_restore.h"
#include "client/bookmark_tabs.h"
#include "client/downloads_page.h"
#include "client/downloads_page_json.h"
#include "client/extension_list.h"
#include "client/history_page.h"
#include "client/history_page_json.h"
#include "client/layout_mode.h"
#include "client/pinned_tabs.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/store/tab_archive_store.h"

#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_port.h"
#include "client/peek.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Found from this file's path, which the build passes absolute.
std::filesystem::path FixtureDir(const char* direction) {
  return std::filesystem::path(__FILE__).parent_path() / ".." / ".." /
         "protocol" / "fixtures" / direction;
}

std::set<std::string> FixtureNames(const char* direction) {
  std::set<std::string> names;
  std::error_code error;
  for (const auto& entry :
       std::filesystem::directory_iterator(FixtureDir(direction), error)) {
    if (entry.path().extension() == ".json") {
      names.insert(entry.path().stem().string());
    }
  }
  return names;
}

// The file's text with the whitespace outside strings removed (the fixtures
// are pretty-printed; some tests cut members out of the compact form).
std::string LoadCompact(const char* direction, const std::string& name) {
  const std::filesystem::path path = FixtureDir(direction) / (name + ".json");
  std::ifstream file(path);
  if (!file) {
    ADD_FAILURE() << "no fixture " << path;
    return "";
  }
  std::stringstream text;
  text << file.rdbuf();
  std::string compact;
  bool in_string = false;
  bool escaped = false;
  for (char c : text.str()) {
    if (in_string) {
      compact.push_back(c);
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        in_string = false;
      }
    } else if (c == '"') {
      in_string = true;
      compact.push_back(c);
    } else if (c != ' ' && c != '\n' && c != '\t' && c != '\r') {
      compact.push_back(c);
    }
  }
  return compact;
}

// Client -> page: what the client writes, from known inputs, is the fixture.
TEST(ProtocolFixturesTest, ClientToPageFixturesAreTheOnesTheClientKnows) {
  EXPECT_EQ((std::set<std::string>{"bookmark_edit",
                                   "state-bookmarks",
                                   "state-bookmarks-agent",
                                   "state-frame",
                                   "focus_address_bar",
                                   "copy_url",
                                   "open_create_form",
                                   "open_icon_picker",
                                   "open_pin_icon_picker",
                                   "state-pinned",
                                   "state-pinned-split",
                                   "state-pinned-split-wide",
                                   "state-pinned-agent",
                                   "open_theme_picker",
                                   "address_panel_state",
                                   "space_create_result",
                                   "state",
                                   "state-nav-only",
                                   "state-download-indicator",
                                   "state-footer-buttons",
                                   "state-new-tabs-at-top",
                                   "state-placeholder",
                                   "state-sidebar-only",
                                   "state-sidebar-hidden",
                                   "state-sidebar-min-width",
                                   "state-spaces",
                                   "state-tab-indicators",
                                   "state-agent-notifications",
                                   "state-tabs",
                                   "state-tabs-groups",
                                   "state-tabs-splits",
                                   "state-tabs-agent",
                                   "state-tabs-empty",
                                   "state-unknown-slice",
                                   "open_downloads",
                                   "space_profile",
                                   "extensions_popup",
                                   "open_profile_dialog",
                                   "state-extensions",
                                   "state-incognito",
                                   "state-layout-mode",
                                   "state-always-show-url-path",
                                   "site_menu_open",
                                   "overlay_open",
                                   "pointer_zone",
                                   "icon_picker_state",
                                   "pin_icon_picker_state",
                                   "address_panel_closed_by_press"}),
            FixtureNames("client-to-page"));
}

// The "state" member of a state message, read strictly; empty when the text
// is not such a message (the test then fails on the members it looks for).
base::DictValue StateOf(std::string_view message) {
  std::optional<base::DictValue> read =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  EXPECT_TRUE(read.has_value()) << message;
  if (!read.has_value() || read->FindDict("state") == nullptr) {
    return base::DictValue();
  }
  return read->FindDict("state")->Clone();
}

TEST(ProtocolFixturesTest, FullStateIsTheFixture) {
  ShellState state;
  state.framework_abi = 10;
  state.shell_abi = 3;
  state.sidebar_width = 260;
  state.placeholder_active = false;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state"),
                     MakeStateMessage(state, StateSlices::kAll)));
}

// The full state of an incognito Phi window says its mode.
TEST(ProtocolFixturesTest, IncognitoWindowStateIsTheFixture) {
  ShellState state;
  state.framework_abi = 11;
  state.shell_abi = 21;
  state.sidebar_width = 260;
  state.mode = WindowMode::kIncognito;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-incognito"),
                     MakeStateMessage(state, StateSlices::kAll)));
}

TEST(ProtocolFixturesTest, PlaceholderStateIsTheFixture) {
  ShellState state;
  state.placeholder_active = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-placeholder"),
                     MakeStateMessage(state, StateSlices::kPlaceholder)));
}

// Three window buttons in the head row, a narrowest width.
TEST(ProtocolFixturesTest, SidebarWithANarrowestWidthIsTheFixture) {
  ShellState state;
  state.sidebar_width = 193;
  state.has_frame = true;
  state.frame.leading = {"close", "minimize", "maximize"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-sidebar-min-width"),
                     MakeStateMessage(state, StateSlices::kSidebar)));
}

// A Linux choice (the slice's form, protocol/README.md): the sidebar slice
// of a hidden sidebar.
TEST(ProtocolFixturesTest, SidebarToggleHiddenStateIsTheFixture) {
  ShellState state;
  state.sidebar_width = 320;
  state.sidebar_hidden = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-sidebar-hidden"),
                     MakeStateMessage(state, StateSlices::kSidebar)));
}

// A Linux choice (the message's form, protocol/README.md): the head-row and
// header buttons' message.
TEST(ProtocolFixturesTest, SidebarToggleActionFixtureIsRead) {
  PageAction action;
  ASSERT_TRUE(ParsePageAction(LoadCompact("page-to-client", "toggle_sidebar"),
                              &action));
  EXPECT_EQ(PageActionKind::kToggleSidebar, action.kind);
}

TEST(ProtocolFixturesTest, SidebarOnlyStateIsTheFixture) {
  ShellState state;
  state.sidebar_width = 320;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-sidebar-only"),
                     MakeStateMessage(state, StateSlices::kSidebar)));
}

TabItem Tab(int32_t id,
            const char* title,
            const char* url,
            bool active,
            bool loading,
            bool unloaded,
            bool audible,
            bool muted,
            uint32_t favicon) {
  TabItem item;
  item.id = id;
  item.title = title;
  item.url = url;
  item.visible_url = url;
  item.active = active;
  item.loading = loading;
  item.unloaded = unloaded;
  item.audible = audible;
  item.muted = muted;
  item.favicon = favicon;
  return item;
}

TEST(ProtocolFixturesTest, TabsAndNavStateIsTheFixture) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {
      Tab(101, "Example Domain", "https://example.com/", true, false, false,
          false, false, 3),
      Tab(102, "Playing", "https://example.org/video", false, true, false, true,
          false, 0),
      Tab(103, "", "https://example.net/dormant", false, false, true, false,
          true, 1),
  };
  // A tab on its way to another page: the two addresses differ.
  state.tabs[1].visible_url = "https://example.org/next";
  state.nav.url = "https://example.com/";
  state.nav.copy_url = "https://example.com/";
  state.nav.title = "Example Domain";
  state.nav.can_go_back = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tabs"),
                     MakeStateMessage(state, StateSlices::kTabsAndNav)));
}

TEST(ProtocolFixturesTest, TabsWithGroupsStateIsTheFixture) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {
      Tab(201, "Solo", "https://example.com/solo", true, false, false, false,
          false, 0),
      Tab(202, "In a group", "https://example.com/a", false, false, false,
          false, false, 0),
      Tab(203, "Also in it", "https://example.com/b", false, false, false,
          false, false, 0),
  };
  state.tabs[1].group_id = "g-one";
  state.tabs[2].group_id = "g-one";
  TabGroup group;
  group.id = "g-one";
  group.color = phi_framework::TabGroupColor::kCyan;
  state.groups = {group};
  // The group whose overview is shown.
  state.overview_group = "g-one";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tabs-groups"),
                     MakeStateMessage(state, StateSlices::kTabs)));
}

// Split view: each pane names its split, the slice lists the splits.
TEST(ProtocolFixturesTest, TabsWithSplitsStateIsTheFixture) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {
      Tab(301, "Left", "https://example.com/left", true, false, false, false,
          false, 0),
      Tab(302, "Right", "https://example.com/right", false, false, false, false,
          false, 0),
      Tab(303, "Solo", "https://example.com/solo", false, false, false, false,
          false, 0),
  };
  state.tabs[0].split_id = "s-one";
  state.tabs[1].split_id = "s-one";
  TabSplit split;
  split.id = "s-one";
  split.tabs = {301, 302};
  state.splits = {split};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tabs-splits"),
                     MakeStateMessage(state, StateSlices::kTabs)));
}

TEST(ProtocolFixturesTest, EmptyTabsAndNavStateIsTheFixture) {
  ShellState state;
  state.has_tabs = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tabs-empty"),
                     MakeStateMessage(state, StateSlices::kTabsAndNav)));
}

TEST(ProtocolFixturesTest, NavOnlyStateIsTheFixture) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {Tab(1, "ignored", "https://ignored/", true, false, false, false,
                    false, 9)};
  state.nav.url = "https://example.com/a?q=1";
  state.nav.copy_url = "https://example.com/a?q=1";
  state.nav.title = "A page";
  state.nav.not_secure = "http";
  state.nav.can_go_forward = true;
  state.nav.loading = true;
  // The active page's colour and load progress.
  state.nav.page_color = "#1e3a5f";
  state.nav.progress = 0.4;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-nav-only"),
                     MakeStateMessage(state, StateSlices::kNav)));
}

TEST(ProtocolFixturesTest, SpacesStateIsTheFixture) {
  ShellState state;
  state.has_spaces = true;
  SpaceInfo work;
  work.id = "default-space";
  work.name = "Default";
  work.color = "#3A6FF8";
  work.icon = "phi:phi-icon-view-grid-add";
  work.theme = "";  // Not pinned: the page shows its default theme.
  work.profile_id = "Default";
  work.profile_name = "Person 1";
  SpaceInfo play;
  play.id = "s-2";
  play.name = "Play \"time\"";
  play.color = "#FF8800";
  play.icon = "";
  play.theme = "coral";
  play.profile_id = "Default::incognito";
  play.profile_name = "";  // Incognito or unlisted: nothing to show.
  // An Incognito Space: its item says its kind.
  SpaceInfo incognito;
  incognito.id = "space.incognito.1";
  incognito.name = "Incognito";
  incognito.color = "#5F6368";
  incognito.icon = "emoji:1F977";
  incognito.profile_id = "PhiIncognitoSpace";
  // An agent task's Space in its host window: its kind and
  // badge.
  SpaceInfo agent;
  agent.id = "agentspace-1";
  agent.name = "R1";
  agent.color = "#8E8E93";
  agent.icon = "emoji:1F916";
  agent.profile_id = "Default";
  agent.profile_name = "Person 1";
  agent.badge = "working";
  agent.agent_image = "agent-claude";
  state.spaces = {work, play, incognito, agent};
  state.current_space = "s-2";
  // The New Space form's Profile row: the client's list.
  state.profiles = {{"Default", "Person 1"}, {"Profile 1", "Work \"B\""}};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-spaces"),
                     MakeStateMessage(state, StateSlices::kSpaces)));
}

TEST(ProtocolFixturesTest, FrameStateIsTheFixture) {
  ShellState state;
  state.has_frame = true;
  state.frame.maximized = true;
  state.frame.active = true;
  state.frame.system = true;
  state.frame.leading = {"close"};
  state.frame.trailing = {"minimize", "maximize"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-frame"),
                     MakeStateMessage(state, StateSlices::kFrame)));
}

// The layout mode.
TEST(ProtocolFixturesTest, LayoutModeStateIsTheFixture) {
  ShellState state;
  state.has_layout_mode = true;
  state.layout_mode = LayoutMode::kBalanced;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-layout-mode"),
                     MakeStateMessage(state, StateSlices::kLayoutMode)));
}

// "Always Show URL Path", sent only while on.
TEST(ProtocolFixturesTest, AlwaysShowUrlPathStateIsTheFixture) {
  ShellState state;
  state.has_always_show_url_path = true;
  state.always_show_url_path = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-page", "state-always-show-url-path"),
             MakeStateMessage(state, StateSlices::kAlwaysShowUrlPath)));
  // Alone it is the whole message; in the full state it is left out while
  // off and while the client has not told it.
  state.always_show_url_path = false;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("always_show_url_path"));
  state.always_show_url_path = true;
  EXPECT_TRUE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                  .contains("always_show_url_path"));
  state.has_always_show_url_path = false;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("always_show_url_path"));
}

TEST(ProtocolFixturesTest, SiteMenuOpenMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "site_menu_open"),
                     MakeSiteMenuOpenMessage(true)));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"site_menu_open\",\"open\":false}",
                     MakeSiteMenuOpenMessage(false)));
}

TEST(ProtocolFixturesTest, NewTabsAtTopStateIsTheFixture) {
  ShellState state;
  state.has_new_tabs_at_top = true;
  state.new_tabs_at_top = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-new-tabs-at-top"),
                     MakeStateMessage(state, StateSlices::kNewTabsAtTop)));
}

// The footer's downloads indicator.
TEST(ProtocolFixturesTest, DownloadIndicatorStateIsTheFixture) {
  ShellState state;
  state.has_download_indicator = true;
  state.download_indicator = {true, 250, 2};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-download-indicator"),
                     MakeStateMessage(state, StateSlices::kDownloadIndicator)));
  EXPECT_TRUE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                  .contains("download_indicator"));
  state.has_download_indicator = false;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("download_indicator"));
}

TEST(ProtocolFixturesTest, FooterButtonsStateIsTheFixture) {
  ShellState state;
  state.has_footer_buttons = true;
  state.footer_buttons = {false, true, false, true, 3};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-footer-buttons"),
                     MakeStateMessage(state, StateSlices::kFooterButtons)));
}

TEST(ProtocolFixturesTest, TabIndicatorsStateIsTheFixture) {
  ShellState state;
  state.has_tab_indicators = true;
  state.tab_indicators = {true, false};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tab-indicators"),
                     MakeStateMessage(state, StateSlices::kTabIndicators)));
}

// The agents' notification cards, the texts as given.
TEST(ProtocolFixturesTest, AgentNotificationsStateIsTheFixture) {
  ShellState state;
  state.has_agent_notifications = true;
  state.agent_notifications.cards = {
      {"agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF",
       "Ready <b>to</b> review", "The report is done.\nOpen it?", "Review"},
      {"agent-notification:00112233-4455-4677-8899-AABBCCDDEEFF", "Trip ideas",
       "I can compare prices.", "Run"}};
  state.agent_notifications.current = 1;
  state.agent_notifications.shown = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-page", "state-agent-notifications"),
             MakeStateMessage(state, StateSlices::kAgentNotifications)));
}

TEST(ProtocolFixturesTest, FullStateCarriesSpacesOnlyWhenThereAreSome) {
  ShellState state;
  EXPECT_FALSE(
      StateOf(MakeStateMessage(state, StateSlices::kAll)).contains("spaces"));
  state.has_spaces = true;
  EXPECT_TRUE(
      StateOf(MakeStateMessage(state, StateSlices::kAll)).contains("spaces"));
}

TEST(ProtocolFixturesTest, SpaceCreateResultMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "space_create_result"),
                     MakeSpaceCreateResultMessage(false)));
  EXPECT_NE(MakeSpaceCreateResultMessage(true),
            MakeSpaceCreateResultMessage(false));
}

TEST(ProtocolFixturesTest, PickerEventsAreTheFixtures) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_icon_picker"),
                     MakeOpenIconPickerMessage()));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_theme_picker"),
                     MakeOpenThemePickerMessage()));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_create_form"),
                     MakeOpenCreateFormMessage()));
}

TEST(ProtocolFixturesTest, AddressPanelStateMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "address_panel_state"),
                     MakeAddressPanelStateMessage(true)));
  EXPECT_TRUE(
      JsonEq("{\"v\":1,\"type\":\"address_panel_state\",\"open\":false}",
             MakeAddressPanelStateMessage(false)));
}

TEST(ProtocolFixturesTest, AddressPanelClosedByPressMessageIsTheFixture) {
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-page", "address_panel_closed_by_press"),
             MakeAddressPanelClosedByPressMessage()));
}

TEST(ProtocolFixturesTest, IconPickerStateMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "icon_picker_state"),
                     MakeIconPickerStateMessage(true)));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"icon_picker_state\",\"open\":false}",
                     MakeIconPickerStateMessage(false)));
}

TEST(ProtocolFixturesTest, OpenDownloadsMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_downloads"),
                     MakeOpenDownloadsMessage()));
}

TEST(ProtocolFixturesTest, ExtensionsPopupMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "extensions_popup"),
                     MakeExtensionsPopupMessage(true)));
}

TEST(ProtocolFixturesTest, PointerZoneMessageIsTheFixture) {
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-page", "pointer_zone"),
             MakePointerZoneMessage(phi_framework::kShellPointerLeftEdge)));
  const auto zone = [](int32_t value) { return MakePointerZoneMessage(value); };
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"pointer_zone","zone":"elsewhere"})",
                     zone(phi_framework::kShellPointerElsewhere)));
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"pointer_zone","zone":"beside_cover"})",
                     zone(phi_framework::kShellPointerBesideCover)));
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"pointer_zone","zone":"past_left"})",
                     zone(phi_framework::kShellPointerPastLeft)));
  // One a newer framework may know.
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"pointer_zone","zone":"elsewhere"})", zone(99)));
}

TEST(ProtocolFixturesTest, OverlayOpenMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "overlay_open"),
                     MakeOverlayOpenMessage(true)));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"overlay_open\",\"open\":false}",
                     MakeOverlayOpenMessage(false)));
}

TEST(ProtocolFixturesTest, FocusAddressBarMessageIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "focus_address_bar"),
                     MakeFocusAddressBarMessage()));
}

TEST(ProtocolFixturesTest, CopyUrlEventIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "copy_url"),
                     MakeCopyUrlMessage("https://example.com/a?q=1")));
}

// Page -> client: what the page writes is read exactly.
TEST(ProtocolFixturesTest, PageToClientFixturesAreTheOnesTheClientKnows) {
  EXPECT_EQ((std::set<std::string>{"address_panel",
                                   "app_menu",
                                   "app_menu_right",
                                   "site_menu",
                                   "area_menu",
                                   "downloads",
                                   "content_rect",
                                   "content_cover",
                                   "focus_content",
                                   "nav_back",
                                   "nav_forward",
                                   "nav_reload",
                                   "nav_stop",
                                   "navigate",
                                   "reader_toggle",
                                   "set_sidebar_width",
                                   "island_colors",
                                   "space_create",
                                   "icon_picker",
                                   "space_overflow",
                                   "space_select",
                                   "space_card",
                                   "space_card_hide",
                                   "theme_picker",
                                   "tab_close",
                                   "tab_double_click",
                                   "tab_remove_from_split",
                                   "tab_menu",
                                   "pin_click",
                                   "pin_return",
                                   "pin_close",
                                   "pin_menu",
                                   "pin_icon_picker",
                                   "pin_move",
                                   "tab_new",
                                   "tab_reopen",
                                   "toggle_sidebar",
                                   "tab_select",
                                   "tab_set_muted",
                                   "tab_move",
                                   "bm_click",
                                   "bm_root_toggle",
                                   "bm_menu",
                                   "bm_rename",
                                   "bm_edit_end",
                                   "window_minimize",
                                   "window_maximize",
                                   "window_restore",
                                   "window_close",
                                   "more_press",
                                   "search_tabs",
                                   "search_tabs_press",
                                   "downloads_button",
                                   "downloads_button_press",
                                   "profile_menu",
                                   "feedback_button",
                                   "space_profile_menu",
                                   "space_profile_create",
                                   "extensions_menu",
                                   "extensions_press",
                                   "extension_action",
                                   "extension_context",
                                   "extensions_button",
                                   "split_style",
                                   "notification_accept",
                                   "notification_reject",
                                   "notification_previous",
                                   "notification_next",
                                   "notification_hide",
                                   "notification_show",
                                   "notification_menu"}),
            FixtureNames("page-to-client"));
}

TEST(ProtocolFixturesTest, ContentRectFixtureIsRead) {
  ContentRect rect;
  ASSERT_TRUE(
      ParseContentRect(LoadCompact("page-to-client", "content_rect"), &rect));
  EXPECT_EQ(260, rect.x);
  EXPECT_EQ(0, rect.y);
  EXPECT_EQ(1020, rect.width);
  EXPECT_EQ(800, rect.height);
}

TEST(ProtocolFixturesTest, ContentCoverFixtureIsRead) {
  ContentCover cover;
  ASSERT_TRUE(ParseContentCover(LoadCompact("page-to-client", "content_cover"),
                                &cover));
  EXPECT_EQ(240, cover.left);
  EXPECT_EQ(0, cover.duration_ms);
}

TEST(ProtocolFixturesTest, IslandColorsFixtureIsRead) {
  IslandColors colors;
  ASSERT_TRUE(ParseIslandColors(LoadCompact("page-to-client", "island_colors"),
                                &colors));
  EXPECT_EQ(0xFFB5D896u, colors.ground_argb);
  EXPECT_EQ(0xD9000000u, colors.glyph_argb);
  EXPECT_EQ(0x14000000u, colors.hover_argb);
}

TEST(ProtocolFixturesTest, SplitStyleFixtureIsRead) {
  phi_framework::SplitViewStyle style;
  ASSERT_TRUE(
      ParseSplitStyle(LoadCompact("page-to-client", "split_style"), &style));
  EXPECT_EQ(0xFFD95757u, style.focus_argb);
  EXPECT_EQ(0xFFE4A2A0u, style.background_argb);
  EXPECT_EQ(0xFFFAFAFAu, style.divider_ground_argb);
  EXPECT_EQ(0x0A000000u, style.border_argb);
  EXPECT_EQ(0, style.top_inset);
}

TEST(ProtocolFixturesTest, SetSidebarWidthFixtureIsRead) {
  int32_t width = 0;
  ASSERT_TRUE(ParseSetSidebarWidth(
      LoadCompact("page-to-client", "set_sidebar_width"), &width));
  EXPECT_EQ(320, width);
}

PageAction ReadAction(const char* name) {
  PageAction action;
  action.kind = PageActionKind::kNavStop;
  action.id = -1;
  EXPECT_TRUE(ParsePageAction(LoadCompact("page-to-client", name), &action))
      << name;
  return action;
}

TEST(ProtocolFixturesTest, AgentNotificationActionFixturesAreRead) {
  PageAction action = ReadAction("notification_accept");
  EXPECT_EQ(PageActionKind::kNotificationAccept, action.kind);
  EXPECT_EQ("agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF",
            action.guid);
  action = ReadAction("notification_reject");
  EXPECT_EQ(PageActionKind::kNotificationReject, action.kind);
  EXPECT_EQ("agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF",
            action.guid);
  EXPECT_EQ(PageActionKind::kNotificationPrevious,
            ReadAction("notification_previous").kind);
  EXPECT_EQ(PageActionKind::kNotificationNext,
            ReadAction("notification_next").kind);
  // The hide button, the bulb, the menu button.
  EXPECT_EQ(PageActionKind::kNotificationHide,
            ReadAction("notification_hide").kind);
  EXPECT_EQ(PageActionKind::kNotificationShow,
            ReadAction("notification_show").kind);
  action = ReadAction("notification_menu");
  EXPECT_EQ(PageActionKind::kNotificationMenu, action.kind);
  EXPECT_EQ(214, action.x);
  EXPECT_EQ(702, action.y);
}

TEST(ProtocolFixturesTest, TabActionFixturesAreRead) {
  PageAction action = ReadAction("tab_select");
  EXPECT_EQ(PageActionKind::kTabSelect, action.kind);
  EXPECT_EQ(101, action.id);
  action = ReadAction("tab_close");
  EXPECT_EQ(PageActionKind::kTabClose, action.kind);
  EXPECT_EQ(101, action.id);
  action = ReadAction("tab_remove_from_split");
  EXPECT_EQ(PageActionKind::kTabRemoveFromSplit, action.kind);
  EXPECT_EQ(101, action.id);
  action = ReadAction("tab_set_muted");
  EXPECT_EQ(PageActionKind::kTabSetMuted, action.kind);
  EXPECT_EQ(102, action.id);
  EXPECT_TRUE(action.muted);
  action = ReadAction("tab_move");
  EXPECT_EQ(PageActionKind::kTabMove, action.kind);
  EXPECT_EQ(101, action.id);
  EXPECT_EQ(103, action.before);
  EXPECT_EQ(PageActionKind::kTabNew, ReadAction("tab_new").kind);
  EXPECT_EQ(PageActionKind::kTabReopen, ReadAction("tab_reopen").kind);
  action = ReadAction("tab_double_click");
  EXPECT_EQ(PageActionKind::kTabDoubleClick, action.kind);
  EXPECT_EQ(101, action.id);
  EXPECT_FALSE(action.ctrl);
  EXPECT_TRUE(action.shift);
  EXPECT_FALSE(action.alt);
  EXPECT_FALSE(action.meta);
}

TEST(ProtocolFixturesTest, WindowActionFixturesAreRead) {
  EXPECT_EQ(PageActionKind::kWindowMinimize,
            ReadAction("window_minimize").kind);
  EXPECT_EQ(PageActionKind::kWindowMaximize,
            ReadAction("window_maximize").kind);
  EXPECT_EQ(PageActionKind::kWindowRestore, ReadAction("window_restore").kind);
  EXPECT_EQ(PageActionKind::kWindowClose, ReadAction("window_close").kind);
}

TEST(ProtocolFixturesTest, PinnedStateIsTheFixture) {
  ShellState state;
  state.has_pinned = true;
  PinCell open;
  open.record.guid = "4F2A-1";
  open.record.title = "Saved title";
  open.record.url = "https://example.com/";
  open.tab = 101;
  open.active = true;
  open.favicon = 3;
  open.tab_title = "Example Domain";
  open.tab_url = "https://example.com/";
  PinCell closed;
  closed.record.guid = "9C07-2";
  closed.record.title = "Saved";
  closed.record.url = "https://example.org/";
  closed.record.icon = "phi:phi-icon-mail";
  closed.stored = 2718;
  state.pinned = {open, closed};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-pinned"),
                     MakeStateMessage(state, StateSlices::kPinned)));
}

// A pinned split of three or four is one item at its first pane's place, the
// other panes in `panes` in the stored order while no live split names
// another (Mac PinnedSplitItem.swift:11-15, PinnedTabViewController.swift:
// 778-788).
TEST(ProtocolFixturesTest, StatePinnedSplitOfThreeOrFourIsOneItem) {
  ShellState state;
  state.has_pinned = true;
  const auto cell = [](const char* guid, std::vector<std::string> unit,
                       int32_t tab) {
    PinCell c;
    c.record.guid = guid;
    c.record.title = std::string("T ") + guid;
    c.record.url = std::string("https://example.com/") + guid;
    c.record.unit = std::move(unit);
    c.record.layout = "vertical";
    c.tab = tab;
    if (tab != 0) {
      c.tab_url = c.record.url;
      c.favicon = 1;
    }
    return c;
  };
  const std::vector<std::string> three = {"U3-1", "U3-2", "U3-3"};
  const std::vector<std::string> four = {"U4-1", "U4-2", "U4-3", "U4-4"};
  state.pinned = {cell("U3-1", three, 201), cell("U3-2", three, 202),
                  cell("U3-3", three, 203), cell("U4-1", four, 0),
                  cell("U4-2", four, 0),    cell("U4-3", four, 0),
                  cell("U4-4", four, 0)};
  state.pinned[1].active = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-pinned-split-wide"),
                     MakeStateMessage(state, StateSlices::kPinned)));
}

// A pinned split's two records are one item, its second
// pane in `panes` (Mac PinnedSplitItem.swift:11-15, one cell for the pair).
// The pair's cells come in the store's order, wherever they stand.
TEST(ProtocolFixturesTest, StatePinnedSplitIsOneItemWithItsSecondPane) {
  ShellState state;
  state.has_pinned = true;
  PinCell single;
  single.record.guid = "9C07-2";
  single.record.title = "Saved";
  single.record.url = "https://example.org/";
  PinCell left;
  left.record.guid = "5B1E-3";
  left.record.title = "Left";
  left.record.url = "https://example.com/left";
  left.record.unit = {"5B1E-3", "5B1E-4"};
  left.record.layout = "vertical";
  left.tab = 101;
  left.favicon = 3;
  left.tab_url = "https://example.com/left";
  PinCell right;
  right.record.guid = "5B1E-4";
  right.record.title = "Right";
  right.record.url = "https://example.com/right";
  right.record.unit = {"5B1E-3", "5B1E-4"};
  right.record.layout = "vertical";
  right.tab = 102;
  right.active = true;
  right.favicon = 4;
  right.tab_url = "https://example.com/right";
  state.pinned = {single, left, right};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-pinned-split"),
                     MakeStateMessage(state, StateSlices::kPinned)));
  // A unit that is not whole in the grid (a member naming other members): a
  // cell of its own.
  right.record.unit = {"5B1E-4", "else"};
  state.pinned = {left, right};
  const base::DictValue two =
      StateOf(MakeStateMessage(state, StateSlices::kPinned));
  const base::ListValue* items = two.FindListByDottedPath("pinned.items");
  ASSERT_NE(nullptr, items);
  ASSERT_EQ(2u, items->size());
  for (const base::Value& item : *items) {
    EXPECT_FALSE(item.GetDict().contains("panes"));
  }
  const std::string* guid = (*items)[1].GetDict().FindString("guid");
  ASSERT_NE(nullptr, guid);
  EXPECT_EQ("5B1E-4", *guid);
}

// A cell shows the
// record's title whenever it is not empty, open or not (Mac Tab.swift:231,
// :525-531, :1080); else the open page's title.
TEST(ProtocolFixturesTest, AnOpenCellShowsThePageTitleOnlyWithoutARecordTitle) {
  ShellState state;
  state.has_pinned = true;
  PinCell open;
  open.record.guid = "G";
  open.record.url = "https://example.com/";
  open.tab = 101;
  open.tab_title = "Example Domain";
  open.tab_url = "https://example.com/next";
  state.pinned = {open};
  const auto title = [&state]() -> std::string {
    const base::DictValue slice =
        StateOf(MakeStateMessage(state, StateSlices::kPinned));
    const base::ListValue* items = slice.FindListByDottedPath("pinned.items");
    if (items == nullptr || items->size() != 1) {
      return "no single cell";
    }
    const std::string* read = (*items)[0].GetDict().FindString("title");
    return read == nullptr ? "no title" : *read;
  };
  EXPECT_EQ("Example Domain", title());
  state.pinned[0].record.title = "Mail";
  EXPECT_EQ("Mail", title());
}

// The extensions of the presented instance.
TEST(ProtocolFixturesTest, ExtensionsStateIsTheFixture) {
  ShellState state;
  state.has_extensions = true;
  ExtensionItem popup;
  popup.id = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  popup.name = "Exp Popup";
  popup.pinned = true;
  popup.pinned_index = 0;
  popup.badge_text = "7";
  popup.badge_background = "#FFFF0000";
  popup.badge_text_color = "#FF202124";
  popup.icon = "/exticon/3/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/2718.png";
  ExtensionItem cmd;
  cmd.id = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  cmd.name = "Exp \"Cmd\"";
  cmd.visible = false;
  cmd.enabled = false;
  cmd.grayscale = true;
  state.extensions = {popup, cmd};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-extensions"),
                     MakeStateMessage(state, StateSlices::kExtensions)));
}

TEST(ProtocolFixturesTest, PinIconPickerStateIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "pin_icon_picker_state"),
                     MakePinIconPickerStateMessage("4F2A-1", true)));
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"pin_icon_picker_state\",\"open\":false,\"guid\":"
      "\"4F2A-1\"}",
      MakePinIconPickerStateMessage("4F2A-1", false)));
}

TEST(ProtocolFixturesTest, OpenPinIconPickerIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_pin_icon_picker"),
                     MakeOpenPinIconPickerMessage("4F2A-1")));
}

TEST(ProtocolFixturesTest, PinActionFixturesAreRead) {
  PageAction action = ReadAction("pin_click");
  EXPECT_EQ(PageActionKind::kPinClick, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  action = ReadAction("pin_return");
  EXPECT_EQ(PageActionKind::kPinReturn, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  action = ReadAction("pin_close");
  EXPECT_EQ(PageActionKind::kPinClose, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  action = ReadAction("pin_menu");
  EXPECT_EQ(PageActionKind::kPinMenu, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  EXPECT_EQ(40, action.x);
  EXPECT_EQ(120, action.y);
  action = ReadAction("pin_move");
  EXPECT_EQ(PageActionKind::kPinMove, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  EXPECT_EQ("4F2A-2", action.before_guid);
  // The answer to open_pin_icon_picker.
  action = ReadAction("pin_icon_picker");
  EXPECT_EQ(PageActionKind::kPinIconPicker, action.kind);
  EXPECT_EQ("4F2A-1", action.guid);
  EXPECT_EQ(12, action.x);
  EXPECT_EQ(70, action.y);
  EXPECT_EQ(36, action.width);
  EXPECT_EQ(36, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
  // It needs the guid and the boxes.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"pin_icon_picker\",\"x\":1,\"y\":2,\"width\":3,"
      "\"height\":4,\"view_width\":5,\"view_height\":6}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"pin_icon_picker\",\"guid\":\"A\",\"x\":1,"
      "\"y\":2,\"width\":3,\"height\":4}",
      &action));
  // The page's pin_icon is gone: nothing sends it.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"pin_icon\",\"guid\":\"A\",\"icon\":\"default\"}",
      &action));
}

// The Space strip's hover card (the page decides when, the overlay draws).
TEST(ProtocolFixturesTest, TheSpaceCardActionsAreRead) {
  PageAction action = ReadAction("space_card");
  EXPECT_EQ(PageActionKind::kSpaceCard, action.kind);
  EXPECT_EQ("Gamma", action.name);
  EXPECT_EQ("Work", action.profile);
  EXPECT_EQ(2, action.index);
  EXPECT_EQ("#3aa4d5", action.accent);
  EXPECT_FALSE(action.dark);
  EXPECT_EQ(70, action.x);
  EXPECT_EQ(50, action.y);
  EXPECT_TRUE(ParsePageAction(
      R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
      R"("accent":"#A9434F","dark":true,"x":0,"y":0})",
      &action));
  EXPECT_TRUE(action.dark);
  EXPECT_EQ("", action.profile);
  EXPECT_EQ(PageActionKind::kSpaceCardHide, ReadAction("space_card_hide").kind);
  // Every member is needed; the accent is a colour "#rrggbb" and nothing else
  // (the overlay page puts it in a style).
  for (const char* wrong : {
           R"({"v":1,"type":"space_card","profile":"","index":0,)"
           R"("accent":"#a94343","dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","index":0,)"
           R"("accent":"#a94343","dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"",)"
           R"("accent":"#a94343","dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("accent":"#a94343","x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("accent":"#a94343","dark":true,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("accent":"red;x:1","dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("accent":"#a9434","dark":true,"x":0,"y":0})",
           R"({"v":1,"type":"space_card","name":"A","profile":"","index":0,)"
           R"("accent":"#a9434g","dark":true,"x":0,"y":0})",
       }) {
    EXPECT_FALSE(ParsePageAction(wrong, &action)) << wrong;
  }
}

TEST(ProtocolFixturesTest, AnActionOfAPinNeedsItsGuid) {
  PageAction action;
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"pin_click\"}", &action));
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"pin_click\",\"guid\":\"\"}",
                               &action));
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"a\"}",
                               &action));
}

TEST(ProtocolFixturesTest, BookmarksStateIsTheFixture) {
  ShellState state;
  state.has_bookmarks = true;
  state.bookmarks.shown = true;
  state.bookmarks.title = "Work";
  state.bookmarks.expanded = true;
  BookmarkRow folder;
  folder.node.guid = "F-1";
  folder.node.title = "Reading";
  folder.node.folder = true;
  folder.expanded = true;
  BookmarkRow open;
  open.node.guid = "B-1";
  open.node.title = "Saved title";
  open.node.url = "https://example.com/saved";
  open.level = 2;
  open.tab = 101;
  open.active = true;
  open.audible = true;
  open.favicon = 3;
  open.tab_url = "https://example.com/elsewhere";  // Never sent.
  BookmarkRow closed;
  closed.node.guid = "B-2";
  closed.node.title = "Closed";
  closed.node.url = "https://example.org/";
  closed.level = 2;
  closed.stored = 2718;
  // A split bookmark: its other panes, each with its
  // icon's revision.
  BookmarkRow split;
  split.node.guid = "B-3";
  split.node.title = "Left";
  split.node.url = "https://example.com/left";
  split.node.panes = {{"https://www.example.net/right", ""},
                      {"https://example.org/third", "Third"}};
  split.node.layout = "vertical";  // Not sent: the row does not draw it.
  split.pane_stored = {5, 0};
  // A split bookmark whose split is open: the first
  // pane's tab on the row, each other pane's tab on its pane.
  BookmarkRow bound;
  bound.node.guid = "B-4";
  bound.node.title = "Open split";
  bound.node.url = "https://example.com/one";
  bound.node.panes = {{"https://example.com/two", "Two"},
                      {"https://example.com/three", ""}};
  bound.tab = 201;
  bound.favicon = 6;
  bound.pane_stored = {0, 8};
  bound.pane_tabs = {{202, 4, false, true, false},
                     {203, 0, true, false, false}};
  state.bookmarks.rows = {folder, open, closed, split, bound};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-bookmarks"),
                     MakeStateMessage(state, StateSlices::kBookmarks)));
}

TEST(ProtocolFixturesTest, AnEmptySectionIsOneShownFalseSlice) {
  ShellState state;
  state.has_bookmarks = true;
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"state\",\"state\":{\"bookmarks\":{\"shown\":false,"
      "\"title\":\"\",\"expanded\":true,\"items\":[]}}}",
      MakeStateMessage(state, StateSlices::kBookmarks)));
}

TEST(ProtocolFixturesTest, TheBookmarksSliceIsInTheFullStateOnlyWithTheFlag) {
  ShellState state;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("bookmarks"));
  state.has_bookmarks = true;
  EXPECT_TRUE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                  .contains("bookmarks"));
}

TEST(ProtocolFixturesTest, BookmarkEditIsTheFixture) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "bookmark_edit"),
                     MakeBookmarkEditMessage("F-1")));
}

TEST(ProtocolFixturesTest, BookmarkActionFixturesAreRead) {
  PageAction action = ReadAction("bm_click");
  EXPECT_EQ(PageActionKind::kBmClick, action.kind);
  EXPECT_EQ("B-1", action.guid);
  EXPECT_EQ(PageActionKind::kBmRootToggle, ReadAction("bm_root_toggle").kind);
  action = ReadAction("bm_menu");
  EXPECT_EQ(PageActionKind::kBmMenu, action.kind);
  EXPECT_EQ("B-1", action.guid);
  EXPECT_EQ(40, action.x);
  EXPECT_EQ(120, action.y);
  action = ReadAction("bm_rename");
  EXPECT_EQ(PageActionKind::kBmRename, action.kind);
  EXPECT_EQ("F-1", action.guid);
  EXPECT_EQ("Reading list", action.text);
}

TEST(ProtocolFixturesTest, AnEmptyRenameTextIsReadAndTheOtherNeedsAreKept) {
  PageAction action;
  ASSERT_TRUE(ParsePageAction(
      "{\"v\":1,\"type\":\"bm_rename\",\"guid\":\"a\",\"text\":\"\"}",
      &action));
  EXPECT_EQ("", action.text);
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"bm_rename\",\"guid\":\"a\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"bm_rename\",\"text\":\"x\"}", &action));
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"bm_click\"}", &action));
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"bm_click\",\"guid\":\"\"}",
                               &action));
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"bm_menu\",\"guid\":\"a\"}",
                               &action));
}

TEST(ProtocolFixturesTest, MenuAndPickerFixturesAreRead) {
  PageAction action = ReadAction("tab_menu");
  EXPECT_EQ(PageActionKind::kTabMenu, action.kind);
  EXPECT_EQ(101, action.id);
  EXPECT_EQ(120, action.x);
  EXPECT_EQ(340, action.y);
  action = ReadAction("area_menu");
  EXPECT_EQ(PageActionKind::kAreaMenu, action.kind);
  EXPECT_EQ(80, action.x);
  EXPECT_EQ(500, action.y);
  action = ReadAction("space_overflow");
  EXPECT_EQ(PageActionKind::kSpaceOverflow, action.kind);
  EXPECT_EQ(230, action.x);
  EXPECT_EQ(60, action.y);
  action = ReadAction("app_menu");
  EXPECT_EQ(PageActionKind::kAppMenu, action.kind);
  EXPECT_EQ(250, action.x);
  EXPECT_EQ(32, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_FALSE(action.right);
  // The "..." button at the Balanced web header's right end.
  action = ReadAction("app_menu_right");
  EXPECT_EQ(PageActionKind::kAppMenu, action.kind);
  EXPECT_TRUE(action.right);
  EXPECT_EQ(708, action.x);
  EXPECT_EQ(24, action.width);
  // The Balanced bar's site menu button.
  action = ReadAction("site_menu");
  EXPECT_EQ(PageActionKind::kSiteMenu, action.kind);
  EXPECT_EQ(618, action.x);
  EXPECT_EQ(6, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  action = ReadAction("downloads");
  EXPECT_EQ(PageActionKind::kDownloads, action.kind);
  EXPECT_TRUE(action.footer);
  EXPECT_EQ(16, action.x);
  EXPECT_EQ(660, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
  action = ReadAction("more_press");
  EXPECT_EQ(PageActionKind::kMorePress, action.kind);
  EXPECT_TRUE(action.left);
  // The head row's Search Tabs button.
  action = ReadAction("search_tabs");
  EXPECT_EQ(PageActionKind::kSearchTabs, action.kind);
  // With the button's box, to hang the panel under it.
  EXPECT_EQ(200, action.x);
  EXPECT_EQ(8, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  action = ReadAction("search_tabs_press");
  EXPECT_EQ(PageActionKind::kSearchTabsPress, action.kind);
  EXPECT_TRUE(action.left);
  EXPECT_EQ(200, action.x);
  EXPECT_EQ(8, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  // The sidebar footer's downloads button.
  action = ReadAction("downloads_button");
  EXPECT_EQ(PageActionKind::kDownloadsButton, action.kind);
  EXPECT_EQ(16, action.x);
  EXPECT_EQ(660, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
  action = ReadAction("downloads_button_press");
  EXPECT_EQ(PageActionKind::kDownloadsButtonPress, action.kind);
  EXPECT_TRUE(action.left);
  // The sidebar footer's profile button.
  action = ReadAction("feedback_button");
  EXPECT_EQ(PageActionKind::kFeedbackButton, action.kind);
  action = ReadAction("profile_menu");
  EXPECT_EQ(PageActionKind::kProfileMenu, action.kind);
  EXPECT_EQ(8, action.x);
  EXPECT_EQ(660, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  action = ReadAction("icon_picker");
  EXPECT_EQ(PageActionKind::kIconPicker, action.kind);
  EXPECT_EQ("s-2", action.space_id);
  EXPECT_EQ(159, action.x);
  EXPECT_EQ(40, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
  action = ReadAction("theme_picker");
  EXPECT_EQ(PageActionKind::kThemePicker, action.kind);
  EXPECT_EQ("s-2", action.space_id);
  EXPECT_EQ(159, action.x);
  EXPECT_EQ(40, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
}

TEST(ProtocolFixturesTest, MenuAndPickerActionsNeedTheirMembers) {
  PageAction action;
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"tab_menu\",\"x\":1,\"y\":2}",
                      &action));  // No id.
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"tab_menu\",\"id\":3,\"x\":1}",
                      &action));  // No y.
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"area_menu\",\"x\":-1,\"y\":2}",
                      &action));  // Negative.
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"space_overflow\",\"x\":1.5,\"y\":2}",
                      &action));  // Fraction.
  // The popup needs the button's whole box and the client area's size.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"downloads\",\"x\":12,\"y\":52}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"downloads\",\"x\":12,\"y\":26,\"width\":24,"
      "\"height\":24,\"view_width\":1000}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"downloads_button\",\"x\":16,\"y\":660,"
      "\"width\":24,\"height\":24,\"view_width\":1000}",
      &action));
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"profile_menu\",\"x\":8,\"y\":660,"
                      "\"width\":24}",
                      &action));  // No height.
  // The Search Tabs button's click and press need its whole box.
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"search_tabs\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"search_tabs\",\"x\":200,\"y\":8,\"width\":24}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"search_tabs_press\",\"left\":true,\"x\":200,"
      "\"y\":8,\"width\":24}",
      &action));
  // Without "footer" the box is the "..." button's.
  ASSERT_TRUE(ParsePageAction(
      "{\"v\":1,\"type\":\"downloads\",\"x\":12,\"y\":26,\"width\":24,"
      "\"height\":24,\"view_width\":1000,\"view_height\":700}",
      &action));
  EXPECT_FALSE(action.footer);
  // The picker's anchor needs its Space and the whole box and area too.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"icon_picker\",\"x\":159,\"y\":40,\"width\":24,"
      "\"height\":24,\"view_width\":1000,\"view_height\":700}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"icon_picker\",\"space_id\":\"\",\"x\":159,"
      "\"y\":40,\"width\":24,\"height\":24,\"view_width\":1000,"
      "\"view_height\":700}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"icon_picker\",\"space_id\":\"s-2\",\"x\":159,"
      "\"y\":40,\"width\":24,\"view_width\":1000,\"view_height\":700}",
      &action));
  // Gone: the page no longer chooses the icon itself.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"space_icon\",\"icon\":\"phi:phi-icon-mail\"}",
      &action));
  // The theme strip's anchor needs the same members.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"theme_picker\",\"x\":159,\"y\":40,\"width\":24,"
      "\"height\":24,\"view_width\":1000,\"view_height\":700}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"theme_picker\",\"space_id\":\"s-2\",\"x\":159,"
      "\"y\":40,\"width\":24,\"height\":24,\"view_width\":1000}",
      &action));
  // Gone: the page no longer chooses the theme itself.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"space_theme\",\"theme\":\"coral\"}", &action));
}

TEST(ProtocolFixturesTest, SpaceSelectFixtureIsRead) {
  const PageAction action = ReadAction("space_select");
  EXPECT_EQ(PageActionKind::kSpaceSelect, action.kind);
  EXPECT_EQ("s-2", action.space_id);
}

TEST(ProtocolFixturesTest, SpaceCreateFixtureIsRead) {
  const PageAction action = ReadAction("space_create");
  EXPECT_EQ(PageActionKind::kSpaceCreate, action.kind);
  EXPECT_EQ("Work \"A\"", action.name);
  EXPECT_EQ("phi:phi-icon-mail", action.icon);
  EXPECT_EQ("mint", action.theme);
  EXPECT_EQ("#8AE25A", action.color);
  EXPECT_EQ("Profile 1", action.profile);
}

TEST(ProtocolFixturesTest, SpaceProfileMenuFixtureIsRead) {
  const PageAction action = ReadAction("space_profile_menu");
  EXPECT_EQ(PageActionKind::kSpaceProfileMenu, action.kind);
  EXPECT_EQ(180, action.x);
  EXPECT_EQ(96, action.y);
}

TEST(ProtocolFixturesTest, SpaceProfileCreateFixtureIsRead) {
  const PageAction action = ReadAction("space_profile_create");
  EXPECT_EQ(PageActionKind::kSpaceProfileCreate, action.kind);
  EXPECT_EQ("Work", action.text);
}

TEST(ProtocolFixturesTest, TheFormsProfileEventsAreTheFixtures) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "space_profile"),
                     MakeSpaceProfileMessage("Profile 1")));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "open_profile_dialog"),
                     MakeOpenProfileDialogMessage()));
}

TEST(ProtocolFixturesTest, SpaceCreateNeedsFiveStringsButAllowsAnEmptyName) {
  PageAction action;
  const std::string head = "{\"v\":1,\"type\":\"space_create\",";
  EXPECT_TRUE(ParsePageAction(head +
                                  "\"name\":\"\",\"icon\":\"\",\"theme\":\"\","
                                  "\"color\":\"\",\"profile\":\"Default\"}",
                              &action));
  // The profile is needed too.
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":\"\",\"icon\":\"\",\"theme\":\"\",\"color\":\"\"}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":\"\",\"icon\":\"\",\"theme\":\"\",\"color\":\"\","
             "\"profile\":1}",
      &action));
  EXPECT_EQ("", action.name);
  // Each member missing, or not a string, drops the message.
  EXPECT_FALSE(ParsePageAction(
      head + "\"icon\":\"\",\"theme\":\"\",\"color\":\"\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":\"\",\"theme\":\"\",\"color\":\"\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":\"\",\"icon\":\"\",\"color\":\"\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":\"\",\"icon\":\"\",\"theme\":\"\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      head + "\"name\":3,\"icon\":\"\",\"theme\":\"\",\"color\":\"\"}",
      &action));
}

TEST(ProtocolFixturesTest, AddressPanelFixtureIsRead) {
  const PageAction action = ReadAction("address_panel");
  EXPECT_EQ(PageActionKind::kAddressPanel, action.kind);
  EXPECT_EQ("phi://settings", action.text);
  EXPECT_EQ(8, action.x);
  EXPECT_EQ(96, action.y);
  EXPECT_EQ(460, action.width);
  PageAction other;
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"address_panel\",\"text\":\"a\",\"x\":1,\"y\":2}",
      &other));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"address_panel\",\"x\":1,\"y\":2,\"width\":3}",
      &other));
}

TEST(ProtocolFixturesTest, SpaceSelectNeedsAStringSpaceId) {
  PageAction action;
  EXPECT_FALSE(ParsePageAction("{\"v\":1,\"type\":\"space_select\"}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"space_select\",\"space_id\":3}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"\"}", &action));
}

TEST(ProtocolFixturesTest, NavigationActionFixturesAreRead) {
  EXPECT_EQ(PageActionKind::kNavBack, ReadAction("nav_back").kind);
  EXPECT_EQ(PageActionKind::kNavForward, ReadAction("nav_forward").kind);
  EXPECT_EQ(PageActionKind::kNavReload, ReadAction("nav_reload").kind);
  EXPECT_EQ(PageActionKind::kNavStop, ReadAction("nav_stop").kind);
  EXPECT_EQ(PageActionKind::kFocusContent, ReadAction("focus_content").kind);
  EXPECT_EQ(PageActionKind::kReaderToggle, ReadAction("reader_toggle").kind);
  const PageAction navigate = ReadAction("navigate");
  EXPECT_EQ(PageActionKind::kNavigate, navigate.kind);
  EXPECT_EQ("hello world", navigate.text);
}

// The overlay channel (protocol/README.md, "Overlay"): its own two fixture
// directories.

TEST(OverlayFixturesTest, ClientToOverlayFixturesAreTheOnesTheClientKnows) {
  EXPECT_EQ((std::set<std::string>{"close",
                                   "layout",
                                   "open-dialog",
                                   "open-dialog-field",
                                   "open-dialog-checkbox",
                                   "open-input",
                                   "omnibox-results",
                                   "open-menu",
                                   "open-menu-detail",
                                   "open-menu-pages",
                                   "open-menu-over",
                                   "open-notice",
                                   "open-notice-action",
                                   "open-downloads",
                                   "open-downloads-above",
                                   "downloads-rows",
                                   "open-toasts",
                                   "shell",
                                   "shell-incognito",
                                   "shell-incognito-space",
                                   "open-extensions",
                                   "open-extensions-site",
                                   "extensions-site",
                                   "extensions-list",
                                   "open-icon-picker",
                                   "open-icon-picker-reset",
                                   "open-theme-picker",
                                   "open-space-chooser",
                                   "open-tab-search",
                                   "open-tab-search-anchored",
                                   "tab-search-closed",
                                   "open-feedback",
                                   "open-editor",
                                   "open-editor-folders",
                                   "open-editor-new-folder",
                                   "feedback-state",
                                   "feedback-attachments",
                                   "open-fog",
                                   "open-agent-pill",
                                   "open-handoff-card",
                                   "open-space-card",
                                   "open-group-overview",
                                   "agent-cursor",
                                   "agent-effect-click",
                                   "agent-effect-type",
                                   "agent-effect-scroll"}),
            FixtureNames("client-to-overlay"));
  EXPECT_EQ((std::set<std::string>{
                "button",
                "button-keyword",
                "button-match",
                "button-site",
                "button-text",
                "choose",
                "dismiss-escape",
                "dismiss-outside",
                "dismiss-page",
                "input-size",
                "notice-closed",
                "notice-closed-action",
                "omnibox-delete",
                "omnibox-query",
                "omnibox-stop",
                "download-action",
                "toast-closed",
                "extension-pin",
                "site-settings",
                "site-certificate",
                "site-content-blocking",
                "extension-action",
                "extension-context",
                "choose-icon",
                "button-reset",
                "choose-theme",
                "button-checked",
                "pill-box",
                "button-pill",
                "button-handoff-card",
                "overview-card",
                "overview-title",
                "overview-color",
                "button-new-tab",
                "feedback-send",
                "tab-search-close",
                "feedback-remove",
                "feedback-paste",
                "button-editor-save",
                "button-editor-save-folder",
                "button-editor-save-new-folder",
                "space-card-gone",
            }),
            FixtureNames("overlay-to-client"));
}

// The group overview over the content area.
TEST(OverlayFixturesTest, TheGroupOverviewIsTheFixture) {
  GroupOverviewSpec overview;
  overview.group = "g1";
  overview.name = "Work";
  overview.title = "Work";
  overview.color = "blue";
  overview.cards = {{1, "First page", "http://127.0.0.1/a", 7, 9, ""},
                    {2, "", "http://127.0.0.1/b", 0, 0, ""},
                    {3, "Left pane", "http://127.0.0.1/c", 0, 4, "s1"},
                    {4, "Right pane", "http://127.0.0.1/d", 8, 0, "s1"}};
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-overlay", "open-group-overview"),
             MakeOverlayOpenGroupOverview(41, overview, {260, 40, 740, 560})));
}

// The fog over the content area, with the Space's theme.
TEST(OverlayFixturesTest, TheFogIsTheFixture) {
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-overlay", "open-fog"),
      MakeOverlayOpenFog(31, FogSpec{"mint", true}, {260, 0, 1020, 800})));
}

// The pill over the content area, held by the user.
TEST(OverlayFixturesTest, ThePillIsTheFixture) {
  AgentPillSpec pill;
  pill.name = "Claude Code";
  pill.mark = "agent-claude";
  pill.caption = "Agent paused";
  pill.user = true;
  pill.minimised = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-agent-pill"),
                     MakeOverlayOpenAgentPill(32, pill, {260, 0, 1020, 800})));
}

// The handoff card over the content area.
TEST(OverlayFixturesTest, TheHandoffCardIsTheFixture) {
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-overlay", "open-handoff-card"),
             MakeOverlayOpenHandoffCard(
                 33, HandoffCardSpec{"Sign in to the shop, then press Switch."},
                 {260, 0, 1020, 800})));
}

// The agent's cursor and its three input effects.
TEST(OverlayFixturesTest, TheAgentsCursorAndEffectsAreTheFixtures) {
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "agent-cursor"),
                     MakeOverlayAgentCursor(120.5, 40)));
  AgentEffectSpec click;
  click.kind = "click";
  click.x = 120.5;
  click.y = 40;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "agent-effect-click"),
                     MakeOverlayAgentEffect(click)));
  AgentEffectSpec type;
  type.kind = "type";
  type.x = 300;
  type.y = 200;
  type.w = 240;
  type.h = 28;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "agent-effect-type"),
                     MakeOverlayAgentEffect(type)));
  AgentEffectSpec scroll;
  scroll.kind = "scroll";
  scroll.x = 300;
  scroll.y = 200;
  scroll.dy = -120;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "agent-effect-scroll"),
                     MakeOverlayAgentEffect(scroll)));
}

TEST(OverlayFixturesTest, AMenuIsTheFixture) {
  MenuSpec menu;
  menu.x = 120;
  menu.y = 80;
  MenuItem close;
  close.id = "close";
  close.label = "Close";
  close.icon = "close";
  close.shortcut = "Ctrl+W";
  MenuItem pin;
  pin.id = "pin";
  pin.label = "Pin";
  pin.checked = true;
  MenuItem copy;
  copy.id = "copy_link";
  copy.label = "Copy Link";
  copy.copy = "https://example.com/a?b=1";
  MenuItem others;
  others.id = "others";
  others.label = "Close Other Tabs";
  others.enabled = false;
  MenuItem separator;
  separator.separator = true;
  MenuItem move;
  move.id = "move";
  move.label = "Move to Space";
  MenuItem work;
  work.id = "move:work";
  work.label = "Work \"A\"";
  MenuItem home;
  home.id = "move:home";
  home.label = "Home";
  move.submenu = {work, home};
  menu.items = {close, pin, copy, others, separator, move};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-menu"),
                     MakeOverlayOpenMenu(7, menu)));
}

TEST(OverlayFixturesTest, AMenuRowCanCarryGreyTextAtItsRightEnd) {
  MenuSpec menu;
  menu.x = 30;
  menu.y = 40;
  MenuItem first;
  first.id = "space:default-space";
  first.label = "Default";
  first.detail = "Person 1";
  first.shortcut = "Ctrl+1";
  first.checked = true;
  MenuItem second;
  second.id = "space:s-2";
  second.label = "Play";
  second.shortcut = "Ctrl+2";
  menu.items = {first, second};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-menu-detail"),
                     MakeOverlayOpenMenu(9, menu)));
}

TEST(OverlayFixturesTest, AMenuRowCanNameAPageAndCarryATooltip) {
  MenuSpec menu;
  menu.x = 10;
  menu.y = 20;
  MenuItem head;
  head.id = "head";
  head.label = "Recently Closed";
  head.enabled = false;
  MenuItem row;
  row.id = "closed:56";
  row.label = "Alpha";
  row.page_url = "https://a.example/p?q=1";
  row.tooltip = "Alpha\nhttps://a.example/p?q=1";
  // Written only when set: the head row has none.
  row.critical = true;
  menu.items = {head, row};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-menu-pages"),
                     MakeOverlayOpenMenu(8, menu)));
}

// The Settings menu over the extensions popup names it.
TEST(OverlayFixturesTest, AMenuOverThePopupNamesIt) {
  MenuSpec menu;
  menu.x = 333;
  menu.y = 364;
  MenuItem cookie;
  cookie.id = "cookie";
  cookie.label = "Clear Cookie";
  MenuItem separator;
  separator.separator = true;
  MenuItem more;
  more.id = "more";
  more.label = "More Settings";
  menu.items = {cookie, separator, more};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-menu-over"),
                     MakeOverlayOpenMenu(9, menu, 8)));
}

TEST(OverlayFixturesTest, SubmenusNestToAnyDepth) {
  MenuItem inner;
  inner.id = "inner";
  inner.label = "Inner";
  MenuItem sub;
  sub.id = "sub";
  sub.label = "Sub";
  sub.submenu = {inner};
  MenuItem top;
  top.id = "top";
  top.label = "Top";
  top.submenu = {sub};
  MenuSpec menu;
  menu.items = {top};
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"open\",\"id\":1,\"kind\":\"menu\",\"x\":0,\"y\":0,"
      "\"items\":[{\"id\":\"top\",\"label\":\"Top\",\"items\":[{\"id\":\"sub\","
      "\"label\":\"Sub\",\"items\":[{\"id\":\"inner\",\"label\":"
      "\"Inner\"}]}]}]}",
      MakeOverlayOpenMenu(1, menu)));
}

TEST(OverlayFixturesTest, ADialogIsTheFixture) {
  DialogSpec dialog;
  dialog.title = "Delete Space?";
  dialog.body = "This cannot be undone.";
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton del;
  del.id = "delete";
  del.label = "Delete";
  del.is_default = true;
  del.destructive = true;
  dialog.buttons = {cancel, del};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-dialog"),
                     MakeOverlayOpenDialog(8, dialog)));
}

TEST(OverlayFixturesTest, ADialogWithAFieldIsTheFixture) {
  DialogSpec dialog;
  dialog.title = "Rename Space";
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  ok.is_default = true;
  dialog.buttons = {cancel, ok};
  DialogField field;
  field.value = "Work";
  dialog.field = field;
  dialog.theme = "coral";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-dialog-field"),
                     MakeOverlayOpenDialog(9, dialog)));
}

// The close-Incognito-Space confirmation's "Do not ask
// again" (Mac SpaceManager.swift:8797-8803, showsSuppressionButton).
TEST(OverlayFixturesTest, ADialogWithACheckboxIsTheFixture) {
  DialogSpec dialog;
  dialog.title = "This will also close this Incognito Space, are you sure?";
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton close;
  close.id = "close";
  close.label = "Close";
  close.is_default = true;
  dialog.buttons = {cancel, close};
  dialog.theme = "";
  dialog.checkbox = DialogCheckbox{"Do not ask again"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-dialog-checkbox"),
                     MakeOverlayOpenDialog(11, dialog)));
}

TEST(OverlayFixturesTest, AnInputPanelIsTheFixture) {
  InputPanelSpec panel;
  panel.text = "phi://settings";
  panel.placeholder = "Search or Enter URL";
  panel.x = 270;
  panel.y = 80;
  panel.width = 460;
  panel.keyword_space = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-input"),
                     MakeOverlayOpenInput(12, panel)));
}

TEST(OverlayFixturesTest, AFieldPlaceholderIsSentOnlyWhenThereIsOne) {
  DialogSpec dialog;
  dialog.title = "T";
  DialogField field;
  field.value = "";
  dialog.field = field;
  EXPECT_EQ(std::string::npos,
            MakeOverlayOpenDialog(1, dialog).find("placeholder"));
  dialog.field->placeholder = "Folder \"Name\"";
  EXPECT_TRUE(OverlayHas(MakeOverlayOpenDialog(1, dialog),
                         R"({"placeholder":"Folder \"Name\""})"));
}

TEST(OverlayFixturesTest, ADialogThemeIsSentEvenWhenEmptyAndOtherwiseLeftOut) {
  DialogSpec dialog;
  dialog.title = "T";
  EXPECT_EQ(OverlayMember(MakeOverlayOpenDialog(1, dialog), "theme"), "");
  dialog.theme = "";
  EXPECT_EQ(OverlayMember(MakeOverlayOpenDialog(1, dialog), "theme"), "\"\"");
}

TEST(OverlayFixturesTest, ANoticeCloseAndLayoutAreTheFixtures) {
  NoticeSpec notice;
  notice.text = "Saved";
  notice.timeout_ms = 4000;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-notice"),
                     MakeOverlayOpenNotice(10, notice, 700, 12)));
  const NoticeSpec archived{"2 tabs auto archived.", 3000, "View Archive"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-notice-action"),
                     MakeOverlayOpenNotice(10, archived, 700, 12)));
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-overlay", "close"), MakeOverlayClose(7)));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "layout"),
                     MakeOverlayLayout(700, 12)));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "shell"),
                     MakeOverlayShell(3, WindowMode::kNormal)));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "shell-incognito"),
                     MakeOverlayShell(3, WindowMode::kIncognito)));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "shell-incognito-space"),
                     MakeOverlayShell(3, WindowMode::kNormal, true)));
}

TEST(OverlayFixturesTest, TextWithControlAndBrokenBytesStaysValidJson) {
  NoticeSpec notice;
  notice.text = std::string("a\n\"b\\\xff\x01");
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"open\",\"id\":2,\"kind\":\"notice\",\"text\":"
      "\"a\\n\\\"b\\\\\xEF\xBF\xBD\\u0001\",\"timeout_ms\":0,\"x\":1,\"y\":2}",
      MakeOverlayOpenNotice(2, notice, 1, 2)));
}

OverlayPageMessage ReadOverlay(const std::string& name) {
  OverlayPageMessage message;
  EXPECT_TRUE(
      ParseOverlayPageMessage(LoadCompact("overlay-to-client", name), &message))
      << name;
  return message;
}

// The Space hover card: drawn by the overlay page (Mac's own panel,
// SpacesStripView.swift:3104-3116), the page's word that it drew without it.
TEST(OverlayFixturesTest, TheSpaceCardIsTheFixture) {
  SpaceCardSpec card;
  card.name = "Gamma";
  card.profile = "Work";
  card.index = 2;
  card.accent = "#3aa4d5";
  card.x = 70;
  card.y = 50;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-space-card"),
                     MakeOverlayOpenSpaceCard(41, card)));
  const OverlayPageMessage gone = ReadOverlay("space-card-gone");
  EXPECT_EQ(OverlayPageMessage::Type::kSpaceCardGone, gone.type);
  EXPECT_EQ(41, gone.id);
  OverlayPageMessage message;
  EXPECT_FALSE(
      ParseOverlayPageMessage(R"({"v":1,"type":"space_card_gone"})", &message));
}

TEST(OverlayFixturesTest, TheCardsButtonIsRead) {
  const OverlayPageMessage button = ReadOverlay("button-handoff-card");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, button.type);
  EXPECT_EQ(33, button.id);
  EXPECT_EQ("switch", button.name);
}

TEST(OverlayFixturesTest, TheOverlayPageFixturesAreRead) {
  OverlayPageMessage choose = ReadOverlay("choose");
  EXPECT_EQ(OverlayPageMessage::Type::kChoose, choose.type);
  EXPECT_EQ(7, choose.id);
  EXPECT_EQ("move:work", choose.name);
  EXPECT_FALSE(choose.has_text);

  OverlayPageMessage button = ReadOverlay("button");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, button.type);
  EXPECT_EQ(8, button.id);
  EXPECT_EQ("delete", button.name);
  EXPECT_FALSE(button.has_text);

  EXPECT_FALSE(button.checked);
  const OverlayPageMessage checked = ReadOverlay("button-checked");
  EXPECT_EQ("close", checked.name);
  EXPECT_TRUE(checked.checked);

  OverlayPageMessage with_text = ReadOverlay("button-text");
  EXPECT_EQ("ok", with_text.name);
  EXPECT_TRUE(with_text.has_text);
  EXPECT_EQ("New name", with_text.text);

  EXPECT_EQ("outside", ReadOverlay("dismiss-outside").name);
  EXPECT_EQ("page", ReadOverlay("dismiss-page").name);
  EXPECT_EQ(OverlayPageMessage::Type::kDismiss,
            ReadOverlay("dismiss-escape").type);
  EXPECT_EQ("action", ReadOverlay("notice-closed-action").name);
  const OverlayPageMessage closed = ReadOverlay("notice-closed");
  EXPECT_EQ(OverlayPageMessage::Type::kNoticeClosed, closed.type);
  EXPECT_EQ(10, closed.id);
  EXPECT_EQ("timeout", closed.name);
}

TEST(OverlayFixturesTest, TheOmniboxMessagesAreTheFixtures) {
  const OverlayPageMessage query = ReadOverlay("omnibox-query");
  EXPECT_EQ(OverlayPageMessage::Type::kOmniboxQuery, query.type);
  EXPECT_EQ(12, query.id);
  EXPECT_TRUE(query.has_text);
  EXPECT_EQ("goo", query.text);
  EXPECT_TRUE(query.prevent_inline);

  EXPECT_EQ(OverlayPageMessage::Type::kOmniboxStop,
            ReadOverlay("omnibox-stop").type);

  const OverlayPageMessage del = ReadOverlay("omnibox-delete");
  EXPECT_EQ(OverlayPageMessage::Type::kOmniboxDelete, del.type);
  EXPECT_EQ(2, del.line);

  const OverlayPageMessage match = ReadOverlay("button-match");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, match.type);
  EXPECT_EQ("submit", match.name);
  EXPECT_EQ("goo", match.text);
  EXPECT_EQ(2, match.line);
  EXPECT_TRUE(match.switch_tab);
  // A plain submit has no row.
  EXPECT_EQ(-1, ReadOverlay("button-text").line);
  EXPECT_FALSE(ReadOverlay("button-text").switch_tab);
}

TEST(OverlayFixturesTest, TheInputSizeIsRead) {
  const OverlayPageMessage size = ReadOverlay("input-size");
  EXPECT_EQ(OverlayPageMessage::Type::kInputSize, size.type);
  EXPECT_EQ(12, size.id);
  EXPECT_EQ(283, size.height);
  OverlayPageMessage message;
  EXPECT_FALSE(ParseOverlayPageMessage(R"({"v":1,"type":"input_size","id":1})",
                                       &message));
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"input_size","id":1,"height":-5})", &message));
}

// Tab search's close button.
TEST(OverlayFixturesTest, ATabSearchCloseIsReadAndItsAnswerWritten) {
  const OverlayPageMessage close = ReadOverlay("tab-search-close");
  EXPECT_EQ(OverlayPageMessage::Type::kTabSearchClose, close.type);
  EXPECT_EQ(25, close.id);
  EXPECT_EQ("12", close.name);
  OverlayPageMessage message;
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"tab_search_close","id":25})", &message));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "tab-search-closed"),
                     MakeOverlayTabSearchClosed(25, "12")));
}

TEST(OverlayFixturesTest, AnOverviewCardIsRead) {
  const OverlayPageMessage card = ReadOverlay("overview-card");
  EXPECT_EQ(OverlayPageMessage::Type::kOverviewCard, card.type);
  EXPECT_EQ(41, card.id);
  EXPECT_EQ("select", card.name);
  EXPECT_EQ(2, card.tab);
}

// The group header's editor and the "New Tab" card.
TEST(OverlayFixturesTest, TheOverviewEditorsMessagesAreRead) {
  const OverlayPageMessage title = ReadOverlay("overview-title");
  EXPECT_EQ(OverlayPageMessage::Type::kOverviewTitle, title.type);
  EXPECT_EQ(41, title.id);
  EXPECT_EQ("commit", title.name);
  EXPECT_EQ("Reading", title.text);
  const OverlayPageMessage color = ReadOverlay("overview-color");
  EXPECT_EQ(OverlayPageMessage::Type::kOverviewColor, color.type);
  EXPECT_EQ("red", color.name);
  const OverlayPageMessage card = ReadOverlay("button-new-tab");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, card.type);
  EXPECT_EQ("new_tab", card.name);
}

TEST(OverlayFixturesTest, ThePillsBoxAndButtonAreRead) {
  const OverlayPageMessage box = ReadOverlay("pill-box");
  EXPECT_EQ(OverlayPageMessage::Type::kPillBox, box.type);
  EXPECT_EQ(32, box.id);
  EXPECT_EQ(650, box.x);
  EXPECT_EQ(736, box.y);
  EXPECT_EQ(280, box.width);
  EXPECT_EQ(40, box.height);
  const OverlayPageMessage button = ReadOverlay("button-pill");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, button.type);
  EXPECT_EQ("take_control", button.name);
  OverlayPageMessage message;
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"pill_box","id":1,"x":1,"y":1,"width":5})", &message));
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"pill_box","id":1,"x":1,"y":1,"width":5,"height":0})",
      &message));
}

TEST(OverlayFixturesTest, AKeywordSubmitAndAnEngineSiteSubmitAreRead) {
  const OverlayPageMessage keyword = ReadOverlay("button-keyword");
  EXPECT_EQ("cats", keyword.text);
  EXPECT_EQ("youtube.com", keyword.keyword);
  EXPECT_FALSE(keyword.site);
  const OverlayPageMessage site = ReadOverlay("button-site");
  EXPECT_EQ("bing.com", site.keyword);
  EXPECT_TRUE(site.site);
  EXPECT_EQ("", ReadOverlay("button-text").keyword);
}

TEST(OverlayFixturesTest, TheOmniboxResultsAreTheFixture) {
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-overlay", "omnibox-results"),
      MakeOverlayOmniboxResults(
          12,
          R"({"input":"goo","matches":[{"line":0,"type":"url-what-you-typed","contents":"goo","description":"","url":"http://goo/","fillIntoEdit":"goo","inline":"","isDefault":true,"deletable":false,"hasTabMatch":false,"swap":false}]})")));
}

TEST(OverlayFixturesTest, TheIconPickerMessagesAreTheFixtures) {
  IconPickerSpec picker;
  picker.x = 40;
  picker.y = 66;
  picker.selected = "phi:phi-icon-bell";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-icon-picker"),
                     MakeOverlayOpenIconPicker(21, picker)));
  const OverlayPageMessage choose = ReadOverlay("choose-icon");
  EXPECT_EQ(OverlayPageMessage::Type::kChoose, choose.type);
  EXPECT_EQ(21, choose.id);
  EXPECT_EQ("phi:phi-icon-sun", choose.name);
}

// Tab search: the panel, its rows as a string the page reads.
TEST(OverlayFixturesTest, TabSearchIsTheFixture) {
  TabSearchSpec search;
  search.hint = "Ctrl+Shift+A";
  search.entries_json =
      "[{\"kind\":\"open\",\"tabId\":12,\"windowId\":34,\"index\":0,"
      "\"title\":\"Docs\",\"url\":\"https://d.test/\",\"active\":true,"
      "\"hostWindow\":true,\"lastActiveText\":\"\"},"
      "{\"kind\":\"closed\",\"sessionId\":56,\"title\":\"News\","
      "\"url\":\"https://n.test/\",\"lastActiveText\":\"2 mins ago\"}]";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-tab-search"),
                     MakeOverlayOpenTabSearch(25, search)));
  // Hung under the head row's button, whose box it carries.
  search.anchor = OverlayRect{209, 8, 24, 24};
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-overlay", "open-tab-search-anchored"),
             MakeOverlayOpenTabSearch(27, search)));
}

TEST(OverlayFixturesTest, TheThemeStripMessagesAreTheFixtures) {
  ThemePickerSpec picker;
  picker.x = 55;
  picker.y = 66;
  picker.selected = "mint";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-theme-picker"),
                     MakeOverlayOpenThemePicker(23, picker)));
  const OverlayPageMessage choose = ReadOverlay("choose-theme");
  EXPECT_EQ(OverlayPageMessage::Type::kChoose, choose.type);
  EXPECT_EQ(23, choose.id);
  EXPECT_EQ("coral", choose.name);
}

// The Space chooser of an "ask every time" rule.
TEST(OverlayFixturesTest, TheSpaceChooserIsTheFixture) {
  SpaceChooserSpec chooser;
  chooser.theme = "mint";
  chooser.items = {{"s1", "Work", "emoji:1F4BC", "mint", true},
                   {"s2", "Play", "", "", false},
                   {"space.incognito", "Incognito", "emoji:1F977", "", false}};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-space-chooser"),
                     MakeOverlayOpenSpaceChooser(24, chooser)));
}

// The editor (Mac EditPinnedTabView.swift) and its Save.
TEST(OverlayFixturesTest, TheEditorIsTheFixture) {
  EditorSpec editor;
  editor.icon_url = "http://127.0.0.1:8000/a.html";
  editor.title = "Edit Pinned Tab";
  editor.subtitle = "Edit the name and address for this pinned tab.";
  EditorPane pane;
  pane.name = "Work";
  pane.url = "http://127.0.0.1:8000/a.html";
  pane.name_label = "Name";
  pane.url_label = "URL";
  pane.name_placeholder = "Tab Name";
  pane.url_placeholder = "https://example.com";
  editor.panes = {pane};
  editor.cancel = "Cancel";
  editor.save = "Save";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-editor"),
                     MakeOverlayOpenEditor(26, editor)));
  const OverlayPageMessage save = ReadOverlay("button-editor-save");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, save.type);
  EXPECT_EQ(26, save.id);
  EXPECT_EQ("save", save.name);
  ASSERT_TRUE(save.has_panes);
  ASSERT_EQ(1u, save.panes.size());
  EXPECT_EQ("Mail", save.panes[0].name);
  EXPECT_EQ("127.0.0.1:8000/c.html", save.panes[0].url);
  EXPECT_FALSE(ReadOverlay("button-text").has_panes);
}

// A bookmark's editor has a folder choice (Mac
// EditPinnedTabView.swift:976-1063) and its Save names the chosen entry.
TEST(OverlayFixturesTest, TheEditorWithFoldersIsTheFixture) {
  EditorSpec editor;
  editor.icon_url = "http://127.0.0.1:8000/a.html";
  editor.title = "Edit Bookmark";
  editor.subtitle = "Edit the name and address for this bookmark.";
  EditorPane pane;
  pane.name = "Work";
  pane.url = "http://127.0.0.1:8000/a.html";
  pane.name_label = "Name";
  pane.url_label = "URL";
  pane.name_placeholder = "Bookmark Name";
  pane.url_placeholder = "https://example.com";
  editor.panes = {pane};
  editor.cancel = "Cancel";
  editor.save = "Save";
  editor.folder_label = "Folder";
  editor.folders = {
      {"", "Bookmarks Bar", 0}, {"F1", "Reading", 1}, {"F2", "Deep", 2}};
  editor.folder = "F1";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-editor-folders"),
                     MakeOverlayOpenEditor(27, editor)));
  const OverlayPageMessage save = ReadOverlay("button-editor-save-folder");
  EXPECT_TRUE(save.has_panes);
  EXPECT_TRUE(save.has_folder);
  EXPECT_EQ("F2", save.folder);
  // The root entry's id is "".
  OverlayPageMessage root;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","panes":[],)"
      R"("folder":""})",
      &root));
  EXPECT_TRUE(root.has_folder);
  EXPECT_EQ("", root.folder);
  EXPECT_FALSE(ReadOverlay("button-editor-save").has_folder);
  OverlayPageMessage number;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","folder":1})", &number));
  EXPECT_FALSE(number.has_folder);
}

// The folder choice ends with "New Folder..." (Mac
// EditPinnedTabView.swift:1049-1056) and the page it opens answers Save with
// the new folder's name (EV:932-941). Without the entry the editor is the
// one above.
TEST(OverlayFixturesTest, TheEditorWithTheNewFolderEntryIsTheFixture) {
  EditorSpec editor;
  editor.icon_url = "http://127.0.0.1:8000/a.html";
  editor.title = "Edit Bookmark";
  editor.subtitle = "Edit the name and address for this bookmark.";
  EditorPane pane;
  pane.name = "Work";
  pane.url = "http://127.0.0.1:8000/a.html";
  pane.name_label = "Name";
  pane.url_label = "URL";
  pane.name_placeholder = "Bookmark Name";
  pane.url_placeholder = "https://example.com";
  editor.panes = {pane};
  editor.cancel = "Cancel";
  editor.save = "Save";
  editor.folder_label = "Folder";
  editor.folders = {
      {"", "Bookmarks Bar", 0}, {"F1", "Reading", 1}, {"F2", "Deep", 2}};
  editor.folder = "F1";
  // Without the entry: the editor above, the same message.
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-editor-folders"),
                     MakeOverlayOpenEditor(27, editor)));
  EditorNewFolder page;
  page.entry = "New Folder\u2026";
  page.title = "New Folder";
  page.subtitle = "Enter a name for the new folder.";
  page.label = "Name";
  page.placeholder = "Folder Name";
  editor.new_folder = page;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-editor-new-folder"),
                     MakeOverlayOpenEditor(28, editor)));
  // The entry without a folder list is not written.
  EditorSpec lone;
  lone.panes = {pane};
  lone.new_folder = page;
  EXPECT_EQ(std::string::npos,
            MakeOverlayOpenEditor(1, lone).find("new_folder"));
  const OverlayPageMessage save = ReadOverlay("button-editor-save-new-folder");
  EXPECT_TRUE(save.has_panes);
  EXPECT_TRUE(save.has_folder);
  EXPECT_EQ("F1", save.folder);
  EXPECT_TRUE(save.has_new_folder);
  EXPECT_EQ("Later", save.new_folder);
  EXPECT_FALSE(ReadOverlay("button-editor-save-folder").has_new_folder);
  OverlayPageMessage number;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","new_folder":1})",
      &number));
  EXPECT_FALSE(number.has_new_folder);
}

// An editor's "panes" that is not every pane's name and url counts as none;
// the message itself still reads.
TEST(OverlayFixturesTest, PanesWithoutANameOrUrlAreNone) {
  const char* const kBad[] = {
      R"({"v":1,"type":"button","id":1,"button":"save","panes":{}})",
      R"({"v":1,"type":"button","id":1,"button":"save","panes":["a"]})",
      R"({"v":1,"type":"button","id":1,"button":"save","panes":[{"name":"a"}]})",
      R"({"v":1,"type":"button","id":1,"button":"save",)"
      R"("panes":[{"name":"a","url":"b"},{"name":1,"url":"b"}]})",
      R"({"v":1,"type":"button","id":1,"button":"save",)"
      R"("panes":[{"name":"a","url":"b","url":null}]})",
  };
  for (const char* json : kBad) {
    OverlayPageMessage message;
    ASSERT_TRUE(ParseOverlayPageMessage(json, &message)) << json;
    EXPECT_FALSE(message.has_panes) << json;
    EXPECT_TRUE(message.panes.empty()) << json;
  }
  OverlayPageMessage two;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","panes":)"
      R"([{"url":"u1","name":"n1","x":[1]},{"name":"n2","url":"u2"}]})",
      &two));
  EXPECT_TRUE(two.has_panes);
  EXPECT_EQ((std::vector<EditorPaneText>{{"n1", "u1"}, {"n2", "u2"}}),
            two.panes);
  OverlayPageMessage empty;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","panes":[]})", &empty));
  EXPECT_TRUE(empty.has_panes);
  EXPECT_TRUE(empty.panes.empty());
}

// The core's reader decides: a key repeated inside a pane counts with its
// last value, as at the top level (the hand-written parser joined two
// strings). JSON.stringify never repeats a key.
TEST(OverlayFixturesTest, ARepeatedPaneKeyTakesTheLastValue) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","panes":)"
      R"([{"name":"a","name":"b","url":"u","url":"v"}]})",
      &message));
  EXPECT_TRUE(message.has_panes);
  EXPECT_EQ((std::vector<EditorPaneText>{{"b", "v"}}), message.panes);
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"save","panes":)"
      R"([{"name":1,"name":"b","url":"u"}]})",
      &message));
  EXPECT_EQ((std::vector<EditorPaneText>{{"b", "u"}}), message.panes);
}

// sidebar-bottom-bar B5a1: the feedback form.
TEST(OverlayFixturesTest, TheFeedbackFormIsTheFixture) {
  FeedbackFormSpec form;
  form.description = "It froze";
  form.url = "http://127.0.0.1:8000/a.html";
  form.attachments = {{"1", "notes.txt", false, true},
                      {"2", "image-1.png", true, false}};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-feedback"),
                     MakeOverlayOpenFeedbackForm(25, form)));
  // B5a2.
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "feedback-attachments"),
                     MakeOverlayFeedbackAttachments(
                         25, {{"1", "notes.txt", false, true}},
                         "big.bin: big.bin is larger than 10 MB.")));
  const OverlayPageMessage remove = ReadOverlay("feedback-remove");
  EXPECT_EQ(OverlayPageMessage::Type::kFeedback, remove.type);
  EXPECT_EQ("remove", remove.name);
  EXPECT_EQ("2", remove.attachment);
  const OverlayPageMessage paste = ReadOverlay("feedback-paste");
  EXPECT_EQ("paste", paste.name);
  EXPECT_EQ("iVBORw0KGgphYmM=", paste.data);
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-overlay", "feedback-state"),
      MakeOverlayFeedbackState(
          25, false, "No account is available for feedback submission.")));
  const OverlayPageMessage send = ReadOverlay("feedback-send");
  EXPECT_EQ(OverlayPageMessage::Type::kFeedback, send.type);
  EXPECT_EQ(25, send.id);
  EXPECT_EQ("send", send.name);
  EXPECT_EQ("It froze", send.text);
  EXPECT_EQ("http://127.0.0.1:8000/a.html", send.url);
}

TEST(OverlayFixturesTest, ThePickerWithAResetButtonIsTheFixture) {
  IconPickerSpec picker;
  picker.x = 12;
  picker.y = 108;
  picker.selected = "phi:phi-icon-bell";
  picker.reset = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-icon-picker-reset"),
                     MakeOverlayOpenIconPicker(22, picker)));
  const OverlayPageMessage button = ReadOverlay("button-reset");
  EXPECT_EQ(OverlayPageMessage::Type::kButton, button.type);
  EXPECT_EQ(22, button.id);
  EXPECT_EQ("reset", button.name);
}

TEST(OverlayFixturesTest, TheDownloadsPopupMessagesAreTheFixtures) {
  DownloadsPanelSpec panel;
  panel.x = 12;
  panel.y = 52;
  panel.max_height = 640;
  panel.rows_json =
      R"([{"id":3,"name":"report.pdf","url":"http://127.0.0.1:8000/slow/report.pdf","host":"127.0.0.1","state":"in_progress","paused":false,"received":300000,"total":4000000,"speed":300000,"percent":7,"end_time":0,"exists":true,"danger":"normal","insecure":false,"mime":"application/pdf","can_open":false,"can_resume":false,"buttons":[{"id":"copy","enabled":true},{"id":"pause","enabled":true},{"id":"cancel","enabled":true}]}])";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-downloads"),
                     MakeOverlayOpenDownloads(14, panel)));
  // Above the sidebar footer's button.
  DownloadsPanelSpec above;
  above.x = 16;
  above.y = 341;
  above.max_height = 317;
  above.fill = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-downloads-above"),
                     MakeOverlayOpenDownloads(15, above)));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "downloads-rows"),
                     MakeOverlayDownloadsRows(14, "[]")));
  const OverlayPageMessage action = ReadOverlay("download-action");
  EXPECT_EQ(OverlayPageMessage::Type::kDownloadAction, action.type);
  EXPECT_EQ(14, action.id);
  EXPECT_EQ(3u, action.download);
  EXPECT_EQ("pause", action.name);
}

TEST(OverlayFixturesTest, TheToastMessagesAreTheFixtures) {
  const std::string rows =
      R"([{"id":3,"name":"report.pdf","url":"http://127.0.0.1:8000/slow/report.pdf","host":"127.0.0.1","state":"in_progress","paused":false,"received":300000,"total":4000000,"speed":300000,"percent":7,"end_time":0,"exists":true,"danger":"normal","insecure":false,"mime":"application/pdf","can_open":false,"can_resume":false,"buttons":[{"id":"copy","enabled":true},{"id":"pause","enabled":true},{"id":"cancel","enabled":true}]}])";
  DownloadsPanelSpec stack;
  stack.x = 664;
  stack.y = 520;
  stack.rows_json = rows;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-toasts"),
                     MakeOverlayOpenToasts(21, stack)));
  const OverlayPageMessage closed = ReadOverlay("toast-closed");
  EXPECT_EQ(OverlayPageMessage::Type::kToastClosed, closed.type);
  EXPECT_EQ(21, closed.id);
  EXPECT_EQ(3u, closed.download);
  EXPECT_EQ("timeout", closed.name);
  // A toast is named by its download.
  OverlayPageMessage message;
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"toast_closed","id":21,"reason":"timeout"})", &message));
  EXPECT_FALSE(ParseOverlayPageMessage(
      R"({"v":1,"type":"toast_closed","id":21,"download":3})", &message));
}

TEST(OverlayFixturesTest, MalformedDownloadActionsAreDropped) {
  OverlayPageMessage message;
  message.id = 99;
  for (
      const char* json : {
          R"({"v":1,"type":"download_action","id":1,"action":"pause"})",
          R"({"v":1,"type":"download_action","id":1,"download":0,"action":"pause"})",
          R"({"v":1,"type":"download_action","id":1,"download":-3,"action":"pause"})",
          R"({"v":1,"type":"download_action","id":1,"download":"3","action":"pause"})",
          R"({"v":1,"type":"download_action","id":1,"download":3})",
          R"({"v":1,"type":"download_action","id":1,"download":3,"action":1})",
      }) {
    EXPECT_FALSE(ParseOverlayPageMessage(json, &message)) << json;
  }
  EXPECT_EQ(99, message.id);
}

TEST(OverlayFixturesTest, MalformedOmniboxMessagesAreDropped) {
  OverlayPageMessage message;
  message.id = 99;
  for (const char* json : {
           // A query needs its text, a delete a line that is not negative.
           R"({"v":1,"type":"omnibox_query","id":1})",
           R"({"v":1,"type":"omnibox_query","id":1,"text":3})",
           R"({"v":1,"type":"omnibox_delete","id":1})",
           R"({"v":1,"type":"omnibox_delete","id":1,"line":-1})",
           R"({"v":1,"type":"omnibox_delete","id":1,"line":"2"})",
           R"({"v":1,"type":"omnibox_stop"})",
       }) {
    EXPECT_FALSE(ParseOverlayPageMessage(json, &message)) << json;
  }
  EXPECT_EQ(99, message.id);
  // A row that is not an integer is no row (the submit is a plain one).
  ASSERT_TRUE(ParseOverlayPageMessage(
      R"({"v":1,"type":"button","id":1,"button":"submit","text":"a","line":"x"})",
      &message));
  EXPECT_EQ(-1, message.line);
}

TEST(OverlayFixturesTest, MalformedOverlayMessagesAreDropped) {
  OverlayPageMessage message;
  message.id = 99;
  for (const char* json : {
           "",
           "{",
           "[]",
           "{\"type\":\"choose\",\"id\":1,\"item\":\"a\"}",          // no v
           "{\"v\":2,\"type\":\"choose\",\"id\":1,\"item\":\"a\"}",  // v
           "{\"v\":1,\"type\":\"other\",\"id\":1,\"item\":\"a\"}",
           "{\"v\":1,\"type\":\"choose\",\"item\":\"a\"}",  // no id
           "{\"v\":1,\"type\":\"choose\",\"id\":-1,\"item\":\"a\"}",
           "{\"v\":1,\"type\":\"choose\",\"id\":1.5,\"item\":\"a\"}",
           "{\"v\":1,\"type\":\"choose\",\"id\":1}",  // no item
           "{\"v\":1,\"type\":\"choose\",\"id\":1,\"item\":3}",
           "{\"v\":1,\"type\":\"button\",\"id\":1,\"item\":\"a\"}",
           "{\"v\":1,\"type\":\"dismiss\",\"id\":1}",
       }) {
    EXPECT_FALSE(ParseOverlayPageMessage(json, &message)) << json;
  }
  EXPECT_EQ(99, message.id);  // Untouched.
}

// ---- Onboarding -------------------------------------------------------------

TEST(OnboardingFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ((std::set<std::string>{"state"}),
            FixtureNames("client-to-onboarding"));
  EXPECT_EQ((std::set<std::string>{"back", "cancel-sign-in", "close", "finish",
                                   "guest", "guest-view", "layout", "link",
                                   "login-area", "name", "sign-in"}),
            FixtureNames("onboarding-to-client"));
}

TEST(OnboardingFixturesTest, TheStateIsTheFixture) {
  OnboardingView view;
  view.page = "setName";
  view.sign_in_timed_out = true;
  view.prefilled_name = "Ann \"A\"";
  view.name_status = "failed";
  view.metrics_default = false;
  view.busy = true;
  view.token_save_failed = true;
  view.session_may_return = true;
  view.guest_offered = false;
  view.close_button = "leading";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-onboarding", "state"),
                     MakeOnboardingState(view)));
}

OnboardingMessage ReadOnboarding(const std::string& name) {
  OnboardingMessage message;
  EXPECT_TRUE(ParseOnboardingMessage(LoadCompact("onboarding-to-client", name),
                                     &message))
      << name;
  return message;
}

TEST(OnboardingFixturesTest, ThePageFixturesAreRead) {
  EXPECT_EQ(OnboardingMessage::Type::kSignIn, ReadOnboarding("sign-in").type);
  EXPECT_EQ(OnboardingMessage::Type::kCancelSignIn,
            ReadOnboarding("cancel-sign-in").type);
  EXPECT_EQ(OnboardingMessage::Type::kBack, ReadOnboarding("back").type);
  EXPECT_EQ(OnboardingMessage::Type::kClose, ReadOnboarding("close").type);
  const OnboardingMessage guest = ReadOnboarding("guest");
  EXPECT_EQ(OnboardingMessage::Type::kGuest, guest.type);
  EXPECT_TRUE(guest.share_metrics);
  EXPECT_TRUE(guest.consent);
  EXPECT_EQ(OnboardingMessage::Type::kGuestView,
            ReadOnboarding("guest-view").type);
  const OnboardingMessage finish = ReadOnboarding("finish");
  EXPECT_EQ(OnboardingMessage::Type::kFinish, finish.type);
  EXPECT_FALSE(finish.share_metrics);
  EXPECT_EQ("Ann", ReadOnboarding("name").text);
  const OnboardingMessage layout = ReadOnboarding("layout");
  EXPECT_EQ(OnboardingMessage::Type::kLayout, layout.type);
  EXPECT_EQ("performance", layout.text);
  EXPECT_EQ("http://phibrowser.com/terms/", ReadOnboarding("link").text);
  const OnboardingMessage area = ReadOnboarding("login-area");
  EXPECT_EQ(OnboardingMessage::Type::kLoginArea, area.type);
  EXPECT_EQ(24, area.rect.x);
  EXPECT_EQ(96, area.rect.y);
  EXPECT_EQ(592, area.rect.width);
  EXPECT_EQ(700, area.rect.height);
}

// ---- Settings window ----------------------------------------------------

TEST(SettingsFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ((std::set<std::string>{"state",
                                   "state-content-blocking",
                                   "state-content-blocking-add-failed",
                                   "state-content-blocking-add-ok",
                                   "state-content-blocking-degraded",
                                   "state-no-sign-in",
                                   "state-shortcut-key",
                                   "state-shortcut-save-failed",
                                   "state-shortcuts",
                                   "state-skill-failed",
                                   "state-sync",
                                   "state-sync-cleanup",
                                   "state-sync-join-code",
                                   "state-sync-join-waiting",
                                   "state-sync-requests",
                                   "state-sync-setup-code",
                                   "state-sync-setup-confirm",
                                   "state-sync-setup-confirm-replace",
                                   "state-sync-setup-method",
                                   "state-sync-setup-pairing-profiles",
                                   "state-sync-setup-pairing-review",
                                   "state-sync-setup-pairing-spaces",
                                   "state-sync-setup-problem",
                                   "state-sync-setup-replace-refused",
                                   "state-sync-setup-replace-retry",
                                   "state-sync-setup-replacing",
                                   "state-sync-start-over-answer",
                                   "state-sync-start-over-banner",
                                   "state-sync-start-over-ended",
                                   "state-sync-start-over-explanation",
                                   "state-sync-start-over-offered",
                                   "state-sync-start-over-problem",
                                   "state-sync-start-over-ready",
                                   "state-sync-start-over-waiting"}),
            FixtureNames("client-to-settings"));
  EXPECT_EQ((std::set<std::string>{"agent-access",
                                   "agent-profile",
                                   "always-show-url-path",
                                   "appearance",
                                   "archive-after",
                                   "auto-picture-in-picture",
                                   "close",
                                   "content-blocking-add-rules",
                                   "content-blocking-add-url",
                                   "content-blocking-download",
                                   "content-blocking-list-off",
                                   "content-blocking-list-on",
                                   "content-blocking-off",
                                   "content-blocking-on",
                                   "content-blocking-open-source",
                                   "content-blocking-remove",
                                   "default-browser",
                                   "default-browser-check",
                                   "developer-mode",
                                   "double-click-close",
                                   "engine",
                                   "folder",
                                   "group-tabs-from-links",
                                   "keep-pinned-tabs-loaded",
                                   "layout-mode",
                                   "unstyled-operating-page",
                                   "user-space-operations",
                                   "new-tab",
                                   "new-tabs-at-top",
                                   "open",
                                   "open-settings",
                                   "open-tab-indicators",
                                   "peek-auto",
                                   "peek-auto-same-site",
                                   "peek-panel-size",
                                   "peek-view",
                                   "pin-scope",
                                   "profile-create",
                                   "profile-delete",
                                   "profile-hide",
                                   "profile-rename",
                                   "profile-show",
                                   "restore-last-session",
                                   "shortcut-clear",
                                   "shortcut-recording-off",
                                   "shortcut-recording-on",
                                   "shortcut-reset",
                                   "shortcut-set",
                                   "sign-out",
                                   "skill-answer",
                                   "skill-install",
                                   "space-create",
                                   "space-delete",
                                   "space-icon",
                                   "space-profile",
                                   "space-rename",
                                   "space-theme",
                                   "sync-cleanup-retry",
                                   "sync-join",
                                   "sync-join-choose-code",
                                   "sync-join-request-approval",
                                   "sync-join-use-code",
                                   "sync-key-retry",
                                   "sync-now",
                                   "sync-open-account-page",
                                   "sync-pane-hide",
                                   "sync-pane-show",
                                   "sync-remove-this-device",
                                   "sync-request-approve",
                                   "sync-request-deny",
                                   "sync-reset",
                                   "sync-set-up",
                                   "sync-set-up-again",
                                   "sync-setup-back-to-method",
                                   "sync-setup-begin",
                                   "sync-setup-cancel",
                                   "sync-setup-choose-account-profile",
                                   "sync-setup-choose-profile",
                                   "sync-setup-choose-space",
                                   "sync-setup-code-saved",
                                   "sync-setup-confirm",
                                   "sync-setup-done",
                                   "sync-setup-finish",
                                   "sync-setup-merge",
                                   "sync-setup-pairing-back",
                                   "sync-setup-pairing-continue",
                                   "sync-setup-replace",
                                   "sync-setup-replace-retry",
                                   "sync-setup-retry",
                                   "sync-setup-show-again",
                                   "sync-setup-start-over",
                                   "sync-setup-start-over-again",
                                   "sync-setup-start-over-back",
                                   "sync-setup-start-over-cancel-request",
                                   "sync-setup-start-over-continue",
                                   "sync-setup-start-over-finish",
                                   "sync-setup-start-over-sign-in-cancel",
                                   "sync-setup-use-account",
                                   "sync-sign-in",
                                   "sync-start-over-answer-seen",
                                   "sync-start-over-approve",
                                   "sync-start-over-decline",
                                   "unloaded-tab-indicators"}),
            FixtureNames("settings-to-client"));
}

TEST(SettingsFixturesTest, TheStateIsTheFixture) {
  SettingsView view;
  view.signed_in = false;
  view.new_tab_omnibox = true;
  view.settings_profile = "Profile 1";
  view.settings_loading = true;
  view.engines = {{"google.com", "Google"}, {"bing.com", "Microsoft Bing"}};
  view.engine = "bing.com";
  view.download_dir = "/home/user/Downloads";
  view.archive_after = 4320;
  view.archive_error = true;
  view.profiles = {{"Default", "Person 1", true, true, 2},
                   {"Profile 1", "Work", false, false, 0}};
  view.spaces = {
      {"default-space", "Home", "phi:phi-icon-3", "pure", "Default", true,
       true},
      {"space-2", "Work", "emoji:1F600", "", "Profile 1", true, false}};
  view.default_space = "default-space";
  view.pin_scope = "space";
  view.pin_scope_result = "failed";
  view.created = "Profile 1";
  view.rename_failed = true;
  view.delete_failed = SettingsView::DeleteFailure::kInUse;
  view.new_tabs_at_top = true;
  view.layout_mode = LayoutMode::kBalanced;
  view.developer_mode = true;
  view.double_click_close = true;
  view.group_tabs_from_links = true;
  view.restore_last_session = false;
  view.always_show_url_path = true;
  view.open_tab_indicators = true;
  view.unloaded_tab_indicators = false;
  view.keep_pinned_tabs_loaded = false;
  view.auto_picture_in_picture = false;
  view.peek_view = false;  // The Peek settings.
  view.peek_panel_size = PeekSize::kMedium;
  view.auto_peek_view = false;
  view.auto_peek_same_site = true;
  view.appearance = 2;
  view.agent_access = true;
  view.unstyled_operating_page = true;
  view.user_space_operations = true;
  view.default_browser = "not_default";
  view.agent_profiles = {{"Default", "Person 1", true},
                         {"Profile 1", "Work", false}};
  view.skill_targets = {
      {"claude", "Claude Code", "~/.claude/skills", true, "agent-claude"},
      {"codex", "Codex", "~/.codex/skills", false, "agent-openai"}};
  view.skill_question = "/home/user/.codex/skills/phi-browser";
  view.skill_installed = {"Claude Code", "Codex"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state"),
                     MakeSettingsState(view)));
}

// The content blocking of the card's profile: a catalog list being
// downloaded, one whose download failed, one never asked for, and a custom
// list, which alone has a name.
TEST(SettingsFixturesTest, TheContentBlockingStateIsTheFixture) {
  SettingsView view;
  view.settings_profile = "Profile 1";
  const auto list = [](std::string id, std::string category) {
    SettingsContentBlockingList made;
    made.id = std::move(id);
    made.category = std::move(category);
    return made;
  };
  const auto catalog = [&](std::string id, std::string category) {
    SettingsContentBlockingList made = list(std::move(id), std::move(category));
    made.homepage = "https://easylist.to";
    made.license = "GPL-3.0 / CC BY-SA 3.0";
    return made;
  };
  SettingsContentBlockingList easylist = catalog("easylist", "ads");
  easylist.checked = true;
  easylist.downloading = true;
  easylist.downloaded_bytes = 1200000;
  easylist.total_bytes = 3000000;
  SettingsContentBlockingList easyprivacy = catalog("easyprivacy", "trackers");
  easyprivacy.last_error = "http 500";
  const auto custom = [&](std::string id, std::string name) {
    SettingsContentBlockingList made = list(std::move(id), "custom");
    made.name = std::move(name);
    made.custom = true;
    made.checked = true;
    return made;
  };
  SettingsContentBlockingList pasted = custom("custom-1", "My rules");
  pasted.available = true;
  pasted.fetched_at_ms = 1765871999123;
  const auto address = [&](const std::string& id, std::string name,
                           int64_t total) {
    SettingsContentBlockingList made = custom(id, std::move(name));
    made.source_url = "https://lists.example/" + id + ".txt";
    made.downloading = true;
    made.downloaded_bytes = 4096;
    made.total_bytes = total;
    return made;
  };
  view.content_blocking = SettingsContentBlocking{
      .block_ads = true,
      .block_trackers = true,
      .status = "active",
      .status_detail = "",
      .lists = {easylist, easyprivacy, list("easylist-cookie", "cookies"),
                pasted, address("custom-2", "From an address", 52428800),
                address("custom-3", "Size unknown", -1)}};
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-content-blocking"),
             MakeSettingsState(view)));
  SettingsContentBlockingList cookies = list("easylist-cookie", "cookies");
  cookies.checked = true;
  cookies.available = true;
  cookies.homepage = "https://secure.fanboy.co.nz";
  cookies.license = "CC BY 3.0";
  cookies.fetched_at_ms = 1765871999123;
  view.content_blocking =
      SettingsContentBlocking{.block_cookie_banners = true,
                              .status = "degraded",
                              .status_detail = "rules not compiled",
                              .lists = {cookies}};
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-content-blocking-degraded"),
      MakeSettingsState(view)));
}

// The Shortcuts pane's list: a row with no key, one with an alias, a
// changed one and a "Go to Space" row.
TEST(SettingsFixturesTest, TheShortcutsStateIsTheFixture) {
  const auto cap = [](int vk, bool ctrl, bool shift, bool alt,
                      std::string key) {
    SettingsKeycap made;
    made.vk = vk;
    made.ctrl = ctrl;
    made.shift = shift;
    made.alt = alt;
    made.key = std::move(key);
    return made;
  };
  SettingsView view;
  SettingsShortcutRow copy_url;
  copy_url.command_id = 90020;
  SettingsShortcutRow reload;
  reload.command_id = 33002;
  reload.key = cap(82, true, false, false, "R");
  reload.aliases = {cap(116, false, false, false, "F5")};
  SettingsShortcutRow tools;
  tools.command_id = 40004;
  tools.key = cap(73, true, true, true, "I");
  tools.overridden = true;
  SettingsShortcutRow space;
  space.command_id = 90010;
  space.key = cap(49, true, false, false, "1");
  space.space_name = "Work";
  view.shortcuts = {
      {"edit", {copy_url}}, {"view", {reload, tools}}, {"spaces", {space}}};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-shortcuts"),
                     MakeSettingsState(view)));
  // No list, no member: the other fixtures stay as they are.
  view.shortcuts.clear();
  EXPECT_EQ(MakeSettingsState(view).find("shortcuts"), std::string::npos);
}

TEST(SettingsFixturesTest, TheShortcutRecordingStatesAreTheFixtures) {
  SettingsView view;
  EXPECT_EQ(MakeSettingsState(view).find("shortcut"), std::string::npos);
  view.shortcut_key = {84, phi_framework::kShellKeyCtrl};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-shortcut-key"),
                     MakeSettingsState(view)));
  view.shortcut_key.reset();
  view.shortcut_save_failed = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-shortcut-save-failed"),
             MakeSettingsState(view)));
}

TEST(SettingsFixturesTest, TheShortcutMessagesAreRead) {
  const auto read = [](const char* fixture) {
    SettingsMessage message;
    EXPECT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", fixture),
                                     &message))
        << fixture;
    return message;
  };
  const SettingsMessage on = read("shortcut-recording-on");
  EXPECT_EQ(on.type, SettingsMessage::Type::kShortcutRecording);
  EXPECT_EQ(on.text, "on");
  EXPECT_EQ(read("shortcut-recording-off").text, "off");
  const SettingsMessage set = read("shortcut-set");
  EXPECT_EQ(set.type, SettingsMessage::Type::kSetShortcut);
  EXPECT_EQ(set.command_id, 34014);
  ASSERT_TRUE(set.shortcut_key);
  const auto key = set.shortcut_key.value_or(phi_framework::PhiShellChord{});
  EXPECT_EQ(key.vk, 120);
  EXPECT_EQ(key.modifiers,
            phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift);
  const SettingsMessage clear = read("shortcut-clear");
  EXPECT_EQ(clear.type, SettingsMessage::Type::kSetShortcut);
  EXPECT_EQ(clear.command_id, 40010);
  EXPECT_FALSE(clear.shortcut_key);
  const SettingsMessage reset = read("shortcut-reset");
  EXPECT_EQ(reset.type, SettingsMessage::Type::kResetShortcut);
  EXPECT_EQ(reset.command_id, 34014);
}

TEST(SettingsFixturesTest, TheContentBlockingMessagesAreRead) {
  const struct {
    const char* fixture;
    SettingsMessage::Type type;
    const char* text;
  } kMessages[] = {
      {"content-blocking-on", SettingsMessage::Type::kContentBlockingOn,
       "cookie_banners"},
      {"content-blocking-off", SettingsMessage::Type::kContentBlockingOff,
       "ads"},
      {"content-blocking-list-on",
       SettingsMessage::Type::kContentBlockingListOn, "easylist"},
      {"content-blocking-list-off",
       SettingsMessage::Type::kContentBlockingListOff, "custom-1"},
      {"content-blocking-download",
       SettingsMessage::Type::kContentBlockingDownload, "easylist"},
      {"content-blocking-open-source",
       SettingsMessage::Type::kContentBlockingOpenSource, "easylist"},
      {"content-blocking-remove", SettingsMessage::Type::kContentBlockingRemove,
       "custom-1"},
      {"content-blocking-add-url", SettingsMessage::Type::kContentBlockingAdd,
       "My filter"},
      {"content-blocking-add-rules", SettingsMessage::Type::kContentBlockingAdd,
       "Typed"},
  };
  for (const auto& expected : kMessages) {
    SettingsMessage message;
    ASSERT_TRUE(ParseSettingsMessage(
        LoadCompact("settings-to-client", expected.fixture), &message))
        << expected.fixture;
    EXPECT_EQ(message.type, expected.type) << expected.fixture;
    EXPECT_EQ(message.profile_id, "Profile 1") << expected.fixture;
    EXPECT_EQ(message.text, expected.text) << expected.fixture;
  }
}

TEST(SettingsFixturesTest, TheAddedCustomListsSourcesAreRead) {
  SettingsMessage message;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "content-blocking-add-url"), &message));
  EXPECT_EQ(message.request, "r1k2-1-ab12cd");
  EXPECT_EQ(message.url, "https://lists.example/filters.txt");
  EXPECT_EQ(message.rules, "");
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "content-blocking-add-rules"),
      &message));
  EXPECT_EQ(message.request, "r1k2-1-ab12cd");
  EXPECT_EQ(message.url, "");
  EXPECT_EQ(message.rules,
            "||ads.example^\n@@||allowed.example^\n\n! a comment\n");
}

TEST(SettingsFixturesTest, TheAnswersToAnAddedCustomListAreTheFixtures) {
  SettingsView view;
  view.settings_profile = "Profile 1";
  view.content_blocking_add = {
      .request = "r1k2-1-ab12cd", .ok = true, .error = ""};
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-content-blocking-add-ok"),
             MakeSettingsState(view)));
  view.content_blocking_add = {.request = "r1k2-1-ab12cd",
                               .ok = false,
                               .error = "the URL must start with http(s)"};
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-content-blocking-add-failed"),
      MakeSettingsState(view)));
}

// A build without sign-in says so, and the page then shows no account card
// (Mac AccountSettingViewController.swift:147-152).
TEST(SettingsFixturesTest, ABuildWithoutSignInIsTheFixture) {
  SettingsView view;
  view.sign_in_supported = false;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-no-sign-in"),
                     MakeSettingsState(view)));
}

TEST(SettingsFixturesTest, TheFailedSkillNoticeIsTheFixture) {
  SettingsView view;
  view.skill_failed = {"Claude Code: Permission denied",
                       "Codex: Not a directory"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-skill-failed"),
                     MakeSettingsState(view)));
}

// The Sync pane's sample.
TEST(SettingsFixturesTest, TheSyncPaneIsTheFixture) {
  SettingsView view;
  view.signed_in = true;
  SettingsSync sync;
  sync.pane.state = "needs_join";
  SyncPaneReport report;
  report.problem = "unnamed_failure";
  report.status = "none";
  report.failed_rounds = 3;
  report.last_success_ms = 1765584000000;
  sync.pane.report = report;
  sync.pane.key_store_locked = true;
  sync.pane.listing = "listed";
  SyncPaneDevice seed;
  seed.name = "Seed Device";
  seed.platform = "macos";
  seed.status = "active";
  seed.created_ms = 1765000000000;
  SyncPaneDevice old;
  old.name = "Old Laptop";
  old.platform = "linux";
  old.status = "revoked";
  old.created_ms = 1764000000000;
  old.revoked_ms = 1765500000000;
  old.this_device = true;
  sync.pane.devices = {seed, old};
  sync.set_up = "enabled";
  sync.keyring = "usable";
  view.sync = sync;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-sync"),
                     MakeSettingsState(view)));
}

// The cleanup's sample.
TEST(SettingsFixturesTest, TheSyncCleanupIsTheFixture) {
  SettingsView view;
  view.signed_in = true;
  SettingsSync sync;
  sync.pane.state = "ready";
  sync.keyring = "usable";
  SettingsSyncCleanup cleanup;
  cleanup.remove_and_reset = true;
  cleanup.set_up_again = true;
  cleanup.pending = true;
  cleanup.running = true;
  cleanup.message = "last_active_device";
  sync.cleanup = cleanup;
  view.sync = sync;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-sync-cleanup"),
                     MakeSettingsState(view)));
}

// The requests of other devices.
TEST(SettingsFixturesTest, TheSyncRequestsAreTheFixture) {
  SettingsView view;
  view.signed_in = true;
  SettingsSync sync;
  sync.pane.state = "ready";
  sync.keyring = "usable";
  SyncPaneRequest laptop;
  laptop.request_id = "req-1";
  laptop.name = "Work Laptop";
  laptop.platform = "linux";
  laptop.verification_code = "7K2M-QX9P";
  laptop.expires_ms = 1765613700000;
  SyncPaneRequest seed;
  seed.request_id = "req-2";
  seed.name = "Seed Device";
  seed.platform = "macos";
  seed.verification_code = "0A1B-2C3D";
  seed.expires_ms = 1765614000000;
  seed.busy = true;
  sync.pane.requests = {laptop, seed};
  sync.pane.request_note = "changed";
  view.sync = sync;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-sync-requests"),
                     MakeSettingsState(view)));
}

// The join's samples.
TEST(SettingsFixturesTest, TheSyncJoinIsTheFixture) {
  const auto state_with = [](const SyncSetupSnapshot& snapshot) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.set_up = "enabled";
    sync.keyring = "usable";
    SettingsSyncSetup setup;
    setup.snapshot = snapshot;
    sync.setup = setup;
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncSetupSnapshot waiting;
  waiting.page = "waiting_for_approval";
  waiting.verification_code = "7K2M-QX9P";
  waiting.expires_ms = 1765613700000;
  waiting.polls = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-join-waiting"),
             state_with(waiting)));
  SyncSetupSnapshot join;
  join.page = "join_code";
  join.wrong_code = true;
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-sync-join-code"),
                     state_with(join)));
}

// The setup's samples.
TEST(SettingsFixturesTest, TheSyncSetupIsTheFixture) {
  const auto state_with = [](const SyncSetupSnapshot& snapshot,
                             const std::string& recovery_code) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.set_up = "enabled";
    sync.keyring = "usable";
    SettingsSyncSetup setup;
    setup.snapshot = snapshot;
    setup.recovery_code = recovery_code;
    sync.setup = setup;
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncSetupSnapshot code;
  code.page = "recovery_code";
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-settings", "state-sync-setup-code"),
                     state_with(code, "MADE-UP-CODE-0000")));
  SyncSetupSnapshot confirm;
  confirm.page = "confirm_code";
  confirm.wrong_code = true;
  confirm.can_show_again = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-setup-confirm"),
             state_with(confirm, "")));
  SyncSetupSnapshot problem;
  problem.page = "problem";
  problem.problem = "unavailable";
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-setup-problem"),
             state_with(problem, "")));
}

// The pairing pages' samples.
TEST(SettingsFixturesTest, TheSyncPairingIsTheFixture) {
  const auto state_with = [](const SyncSetupSnapshot& snapshot) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.set_up = "enabled";
    sync.keyring = "usable";
    SettingsSyncSetup setup;
    setup.snapshot = snapshot;
    sync.setup = setup;
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncPairingProfile personal;
  personal.id = "Default";
  personal.name = "Personal";
  personal.fixed = true;
  personal.selection = "acct-default";
  personal.options = {"acct-default"};
  SyncPairingRows base;
  base.profiles = {personal};
  base.account_profiles = {{"acct-default", "Personal"}};

  SyncSetupSnapshot profiles;
  profiles.page = "pairing";
  profiles.step = "profiles";
  profiles.note = "incomplete";
  profiles.evaluating = true;
  SyncPairingRows profile_rows = base;
  profile_rows.skipped = 2;
  SyncPairingProfile work;
  work.id = "Profile 1";
  work.name = "Work";
  work.options = {"acct-work"};
  SyncPairingProfile travel;
  travel.id = "Profile 2";
  travel.name = "Travel";
  travel.register_new = true;
  profile_rows.profiles = {personal, work, travel};
  profile_rows.account_profiles = {{"acct-default", "Personal"},
                                   {"acct-work", "Work"},
                                   {"acct-hidden", std::nullopt},
                                   {"acct-school", "School"}};
  SyncPairingAccountRow create;
  create.account_profile = "acct-work";
  create.choice = "create";
  create.creatable = true;
  create.adopters = {"Profile 1", "Profile 2"};
  SyncPairingAccountRow hidden;
  hidden.account_profile = "acct-hidden";
  SyncPairingAccountRow adopted;
  adopted.account_profile = "acct-school";
  adopted.choice = "adopt";
  adopted.adopted_by = "Profile 2";
  adopted.creatable = true;
  adopted.adopters = {"Profile 2"};
  profile_rows.account_rows = {create, hidden, adopted};
  profiles.pairing = profile_rows;
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-pairing-profiles"),
      state_with(profiles)));

  SyncSetupSnapshot spaces;
  spaces.page = "pairing";
  spaces.step = "spaces";
  SyncPairingRows space_rows = base;
  SyncPairingSpace alpha;
  alpha.id = "space-a";
  alpha.name = "Alpha";
  alpha.account_space = "acct-space-a";
  alpha.options = {"acct-space-a"};
  SyncPairingSpace gamma;
  gamma.id = "space-g";
  gamma.name = "Gamma";
  gamma.options = {"acct-space-a"};
  SyncPairingSpace notes;
  notes.id = "space-n";
  notes.name = "Notes";
  notes.add_as_new = true;
  space_rows.spaces = {alpha, gamma, notes};
  space_rows.account_spaces = {{"acct-space-a", "Alpha"}};
  spaces.pairing = space_rows;
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-pairing-spaces"),
      state_with(spaces)));

  SyncSetupSnapshot review;
  review.page = "pairing";
  review.step = "review";
  review.note = "reviewed_again";
  SyncPairingRows review_rows = base;
  review_rows.spaces = {alpha};
  review_rows.account_spaces = {{"acct-space-a", "Alpha"},
                                {"acct-space-b", "Beta"}};
  const auto text = [](const char* kind, const char* value) {
    SyncPairingValue result;
    result.kind = kind;
    result.text = value;
    return result;
  };
  const auto percent = [](int64_t value) {
    SyncPairingValue result;
    result.kind = "percent";
    result.percent = value;
    return result;
  };
  const SyncPairingValue standard;
  SyncPairingOverwrite overwrite;
  overwrite.space = "space-a";
  overwrite.name = "Alpha";
  overwrite.changes = {
      {"name", text("text", "Alpha"), text("text", "Alpha (work)")},
      {"icon", text("icon", "star"), text("icon", "leaf")},
      {"color", text("text", "#00A0A0"), text("text", "#E04040")},
      {"theme", standard, text("text", "mint")},
      {"opacity_light", percent(80), standard},
      {"opacity_dark", standard, percent(65)},
  };
  review_rows.overwrites = {overwrite};
  review_rows.unassigned_account_spaces = 1;
  review_rows.complete = true;
  review.pairing = review_rows;
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-pairing-review"),
      state_with(review)));
}

// The replace pages' samples.
TEST(SettingsFixturesTest, TheSyncReplaceIsTheFixture) {
  const auto state_with = [](const SyncSetupSnapshot& snapshot) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.set_up = "enabled";
    sync.keyring = "usable";
    SettingsSyncSetup setup;
    setup.snapshot = snapshot;
    sync.setup = setup;
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncReplaceOffer offer;
  offer.replaceable = true;
  offer.device_profiles = 2;
  offer.device_spaces = 3;
  offer.device_pins = 4;
  offer.device_rules = 1;
  offer.account_profiles = 1;
  offer.account_spaces = 2;
  offer.account_items = SyncReplaceOffer::Items{5, 0, 2};
  offer.removed_profiles = {"Home"};
  SyncSetupSnapshot method;
  method.page = "method";
  method.offer = offer;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-setup-method"),
             state_with(method)));

  SyncReplaceOffer unknown_items;
  unknown_items.device_profiles = 3;
  unknown_items.device_spaces = 1;
  unknown_items.device_bookmarks = 7;
  unknown_items.account_profiles = 1;
  unknown_items.account_spaces = 4;
  unknown_items.removed_profiles = {"Home", "Travel"};
  SyncSetupSnapshot confirm;
  confirm.page = "confirm_replace";
  confirm.offer = unknown_items;
  confirm.plan_changed = true;
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-confirm-replace"),
      state_with(confirm)));

  SyncSetupSnapshot replacing;
  replacing.page = "replacing";
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-setup-replacing"),
             state_with(replacing)));
  SyncSetupSnapshot retry;
  retry.page = "replace_retry";
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-replace-retry"),
      state_with(retry)));
  SyncSetupSnapshot refused;
  refused.page = "replace_refused";
  refused.refusal = "windows_stayed";
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-setup-replace-refused"),
      state_with(refused)));
}

// Starting sync over (the setup's members and the pane's members).
TEST(SettingsFixturesTest, TheSyncStartOverIsTheFixture) {
  const auto state_with = [](const SyncSetupSnapshot& snapshot) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.set_up = "enabled";
    sync.keyring = "usable";
    SettingsSyncSetup setup;
    setup.snapshot = snapshot;
    sync.setup = setup;
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncSetupSnapshot offered;
  offered.page = "join_method";
  offered.offers_start_over = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-offered"),
             state_with(offered)));
  SyncSetupSnapshot explanation;
  explanation.page = "start_over_explanation";
  explanation.start_over_note = "wrong_account";
  EXPECT_TRUE(JsonEq(
      LoadCompact("client-to-settings", "state-sync-start-over-explanation"),
      state_with(explanation)));
  SyncSetupSnapshot waiting;
  waiting.page = "start_over_waiting";
  waiting.verification_code = "7K2M-QX9P";
  waiting.execute_after_ms = 1765612800000;
  waiting.polls = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-waiting"),
             state_with(waiting)));
  SyncSetupSnapshot ready;
  ready.page = "start_over_ready";
  ready.verification_code = "7K2M-QX9P";
  ready.execute_after_ms = 1765612800000;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-ready"),
             state_with(ready)));
  SyncSetupSnapshot ended;
  ended.page = "start_over_ended";
  ended.start_over_end = "request_exists";
  ended.execute_after_ms = 1765612800000;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-ended"),
             state_with(ended)));
  SyncSetupSnapshot problem;
  problem.page = "problem";
  problem.problem = "stale_sign_in";
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-problem"),
             state_with(problem)));

  const auto pane_with = [](const SyncPaneSnapshot& pane) {
    SettingsView view;
    view.signed_in = true;
    SettingsSync sync;
    sync.pane = pane;
    sync.pane.state = "ready";
    sync.keyring = "usable";
    view.sync = sync;
    return MakeSettingsState(view);
  };
  SyncPaneSnapshot banner;
  SyncPaneStartOver request;
  request.join_request_id = "join-1";
  request.name = "Work Laptop";
  request.platform = "linux";
  request.verification_code = "7K2M-QX9P";
  request.created_ms = 1765440000000;
  request.execute_after_ms = 1765612800000;
  request.approvable = true;
  banner.start_over = request;
  banner.start_over_answering = true;
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-banner"),
             pane_with(banner)));
  SyncPaneSnapshot answer;
  answer.start_over_answer = "failed";
  answer.start_over_answer_note = "expired";
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-settings", "state-sync-start-over-answer"),
             pane_with(answer)));
}

TEST(SettingsFixturesTest, ThePageFixturesAreRead) {
  SettingsMessage message;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sign-out"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSignOut, message.type);
  ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", "close"),
                                   &message));
  EXPECT_EQ(SettingsMessage::Type::kClose, message.type);
  ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", "new-tab"),
                                   &message));
  EXPECT_EQ(SettingsMessage::Type::kNewTab, message.type);
  EXPECT_EQ("omnibox", message.text);
  ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", "engine"),
                                   &message));
  EXPECT_EQ(SettingsMessage::Type::kEngine, message.type);
  EXPECT_EQ("bing.com", message.text);
  ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", "open"),
                                   &message));
  EXPECT_EQ(SettingsMessage::Type::kOpenPage, message.type);
  EXPECT_EQ("clearBrowserData", message.text);
  EXPECT_EQ("Profile 1", message.profile_id);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "open-settings"), &message));
  EXPECT_EQ(SettingsMessage::Type::kOpenSettings, message.type);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "default-browser"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSetDefaultBrowser, message.type);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "default-browser-check"), &message));
  EXPECT_EQ(SettingsMessage::Type::kCheckDefaultBrowser, message.type);
  ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", "folder"),
                                   &message));
  EXPECT_EQ(SettingsMessage::Type::kChooseFolder, message.type);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "profile-create"), &message));
  EXPECT_EQ(SettingsMessage::Type::kCreateProfile, message.type);
  EXPECT_EQ("Work", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "profile-rename"), &message));
  EXPECT_EQ(SettingsMessage::Type::kRenameProfile, message.type);
  EXPECT_EQ("Profile 1", message.profile_id);
  EXPECT_EQ("Projects", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-rename"), &message));
  EXPECT_EQ(SettingsMessage::Type::kRenameSpace, message.type);
  EXPECT_EQ("space-2", message.space_id);
  EXPECT_EQ("Play", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-create"), &message));
  EXPECT_EQ(SettingsMessage::Type::kCreateSpace, message.type);
  EXPECT_EQ("Travel", message.text);
  EXPECT_EQ("Profile 1", message.profile_id);
  EXPECT_EQ("phi:phi-icon-mail", message.icon);
  EXPECT_EQ("mint", message.theme);
  EXPECT_EQ("#8AE25A", message.color);
  EXPECT_EQ("r1k2-1-ab12cd", message.request);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-delete"), &message));
  EXPECT_EQ(SettingsMessage::Type::kDeleteSpace, message.type);
  EXPECT_EQ("space-2", message.space_id);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-profile"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSpaceProfile, message.type);
  EXPECT_EQ("space-2", message.space_id);
  EXPECT_EQ("Profile 1", message.profile_id);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "archive-after"), &message));
  EXPECT_EQ(SettingsMessage::Type::kArchiveAfter, message.type);
  EXPECT_EQ("Profile 1", message.profile_id);
  EXPECT_EQ("4320", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "pin-scope"), &message));
  EXPECT_EQ(SettingsMessage::Type::kPinScope, message.type);
  EXPECT_EQ("space", message.text);
  EXPECT_EQ("space-2", message.space_id);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "profile-delete"), &message));
  EXPECT_EQ(SettingsMessage::Type::kDeleteProfile, message.type);
  EXPECT_EQ("Profile 1", message.profile_id);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-icon"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSpaceIcon, message.type);
  EXPECT_EQ("s2", message.space_id);
  EXPECT_EQ("phi:phi-icon-camera", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "space-theme"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSpaceTheme, message.type);
  EXPECT_EQ("s2", message.space_id);
  EXPECT_EQ("coral", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "double-click-close"), &message));
  EXPECT_EQ(SettingsMessage::Type::kDoubleClickClose, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "group-tabs-from-links"), &message));
  EXPECT_EQ(SettingsMessage::Type::kGroupTabsFromLinks, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "restore-last-session"), &message));
  EXPECT_EQ(SettingsMessage::Type::kRestoreLastSession, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "new-tabs-at-top"), &message));
  EXPECT_EQ(SettingsMessage::Type::kNewTabsAtTop, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "layout-mode"), &message));
  EXPECT_EQ(SettingsMessage::Type::kLayoutMode, message.type);
  EXPECT_EQ("balanced", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "always-show-url-path"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAlwaysShowUrlPath, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "open-tab-indicators"), &message));
  EXPECT_EQ(SettingsMessage::Type::kOpenTabIndicators, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "unloaded-tab-indicators"), &message));
  EXPECT_EQ(SettingsMessage::Type::kUnloadedTabIndicators, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "keep-pinned-tabs-loaded"), &message));
  EXPECT_EQ(SettingsMessage::Type::kKeepPinnedTabsLoaded, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "auto-picture-in-picture"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAutoPictureInPicture, message.type);
  EXPECT_EQ("off", message.text);
  // The Peek settings.
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "peek-view"), &message));
  EXPECT_EQ(SettingsMessage::Type::kPeekView, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "peek-panel-size"), &message));
  EXPECT_EQ(SettingsMessage::Type::kPeekPanelSize, message.type);
  EXPECT_EQ("medium", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "peek-auto"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAutoPeekView, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "peek-auto-same-site"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAutoPeekSameSite, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "unstyled-operating-page"), &message));
  EXPECT_EQ(SettingsMessage::Type::kUnstyledOperatingPage, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "user-space-operations"), &message));
  EXPECT_EQ(SettingsMessage::Type::kUserSpaceOperations, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "appearance"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAppearance, message.type);
  EXPECT_EQ("dark", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "developer-mode"), &message));
  EXPECT_EQ(SettingsMessage::Type::kDeveloperMode, message.type);
  EXPECT_EQ("on", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "agent-access"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAgentAccess, message.type);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "agent-profile"), &message));
  EXPECT_EQ(SettingsMessage::Type::kAgentProfile, message.type);
  EXPECT_EQ("Profile 1", message.profile_id);
  EXPECT_EQ("off", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "skill-install"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSkillInstall, message.type);
  EXPECT_EQ("claude", message.text);
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "skill-answer"), &message));
  EXPECT_EQ(SettingsMessage::Type::kSkillAnswer, message.type);
  EXPECT_EQ("replace", message.text);
  const std::pair<const char*, SettingsMessage::Type> kSync[] = {
      {"sync-pane-show", SettingsMessage::Type::kSyncPaneShow},
      {"sync-pane-hide", SettingsMessage::Type::kSyncPaneHide},
      {"sync-now", SettingsMessage::Type::kSyncNow},
      {"sync-set-up", SettingsMessage::Type::kSyncSetUp},
      {"sync-sign-in", SettingsMessage::Type::kSyncSignIn},
      {"sync-key-retry", SettingsMessage::Type::kSyncKeyRetry},
      {"sync-remove-this-device", SettingsMessage::Type::kSyncRemoveThisDevice},
      {"sync-reset", SettingsMessage::Type::kSyncReset},
      {"sync-set-up-again", SettingsMessage::Type::kSyncSetUpAgain},
      {"sync-cleanup-retry", SettingsMessage::Type::kSyncCleanupRetry},
      {"sync-setup-begin", SettingsMessage::Type::kSyncSetupBegin},
      {"sync-setup-code-saved", SettingsMessage::Type::kSyncSetupCodeSaved},
      {"sync-setup-show-again", SettingsMessage::Type::kSyncSetupShowAgain},
      {"sync-setup-confirm", SettingsMessage::Type::kSyncSetupConfirm},
      {"sync-setup-retry", SettingsMessage::Type::kSyncSetupRetry},
      {"sync-setup-cancel", SettingsMessage::Type::kSyncSetupCancel},
      {"sync-setup-done", SettingsMessage::Type::kSyncSetupDone},
  };
  for (const auto& [name, type] : kSync) {
    SCOPED_TRACE(name);
    ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", name),
                                     &message));
    EXPECT_EQ(type, message.type);
  }
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-setup-confirm"), &message));
  EXPECT_EQ("TYPED-CODE-1", message.code);
  // The join and the decisions on other devices' requests.
  const std::pair<const char*, SettingsMessage::Type> kJoin[] = {
      {"sync-join-request-approval",
       SettingsMessage::Type::kSyncSetupRequestApproval},
      {"sync-join-choose-code", SettingsMessage::Type::kSyncSetupChooseCode},
      {"sync-join-use-code", SettingsMessage::Type::kSyncSetupUseCode},
  };
  for (const auto& [name, type] : kJoin) {
    SCOPED_TRACE(name);
    ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", name),
                                     &message));
    EXPECT_EQ(type, message.type);
  }
  SettingsMessage join;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-join"), &join));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupJoin, join.type);
  EXPECT_EQ("TYPED-JOIN-1", join.code);
  SettingsMessage approve;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-request-approve"), &approve));
  EXPECT_EQ(SettingsMessage::Type::kSyncRequestApprove, approve.type);
  EXPECT_EQ("req-1", approve.request_id);
  EXPECT_EQ("7K2M-QX9P", approve.verification_code);
  SettingsMessage deny;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-request-deny"), &deny));
  EXPECT_EQ(SettingsMessage::Type::kSyncRequestDeny, deny.type);
  EXPECT_EQ("req-1", deny.request_id);
  // The answers to a request to start over carry
  // the join row's id (and Approve the code the step showed).
  SettingsMessage start_over_approve;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-start-over-approve"),
      &start_over_approve));
  EXPECT_EQ(SettingsMessage::Type::kSyncStartOverApprove,
            start_over_approve.type);
  EXPECT_EQ("join-1", start_over_approve.request_id);
  EXPECT_EQ("7K2M-QX9P", start_over_approve.verification_code);
  SettingsMessage start_over_decline;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-start-over-decline"),
      &start_over_decline));
  EXPECT_EQ(SettingsMessage::Type::kSyncStartOverDecline,
            start_over_decline.type);
  EXPECT_EQ("join-1", start_over_decline.request_id);
  // The pairing pages.
  const std::pair<const char*, SettingsMessage::Type> kPairing[] = {
      {"sync-setup-pairing-continue",
       SettingsMessage::Type::kSyncSetupPairingContinue},
      {"sync-setup-pairing-back", SettingsMessage::Type::kSyncSetupPairingBack},
      {"sync-setup-finish", SettingsMessage::Type::kSyncSetupFinish},
      // The replace pages.
      {"sync-setup-merge", SettingsMessage::Type::kSyncSetupMerge},
      {"sync-setup-use-account", SettingsMessage::Type::kSyncSetupUseAccount},
      {"sync-setup-back-to-method",
       SettingsMessage::Type::kSyncSetupBackToMethod},
      {"sync-setup-replace", SettingsMessage::Type::kSyncSetupReplace},
      {"sync-setup-replace-retry",
       SettingsMessage::Type::kSyncSetupReplaceRetry},
      // Starting sync over.
      {"sync-setup-start-over", SettingsMessage::Type::kSyncSetupStartOver},
      {"sync-setup-start-over-back",
       SettingsMessage::Type::kSyncSetupStartOverBack},
      {"sync-setup-start-over-again",
       SettingsMessage::Type::kSyncSetupStartOverAgain},
      {"sync-setup-start-over-continue",
       SettingsMessage::Type::kSyncSetupStartOverContinue},
      {"sync-setup-start-over-sign-in-cancel",
       SettingsMessage::Type::kSyncSetupStartOverSignInCancel},
      {"sync-setup-start-over-cancel-request",
       SettingsMessage::Type::kSyncSetupStartOverCancelRequest},
      {"sync-setup-start-over-finish",
       SettingsMessage::Type::kSyncSetupStartOverFinish},
      {"sync-start-over-answer-seen",
       SettingsMessage::Type::kSyncStartOverAnswerSeen},
      {"sync-open-account-page", SettingsMessage::Type::kSyncOpenAccountPage},
  };
  for (const auto& [name, type] : kPairing) {
    SCOPED_TRACE(name);
    ASSERT_TRUE(ParseSettingsMessage(LoadCompact("settings-to-client", name),
                                     &message));
    EXPECT_EQ(type, message.type);
  }
  SettingsMessage profile;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-setup-choose-profile"),
      &profile));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseProfile, profile.type);
  EXPECT_EQ("Profile 1", profile.profile_id);
  EXPECT_EQ("acct-work", profile.account_profile);
  EXPECT_FALSE(profile.as_new);
  SettingsMessage account;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-setup-choose-account-profile"),
      &account));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseAccountProfile,
            account.type);
  EXPECT_EQ("acct-school", account.account_profile);
  EXPECT_EQ("adopt", account.text);
  EXPECT_EQ("Profile 2", account.adopted_by);
  SettingsMessage space;
  ASSERT_TRUE(ParseSettingsMessage(
      LoadCompact("settings-to-client", "sync-setup-choose-space"), &space));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseSpace, space.type);
  EXPECT_EQ("space-n", space.space_id);
  EXPECT_TRUE(space.as_new);
  EXPECT_EQ("", space.account_space);
}

// ---- Peek backdrop ---------------------------------------------------------

TEST(PeekFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ((std::set<std::string>{"layout"}), FixtureNames("client-to-peek"));
  EXPECT_EQ((std::set<std::string>{"close", "focus_card", "open_split",
                                   "open_tab", "outside"}),
            FixtureNames("peek-to-client"));
}

TEST(PeekFixturesTest, TheLayoutIsTheFixture) {
  PeekLayout layout;
  layout.card = {40, 0, 888, 700};
  layout.strip = {928, 0, 48, 700};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-peek", "layout"),
                     MakePeekLayoutMessage(layout, PeekSize::kLarge, "mist")));
}

TEST(PeekFixturesTest, ThePageFixturesAreRead) {
  const std::pair<const char*, PeekPageMessage::Type> kCases[] = {
      {"outside", PeekPageMessage::Type::kOutside},
      {"close", PeekPageMessage::Type::kClose},
      {"open_tab", PeekPageMessage::Type::kOpenAsTab},
      {"open_split", PeekPageMessage::Type::kOpenAsSplit},
      {"focus_card", PeekPageMessage::Type::kFocusCard},
  };
  for (const auto& [name, type] : kCases) {
    PeekPageMessage message;
    message.type = type == PeekPageMessage::Type::kOutside
                       ? PeekPageMessage::Type::kClose
                       : PeekPageMessage::Type::kOutside;
    ASSERT_TRUE(
        ParsePeekPageMessage(LoadCompact("peek-to-client", name), &message))
        << name;
    EXPECT_EQ(message.type, type) << name;
  }
  PeekPageMessage message;
  EXPECT_FALSE(
      ParsePeekPageMessage(R"({"v":2,"type":"peek_close"})", &message));
  EXPECT_FALSE(ParsePeekPageMessage(R"({"v":1,"type":"peek_shut"})", &message));
  EXPECT_FALSE(ParsePeekPageMessage(R"({"v":1,"type":"peek_close")", &message));
}

// ---- About window ----------------------------------------------------------

TEST(AboutFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ((std::set<std::string>{"state"}), FixtureNames("client-to-about"));
  EXPECT_EQ((std::set<std::string>{"close", "open"}),
            FixtureNames("about-to-client"));
}

TEST(AboutFixturesTest, TheStateIsTheFixture) {
  AboutView view;
  view.name = "Phi";
  view.version = "0.0.5";
  view.build = "0";
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-about", "state"), MakeAboutState(view)));
}

TEST(AboutFixturesTest, ThePageFixturesAreRead) {
  AboutMessage message;
  ASSERT_TRUE(
      ParseAboutMessage(LoadCompact("about-to-client", "close"), &message));
  EXPECT_EQ(AboutMessage::Type::kClose, message.type);
  ASSERT_TRUE(
      ParseAboutMessage(LoadCompact("about-to-client", "open"), &message));
  EXPECT_EQ(AboutMessage::Type::kOpenLink, message.type);
  EXPECT_EQ("source", message.text);
}

// ---- History page -------------------------------------------------------

TEST(HistoryFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ((std::set<std::string>{"archive-changed", "archive-confirmed",
                                   "archive-deleted", "archive-reply",
                                   "archive-restored", "changed", "cleared",
                                   "confirmed", "deleted", "existing", "icons",
                                   "opened", "profile", "reply", "subpage"}),
            FixtureNames("client-to-history"));
  EXPECT_EQ(
      (std::set<std::string>{"archive-confirm-delete", "archive-delete",
                             "archive-query", "archive-restore", "around",
                             "clear", "confirm_delete", "delete", "existing",
                             "open-here", "open-tabs", "open-window", "query"}),
      FixtureNames("history-to-client"));
}

TEST(HistoryFixturesTest, ThePageFixturesAreRead) {
  const auto query =
      ParseHistoryPageRequest(LoadCompact("history-to-client", "query"));
  ASSERT_TRUE(query.has_value());
  const HistoryPageRequest read_query = query.value_or(HistoryPageRequest{});
  EXPECT_EQ(7, read_query.id);
  EXPECT_EQ("visits", read_query.kind);
  EXPECT_EQ("cat", read_query.keyword);
  const auto around =
      ParseHistoryPageRequest(LoadCompact("history-to-client", "around"));
  ASSERT_TRUE(around.has_value());
  const HistoryPageRequest read_around = around.value_or(HistoryPageRequest{});
  EXPECT_EQ("context", read_around.kind);
  EXPECT_EQ("9", read_around.anchor);
  EXPECT_TRUE(read_around.older);
}

class FixtureHistoryBackend final : public HistoryBackend {
 public:
  int64_t QueryHistory(const std::string&, const std::string&) override {
    return 1;
  }
  void CancelHistoryRequest(const std::string&, int64_t) override {}
  std::string NormalizeHistoryHost(const std::string&) override { return ""; }
  int64_t DeleteHistoryVisits(const std::string&,
                              const std::string& ids) override {
    last_ids = ids;
    return 1;
  }
  int64_t ExistingHistoryVisits(const std::string&,
                                const std::string& ids) override {
    last_ids = ids;
    return 1;
  }
  int64_t ClearHistoryData(const std::string&,
                           int period,
                           bool include_site_data) override {
    last_clear = {period, include_site_data};
    return 1;
  }
  std::string last_ids;
  std::pair<int, bool> last_clear{-1, false};
};

TEST(HistoryFixturesTest, TheClientMessagesAreTheFixtures) {
  FixtureHistoryBackend backend;
  HistoryPages pages(&backend);
  std::vector<std::string> posts;
  pages.AddPage(1, "Default", false,
                [&posts](const std::string& json) { posts.push_back(json); });
  pages.OnPageReady(1);
  pages.OnIconsReady(1);
  pages.OnHistoryChanged("Default", 0);
  pages.OnPageMessage(1, LoadCompact("history-to-client", "query"));
  const std::string reply = LoadCompact("client-to-history", "reply");
  const std::string result_key = "\"result\":";
  const size_t result = reply.find(result_key) + result_key.size();
  pages.OnHistoryReply(1, 0,
                       reply.substr(result, reply.size() - result - 1).c_str());
  ASSERT_EQ(4u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "profile"), posts[0]));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "icons"), posts[1]));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "changed"), posts[2]));
  EXPECT_TRUE(JsonEq(reply, posts[3]));
}

// The delete, the existing check and the confirmation.
TEST(HistoryFixturesTest, TheDeleteFixturesAreReadAndAnswered) {
  const auto confirm = ParseHistoryPageRequest(
      LoadCompact("history-to-client", "confirm_delete"));
  ASSERT_TRUE(confirm.has_value());
  EXPECT_EQ("confirm", confirm.value_or(HistoryPageRequest{}).kind);
  EXPECT_EQ(3, confirm.value_or(HistoryPageRequest{}).count);

  FixtureHistoryBackend backend;
  HistoryPages pages(&backend);
  std::vector<std::string> posts;
  pages.AddPage(
      1, "Default", false,
      [&posts](const std::string& json) { posts.push_back(json); },
      [&pages](int, int64_t request) {
        pages.OnDeleteConfirmed(1, request, true);
      });
  pages.OnPageMessage(1, LoadCompact("history-to-client", "confirm_delete"));
  ASSERT_EQ(1u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "confirmed"), posts[0]));

  const auto answer = [&](const char* request, const char* reply_name) {
    pages.OnPageMessage(1, LoadCompact("history-to-client", request));
    const std::string reply = LoadCompact("client-to-history", reply_name);
    const std::string result_key = "\"result\":";
    const size_t result = reply.find(result_key) + result_key.size();
    pages.OnHistoryReply(
        1, 0, reply.substr(result, reply.size() - result - 1).c_str());
    EXPECT_TRUE(JsonEq(reply, posts.back()));
  };
  answer("delete", "deleted");
  EXPECT_EQ(R"(["9","12","13"])", backend.last_ids);
  answer("existing", "existing");
  EXPECT_EQ(R"(["12"])", backend.last_ids);
}

// Clear History.
TEST(HistoryFixturesTest, TheClearFixturesAreReadAndAnswered) {
  FixtureHistoryBackend backend;
  HistoryPages pages(&backend);
  std::vector<std::string> posts;
  pages.AddPage(1, "Default", false,
                [&posts](const std::string& json) { posts.push_back(json); });
  pages.OnPageMessage(1, LoadCompact("history-to-client", "clear"));
  EXPECT_EQ((std::pair<int, bool>{1, true}), backend.last_clear);
  pages.OnHistoryReply(1, 0, "");
  ASSERT_EQ(1u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "cleared"), posts[0]));
}

// Opening visits: both requests are read and opened, and the
// answer to the new tabs is the fixture.
TEST(HistoryFixturesTest, TheOpenFixturesAreReadAndAnswered) {
  FixtureHistoryBackend backend;
  HistoryPages pages(&backend);
  std::vector<std::string> posts;
  std::vector<std::string> here;
  std::vector<size_t> asked;
  HistoryPages::Opener opener;
  opener.here = [&here](const std::string& url) { here.push_back(url); };
  opener.tabs = [&asked](const std::vector<HistoryOpenPage>& open) {
    asked.push_back(open.size());
    return std::vector<int>{0, 2};
  };
  pages.AddPage(
      1, "Default", false,
      [&posts](const std::string& json) { posts.push_back(json); }, nullptr,
      opener);
  pages.OnPageMessage(1, LoadCompact("history-to-client", "open-here"));
  EXPECT_EQ(std::vector<std::string>{"http://127.0.0.1:8000/a.html"}, here);
  EXPECT_TRUE(posts.empty());
  pages.OnPageMessage(1, LoadCompact("history-to-client", "open-tabs"));
  EXPECT_EQ(std::vector<size_t>{3}, asked);
  ASSERT_EQ(1u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "opened"), posts[0]));
}

// Open in New Window: the request is read, the URLs go to the
// host in order, and nothing is answered.
TEST(HistoryFixturesTest, TheOpenWindowFixtureIsRead) {
  FixtureHistoryBackend backend;
  HistoryPages pages(&backend);
  std::vector<std::string> posts;
  std::vector<std::vector<std::string>> windows;
  HistoryPages::Opener opener;
  opener.window = [&windows](const std::vector<std::string>& urls) {
    windows.push_back(urls);
  };
  pages.AddPage(
      1, "Default", false,
      [&posts](const std::string& json) { posts.push_back(json); }, nullptr,
      opener);
  pages.OnPageMessage(1, LoadCompact("history-to-client", "open-window"));
  ASSERT_EQ(1u, windows.size());
  EXPECT_EQ((std::vector<std::string>{"http://127.0.0.1:8000/a.html",
                                      "file:///tmp/b.html"}),
            windows[0]);
  EXPECT_TRUE(posts.empty());
}

// Archived Tabs: the page's query is read, and the client's
// messages are the fixtures.
TEST(HistoryFixturesTest, TheArchiveQueryIsRead) {
  const auto query = ParseArchivePageRequest(
      LoadCompact("history-to-client", "archive-query"));
  ASSERT_TRUE(query.has_value());
  const ArchivePageRequest read = query.value_or(ArchivePageRequest{});
  EXPECT_EQ(4, read.id);
  EXPECT_EQ("left", read.keyword);
  EXPECT_EQ("S1", read.source);
  EXPECT_EQ(1900000000, read.end);
}

TEST(HistoryFixturesTest, TheArchiveReplyIsTheFixture) {
  ArchiveResult result;
  ArchiveItem item;
  item.id = "A1";
  item.time = 1800000060.5;
  item.members = {{"Left", "http://127.0.0.1/l"},
                  {"Right", "http://127.0.0.1/r"}};
  item.space_id = "S1";
  item.space_name = "Work (Deleted)";
  item.space_available = false;
  item.layout = "vertical";
  result.items.push_back(item);
  result.sources.push_back({"S1", "Work (Deleted)"});
  result.restore_spaces = {{"S3", "Home"}, {"S2", "Travel"}};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "archive-reply"),
                     ArchiveReplyJson(4, 0, &result, false)));
}

// No store; a restore is answered `answer` at once (unavailable unless a
// fixture asks for another).
class FixtureArchivePort final : public ArchivePagesPort {
 public:
  TabArchiveStore* Store() override { return nullptr; }
  std::set<std::string> ClosingRecordIds() override { return {}; }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string&) override {
    return std::nullopt;
  }
  void Restore(const std::vector<std::string>&,
               const std::string&,
               std::function<void(const ArchiveRestoreResult&)> done) override {
    done(answer);
  }

  ArchiveRestoreResult answer{ArchiveRestoreError::kUnavailable, {}};
};

TEST(HistoryFixturesTest, TheSubpageAndChangedMessagesAreTheFixtures) {
  FixtureArchivePort port;
  ArchivePages pages(port);
  std::vector<std::string> posts;
  pages.AddPage(1, "Default", false,
                [&posts](const std::string& json) { posts.push_back(json); });
  pages.SetPageSubpage(1, true);
  pages.OnPageReady(1);
  pages.OnArchivesChanged();
  ASSERT_EQ(2u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "subpage"), posts[0]));
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-history", "archive-changed"), posts[1]));
}

// The delete of archived tabs and its confirmation.
TEST(HistoryFixturesTest, TheArchiveDeleteFixturesAreReadAndAnswered) {
  const auto remove = ParseArchivePageRequest(
      LoadCompact("history-to-client", "archive-delete"));
  ASSERT_TRUE(remove.has_value());
  const ArchivePageRequest read = remove.value_or(ArchivePageRequest{});
  EXPECT_EQ(ArchivePageRequest::Kind::kDelete, read.kind);
  EXPECT_EQ((std::vector<std::string>{"A1", "A2"}), read.ids);

  FixtureArchivePort port;
  ArchivePages pages(port);
  std::vector<std::string> posts;
  pages.AddPage(
      1, "Default", false,
      [&posts](const std::string& json) { posts.push_back(json); },
      [&pages](int, int64_t request) {
        pages.OnDeleteConfirmed(1, request, true);
      });
  pages.OnPageMessage(
      1, LoadCompact("history-to-client", "archive-confirm-delete"));
  ASSERT_EQ(1u, posts.size());
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-history", "archive-confirmed"), posts[0]));

  ArchiveDeletion deletion;
  deletion.deleted = {"A1"};
  deletion.already_gone = {"A2"};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "archive-deleted"),
                     ArchiveDeletedJson(5, 0, &deletion)));
}

// The page's restore reaches the port; the port's answer is the fixture.
TEST(HistoryFixturesTest, TheArchiveRestoreFixturesAreReadAndAnswered) {
  const auto restore = ParseArchivePageRequest(
      LoadCompact("history-to-client", "archive-restore"));
  ASSERT_TRUE(restore.has_value());
  const ArchivePageRequest read = restore.value_or(ArchivePageRequest{});
  EXPECT_EQ(ArchivePageRequest::Kind::kRestore, read.kind);
  EXPECT_EQ((std::vector<std::string>{"A1", "A2"}), read.ids);
  EXPECT_EQ("S3", read.space);

  EXPECT_TRUE(JsonEq(LoadCompact("client-to-history", "archive-restored"),
                     ArchiveRestoredJson(6, "none", {"A1"})));
}

// ---- Downloads page -------------------------------------------------------

TEST(DownloadsFixturesTest, TheFixturesAreTheOnesThisTestKnows) {
  EXPECT_EQ(
      (std::set<std::string>{"event", "event-removed", "profiles", "reply"}),
      FixtureNames("client-to-downloads"));
  EXPECT_EQ((std::set<std::string>{"action", "query"}),
            FixtureNames("downloads-to-client"));
}

TEST(DownloadsFixturesTest, ThePageFixturesAreRead) {
  const auto query =
      ParseDownloadsPageMessage(LoadCompact("downloads-to-client", "query"));
  ASSERT_TRUE(query.has_value());
  const DownloadsPageMessage read_query =
      query.value_or(DownloadsPageMessage{});
  EXPECT_EQ(DownloadsPageMessage::Type::kQuery, read_query.type);
  EXPECT_EQ(3, read_query.request);
  EXPECT_EQ((std::vector<std::string>{"Default", "Profile 2"}),
            read_query.profile_ids);
  const auto action =
      ParseDownloadsPageMessage(LoadCompact("downloads-to-client", "action"));
  ASSERT_TRUE(action.has_value());
  const DownloadsPageMessage read_action =
      action.value_or(DownloadsPageMessage{});
  EXPECT_EQ(DownloadsPageMessage::Type::kAction, read_action.type);
  EXPECT_EQ("Default", read_action.profile_id);
  EXPECT_EQ("g1", read_action.guid);
  EXPECT_EQ("validate-insecure", read_action.action);
}

class FixtureDownloadsBackend final : public ProfileDownloadsBackend {
 public:
  int64_t Query(const std::string&) override { return 1; }
  bool Act(const std::string&,
           const std::string&,
           const std::string&) override {
    return true;
  }
  std::vector<DownloadsProfile> Profiles() override {
    return {{"Default", "Person 1"}, {"Profile 2", "Work"}};
  }
};

// The item of a fixture message, as the framework would hand it over.
std::string FixtureMember(const std::string& message,
                          const std::string& key,
                          const std::string& next) {
  const std::string from = "\"" + key + "\":";
  const size_t begin = message.find(from) + from.size();
  return message.substr(begin, message.find(next, begin) - begin);
}

TEST(DownloadsFixturesTest, TheClientMessagesAreTheFixtures) {
  FixtureDownloadsBackend backend;
  DownloadsPages pages(
      &backend,
      [](const std::function<void()>& work, const std::function<void()>& done) {
        work();
        done();
      },
      [](const std::string&) { return true; });
  std::vector<std::string> posts;
  pages.AddPage(1, false,
                [&posts](const std::string& json) { posts.push_back(json); });
  pages.OnPageReady(1);
  pages.OnPageMessage(1, LoadCompact("downloads-to-client", "query"));
  const std::string reply = LoadCompact("client-to-downloads", "reply");
  pages.OnProfileDownloadsReply(
      1, FixtureMember(reply, "items", ",\"failed\"").c_str(),
      FixtureMember(reply, "failed", "}").c_str());
  const std::string event = LoadCompact("client-to-downloads", "event");
  pages.OnProfileDownloadEvent(
      "Default", "g1", 1,
      event
          .substr(event.find("\"item\":") + 7,
                  event.size() - event.find("\"item\":") - 8)
          .c_str());
  pages.OnProfileDownloadEvent("Default", "g1", 7, "");
  ASSERT_EQ(4u, posts.size());
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-downloads", "profiles"), posts[0]));
  EXPECT_TRUE(JsonEq(reply, posts[1]));
  EXPECT_TRUE(JsonEq(event, posts[2]));
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-downloads", "event-removed"), posts[3]));
}

// The extensions menu button and its popup.
TEST(ProtocolFixturesTest, ExtensionsMenuMessagesAreRead) {
  PageAction action = ReadAction("extensions_menu");
  EXPECT_EQ(PageActionKind::kExtensionsMenu, action.kind);
  EXPECT_EQ(228, action.x);
  EXPECT_EQ(52, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(1000, action.view_width);
  EXPECT_EQ(700, action.view_height);
  action = ReadAction("extensions_press");
  EXPECT_EQ(PageActionKind::kExtensionsPress, action.kind);
  EXPECT_TRUE(action.left);
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"extensions_menu\",\"x\":12,\"y\":52}", &action));
}

// A pinned icon's left click, right press, and the
// extensions menu button's box with whether the row shows it.
TEST(ProtocolFixturesTest, TheExtensionPressFixturesAreRead) {
  PageAction action;
  ASSERT_TRUE(ParsePageAction(LoadCompact("page-to-client", "extension_action"),
                              &action));
  EXPECT_EQ(PageActionKind::kExtensionAction, action.kind);
  EXPECT_EQ(std::string(32, 'a'), action.extension);
  EXPECT_EQ(180, action.x);
  EXPECT_EQ(52, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  EXPECT_EQ(180, action.menu_x);
  EXPECT_EQ(76, action.menu_y);
  ASSERT_TRUE(ParsePageAction(
      LoadCompact("page-to-client", "extension_context"), &action));
  EXPECT_EQ(PageActionKind::kExtensionContext, action.kind);
  EXPECT_EQ(std::string(32, 'a'), action.extension);
  EXPECT_EQ(180, action.x);
  EXPECT_EQ(76, action.y);
  ASSERT_TRUE(ParsePageAction(
      LoadCompact("page-to-client", "extensions_button"), &action));
  EXPECT_EQ(PageActionKind::kExtensionsButton, action.kind);
  EXPECT_EQ(228, action.x);
  EXPECT_EQ(52, action.y);
  EXPECT_EQ(24, action.width);
  EXPECT_EQ(24, action.height);
  // What each needs: no id, no menu point, no box.
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"extension_action\",\"extension\":\"\",\"x\":1,"
      "\"y\":1,\"width\":1,\"height\":1,\"menu_x\":1,\"menu_y\":1}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"extension_action\",\"extension\":\"e\",\"x\":1,"
      "\"y\":1,\"width\":1,\"height\":1}",
      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"extension_context\",\"x\":1,\"y\":1}", &action));
  EXPECT_FALSE(
      ParsePageAction("{\"v\":1,\"type\":\"extensions_button\",\"x\":1,\"y\":1,"
                      "\"width\":1}",
                      &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"app_menu\",\"x\":1,\"y\":1}", &action));
  EXPECT_FALSE(ParsePageAction(
      "{\"v\":1,\"type\":\"site_menu\",\"x\":1,\"y\":1}", &action));
}

TEST(OverlayFixturesTest, ACellsPressesAreRead) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "extension-action"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kExtensionAction, message.type);
  EXPECT_EQ(14, message.id);
  EXPECT_EQ(std::string(32, 'a'), message.name);
  EXPECT_EQ(130, message.x);
  EXPECT_EQ(120, message.y);
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "extension-context"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kExtensionContext, message.type);
  EXPECT_EQ(130, message.x);
  EXPECT_EQ(120, message.y);
  EXPECT_FALSE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"extension_action\",\"id\":14,\"extension\":\"x\"}",
      &message));
  EXPECT_FALSE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"extension_context\",\"id\":14,\"x\":1,\"y\":1}",
      &message));
}

TEST(OverlayFixturesTest, AnExtensionPinIsRead) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "extension-pin"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kExtensionPin, message.type);
  EXPECT_EQ(14, message.id);
  EXPECT_EQ(std::string(32, 'a'), message.name);
  EXPECT_TRUE(message.pinned);
  ASSERT_TRUE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"extension_pin\",\"id\":14,\"extension\":\"x\","
      "\"pinned\":false}",
      &message));
  EXPECT_FALSE(message.pinned);
  // Both members are needed: an absent state is no state.
  EXPECT_FALSE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"extension_pin\",\"id\":14,\"extension\":\"x\"}",
      &message));
  EXPECT_FALSE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"extension_pin\",\"id\":14,\"pinned\":true}",
      &message));
}

TEST(OverlayFixturesTest, TheExtensionsPopupIsTheFixture) {
  ExtensionItem alpha;
  alpha.id = std::string(32, 'a');
  alpha.name = "Alpha";
  alpha.pinned = true;
  alpha.pinned_index = 0;
  alpha.badge_text = "7";
  alpha.badge_background = "#FFFF0000";
  alpha.badge_text_color = "#FF202124";
  alpha.icon = "/exticon/1/" + alpha.id + "/12345.png";
  ExtensionsPanelSpec panel;
  panel.x = 119;
  panel.y = 78;
  panel.max_height = 614;
  panel.items_json = ExtensionItemsJson({alpha});
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-extensions"),
                     MakeOverlayOpenExtensions(14, panel), {"json"}));
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "extensions-list"),
                     MakeOverlayExtensionsList(14, panel.items_json),
                     {"json"}));
}

TEST(OverlayFixturesTest, TheWebsiteSectionIsTheFixtures) {
  ExtensionsPanelSpec panel;
  panel.x = 119;
  panel.y = 78;
  panel.max_height = 614;
  panel.site = "insecure";
  panel.certificate = "invalid";
  panel.content_blocking = "on";
  ExtensionItem alpha;
  alpha.id = std::string(32, 'a');
  alpha.name = "Alpha";
  alpha.pinned = true;
  alpha.pinned_index = 0;
  alpha.badge_text = "7";
  alpha.badge_background = "#FFFF0000";
  alpha.badge_text_color = "#FF202124";
  alpha.icon = "/exticon/1/" + alpha.id + "/12345.png";
  panel.items_json = ExtensionItemsJson({alpha});
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-overlay", "open-extensions-site"),
                     MakeOverlayOpenExtensions(14, panel), {"json"}));
  EXPECT_TRUE(
      JsonEq(LoadCompact("client-to-overlay", "extensions-site"),
             MakeOverlayExtensionsSite(14, "insecure", "invalid", "on")));
}

TEST(OverlayFixturesTest, ThePressOnTheSettingsRowIsRead) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "site-settings"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kSiteSettings, message.type);
  EXPECT_EQ(14, message.id);
  EXPECT_EQ(250, message.x);
  EXPECT_EQ(140, message.y);
  // The point is needed: no point is no press.
  EXPECT_FALSE(ParseOverlayPageMessage(
      "{\"v\":1,\"type\":\"site_settings\",\"id\":14,\"x\":1}", &message));
}

TEST(OverlayFixturesTest, ThePressOnTheCertificateRowIsRead) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "site-certificate"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kSiteCertificate, message.type);
  EXPECT_EQ(14, message.id);
}

TEST(OverlayFixturesTest, ThePressOnTheContentBlockingRowIsRead) {
  OverlayPageMessage message;
  ASSERT_TRUE(ParseOverlayPageMessage(
      LoadCompact("overlay-to-client", "site-content-blocking"), &message));
  EXPECT_EQ(OverlayPageMessage::Type::kSiteContentBlocking, message.type);
  EXPECT_EQ(14, message.id);
}

// A tab an agent drives carries "agent": true, on a tab row, a
// pinned cell (each pane of a pinned split its own) and a bookmark row
// (each bound pane its own); the member is left out otherwise.
TEST(ProtocolFixturesTest, TabsWithTheAgentMarkAreTheFixture) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {
      Tab(401, "Left", "https://example.com/left", true, false, false, false,
          false, 0),
      Tab(402, "Right", "https://example.com/right", false, false, false, false,
          false, 0),
      Tab(403, "Solo", "https://example.com/solo", false, false, false, false,
          false, 0),
  };
  state.tabs[0].split_id = "s-one";
  state.tabs[1].split_id = "s-one";
  state.tabs[1].agent = true;
  state.tabs[2].agent = true;
  TabSplit split;
  split.id = "s-one";
  split.tabs = {401, 402};
  state.splits = {split};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-tabs-agent"),
                     MakeStateMessage(state, StateSlices::kTabs)));
}

TEST(ProtocolFixturesTest, PinnedCellsWithTheAgentMarkAreTheFixture) {
  ShellState state;
  state.has_pinned = true;
  PinCell mail;
  mail.record.guid = "P-1";
  mail.record.title = "Mail";
  mail.record.url = "https://example.com/mail";
  mail.tab = 101;
  mail.tab_url = "https://example.com/mail";
  mail.agent = true;
  PinCell left;
  left.record.guid = "P-2";
  left.record.title = "Left";
  left.record.url = "https://example.com/left";
  left.record.unit = {"P-2", "P-3"};
  left.tab = 102;
  left.tab_url = "https://example.com/left";
  PinCell right;
  right.record.guid = "P-3";
  right.record.title = "Right";
  right.record.url = "https://example.com/right";
  right.record.unit = {"P-2", "P-3"};
  right.tab = 103;
  right.tab_url = "https://example.com/right";
  right.agent = true;
  state.pinned = {mail, left, right};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-pinned-agent"),
                     MakeStateMessage(state, StateSlices::kPinned)));
}

TEST(ProtocolFixturesTest, BookmarkRowsWithTheAgentMarkAreTheFixture) {
  ShellState state;
  state.has_bookmarks = true;
  state.bookmarks.shown = true;
  state.bookmarks.title = "Work";
  state.bookmarks.expanded = true;
  BookmarkRow docs;
  docs.node.guid = "B-1";
  docs.node.title = "Docs";
  docs.node.url = "https://example.com/docs";
  docs.tab = 101;
  docs.agent = true;
  BookmarkRow split;
  split.node.guid = "B-2";
  split.node.title = "Left";
  split.node.url = "https://example.com/left";
  split.node.panes = {{"https://example.com/right", "Right"}};
  split.tab = 102;
  split.pane_stored = {0};
  BookmarkPaneTab right;
  right.tab = 103;
  right.agent = true;
  split.pane_tabs = {right};
  state.bookmarks.rows = {docs, split};
  EXPECT_TRUE(JsonEq(LoadCompact("client-to-page", "state-bookmarks-agent"),
                     MakeStateMessage(state, StateSlices::kBookmarks)));
}

}  // namespace
}  // namespace phi_client
