// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_FEATURE_HOST_H_
#define CLIENT_TEST_FAKE_FEATURE_HOST_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/extension_list.h"
#include "client/footer_buttons.h"
#include "client/menu_command.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/profile_list.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/window_spaces.h"

namespace phi_client {

// The narrow host the feature modules are given, for their own tests:
// windows by shell id, each presenting a Browser (`presented`; a shell in it
// is a live Phi window), a real OverlayManager on the given port, and a
// record of every call out. The calls out can call back synchronously
// (`on_trigger`, and the fake tab backend's own hooks): a module under test
// must stand that.
class FakeFeatureHost : public ShellFeatureHost {
 public:
  explicit FakeFeatureHost(OverlayPort* port) : overlay_(port) {}

  bool HasWindow(phi_framework::ShellId shell) const override {
    return presented.count(shell) != 0;
  }
  int64_t PresentedBrowser(phi_framework::ShellId shell) const override {
    const auto it = presented.find(shell);
    return it == presented.end() ? 0 : it->second;
  }
  void PostToShellPage(phi_framework::ShellId shell,
                       const std::string& json) override {
    page_posts.push_back(std::to_string(shell) + " " + json);
  }
  OverlayManager& Overlay() override { return overlay_; }
  CommandHost* Commands() override { return &commands; }
  int64_t UnixNowMs() const override { return now_ms; }
  OverlayRect MoreButton(phi_framework::ShellId shell) const override {
    const auto it = more_buttons.find(shell);
    return it == more_buttons.end() ? OverlayRect() : it->second;
  }
  void SetMoreButton(phi_framework::ShellId shell,
                     const OverlayRect& box) override {
    more_buttons[shell] = box;
  }
  TabBackend* Tabs() override { return &tabs; }
  void SendStateSlice(phi_framework::ShellId shell,
                      StateSlices slice) override {
    slice_log.emplace_back(shell, slice);
    if (slice == StateSlices::kExtensions) {
      slices_sent.push_back(shell);
    }
    if (on_slice) {
      std::function<void(StateSlices)> once = std::move(on_slice);
      on_slice = nullptr;
      once(slice);
    }
  }
  void TriggerExtensionAction(phi_framework::ShellId shell,
                              int64_t browser,
                              const std::string& id,
                              const OverlayRect& anchor) override {
    triggers.push_back(std::to_string(shell) + " " + std::to_string(browser) +
                       " " + id);
    if (on_trigger) {
      std::function<void()> once = std::move(on_trigger);
      on_trigger = nullptr;
      once();
    }
  }
  void ShowExtensionContextMenu(phi_framework::ShellId shell,
                                int64_t browser,
                                const std::string& id,
                                int32_t x,
                                int32_t y,
                                uint64_t request) override {
    menus.push_back(request);
  }
  int64_t SteadyNowMs() const override { return now_ms; }
  SpaceRef PresentedSpace(phi_framework::ShellId shell) const override {
    const auto it = spaces.find(shell);
    return it == spaces.end() || !HasWindow(shell) ? SpaceRef() : it->second;
  }
  std::optional<std::string> CurrentSpaceTheme(
      phi_framework::ShellId shell) const override {
    const auto it = themes.find(shell);
    return it == themes.end() ? std::nullopt
                              : std::optional<std::string>(it->second);
  }
  std::string SpaceName(const std::string& space_id) const override {
    const auto it = space_names.find(space_id);
    return it == space_names.end() ? std::string() : it->second;
  }
  bool KeepsProfileData(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && keeps_no_data.count(shell) == 0;
  }
  // A window that keeps no data shows no pins either (no kind of window
  // keeps none and shows them).
  bool ShowsPinsAndBookmarks(phi_framework::ShellId shell) const override {
    return KeepsProfileData(shell) && shows_no_pins.count(shell) == 0;
  }
  std::vector<TabItem> RawTabs(phi_framework::ShellId shell) const override {
    const auto it = raw_tabs.find(shell);
    return it == raw_tabs.end() ? std::vector<TabItem>() : it->second;
  }
  std::vector<TabItem> NormalTabs(phi_framework::ShellId shell) const override {
    const auto it = normal_tabs.find(shell);
    return it == normal_tabs.end() ? std::vector<TabItem>() : it->second;
  }
  std::vector<TabSplit> Splits(phi_framework::ShellId shell) const override {
    const auto it = splits.find(shell);
    return it == splits.end() ? std::vector<TabSplit>() : it->second;
  }
  std::vector<TabGroup> Groups(phi_framework::ShellId shell) const override {
    const auto it = groups.find(shell);
    return it == groups.end() ? std::vector<TabGroup>() : it->second;
  }
  // The controller's new-tab path at the bottom (its default): the command
  // host's NewTab.
  void OpenUserNewTab(int64_t browser, const std::string& url) override {
    commands.NewTab(browser, url.c_str());
  }
  // What NewTabAnchor answers (0: the end of the strip).
  int32_t new_tab_anchor = 0;
  int32_t NewTabAnchor(int64_t) override { return new_tab_anchor; }
  void PlaceUserNewTabSince(int64_t browser,
                            const std::vector<TabItem>& before) override {
    placed_since.push_back(std::to_string(browser) + " " +
                           std::to_string(before.size()));
  }
  std::string OverviewGroup(phi_framework::ShellId shell) const override {
    const auto it = overview_groups.find(shell);
    return it == overview_groups.end() ? std::string() : it->second;
  }
  void CloseOverview(phi_framework::ShellId shell) override {
    overview_groups.erase(shell);
    group_calls.push_back("close_overview " + std::to_string(shell));
    if (on_close_overview) {
      on_close_overview();
    }
  }
  void NewTabInGroup(int64_t browser, const std::string& group) override {
    group_calls.push_back("new_in_group " + std::to_string(browser) + " " +
                          group);
  }
  void PutTabFirstInGroup(int64_t browser,
                          const std::string& group,
                          int32_t tab) override {
    group_calls.push_back("first_in_group " + std::to_string(browser) + " " +
                          group + " " + std::to_string(tab));
  }
  void CloseTabs(int64_t browser, const std::vector<int32_t>& ids) override {
    for (const int32_t id : ids) {
      closed_tabs.push_back(std::to_string(browser) + " " + std::to_string(id));
    }
  }
  bool MovePinnedTabHere(phi_framework::ShellId shell,
                         const std::string& guid) override {
    moved_pinned.push_back(std::to_string(shell) + " " + guid);
    return move_pinned_here;
  }
  void FocusShellPage(phi_framework::ShellId shell) override {
    focused.push_back(shell);
  }
  void PostTask(phi_framework::ShellTask task,
                void* context,
                int32_t delay_ms) override {
    tasks.push_back({task, context, delay_ms});
  }
  void RefreshAllTabs() override {
    ++refreshes;
    if (on_refresh) {
      on_refresh();
    }
  }
  phi_framework::ShellId ShellOfBrowser(int64_t browser) const override {
    const auto it = attached.find(browser);
    if (it != attached.end()) {
      return HasWindow(it->second) ? it->second : 0;
    }
    for (const auto& [shell, presenting] : presented) {
      if (presenting == browser) {
        return shell;
      }
    }
    return 0;
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    focused_content.push_back(shell);
  }
  FooterButtons ShownFooterButtons() const override { return footer_buttons; }
  LayoutMode CurrentLayoutMode() const override { return layout_mode; }
  bool AlwaysShowUrlPath() const override { return always_show_url_path; }
  void SetAlwaysShowUrlPath(bool always) override {
    always_show_url_path = always;
  }
  bool AgentLocked(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && agent_locked.count(shell) != 0;
  }
  bool TakesPartInSpaces(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && no_spaces.count(shell) == 0;
  }
  bool PresentsPlaceholder(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && placeholder.count(shell) != 0;
  }
  bool CanSplitWithNewTab(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && can_split.count(shell) != 0;
  }
  std::vector<TabItem> FocusedPinnedTabs(
      phi_framework::ShellId shell) const override {
    return HasWindow(shell) ? focused_pinned_tabs : std::vector<TabItem>();
  }
  bool ReaderViewOn(phi_framework::ShellId shell) const override {
    return HasWindow(shell) && reader_on.count(shell) != 0;
  }
  int64_t ShownPeek(phi_framework::ShellId shell) const override {
    const auto it = shown_peek.find(shell);
    return HasWindow(shell) && it != shown_peek.end() ? it->second : 0;
  }
  void CloseReaderForAddressBarNavigation(
      phi_framework::ShellId shell) override {
    // With the number of tab backend calls made before it, which tells the
    // order against the navigation.
    reader_closes.push_back(std::to_string(shell) + " " +
                            std::to_string(tabs.calls.size()));
    if (on_close_reader) {
      on_close_reader();
    }
  }
  std::vector<ExtensionItem> ExtensionsFor(phi_framework::ShellId shell,
                                           int64_t browser) const override {
    const auto it = extensions.find(browser);
    return it == extensions.end() || PresentedBrowser(shell) != browser
               ? std::vector<ExtensionItem>()
               : it->second;
  }
  std::string RecentVisitedPagesJson(int64_t browser) override {
    visited_reads.push_back(browser);
    if (on_visited_read) {
      std::function<void()> once = std::move(on_visited_read);
      on_visited_read = nullptr;
      once();
    }
    const auto it = visited_json.find(browser);
    return it == visited_json.end() ? "[]" : it->second;
  }
  std::vector<SpaceInfo> Spaces(phi_framework::ShellId) const override {
    return space_list;
  }
  SpaceRef CurrentSpace(phi_framework::ShellId shell) const override {
    const auto it = current_spaces.find(shell);
    return it == current_spaces.end() || !HasWindow(shell) ? SpaceRef()
                                                           : it->second;
  }
  std::vector<ProfileInfo> Profiles() const override { return profiles; }
  bool SpacesOn() const override { return spaces_on; }
  std::vector<BookmarkNode> BookmarkNodes(
      phi_framework::ShellId shell) override {
    const auto it = bookmark_nodes.find(shell);
    return it == bookmark_nodes.end() ? std::vector<BookmarkNode>()
                                      : it->second;
  }
  void SetSpaceIcon(const std::string& space_id,
                    const std::string& icon) override {
    space_icons.push_back(space_id + " " + icon);
  }
  void SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    space_themes.push_back(space_id + " " + theme);
  }
  void ShowDownloads(phi_framework::ShellId shell, int64_t browser) override {
    downloads_shown.emplace_back(shell, browser);
  }
  void RunMenuCommand(phi_framework::ShellId shell,
                      const MenuCommand& command) override {
    menu_commands.emplace_back(shell, command);
  }
  phi_framework::ShellId AgentHostShell() const override {
    return agent_host_shell;
  }
  void AgentSpacesChanged() override { ++agent_spaces_changed; }
  void AgentNotificationsChanged() override {}
  void AgentCursorMoved(const std::string& space_id,
                        double x,
                        double y) override {
    cursor_moves.push_back({space_id, x, y});
  }
  void AgentEffectPlayed(const std::string& space_id,
                         const AgentEffectSpec& effect) override {
    effects.emplace_back(space_id, effect);
  }
  void AgentRunStateChanged(bool settle) override {
    run_state_events.push_back(settle);
  }
  AutoviewMenuState AgentAutoviewMenu() const override { return autoview_menu; }

  // Runs the posted tasks, the ones they post too.
  void RunTasks() {
    while (!tasks.empty()) {
      const Task task = tasks.front();
      tasks.erase(tasks.begin());
      task.run(task.context);
    }
  }

  std::map<phi_framework::ShellId, int64_t> presented;
  std::map<phi_framework::ShellId, OverlayRect> more_buttons;
  std::vector<std::string> page_posts;
  // MovePinnedTabHere answers `move_pinned_here` and keeps its asks here.
  bool move_pinned_here = false;
  std::vector<std::string> moved_pinned;
  // PlaceUserNewTabSince calls: "<browser> <tabs before>".
  std::vector<std::string> placed_since;
  // The group whose overview a window shows, and the calls about groups.
  std::map<phi_framework::ShellId, std::string> overview_groups;
  std::vector<std::string> group_calls;
  // CloseReaderForAddressBarNavigation calls: "<shell> <tab backend calls
  // made before it>".
  std::vector<std::string> reader_closes;
  std::function<void()> on_close_overview;
  // Runs inside CloseReaderForAddressBarNavigation (a call back).
  std::function<void()> on_close_reader;
  // Every slice sent, in order; and the shells of the "extensions" ones.
  std::vector<std::pair<phi_framework::ShellId, StateSlices>> slice_log;
  std::vector<phi_framework::ShellId> slices_sent;
  std::vector<std::string> triggers;
  std::vector<uint64_t> menus;
  std::function<void()> on_trigger;
  // Called once at the next slice sent, with it.
  std::function<void(StateSlices)> on_slice;
  // The Space and profile of each window's presented Browser, the theme of
  // its current Space, the names of the Spaces; the windows that keep no
  // profile data.
  std::map<phi_framework::ShellId, SpaceRef> spaces;
  std::map<phi_framework::ShellId, std::string> themes;
  std::map<std::string, std::string> space_names;
  std::set<phi_framework::ShellId> keeps_no_data;
  std::set<phi_framework::ShellId> shows_no_pins;
  // Each window's tab model and the normal tabs its page lists.
  std::map<phi_framework::ShellId, std::vector<TabItem>> raw_tabs;
  std::map<phi_framework::ShellId, std::vector<TabItem>> normal_tabs;
  std::map<phi_framework::ShellId, std::vector<TabGroup>> groups;
  std::map<phi_framework::ShellId, std::vector<TabSplit>> splits;
  std::vector<std::string> closed_tabs;
  std::vector<phi_framework::ShellId> focused;
  // The Browsers a window holds besides the one it presents (ShellOfBrowser
  // finds a presented one by itself); the windows whose web content got the
  // keyboard.
  std::map<int64_t, phi_framework::ShellId> attached;
  std::vector<phi_framework::ShellId> focused_content;
  // The menus' questions: the windows that take no part in Spaces or whose
  // Browser is in placeholder mode; each Browser's extensions and visited
  // pages (JSON; a read can call back once, `on_visited_read`); the Space
  // list, each window's current Space, the profiles. And every menu command
  // run, in order.
  std::set<phi_framework::ShellId> no_spaces;
  std::set<phi_framework::ShellId> agent_locked;
  FooterButtons footer_buttons;
  LayoutMode layout_mode = kDefaultLayoutMode;
  bool always_show_url_path = false;
  std::set<phi_framework::ShellId> placeholder;
  std::set<phi_framework::ShellId> can_split;
  // What FocusedPinnedTabs answers for every window.
  std::vector<TabItem> focused_pinned_tabs;
  std::set<phi_framework::ShellId> reader_on;
  // The Peek each window shows (ShownPeek); none when absent.
  std::map<phi_framework::ShellId, int64_t> shown_peek;
  std::map<int64_t, std::vector<ExtensionItem>> extensions;
  std::map<int64_t, std::string> visited_json;
  std::vector<int64_t> visited_reads;
  std::function<void()> on_visited_read;
  std::vector<SpaceInfo> space_list;
  // Every SetSpaceIcon, "<space id> <icon>".
  std::vector<std::string> space_icons;
  // Every SetSpaceTheme, "<space id> <theme>".
  std::vector<std::string> space_themes;
  std::map<phi_framework::ShellId, SpaceRef> current_spaces;
  std::vector<ProfileInfo> profiles;
  std::vector<std::pair<phi_framework::ShellId, MenuCommand>> menu_commands;
  std::vector<std::pair<phi_framework::ShellId, int64_t>> downloads_shown;
  // Whether Spaces are on; each window's bookmark section.
  bool spaces_on = true;
  std::map<phi_framework::ShellId, std::vector<BookmarkNode>> bookmark_nodes;
  struct Task {
    phi_framework::ShellTask run;
    void* context;
    int32_t delay_ms;
  };
  std::vector<Task> tasks;
  int refreshes = 0;
  std::function<void()> on_refresh;
  FakeCommandHost commands;
  FakeTabBackend tabs;
  int64_t now_ms = 1'000'000;
  phi_framework::ShellId agent_host_shell = 0;
  int agent_spaces_changed = 0;
  struct CursorMove {
    std::string space_id;
    double x;
    double y;
  };
  std::vector<CursorMove> cursor_moves;
  std::vector<std::pair<std::string, AgentEffectSpec>> effects;
  // The settle flag of each AgentRunStateChanged, in order.
  std::vector<bool> run_state_events;
  AutoviewMenuState autoview_menu;

 private:
  OverlayManager overlay_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_FEATURE_HOST_H_
