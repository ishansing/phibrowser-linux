// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/linux_shell_controller.h"
#include "base/strings/string_number_conversions.h"
#include "client/access_state.h"
#include "client/agent_lock.h"
#include "client/bookmark_tabs.h"
#include "client/content_blocking.h"
#include "client/downloads_page.h"
#include "client/history_page.h"
#include "client/history_page_json.h"
#include "client/history_route.h"
#include "client/history_tab_pages.h"
#include "client/link_tab_grouping.h"
#include "client/pinned_tabs.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

#include "client/about_window.h"
#include "client/agent_autoview.h"
#include "client/agent_spaces_ui.h"
#include "client/archive_pages.h"
#include "client/bookmark_store.h"
#include "client/command_host.h"
#include "client/extension_list.h"
#include "client/footer_buttons.h"
#include "client/i18n.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/menu_command.h"
#include "client/onboarding_window.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/parked_windows_json.h"
#include "client/peek.h"
#include "client/pinned_actions.h"
#include "client/png_encode.h"
#include "client/profile_list.h"
#include "client/reader_offer.h"
#include "client/reader_view.h"
#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "client/session_restore/session_restore.h"
#include "client/session_restore/window_close.h"
#include "client/settings_window.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/shortcut_pane.h"
#include "client/shortcut_table.h"
#include "client/sign_in_window_page.h"
#include "client/space_host.h"
#include "client/space_menu.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/trim.h"
#include "client/url_routing_table.h"
#include "client/url_rule_store.h"
#include "client/window_answers.h"
#include "client/window_spaces.h"

namespace phi_client {

namespace {

constexpr char kHistoryUrl[] = "chrome://history";
constexpr char kDownloadsUrl[] = "chrome://downloads";

// Stays until dismissed (Windows' toast
// goes after 6 s, phi_account_feedback.cc:48).
NoticeSpec FeedbackGivenUpNotice() {
  NoticeSpec notice;
  notice.text = std::string(i18n::T("linux.feedback.givenUp"));
  notice.timeout_ms = 0;
  return notice;
}

// LinuxShellController::PostClosure's task.
void RunPostedClosure(void* context) {
  std::unique_ptr<std::function<void()>> task(
      static_cast<std::function<void()>*>(context));
  (*task)();
}

// About a laptop screen's worth; the user resizes the window anyway.
constexpr int32_t kShellWidth = 1280;
constexpr int32_t kShellHeight = 860;
// The fresh sign-in's window: the
// onboarding window's design size; resizable as every Phi-kind shell.
constexpr int32_t kSignInWindowWidth = 640;
constexpr int32_t kSignInWindowHeight = 800;

// The text a host call appends to a sink.
class StringCollector final : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

// Chromium's chords for Home, Back and Forward the client's key table does
// not name (framework chrome/browser/ui/accelerator_table.cc:147: Alt+Home;
// :238-240: the keyboard's browser keys). Alt+Left and Alt+Right are the
// table's (shortcut_table.cc).
bool IsChromiumNavigationChord(int32_t vk, uint32_t modifiers) {
  constexpr int32_t kVkHome = 0x24;
  constexpr int32_t kVkBrowserBack = 0xA6;
  constexpr int32_t kVkBrowserForward = 0xA7;
  constexpr int32_t kVkBrowserHome = 0xAC;
  if (vk == kVkHome) {
    return modifiers == phi_framework::kShellKeyAlt;
  }
  return modifiers == 0 && (vk == kVkBrowserBack || vk == kVkBrowserForward ||
                            vk == kVkBrowserHome);
}

int32_t ActiveTabId(const TabsSnapshot& tabs) {
  for (const TabItem& tab : tabs.items) {
    if (tab.active) {
      return tab.id;
    }
  }
  return 0;
}

// A key press that is a modifier by itself: the Ctrl of a quit
// chord, pressed a moment before Q, comes back from the page after the quit
// began, and is not the user acting again. The set is Chromium's own X11
// IsModifierKey (ui/events/keycodes/keyboard_code_conversion_x.cc:599-603) in
// the codes both of its Linux conversions give (keyboard_code_conversion_x.cc
// :828-867; Wayland dom_us_layout_data.h:269-276): Shift, Control, Alt (and
// X11's Meta), Caps Lock, left and right Super, Num Lock, AltGr. Neither
// conversion gives the left / right codes 0xA0-0xA5.
bool IsModifierAlone(int32_t vk) {
  switch (vk) {
    case 0x10:  // VKEY_SHIFT
    case 0x11:  // VKEY_CONTROL
    case 0x12:  // VKEY_MENU
    case 0x14:  // VKEY_CAPITAL
    case 0x5B:  // VKEY_LWIN
    case 0x5C:  // VKEY_RWIN
    case 0x90:  // VKEY_NUMLOCK
    case 0xE1:  // VKEY_ALTGR
      return true;
    default:
      return false;
  }
}

// What OnSpaceBrowserCreated posts: the end of a new Browser's own show calls.
struct FreshEnd {
  LinuxShellController* controller;
  int64_t window;
};

// What HandleKey posts: the chord's command and the state at the key press.
// What OnPlaceholderModeChanged posts: the window that emptied.
struct PostedEmptied {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  int64_t window;
};

struct PostedKey {
  LinuxShellController* controller;
  KeyCommand key;
  phi_framework::ShellId shell;
  int64_t window;
  bool placeholder;
  // `window` is a Peek Browser (LinuxShellController::RunPeekKey).
  bool peek = false;
};

// What RequestShellFullscreen and ReleaseInstanceFullscreen post.
struct PostedFullscreen {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  int64_t window;
  bool enter;
};

// What HoldOnboardingClose posts: the hold it belongs to.
struct PostedRelease {
  LinuxShellController* controller;
  uint32_t generation;
};

// What OnBrowserNeedsShell posts for a stray Browser that has no shell.
struct PostedStrayWindow {
  LinuxShellController* controller;
  int64_t window;
};

// What a Space switch posts to rebuild a parked window.
struct PostedMaterialize {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  std::string space;
  int64_t ghost;
};

// Parked windows dropped from a task (a receipt comes from inside the
// replay), and why, for the log line (RunParkedDropsTask).
struct PostedParkedDrops {
  LinuxShellController* controller;
  std::vector<ParkedWindow> windows;
  const char* why;
};

// The receipt a gate that opened first waited for.
struct PostedGateClaim {
  LinuxShellController* controller;
};

// A saved entry the cold-start repair brings back (RunColdStartRepairTask).
struct PostedRepair {
  LinuxShellController* controller;
  size_t entry;
};

// What OnBrowserNeedsShell posts for a Browser nobody wants any more.
struct PostedStray {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  int64_t window;
};

// What OnBrowserWindowCreated posts for the sign-in Browser.
struct PostedLogin {
  LinuxShellController* controller;
  int64_t window;
};

// What RequestShellClose posts: the window whose presented instance a
// script closed.
struct PostedClose {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
};

// What the sidebar-width timer carries.
struct PostedWidth {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  uint32_t generation;
};

// Mac writes the width 0.3 s after the drag stops
// (ShellSplitViewController.swift:478).
constexpr int kSidebarWidthWriteDelayMs = 300;
// How long after the handoff card's window closed the card is placed again:
// the activation of the next window arrives from the desktop later.
constexpr int32_t kHandoffReplaceMs = 500;

// Whether the Phi window of `state` has the corner island (shell header rule
// 36), which a shown Peek's strip starts below. Minimized and a held pointer
// lock hide it too, but do not move the strip. Under Balanced the client
// switches the island off (rule 62): the page draws the buttons itself.
bool HasCornerIsland(const ShellState& state) {
  const bool balanced =
      state.has_layout_mode && state.layout_mode == LayoutMode::kBalanced;
  return !balanced && state.has_frame && !state.frame.system &&
         !state.frame.fullscreen && !state.content_fullscreen &&
         !state.frame.trailing.empty();
}

// Whether the active tab's LAST COMMITTED address (TabSnapshotView::url; a
// pending navigation is only in visible_url) is a web page: the identity
// page or the error page Chromium commits for it. Never the new tab page,
// about:blank or another internal page, whichever commits first.
// Until then a sign-in Browser is not presented: its widget was
// never shown (shell_window.cc SetInstanceShown shows it on the present),
// so nothing of the new tab page is on screen. A commit always marks
// kNavigation (a batch of several kinds is kBulk), so OnWindowChanged's
// kPageColor return never drops it.
bool ActiveTabCommittedWebPage(
    const phi_framework::WindowSnapshotView& snapshot) {
  for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
    const phi_framework::TabSnapshotView& tab = snapshot.tabs[i];
    if (tab.active) {
      const std::string_view url = tab.url ? tab.url : "";
      return url.starts_with("https://") || url.starts_with("http://");
    }
  }
  return false;
}

}  // namespace

// The windows as the feature modules see them (shell_feature_host.h).
class LinuxShellController::FeatureHost final : public ShellFeatureHost {
 public:
  explicit FeatureHost(LinuxShellController* controller)
      : controller_(controller) {}

  bool HasWindow(phi_framework::ShellId shell) const override {
    return controller_->FindWindow(shell) != nullptr;
  }
  int64_t PresentedBrowser(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? window->presented : 0;
  }
  void PostToShellPage(phi_framework::ShellId shell,
                       const std::string& json) override {
    controller_->host_->PostToShellPage(shell, json.c_str());
  }
  OverlayManager& Overlay() override { return controller_->overlay_manager_; }
  CommandHost* Commands() override { return controller_->commands_; }
  int64_t UnixNowMs() const override {
    return controller_->now_ms_
               ? controller_->now_ms_()
               : std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::system_clock::now().time_since_epoch())
                     .count();
  }
  // The box is the "..." menu's (AppMenuUi); the downloads popup and the
  // extensions reach it here without knowing that module.
  OverlayRect MoreButton(phi_framework::ShellId shell) const override {
    return controller_->app_menu_.Button(shell);
  }
  void SetMoreButton(phi_framework::ShellId shell,
                     const OverlayRect& box) override {
    controller_->app_menu_.SetButton(shell, box);
  }
  TabBackend* Tabs() override { return controller_->tab_backend_; }
  void SendStateSlice(phi_framework::ShellId shell,
                      StateSlices slice) override {
    if (Window* window = controller_->FindWindow(shell)) {
      controller_->SendState(*window, slice);
    }
  }
  void TriggerExtensionAction(phi_framework::ShellId shell,
                              int64_t browser,
                              const std::string& id,
                              const OverlayRect& anchor) override {
    controller_->host_->TriggerExtensionActionInShell(
        shell, browser, id.c_str(), anchor.x, anchor.y, anchor.width,
        anchor.height);
  }
  void ShowExtensionContextMenu(phi_framework::ShellId shell,
                                int64_t browser,
                                const std::string& id,
                                int32_t x,
                                int32_t y,
                                uint64_t request) override {
    controller_->host_->ShowExtensionContextMenuInShell(
        shell, browser, id.c_str(), x, y, request,
        &LinuxShellController::OnExtensionMenuClosed);
  }
  SpaceRef PresentedSpace(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? controller_->SpacesOf(*window).presented : SpaceRef();
  }
  std::optional<std::string> CurrentSpaceTheme(
      phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    const SpaceInfo* space =
        window ? controller_->space_model_.Find(
                     controller_->SpacesOf(*window).current.id)
               : nullptr;
    return space ? std::optional<std::string>(space->theme) : std::nullopt;
  }
  std::string SpaceName(const std::string& space_id) const override {
    const SpaceInfo* space = controller_->space_model_.Find(space_id);
    return space ? space->name : std::string();
  }
  bool KeepsProfileData(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && controller_->KeepsProfileData(*window);
  }
  bool ShowsPinsAndBookmarks(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && controller_->ShowsPinsAndBookmarks(*window);
  }
  std::vector<TabItem> RawTabs(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? window->tabs.state().items : std::vector<TabItem>();
  }
  std::vector<TabItem> NormalTabs(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? window->state.tabs : std::vector<TabItem>();
  }
  std::vector<TabSplit> Splits(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? window->state.splits : std::vector<TabSplit>();
  }
  std::vector<TabGroup> Groups(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? window->state.groups : std::vector<TabGroup>();
  }
  std::string OverviewGroup(phi_framework::ShellId shell) const override {
    return controller_->group_overview_.ShownGroup(shell);
  }
  void CloseOverview(phi_framework::ShellId shell) override {
    controller_->group_overview_.Clear(shell);
  }
  void NewTabInGroup(int64_t browser, const std::string& group) override {
    controller_->NewTabInGroup(browser, group);
  }
  void PutTabFirstInGroup(int64_t browser,
                          const std::string& group,
                          int32_t tab) override {
    controller_->PutTabFirstInGroup(browser, group, tab);
  }
  void CloseTabs(int64_t browser, const std::vector<int32_t>& tabs) override {
    controller_->CloseTabsOf(browser, tabs);
  }
  bool MovePinnedTabHere(phi_framework::ShellId shell,
                         const std::string& guid) override {
    return controller_->MovePinnedTabHere(shell, guid);
  }
  void OpenUserNewTab(int64_t browser, const std::string& url) override {
    controller_->OpenUserNewTab(browser, url);
  }
  int32_t NewTabAnchor(int64_t browser) override {
    return controller_->NewTabAnchor(browser);
  }
  void PlaceUserNewTabSince(int64_t browser,
                            const std::vector<TabItem>& before) override {
    controller_->PlaceUserNewTabSince(browser, before);
  }
  void FocusShellPage(phi_framework::ShellId shell) override {
    controller_->FocusShellPageFor(shell);
  }
  void PostTask(phi_framework::ShellTask task,
                void* context,
                int32_t delay_ms) override {
    controller_->host_->PostTask(task, context, delay_ms);
  }
  void RefreshAllTabs() override { controller_->RefreshTabsStates(); }
  phi_framework::ShellId ShellOfBrowser(int64_t browser) const override {
    const Window* window = controller_->WindowOfInstance(browser);
    return window ? window->shell : 0;
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    controller_->FocusContent(shell);
  }
  FooterButtons ShownFooterButtons() const override {
    return controller_->base_state_.footer_buttons;
  }
  LayoutMode CurrentLayoutMode() const override {
    return controller_->layout_mode();
  }
  bool AlwaysShowUrlPath() const override {
    return controller_->always_show_url_path();
  }
  void SetAlwaysShowUrlPath(bool always) override {
    controller_->ApplyAlwaysShowUrlPath(always);
  }
  bool AgentLocked(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && controller_->AgentLocked(*window);
  }
  bool TakesPartInSpaces(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && controller_->TakesPartInSpaces(*window);
  }
  bool PresentsPlaceholder(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && window->placeholder.count(window->presented) != 0;
  }
  bool CanSplitWithNewTab(phi_framework::ShellId shell) const override {
    return controller_->SplitWithNewTabAnchor(shell) != 0;
  }
  std::vector<TabItem> FocusedPinnedTabs(
      phi_framework::ShellId shell) const override {
    return controller_->FocusedPinnedTabs(shell);
  }
  int64_t ShownPeek(phi_framework::ShellId shell) const override {
    // The same answer the menu's click gets (PageCommandTarget).
    const Window* window = controller_->FindWindow(shell);
    if (!window) {
      return 0;
    }
    const int64_t target =
        controller_->PageCommandTarget(*window, window->presented);
    return target != window->presented ? target : 0;
  }
  bool ReaderViewOn(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window && window->presented != 0 &&
           controller_->reader_view_->ReaderActive(
               ActiveTabId(window->tabs.state()));
  }
  void CloseReaderForAddressBarNavigation(
      phi_framework::ShellId shell) override {
    const Window* window = controller_->FindWindow(shell);
    if (window && window->presented != 0) {
      controller_->reader_view_->CloseForAddressBarNavigation(
          ActiveTabId(window->tabs.state()));
    }
  }
  std::vector<ExtensionItem> ExtensionsFor(phi_framework::ShellId shell,
                                           int64_t browser) const override {
    return controller_->extensions_ui_.ListFor(shell, browser);
  }
  std::string RecentVisitedPagesJson(int64_t browser) override {
    const char* json = controller_->host_->RecentVisitedPagesJson(browser);
    return json ? json : "[]";
  }
  std::vector<SpaceInfo> Spaces(phi_framework::ShellId shell) const override {
    return controller_->SpacesEnabled()
               ? controller_->space_model_.ListedIn(shell)
               : std::vector<SpaceInfo>();
  }
  SpaceRef CurrentSpace(phi_framework::ShellId shell) const override {
    const Window* window = controller_->FindWindow(shell);
    return window ? controller_->SpacesOf(*window).current : SpaceRef();
  }
  std::vector<ProfileInfo> Profiles() const override {
    return controller_->base_state_.profiles;
  }
  bool SpacesOn() const override { return controller_->SpacesEnabled(); }
  std::vector<BookmarkNode> BookmarkNodes(
      phi_framework::ShellId shell) override {
    return controller_->pinned_bookmarks_.BookmarkNodes(shell);
  }
  void SetSpaceIcon(const std::string& space_id,
                    const std::string& icon) override {
    controller_->SetSpaceIcon(space_id, icon);
  }
  void SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    controller_->SetSpaceTheme(space_id, theme);
  }
  void ShowDownloads(phi_framework::ShellId shell, int64_t browser) override {
    const Window* window = controller_->FindWindow(shell);
    if (window && controller_->commands_ &&
        controller_->HoldsInstance(*window, browser)) {
      controller_->ShowDownloads(*window, browser);
    }
  }
  void RunMenuCommand(phi_framework::ShellId shell,
                      const MenuCommand& command) override {
    controller_->RunMenuCommand(shell, command);
  }
  void AgentSpacesChanged() override { controller_->OnAgentSpacesChanged(); }
  void AgentNotificationsChanged() override {
    controller_->OnAgentNotificationsChanged();
  }
  void AgentCursorMoved(const std::string& space_id,
                        double x,
                        double y) override {
    controller_->OnAgentCursorMoved(space_id, x, y);
  }
  void AgentEffectPlayed(const std::string& space_id,
                         const AgentEffectSpec& effect) override {
    controller_->OnAgentEffectPlayed(space_id, effect);
  }
  void AgentRunStateChanged(bool settle) override {
    controller_->OnAgentRunStateChanged(settle);
  }
  AutoviewMenuState AgentAutoviewMenu() const override {
    return controller_->AutoviewMenu();
  }
  phi_framework::ShellId AgentHostShell() const override {
    if (controller_->gate_ && !controller_->gate_->CanOpenPhiWindow()) {
      return 0;
    }
    return controller_->FocusedNormalShell();
  }
  int64_t SteadyNowMs() const override {
    return controller_->now_ms_
               ? controller_->now_ms_()
               : std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch())
                     .count();
  }

 private:
  LinuxShellController* const controller_;
};

// What Reader View is given (reader_view.h): the shell host's panel calls,
// the overlay's notices and the delegate's framework calls.
class LinuxShellController::ReaderLink final : public ReaderViewPort {
 public:
  explicit ReaderLink(LinuxShellController* controller)
      : controller_(controller) {}
  int64_t NowMs() override {
    if (controller_->reader_now_) {
      return controller_->reader_now_();
    }
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }
  bool Broadcast(const std::string& type,
                 const std::string& payload_json) override {
    return controller_->reader_broadcast_ &&
           controller_->reader_broadcast_(type, payload_json);
  }
  uint32_t ShowNotice(phi_framework::ShellId shell,
                      const NoticeSpec& notice) override {
    return controller_->overlay_manager_.ShowNotice(shell, notice);
  }
  void CloseNotice(phi_framework::ShellId shell, uint32_t id) override {
    controller_->overlay_manager_.CloseNotice(shell, id);
  }
  bool ShowPanel(phi_framework::ShellId shell,
                 int64_t panel,
                 bool focus) override {
    return controller_->host_->ShowPanel(shell, panel, focus);
  }
  void HidePanel(phi_framework::ShellId shell, int64_t panel) override {
    controller_->host_->HidePanel(shell, panel);
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    controller_->host_->FocusPresentedInstance(shell);
  }
  void CloseBrowser(int64_t window_id) override {
    if (controller_->reader_close_) {
      controller_->reader_close_(window_id);
    }
  }
  bool AdoptTab(int64_t panel,
                int32_t tab,
                int64_t origin_window,
                int32_t origin_tab) override {
    // MoveTabToWindowById makes it the active tab of the origin's Browser
    // (Mac adoptPeekTabIntoStrip activate: true, BrowserState.swift:
    // 5164-5177). Right after the origin, in its
    // group, as Chromium places a tab the origin opens from a link (the
    // client does not move those).
    return MoveAfterOrigin(panel, tab, origin_window, origin_tab, {},
                           /*background=*/false);
  }
  bool JoinTab(int64_t panel,
               int32_t tab,
               int64_t origin_window,
               int32_t origin_tab,
               const std::vector<int32_t>& earlier,
               bool background) override {
    // Placed as Chromium places a link the origin opened
    // (TabStripModel's opener order; what the same click on the origin's
    // page gives on Linux): right after the origin, a background one after
    // the background tabs this reader joined before that still follow it.
    // Mac keeps a background link in the background (BrowserState.swift:
    // 3784-3788, linkBackground with !isActiveAtCreation).
    return MoveAfterOrigin(panel, tab, origin_window, origin_tab, earlier,
                           background);
  }

 private:
  // Moves `tab` out of `panel` into `origin_window` (MoveTabToWindowById,
  // which makes it the active tab: MoveTabsToWindowImpl activates the first
  // moved tab), then after `origin_tab` and the run of `earlier` tabs that
  // follow it, in the origin's group; with `background` the origin is the
  // active tab again. The strip is asked again after the move: it may have
  // called back.
  bool MoveAfterOrigin(int64_t panel,
                       int32_t tab,
                       int64_t origin_window,
                       int32_t origin_tab,
                       const std::vector<int32_t>& earlier,
                       bool background) {
    TabBackend* const tabs = controller_->tab_backend_;
    if (!tabs || !tabs->MoveTabToWindow(panel, tab, origin_window)) {
      return false;
    }
    TabsSnapshot now;
    if (!tabs->Snapshot(origin_window, &now)) {
      return true;
    }
    for (size_t i = 0; i < now.items.size(); ++i) {
      if (now.items[i].id != origin_tab) {
        continue;
      }
      int32_t anchor = origin_tab;
      for (size_t next = i + 1; next < now.items.size() &&
                                std::find(earlier.begin(), earlier.end(),
                                          now.items[next].id) != earlier.end();
           ++next) {
        anchor = now.items[next].id;
      }
      tabs->MoveTabAfter(origin_window, tab, anchor, now.items[i].group_id);
      if (background) {
        tabs->ActivateTab(origin_window, origin_tab);
      }
      break;
    }
    return true;
  }

 public:
  void OpenLinkAsSplit(int64_t window,
                       int32_t partner,
                       const std::string& url) override {
    // Mac openOverlaySurfaceAsSplit -> openNewTabAsSplit (BrowserState.swift:
    // 4692-4694), the new tab on `url` (BrowserState+Split.swift:2053-2063).
    if (TabBackend* const tabs = controller_->tab_backend_) {
      OpenNewTabAsSplit(*tabs, window, partner, url);
    }
  }
  bool HasFocus(int64_t window, int32_t tab) override {
    const Window* shown = controller_->WindowOfInstance(window);
    return shown && shown->presented == window &&
           ActiveTabId(shown->tabs.state()) == tab;
  }

 private:
  LinuxShellController* const controller_;
};

// What Peek is given (peek.h): the shell host's panel and page panel calls,
// the delegate's close and the controller's posted tasks.
class LinuxShellController::PeekLink final : public PeekPort {
 public:
  explicit PeekLink(LinuxShellController* controller)
      : controller_(controller) {}
  void ShownChanged(phi_framework::ShellId shell) override {
    controller_->ShownPeekChanged(shell);
  }
  bool ShowPanelAt(phi_framework::ShellId shell,
                   int64_t peek,
                   const PeekRect& rect,
                   int32_t corner_radius,
                   bool focus) override {
    return controller_->host_->ShowPanelAt(shell, peek, rect.x, rect.y,
                                           rect.width, rect.height,
                                           corner_radius, focus);
  }
  void HidePanel(phi_framework::ShellId shell, int64_t peek) override {
    controller_->host_->HidePanel(shell, peek);
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    controller_->host_->FocusPresentedInstance(shell);
  }
  void FocusPanel(phi_framework::ShellId shell, int64_t peek) override {
    controller_->host_->FocusPanel(shell, peek);
  }
  int32_t CreatePagePanel(phi_framework::ShellId shell,
                          const char* page_path) override {
    return controller_->host_->CreatePagePanel(shell, page_path);
  }
  bool ShowPagePanel(phi_framework::ShellId shell,
                     int32_t panel,
                     int64_t window,
                     int32_t tab,
                     bool focus) override {
    return controller_->host_->ShowPagePanel(
        shell, panel, window, phi_framework::TabId{tab},
        phi_framework::kPagePanelOverContent, focus);
  }
  void HidePagePanel(phi_framework::ShellId shell, int32_t panel) override {
    controller_->host_->HidePagePanel(shell, panel);
  }
  bool PostToPagePanel(phi_framework::ShellId shell,
                       int32_t panel,
                       const std::string& json) override {
    return controller_->host_->PostToPagePanel(shell, panel, json.c_str());
  }
  void CloseBrowser(int64_t window) override {
    if (controller_->peek_close_) {
      controller_->peek_close_(window);
    }
  }
  bool MoveIntoOpener(int64_t peek, int64_t opener_window) override {
    TabBackend* const tabs = controller_->tab_backend_;
    TabsSnapshot inside;
    if (!tabs || !tabs->Snapshot(peek, &inside) || inside.items.empty()) {
      std::fprintf(stderr, "[PhiClient] Peek %lld has no tab to open as tab\n",
                   static_cast<long long>(peek));
      return false;
    }
    const int32_t tab = inside.items.front().id;
    // Mac newTabPositionIndex (BrowserState.swift:5592-5594): where new tabs
    // open in the opener's window, read before the tab arrives.
    const int32_t anchor = controller_->NewTabAnchor(opener_window);
    // MoveTabToWindowById makes it the active tab of the opener's Browser
    // (Mac adoptPeekTabIntoStrip activate: true, :4559-4562).
    // The move shows the Browser it moves into (OnHostedWindowShow), which
    // must neither switch a Phi window's Space nor raise it: turning Peek
    // off moves the tabs of Peeks that are not on screen, from Settings.
    controller_->peek_move_target_ = opener_window;
    const bool moved = tabs->MoveTabToWindow(peek, tab, opener_window);
    controller_->peek_move_target_ = 0;
    if (!moved) {
      std::fprintf(stderr,
                   "[PhiClient] Peek %lld: moving tab %d into window %lld "
                   "refused\n",
                   static_cast<long long>(peek), tab,
                   static_cast<long long>(opener_window));
      return false;
    }
    // Mac placeAtNewTabPosition (:5608-5610), as PinnedActions places an
    // unpinned tab.
    const bool placed = anchor == 0
                            ? tabs->MoveTabToEnd(opener_window, tab)
                            : tabs->MoveTabBefore(opener_window, tab, anchor);
    if (!placed) {
      // Moved all the same: it stays where the move put it.
      std::fprintf(stderr,
                   "[PhiClient] Peek %lld: tab %d not placed at the new-tab "
                   "position\n",
                   static_cast<long long>(peek), tab);
    }
    return true;
  }
  bool OpenAddressAsTab(int64_t peek, int64_t window) override {
    TabBackend* const tabs = controller_->tab_backend_;
    TabsSnapshot inside;
    // The committed address, else the one its page is still loading (a Peek
    // made a moment ago has committed nothing yet). Copied first: the call
    // may re-enter.
    std::string url;
    if (tabs && tabs->Snapshot(peek, &inside) && !inside.items.empty()) {
      const TabItem& tab = inside.items.front();
      url = tab.url.empty() ? tab.visible_url : tab.url;
    }
    if (url.empty()) {
      std::fprintf(stderr, "[PhiClient] Peek %lld has no address to open\n",
                   static_cast<long long>(peek));
      return false;
    }
    controller_->OpenUserNewTab(window, url);
    return true;
  }
  SplitMove MoveIntoOpenerAsSplit(int64_t peek,
                                  int64_t window,
                                  int32_t opener) override {
    // Mac openPeekAsSplitWithOpener (BrowserState.swift:4666-4701).
    TabBackend* const tabs = controller_->tab_backend_;
    TabsSnapshot inside;
    TabsSnapshot strip;
    if (!tabs || !tabs->Snapshot(peek, &inside) || inside.items.empty() ||
        !tabs->Snapshot(window, &strip)) {
      std::fprintf(stderr,
                   "[PhiClient] Peek %lld: no tab, or no strip of window "
                   "%lld, to open as split\n",
                   static_cast<long long>(peek),
                   static_cast<long long>(window));
      return SplitMove::kRefused;
    }
    const int32_t tab = inside.items.front().id;
    const auto found = std::find_if(
        strip.items.begin(), strip.items.end(),
        [opener](const TabItem& other) { return other.id == opener; });
    if (found == strip.items.end()) {
      return SplitMove::kUnfit;  // The opener is gone (Mac :4669-4672).
    }
    const TabItem* const item = &*found;
    // The last pane of the opener's split in strip order, 0 when the opener
    // is in none.
    int32_t last_pane = 0;
    if (!item->split_id.empty()) {
      for (const TabItem& other : strip.items) {
        if (other.split_id == item->split_id) {
          last_pane = other.id;
        }
      }
    }
    // A pane opener is paired as a copy on its address; with none, Open as
    // Tab (Mac :4673-4687).
    const std::string address = item->url;
    if (last_pane != 0 && address.empty()) {
      return SplitMove::kUnfit;
    }
    // A plain opener's binding, read before anything moves (Mac
    // makeTabNormalOpened, BrowserState+Split.swift:1651-1678).
    PinnedActions::Where where;
    where.instance = window;
    where.space_id = controller_->space_model_.SpaceOfWindow(window);
    if (const SpaceInfo* space =
            controller_->space_model_.Find(where.space_id)) {
      where.profile_id = space->profile_id;
    }
    const PinnedBookmarksUi::TabFiling filing =
        controller_->pinned_bookmarks_.FileTabs(where, strip.items);
    const bool pinned = filing.pinned.count(opener) != 0;
    const bool bookmark = filing.bookmark.count(opener) != 0;
    // MoveTabToWindowById makes it the active tab of the opener's Browser.
    if (!tabs->MoveTabToWindow(peek, tab, window)) {
      std::fprintf(stderr,
                   "[PhiClient] Peek %lld: moving tab %d into window %lld "
                   "refused\n",
                   static_cast<long long>(peek), tab,
                   static_cast<long long>(window));
      return SplitMove::kRefused;
    }
    // The framework orders a split's panes by strip position: each tab is
    // put where its side needs it first (tab_backend.h PlaceRightAfter), and
    // a placement refused makes no split. Without one the Peek's page stays a
    // plain tab and is the focused one (Mac openOverlaySurfaceAsSplit,
    // :4741-4748).
    if (last_pane != 0) {
      // Mac :4703-4750: the Peek's page joins the strip after the whole split
      // (a link of a pane, NativeTabDecisionEngine.swift:606-621), a new tab
      // on the opener's address opens and goes right before it (newTabSlot
      // .left, BrowserState+Split.swift:2228-2241), and the two pair with
      // the new tab primary: left and focused. The opener's split stays.
      const bool paired = [&] {
        if (!PlaceRightAfter(*tabs, window, tab, last_pane)) {
          return false;
        }
        const int32_t copy = tabs->OpenTab(window, address);
        return copy != 0 && PlaceRightAfter(*tabs, window, copy, last_pane) &&
               !tabs->CreateSplit(window, copy, tab, false).empty();
      }();
      if (!paired) {
        tabs->ActivateTab(window, tab);
      }
      return SplitMove::kMoved;
    }
    // Mac :4690-4700: the Peek's page right after the opener (Mac's link
    // placement, NativeTabDecisionEngine.swift:396-409; in the opener's
    // group, as the Reader's adoption places its page), the opener made a
    // plain tab,
    // then createSplit(leftTabId: opener, rightTabId: peek): the opener left
    // and focused (the anchor, BrowserState+Split.swift:841-861).
    if (!PlaceRightAfter(*tabs, window, tab, opener)) {
      tabs->ActivateTab(window, tab);
      return SplitMove::kMoved;
    }
    if (pinned) {
      // The record stays in its slot, a closed cell: what Mac's
      // demotePinnedTabLeavingPlaceholder shows (:1603-1649), without
      // writing a new record.
      controller_->pinned_bookmarks_.ReleasePinnedTab(window, opener);
    } else if (bookmark && !item->tag.empty()) {
      // The bookmark no longer reads open (Mac :1669-1677).
      tabs->SetTabTag(window, opener, "");
    }
    if (tabs->CreateSplit(window, opener, tab, false).empty()) {
      tabs->ActivateTab(window, tab);
    }
    return SplitMove::kMoved;
  }
  std::string ThemeOf(phi_framework::ShellId shell) override {
    const Window* window = controller_->FindWindow(shell);
    const SpaceInfo* space =
        window ? controller_->space_model_.Find(window->current_space)
               : nullptr;
    return space ? space->theme : std::string();
  }
  void Post(std::function<void()> task) override {
    controller_->PostClosure(0, std::move(task));
  }

 private:
  LinuxShellController* const controller_;
};

// Makes each History panel a page of HistoryPages (history_page.h), under the
// panel's id, for the profile of its tab's Browser (Mac's page reads its
// window's profile, NativeHistoryViewController.swift:30-37), and each
// downloads panel a page of DownloadsPages (downloads_page.h).
class LinuxShellController::HistoryPanelLink final
    : public HistoryPanelObserver {
 public:
  explicit HistoryPanelLink(LinuxShellController* controller)
      : controller_(controller) {}
  void OnHistoryPanelMade(phi_framework::ShellId shell,
                          int32_t panel,
                          int64_t window,
                          TabPage page) override {
    // A Browser nobody announced has no profile: the framework refuses it.
    const auto found = controller_->browser_profiles_.find(window);
    const BrowserProfile profile = found == controller_->browser_profiles_.end()
                                       ? BrowserProfile()
                                       : found->second;
    const auto post = [controller = controller_, shell,
                       panel](const std::string& json) {
      controller->host_->PostToPagePanel(shell, panel, json.c_str());
    };
    if (page == TabPage::kDownloads) {
      // Every regular profile's downloads (Mac's All Downloads list); the
      // off-the-record state is the channel's guard.
      controller_->downloads_pages_->AddPage(panel, profile.off_the_record,
                                             post);
      return;
    }
    if (controller_->history_pages_) {
      controller_->history_pages_->AddPage(
          panel, profile.id, profile.off_the_record, post,
          Question(shell, panel, "history.delete.confirmTitle.visits",
                   &LinuxShellController::history_pages_),
          HistoryPages::Opener{
              [controller = controller_, panel](const std::string& url) {
                controller->OpenHistoryVisitHere(panel, url);
              },
              [controller = controller_,
               panel](const std::vector<HistoryOpenPage>& pages) {
                return controller->OpenHistoryVisitsInTabs(panel, pages);
              },
              [controller = controller_,
               panel](const std::vector<std::string>& urls) {
                controller->OpenHistoryVisitsInNewWindow(panel, urls);
              }});
    }
    if (controller_->archive_pages_) {
      controller_->archive_pages_->AddPage(
          panel, profile.id, profile.off_the_record, post,
          Question(shell, panel, "history.delete.confirmTitle.archives",
                   &LinuxShellController::archive_pages_));
    }
  }
  void OnHistoryPanelGone(int32_t panel) override {
    // Each channel forgets the panel if it is one of its pages; an id it
    // does not hold changes nothing.
    controller_->downloads_pages_->RemovePage(panel);
    if (controller_->history_pages_) {
      controller_->history_pages_->RemovePage(panel);
    }
    if (controller_->archive_pages_) {
      controller_->archive_pages_->RemovePage(panel);
    }
  }
  void OnHistoryPanelRoute(int32_t panel, HistoryRoute route) override {
    if (controller_->archive_pages_) {
      controller_->archive_pages_->SetPageSubpage(
          panel, route == HistoryRoute::kArchived);
    }
  }

 private:
  // The confirmation callback of one channel's page (HistoryPages or
  // ArchivePages): the window's dialog titled by `title_key` with the count,
  // its answer given back to `pages` if the channel is still there.
  template <typename Pages>
  std::function<void(int, int64_t)> Question(
      phi_framework::ShellId shell,
      int32_t panel,
      const char* title_key,
      std::unique_ptr<Pages> LinuxShellController::* pages) {
    return [this, shell, panel, title_key, pages](int count, int64_t request) {
      AskDelete(
          shell, i18n::Tf(title_key, {base::NumberToString(count)}),
          [controller = controller_, panel, request, pages](bool confirmed) {
            if (controller->*pages) {
              (controller->*pages)
                  ->OnDeleteConfirmed(panel, request, confirmed);
            }
          });
    };
  }

  // The page's delete confirmation is its Phi window's dialog, as Mac's is
  // the window's alert (NativeHistoryViewController.swift:74-96): Mac's
  // words, Cancel and a destructive Delete, and no default button so that
  // Return never deletes (PhiAlert.swift:281-283; the overlay page then
  // gives the keyboard to the first button, Cancel). The answer goes back to
  // the page, "no" at once when the dialog is refused.
  void AskDelete(phi_framework::ShellId shell,
                 std::string title,
                 const std::function<void(bool confirmed)>& answer) {
    LinuxShellController* const controller = controller_;
    DialogSpec dialog;
    dialog.title = std::move(title);
    dialog.body = std::string(i18n::T("history.delete.confirmMessage"));
    DialogButton cancel;
    cancel.id = "cancel";
    cancel.label = std::string(i18n::T("app.renameSpaceDialog.cancelButton"));
    DialogButton remove;
    remove.id = "delete";
    remove.label =
        std::string(i18n::T("settings.spaces.deleteConfirmation.deleteButton"));
    remove.destructive = true;
    dialog.buttons = {cancel, remove};
    // The current Space's theme, as Mac's PhiAlert.
    if (const Window* window = controller->FindWindow(shell)) {
      if (const SpaceInfo* space = controller->space_model_.Find(
              controller->SpacesOf(*window).current.id)) {
        dialog.theme = space->theme;
      }
    }
    const uint32_t opened = controller->overlay_manager_.OpenDialog(
        shell, std::move(dialog), [answer](const OverlayResult& result) {
          answer(result.kind == OverlayResult::Kind::kButton &&
                 result.id == "delete");
        });
    if (opened == 0) {
      answer(false);
    }
  }

  LinuxShellController* const controller_;
};

class LinuxShellController::ReaderOfferLink final : public ReaderOfferPort {
 public:
  explicit ReaderOfferLink(LinuxShellController* controller)
      : controller_(controller) {}
  void PostDelayed(int delay_ms, std::function<void()> task) override {
    controller_->PostClosure(delay_ms, std::move(task));
  }
  void Changed(int64_t window, int32_t /*tab*/) override {
    // The Phi windows presenting `window` send their nav slice again (it
    // carries the active tab's value). Copied first: a send may re-enter.
    std::vector<phi_framework::ShellId> shells;
    for (const auto& [shell, shown] : controller_->windows_) {
      if (shown->presented == window) {
        shells.push_back(shell);
      }
    }
    for (phi_framework::ShellId shell : shells) {
      if (Window* shown = controller_->FindWindow(shell)) {
        controller_->SendTabsState(*shown);
      }
    }
  }

 private:
  LinuxShellController* const controller_;
};

// What the downloads pages read and do (DownloadsPages): the shell host's
// rule 60 calls and the client's profile list (SetProfiles). Linux has no
// agent profile to leave out (Mac userAssignableProfiles,
// ProfileManager.swift:110-115).
class LinuxShellController::DownloadsLink final
    : public ProfileDownloadsBackend {
 public:
  explicit DownloadsLink(LinuxShellController* controller)
      : controller_(controller) {}
  int64_t Query(const std::string& profile_ids_json) override {
    return controller_->host_->QueryProfileDownloads(profile_ids_json.c_str());
  }
  bool Act(const std::string& profile_id,
           const std::string& guid,
           const std::string& verb) override {
    return controller_->host_->ProfileDownloadAction(
        profile_id.c_str(), guid.c_str(), verb.c_str());
  }
  std::vector<DownloadsProfile> Profiles() override {
    std::vector<DownloadsProfile> profiles;
    profiles.reserve(controller_->base_state_.profiles.size());
    for (const ProfileInfo& profile : controller_->base_state_.profiles) {
      profiles.push_back({profile.id, profile.name});
    }
    return profiles;
  }

 private:
  LinuxShellController* const controller_;
};

LinuxShellController::LinuxShellController(
    phi_framework::PhiLinuxShellHost* host,
    ResourceLookup lookup,
    uint32_t framework_abi,
    uint32_t shell_abi)
    : host_(host),
      lookup_(lookup),
      feature_host_(std::make_unique<FeatureHost>(this)),
      downloads_ui_(*feature_host_),
      extensions_ui_(*feature_host_),
      pinned_bookmarks_(*feature_host_),
      address_panel_(*feature_host_),
      app_menu_(*feature_host_),
      context_menus_(*feature_host_),
      icon_picker_(*feature_host_),
      group_overview_(*feature_host_),
      tab_search_(*feature_host_, pinned_bookmarks_),
      agent_spaces_(*feature_host_),
      agent_access_(*feature_host_),
      feedback_(
          *feature_host_,
          [this](phi_framework::ShellId shell) {
            host_->ShowShell(shell, /*activate=*/true);
          },
          *host_) {
  base_state_.framework_abi = framework_abi;
  base_state_.shell_abi = shell_abi;
  overlay_manager_.SetModalChangedHandler(
      [this](phi_framework::ShellId shell, bool) { TellOverlayOpen(shell); });
  extensions_ui_.SetMenuChangedHandler(
      [this](phi_framework::ShellId shell) { TellOverlayOpen(shell); });
  reader_link_ = std::make_unique<ReaderLink>(this);
  reader_view_ = std::make_unique<ReaderView>(*reader_link_);
  reader_offer_link_ = std::make_unique<ReaderOfferLink>(this);
  reader_offer_ = std::make_unique<ReaderOffer>(*reader_offer_link_);
  downloads_link_ = std::make_unique<DownloadsLink>(this);
  downloads_pages_ = std::make_unique<DownloadsPages>(
      downloads_link_.get(),
      [this](std::function<void()> work, std::function<void()> done) {
        downloads_off_ui_(std::move(work), std::move(done));
      },
      &PathExists);
  history_panel_link_ = std::make_unique<HistoryPanelLink>(this);
  history_tab_pages_ =
      std::make_unique<HistoryTabPages>(*host_, history_panel_link_.get());
  peek_link_ = std::make_unique<PeekLink>(this);
  peek_ = std::make_unique<Peek>(*peek_link_);
  agent_spaces_.set_url_rules(this);
  agent_spaces_.set_bookmarks(this);
  agent_spaces_.set_user_space_open(&user_space_open_);
  agent_space_link_ = MakeAgentSpaceLink(this);
  agent_spaces_.set_space_management(agent_space_link_.get());
}

void LinuxShellController::OnReaderState(const std::string& payload_json) {
  reader_view_->OnState(payload_json);
}

void LinuxShellController::OnTabDistillable(int64_t /*window_id*/,
                                            int32_t tab,
                                            bool distillable) {
  reader_offer_->OnDistillable(tab, distillable);
}

void LinuxShellController::OnReaderOfferable(const std::string& payload_json) {
  reader_offer_->OnOfferable(payload_json);
}

void LinuxShellController::OnReaderPanelCreated(int64_t panel,
                                                int64_t origin_window,
                                                int32_t origin_tab) {
  // The framework hosts the panel in its origin's shell (shell header rule
  // 57): the client is not asked for one.
  const Window* window = WindowOfInstance(origin_window);
  reader_view_->OnPanelCreated(panel, window ? window->shell : 0, origin_window,
                               origin_tab);
}

void LinuxShellController::SetPeekSettings(bool enabled, PeekSize size) {
  // The switch first: cards that become tabs are not resized on the way.
  peek_->SetEnabled(enabled);
  peek_->SetSize(size);
}

void LinuxShellController::OnPeekCreated(int64_t peek,
                                         int64_t opener_window,
                                         int32_t opener_tab,
                                         bool off_the_record) {
  // The framework hosts the Peek in its opener's shell (shell header rule
  // 59): the client is not asked for one. Shown from a later task.
  if (reader_view_->IsPanel(opener_window)) {
    // A link of a Reader page (rule 59, version 28: the panel names itself
    // as the opener). Mac keeps the Reader's tab out of the strip, so the
    // Peek request has no strip opener and opens as a new tab instead
    // (BrowserState.swift:4229-4235, :5173-5175; an incognito one too,
    // :4230): a tab of the Reader's origin Browser. A panel whose Reader
    // page has not arrived knows no origin: the Peek is closed, as one of an
    // unknown opener (Linux's choice: the framework names no other place).
    const std::optional<ReaderView::Origin> origin =
        reader_view_->OriginOf(opener_window);
    if (origin && origin->shell != 0) {
      peek_->OpenAsNewTab(peek, origin->shell, origin->window);
    } else {
      peek_->OnCreated(peek, 0, opener_window, opener_tab, off_the_record);
    }
    return;
  }
  const Window* window = WindowOfInstance(opener_window);
  peek_->OnCreated(peek, window ? window->shell : 0, opener_window, opener_tab,
                   off_the_record);
}

void LinuxShellController::SetHistoryBackend(HistoryBackend* backend) {
  history_pages_ = backend ? std::make_unique<HistoryPages>(backend) : nullptr;
}

void LinuxShellController::SetContentBlockingBackend(
    ContentBlockingBackend* backend) {
  content_blocking_.SetBackend(backend);
}

void LinuxShellController::OnContentBlockingReply(int64_t request_id,
                                                  bool success,
                                                  const char* payload) {
  content_blocking_.OnReply(request_id, success, payload);
}

void LinuxShellController::OnContentBlockingChanged(const char* profile_id) {
  content_blocking_.OnChanged(profile_id);
}

void LinuxShellController::SetArchiveSource(ArchivePagesPort* source) {
  archive_pages_ = source ? std::make_unique<ArchivePages>(*source) : nullptr;
}

void LinuxShellController::OnArchivesChanged() {
  if (archive_pages_) {
    archive_pages_->OnArchivesChanged();
  }
}

void LinuxShellController::OnHistoryReply(int64_t request_id,
                                          int status,
                                          const char* payload) {
  if (history_pages_) {
    history_pages_->OnHistoryReply(request_id, status, payload);
  }
}

void LinuxShellController::OnHistoryChanged(const char* profile_id,
                                            int change) {
  if (history_pages_) {
    history_pages_->OnHistoryChanged(profile_id, change);
  }
}

void LinuxShellController::OnProfileDownloadsReply(
    int64_t request_id,
    const char* items_json,
    const char* failed_profile_ids_json) {
  downloads_pages_->OnProfileDownloadsReply(request_id, items_json,
                                            failed_profile_ids_json);
}

void LinuxShellController::OnProfileDownloadEvent(const char* profile_id,
                                                  const char* guid,
                                                  int32_t event,
                                                  const char* item_json) {
  downloads_pages_->OnProfileDownloadEvent(profile_id, guid, event, item_json);
}

void LinuxShellController::OnShellPointerZone(phi_framework::ShellId shell,
                                              int32_t zone) {
  if (FindWindow(shell)) {
    host_->PostToShellPage(shell, MakePointerZoneMessage(zone).c_str());
  }
}

void LinuxShellController::OnStoredFaviconReply(int64_t request_id,
                                                const uint8_t* bgra,
                                                int32_t width,
                                                int32_t height) {
  FaviconBitmap bitmap;
  if (bgra && width > 0 && height > 0) {
    bitmap.width = width;
    bitmap.height = height;
    bitmap.bgra.assign(bgra, bgra + static_cast<size_t>(width) *
                                        static_cast<size_t>(height) * 4);
  }
  pinned_bookmarks_.OnStoredFavicon(request_id, bitmap);
}

void LinuxShellController::OnPagePanelReady(phi_framework::ShellId shell,
                                            int32_t panel) {
  peek_->OnPagePanelReady(shell, panel);
  // A downloads panel is the downloads channel's; the History modules
  // ignore the panels that are not their own. The sub-page goes first: the
  // page then starts on it.
  if (downloads_pages_->HasPage(panel)) {
    downloads_pages_->OnPageReady(panel);
    return;
  }
  if (archive_pages_) {
    archive_pages_->OnPageReady(panel);
  }
  if (history_pages_) {
    history_pages_->OnPageReady(panel);
    // The panel names the page in its icon paths.
    history_pages_->OnIconsReady(panel);
  }
}

void LinuxShellController::OnPagePanelMessage(phi_framework::ShellId shell,
                                              int32_t panel,
                                              const char* json_utf8) {
  if (!json_utf8 || peek_->OnPagePanelMessage(shell, panel, json_utf8)) {
    return;
  }
  if (downloads_pages_->HasPage(panel)) {
    downloads_pages_->OnPageMessage(panel, json_utf8);
    return;
  }
  // Each History channel drops the messages that are not its own.
  if (history_pages_) {
    history_pages_->OnPageMessage(panel, json_utf8);
  }
  if (archive_pages_) {
    archive_pages_->OnPageMessage(panel, json_utf8);
  }
}

bool LinuxShellController::ClosePeekOrReaderForBackForward(const Window& window,
                                                           int64_t target) {
  // Reader View rule 11 (Mac SpaceSessionController+Actions.swift:341-357,
  // SidebarHeaderView.swift:944-953 -> BrowserState.swift:5210-5219): Back
  // and Forward aimed at the presented instance's focused tab while it has
  // an open reader close that reader instead. After the agent's lock, which
  // stands before (HandleKey, the page actions' lock check). A Peek shown in
  // the window goes first (Mac
  // SpaceSessionController+Actions.swift:345-346, BrowserState.swift:
  // 4628-4639).
  if (target == 0 || target != window.presented) {
    return false;
  }
  return peek_->CloseForBackForward(window.shell) ||
         reader_view_->CloseForBackForward(ActiveTabId(window.tabs.state()));
}

ReaderTarget LinuxShellController::ReaderTargetOf(const Window& window,
                                                  int32_t tab) const {
  ReaderTarget target;
  target.shell = window.shell;
  target.window = window.presented;
  target.tab = tab;
  target.incognito =
      IsIncognito(window) || PresentsOf(window) == Presents::kIncognitoSpace;
  return target;
}

void LinuxShellController::ToggleReaderView(Window& window) {
  if (window.presented == 0) {
    return;
  }
  reader_view_->Toggle(
      ReaderTargetOf(window, ActiveTabId(window.tabs.state())));
}

void LinuxShellController::OpenReaderViewFromPage(int64_t window_id,
                                                  int64_t tab_id) {
  // Mac BrowserState+Reader.swift:79-83: a tab the window does not hold is
  // ignored. Mac's second lookup, a Peek's own page (:79), is left out:
  // Peek is off on Linux. A Linux choice: the row is offered on a
  // page on screen, so only the presented instance of its Phi window is
  // searched; a Browser no Phi window presents asks nothing.
  const Window* window = WindowOfInstance(window_id);
  if (window == nullptr || window->presented != window_id) {
    return;
  }
  for (const TabItem& tab : window->tabs.state().items) {
    if (tab.id == tab_id) {
      reader_view_->Enter(ReaderTargetOf(*window, tab.id));
      return;
    }
  }
}

void LinuxShellController::OpenLinkAsSplitFromSurface(int64_t surface_window,
                                                      int64_t surface_tab,
                                                      const std::string& url) {
  // Session tab ids are int32 (TabItem::id); a wider one is no tab here.
  if (surface_tab <= 0 || surface_tab > INT32_MAX) {
    return;
  }
  reader_view_->OpenLinkAsSplit(surface_window,
                                static_cast<int32_t>(surface_tab), url);
}

void LinuxShellController::OnDownloadsChanged(phi_framework::ShellId shell) {
  downloads_ui_.OnDownloadsChanged(shell);
}

void LinuxShellController::OnOmniboxResults(int64_t window_id,
                                            const char* json) {
  address_panel_.OnOmniboxResults(window_id, json);
}

void LinuxShellController::OnExtensionsChanged(int64_t window_id) {
  // The framework announces a profile's refreshed list to the one Browser
  // that asked for it (phi_framework_impl.cc, OnExtensionsList), and the
  // action states of `window_id` only; the lists are the framework's cache,
  // so every window reads its presented instance again and sends what
  // changed.
  (void)window_id;
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (const auto& [shell, window] : windows_) {
    shells.push_back(shell);
  }
  extensions_ui_.OnExtensionsChanged(shells);
}

bool LinuxShellController::ExtensionsButtonRectInShell(
    phi_framework::ShellId shell,
    int64_t window_id,
    int32_t* x,
    int32_t* y,
    int32_t* width,
    int32_t* height) {
  // From the page's last report only, no framework call (rule 49); also
  // while the row is faded out: the button is laid out and Mac's notice
  // anchors at it then too.
  // The placeholder window has none.
  const Window* window = FindWindow(shell);
  OverlayRect box;
  if (!window || window_id == 0 || window->presented != window_id ||
      !extensions_ui_.ReportedButton(shell, &box) ||
      window->placeholder.count(window_id) != 0 || !x || !y || !width ||
      !height) {
    return false;
  }
  *x = box.x;
  *y = box.y;
  *width = box.width;
  *height = box.height;
  return true;
}

void LinuxShellController::OnExtensionMenuClosed(uint64_t request) {
  ExtensionsUi::OnMenuClosed(request);
}

void LinuxShellController::SetTabBackend(TabBackend* backend) {
  tab_backend_ = backend;
  pinned_bookmarks_.EnsureModels(spaces_);
  base_state_.has_tabs = backend != nullptr;
  for (auto& [shell, window] : windows_) {
    window->tabs.SetBackend(backend);
    window->state.has_tabs = backend != nullptr;
  }
}

void LinuxShellController::SetSpaces(SpaceSource* source,
                                     InstanceHost* instances) {
  if (spaces_ && spaces_ != source) {
    // Another account's store: the pinned and bookmark actions hold the old
    // one's records. The caller closed every window first. (The
    // same account's store opened again by Try Again goes through
    // ReplaceStore instead: the windows and Incognito Spaces stay.) Its
    // Incognito Spaces end too (Mac SpaceManager.swift:8925-8927). The old
    // source is not called: its owner may have destroyed it already, and
    // the owner stops its notices (OpenDataAccount).
    pinned_bookmarks_.DropModels();
    space_model_.ClearIncognitoSpaces();
  }
  const bool new_store = spaces_ != source;
  spaces_ = source;
  if (new_store) {
    ++store_generation_;  // An end of the old store says nothing.
  }
  instances_host_ = instances;
  if (spaces_) {
    spaces_->SetObserver(&store_observer_);
  }
  pinned_bookmarks_.EnsureModels(spaces_);
  // The list of the store before goes (Mac pushes an empty one when it
  // unbinds an account, SpaceManager.swift:8925-8929); the new one's is
  // published as its Spaces are shown.
  if (new_store) {
    PublishSpaceMenu("[]");
  }
  // The account's rules reach the framework once its store is open
  // (the delegate sets the store after OnFrameworkReady).
  PushRoutingTable();
}

void LinuxShellController::ReplaceStore(SpaceSource* source) {
  // The same account's store again (Mac's Try Again
  // opens the store and the windows follow its read model,
  // AccountDataCore.swift:757-769, SpaceManager.swift:8584-8642). The old
  // source is not called: its owner stopped its notices and destroys it
  // after this.
  pinned_bookmarks_.DropModels();
  spaces_ = source;
  ++store_generation_;  // An end of the old store says nothing.
  if (spaces_) {
    spaces_->SetObserver(&store_observer_);
  }
  pinned_bookmarks_.EnsureModels(spaces_);
  StoreChange all;
  all.spaces = true;
  all.pins = true;
  all.bookmarks = true;
  all.rules = true;
  OnStoreChanged(all);
}

LinuxShellController::Window* LinuxShellController::FindWindow(
    phi_framework::ShellId shell) {
  auto it = windows_.find(shell);
  return it == windows_.end() ? nullptr : it->second.get();
}

LinuxShellController::Window* LinuxShellController::WindowOfInstance(
    int64_t window_id) {
  auto it = instance_shell_.find(window_id);
  return it == instance_shell_.end() ? nullptr : FindWindow(it->second);
}

LinuxShellController::Window& LinuxShellController::AddWindow(
    phi_framework::ShellId shell,
    const std::string& current_space,
    WindowMode mode) {
  auto window = std::make_unique<Window>();
  window->shell = shell;
  window->state = base_state_;
  window->state.mode = mode;
  window->state.current_space = current_space;
  if (mode == WindowMode::kIncognito) {
    // An Incognito window opens with its sidebar shown,
    // whatever is stored (Mac MainSplitViewController.swift:14-20 keeps its
    // own split).
    window->state.sidebar_hidden = false;
  }
  if (!TakesPartInSpaces(*window)) {
    // No Space strip and no New Space form (Mac BrowserState.swift:643-649
    // participatesInSpaces).
    window->state.has_spaces = false;
    window->state.spaces.clear();
    window->state.profiles.clear();
  }
  if (spaces_) {
    // Read when the window opens; windows already open do not follow
    // (Mac ShellSplitViewController.swift:484-495).
    window->state.sidebar_width =
        InitialSidebarWidth(spaces_->LastSidebarWidth());
  }
  window->current_space = current_space;
  window->tabs.SetBackend(tab_backend_);
  Window& added = *window;
  windows_[shell] = std::move(window);
  focus_order_.insert(focus_order_.begin(), shell);
  // A window opened under Balanced never has the corner island; the
  // call comes before ShowShell, which every caller makes later (a shell is
  // not shown until then, header CreateShell). Performance is the default.
  if (base_state_.has_layout_mode &&
      base_state_.layout_mode == LayoutMode::kBalanced) {
    host_->SetShellIslandEnabled(shell, false);
  }
  return added;
}

void LinuxShellController::ForgetWindow(phi_framework::ShellId shell) {
  announced_closes_.erase(shell);
  user_tab_keyboard_.erase(shell);
  auto it = windows_.find(shell);
  if (it == windows_.end()) {
    return;
  }
  std::unique_ptr<Window> window = std::move(it->second);
  windows_.erase(it);
  peek_->OnShellGone(shell);
  if (active_shell_ == shell) {
    active_shell_ = 0;
    if (phi_window_activation_) {
      phi_window_activation_(false);
    }
  }
  if (handoff_life_.WindowClosed(shell)) {
    host_->PostTask(&LinuxShellController::RunHandoffPlaceTask, this,
                    kHandoffReplaceMs);
  }
  // Before any call out: the window is gone for the modules too.
  restore_.ForgetWindow(shell);
  for (auto note = materializing_.begin(); note != materializing_.end();) {
    note = note->second.shell == shell ? materializing_.erase(note)
                                       : std::next(note);
  }
  if (change_rebuild_ && change_rebuild_->rebuilt == 0 &&
      materializing_.count(change_rebuild_->ghost) == 0) {
    EndChangeRebuild(change_rebuild_->ghost,
                     "the window its parked window was rebuilt in closed");
  }
  downloads_ui_.ForgetWindow(shell);
  extensions_ui_.ForgetWindow(shell);
  pinned_bookmarks_.ForgetWindow(shell);
  address_panel_.ForgetWindow(shell);
  app_menu_.ForgetWindow(shell);
  icon_picker_.ForgetWindow(shell);
  if (!AnyPhiWindowOpen()) {
    // Closing the last Phi window quits; a window of another
    // kind would keep the process alive (rule 38), so it goes too. Sign-out
    // (CloseAllWindows) comes here as well (Mac closeNonBrowserWindows).
    CloseAuxiliaryWindows();
  }
  // At once when the window closes (Mac :555-570).
  FlushSidebarWidth(*window);
  // The id is dead (rule 18) and so is everything in the shell; the instances
  // announced their closing already, anything left is dropped.
  window->presented = 0;
  window->state.placeholder_active = false;
  window->tabs.Clear();
  window->state.tabs.clear();
  window->state.groups.clear();
  window->state.splits.clear();
  window->split_styles.clear();
  window->split_style_pushed.clear();
  window->state.nav = NavState();
  window->instances.clear();
  window->placeholder.clear();
  window->closing = false;
  window->current_space.clear();
  window->state.current_space.clear();
  for (auto owner = instance_shell_.begin(); owner != instance_shell_.end();) {
    owner = owner->second == shell ? instance_shell_.erase(owner)
                                   : std::next(owner);
  }
  for (auto pending = pending_.begin(); pending != pending_.end();) {
    if (pending->second.shell != shell) {
      ++pending;
      continue;
    }
    // An Incognito Space's Browser that still comes has no owner: it is
    // closed (forgotten_tokens_).
    if (IsIncognitoSpaceId(pending->second.space)) {
      forgotten_tokens_.insert(pending->first);
    }
    pending = pending_.erase(pending);
  }
  // A Change Profile of this window ends with its request.
  if (profile_change_ && profile_change_->shell == shell) {
    DropProfileChange();
  }
  // So does an agent's open that waited for a Browser here.
  FailUserSpaceWaits(shell, std::string());
  space_model_.RemoveShell(shell);
  // The Incognito Spaces it alone held go (Mac reapIncognitoSpaceIfWindowless).
  PostReap();
  focus_order_.erase(
      std::remove(focus_order_.begin(), focus_order_.end(), shell),
      focus_order_.end());
  FollowShownSpaces();
  closed_.push_back(std::move(window));
  // Last: the answers of what was open may re-enter.
  overlay_manager_.OnShellGone(shell);
}

phi_framework::ShellId LinuxShellController::FocusedShell() const {
  return focus_order_.empty() ? 0 : focus_order_.front();
}

phi_framework::ShellId LinuxShellController::FocusedNormalShell() const {
  for (const phi_framework::ShellId shell : focus_order_) {
    const auto it = windows_.find(shell);
    // "The last used normal window" is its own question (a link, the
    // settings' profile, a new window's Space), kept on the mode.
    if (it != windows_.end() && !IsIncognito(*it->second)) {
      return shell;
    }
  }
  return 0;
}

std::string LinuxShellController::StartupSpace() const {
  // As Mac: the Space last switched to (AccountUserDefaults.activeSpaceId,
  // SpaceManager.swift:8350), else the default Space; one the list no longer
  // has is not used.
  std::string last = spaces_->LastActiveSpace();
  if (!last.empty() && space_model_.Find(last)) {
    return last;
  }
  return DefaultSpaceId();
}

void LinuxShellController::SendSpacesState(Window& window) {
  window.state.current_space = window.current_space;
  SendState(window, StateSlices::kSpaces);
  // The overlay draws dark while the current Space is an Incognito Space:
  // told when the kind changes.
  const bool incognito_space = IsIncognitoSpaceId(window.current_space);
  if (incognito_space != window.overlay_in_incognito_space) {
    window.overlay_in_incognito_space = incognito_space;
    host_->PostToOverlay(
        window.shell,
        MakeOverlayShell(window.shell, window.state.mode, incognito_space)
            .c_str());
  }
  // The fog follows the window's current Space.
  UpdateAgentFog(window);
}

namespace {

// "#RRGGBB", what the store keeps in a Space's colour.
bool IsHexColor(const std::string& color) {
  if (color.size() != 7 || color[0] != '#') {
    return false;
  }
  for (size_t i = 1; i < color.size(); ++i) {
    const char c = color[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

}  // namespace

// The creation both entries share (the strip's form and the settings
// window's dialog): nullptr when the Space was made and `shell`'s window shows
// it, else why not (nothing is left half-made).
const char* LinuxShellController::MakeSpace(phi_framework::ShellId shell,
                                            const std::string& name,
                                            const std::string& icon,
                                            const std::string& theme,
                                            const std::string& color,
                                            const std::string& profile) {
  Window* window = FindWindow(shell);
  if (!window) {
    return "no such window";
  }
  if (!SpacesEnabled()) {
    return "Spaces are not on";
  }
  if (!IsBuiltInThemeId(theme) || !IsHexColor(color)) {
    return "the theme or the colour is not one the form can send";
  }
  // The profile is the form's choice (Mac
  // CreateSpacePanel.swift:435-440). One the client does not list is
  // refused, never replaced by another.
  if (!ListsProfile(profile)) {
    return "the profile is not one the client lists";
  }
  // The source Space: the one this window shows; the new one goes after
  // it (the store appends it when the list no longer has it, Mac
  // afterSpaceId).
  // From an Incognito Space it is appended: the store never sees its id.
  const std::string current = SpacesOf(*window).current.id;
  const std::string source =
      IsIncognitoSpaceId(current) ? std::string() : current;
  SpaceInfo made;
  made.name = TrimSpaces(name);
  if (made.name.empty()) {
    // Mac CreateSpacePanel.swift:431-433.
    made.name =
        i18n::Tf("sidebar.createSpace.defaultName",
                 {base::NumberToString(space_model_.spaces().size() + 1)});
  }
  // Mac's create path stores what its form sends (SpaceManager.swift:
  // 5936-5953), and the form sends only a value of its picker; anything else
  // gets the default icon, the gate of an icon change (IsSpaceIconValue).
  made.icon = IsSpaceIconValue(icon) ? icon : kDefaultSpaceIcon;
  made.theme = theme;
  made.color = color;
  made.profile_id = profile;
  const std::string id = spaces_->CreateSpace(made, source);
  if (id.empty()) {
    return "the local store did not take it";
  }
  RefreshSpaces();
  // Only the window that made it goes to it.
  SelectSpace(shell, id);
  window = FindWindow(shell);
  if (!window) {
    return nullptr;
  }
  if (SpacesOf(*window).current.id != id) {
    // The framework refused its Browser (RequestBrowser answered 0: the
    // profile cannot be had). The window stayed where it was; the Space is
    // taken back so that no half-made one is left in the list.
    spaces_->DeleteSpace(id, std::string());
    RefreshSpaces();
    return "no Browser could be asked for in its profile";
  }
  return nullptr;
}

void LinuxShellController::CreateSpace(phi_framework::ShellId shell,
                                       const PageAction& action) {
  if (!FindWindow(shell)) {
    return;
  }
  const char* why = MakeSpace(shell, action.name, action.icon, action.theme,
                              action.color, action.profile);
  if (why) {
    std::fprintf(stderr, "[PhiClient] create Space refused: %s\n", why);
  }
  // The window may be gone after the switch (nothing to tell then).
  if (FindWindow(shell)) {
    host_->PostToShellPage(
        shell, MakeSpaceCreateResultMessage(why == nullptr).c_str());
  }
}

bool LinuxShellController::CreateSpaceForSettings(const std::string& name,
                                                  const std::string& profile,
                                                  const std::string& icon,
                                                  const std::string& theme,
                                                  const std::string& color) {
  // Mac makes it after the active Space and brings it to the front of the
  // focused window (CreateSpacePanel.swift:428-444, :462-476, :560-565);
  // here the Phi window used last (never the settings window, which is not
  // one; never an incognito window, which cannot show a normal Space).
  const phi_framework::ShellId shell = FocusedNormalShell();
  const char* why = shell == 0
                        ? "no Phi window to make it in"
                        : MakeSpace(shell, name, icon, theme, color, profile);
  if (why) {
    std::fprintf(stderr, "[PhiClient] create Space refused: %s\n", why);
  }
  return why == nullptr;
}

void LinuxShellController::PresentSpaceInstance(phi_framework::ShellId shell,
                                                const std::string& space_id,
                                                int64_t window_id) {
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  window->current_space = space_id;
  PresentInstanceIn(shell, window_id);
}

void LinuxShellController::PresentInstanceIn(phi_framework::ShellId shell,
                                             int64_t window_id) {
  // Recorded first: PresentInstance may re-enter (as in
  // OnBrowserWindowCreated).
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  window->presented = window_id;
  const bool presented = host_->PresentInstance(shell, window_id);
  window = FindWindow(shell);
  if (!window || window->presented != window_id) {
    return;
  }
  if (!presented) {
    window->presented = 0;
    FollowShownSpaces();
    return;
  }
  restored_siblings_.erase(window_id);
  SendPlaceholderState(shell);
  SyncTabs(shell);
  downloads_ui_.OnBrowserPresented(shell);
  OnPhiInstancePresented(window_id);
  FollowShownSpaces();
}

void LinuxShellController::OnPhiInstancePresented(int64_t window_id) {
  if (!onboarding_) {
    return;
  }
  // A link given to the program behind the gate was dropped by the
  // framework; nothing is carried into the Phi window.
  onboarding_->ReleaseClose();
}

void LinuxShellController::ForgetLoginBrowser() {
  if (login_token_ != 0) {
    forgotten_tokens_.insert(login_token_);
    login_token_ = 0;
  }
}

void LinuxShellController::ExpectSignInWindowBrowser(uint64_t token) {
  if (sign_in_.token != 0 && sign_in_.token != token) {
    forgotten_tokens_.insert(sign_in_.token);
  }
  sign_in_.token = token;
}

void LinuxShellController::CloseSignInWindow() {
  if (sign_in_.token != 0) {
    // Still on its way: closed when it comes, never given a window.
    forgotten_tokens_.insert(sign_in_.token);
    sign_in_.token = 0;
  }
  // Its Browser goes with the window (rule 16) and is no longer the sign-in's:
  // its closing notice reaches nobody, and a sign-in started again at once
  // gets a clean slot.
  sign_in_.browser = 0;
  const phi_framework::ShellId shell = sign_in_.shell;
  if (shell == 0) {
    return;
  }
  sign_in_.shell = 0;
  sign_in_.view = LoginView::kDone;  // Never presented again.
  // From a task: this may come from inside a framework callback (the auth
  // callback's navigation, a Browser's close). A forced close: no
  // beforeunload, its Browser goes with it (rules 5, 16, 20). Posted before
  // the framework posts the new tab page's load into the callback's tab
  // (as HideLoginBrowser's task), it runs first: that page is never shown.
  PostClosure(0, [this, shell] {
    if (sign_in_shells_.erase(shell) != 0) {
      host_->CloseShell(shell);
    }
  });
}

phi_framework::ShellId LinuxShellController::ClaimSignInBrowser(
    int64_t window_id,
    uint64_t token) {
  if (window_id <= 0 || token == 0 || token != sign_in_.token) {
    return 0;
  }
  sign_in_.token = 0;
  // A Phi-kind window of its own, made hidden (rule 38):
  // shown only once its Browser has committed a web page. Not AddWindow:
  // it is no Phi window of the lists, the record or the last-window count.
  // 640 x 800, the onboarding's design size.
  const phi_framework::ShellId shell =
      host_->CreateShell(kSignInWindowWidth, kSignInWindowHeight);
  if (shell == 0) {
    // Never 0 for it (a bare Chromium window with the new tab page, rule
    // 12): held and closed as a forgotten sign-in's Browser (the caller's
    // next branch); the sign-in ends, told from a task (nothing may close
    // a Browser inside this callback).
    forgotten_tokens_.insert(token);
    PostClosure(0, [this] {
      if (sign_in_listener_) {
        sign_in_listener_->OnSignInWindowBrowserGone();
      }
    });
    return 0;
  }
  sign_in_shells_.insert(shell);
  sign_in_ = SignInWindow();
  sign_in_.shell = shell;
  sign_in_.browser = window_id;
  instance_shell_[window_id] = shell;
  return shell;
}

void LinuxShellController::PresentSignInWindowOnCommit(
    const phi_framework::WindowSnapshotView& snapshot) {
  if (sign_in_.view != LoginView::kUnseen || sign_in_.shell == 0 ||
      !ActiveTabCommittedWebPage(snapshot)) {
    return;
  }
  sign_in_.committed = true;
  PresentSignInWindowWhenPlaced();
}

void LinuxShellController::PresentSignInWindowWhenPlaced() {
  // Both, in either order: the identity page has committed (never the
  // new tab page) and the page has put it below the drag strip, so the
  // strip is there from the window's first frame. No timer: an area that
  // never comes leaves the window hidden, and the settings page's Cancel
  // ends the sign-in.
  if (sign_in_.view != LoginView::kUnseen || sign_in_.shell == 0 ||
      !sign_in_.committed || !sign_in_.area_known) {
    return;
  }
  const phi_framework::ShellId shell = sign_in_.shell;
  if (!host_->PresentInstance(shell, sign_in_.browser)) {
    return;
  }
  sign_in_.view = LoginView::kShown;
  // Presented first, then the window shows: the identity page is what it
  // shows from its first frame, never the new tab page.
  host_->ShowShell(shell, /*activate=*/true);
  host_->FocusPresentedInstance(shell);
}

void LinuxShellController::SignInWindowClosedByUser() {
  if (sign_in_.shell == 0 && sign_in_.token == 0) {
    return;
  }
  // Closed first: the listener may start a sign-in again at once, whose
  // token must not be forgotten here.
  CloseSignInWindow();
  if (sign_in_listener_) {
    sign_in_listener_->OnSignInWindowClosedByUser();
  }
}

void LinuxShellController::RunStrayCloserTask(void* context) {
  std::unique_ptr<PostedStrayWindow> posted(
      static_cast<PostedStrayWindow*>(context));
  LinuxShellController* controller = posted->controller;
  // Still there: a Browser that closed meanwhile is not closed again.
  if (controller->stray_pending_.erase(posted->window) != 0 &&
      controller->stray_closer_) {
    controller->stray_closer_(posted->window);
  }
}

void LinuxShellController::RunCloseStrayWindowTask(void* context) {
  std::unique_ptr<PostedStray> posted(static_cast<PostedStray*>(context));
  LinuxShellController* controller = posted->controller;
  if (controller->instance_shell_.count(posted->window) != 0) {
    controller->host_->CloseInstanceWithoutUnload(posted->shell,
                                                  posted->window);
  }
  // The Browser's own end may not be announced yet: it, and the window's
  // other discarded Browsers, do not count as the window's.
  const Window* window = controller->FindWindow(posted->shell);
  if (!window || window->closing || !controller->HoldsOnlyDiscarded(*window)) {
    return;
  }
  // A window asked to close stays among the windows until its shell is gone
  // (shell header rules 17-18): it is not the one that remains, so of
  // several such windows the last one stays. The one that
  // stays gets a Browser of its Space (Mac
  // openPersistedSpaceIfDiscardLeftNoWindow, SpaceManager.swift:4494-4513,
  // without its two-second wait, PhiChromiumCoordinator.swift:2904-2929).
  if (controller->AnotherWindowStays(posted->shell)) {
    controller->RequestShellClose(posted->shell);
  } else {
    controller->RequestBrowserForShownSpace(posted->shell);
  }
}

bool LinuxShellController::HoldsOnlyDiscarded(const Window& window) const {
  for (const int64_t instance : window.instances) {
    if (discarded_restored_.count(instance) == 0) {
      return false;  // A Browser that stays, or one still being created.
    }
  }
  // A Browser asked for this window is on its way (Mac
  // slotHoldsOrAwaitsWindow, SpaceManager.swift:1628-1632).
  for (const auto& [token, request] : pending_) {
    if (request.shell == window.shell) {
      return false;
    }
  }
  return true;
}

bool LinuxShellController::AnotherWindowStays(
    phi_framework::ShellId shell) const {
  for (const auto& [id, other] : windows_) {
    if (id != shell && !other->closing) {
      return true;
    }
  }
  return false;
}

void LinuxShellController::RequestBrowserForShownSpace(
    phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  // The Space the window shows, else the startup Space (which the startup
  // window's branch asks for).
  std::string space = window->current_space;
  if (!space_model_.Find(space)) {
    space = StartupSpace();
    window->current_space = space;
    SendSpacesState(*window);
  }
  const std::string profile = ProfileOfSpace(space);
  const uint64_t token = instances_host_->RequestSpaceBrowser(profile.c_str());
  if (token != 0) {
    pending_[token] = {shell, space, {}};
  } else {
    LogRefusedRequest(space, profile);
  }
}

void LinuxShellController::RunCloseStrayTask(void* context) {
  std::unique_ptr<PostedStray> posted(static_cast<PostedStray*>(context));
  LinuxShellController* controller = posted->controller;
  // Gone already (the shell closed, or the Browser did): nothing to close.
  if (controller->instance_shell_.count(posted->window) != 0) {
    controller->host_->CloseInstanceWithoutUnload(posted->shell,
                                                  posted->window);
  }
}

void LinuxShellController::RunLoginReadyTask(void* context) {
  std::unique_ptr<PostedLogin> posted(static_cast<PostedLogin*>(context));
  LinuxShellController* controller = posted->controller;
  if (controller->login_browser_ == posted->window &&
      controller->login_listener_) {
    controller->login_listener_->OnLoginBrowserReady(posted->window);
  }
}

void LinuxShellController::HideLoginBrowser() {
  if (sign_in_.browser != 0) {
    // The fresh sign-in's window closes from a task, shown or not:
    // unpresented, it would show the shell page, which has nothing for
    // it. The sign-in itself goes on (the code is exchanged).
    CloseSignInWindow();
  }
  if (login_browser_ == 0) {
    return;
  }
  const bool shown = login_view_ == LoginView::kShown;
  login_view_ = LoginView::kDone;  // Never presented after this.
  if (!shown) {
    return;  // Never on screen: nothing to take away.
  }
  // From a task: the framework's callback is still on the stack. Posted to
  // the same UI sequence before the framework posts the new tab page's load
  // (linux_shell_host.cc:421-426, the throttle :118), it runs first unless a
  // nested run loop defers it (it is non-nestable). The new tab page does
  // load into it (the framework never held that page back:
  // shell_kind.cc HeldBrowserMayLoad; and it no longer holds this Browser
  // at all, shell_registry.cc IsHeldInstance), but it is never on screen:
  // unpresenting hides the instance's widget (shell_window.cc
  // SetInstanceShown: widget->Hide()) and the Browser is not presented
  // again (kDone).
  host_->PostTask(&LinuxShellController::RunHideLoginTask,
                  new PostedLogin{this, login_browser_}, 0);
}

void LinuxShellController::PresentLoginBrowserOnCommit(
    const phi_framework::WindowSnapshotView& snapshot) {
  if (login_view_ != LoginView::kUnseen || !onboarding_ ||
      onboarding_->shell() == 0) {
    return;
  }
  if (ActiveTabCommittedWebPage(snapshot) &&
      host_->PresentInstance(onboarding_->shell(), login_browser_)) {
    login_view_ = LoginView::kShown;
    if (login_listener_) {
      login_listener_->OnLoginBrowserShown(login_browser_);
    }
  }
}

void LinuxShellController::RunHideLoginTask(void* context) {
  std::unique_ptr<PostedLogin> posted(static_cast<PostedLogin*>(context));
  LinuxShellController* controller = posted->controller;
  if (controller->login_browser_ == posted->window && controller->onboarding_ &&
      controller->onboarding_->shell() != 0) {
    controller->host_->UnpresentInstance(controller->onboarding_->shell());
  }
}

void LinuxShellController::RunOnboardingReleaseTask(void* context) {
  std::unique_ptr<PostedRelease> posted(static_cast<PostedRelease*>(context));
  LinuxShellController* controller = posted->controller;
  if (controller->onboarding_ &&
      posted->generation == controller->hold_generation_) {
    controller->onboarding_->ReleaseClose();
  }
}

void LinuxShellController::SetLoginArea(const ContentRect& area) {
  if (!onboarding_ || onboarding_->shell() == 0) {
    return;
  }
  // Cut to the window (the fitted window is never larger than its design
  // size): the framework passes a rectangle on as it is.
  const int32_t width = std::min(area.width, OnboardingWindow::kWidth - area.x);
  const int32_t height =
      std::min(area.height, OnboardingWindow::kHeight - area.y);
  if (area.x < 0 || area.y < 0 || width <= 0 || height <= 0) {
    return;
  }
  host_->SetShellContentRect(onboarding_->shell(), area.x, area.y, width,
                             height);
}

void LinuxShellController::SelectSpace(phi_framework::ShellId shell,
                                       const std::string& space_id,
                                       bool take_focus) {
  Window* window = FindWindow(shell);
  // A window that takes no part in Spaces shows none and is not switched to
  // one (Mac: the Space switching UI needs
  // participatesInSpaces, SidebarViewController.swift:800).
  if (!SpacesEnabled() || !window || !TakesPartInSpaces(*window) ||
      space_id == window->current_space) {
    return;
  }
  // An agent Space only in the window that hosts its task's Browser
  // (Mac SpaceManager.swift:13740-13743): its instance is that Browser.
  const SpaceModel::AgentSpace* agent = space_model_.FindAgentSpace(space_id);
  if (agent && agent->host != shell) {
    return;
  }
  const bool agent_space = agent != nullptr;
  const SpaceInfo* space = agent ? &agent->info : space_model_.Find(space_id);
  if (!space) {
    return;
  }
  const int64_t instance =
      agent ? agent->window : space_model_.InstanceOf(shell, space_id);
  bool pending = false;
  for (const auto& [token, request] : pending_) {
    pending = pending || (request.shell == shell && request.space == space_id);
  }
  // A parked window being rebuilt for it: no second attempt (Mac's repeat
  // gate, SpaceManager.swift:10183-10188).
  for (const auto& [ghost, note] : materializing_) {
    pending = pending || (note.shell == shell && note.space == space_id);
  }
  // A Space whose window this Phi window's saved entry parked: that window is
  // rebuilt instead of a fresh one (Mac SpaceManager.swift:11019-11032).
  const std::optional<int64_t> ghost = instance == 0 && !pending && !agent_space
                                           ? restore_.GhostFor(shell, space_id)
                                           : std::nullopt;
  if (ghost) {
    StartMaterialize(shell, space_id, *ghost);
  } else if (instance == 0 && !pending) {
    // A Browser in the Space's own profile; an Incognito Space's
    // off the record, in the session they all share (phi_framework_api.h
    // CreateRequest::incognito). A refusal (the profile cannot be had)
    // leaves the window where it is. The profile id is copied first: the
    // host may re-enter.
    const std::string profile = space->profile_id;
    const uint64_t token =
        IsIncognitoSpaceId(space_id)
            ? instances_host_->RequestIncognitoSpaceBrowser()
            : instances_host_->RequestSpaceBrowser(profile.c_str());
    if (token == 0) {
      // The window stays on the Space it shows, with nothing on screen: Mac
      // goes back to the Space shown before when a spawn fails
      // (SpaceManager.swift:10610-10628) and says so in its log only, the two
      // failures apart as its ghost materialization log does (:4331-4346).
      LogRefusedRequest(space_id, profile);
      return;
    }
    pending_[token] = {shell, space_id, {}};
    window = FindWindow(shell);
    if (!window) {
      return;
    }
  }
  // The sidebar changes first; with an instance the page area follows
  // at once.
  // The Space before is the last normal one (Mac SpaceManager.swift:
  // 5163-5171), and an Incognito Space is never saved as the last active
  // one (:8530). Nor is an agent Space, which is never stored
  // (Mac retreats to lastRegularSpaceId, :7126-7127).
  if (!IsIncognitoSpaceId(window->current_space) &&
      !IsAgentSpaceId(window->current_space)) {
    window->previous_space = window->current_space;
    std::erase(window->left_spaces, window->current_space);
    window->left_spaces.insert(window->left_spaces.begin(),
                               window->current_space);
  }
  window->current_space = space_id;
  if (!IsIncognitoSpaceId(space_id) && !agent_space) {
    spaces_->SaveLastActiveSpace(space_id);
  }
  // A Space switch (Mac SpaceManager.swift:10112-10115).
  WriteRestoreRecord();
  SendSpacesState(*window);
  // What is open for the Space left closes (a menu; a dialog is modal),
  // Chromium's extension popup and menu of its instance too. The calls may
  // re-enter.
  extensions_ui_.CloseChromiumUi(shell);
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  overlay_manager_.OnSpaceSwitched(shell);
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  if (instance != 0) {
    PresentSpaceInstance(shell, space_id, instance);
    window = FindWindow(shell);
    // Not into the agent's page while the fog holds the keyboard (the shell
    // keeps it there).
    if (take_focus && window && window->presented == instance &&
        !AgentLocked(*window)) {
      host_->FocusPresentedInstance(shell);
      // Then the card shown over the page takes it (Mac PeekPanelController.
      // swift:492-500, :588-594: the card comes back with focusContent), or
      // else the focused tab's reader (Mac SpaceSessionController.swift:
      // 1183-1191); nothing for a hidden one. Looked up again: the calls may
      // re-enter.
      const bool card = FindWindow(shell) && peek_->FocusShown(shell);
      window = FindWindow(shell);
      if (card || !window) {
        // The card has it, or the window is gone.
      } else if (const int64_t reader = FocusedReader(*window, instance)) {
        host_->FocusPanel(shell, reader);
      } else if (window->presented == instance) {
        // Or its History page (Mac focusWebContent,
        // WebContentViewController.swift:768-785).
        history_tab_pages_->Focus(shell, ActiveTabId(window->tabs.state()));
      }
    }
    if (agent_space) {
      // Watching: what was unseen is seen (Mac userDidSurface,
      // AgentSpaceManager.swift:949-952). The agent keeps its control.
      agent_spaces_.OnSpaceShown(space_id);
    }
  } else {
    // No instance yet: the leaving one is hidden now and the content
    // area stays empty until the new Browser is presented (shell ABI 6, rule
    // 26). Recorded first: the call may re-enter.
    window = FindWindow(shell);
    if (!window) {
      return;
    }
    window->presented = 0;
    host_->UnpresentInstance(shell);
    SendPlaceholderState(shell);
    SyncTabs(shell);
    downloads_ui_.OnNothingPresented(shell);
    FollowShownSpaces();
  }
}

std::string LinuxShellController::NewIncognitoSpace(
    phi_framework::ShellId shell) {
  // Not while the gate is shut (as New Incognito Window).
  if (!SpacesEnabled() || (gate_ && !gate_->CanOpenPhiWindow())) {
    return std::string();
  }
  // The window in use; from one that takes no part in Spaces, the normal Phi
  // window used last (Mac currentSpacesSlot falls back to keySlot,
  // AppController+Menu.swift:2694-2697). With none, nothing: no path opens
  // a window on an Incognito Space yet (Mac opens one,
  // :2912-2937).
  const Window* window = FindWindow(shell);
  if (!window || !TakesPartInSpaces(*window)) {
    shell = FocusedNormalShell();
    if (!FindWindow(shell)) {
      return std::string();
    }
  }
  // Mac AppController+Menu.swift:2903-2911: made, every strip told, and the
  // window switched to it.
  std::string id = space_model_.AddIncognitoSpace();
  SendSpaceList();
  SelectSpace(shell, id);
  window = FindWindow(shell);
  if (window && window->current_space == id) {
    return id;
  }
  // The window moved on again inside a call out after its Browser was
  // asked for: the Space stays, the Browser comes to it.
  const bool requested =
      std::any_of(pending_.begin(), pending_.end(),
                  [&](const auto& entry) { return entry.second.space == id; });
  if (window && requested) {
    return id;
  }
  // Its Browser could not be asked for, or the window went meanwhile: the
  // whole action is undone (Mac :2918-2936), nothing of it is left.
  VoidIncognitoRequests(id);
  space_model_.RemoveIncognitoSpace(id);
  SendSpaceList();
  return std::string();
}

void LinuxShellController::LogRefusedRequest(
    const std::string& space_id,
    const std::string& profile_id) const {
  std::fprintf(
      stderr, "[PhiClient] no Browser could be requested for Space %s: %s\n",
      space_id.c_str(),
      ListsProfile(profile_id) ? "the framework answered 0"
                               : "its profile is not one the client lists");
}

std::string LinuxShellController::SpaceForProfile(
    const std::string& profile_id,
    phi_framework::ShellId except) const {
  // Mac SpaceManager.swift:4513-4537: a Space bound to the profile that a
  // window shows, the key window's first, then the strip's first one (the
  // Incognito Spaces included, as Mac's `spaces`: only the Incognito Spaces'
  // own profile finds one).
  for (phi_framework::ShellId shell : focus_order_) {
    auto it = windows_.find(shell);
    if (shell == except || it == windows_.end()) {
      continue;
    }
    const SpaceInfo* shown =
        space_model_.Find(SpacesOf(*it->second).current.id);
    if (shown && shown->profile_id == profile_id) {
      return shown->id;
    }
  }
  for (const SpaceInfo& space : space_model_.listed()) {
    if (space.profile_id == profile_id) {
      return space.id;
    }
  }
  return std::string();
}

phi_framework::ShellId LinuxShellController::OpenNewWindow(
    int64_t window_id,
    const std::string& restored_space,
    bool restored,
    std::optional<size_t> entry) {
  // The Space the closed window was in, else the Space of the window
  // used last (Mac COORD:2824-2826 keySlot.activeSpaceId).
  std::string space;
  // Only a stored Space is taken: never an Incognito or an agent's (Mac
  // restoredSpaceTarget, SpaceManager.swift:4574-4575).
  const bool stamped =
      !restored_space.empty() && space_model_.FindStored(restored_space);
  if (stamped) {
    space = restored_space;
  } else if (Window* used = FindWindow(FocusedNormalShell())) {
    space = SpacesOf(*used).current.id;
  }
  if (space.empty()) {
    space = StartupSpace();
  }
  const phi_framework::ShellId shell = CreateRestoredShell(entry);
  if (shell == 0) {
    return 0;  // The Browser shows its own window (the fallback path).
  }
  Window& window = AddWindow(shell, space);
  window.instances.insert(window_id);
  instance_shell_[window_id] = shell;
  if ((restored || !restored_space.empty()) && !stamped) {
    // Its fallback Space is steered off a parked one once its profile is
    // known (OnSpaceBrowserCreated). On its stamped Space it stays, also one
    // another window has parked: Mac's restoredSpaceTarget branch mints the
    // slot there (PhiChromiumCoordinator.swift:2889-2911); only the last
    // fallback steers (fallbackMintSpaceId, :2933-2947).
    reopened_.insert(window_id);
  }
  if (restored) {
    // Not the window in use: the landing window keeps that place.
    focus_order_.erase(
        std::remove(focus_order_.begin(), focus_order_.end(), shell),
        focus_order_.end());
    focus_order_.push_back(shell);
  }
  // Shown and given the keyboard, as a window the user just asked for; a
  // restored one is shown without it.
  host_->ShowShell(shell, /*activate=*/!restored);
  return FindWindow(shell) ? shell : 0;
}

phi_framework::ShellId LinuxShellController::PlaceUndoCloseMember(
    int64_t window_id,
    const Creation& creation) {
  if (auto it = close_windows_.find(creation.window_close_id);
      it != close_windows_.end()) {
    const phi_framework::ShellId shell = it->second;
    Window* window = FindWindow(shell);
    if (window && !window->closing) {
      // Joins as a Space instance, not shown (Mac concealsRestoredSibling,
      // PhiChromiumCoordinator.swift:2984-3004).
      window->instances.insert(window_id);
      instance_shell_[window_id] = shell;
      undo_close_members_[window_id] = creation.restored_space;
      return shell;
    }
    // That window is gone: this member opens another (Mac
    // WindowCloseUndoRoutingTests.swift:167-174).
    close_windows_.erase(it);
  }
  const phi_framework::ShellId shell =
      OpenNewWindow(window_id, creation.restored_space, /*restored=*/false);
  // On its own Space, also one another window has parked: Mac's branch for a
  // member mints the slot there (PhiChromiumCoordinator.swift:2889-2915);
  // only its last fallback steers off a parked Space (:2947).
  reopened_.erase(window_id);
  if (shell != 0) {
    close_windows_[creation.window_close_id] = shell;
  }
  return shell;
}

phi_framework::ShellId LinuxShellController::DiscardUndoCloseMember(
    int64_t window_id,
    const Creation& creation,
    const char* why) {
  std::fprintf(stderr,
               "[PhiClient] undo close: Browser %lld of close %s has no Space "
               "to return to (%s); closing it without recording\n",
               static_cast<long long>(window_id),
               creation.window_close_id.c_str(), why);
  // Held where the user is (the window used last that is not closing), never
  // in a window an Undo Close is bringing back: a new window is first in the
  // focus order before it is ever used, and the member is none of its.
  std::set<phi_framework::ShellId> brought_back;
  for (const auto& [close_id, opened] : close_windows_) {
    brought_back.insert(opened);
  }
  phi_framework::ShellId shell = 0;
  for (const phi_framework::ShellId candidate : focus_order_) {
    const Window* window = FindWindow(candidate);
    if (window && !IsIncognito(*window) && !window->closing &&
        brought_back.count(candidate) == 0) {
      shell = candidate;
      break;
    }
  }
  if (Window* window = FindWindow(shell)) {
    window->instances.insert(window_id);
    instance_shell_[window_id] = shell;
    kept_hidden_.insert(window_id);
  } else {
    stray_pending_.insert(window_id);
  }
  host_->PostTask(&LinuxShellController::RunDiscardTask,
                  new PostedStray{this, shell, window_id}, 0);
  return shell;
}

void LinuxShellController::RunDiscardTask(void* context) {
  std::unique_ptr<PostedStray> posted(static_cast<PostedStray*>(context));
  LinuxShellController* controller = posted->controller;
  const int64_t window = posted->window;
  // Gone already (it closed, or its shell did): nothing to mark or close.
  if (posted->shell == 0) {
    if (controller->stray_pending_.erase(window) != 0 &&
        controller->stray_closer_) {
      controller->instances_host_->MarkWindowRecordsNothingOnClose(window);
      controller->stray_closer_(window);
    }
    return;
  }
  auto owner = controller->instance_shell_.find(window);
  if (owner == controller->instance_shell_.end()) {
    return;
  }
  // Marked first, so that its close puts nothing on the recently-closed
  // list (Mac closeDiscardedWindow, SpaceManager.swift:4633-4639).
  controller->instances_host_->MarkWindowRecordsNothingOnClose(window);
  controller->host_->CloseInstanceWithoutUnload(owner->second, window);
}

std::vector<session_restore::SpaceCandidate> LinuxShellController::KnownSpaces()
    const {
  std::vector<session_restore::SpaceCandidate> known;
  for (const SpaceInfo& space : space_model_.listed()) {
    known.push_back({space.id, space.profile_id,
                     space_model_.FindStored(space.id) != nullptr});
  }
  for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
    known.push_back({agent.info.id, agent.info.profile_id, false});
  }
  return known;
}

phi_framework::ShellId LinuxShellController::PlaceRestoredBrowser(
    int64_t window_id,
    const session_restore::Claim& claim) {
  const session_restore::RestoreEntry& entry = restore_.record()[claim.entry];
  // A window asked to close (it held only discarded Browsers) is no
  // longer the entry's: a member a later replay brings gets a window of its
  // own, and the members after it follow it there (Mac f616b194
  // drops the slot from restoredSlotsByIndex once its last window leaves,
  // removeSlot, SpaceManager.swift:1341-1359, and slotForRestoreIndex mints
  // a new one).
  phi_framework::ShellId shell = restore_.WindowOf(claim.entry);
  if (const Window* bound = FindWindow(shell); !bound || bound->closing) {
    shell = 0;
  }
  const Window* startup = FindWindow(startup_shell_);
  if (shell == 0 && claim.entry == restore_.landing_entry() && startup &&
      !startup->closing && startup->instances.empty()) {
    // The startup window is the landing entry's, unless a
    // Browser the record does not hold took it first.
    shell = startup_shell_;
    startup_taken_ = true;
    BindEntryWindow(claim.entry, shell);
  }
  // Mac PhiChromiumCoordinator.swift:2879: one line per claim.
  std::fprintf(stderr,
               "[PhiClient] session restore: Browser %lld (was %lld) claimed "
               "by its id: entry %zu, Space %s (the entry showed %s)\n",
               static_cast<long long>(window_id),
               static_cast<long long>(claim.window_id), claim.entry,
               claim.space.c_str(), entry.active_space.c_str());
  restore_claims_[window_id] = claim.space;
  if (shell == 0) {
    // The entry's own window, on the Space it showed (Mac slotForRestoreIndex,
    // SpaceManager.swift:2999-3006).
    const std::string space = space_model_.FindStored(entry.active_space)
                                  ? entry.active_space
                                  : claim.space;
    shell = OpenNewWindow(window_id, space, /*restored=*/true, claim.entry);
    if (shell == 0) {
      restore_claims_.erase(window_id);
      return 0;
    }
    BindEntryWindow(claim.entry, shell);
    return shell;
  }
  Window* window = FindWindow(shell);
  window->instances.insert(window_id);
  instance_shell_[window_id] = shell;
  return shell;
}

phi_framework::ShellId LinuxShellController::CreateRestoredShell(
    std::optional<size_t> entry) {
  if (restore_enabled_ && entry && *entry < restore_.record().size()) {
    if (const std::optional<session_restore::WindowRect>& rect =
            restore_.record()[*entry].rect) {
      // Mac gives a restored window its saved frame, kept on a screen
      // (SpaceManager.swift:5679-5681, clampedSlotFrame); the framework keeps
      // it on a display (rule 54). A size alone (no position was told when
      // it was written) gets the usual place.
      if (rect->has_position) {
        return host_->CreateShellAt(phi_framework::kShellKindPhi, rect->x,
                                    rect->y, rect->width, rect->height);
      }
      return host_->CreateShell(rect->width, rect->height);
    }
  }
  return host_->CreateShell(kShellWidth, kShellHeight);
}

void LinuxShellController::OnShellWindowRect(phi_framework::ShellId shell,
                                             int32_t x,
                                             int32_t y,
                                             int32_t width,
                                             int32_t height,
                                             bool has_position) {
  Window* window = FindWindow(shell);
  if (!window || width <= 0 || height <= 0) {
    return;
  }
  session_restore::WindowRect rect;
  rect.width = width;
  rect.height = height;
  rect.has_position = has_position;
  rect.x = has_position ? x : 0;
  rect.y = has_position ? y : 0;
  if (window->rect == rect) {
    return;
  }
  // Only the memory: the record takes it with the next write, and a quit
  // writes it (Mac debounces one second, SpaceManager.swift:5574-5592; here
  // no timer).
  window->rect = rect;
  rect_unwritten_ = true;
}

void LinuxShellController::BindEntryWindow(size_t entry,
                                           phi_framework::ShellId shell) {
  const bool fresh = restore_.WindowOf(entry) != shell;
  restore_.BindWindow(entry, shell);
  if (!fresh || !restore_enabled_) {
    return;
  }
  // The window's own state comes back with it. Mac marks the slot at
  // its creation and enters fullscreen as a whole once it has settled
  // (SpaceManager.swift:3005-3007, 12905-12937); maximized is Linux's own.
  // Maximized first, so that leaving fullscreen gives it back.
  const session_restore::RestoreEntry& saved = restore_.record()[entry];
  // The window's first frame after these requests may already be fullscreen
  // alone (Wayland): the record keeps the entry's maximized underneath it,
  // across restarts.
  if (Window* window = FindWindow(shell)) {
    window->maximized_under_fullscreen = saved.maximized;
  }
  if (saved.maximized) {
    host_->ShellWindowAction(shell, phi_framework::kShellWindowMaximize);
  }
  if (saved.fullscreen) {
    host_->ShellWindowAction(shell, phi_framework::kShellWindowEnterFullscreen);
  }
}

bool LinuxShellController::WriteRestoreRecord(
    const std::set<int64_t>& retiring) {
  if (!SpacesEnabled()) {
    return false;
  }
  // The live layout, in window order (Mac persistSlotsSnapshot,
  // SpaceManager.swift:5301-5345).
  session_restore::LiveLayout layout;
  const phi_framework::ShellId key = FocusedNormalShell();
  for (const auto& [shell, window] : windows_) {
    layout.any_window_closing = layout.any_window_closing || window->closing;
    // A standalone Incognito window is no entry.
    if (!TakesPartInSpaces(*window)) {
      continue;
    }
    session_restore::LiveWindow live;
    live.shell = shell;
    for (const int64_t id : window->instances) {
      // Incognito Spaces are left out (SpaceManager.swift:5317-5323); a
      // Browser in no Space (held hidden) is no window of the record.
      const std::string space = space_model_.SpaceOfWindow(id);
      if (!space.empty() && !IsIncognitoSpaceId(space)) {
        live.window_map[id] = space;
      }
    }
    live.active_space = window->current_space;
    live.last_regular_space = window->previous_space;
    live.maximized = RecordedMaximized(*window);
    live.fullscreen = RecordedFullscreen(*window);
    live.rect = window->rect;
    if (shell == key) {
      layout.key_position = layout.windows.size();
    }
    layout.windows.push_back(std::move(live));
  }
  for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
    layout.agent_spaces.insert(agent.info.id);
  }
  for (const SpaceInfo& space : space_model_.spaces()) {
    layout.live_spaces.insert(space.id);
  }
  layout.default_space = DefaultSpaceId();
  layout.profile_of_space = [this](const std::string& id) {
    return ProfileOfSpace(id);
  };
  size_t written = 0;  // Entries of the record that was saved, if one was.
  const bool landed = restore_.Write(
      layout,
      [this, &written](const session_restore::RestoreRecord& r) {
        written = r.size();
        return spaces_->SaveRestoreRecord(r);
      },
      retiring);
  if (restore_froze_) {
    // After a quit started: each write, landed or refused and why.
    const char* result = landed              ? "landed"
                         : restore_.frozen() ? "refused (frozen)"
                         : layout.any_window_closing
                             ? "refused (a Phi window is closing)"
                             : "refused (nothing to write or not saved)";
    std::fprintf(stderr,
                 "[PhiClient] session restore: a write after a quit started: "
                 "%s, %zu Phi window(s) live, %zu entr%s written\n",
                 result, layout.windows.size(), written,
                 written == 1 ? "y" : "ies");
  }
  if (landed) {
    rect_unwritten_ = false;
  }
  if (landed && !restore_marked_) {
    // A later start without a record is Mac's full replay.
    restore_marked_ = true;
    if (mark_restore_) {
      mark_restore_();
    }
  }
  return landed;
}

std::string LinuxShellController::ProfileOfSpace(
    const std::string& space_id) const {
  const SpaceInfo* space = space_model_.Find(space_id);
  return space ? space->profile_id : std::string();
}

std::optional<std::vector<int64_t>> LinuxShellController::ColdStartPlan() {
  if (SpacesEnabled() &&
      (gate_parked_ || (gate_ && !gate_->CanOpenPhiWindow() && !opened_))) {
    // A start behind the gate: no account is open, so no record
    // says which windows to rebuild. Every saved window parks; when the gate
    // opens the entering account's record claims them
    // (ClaimParkedAfterGate). Linux differs from Mac here: Mac does not arm
    // before login (SpaceManager.swift:3724-3731) and shows each dangling
    // window as it is (SpaceSessionControllersManager.swift:308-420). A
    // profile asked after the gate opened, while the claim still waits for
    // its receipt, parks too: no record is read yet.
    if (!gate_parked_) {
      std::fprintf(stderr,
                   "[PhiClient] session restore: a start behind the gate: "
                   "every window parks until the gate opens\n");
    }
    gate_parked_ = true;
    return std::vector<int64_t>{};
  }
  // Behind the gate during a run (a sign-out, a guest's sign-in): the
  // session was discarded; the replay stays unfiltered.
  if (!SpacesEnabled() || (gate_ && !gate_->CanOpenPhiWindow())) {
    return std::nullopt;
  }
  if (!first_start_ && !restore_.has_record() && !restore_marked_) {
    // The first start of this version: the old session's
    // windows are Browsers earlier versions kept hidden. All of
    // them park, the receipts drop them, and Chromium's stand-in new tab
    // window takes the startup window. Remembered for the run: the next
    // profile asks after this run's first record write set the mark.
    first_start_ = true;
    std::fprintf(stderr,
                 "[PhiClient] session restore: the first start of this "
                 "version: one window, the previous session's windows are "
                 "dropped\n");
  }
  if (first_start_) {
    return std::vector<int64_t>{};
  }
  if (!restore_.has_record()) {
    // Nothing to gate (Mac SpaceManager.swift:3731): every window comes back.
    return std::nullopt;
  }
  const session_restore::RestoreRecord& record = restore_.record();
  std::set<std::string> live;
  for (const SpaceInfo& space : space_model_.spaces()) {
    live.insert(space.id);
  }
  std::set<std::string> agents;
  for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
    agents.insert(agent.info.id);
  }
  for (const session_restore::RestoreEntry& entry : record) {
    for (const auto& [id, space] : entry.window_map) {
      if (IsAgentSpaceId(space)) {
        agents.insert(space);
      }
    }
  }
  const session_restore::Classification classification =
      session_restore::ClassifyColdStart(record, live, agents);
  std::optional<std::vector<int64_t>> eager =
      session_restore::ColdStartEagerSet(record, classification);
  if (!eager) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: cold start not armed (%zu "
                 "entries name no window to land)\n",
                 record.size());
    return std::nullopt;
  }
  // One eager window for every profile whose windows would all park.
  const std::set<int64_t> extra = session_restore::OneEagerPerProfile(
      record, classification,
      [this](const std::string& id) { return ProfileOfSpace(id); });
  eager->insert(eager->end(), extra.begin(), extra.end());
  std::sort(eager->begin(), eager->end());
  std::fprintf(stderr,
               "[PhiClient] session restore: cold start armed: %zu eager (%zu "
               "for a profile with none), %zu to park\n",
               eager->size(), extra.size(),
               classification.ghosts.size() + classification.closed.size() -
                   extra.size());
  return eager;
}

void LinuxShellController::OnColdStartParkedWindows(const char* parked_json) {
  // Kept for the replay half that follows (OnColdStartReplayedWindows).
  receipt_parked_ = ParkedWindowIds(parked_json).value_or(std::set<int64_t>{});
  if (gate_parked_) {
    // Kept for the gate's opening, the newest only: each is the whole store.
    // Nothing is written or dropped while the account is unknown.
    gate_receipt_ = parked_json ? parked_json : "";
    if (gate_claim_waiting_) {
      // The gate opened first: the windows open now, from a task (this comes
      // from inside the replay).
      gate_claim_waiting_ = false;
      host_->PostTask(&LinuxShellController::RunGateClaimTask,
                      new PostedGateClaim{this}, 0);
    }
    return;
  }
  if (gate_claimed_) {
    // A profile that reports after the gate opened (each receipt is the
    // whole store, partial while other profiles still replay): its entries
    // come back and what the record does not claim goes, as at the claim.
    ClaimReceiptAfterGate(parked_json);
    return;
  }
  if (first_start_) {
    DropFirstStartWindows(parked_json);
    return;
  }
  const std::optional<std::set<int64_t>> ids = ParkedWindowIds(parked_json);
  if (!ids) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: a park receipt could not be "
                 "read\n");
    return;
  }
  std::vector<int64_t> unmapped;
  const bool changed = restore_.ApplyReceipt(*ids, &unmapped);
  const size_t retired = RetireUnmappedWindows(parked_json, unmapped);
  std::fprintf(stderr,
               "[PhiClient] session restore: Chromium parked %zu window(s), "
               "%zu recorded, %zu no Space maps to\n",
               ids->size(), restore_.parked().size(),
               unmapped.size() - retired);
  // Mac SpaceManager.swift:3776-3780.
  if (changed) {
    WriteRestoreRecord();
  }
}

void LinuxShellController::OnColdStartReplayedWindows(
    const std::string& reporting_profile,
    const std::vector<int64_t>& replayed) {
  // Mac applyColdStartReplayReceipt (SpaceManager.swift:3889-3901); its
  // parked half came just before (OnColdStartParkedWindows).
  session_restore::AddColdStartReceipt(&cold_start_receipts_, reporting_profile,
                                       replayed, receipt_parked_);
  // Repaired from a task: this comes from inside the replay
  // (phi_framework_api.h OnColdStartReplayedWindows).
  for (const size_t entry : AdjudicateColdStartRepairs()) {
    host_->PostTask(&LinuxShellController::RunColdStartRepairTask,
                    new PostedRepair{this, entry}, 0);
  }
}

void LinuxShellController::OnWindowCloseSetSettled(
    const std::string& close_id) {
  close_windows_.erase(close_id);
}

std::vector<size_t> LinuxShellController::AdjudicateColdStartRepairs() {
  std::vector<size_t> repairs;
  // Behind the gate no record is read; after the claim the record is
  // the entering account's.
  if (gate_parked_ || first_start_ || !restore_.has_record() ||
      cold_start_receipts_.replayed_by_profile.empty()) {
    return repairs;
  }
  const session_restore::RestoreRecord& record = restore_.record();
  for (size_t index = 0; index < record.size(); ++index) {
    const session_restore::RestoreEntry& entry = record[index];
    session_restore::RepairQuery query;
    query.active_space = entry.active_space;
    query.active_space_eligible =
        !IsIncognitoSpaceId(entry.active_space) &&
        !IsAgentSpaceId(entry.active_space) &&
        !space_model_.FindAgentSpace(entry.active_space);
    query.window_map = entry.window_map;
    query.parked_only = entry.parked_only;
    query.claimed = FindWindow(restore_.WindowOf(index)) != nullptr;
    query.repaired = repaired_entries_.count(index) != 0;
    const SpaceInfo* space = space_model_.Find(entry.active_space);
    if (space && !space->profile_id.empty()) {
      query.bound_profile = space->profile_id;
    }
    switch (
        session_restore::ColdStartRepairDecision(query, cold_start_receipts_)) {
      case session_restore::ColdStartRepair::kNone:
        break;
      case session_restore::ColdStartRepair::kPending:
        // Mac waits for the store's delivery (SpaceManager.swift:3906-3909).
        // Linux reads the store before the record, so the profile of a
        // stored Space is known; a Space the store no longer holds never
        // becomes known in this run (no sync).
        std::fprintf(stderr,
                     "[PhiClient] session restore: cold start repair: entry "
                     "%zu's Space %s has no known profile - left "
                     "unrepaired\n",
                     index, entry.active_space.c_str());
        break;
      case session_restore::ColdStartRepair::kRepair:
        repaired_entries_.insert(index);
        repairs.push_back(index);
        break;
    }
  }
  return repairs;
}

void LinuxShellController::RunColdStartRepairTask(void* context) {
  std::unique_ptr<PostedRepair> posted(static_cast<PostedRepair*>(context));
  posted->controller->RepairEntry(posted->entry);
}

bool LinuxShellController::RepairEntry(size_t entry_index) {
  if (entry_index >= restore_.record().size()) {
    return false;
  }
  // Copied: the host calls below may re-enter.
  const std::string space = restore_.record()[entry_index].active_space;
  // Two refusals apart, as Mac logs them (SpaceManager.swift:3976-3993).
  if (!space_model_.Find(space)) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: cold start repair: entry "
                 "%zu's Space %s is not in the store - left unrepaired\n",
                 entry_index, space.c_str());
    return false;
  }
  const SpaceInfo* stored = space_model_.FindStored(space);
  if (!stored) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: cold start repair: entry "
                 "%zu's Space %s is not an automatic switch target - left "
                 "unrepaired\n",
                 entry_index, space.c_str());
    return false;
  }
  const std::string profile = stored->profile_id;
  // The window that takes the entry: the entry's own if a Browser claimed it
  // meanwhile (Mac slotForRestoreIndex returns the entry's slot,
  // SpaceManager.swift:2999-3003); else the startup window for the landing
  // entry, made on that entry's Space for it and taken
  // by no entry; else a new one.
  phi_framework::ShellId shell = restore_.WindowOf(entry_index);
  if (!FindWindow(shell)) {
    shell = 0;
  }
  bool startup = false;
  if (shell == 0 && restore_.landing_entry() == entry_index) {
    const Window* window = FindWindow(startup_shell_);
    if (window && window->current_space == space &&
        !restore_.EntryOf(startup_shell_)) {
      shell = startup_shell_;
      startup = true;
    }
  }
  // Never a Space another window already has (SpaceManager.swift:
  // 4014-4019).
  phi_framework::ShellId holder = 0;
  for (const auto& [other, window] : windows_) {
    if (other != shell && space_model_.InstanceOf(other, space) != 0) {
      holder = other;
      break;
    }
  }
  if (holder != 0) {
    const Window* startup_window = startup ? FindWindow(shell) : nullptr;
    const bool close_startup =
        startup_window && startup_window->instances.empty();
    std::fprintf(
        stderr,
        "[PhiClient] session restore: cold start repair: another "
        "window already has Space %s - left unrepaired%s\n",
        space.c_str(),
        close_startup ? ", the startup window made for it closes" : "");
    if (close_startup) {
      // The entry does not come back (as Mac
      // SpaceManager.swift:4014-4019, where no window is made for it): the
      // startup window, made for it and holding no Browser, does not stay;
      // the window that has the Space takes the keyboard instead.
      host_->CloseShell(shell);
      ForgetWindow(shell);
      if (FindWindow(holder)) {
        host_->ShowShell(holder, /*activate=*/true);
      }
    }
    return false;
  }
  std::fprintf(stderr,
               "[PhiClient] session restore: cold start repair: no saved "
               "window arrived for entry %zu's Space %s - %s\n",
               entry_index, space.c_str(),
               shell == 0 ? "opening a window for it"
               : startup  ? "the startup window takes it"
                          : "its window shows it");
  bool minted = false;
  if (shell == 0) {
    const bool activate = !AnyPhiWindowOpen();
    creating_ = true;
    shell = CreateRestoredShell(entry_index);
    creating_ = false;
    if (shell == 0) {
      std::fprintf(stderr,
                   "[PhiClient] session restore: cold start repair: no "
                   "window could be had for Space %s\n",
                   space.c_str());
      return false;
    }
    minted = true;
    opened_ = true;
    AddWindow(shell, space);
    if (!activate) {
      // Not the window in use: the landing window keeps that place.
      focus_order_.erase(
          std::remove(focus_order_.begin(), focus_order_.end(), shell),
          focus_order_.end());
      focus_order_.push_back(shell);
    }
    host_->ShowShell(shell, activate);
    if (activate) {
      ShowStoreNotice(shell);
    }
    if (!FindWindow(shell)) {
      return false;
    }
  }
  // The claim: the entry's parked windows are this window's from now on.
  BindEntryWindow(entry_index, shell);
  bool asked = space_model_.InstanceOf(shell, space) != 0;
  for (const auto& [token, request] : pending_) {
    asked = asked || (request.shell == shell && request.space == space);
  }
  if (!asked) {
    // A new tab page of the Space (SpaceManager.swift:4006-4008).
    const uint64_t token =
        instances_host_->RequestSpaceBrowser(profile.c_str());
    if (token == 0) {
      // The claim made for this attempt is taken back (Mac reclaimMintedSlot,
      // SpaceManager.swift:4003-4018): only this attempt's own.
      std::fprintf(stderr,
                   "[PhiClient] session restore: cold start repair: the new "
                   "tab for Space %s was refused - the claim is taken back\n",
                   space.c_str());
      LogRefusedRequest(space, profile);
      if (minted) {
        host_->CloseShell(shell);
        ForgetWindow(shell);
      } else if (startup) {
        restore_.ForgetWindow(shell);
      }
      return false;
    }
    pending_[token] = {shell, space, {}};
    if (startup) {
      // The startup window has what it waited for. Chromium's stand-in new
      // tab window is made before this runs, never after: a synchronous
      // replay reports from the task that called it, which makes the
      // stand-in (session_restore.cc:441-451, 822-827), and a replay that
      // rebuilt no window reports after its stand-in (:964-972).
      startup_taken_ = true;
    }
  }
  // The record holds the entry once now (SpaceManager.swift:4006-4007).
  WriteRestoreRecord();
  return true;
}

bool LinuxShellController::ProfileHasNoSpace(
    const std::string& profile_id) const {
  std::vector<session_restore::KnownSpace> known;
  for (const SpaceInfo& space : space_model_.listed()) {
    known.push_back(
        {space.profile_id, space_model_.FindStored(space.id) != nullptr});
  }
  for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
    known.push_back({agent.info.profile_id, false});
  }
  return session_restore::IsProfileWithoutSpace(profile_id, known);
}

size_t LinuxShellController::RetireUnmappedWindows(
    const char* parked_json,
    const std::vector<int64_t>& unmapped) {
  // Mac applyParkedGhostReceipt, SpaceManager.swift:2216-2221 and
  // dropUnmappedGhosts, :4221-4250: a window no record entry maps and whose
  // profile no Space uses can never be claimed, and its close never left the
  // session file, so each launch would park it again. The others stay
  // logged only (:2233-2236).
  const std::optional<std::vector<ParkedWindow>> windows =
      ParkedWindowsByProfile(parked_json);
  if (!windows || unmapped.empty()) {
    return 0;
  }
  const std::set<int64_t> unmapped_ids(unmapped.begin(), unmapped.end());
  auto posted = std::make_unique<PostedParkedDrops>();
  posted->controller = this;
  size_t retired = 0;
  for (const ParkedWindow& window : *windows) {
    if (unmapped_ids.count(window.window_id) == 0 ||
        !ProfileHasNoSpace(window.profile)) {
      continue;
    }
    ++retired;
    // Each receipt is the whole store: an id is asked for once.
    if (unmapped_drops_.insert(window.window_id).second) {
      posted->windows.push_back(window);
    }
  }
  if (!posted->windows.empty()) {
    posted->why = "no Space uses its profile";
    host_->PostTask(&LinuxShellController::RunParkedDropsTask, posted.release(),
                    0);
  }
  return retired;
}

void LinuxShellController::RunParkedDropsTask(void* context) {
  std::unique_ptr<PostedParkedDrops> posted(
      static_cast<PostedParkedDrops*>(context));
  for (const ParkedWindow& window : posted->windows) {
    const bool dropped = posted->controller->instances_host_->DropGhostWindow(
        window.profile.c_str(), static_cast<int>(window.window_id));
    std::fprintf(stderr,
                 "[PhiClient] session restore: %s: parked window %lld of %s "
                 "%s\n",
                 posted->why, static_cast<long long>(window.window_id),
                 window.profile.c_str(),
                 dropped ? "dropped" : "not dropped (Chromium refused)");
  }
}

void LinuxShellController::RunGateClaimTask(void* context) {
  std::unique_ptr<PostedGateClaim> posted(
      static_cast<PostedGateClaim*>(context));
  posted->controller->OpenPhiWindow();
}

bool LinuxShellController::ClaimParkedAfterGate() {
  const std::string receipt = gate_receipt_.value_or("");
  gate_parked_ = false;
  gate_receipt_.reset();
  // The entering account's Spaces and record, read once, as an ordinary
  // start reads them (OnProfileLoaded).
  space_model_.SetSpaces(NamedSpaces(spaces_->LoadSpaces()));
  base_state_.has_spaces = true;
  base_state_.spaces = space_model_.listed();
  restore_.Load(restore_enabled_ ? spaces_->LoadRestoreRecord()
                                 : session_restore::RestoreRecord{});
  if (!restore_.has_record()) {
    if (!restore_marked_) {
      // The first start of this version: one window, the old
      // session's windows are dropped; later receipts too (first_start_).
      first_start_ = true;
      std::fprintf(stderr,
                   "[PhiClient] session restore: the first start of this "
                   "version, behind the gate: one window, the previous "
                   "session's windows are dropped\n");
      DropFirstStartWindows(receipt.c_str());
      return false;
    }
  }
  gate_claimed_ = true;
  bool opened = ClaimReceiptAfterGate(receipt.c_str());
  // The repair with the receipts kept since the start,
  // here and not from a task: this is no framework callback, and a window
  // it opens stands for the entry instead of the default one.
  for (const size_t entry : AdjudicateColdStartRepairs()) {
    opened = RepairEntry(entry) || opened;
  }
  return opened;
}

bool LinuxShellController::ClaimReceiptAfterGate(const char* parked_json) {
  const std::optional<std::vector<ParkedWindow>> windows =
      ParkedWindowsByProfile(parked_json);
  if (!windows) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: a park receipt could not be "
                 "read\n");
    return false;
  }
  std::set<int64_t> all;
  for (const ParkedWindow& window : *windows) {
    all.insert(window.window_id);
  }
  // With no record (a device that wrote one before) nothing is claimed:
  // every window is unmapped.
  std::vector<int64_t> unmapped;
  const bool changed = restore_.ApplyReceipt(all, &unmapped);
  std::set<int64_t> retire(unmapped.begin(), unmapped.end());
  // A parked window of a Space no longer stored has no window to come back
  // to (retired; an ordinary start shows it, fail-eager,
  // client/session_restore/lazy_restore.cc:34-38).
  for (const auto& [id, space] : restore_.parked()) {
    if (!space_model_.FindStored(space)) {
      retire.insert(id);
    }
  }
  for (const int64_t id : retire) {
    restore_.ConsumeGhost(id);
  }
  RetireAfterGate(*windows, retire,
                  "the gate opened, no record entry "
                  "claims it");
  // Each on-screen entry without a window yet, the landing one first: a
  // window on the Space it showed with that Space's parked window (Mac lands
  // every on-screen entry on its own active Space, SpaceManager.swift:
  // 3145-3157); its other Spaces stay parked (lazy_restore.cc:36-43). An
  // entry whose shown Space has no parked window gets none, as at an
  // ordinary start.
  const session_restore::RestoreRecord& record = restore_.record();
  std::vector<size_t> order;
  if (const std::optional<size_t> landing = restore_.landing_entry()) {
    order.push_back(*landing);
  }
  for (size_t index = 0; index < record.size(); ++index) {
    if (order.empty() || index != order.front()) {
      order.push_back(index);
    }
  }
  size_t opened = 0;
  for (const size_t index : order) {
    const session_restore::RestoreEntry& entry = record[index];
    if (entry.parked_only || FindWindow(restore_.WindowOf(index))) {
      continue;  // Closed at the last quit, or back already.
    }
    std::optional<int64_t> ghost;
    for (const auto& [id, space] : entry.window_map) {
      if (space == entry.active_space && restore_.parked().count(id) != 0) {
        ghost = id;
        break;
      }
    }
    if (ghost && OpenEntryWindow(index, entry.active_space, *ghost,
                                 /*activate=*/!AnyPhiWindowOpen())) {
      ++opened;
    }
  }
  std::fprintf(stderr,
               "[PhiClient] session restore: the gate opened: %zu parked "
               "window(s), %zu retired, %zu window(s) opened by the record\n",
               all.size(), retire.size(), opened);
  if (opened == 0 && changed) {
    WriteRestoreRecord();  // As an ordinary receipt.
  }
  return opened != 0;
}

bool LinuxShellController::OpenEntryWindow(size_t entry,
                                           const std::string& space,
                                           int64_t ghost,
                                           bool activate) {
  creating_ = true;
  const phi_framework::ShellId shell = CreateRestoredShell(entry);
  creating_ = false;
  if (shell == 0) {
    return false;
  }
  opened_ = true;
  startup_taken_ = true;
  AddWindow(shell, space);
  BindEntryWindow(entry, shell);
  if (!activate) {
    // Not the window in use: the landing window keeps that place.
    focus_order_.erase(
        std::remove(focus_order_.begin(), focus_order_.end(), shell),
        focus_order_.end());
    focus_order_.push_back(shell);
  }
  host_->ShowShell(shell, activate);
  if (activate) {
    ShowStoreNotice(shell);
  }
  if (FindWindow(shell)) {
    StartMaterialize(shell, space, ghost);
  }
  return true;
}

void LinuxShellController::RetireAfterGate(
    const std::vector<ParkedWindow>& windows,
    const std::set<int64_t>& ids,
    const char* why) {
  auto posted = std::make_unique<PostedParkedDrops>();
  posted->controller = this;
  for (const ParkedWindow& window : windows) {
    if (ids.count(window.window_id) != 0 &&
        gate_drops_.insert(window.window_id).second) {
      posted->windows.push_back(window);
    }
  }
  if (posted->windows.empty()) {
    return;
  }
  posted->why = why;
  host_->PostTask(&LinuxShellController::RunParkedDropsTask, posted.release(),
                  0);
}

void LinuxShellController::DropFirstStartWindows(const char* parked_json) {
  const std::optional<std::vector<ParkedWindow>> windows =
      ParkedWindowsByProfile(parked_json);
  if (!windows) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: a park receipt could not be "
                 "read\n");
    return;
  }
  // Each receipt is the whole store: an id is asked for once.
  auto posted = std::make_unique<PostedParkedDrops>();
  posted->controller = this;
  for (const ParkedWindow& window : *windows) {
    if (first_start_drops_.insert(window.window_id).second) {
      posted->windows.push_back(window);
    }
  }
  if (posted->windows.empty()) {
    return;
  }
  posted->why = "the first start of this version";
  host_->PostTask(&LinuxShellController::RunParkedDropsTask, posted.release(),
                  0);
}

void LinuxShellController::DropParkedGhosts(
    const session_restore::GhostMap& ghosts,
    const char* reason,
    const std::set<int64_t>& kept) {
  // Profiles first, while every Space is still listed (Mac
  // SpaceManager.swift:4152-4155).
  std::vector<std::pair<int64_t, std::string>> drops;
  for (const auto& [id, space_id] : ghosts) {
    drops.emplace_back(id, ProfileOfSpace(space_id));
    restore_.ConsumeGhost(id);
  }
  for (const auto& [id, profile] : drops) {
    if (kept.count(id) != 0) {
      std::fprintf(stderr,
                   "[PhiClient] session restore: %s: parked window %lld "
                   "kept in Chromium for Undo Close of its window\n",
                   reason, static_cast<long long>(id));
      continue;
    }
    const bool dropped =
        !profile.empty() &&
        instances_host_->DropGhostWindow(profile.c_str(), static_cast<int>(id));
    std::fprintf(stderr,
                 "[PhiClient] session restore: %s: parked window %lld %s\n",
                 reason, static_cast<long long>(id),
                 dropped ? "dropped"
                         : "dropped here only (Chromium holds none or its "
                           "profile is not loaded)");
  }
}

void LinuxShellController::StartMaterialize(phi_framework::ShellId shell,
                                            const std::string& space,
                                            int64_t ghost) {
  // Noted at once: it is the repeat gate until the attempt ends.
  materializing_[ghost] = {shell, space, {}, {}};
  host_->PostTask(&LinuxShellController::RunMaterializeTask,
                  new PostedMaterialize{this, shell, space, ghost}, 0);
}

void LinuxShellController::RunMaterializeTask(void* context) {
  std::unique_ptr<PostedMaterialize> posted(
      static_cast<PostedMaterialize*>(context));
  posted->controller->Materialize(posted->shell, posted->space, posted->ghost);
}

void LinuxShellController::Materialize(phi_framework::ShellId shell,
                                       const std::string& space,
                                       int64_t ghost) {
  auto note = materializing_.find(ghost);
  if (note == materializing_.end() || note->second.shell != shell) {
    // Voided meanwhile: the window closed, or the Space went.
    if (note == materializing_.end()) {
      EndChangeRebuild(ghost, "its parked window's rebuild was called off");
    }
    return;
  }
  const SpaceInfo* info = space_model_.FindStored(space);
  if (!FindWindow(shell) || !info) {
    std::vector<WaitingPage> pages = std::move(note->second.pages);
    materializing_.erase(note);
    EndChangeRebuild(ghost, "its parked window's rebuild was called off");
    FallBackPages(space, pages);
    return;
  }
  const std::string profile = info->profile_id;
  // Retired before the call: the Browser arrives inside it, and a write
  // then must not fold the parked window in next to the live one (Mac
  // SpaceManager.swift:10150-10156).
  const std::optional<session_restore::SessionRestore::ConsumedGhost> consumed =
      restore_.ConsumeGhost(ghost);
  // Dropped meanwhile: no such ghost. A profile the framework does not list
  // is no such ghost either: it answers 1 there (the experiment, step 3),
  // which would keep the record for good.
  int outcome = session_restore::kGhostNoSuchGhost;
  if (consumed && ListsProfile(profile)) {
    outcome = instances_host_->MaterializeGhostWindow(profile.c_str(),
                                                      static_cast<int>(ghost));
  }
  const std::optional<session_restore::GhostMaterializeFailure> failure =
      session_restore::MaterializeFailure(outcome);
  auto pending = materializing_.find(ghost);
  if (!failure) {
    // Rebuilt, or started (its profile loading): the note stays until the
    // Browser arrives, if it did not inside the call, with the retired
    // record for a later failure (OnGhostWindowRebuildFailed).
    if (pending != materializing_.end()) {
      pending->second.consumed = consumed;
    }
    return;
  }
  Materializing failed{shell, space, {}, {}};
  if (pending != materializing_.end()) {
    failed = std::move(pending->second);
    materializing_.erase(pending);
  }
  failed.consumed = consumed;
  FailMaterialize(
      ghost, std::move(failed),
      *failure == session_restore::GhostMaterializeFailure::kRecordKept,
      "answer " + base::NumberToString(outcome));
}

void LinuxShellController::OnGhostWindowRebuildFailed(
    const std::string& /*profile_id*/,
    int64_t ghost,
    phi_framework::GhostRebuildFailure reason) {
  // Only a rebuild still awaited: one that arrived, failed at once or was
  // voided has no note (Windows takes its pending ghost the same way,
  // phi_coordinator.cc:7007-7013 at phibrowser-win 381bf73).
  auto note = materializing_.find(ghost);
  if (note == materializing_.end()) {
    return;
  }
  Materializing failed = std::move(note->second);
  materializing_.erase(note);
  // The record as the answer 1 or 2 leaves it (phi_framework_api.h
  // GhostRebuildFailure; Mac keeps it when the profile does not load,
  // SpaceManager.swift:10260-10264).
  FailMaterialize(ghost, std::move(failed),
                  reason != phi_framework::GhostRebuildFailure::kNoSuchGhost,
                  "reason " + base::NumberToString(static_cast<int>(reason)) +
                      " after the answer 0");
}

void LinuxShellController::FailMaterialize(int64_t ghost,
                                           Materializing note,
                                           bool kept,
                                           const std::string& why) {
  if (kept && note.consumed) {
    restore_.ReinstateGhost(*note.consumed);
  }
  const phi_framework::ShellId shell = note.shell;
  const std::string& space = note.space;
  FailUserSpaceWaits(shell, space);
  // Mac's log line, the two consequences apart (SpaceManager.swift:
  // 4352-4366); no dialog since 2026-08-12.
  std::fprintf(
      stderr,
      "[PhiClient] session restore: parked window %lld of Space %s not "
      "rebuilt (%s): %s\n",
      static_cast<long long>(ghost), space.c_str(), why.c_str(),
      kept ? "parked window kept, no window opened - switching to this Space "
             "again retries it"
           : "parked record dropped, no window opened - switching to this "
             "Space again opens a new, empty window");
  // A change of the Space's profile waited for it: it does not happen (Mac
  // SpaceManager.swift:7308-7311).
  EndChangeRebuild(ghost, "its parked window was not rebuilt (" + why + ")");
  // No window opened: the activation failed, the window goes back to the
  // Space it showed (Mac onActivationFailed, SpaceManager.swift:11025-11030).
  Window* window = FindWindow(shell);
  if (window && window->current_space == space &&
      space_model_.InstanceOf(shell, space) == 0) {
    std::string back = window->previous_space;
    if (back.empty() || back == space || !space_model_.Find(back)) {
      back = DefaultSpaceId();
    }
    if (back != space) {
      SelectSpace(shell, back);
    }
  }
  FallBackPages(space, note.pages);
}

void LinuxShellController::FallBackPages(
    const std::string& space,
    const std::vector<WaitingPage>& pages) {
  for (const WaitingPage& page : pages) {
    const auto owner = instance_shell_.find(page.fallback);
    if (page.fallback == 0 || owner == instance_shell_.end()) {
      std::fprintf(stderr,
                   "[PhiClient] a page waiting for Space %s's parked window "
                   "is dropped: %s\n",
                   space.c_str(),
                   page.fallback == 0 ? "it has no source Browser"
                                      : "its source Browser is gone");
      continue;
    }
    // Copied: OpenPage may call back.
    const phi_framework::ShellId shell = owner->second;
    std::fprintf(stderr,
                 "[PhiClient] url rule: a page waiting for Space %s's parked "
                 "window opens in its source Browser: the window was not "
                 "rebuilt\n",
                 space.c_str());
    OpenPage(page.fallback, page);
    host_->ShowShell(shell, /*activate=*/true);
  }
}

void LinuxShellController::FreezeRestoreRecord(const char* cause) {
  // Mac markTerminating (SpaceManager.swift:4704-4716): what is pending lands
  // first, then nothing is written until the quit is taken back.
  std::fprintf(
      stderr, "[PhiClient] session restore: the record freezes: %s (%s)\n",
      cause, restore_.pending() ? "a pending write first" : "none pending");
  restore_froze_ = true;
  if (restore_.pending() || rect_unwritten_) {
    WriteRestoreRecord();
  }
  restore_.Freeze();
}

void LinuxShellController::ThawRestoreRecord(const char* cause) {
  if (restore_.frozen() || quitting_) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: the record thaws: %s (%s)\n",
                 cause, restore_.frozen() ? "was frozen" : "was not frozen");
  }
  restore_.Thaw();
}

phi_framework::ShellId LinuxShellController::OpenNormalWindowWith(
    const std::string& space_id,
    const std::string& url,
    bool activate) {
  std::vector<WaitingPage> pages;
  if (!url.empty()) {
    pages.push_back(WaitingPage{url});
  }
  return OpenNormalWindowWithPages(space_id, std::move(pages), activate);
}

phi_framework::ShellId LinuxShellController::OpenNormalWindowWithPages(
    const std::string& space_id,
    std::vector<WaitingPage> pages,
    bool activate) {
  // A stored Space only: a link from another program never goes to an
  // Incognito Space; a window of one is opened only for a
  // Browser Chromium made in its session (OpenNewWindow).
  const SpaceInfo* space = space_model_.FindStored(space_id);
  if (!SpacesEnabled() || !space || (gate_ && !gate_->CanOpenPhiWindow())) {
    return 0;
  }
  // What the request will be, made before the host calls below, which may
  // re-enter and change the Space list `space_id` and `space` point into.
  PendingBrowser request{0, space_id, std::move(pages)};
  const std::string profile = space->profile_id;
  const phi_framework::ShellId shell =
      host_->CreateShell(kShellWidth, kShellHeight);
  if (shell == 0) {
    return 0;
  }
  request.shell = shell;
  AddWindow(shell, request.space);
  // Its Browser is asked for in the Space's profile, as OpenPhiWindow asks
  // for the first window's; the page waits for it (RunPageTask).
  const uint64_t token = instances_host_->RequestSpaceBrowser(profile.c_str());
  if (token == 0) {
    LogRefusedRequest(request.space, profile);
    host_->CloseShell(shell);
    ForgetWindow(shell);
    return 0;
  }
  pending_[token] = std::move(request);
  host_->ShowShell(shell, activate);
  return FindWindow(shell) ? shell : 0;
}

phi_framework::ShellId LinuxShellController::OpenIncognitoWindow(
    int64_t window_id) {
  // A Phi shell of its own, as the Windows client hosts it
  // (phi_coordinator.cc:7124-7146); every standalone
  // Incognito Browser gets a new one (Mac: each is a window of its own).
  const phi_framework::ShellId shell =
      host_->CreateShell(kShellWidth, kShellHeight);
  if (shell == 0) {
    return 0;  // The Browser shows its own window (the fallback path).
  }
  Window& window = AddWindow(shell, std::string(), WindowMode::kIncognito);
  window.instances.insert(window_id);
  instance_shell_[window_id] = shell;
  // Shown and given the keyboard, as a window the user just asked for.
  host_->ShowShell(shell, /*activate=*/true);
  return FindWindow(shell) ? shell : 0;
}

void LinuxShellController::OnIncognitoBrowserCreated(int64_t window_id) {
  Window* window = WindowOfInstance(window_id);
  if (!window || window->presented != 0) {
    return;
  }
  const phi_framework::ShellId shell = window->shell;
  // Chromium's own show and activate inside the creation are not the page
  // asking for attention (as OnSpaceBrowserCreated).
  fresh_.insert(window_id);
  host_->PostTask(&LinuxShellController::RunFreshTask,
                  new FreshEnd{this, window_id}, 0);
  PresentInstanceIn(shell, window_id);
  window = FindWindow(shell);
  if (window && window->presented == window_id) {
    host_->FocusPresentedInstance(shell);  // On a first visit.
  }
}

void LinuxShellController::OnBrowserCreating(int64_t window_id,
                                             uint64_t request_token,
                                             const char* restored_space_id,
                                             int32_t restored_from,
                                             bool standalone_incognito,
                                             int32_t restored_closed_window_id,
                                             const char* window_close_id,
                                             bool is_window_close_front,
                                             const char* profile_id) {
  // Whether it was the front member is not used: the first member to arrive
  // opens the window (Mac slotForTabRestoredWindow). A window the undo stack
  // rebuilt retires this side's parked record of it first, whatever happens
  // to it next (Mac PhiChromiumCoordinator.swift:2700-2719,
  // retireParkedGhostReopenedFromUndoStack, SpaceManager.swift:4095-4118);
  // for a window nothing parked it is a no-op.
  if (restored_closed_window_id > 0 &&
      restore_.ConsumeGhost(restored_closed_window_id)) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: closed window %d came back "
                 "through the undo stack: its parked record retired\n",
                 restored_closed_window_id);
  }
  // A rebuilt Browser's splits may take their bookmarks back (Mac
  // isRestore, BrowserState.swift:5775, :5818).
  if (restored_from != 0 || restored_closed_window_id != 0) {
    pinned_bookmarks_.NoteRestoredBrowser(window_id);
  }
  creations_[window_id] = {request_token,
                           restored_space_id ? restored_space_id : "",
                           restored_from,
                           standalone_incognito,
                           window_close_id ? window_close_id : "",
                           profile_id ? profile_id : ""};
}

void LinuxShellController::OnShellActivated(phi_framework::ShellId shell) {
  if (!FindWindow(shell)) {
    const bool was_active = active_shell_ != 0;
    active_shell_ = 0;
    if (was_active && phi_window_activation_) {
      phi_window_activation_(false);
    }
    return;
  }
  active_shell_ = shell;
  // The sync's foreground and held key reads.
  if (phi_window_activation_) {
    phi_window_activation_(true);
  }
  extensions_ui_.OnShellActivation(shell, /*activated=*/true);
  focus_order_.erase(
      std::remove(focus_order_.begin(), focus_order_.end(), shell),
      focus_order_.end());
  focus_order_.insert(focus_order_.begin(), shell);
  // The window used last wins the Incognito alias (Mac re-pushes when a slot
  // becomes key, SpaceManager.swift:5896-5901).
  FollowShownSpaces();
  // From a later task: the window's own focus restoring on activation runs
  // after this callback and would take the keyboard back from the overlay.
  host_->PostTask(&LinuxShellController::RunActivatedTask,
                  new PostedActivated{this, shell}, 0);
}

bool LinuxShellController::OnNewTabRequest(phi_framework::ShellId shell,
                                           int64_t window_id,
                                           const char* url_utf8,
                                           bool user_gesture) {
  // Only the sign-in Browser of the onboarding window while it is signing in;
  // the framework asked about http and https only, and the client
  // checks again what it hands to another program.
  if (!onboarding_ || !login_listener_ || !onboarding_->Owns(shell) ||
      window_id == 0 || window_id != login_browser_ ||
      onboarding_->page() != OnboardingPage::kSigningIn || !url_utf8) {
    return false;
  }
  const std::string url = url_utf8;
  if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
    return false;
  }
  // Taken either way: a request without a user gesture (a script's
  // window.open or click()) must not start a program, and must not open a tab
  // over the sign-in page either.
  if (user_gesture) {
    login_listener_->OpenLoginLink(url);
  }
  return true;
}

void LinuxShellController::OnShellFrame(phi_framework::ShellId shell,
                                        uint32_t state,
                                        const char* button_layout_utf8) {
  const WindowFrame frame =
      MakeWindowFrame(state, button_layout_utf8 ? button_layout_utf8 : "");
  if (IsSignInShell(shell)) {
    // Its page draws the drag strip from the frame; nothing else of a
    // Phi window's frame. Told again when it changes once the page is up (a
    // reload's own OnShellFrame changes nothing: its page ready tells it).
    if (shell == sign_in_.shell && frame != sign_in_.frame) {
      sign_in_.frame = frame;
      if (sign_in_.page_ready) {
        host_->PostToShellPage(shell, MakeSignInWindowState(frame).c_str());
      }
    }
    return;
  }
  if (onboarding_ && onboarding_->Owns(shell)) {
    // Its page draws the window's close button.
    onboarding_->OnFrame(shell, frame);
    return;
  }
  Window* window = FindWindow(shell);
  if (shell == 0 || !window) {
    return;
  }
  // A tab of the presented instance's Browser is fullscreen: read by the
  // framework from the Browser, so it holds across tab switches and closes.
  const bool content_fullscreen =
      (state & phi_framework::kShellFrameContentFullscreen) != 0;
  // What the session record keeps of the window, before and after this
  // report: a change of it is a write (Mac windowFullScreenStateChanged
  // writes, SpaceManager.swift:12835-12840).
  const bool was_maximized = RecordedMaximized(*window);
  const bool was_fullscreen = RecordedFullscreen(*window);
  if (content_fullscreen != window->state.content_fullscreen) {
    window->state.content_fullscreen = content_fullscreen;
    SendState(*window, StateSlices::kContentFullscreen);
    window = FindWindow(shell);
    if (!window) {
      return;
    }
  }
  if (window->state.has_frame && window->state.frame == frame) {
    WriteRestoreRecordIfStateChanged(*window, was_maximized, was_fullscreen);
    // A page's fullscreen alone may have changed.
    if (const Window* kept = FindWindow(shell)) {
      peek_->OnCornerIsland(shell, HasCornerIsland(kept->state));
    }
    return;
  }
  // Kept before the post, which may re-enter; a dropped post (the page is not
  // ready) loses nothing, OnShellPageReady sends the whole state.
  const int32_t min_before = SidebarMinWidth(window->state);
  // The fullscreen the client asked to leave had maximized underneath, and
  // the window came out of it normal: a window manager that took the start's
  // Maximize and EnterFullscreen as one change (GNOME's mutter) put the
  // window into fullscreen from normal, and Chromium's way back follows what
  // the window manager said before (wayland_toplevel_window.cc SetFullscreen,
  // previously_maximized_). Asked for maximized once more. Not when the
  // client asked for nothing (a window manager's minimize on X11, the
  // windows of a quit).
  const bool maximize_again =
      window->state.has_frame && window->state.frame.fullscreen &&
      !frame.fullscreen && !frame.maximized &&
      window->maximized_under_fullscreen && !window->fullscreen.fullscreen();
  // A fullscreen frame that loses the maximized bit it had (X11 keeps it in
  // fullscreen) is the window manager's unmaximize.
  const bool unmaximized_in_fullscreen =
      window->state.has_frame && window->state.frame.fullscreen &&
      window->state.frame.maximized && frame.fullscreen && !frame.maximized;
  window->state.has_frame = true;
  window->state.frame = frame;
  if (!frame.fullscreen || frame.maximized || unmaximized_in_fullscreen) {
    window->maximized_under_fullscreen = frame.maximized;
  }
  window->fullscreen.OnShellReported(frame.fullscreen);
  // The buttons drawn in the head row set the sidebar's narrowest width:
  // a change of it goes to the page with the frame, which
  // widens at once. The width the user chose stays as it is.
  const bool limit_changed = SidebarMinWidth(window->state) != min_before;
  const phi_framework::ShellId id = window->shell;
  WriteRestoreRecordIfStateChanged(*window, was_maximized, was_fullscreen);
  window = FindWindow(id);
  if (!window) {
    return;
  }
  SendState(*window, StateSlices::kFrame);
  window = FindWindow(id);
  if (limit_changed && window) {
    SendState(*window, StateSlices::kSidebar);
  }
  // Last, with the frame stored: the Peek's calls may re-enter too.
  if (const Window* kept = FindWindow(id)) {
    peek_->OnCornerIsland(id, HasCornerIsland(kept->state));
  }
  if (maximize_again) {
    // From a task: the framework stores the frame it told only once this call
    // returns, and the maximize reports its own frame at once.
    host_->PostTask(&LinuxShellController::RunMaximizeAgainTask,
                    new PostedMaximizeAgain{this, id}, 0);
  }
}

void LinuxShellController::RunMaximizeAgainTask(void* context) {
  std::unique_ptr<PostedMaximizeAgain> posted(
      static_cast<PostedMaximizeAgain*>(context));
  LinuxShellController* controller = posted->controller;
  const Window* window = controller->FindWindow(posted->shell);
  // Still normal, and nobody asked for fullscreen meanwhile.
  if (!window || window->state.frame.fullscreen ||
      window->state.frame.maximized || window->fullscreen.fullscreen()) {
    return;
  }
  controller->host_->ShellWindowAction(posted->shell,
                                       phi_framework::kShellWindowMaximize);
}

bool LinuxShellController::RecordedMaximized(const Window& window) {
  // In fullscreen, the window's own or a page's, what it was before: on
  // Wayland the window has one state and fullscreen hides maximized
  // (wayland_toplevel_window.cc:601-607), on X11 the bit stays
  // (x11_window.cc:2100-2110).
  const WindowFrame& frame = window.state.frame;
  return window.state.has_frame &&
         (frame.maximized ||
          (frame.fullscreen && window.maximized_under_fullscreen));
}

bool LinuxShellController::RecordedFullscreen(const Window& window) {
  // The window's own fullscreen: a page's fullscreen is not a layout to
  // reopen (Mac snapshotIsFullScreen, SpaceManager.swift:13783-13788).
  return window.state.has_frame && window.state.frame.fullscreen &&
         !window.state.content_fullscreen;
}

void LinuxShellController::WriteRestoreRecordIfStateChanged(
    const Window& window,
    bool was_maximized,
    bool was_fullscreen) {
  if (RecordedMaximized(window) != was_maximized ||
      RecordedFullscreen(window) != was_fullscreen) {
    WriteRestoreRecord();
  }
}

void LinuxShellController::RunActivatedTask(void* context) {
  std::unique_ptr<PostedActivated> posted(
      static_cast<PostedActivated*>(context));
  if (posted->controller->FindWindow(posted->shell)) {
    posted->controller->overlay_manager_.OnShellActivated(posted->shell);
  }
}

void LinuxShellController::OnSpaceBrowserCreated(int64_t window_id,
                                                 uint64_t request_token,
                                                 const char* profile_id,
                                                 bool off_the_record) {
  Window* window = WindowOfInstance(window_id);
  if (!window) {
    return;
  }
  const phi_framework::ShellId shell = window->shell;
  // Chromium shows and activates a new Browser (two calls, seen on the real
  // binary) inside the creation that announced it; those calls are not the
  // page asking for attention. A task ends that window: it runs after the
  // creation (header rule 7).
  fresh_.insert(window_id);
  host_->PostTask(&LinuxShellController::RunFreshTask,
                  new FreshEnd{this, window_id}, 0);
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  const bool reopened = reopened_.erase(window_id) != 0;
  const std::string profile = profile_id ? profile_id : "";
  std::string space;
  std::vector<WaitingPage> pages;  // Waiting for this Browser.
  bool focus_page = true;
  int64_t replaced = 0;  // A restored Browser's predecessor in its place.
  if (request_token != 0) {
    auto it = pending_.find(request_token);
    if (it == pending_.end()) {
      return;  // Not ours: it stays hidden like any extra Browser.
    }
    space = it->second.space;
    pages = std::move(it->second.pages);
    pending_.erase(it);
    if (profile_change_ && profile_change_->token == request_token) {
      FinishProfileChange(shell, window_id);  // Change Profile (09).
      return;
    }
  } else if (auto rebuilt = materialized_.find(window_id);
             rebuilt != materialized_.end()) {
    // A parked window rebuilt for the user's switch: its Space, shown when
    // the window still shows it, and the routed pages that waited for it.
    space = rebuilt->second.space;
    pages = std::move(rebuilt->second.pages);
    materialized_.erase(rebuilt);
    if (change_rebuild_ && change_rebuild_->rebuilt == window_id) {
      // A change of the Space's profile waited for it: it goes on from a
      // task, after this creation (Mac's completion, SpaceManager.swift:
      // 7312-7315).
      host_->PostTask(&LinuxShellController::RunChangeRebuiltTask,
                      new PostedChangeRebuilt{this, window_id}, 0);
    }
  } else if (auto claimed = restore_claims_.find(window_id);
             claimed != restore_claims_.end()) {
    // A Browser the session restore record claimed (PlaceRestoredBrowser):
    // its Space, put right when the Space is not bound to its profile now
    // (Mac PhiChromiumCoordinator.swift:2860-2862 spaceId(boundTo:
    // preferring:)). Never focused: the user did not ask for it.
    focus_page = false;
    space = claimed->second;
    restore_claims_.erase(claimed);
    const SpaceInfo* given = space_model_.Find(space);
    if (!given || given->profile_id != profile) {
      const std::string corrected = SpaceForProfile(profile, 0);
      if (corrected.empty()) {
        // No Space uses that profile: closed a turn later, not inside its
        // creation (Mac discardWindowOnProfileWithoutSpace,
        // PhiChromiumCoordinator.swift:2922-2929). What its Phi window is
        // left with is judged in that task, after the rest of this replay
        // has arrived: with no other Browser, the window goes, or, as the
        // last Phi window, gets a Browser of its Space.
        discarded_restored_.insert(window_id);
        host_->PostTask(&LinuxShellController::RunCloseStrayWindowTask,
                        new PostedStray{this, shell, window_id}, 0);
        return;
      }
      if (window->current_space == space) {
        window->current_space = corrected;
        SendSpacesState(*window);
        window = FindWindow(shell);
        if (!window) {
          return;
        }
      }
      space = corrected;
    }
    // The window has a Browser of that Space already: the one registered
    // last takes its place and the earlier one closes a turn later (Mac
    // registerWindow, SpaceManager.swift:13068-13079, 10491-10496), never
    // a Browser that no Space lists.
    replaced = space_model_.InstanceOf(shell, space);
    if (replaced != 0) {
      std::fprintf(stderr,
                   "[PhiClient] session restore: Browser %lld replaces "
                   "Browser %lld of Space %s in its window\n",
                   static_cast<long long>(window_id),
                   static_cast<long long>(replaced), space.c_str());
      space_model_.RemoveInstance(replaced);
      restored_siblings_.erase(replaced);
    }
    if (window->current_space != space) {
      // A sibling: registered, not shown (Mac concealsRestoredSibling,
      // PhiChromiumCoordinator.swift:2940-2948).
      restored_siblings_.insert(window_id);
    }
  } else if (auto member = undo_close_members_.find(window_id);
             member != undo_close_members_.end()) {
    // A member Undo Close put into the window its close's first member
    // opened: its own Space, registered and not shown (Mac
    // concealsRestoredSibling, PhiChromiumCoordinator.swift:2984-3004).
    focus_page = false;
    space = member->second;
    undo_close_members_.erase(member);
    if (window->current_space != space) {
      restored_siblings_.insert(window_id);
    }
  } else if (!startup_taken_ && shell == startup_shell_) {
    // The Browser Chromium opened at startup: the first instance, for the
    // startup Space when its profile is the one the Space is bound to (as
    // the Space's profile decides). Of another profile, the window shows a
    // Space of that profile instead, as Mac corrects a Chromium-initiated
    // window (PhiChromiumCoordinator.swift:2823-2836, fallbackMintSpaceId ->
    // SpaceManager.swift:4499-4520).
    startup_taken_ = true;
    focus_page = false;
    space = window->current_space;
    const SpaceInfo* current = space_model_.Find(space);
    if (!current) {
      return;
    }
    if (current->profile_id != profile) {
      space = SpaceForProfile(profile, 0);
      if (space.empty()) {
        // No Space uses that profile: the Browser is closed a turn later,
        // not inside its creation, and the startup Space gets its own (Mac
        // :2776-2783 discardWindowOnProfileWithoutSpace, then
        // openPersistedSpaceIfDiscardLeftNoWindow, SpaceManager.swift:4468).
        // Copied first: the host may re-enter.
        const std::string wanted = current->profile_id;
        const std::string wanted_space = window->current_space;
        host_->PostTask(&LinuxShellController::RunCloseStrayTask,
                        new PostedStray{this, shell, window_id}, 0);
        const uint64_t token =
            instances_host_->RequestSpaceBrowser(wanted.c_str());
        if (token != 0) {
          pending_[token] = {shell, wanted_space, {}};
        } else {
          LogRefusedRequest(wanted_space, wanted);
        }
        return;
      }
      // Not saved as the last active Space: Mac's mint does not persist the
      // Space it lands on (createSlot, SpaceManager.swift:1300-1313).
      window->current_space = space;
      SendSpacesState(*window);
    }
  } else {
    // A Browser of Chromium's own after the first (Ctrl+N, a link in a new
    // window, a window tab restore brought back): it has a window of its own
    // (OnBrowserNeedsShell). The Space is the one the window was given, put
    // right when the Browser's profile is another one (Mac fallbackMint).
    // An off-the-record one is the Incognito Spaces' session (a standalone
    // Incognito window has its own path): Mac binds it by the profile it
    // reports for them, the Incognito Spaces' own (SpaceManager.swift:155-160,
    // PhiChromiumCoordinator.swift:2800-2809), not by its parent's basename,
    // so it gets an Incognito Space and never a stored one (incognito-space
    // 03).
    startup_taken_ = true;
    const std::string bound =
        off_the_record ? std::string(kIncognitoSpaceProfileId) : profile;
    space = window->current_space;
    const SpaceInfo* given = space_model_.Find(space);
    if (!given || given->profile_id != bound) {
      space = SpaceForProfile(bound, shell);
      if (space.empty()) {
        // Mac COORD:2777-2783: no Space on that profile, so no slot; the
        // shell made for the Browser goes again, and the Browser with it.
        host_->CloseShell(shell);
        ForgetWindow(shell);
        return;
      }
      window->current_space = space;
      SendSpacesState(*window);
    }
    if (reopened) {
      // A reopened window is made for a Space: not on one that has a parked
      // window, which a second window would double (Mac
      // fallbackMintSpaceId, SpaceManager.swift:4273-4298).
      std::set<std::string> parked_spaces;
      for (const auto& [id, parked_space] : restore_.parked()) {
        parked_spaces.insert(parked_space);
      }
      std::vector<session_restore::SpaceCandidate> candidates;
      for (const SpaceInfo& stored : space_model_.spaces()) {
        candidates.push_back({stored.id, stored.profile_id, true});
      }
      const std::string steered = session_restore::SteeredFallbackSpace(
          space, parked_spaces, candidates, bound);
      if (steered != space) {
        std::fprintf(stderr,
                     "[PhiClient] session restore: a reopened window steered "
                     "off Space %s, which has a parked window, to %s\n",
                     space.c_str(), steered.c_str());
        space = steered;
        window->current_space = space;
        SendSpacesState(*window);
        window = FindWindow(shell);
        if (!window) {
          return;
        }
      } else if (parked_spaces.count(space) != 0) {
        std::fprintf(stderr,
                     "[PhiClient] session restore: a reopened window kept "
                     "Space %s, which has a parked window: no clear "
                     "alternative\n",
                     space.c_str());
      }
    }
  }
  if (!space_model_.AddInstance(shell, space, window_id)) {
    return;
  }
  instances_host_->SetWindowSpace(window_id, space.c_str());  // Once.
  // An agent's spaces.openTab that waited for it:
  // made for a request, or a parked window rebuilt.
  ResolveUserSpaceWaits(shell, space, window_id, request_token != 0);
  window = FindWindow(shell);
  if (window && window->current_space == space &&
      (window->presented == 0 ||
       (replaced != 0 && window->presented == replaced))) {
    PresentSpaceInstance(shell, space, window_id);
    window = FindWindow(shell);
    if (focus_page && window && window->presented == window_id) {
      host_->FocusPresentedInstance(shell);  // On a first visit.
    }
  }
  RunPendingMoves(shell, space, window_id);
  if (request_token != 0) {
    HandWaitingTabs(space, profile, window_id);
  }
  if (replaced != 0) {
    // Closed from a task, not inside this creation; kept if it is still the
    // one shown (RunChangeEndTask).
    host_->PostTask(&LinuxShellController::RunChangeEndTask,
                    new PostedChangeEnd{this, {replaced}, 0, {}, space, {}}, 0);
  }
  // A Browser registered in a window (Mac registerWindow,
  // SpaceManager.swift:13104-13108).
  WriteRestoreRecord();
  for (WaitingPage& page : pages) {
    host_->PostTask(&LinuxShellController::RunPageTask,
                    new PostedPage{this, shell, window_id, std::move(page)}, 0);
  }
}

void LinuxShellController::RunFreshTask(void* context) {
  std::unique_ptr<FreshEnd> end(static_cast<FreshEnd*>(context));
  end->controller->fresh_.erase(end->window);
}

void LinuxShellController::RunCloseTask(void* context) {
  std::unique_ptr<PostedClose> posted(static_cast<PostedClose*>(context));
  posted->controller->RequestShellClose(posted->shell);
}

void LinuxShellController::HoldOnboardingClose() {
  if (!onboarding_ || onboarding_->shell() == 0) {
    return;
  }
  onboarding_->HoldClose();
  // A task of an earlier hold must not end this one: only the newest counts.
  const uint32_t generation = ++hold_generation_;
  host_->PostTask(&LinuxShellController::RunOnboardingReleaseTask,
                  new PostedRelease{this, generation}, kOnboardingCloseWaitMs);
}

void LinuxShellController::OpenPhiWindow() {
  if (!profile_loaded_) {
    // The window opens with the first profile (OnProfileLoaded); until its
    // Browser shows, the onboarding window stays.
    HoldOnboardingClose();
    return;
  }
  if (AnyPhiWindowOpen() || creating_) {
    return;
  }
  if (gate_ && !gate_->CanOpenPhiWindow()) {
    return;
  }
  if (gate_parked_ && SpacesEnabled()) {
    if (!gate_receipt_) {
      // The replay has not said what parked yet: its receipt opens the
      // windows (an event; no timer).
      gate_claim_waiting_ = true;
      HoldOnboardingClose();
      return;
    }
    if (ClaimParkedAfterGate()) {
      // The onboarding window goes when the first window shows its Browser.
      HoldOnboardingClose();
      return;
    }
  }
  std::string current_space;
  if (SpacesEnabled()) {
    // The account may have changed since the Spaces were last read.
    space_model_.SetSpaces(NamedSpaces(spaces_->LoadSpaces()));
    current_space = StartupSpace();
    base_state_.has_spaces = true;
    base_state_.spaces = space_model_.listed();
  }
  creating_ = true;
  const phi_framework::ShellId shell =
      host_->CreateShell(kShellWidth, kShellHeight);
  creating_ = false;
  if (shell == 0) {
    HoldOnboardingClose();  // The window comes with a later profile.
    return;
  }
  opened_ = true;
  // No startup Browser is coming for this window: the one it shows is asked
  // for, in the profile of its Space (as a Space switch does).
  startup_taken_ = true;
  AddWindow(shell, current_space);
  if (SpacesEnabled()) {
    const SpaceInfo* space = space_model_.Find(current_space);
    if (space) {
      const std::string profile = space->profile_id;
      const uint64_t token =
          instances_host_->RequestSpaceBrowser(profile.c_str());
      if (token != 0) {
        pending_[token] = {shell, current_space, {}};
      }
    }
  }
  host_->ShowShell(shell, /*activate=*/true);
  ShowStoreNotice(shell);
  // The onboarding window goes when this window shows its Browser, or
  // after a while if none ever comes.
  HoldOnboardingClose();
}

void LinuxShellController::CloseAllWindows() {
  // Copied: ForgetWindow changes the map.
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (const auto& [shell, window] : windows_) {
    shells.push_back(shell);
  }
  for (phi_framework::ShellId shell : shells) {
    // Their Browsers close later (rule 16); AfterClosedBrowsersGone waits.
    const std::set<int64_t>& instances = windows_.at(shell)->instances;
    closing_browsers_.insert(instances.begin(), instances.end());
    // Forced (rule 5): the shell's Browsers go with it (rule 16), and the id
    // is dead when the call returns.
    host_->CloseShell(shell);
    ForgetWindow(shell);
  }
  startup_shell_ = 0;
  // Tabs waiting for a Space go with the account (Mac SpaceManager.swift:
  // 8924).
  waiting_tabs_.clear();
  // Sign-out ends every Incognito Space (Mac SpaceManager.swift:8925-8927)
  // and empties the "Open Link in Space" list (:8928-8929).
  space_model_.ClearIncognitoSpaces();
  PublishSpaceMenu("[]");
}

void LinuxShellController::AfterClosedBrowsersGone(std::function<void()> done) {
  browsers_gone_ = std::move(done);
  if (closing_browsers_.empty()) {
    PostBrowsersGone();
  }
}

void LinuxShellController::PostBrowsersGone() {
  if (!browsers_gone_) {
    return;
  }
  // From a task: the wait's end may close other Browsers (the onboarding
  // window's), which OnBrowserWindowClosing must not (shared ABI rule 4).
  PostClosure(0, std::move(browsers_gone_));
  browsers_gone_ = nullptr;
}

void LinuxShellController::DeclareReservedKeys() {
  std::vector<phi_framework::PhiShellChord> chords =
      shortcuts_.ReservedChords();
  if (extra_) {
    const std::vector<phi_framework::PhiShellChord> extra = extra_->Chords();
    chords.insert(chords.end(), extra.begin(), extra.end());
  }
  host_->SetReservedKeys(chords.data(), chords.size());
}

void LinuxShellController::SetShortcutOverrides(
    const ShortcutOverrides& overrides) {
  shortcuts_.SetOverrides(overrides);
  // The Shortcuts pane shows the new keys (Mac rebuilds on
  // shortcutsDidChange, ShortcutsViewModel.swift:221-228).
  if (settings_) {
    settings_->Refresh();
  }
  // Every shell takes the new set at once (header rule 21); before the
  // first declaration OnProfileLoaded sends it.
  if (reserved_declared_) {
    DeclareReservedKeys();
  }
}

std::vector<SettingsShortcutGroup>
LinuxShellController::ShortcutGroupsForSettings() const {
  std::vector<std::string> names;
  for (const SpaceInfo& space : space_model_.listed()) {
    names.push_back(space.name);
  }
  return BuildShortcutGroups(shortcuts_, names);
}

void LinuxShellController::OnProfileLoaded() {
  profile_loaded_ = true;
  if (opened_ || creating_) {
    return;
  }
  // CreateShell may call back into the client before it returns (the header
  // does not promise callbacks only come later, rules 5-7 say any host call
  // may re-enter). Such a callback names an id this function has not seen
  // yet, so it is ignored (no window for it yet), and a nested OnProfileLoaded
  // is refused by creating_ (a test covers it).
  if (!reserved_declared_) {
    // Before the first shell exists, so before the first key can arrive
    // (header rule 21). Chromium's table is fixed for the process: one read
    // (shell header rule 67).
    StringCollector accelerators;
    host_->GetChromiumAccelerators(&accelerators);
    shortcuts_.SetChromiumAccelerators(
        ParseChromiumAccelerators(accelerators.text));
    reserved_declared_ = true;
    DeclareReservedKeys();
  }
  if (gate_ && !gate_->CanOpenPhiWindow()) {
    // The onboarding window is the one window now; OpenPhiWindow opens the
    // Phi window when access is granted.
    if (onboarding_) {
      onboarding_->OnProfileLoaded();
    }
    return;
  }
  std::string current_space;
  if (SpacesEnabled()) {
    space_model_.SetSpaces(NamedSpaces(spaces_->LoadSpaces()));
    current_space = StartupSpace();
    // Session restore: the startup window is the
    // window of the record's landing entry, on that entry's Space (Mac lands
    // every on-screen entry on its own active Space, SpaceManager.swift:
    // 3145-3157). The record is read once, with the account's Spaces.
    // "Restore last session" off: no record is read, so the window is a new
    // one; the run still writes its own record.
    restore_.Load(restore_enabled_ ? spaces_->LoadRestoreRecord()
                                   : session_restore::RestoreRecord{});
    if (const std::optional<size_t> landing = restore_.landing_entry()) {
      const std::string& active = restore_.record()[*landing].active_space;
      if (space_model_.FindStored(active)) {
        current_space = active;
      }
    }
    base_state_.has_spaces = true;
    base_state_.spaces = space_model_.listed();
  }
  creating_ = true;
  // The landing entry's rectangle: the window exists before its Browser
  // is claimed and the interface cannot resize or move it afterwards.
  phi_framework::ShellId shell = CreateRestoredShell(restore_.landing_entry());
  creating_ = false;
  if (shell == 0) {
    return;  // No profile yet or refused: the next profile tries again.
  }
  opened_ = true;
  startup_shell_ = shell;
  // Recorded before ShowShell, which may re-enter.
  AddWindow(shell, current_space);
  host_->ShowShell(shell, /*activate=*/true);
  ShowStoreNotice(shell);
}

phi_framework::ShellId LinuxShellController::OnBrowserNeedsShell(
    int64_t window_id) {
  // Called from inside Browser::Create (header, rule 12): the host calls that
  // make a window are fine here, nothing that creates or closes Browsers.
  Creation creation;
  if (auto it = creations_.find(window_id); it != creations_.end()) {
    creation = std::move(it->second);
    creations_.erase(it);
  }
  // An agent task's Browser: a hidden instance of the Phi
  // window used last, in no Space and never presented (Mac
  // AgentSpaceManager.swift:771-795: the window is made hidden, not
  // active). With no such window, or the gate shut, its task fails and the
  // Browser is closed; one whose task gave up is held and closed as a
  // forgotten request below.
  const AgentClaim claim = creation.token != 0 && window_id > 0
                               ? agent_spaces_.Claim(creation.token)
                               : AgentClaim::kNone;
  if (claim == AgentClaim::kWanted) {
    const phi_framework::ShellId shell = feature_host_->AgentHostShell();
    if (shell == 0 || !FindWindow(shell)) {
      agent_spaces_.OnBrowserHosted(creation.token, window_id, false);
      stray_pending_.insert(window_id);
      host_->PostTask(&LinuxShellController::RunStrayCloserTask,
                      new PostedStrayWindow{this, window_id}, 0);
      return 0;
    }
    instance_shell_[window_id] = shell;
    agent_instances_.insert(window_id);
    agent_spaces_.OnBrowserHosted(creation.token, window_id, true);
    return shell;
  }
  if (claim == AgentClaim::kForgotten) {
    forgotten_tokens_.insert(creation.token);
  }
  if (onboarding_ && onboarding_->wanted() && onboarding_->shell() == 0 &&
      gate_ && !gate_->CanOpenPhiWindow()) {
    // The window was asked for and is not there (no profile when it was
    // asked): a Browser must not come before it, or it would be a bare
    // window beside a gate that is shut.
    onboarding_->OnProfileLoaded();
  }
  // The fresh sign-in's Browser: a window of its
  // own. Refused, its token is forgotten and the next branch holds it.
  if (const phi_framework::ShellId shell =
          ClaimSignInBrowser(window_id, creation.token);
      shell != 0) {
    return shell;
  }
  if (creation.token != 0 && window_id > 0 &&
      forgotten_tokens_.erase(creation.token) != 0) {
    // The Browser of a sign-in that is over. Held hidden where there is a
    // shell (the onboarding window, else the Phi window used last), never
    // shown, and closed from a task; with no shell at all it is the
    // caller's to close.
    const phi_framework::ShellId shell =
        onboarding_ && onboarding_->shell() != 0 ? onboarding_->shell()
                                                 : FocusedNormalShell();
    Window* window = FindWindow(shell);
    if (shell == 0 || (!window && !(onboarding_ && onboarding_->Owns(shell)))) {
      stray_pending_.insert(window_id);
      host_->PostTask(&LinuxShellController::RunStrayCloserTask,
                      new PostedStrayWindow{this, window_id}, 0);
      return 0;
    }
    instance_shell_[window_id] = shell;
    if (window) {
      window->instances.insert(window_id);
      kept_hidden_.insert(window_id);
    }
    host_->PostTask(&LinuxShellController::RunCloseStrayTask,
                    new PostedStray{this, shell, window_id}, 0);
    return shell;
  }
  if (onboarding_ && onboarding_->shell() != 0 && window_id > 0) {
    if (creation.token != 0 && creation.token == login_token_) {
      // The Browser of the embedded sign-in: shown in the onboarding window.
      login_token_ = 0;
      login_browser_ = window_id;
      login_view_ = LoginView::kUnseen;
      instance_shell_[window_id] = onboarding_->shell();
      return onboarding_->shell();
    }
    if (gate_ && !gate_->CanOpenPhiWindow()) {
      // Behind the access gate no Phi window opens, and a Browser does not
      // join an open one. This one is held, hidden, in the onboarding
      // window (Mac's dangling window, Windows' held shell): never a bare
      // Chromium window (rule 12's fallback), never shown.
      parked_.insert(window_id);
      instance_shell_[window_id] = onboarding_->shell();
      return onboarding_->shell();
    }
  }
  if (window_id <= 0 || !AnyPhiWindowOpen()) {
    return 0;  // The Browser shows its own window (the fallback path).
  }
  if (gate_ && !gate_->CanOpenPhiWindow()) {
    // Behind the gate with no onboarding window to hold it: the fallback
    // path of rule 12 (a bare window; only a client with no onboarding
    // window gets here).
    return 0;
  }
  if (creation.standalone_incognito) {
    // Shell header rule 50: an incognito Phi window of its own, belonging to
    // no Space (Mac PhiChromiumCoordinator.swift:2847-2851).
    return OpenIncognitoWindow(window_id);
  }
  if (!SpacesEnabled()) {
    // Without Spaces the one shell takes every Browser, never an incognito
    // window (it
    // holds its one Browser only: a rule of that kind of window itself).
    for (auto& [shell, entry] : windows_) {
      if (!IsIncognito(*entry)) {
        entry->instances.insert(window_id);
        instance_shell_[window_id] = shell;
        return shell;
      }
    }
    return 0;  // The Browser shows its own window (the fallback path).
  }
  // A member of a whole Phi window's close that Undo Close brings back, by
  // its close id before anything else of a restore (a parked window the
  // close takes along carries `restored_from` too, rule 28; Mac ranks the
  // restored Space's target above the session restore's claim,
  // PhiChromiumCoordinator.swift:2879-2915). In Mac's order (:2871-2888): a
  // member on a profile no Space is bound to, then one whose Space is
  // deleted, an agent's or another profile's now (SpaceManager.swift:
  // 4608-4625), is closed on arrival and records nothing; its tabs go into
  // no other Space.
  if (creation.token == 0 && !creation.window_close_id.empty()) {
    if (ProfileHasNoSpace(creation.profile)) {
      return DiscardUndoCloseMember(window_id, creation,
                                    "no Space uses its profile");
    }
    if (session_restore::DiscardsWindowCloseMember(
            creation.window_close_id, creation.restored_space, creation.profile,
            KnownSpaces())) {
      return DiscardUndoCloseMember(window_id, creation,
                                    "its Space is gone, an agent's or of "
                                    "another profile");
    }
    if (!creation.restored_space.empty()) {
      return PlaceUndoCloseMember(window_id, creation);
    }
  }
  // A Browser session restore re-creates goes back to its record entry's
  // window and Space, claimed by its previous-session id (Mac
  // claimRestoredWindow, SpaceManager.swift:2796-2809). One tab restore
  // reopens carries its Space instead and is never matched (Mac ranks
  // restoredSpaceTarget first, PhiChromiumCoordinator.swift:2836-2855).
  // A parked window rebuilt for a switch arrives before
  // MaterializeGhostWindow returns, with its previous-session id (the
  // experiment, reports/02-experiment.md step 3): it goes to the window that
  // switched, never through the cold start's claim (Mac
  // SpaceManager.swift:10140-10146).
  if (creation.token == 0 && creation.restored_space.empty() &&
      creation.restored_from > 0) {
    auto note = materializing_.find(creation.restored_from);
    if (note != materializing_.end()) {
      Materializing target = std::move(note->second);
      materializing_.erase(note);
      if (Window* window = FindWindow(target.shell)) {
        window->instances.insert(window_id);
        instance_shell_[window_id] = target.shell;
        materialized_[window_id] = {target.space, std::move(target.pages)};
        if (change_rebuild_ &&
            change_rebuild_->ghost == creation.restored_from) {
          change_rebuild_->rebuilt = window_id;
        }
        std::fprintf(stderr,
                     "[PhiClient] session restore: Browser %lld rebuilt "
                     "parked window %d for Space %s\n",
                     static_cast<long long>(window_id), creation.restored_from,
                     target.space.c_str());
        return target.shell;
      }
    }
  }
  const bool record = restore_.has_record();
  if (creation.token == 0 && creation.restored_space.empty() &&
      creation.restored_from > 0 && record) {
    if (const std::optional<session_restore::Claim> claim =
            restore_.ClaimById(creation.restored_from)) {
      return PlaceRestoredBrowser(window_id, *claim);
    }
  }
  phi_framework::ShellId shell = 0;
  if (creation.token != 0) {
    // A Browser this client asked for goes to the window that asked, whichever
    // window has the keyboard now.
    auto it = pending_.find(creation.token);
    shell = it != pending_.end() ? it->second.shell : FocusedNormalShell();
  } else if (!startup_taken_ && FindWindow(startup_shell_) &&
             !(record && creation.restored_from > 0)) {
    // With a record the startup window waits for its entry's Browser; one the
    // record does not know gets a window of its own (below).
    shell = startup_shell_;
  } else {
    // Also a restored Browser no record holds, with or without a
    // record (Mac SpaceManager.swift:2821-2828: never reattached by profile,
    // a fresh window on the resolved Space, PhiChromiumCoordinator.swift:
    // 2879-2890).
    return OpenNewWindow(window_id, creation.restored_space,
                         /*restored=*/creation.restored_from != 0);
  }
  Window* window = FindWindow(shell);
  if (!window) {
    return 0;
  }
  window->instances.insert(window_id);
  instance_shell_[window_id] = shell;
  return shell;
}

void LinuxShellController::OnBrowserWindowCreated(
    int64_t window_id,
    phi_framework::WindowKind kind,
    uint64_t request_token,
    const char* profile_id,
    bool off_the_record) {
  // Before anything presents it: a History tab's page is for this profile.
  browser_profiles_[window_id] = {profile_id ? profile_id : "", off_the_record};
  // A Browser of a Space an agent named may have
  // joined a Phi window.
  const AgentScopeRefresh refresh(agent_spaces_);
  if (kind == phi_framework::WindowKind::kPopup && off_the_record) {
    off_record_popups_.insert(window_id);
  }
  if (agent_instances_.count(window_id) != 0) {
    // An agent task's Browser: its task runs; it is never presented.
    if (kind == phi_framework::WindowKind::kAgent) {
      agent_spaces_.OnBrowserCreated(window_id);
    }
    return;
  }
  // Only the normal kinds are presented; the others are not part of this
  // milestone.
  const bool normal = kind == phi_framework::WindowKind::kUser ||
                      kind == phi_framework::WindowKind::kSpace;
  if (window_id == sign_in_.browser && sign_in_.shell != 0) {
    // The fresh sign-in's: not presented, its window not shown, until a web
    // page has committed (PresentSignInWindowOnCommit). Its page is loaded
    // from a task: the Browser has no tab yet.
    PostClosure(0, [this, window_id] {
      if (sign_in_.browser == window_id && sign_in_.shell != 0 &&
          sign_in_listener_) {
        sign_in_listener_->OnSignInWindowReady(window_id);
      }
    });
    return;
  }
  if (window_id == login_browser_ && onboarding_ && onboarding_->shell() != 0) {
    // Not presented yet: its first page is the new tab page, and until a web
    // page has committed the area shows the signing-in page's waiting state,
    // as Mac shows its waiting view (LoginViewController.swift:395-397,
    // :569-584). OnWindowChanged presents it.
    if (login_listener_) {
      // From a task: the Browser has no tab while it is being announced (the
      // framework adds the first one after the callback returns), so a page
      // cannot be loaded into it yet.
      host_->PostTask(&LinuxShellController::RunLoginReadyTask,
                      new PostedLogin{this, window_id}, 0);
    }
    return;
  }
  Window* window = WindowOfInstance(window_id);
  // The standalone incognito Browser's own path: no Space to bind it to.
  if (window && IsIncognito(*window)) {
    if (normal) {
      OnIncognitoBrowserCreated(window_id);
    }
    return;
  }
  if (SpacesEnabled()) {
    if (normal && window && kept_hidden_.count(window_id) == 0) {
      OnSpaceBrowserCreated(window_id, request_token, profile_id,
                            off_the_record);
    }
    return;
  }
  // Without Spaces only the first instance is presented.
  if (!normal || !window || window->presented != 0 ||
      kept_hidden_.count(window_id) != 0) {
    return;
  }
  // PresentInstance may show the Browser, which calls OnHostedWindowShow
  // before it returns, and may re-enter us in any other way: the state is
  // recorded first and re-checked after.
  const phi_framework::ShellId shell = window->shell;
  window->presented = window_id;
  const bool presented = host_->PresentInstance(shell, window_id);
  window = FindWindow(shell);
  if (!window || window->presented != window_id) {
    return;
  }
  if (presented) {
    SendPlaceholderState(shell);
    SyncTabs(shell);
    downloads_ui_.OnBrowserPresented(shell);
  } else {
    window->presented = 0;
  }
}

void LinuxShellController::OnHostedWindowShow(int64_t window_id,
                                              bool activate,
                                              bool* handled) {
  if (!handled || window_id == 0) {
    return;
  }
  if (window_id == peek_move_target_) {
    *handled = true;
    return;
  }
  if (agent_instances_.count(window_id) != 0) {
    // An agent task's page asking for attention (window.focus(), a
    // notification click) neither switches the user's window nor raises it
    // (Mac keeps the agent's window hidden and
    // never makes it active, AgentSpaceManager.swift:771-795).
    return;
  }
  Window* window = WindowOfInstance(window_id);
  if (window && window_id == window->presented) {
    *handled = true;
    // The page asking for attention in the Space its window shows (a
    // beforeunload dialog on quit while another window covers this one,
    // window.focus()): the window is raised, as Mac presentRequestedSession
    // does for a presented Space too (SpaceManager.swift:11243-11255). Not
    // for the Browser's own show and activate inside its creation (fresh_).
    if (activate && SpacesEnabled() && fresh_.count(window_id) == 0) {
      host_->ShowShell(window->shell, /*activate=*/true);
    }
    return;
  }
  if (!SpacesEnabled() || !window) {
    return;
  }
  // The first call of an instance is Chromium showing the Browser it just
  // made; any later one is the page asking for the user's attention
  // (window.focus(), a notification click, a beforeunload dialog),
  // as Mac (windowRequestedPresentation): switch the window the Browser
  // belongs to (not the one with the keyboard) to its Space and ask for that
  // window to be activated (Wayland only lets that be a request).
  if (fresh_.count(window_id) != 0) {
    return;
  }
  // A restored sibling's request before it was ever shown is not the
  // user's switch (Mac SpaceManager.swift:11310-11313).
  if (restored_siblings_.count(window_id) != 0) {
    return;
  }
  const std::string space = space_model_.SpaceOfWindow(window_id);
  if (space.empty()) {
    return;
  }
  const phi_framework::ShellId shell = window->shell;
  SelectSpace(shell, space);
  window = FindWindow(shell);
  if (window && window->presented == window_id) {
    *handled = true;
    host_->ShowShell(shell, /*activate=*/true);
  }
}

void LinuxShellController::OnBrowserWindowClosing(int64_t window_id) {
  off_record_popups_.erase(window_id);
  std::erase_if(load_progress_, [window_id](const auto& entry) {
    return entry.second.window == window_id;
  });
  // It may be a Browser of a named Space.
  const AgentScopeRefresh refresh(agent_spaces_);
  // A Reader panel, or the origin of open requests.
  reader_view_->OnBrowserClosing(window_id);
  reader_offer_->OnBrowserClosing(window_id);
  history_tab_pages_->OnBrowserClosing(window_id);
  browser_profiles_.erase(window_id);
  // A Peek, or a Peek's opener.
  peek_->OnBrowserClosing(window_id);
  peek_navs_.erase(window_id);
  if (closing_browsers_.erase(window_id) != 0 && closing_browsers_.empty()) {
    PostBrowsersGone();
  }
  const bool agent = agent_instances_.erase(window_id) != 0;
  if (agent) {
    // Its last page closed, its host window closed, or its task ended.
    agent_spaces_.OnBrowserClosed(window_id);
  }
  parked_.erase(window_id);
  stray_pending_.erase(window_id);
  if (window_id == sign_in_.browser) {
    // The window holds only this Browser: it goes too.
    CloseSignInWindow();
    if (sign_in_listener_) {
      sign_in_listener_->OnSignInWindowBrowserGone();
    }
  }
  if (window_id == login_browser_) {
    login_browser_ = 0;
    login_view_ = LoginView::kUnseen;
    if (login_listener_) {
      login_listener_->OnLoginBrowserClosed(window_id);
    }
  }
  fresh_.erase(window_id);
  creations_.erase(window_id);
  kept_hidden_.erase(window_id);
  restore_claims_.erase(window_id);
  discarded_restored_.erase(window_id);
  materialized_.erase(window_id);
  restored_siblings_.erase(window_id);
  reopened_.erase(window_id);
  undo_close_members_.erase(window_id);
  const std::string space = space_model_.RemoveInstance(window_id);
  pinned_bookmarks_.ForgetBrowser(window_id);
  group_overview_.ForgetBrowser(window_id);
  if (IsIncognitoSpaceId(space)) {
    // Its last Browser anywhere may be gone.
    PostReap();
  }
  auto owner = instance_shell_.find(window_id);
  if (owner == instance_shell_.end()) {
    return;
  }
  const phi_framework::ShellId shell = owner->second;
  instance_shell_.erase(owner);
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  window->instances.erase(window_id);
  window->split_style_pushed.erase(window_id);
  window->placeholder.erase(window_id);
  window->fullscreen.OnInstanceGone(window_id);
  // A Browser left its window (Mac evictWindow, SpaceManager.swift:
  // 13497-13506); refused while the window is torn down.
  WriteRestoreRecord();
  if (window->presented == window_id) {
    window->presented = 0;
    // An incognito window's only Browser closes with its last tab (an
    // off-the-record Browser keeps no placeholder, browser.cc:1401-1405):
    // the window goes with it, as on Mac. A rule of that kind of window
    // itself, so IsIncognito.
    const bool script_close =
        (SpacesEnabled() || IsIncognito(*window)) && !window->closing;
    SendPlaceholderState(shell);
    SyncTabs(shell);
    FollowShownSpaces();
    if (agent) {
      // The agent Space the window showed is gone with it: the
      // window leaves it (OnAgentSpacesChanged posted that); the window does
      // not close.
    } else if (script_close && IsIncognitoSpaceId(space) && !quitting_) {
      // An Incognito Space's Browser: the window goes to the default Space
      // instead (a task, as below). Not while quitting: every Browser goes,
      // and a switch would ask for one and save the default Space as the
      // last active one.
      PostIncognitoGone(shell, space);
    } else if (script_close && FindWindow(shell)) {
      // The presented instance was closed by the page, not by the user's
      // close of the window: the whole window goes (a task: no host call that
      // closes belongs in this callback).
      host_->PostTask(&LinuxShellController::RunCloseTask,
                      new PostedClose{this, shell}, 0);
    }
  }
}

void LinuxShellController::OnPlaceholderModeChanged(int64_t window_id,
                                                    bool entered) {
  Window* window = WindowOfInstance(window_id);
  if (!window) {
    return;  // Not an instance of ours: placeholder mode is only shown for
             // the presented instance.
  }
  if (entered) {
    window->placeholder.insert(window_id);
  } else {
    window->placeholder.erase(window_id);
  }
  if (window_id == window->presented) {
    SendPlaceholderState(window->shell);
    if (entered && new_tab_opens_omnibox_) {
      // Mac openOmniBoxForEmptyWindowIfConfigured (SpaceSessionController+
      // Actions.swift:37-63): with Omnibox an emptied window gets the
      // omnibox over its placeholder, one turn later (not inside the
      // framework's strip change).
      host_->PostTask(&LinuxShellController::RunEmptiedWindowPanelTask,
                      new PostedEmptied{this, window->shell, window_id}, 0);
    }
  }
}

void LinuxShellController::RequestShellFullscreen(phi_framework::ShellId shell,
                                                  bool enter) {
  // Called at once, also from inside Chromium's own fullscreen change: the
  // framework records the asked state when the call arrives (and does the
  // window's change from a later task of its own), so that the state is known
  // before anything that follows the window runs.
  host_->ShellWindowAction(shell,
                           enter ? phi_framework::kShellWindowEnterFullscreen
                                 : phi_framework::kShellWindowExitFullscreen);
}

void LinuxShellController::ReleaseInstanceFullscreen(int64_t window_id) {
  host_->PostTask(&LinuxShellController::RunReleaseTask,
                  new PostedFullscreen{this, 0, window_id, false}, 0);
}

void LinuxShellController::RunReleaseTask(void* context) {
  std::unique_ptr<PostedFullscreen> posted(
      static_cast<PostedFullscreen*>(context));
  LinuxShellController* controller = posted->controller;
  if (controller->commands_ && controller->WindowOfInstance(posted->window)) {
    controller->commands_->ExitContentFullscreen(posted->window);
  }
}

void LinuxShellController::OnHostedWindowFullscreen(int64_t window_id,
                                                    bool fullscreen,
                                                    bool* handled) {
  Window* window = WindowOfInstance(window_id);
  if (!window) {
    return;
  }
  const WindowFullscreen::Decision decision =
      window->fullscreen.OnInstanceRequest(
          window_id, window_id == window->presented, fullscreen);
  if (decision.shell != WindowFullscreen::Action::kNone) {
    RequestShellFullscreen(window->shell,
                           decision.shell == WindowFullscreen::Action::kEnter);
  }
  if (decision.release_instance) {
    ReleaseInstanceFullscreen(window_id);
  }
  if (handled) {
    *handled = true;
  }
}

void LinuxShellController::OnShellKey(phi_framework::ShellId shell,
                                      int64_t window_id,
                                      int32_t vk,
                                      uint32_t modifiers,
                                      bool* handled) {
  const bool sign_in = IsSignInShell(shell);
  if (sign_in || (onboarding_ && onboarding_->Owns(shell))) {
    // No Phi window to act on: every reserved chord is taken, and only the
    // quit chord means anything. Beside the Phi windows (a guest signs in, or
    // the account signs in again) it is the application's quit, as in the
    // settings window (Mac: Cmd+Q in any window, phi_app_controller_mac.mm
    // :1233-1271); behind the gate it closes the onboarding window, which
    // quits (Windows).
    KeyCommand key;
    if (handled) {
      *handled = true;
      if (shortcuts_.MapChord(vk, modifiers, &key) &&
          key.command == Command::kQuit) {
        if (sign_in || (gate_ && gate_->CanOpenPhiWindow())) {
          HandleAuxiliaryWindowKey(shell, vk, modifiers, handled);
        } else {
          onboarding_->OnQuitRequested(shell);
        }
      }
    }
    return;
  }
  if (settings_ && settings_->Owns(shell) && settings_->recording()) {
    // The page records a shortcut: the key is what the user records and runs
    // nothing, Ctrl+W and Ctrl+Q included (Mac swallows every key then,
    // ShortcutsSettingsView.swift:167-178).
    if (handled) {
      *handled = true;
    }
    settings_->ShortcutKeyTaken({vk, modifiers});
    return;
  }
  if ((settings_ && settings_->Owns(shell)) ||
      (about_ && about_->Owns(shell))) {
    HandleAuxiliaryWindowKey(shell, vk, modifiers, handled);
    return;
  }
  if (handled && peek_->IsPeek(window_id)) {
    // A reserved chord pressed in a Peek (shell header rule 59): see PeekKey.
    PeekKey(window_id, vk, modifiers, handled);
    return;
  }
  if (handled && reader_view_->IsPanel(window_id)) {
    // A reserved chord pressed in a Reader panel's page (shell header rule
    // 57): see PanelKey.
    PanelKey(window_id, vk, modifiers, handled);
    return;
  }
  // The presented instance (or 0, none) of one of our shells; anything else
  // is not ours.
  Window* window = FindWindow(shell);
  if (!handled || shell == 0 || !window ||
      (window_id != 0 && !HoldsInstance(*window, window_id))) {
    return;
  }
  // Escape with no other taker closes the group overview: Mac's monitor is
  // window-wide (GroupOverviewViewController.swift:79-91), and with the
  // keyboard in the shell page (a press in the sidebar) the key comes here.
  constexpr int32_t kVkEscape = 0x1B;
  if (vk == kVkEscape && modifiers == 0 &&
      !group_overview_.ShownGroup(shell).empty()) {
    *handled = true;
    group_overview_.Clear(shell);
    return;
  }
  HandleKey(shell, window_id, vk, modifiers, handled);
}

void LinuxShellController::OnOverlayReady(phi_framework::ShellId shell) {
  if (IsSignInShell(shell)) {
    return;  // No overlay of a Phi window is shown over the sign-in page.
  }
  // First: the page names its window in the /pageicon paths it asks for
  // (a resource request does not say which shell asked).
  Window* window = FindWindow(shell);
  const WindowMode mode = window ? window->state.mode : WindowMode::kNormal;
  const bool incognito_space =
      window && IsIncognitoSpaceId(window->current_space);
  if (window) {
    window->overlay_in_incognito_space = incognito_space;
  }
  host_->PostToOverlay(shell,
                       MakeOverlayShell(shell, mode, incognito_space).c_str());
  overlay_manager_.OnOverlayReady(shell);
}

void LinuxShellController::OnOverlayMessage(phi_framework::ShellId shell,
                                            const char* json_utf8) {
  if (shell == 0 || !FindWindow(shell) || !json_utf8) {
    return;
  }
  overlay_manager_.OnOverlayMessage(shell, json_utf8);
}

void LinuxShellController::OnOverlayOutsidePress(phi_framework::ShellId shell,
                                                 int32_t x,
                                                 int32_t y) {
  Window* window = shell == 0 ? nullptr : FindWindow(shell);
  if (!window) {
    return;
  }
  downloads_ui_.NotePress(shell, x, y);
  extensions_ui_.NotePress(shell, x, y);
  window->search_tabs_button.NotePress(tab_search_.IsOpen(shell), x, y);
  address_panel_.NotePress(shell, x, y);
  overlay_manager_.OnOutsidePress(shell);
}

void LinuxShellController::OnOverlayDismissed(phi_framework::ShellId shell,
                                              int32_t reason) {
  if (shell == 0 || !FindWindow(shell)) {
    return;
  }
  overlay_manager_.OnOverlayDismissed(shell, reason);
}

void LinuxShellController::OnShellDeactivated(phi_framework::ShellId shell) {
  if (active_shell_ == shell) {
    active_shell_ = 0;
    if (shell != 0 && phi_window_activation_) {
      phi_window_activation_(false);
    }
  }
  if (FindWindow(shell)) {
    extensions_ui_.OnShellActivation(shell, /*activated=*/false);
    overlay_manager_.OnShellDeactivated(shell);
  }
}

void LinuxShellController::RunExtraTask(void* context) {
  std::unique_ptr<PostedExtra> posted(static_cast<PostedExtra*>(context));
  if (posted->controller->extra_) {
    posted->controller->extra_->OnChord(posted->shell, posted->vk,
                                        posted->modifiers);
  }
}

void LinuxShellController::ShowStoreNotice(phi_framework::ShellId shell) {
  // A feedback give-up no Phi window was active for: told here, in
  // the Phi window just shown and activated, once.
  if (feedback_given_up_held_) {
    feedback_given_up_held_ = false;
    overlay_manager_.ShowNotice(shell, FeedbackGivenUpNotice());
  }
  // An end no Phi window was there for, of the store the shell
  // still holds.
  if (store_ended_held_) {
    const bool same_store = *store_ended_held_ == store_generation_;
    store_ended_held_.reset();
    if (same_store) {
      ShowStoreEnded(store_generation_, shell);
    }
  }
  if (!spaces_ || spaces_->OpenFailure() == StoreOpenFailure::kNone) {
    return;
  }
  if (const std::optional<StoreProblem> problem =
          StoreProblemOf(spaces_->OpenFailure())) {
    ShowStoreProblem(shell, *problem);
    return;
  }
  const bool newer = spaces_->OpenFailure() == StoreOpenFailure::kNewerApp;
  DialogButton ok;
  ok.id = "ok";
  // Mac LocalStore.swift:286-293; the other failure's texts are Mac's
  // LocalStore.swift:262-272 with "this device" for "this Mac".
  ok.label = i18n::T("localData.compatibilityAlert.dismissButton");
  ok.is_default = true;
  DialogSpec dialog;
  dialog.title =
      newer ? i18n::T("localData.compatibilityAlert.updateRequiredTitle")
            : i18n::T("localData.openFailedAlert.title");
  dialog.body =
      newer ? i18n::T("localData.compatibilityAlert.newerVersionMessage")
            : i18n::T("linux.localData.openFailure.message");
  dialog.buttons = {ok};
  if (overlay_manager_.OpenDialog(shell, std::move(dialog), {}) == 0) {
    std::fprintf(stderr, "[PhiClient] the local store notice was refused\n");
  }
}

// static
std::optional<LinuxShellController::StoreProblem>
LinuxShellController::StoreProblemOf(StoreOpenFailure failure) {
  switch (failure) {
    case StoreOpenFailure::kAccountDataUnavailable:
      return StoreProblem::kMountFailed;
    case StoreOpenFailure::kAccountDataRefused:
      return StoreProblem::kRefused;
    default:
      return std::nullopt;
  }
}

LinuxShellController::StoreDialog LinuxShellController::ShowStoreProblem(
    phi_framework::ShellId shell,
    StoreProblem problem) {
  // Mac presentStoreProblem (AccountDataCore.swift:913-949):
  // once in a run (storeAlertShown, :928-932, one flag for every store
  // problem), on the Phi window, never blocking the launch. No delay and no
  // retry for a missing window (Mac :218-219, :921-927): the store opened
  // before this window was shown and activated (no
  // timer); an end during the run waits for the next Phi window.
  if (store_alert_shown_) {
    return StoreDialog::kShownBefore;
  }
  store_alert_shown_ = true;
  DialogButton not_now;
  not_now.id = "not_now";
  not_now.label = i18n::T("sync.core.store.alert.later");
  DialogButton try_again;
  try_again.id = "try_again";
  try_again.label = i18n::T("sync.core.store.retry");
  try_again.is_default = true;
  DialogSpec dialog;
  // Mac's `message` (DataCoreSyncReport.swift:194-208) with "Mac" ->
  // "device".
  switch (problem) {
    case StoreProblem::kMountFailed:
      dialog.title = i18n::T("linux.sync.core.store.mountFailed");
      break;
    case StoreProblem::kRefused:
      dialog.title = i18n::T("linux.sync.core.store.refused");
      break;
    case StoreProblem::kRuntimeEnded:
      dialog.title = i18n::T("linux.sync.core.store.runtimeEnded");
      break;
  }
  // Mac :936-939. Not for an end during the run: there
  // the last data stays shown, read-only, unlike Mac's.
  if (problem != StoreProblem::kRuntimeEnded) {
    dialog.body = i18n::T("sync.core.store.alert.detail");
  }
  // Mac's first button, the default one, is Try Again; the page puts the
  // default last. Not Now and Escape leave the store as it is (:942-943).
  dialog.buttons = {not_now, try_again};
  const uint32_t id = overlay_manager_.OpenDialog(
      shell, std::move(dialog), [this, shell](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.id != "try_again") {
          return;
        }
        // Mac :945-947. The re-open replaces the store the shell holds:
        // not from inside the overlay's answer.
        store_alert_shown_ = false;
        PostClosure(0, [this, shell] { ReopenStore(shell); });
      });
  if (id == 0) {
    // Not shown: a later Phi window may show it.
    store_alert_shown_ = false;
    std::fprintf(stderr, "[PhiClient] the local store notice was refused\n");
    return StoreDialog::kRefused;
  }
  return StoreDialog::kShown;
}

void LinuxShellController::ReopenStore(phi_framework::ShellId shell) {
  if (!store_reopener_) {
    return;
  }
  store_reopener_();
  // Linux differs from Mac's code (a Linux
  // choice): a Try Again that fails again asks again, in the
  // window it was asked from (a window that closed meanwhile: the next Phi
  // window shown and activated). Mac's problem feed tells only a change
  // (DataCoreSyncReport.swift:256-263), so Mac shows no second alert; for
  // Mac's behaviour, drop this call. The title is that of the new failure.
  if (!FindWindow(shell) || !spaces_) {
    return;
  }
  if (const std::optional<StoreProblem> problem =
          StoreProblemOf(spaces_->OpenFailure())) {
    ShowStoreProblem(shell, *problem);
  }
}

void LinuxShellController::OnStoreEnded() {
  // This may run inside a call into the source (a
  // write's wait, space_host.h): only record which store ended and post.
  const uint64_t generation = store_generation_;
  PostClosure(0, [this, generation] { ShowStoreEnded(generation, 0); });
}

void LinuxShellController::ShowStoreEnded(uint64_t generation,
                                          phi_framework::ShellId shell) {
  // The store was replaced meanwhile (Try Again of another dialog, an
  // account switch): its end says nothing.
  if (!spaces_ || generation != store_generation_) {
    return;
  }
  // Mac presentStoreProblem (AccountDataCore.swift:921): the window in
  // front, else the first visible window; with none, held for the next Phi
  // window shown and activated (ShowStoreNotice, which names it) instead of
  // Mac's 2 s retries (no timer). No automatic re-mount (Mac
  // :901-910 mounts again once).
  if (!shell) {
    shell = FindWindow(active_shell_) ? active_shell_ : 0;
  }
  if (!shell && !windows_.empty()) {
    shell = windows_.begin()->first;
  }
  if (!shell) {
    std::fprintf(stderr,
                 "[PhiClient] the local store ended; its notice waits for a "
                 "Phi window\n");
    store_ended_held_ = generation;
    return;
  }
  // Mac :935: the same alert as an open failure, with the sentence of
  // `runtimeEnded` (DataCoreSyncReport.swift:204-208).
  if (ShowStoreProblem(shell, StoreProblem::kRuntimeEnded) ==
      StoreDialog::kRefused) {
    // Refused by the overlay: the next Phi window shown may show it.
    store_ended_held_ = generation;
  }
}

void LinuxShellController::OnPageKey(int64_t window_id,
                                     int vk,
                                     bool ctrl,
                                     bool shift,
                                     bool alt,
                                     bool* handled) {
  const uint32_t modifiers = (ctrl ? phi_framework::kShellKeyCtrl : 0) |
                             (shift ? phi_framework::kShellKeyShift : 0) |
                             (alt ? phi_framework::kShellKeyAlt : 0);
  if (handled && window_id != 0 && window_id == sign_in_.browser) {
    // Every key the identity page leaves is consumed: no Chromium
    // accelerator (a History tab, a download list, a new window) runs in
    // the fresh sign-in's window.
    *handled = true;
    return;
  }
  if (handled && peek_->IsPeek(window_id)) {
    // A key the Peek's page left (shell header rule 59): see PeekKey.
    PeekKey(window_id, vk, modifiers, handled);
    return;
  }
  if (handled && reader_view_->IsPanel(window_id)) {
    // A key the reader page left (shell header rule 57): see PanelKey.
    PanelKey(window_id, vk, modifiers, handled);
    return;
  }
  Window* window = WindowOfInstance(window_id);
  if (!handled) {
    return;
  }
  if (!window) {
    // Not an instance of ours: not ours, except an off-the-record popup's
    // Show History.
    KeyCommand key;
    if (off_record_popups_.count(window_id) != 0 &&
        shortcuts_.MapChord(vk, modifiers, &key) &&
        key.command == Command::kShowHistory) {
      *handled = true;
      // From a later task, as every command (header rule 23).
      PostClosure(0, [this, window_id] {
        if (commands_ && off_record_popups_.count(window_id) != 0) {
          commands_->NewTab(window_id, kHistoryUrl);
        }
      });
    }
    return;
  }
  HandleKey(window->shell, window_id, vk, modifiers, handled);
}

void LinuxShellController::PeekKey(int64_t peek,
                                   int32_t vk,
                                   uint32_t modifiers,
                                   bool* handled) {
  // A key pressed with the keyboard in a Peek arrives with the Peek
  // Browser's id. Escape without modifiers, Close Tab, Back and Forward
  // close the Peek and never reach its opener (Mac PeekPanelController.
  // swift:1318-1344); from a later task, as every command (header rule 23).
  const std::optional<Peek::Opener> opener = peek_->OpenerOf(peek);
  if (!opener) {
    return;
  }
  constexpr int32_t kVkEscape = 0x1B;
  KeyCommand key;
  if ((vk == kVkEscape && modifiers == 0) ||
      (shortcuts_.MapChord(vk, modifiers, &key) &&
       (key.command == Command::kCloseTab || key.command == Command::kBack ||
        key.command == Command::kForward))) {
    *handled = true;
    PostClosure(0, [this, peek] { peek_->Close(peek); });
    return;
  }
  // Every other key is a key of the opener's Phi window, with the Peek's id
  // kept for RunPeekKey (as PanelKey): the page commands act on the Peek
  // (Mac BrowserState.swift:4851-4870), the others on the window.
  HandleKey(opener->shell, peek, vk, modifiers, handled);
}

void LinuxShellController::PanelKey(int64_t panel,
                                    int32_t vk,
                                    uint32_t modifiers,
                                    bool* handled) {
  // A key pressed with the keyboard in a Reader panel's page arrives with the
  // panel Browser's id (shell header rule 57). It is run as a key of its
  // origin's Phi window, with the panel's id kept for RunKey.
  // A panel whose reader page has not arrived (or is gone) has no keys: they
  // go on to Chromium.
  const std::optional<ReaderView::Origin> origin =
      reader_view_->OriginOf(panel);
  if (!origin || origin->shell == 0) {
    return;
  }
  HandleKey(origin->shell, panel, vk, modifiers, handled);
}

void LinuxShellController::RunPanelKey(const KeyCommand& key, int64_t panel) {
  const std::optional<ReaderView::Origin> origin =
      reader_view_->OriginOf(panel);
  if (!origin) {
    return;  // Closed meanwhile.
  }
  switch (key.command) {
    case Command::kCloseTab:
    case Command::kToggleReaderView:
    case Command::kBack:
    case Command::kForward:
      // Mac ReaderPanelController.swift:383-386, :394-398: Close Tab, the
      // Reader shortcut, Back and Forward close the reader only; the origin
      // tab stays and does not navigate.
      reader_view_->CloseFromPanel(panel);
      return;
    case Command::kReload:
      // The reader page reloads.
      if (commands_) {
        commands_->Reload(panel, /*bypass_cache=*/false);
      }
      return;
    case Command::kToggleDevTools:
    case Command::kDevTools:
      // Rule 19: Chromium's page commands act on the reader page.
      if (commands_) {
        commands_->ExecuteChromiumCommand(
            panel, key.command == Command::kDevTools ? kIdcDevTools
                                                     : kIdcDevToolsToggle);
      }
      return;
    case Command::kClearBrowsingData:
      // On the origin's Browser, where Chromium keeps one
      // settings tab per Browser as on a plain page; never a tab in the
      // panel Browser.
      if (commands_) {
        commands_->ExecuteChromiumCommand(origin->window,
                                          kIdcClearBrowsingData);
      }
      return;
    case Command::kViewSource:
      // A Linux choice (Mac's routing is not read to its
      // end): the origin page's source, in a new tab of the origin's Browser,
      // never a second tab in the panel Browser. The reader goes with its tab
      // as for any tab switch.
      if (commands_) {
        commands_->ExecuteChromiumCommand(origin->window, kIdcViewSource);
      }
      return;
    default:
      // Every other command as pressed on the origin's page (Mac: "other
      // unmatched keys keep their normal routing", ReaderPanelController.
      // swift:379-381); Ctrl+L goes to the address bar (:400-403). Nothing
      // runs on the panel Browser, which is no Space instance.
      RunKey(key, origin->shell, origin->window, /*placeholder=*/false);
      return;
  }
}

void LinuxShellController::RunPeekKey(const KeyCommand& key, int64_t peek) {
  const std::optional<Peek::Opener> found = peek_->OpenerOf(peek);
  const Peek::Opener opener = found.value_or(Peek::Opener());
  Window* window = found ? FindWindow(opener.shell) : nullptr;
  if (!window || !HoldsInstance(*window, opener.window) ||
      peek_->Shown(opener.shell) != peek) {
    // Mac drops what was aimed at a peek that is gone (OmniBoxViewModel.
    // swift:770-779); never sent on to the opener.
    std::fprintf(stderr,
                 "[PhiClient] a key of a Peek no longer shown is dropped\n");
    return;
  }
  switch (key.command) {
    case Command::kReload:
      if (commands_) {
        commands_->Reload(peek, /*bypass_cache=*/false);
      }
      return;
    case Command::kToggleDevTools:
    case Command::kDevTools:
      // The tools dock in the Peek Browser, inside the card (Mac
      // PeekPanelController.swift:532-537).
      if (commands_) {
        commands_->ExecuteChromiumCommand(
            peek, key.command == Command::kDevTools ? kIdcDevTools
                                                    : kIdcDevToolsToggle);
      }
      return;
    case Command::kViewSource:
      ViewSourceOfPeek(peek, opener.window);
      return;
    case Command::kClearBrowsingData:
      // A window command (not in Mac's page command list, BrowserState.
      // swift:4851-4863): on the opener's Browser, never a tab in the Peek
      // Browser.
      if (commands_) {
        commands_->ExecuteChromiumCommand(opener.window, kIdcClearBrowsingData);
      }
      return;
    case Command::kBookmarkTab:
      BookmarkPeek(opener.shell, peek);
      return;
    case Command::kToggleReaderView:
      return;  // No Reader View in a Peek.
    default:
      // Every other command is the opener's Phi window's, as pressed there.
      RunKey(key, opener.shell, opener.window, /*placeholder=*/false);
      return;
  }
}

int64_t LinuxShellController::PageCommandTarget(const Window& window,
                                                int64_t browser) const {
  if (browser == 0 || browser != window.presented) {
    return browser;
  }
  const int64_t peek = peek_->Shown(window.shell);
  const std::optional<Peek::Opener> opener =
      peek != 0 ? peek_->OpenerOf(peek) : std::nullopt;
  return opener && opener->window == browser ? peek : browser;
}

TabItem LinuxShellController::PeekPage(int64_t peek) const {
  // TabItem::url is the committed address (visible_url the one loading).
  TabsSnapshot inside;
  if (!tab_backend_ || !tab_backend_->Snapshot(peek, &inside) ||
      inside.items.empty()) {
    return TabItem();
  }
  return inside.items.front();
}

void LinuxShellController::BookmarkPeek(phi_framework::ShellId shell,
                                        int64_t peek) {
  // A copy: the calls below may re-enter.
  const TabItem page = PeekPage(peek);
  if (page.url.empty()) {
    std::fprintf(stderr, "[PhiClient] Peek %lld has no page to bookmark\n",
                 static_cast<long long>(peek));
    return;
  }
  pinned_bookmarks_.BookmarkPage(shell, page.url, page.title);
}

void LinuxShellController::ShownPeekChanged(phi_framework::ShellId shell) {
  address_panel_.OnShownPeekChanged(shell);
  // Looked up after each call: each may re-enter.
  const Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  if (const int64_t peek = PageCommandTarget(*window, window->presented);
      peek != window->presented) {
    ReadPeekNav(peek);
  }
  SendNavIfChanged(shell);
}

void LinuxShellController::ReadPeekNav(int64_t peek) {
  // The address the page shows (the framework's nav url is the active tab's
  // visible one), Copy Link's text from its committed one (CopyLinkText, as
  // the instance's).
  const TabItem page = PeekPage(peek);
  NavState nav;
  nav.url = !page.visible_url.empty() ? page.visible_url : page.url;
  nav.copy_url = CopyLinkText(page.url);
  // The cue is read for a web page only, as TabModel reads the instance's.
  if (tab_backend_ &&
      (nav.url.starts_with("http:") || nav.url.starts_with("https:"))) {
    nav.not_secure = tab_backend_->NotSecure(peek);
  }
  // The read may call back: a Peek gone meanwhile is not kept.
  if (peek_->IsPeek(peek)) {
    peek_navs_[peek] = std::move(nav);
  }
}

void LinuxShellController::ViewSourceOfPeek(int64_t peek, int64_t window) {
  const std::string url = PeekPage(peek).url;
  if (url.empty()) {
    std::fprintf(stderr, "[PhiClient] Peek %lld has no page to view\n",
                 static_cast<long long>(peek));
    return;
  }
  OpenUserNewTab(window, "view-source:" + url);
}

void LinuxShellController::HandleKey(phi_framework::ShellId shell,
                                     int64_t window_id,
                                     int32_t vk,
                                     uint32_t modifiers,
                                     bool* handled) {
  KeyCommand key;
  if (!IsModifierAlone(vk)) {
    ThawRestoreRecord("a key");  // Spec choice 2: as quitting_.
    quitting_ = false;           // The user acts again: no quit is under way.
  } else if (quitting_ || restore_.frozen()) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: a modifier key alone keeps "
                 "the quit (%s)\n",
                 restore_.frozen() ? "frozen" : "not frozen");
  }
  Window* window = FindWindow(shell);
  if (window && (quit_confirm_dialog_ != 0 || quit_confirmed_) &&
      shortcuts_.MapChord(vk, modifiers, &key) &&
      key.command == Command::kQuit) {
    // The quit chord confirms the quit confirmation (QuitShortcut), also
    // over the dialog that takes every other key below; once its Quit was
    // pressed the quit is posted already and the chord adds nothing.
    *handled = true;
    if (!quit_confirmed_) {
      host_->PostTask(&LinuxShellController::RunKeyTask,
                      new PostedKey{this, key, shell, window_id, false}, 0);
    }
    return;
  }
  if (window && overlay_manager_.DialogOpen(shell)) {
    // A confirmation dialog is modal for its Phi window; the shortcuts
    // do nothing there until it closes. Every key is taken, so none reaches
    // the Space instance behind it either.
    *handled = true;
    return;
  }
  if (window && extra_) {
    for (const phi_framework::PhiShellChord& chord : extra_->Chords()) {
      if (chord.vk == vk && chord.modifiers == modifiers) {
        *handled = true;
        // From a later task, like every command (header rule 23).
        host_->PostTask(&LinuxShellController::RunExtraTask,
                        new PostedExtra{this, shell, vk, modifiers}, 0);
        return;
      }
    }
  }
  // Ctrl+U in a Reader panel or a Peek is a View
  // Source the client places, not Chromium's own in the panel or Peek
  // Browser; elsewhere it stays Chromium's.
  const bool from_peek = peek_->IsPeek(window_id);
  auto map_key = [&](KeyCommand* out) {
    // A moved View Source or Clear Browsing Data leaves its old key to the
    // table (taken, nothing runs).
    if (shortcuts_.MapChord(vk, modifiers, out)) {
      return true;
    }
    if (!from_peek && !reader_view_->IsPanel(window_id)) {
      return false;
    }
    if (vk == kVkU && modifiers == phi_framework::kShellKeyCtrl) {
      *out = {Command::kViewSource, 0};
      return true;
    }
    // Chromium's Ctrl+Shift+Delete (accelerator_table.cc) would open its tab
    // in the panel or Peek Browser.
    if (vk == kVkDelete && modifiers == (phi_framework::kShellKeyCtrl |
                                         phi_framework::kShellKeyShift)) {
      *out = {Command::kClearBrowsingData, 0};
      return true;
    }
    return false;
  };
  if (window && AgentLocked(*window) &&
      (!map_key(&key) || !AgentLockAllows(key.command))) {
    // Every other shortcut is swallowed while the agent controls the
    // window, Chromium's own too (Mac CommandDispatcher.swift:434-440).
    *handled = true;
    return;
  }
  if (window && FocusedTabMasked(*window) &&
      IsChromiumNavigationChord(vk, modifiers)) {
    // Chromium's own Home, Back and Forward
    // keys (accelerator_table.cc:147, :238-240) are taken while the focused
    // tab wears a user tab's mask (Mac CommandDispatcher.swift:205-210).
    *handled = true;
    return;
  }
  if (!window || !map_key(&key)) {
    return;
  }
  *handled = true;
  if (key.command == Command::kInert) {
    return;  // Taken, nothing runs, an open menu stays.
  }
  // Ctrl+L with the panel open closes it (Mac toggleOmniBox, Actions.swift:
  // 227-230); every other shortcut closes it too and then runs.
  const bool panel_was_open = address_panel_.IsOpen(shell);
  // Ctrl+J with the downloads popup open closes it (the toggle).
  const bool downloads_was_open = overlay_manager_.DownloadsOpen(shell);
  // Ctrl+Shift+A with tab search open closes it (Mac SSA:240-244); Ctrl+W
  // then only closes it (Mac handleCloseTab, SSA:67-71).
  const bool tab_search_was_open = tab_search_.IsOpen(shell);
  // A menu does not stay open under a command that changes what it was
  // opened on (Ctrl+W, Ctrl+T ...).
  overlay_manager_.OnShortcut(shell);
  if ((panel_was_open && key.command == Command::kFocusAddressBar) ||
      (downloads_was_open && key.command == Command::kDownloads) ||
      (tab_search_was_open && (key.command == Command::kTabSearch ||
                               key.command == Command::kCloseTab))) {
    return;
  }
  switch (key.command) {
    case Command::kSelectSpace:
    case Command::kPreviousSpace:
    case Command::kNextSpace:
      if (SpacesEnabled()) {
        break;  // Posted below: switching may create a Browser.
      }
      [[fallthrough]];
    case Command::kBookmarkTab:
      if (key.command == Command::kBookmarkTab &&
          pinned_bookmarks_.HasBookmarkStore()) {
        break;  // Posted below like the other commands (RunKey).
      }
      // No store: the chord is consumed and recorded, nothing else.
      if (recorded_.size() >= kMaxRecorded) {
        recorded_.erase(recorded_.begin());
      }
      recorded_.push_back({key.command, key.space_index, window_id});
      return;
    default:
      break;
  }
  // The callback may sit inside a page's key handler: nothing is closed or
  // created here (header rule 23). Whether the window is in placeholder mode
  // is what it is at the key press, as on Mac.
  host_->PostTask(
      &LinuxShellController::RunKeyTask,
      new PostedKey{this, key, shell, window_id,
                    window->placeholder.count(window_id) != 0, from_peek},
      0);
}

void LinuxShellController::RunKeyTask(void* context) {
  std::unique_ptr<PostedKey> posted(static_cast<PostedKey*>(context));
  if (posted->key.command == Command::kQuit) {
    // The chord, not the menu row (RunMenuCommand runs RunKey): Mac asks
    // only for the Quit shortcut (phi_app_controller_mac.mm:1408-1415).
    posted->controller->QuitShortcut(posted->shell);
    return;
  }
  if (posted->peek) {
    posted->controller->RunPeekKey(posted->key, posted->window);
    return;
  }
  posted->controller->RunKey(posted->key, posted->shell, posted->window,
                             posted->placeholder);
}

void LinuxShellController::QuitShortcut(phi_framework::ShellId shell) {
  if (quit_confirmed_) {
    // A chord posted before the dialog's Quit was pressed: that quit is
    // posted already and comes next.
    return;
  }
  if (quit_confirm_dialog_ != 0) {
    // The chord again while the confirmation is up confirms it, from any of
    // our windows: Mac's alert is modal for the application and its key
    // monitor hears the chord anywhere (PhiAlert.swift:1229-1236).
    overlay_manager_.CloseDialog(quit_confirm_shell_, quit_confirm_dialog_);
    QuitNow();
    return;
  }
  // No Phi window, no question (Mac :1387-1398: no visible Browser window).
  // An agent's Browsers are hidden instances of a Phi window, never a window
  // of their own; an incognito Phi window counts.
  if (!AnyPhiWindowOpen()) {
    QuitNow();
    return;
  }
  phi_framework::ShellId target = shell;
  if (!FindWindow(target)) {
    // The settings, the About or a sign-in window: Mac's alert then stands
    // alone (PhiChromiumCoordinator.swift:3785-3794); the overlay has no
    // window of its own, so it goes on the Phi window used last, raised.
    target = FocusedShell();
    if (target == 0) {
      target = windows_.begin()->first;
    }
    host_->ShowShell(target, /*activate=*/true);
  }
  const Window* window = FindWindow(target);
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = std::string(i18n::T("app.renameSpaceDialog.cancelButton"));
  DialogButton quit;
  quit.id = "quit";
  quit.label = std::string(i18n::T("common.quitConfirmation.quitButton"));
  quit.is_default = true;  // Mac: Quit is the primary button.
  DialogSpec dialog;
  dialog.title = std::string(i18n::T("common.quitConfirmation.title"));
  dialog.body = std::string(i18n::T("common.quitConfirmation.message"));
  dialog.buttons = {cancel, quit};
  if (const SpaceInfo* space =
          window ? space_model_.Find(window->current_space) : nullptr) {
    dialog.theme = space->theme;
  }
  const uint32_t id = overlay_manager_.OpenDialog(
      target, std::move(dialog), [this](const OverlayResult& result) {
        quit_confirm_shell_ = 0;
        quit_confirm_dialog_ = 0;
        if (result.kind == OverlayResult::Kind::kButton &&
            result.id == "quit") {
          quit_confirmed_ = true;
          // From a later task, as the chord's quit (header rule 23).
          host_->PostTask(&LinuxShellController::RunConfirmedQuitTask, this, 0);
        }
      });
  if (id == 0) {
    // Another dialog of that Phi window is up (its own chord is taken by it,
    // HandleKey): nothing is asked and nothing quits.
    std::fprintf(stderr,
                 "[PhiClient] quit: the confirmation was refused; not "
                 "quitting\n");
    return;
  }
  quit_confirm_shell_ = target;
  quit_confirm_dialog_ = id;
}

void LinuxShellController::RunConfirmedQuitTask(void* context) {
  auto* controller = static_cast<LinuxShellController*>(context);
  controller->quit_confirmed_ = false;
  controller->QuitNow();
}

void LinuxShellController::HandleAuxiliaryWindowKey(
    phi_framework::ShellId shell,
    int32_t vk,
    uint32_t modifiers,
    bool* handled) {
  KeyCommand key;
  if (!handled || !shortcuts_.MapChord(vk, modifiers, &key)) {
    return;  // Not a shortcut: the page's (Escape included: the page closes).
  }
  // Every shortcut is taken; most do nothing in this window. What runs, runs
  // from a later task (header rule 23). The quit chord after the quit
  // confirmation's Quit adds nothing: that quit is posted already.
  *handled = true;
  if (key.command == Command::kQuit && quit_confirmed_) {
    return;
  }
  host_->PostTask(&LinuxShellController::RunKeyTask,
                  new PostedKey{this, key, shell, 0, false}, 0);
}

void LinuxShellController::OpenTabInLastWindow(const std::string& url) {
  // Not into an incognito window.
  const phi_framework::ShellId shell = FocusedNormalShell();
  if (shell == 0 && AnyPhiWindowOpen()) {
    // Only incognito windows are open: a new normal window takes it
    // on the Space a new window starts on.
    if (SpacesEnabled()) {
      OpenNormalWindowWith(StartupSpace(), url);
    }
    return;
  }
  Window* window = FindWindow(shell);
  if (!window || window->presented == 0 || !commands_) {
    return;
  }
  const int64_t instance = window->presented;
  commands_->NewTab(instance, url.c_str());
  host_->ShowShell(shell, /*activate=*/true);
}

void LinuxShellController::OpenProfilePage(const std::string& profile_id,
                                           const std::string& url) {
  const phi_framework::ShellId shell = FocusedNormalShell();
  if (shell == 0 && AnyPhiWindowOpen() && SpacesEnabled()) {
    // Only incognito windows are open: a new normal window on a Space of
    // the profile takes it.
    OpenNormalWindowWith(SpaceForProfile(profile_id, 0), url);
    return;
  }
  Window* window = FindWindow(shell);
  if (!window || !SpacesEnabled()) {
    return;
  }
  const std::string space = SpaceForProfilePage(*window, profile_id);
  if (space.empty()) {
    return;
  }
  if (OpenInSpace(shell, space, {url}) != PageWay::kNowhere) {
    host_->ShowShell(shell, /*activate=*/true);
  }
}

LinuxShellController::PageWay LinuxShellController::OpenInSpace(
    phi_framework::ShellId shell,
    const std::string& space,
    WaitingPage page) {
  SelectSpace(shell, space);
  Window* window = FindWindow(shell);
  if (!window || SpacesOf(*window).current.id != space) {
    // Its Browser could not be asked for: the window stayed.
    return PageWay::kNowhere;
  }
  // An agent Space's instance is its task's Browser, in no table (Mac
  // activate's .local route, SpaceManager.swift:10059-10064).
  const SpaceModel::AgentSpace* agent = space_model_.FindAgentSpace(space);
  if (const int64_t instance =
          agent ? agent->window : space_model_.InstanceOf(shell, space)) {
    OpenPage(instance, page);
    return PageWay::kOpened;
  }
  // It waits on the request, and is gone with it.
  const auto request =
      std::find_if(pending_.begin(), pending_.end(), [&](const auto& entry) {
        return entry.second.shell == shell && entry.second.space == space;
      });
  if (request != pending_.end()) {
    request->second.pages.push_back(std::move(page));
    return PageWay::kWaitsForBrowser;
  }
  // Or on the rebuild of the Space's parked window the switch started: it
  // opens in the rebuilt Browser, or falls back if that is not rebuilt
  // (Mac waits for the target's window, SpaceManager.swift:
  // 8147-8183).
  const auto rebuild = std::find_if(
      materializing_.begin(), materializing_.end(), [&](const auto& entry) {
        return entry.second.shell == shell && entry.second.space == space;
      });
  if (rebuild != materializing_.end()) {
    rebuild->second.pages.push_back(std::move(page));
    return PageWay::kWaitsForRebuild;
  }
  return PageWay::kNowhere;  // No Browser is coming (a refused request).
}

void LinuxShellController::OpenPage(int64_t instance, const WaitingPage& page) {
  if (page.bypass_routing) {
    if (tab_backend_) {
      tab_backend_->OpenTabBypassingRouting(instance, page.url);
    }
  } else if (page.new_window_pages) {
    OpenNewWindowPages(instance, page);
  } else if (commands_) {
    commands_->NewTab(instance, page.url.c_str());
  }
}

void LinuxShellController::RouteUrlToSpace(const std::string& space_id,
                                           const std::string& url,
                                           int64_t source_window) {
  // From a task: the callback is the framework's (itself posted from the
  // navigation throttle, phi_space_routing_navigation_throttle.cc:905-912),
  // and a switch creates Browsers and opens tabs (the controller's rule for
  // what comes from the framework, OpenProfilePage's pages too). The
  // source tab's tidy-up, posted after the callback (:926-933), lands first.
  host_->PostTask(&LinuxShellController::RunRouteTask,
                  new PostedRoute{this, space_id, url, source_window}, 0);
}

void LinuxShellController::AskSpaceForUrl(const std::string& url,
                                          const std::string& rule_target,
                                          int64_t source_window,
                                          bool source_is_new_tab) {
  // From a task, as RouteUrlToSpace (Mac hops to the main actor too,
  // PhiChromiumCoordinator.swift:2093-2110). The framework's tidy-up of the
  // source tab was posted before the callback (throttle :882-887).
  host_->PostTask(
      &LinuxShellController::RunAskTask,
      new PostedAsk{this, {url, rule_target, source_window, source_is_new_tab}},
      0);
}

void LinuxShellController::RunAskTask(void* context) {
  std::unique_ptr<PostedAsk> posted(static_cast<PostedAsk*>(context));
  posted->controller->AskNow(posted->ask);
}

void LinuxShellController::AskNow(const SpaceAsk& ask) {
  const auto owner = instance_shell_.find(ask.source);
  if (owner != instance_shell_.end()) {
    // The Browser asks already: this one waits (Mac :2114-2121).
    const auto asks = space_asks_.find(owner->second);
    if (asks != space_asks_.end() && asks->second.shown.has_value() &&
        asks->second.shown.value_or(SpaceAsk()).source == ask.source) {
      asks->second.waiting.push_back(ask);
      return;
    }
  }
  // No Space to choose: kept where it was (Mac :2144-2153).
  if (space_model_.spaces().empty()) {
    KeepUrlHere(ask);
    return;
  }
  // The Browser is gone: the rule's target takes it, rather than dropping
  // the URL (Mac :2144-2153; RouteUrlNow finds the window used last).
  const Window* window =
      owner == instance_shell_.end() ? nullptr : FindWindow(owner->second);
  if (!window) {
    RouteUrlNow(ask.rule_target, ask.url, ask.source, ask.new_tab);
    return;
  }
  // Its window shows another Space: nobody can answer for it, so it stays
  // in its Space (Mac :2154-2163).
  if (window->presented != ask.source) {
    KeepUrlHere(ask);
    return;
  }
  const phi_framework::ShellId shell = owner->second;
  const uint32_t id = overlay_manager_.OpenSpaceChooser(
      shell, ChooserFor(ask.source),
      [this, shell](const OverlayResult& result) {
        // From a task: the answer may switch the window's Space and open
        // tabs, which the overlay's callback must not.
        host_->PostTask(&LinuxShellController::RunAnswerTask,
                        new PostedAnswer{this, shell, result}, 0);
      });
  if (id == 0) {
    // Refused (a dialog of the window is open): kept, as a decline.
    KeepUrlHere(ask);
    return;
  }
  space_asks_[shell].shown = ask;
}

SpaceChooserSpec LinuxShellController::ChooserFor(int64_t source) const {
  // The current Space first, then the other user Spaces in their order;
  // one generic Incognito row, first when the source is an Incognito Space
  // and then the current one, else after the user Spaces (Mac :2165-2186,
  // :2210-2215). No Kiosk row. Each row in its Space's theme
  // (:2196-2224); the box in the current Space's (:2226-2230).
  const std::string current = space_model_.SpaceOfWindow(source);
  const bool incognito = IsIncognitoSpaceId(current);
  SpaceChooserSpec chooser;
  for (const bool first : {true, false}) {
    for (const SpaceInfo& space : space_model_.spaces()) {
      if ((space.id == current) == first) {
        chooser.items.push_back(
            {space.id, space.name, space.icon, space.theme, first});
      }
    }
  }
  // The generic Incognito target (Mac incognitoRuleTargetSpace, SpaceManager.
  // swift:400-410: its name, the Incognito Space icon :164, no theme of its
  // own, :7465-7470).
  const SpaceChooserItem row{
      kIncognitoRuleTarget,
      std::string(i18n::T("spaces.builtIn.incognito.routingTargetName")),
      "emoji:1F977", "", incognito};
  if (incognito) {
    chooser.items.insert(chooser.items.begin(), row);
  } else {
    chooser.items.push_back(row);
  }
  if (const SpaceInfo* space = space_model_.FindStored(current)) {
    chooser.theme = space->theme;
  }
  return chooser;
}

void LinuxShellController::RunAnswerTask(void* context) {
  std::unique_ptr<PostedAnswer> posted(static_cast<PostedAnswer*>(context));
  posted->controller->AnswerAsk(posted->shell, posted->result);
}

void LinuxShellController::AnswerAsk(phi_framework::ShellId shell,
                                     const OverlayResult& result) {
  const auto asks = space_asks_.find(shell);
  if (asks == space_asks_.end() || !asks->second.shown.has_value()) {
    return;
  }
  const SpaceAsk ask = asks->second.shown.value_or(SpaceAsk());
  asks->second.shown.reset();
  const bool dismissed = result.kind == OverlayResult::Kind::kDismissed;
  if (dismissed && result.reason == DismissReason::kWindowClosing) {
    // The window closed under it: nothing opens, and what waited is
    // dropped (Mac :2264-2278, :2297-2304).
    space_asks_.erase(asks);
    return;
  }
  // A row chosen goes there (Mac :2231-2238); Escape, the dimmed ground or
  // the Space leaving the window keep it here (:66-69, :90, :2367-2383).
  if (result.kind == OverlayResult::Kind::kChosen) {
    RouteUrlNow(result.id, ask.url, ask.source, ask.new_tab);
  } else {
    KeepUrlHere(ask);
  }
  if (dismissed && result.reason == DismissReason::kSpaceSwitch) {
    // Nobody can answer the ones waiting either: each stays in its Space,
    // in order (Mac :2373-2382).
    const auto left = space_asks_.find(shell);
    if (left == space_asks_.end()) {
      return;
    }
    const std::deque<SpaceAsk> waiting = std::move(left->second.waiting);
    space_asks_.erase(left);
    for (const SpaceAsk& kept : waiting) {
      KeepUrlHere(kept);
    }
    return;
  }
  ShowNextAsk(shell);
}

void LinuxShellController::ShowNextAsk(phi_framework::ShellId shell) {
  // One that cannot show a chooser (its Browser left the screen) is
  // settled at once and the next one tried (Mac :2282-2295).
  for (;;) {
    const auto asks = space_asks_.find(shell);
    if (asks == space_asks_.end() || asks->second.shown) {
      return;
    }
    if (asks->second.waiting.empty()) {
      space_asks_.erase(asks);
      return;
    }
    const SpaceAsk next = asks->second.waiting.front();
    asks->second.waiting.pop_front();
    AskNow(next);
  }
}

void LinuxShellController::KeepUrlHere(const SpaceAsk& ask) {
  if (instance_shell_.count(ask.source) == 0) {
    return;  // Mac opens into a window that is gone: nothing.
  }
  // A new tab it came from takes it in place (Mac :8084-8087; the focused
  // tab too, :8058-8059).
  if ((ask.new_tab || StrandedNewTab(ask.source) != 0) && tab_backend_) {
    tab_backend_->NavigateActiveTabBypassingRouting(ask.source, ask.url);
  } else {
    OpenPage(ask.source, {ask.url, /*bypass_routing=*/true});
  }
}

void LinuxShellController::RefreshNewTab(int64_t window) {
  // From a task, as RouteUrlToSpace (Mac hops to the main actor too,
  // PhiChromiumCoordinator.swift:2355-2359).
  host_->PostTask(&LinuxShellController::RunRefreshTask,
                  new PostedRefresh{this, window}, 0);
}

void LinuxShellController::RunRefreshTask(void* context) {
  std::unique_ptr<PostedRefresh> posted(static_cast<PostedRefresh*>(context));
  LinuxShellController* controller = posted->controller;
  // Only a stranded new tab (Mac refreshActiveNewTab's gate, SpaceManager.
  // swift:8283-8288): the callback can come for another source.
  if (const int32_t tab = controller->StrandedNewTab(posted->window)) {
    controller->ResetNewTab(posted->window, tab);
  }
}

void LinuxShellController::RunRouteTask(void* context) {
  std::unique_ptr<PostedRoute> posted(static_cast<PostedRoute*>(context));
  posted->controller->RouteUrlNow(posted->space_id, posted->url,
                                  posted->source_window);
}

void LinuxShellController::RouteUrlNow(const std::string& space_id,
                                       const std::string& url,
                                       int64_t source_window,
                                       bool source_is_new_tab) {
  // The source Browser's Phi window; when that Browser went meanwhile, the
  // normal Phi window used last (Mac: the source window's slot, else the
  // key slot, SpaceManager.swift:8119-8120).
  const auto owner = instance_shell_.find(source_window);
  const bool source_there = owner != instance_shell_.end();
  const WaitingPage page{url, /*bypass_routing=*/true,
                         source_there ? source_window : 0};
  const phi_framework::ShellId shell =
      source_there ? owner->second : FocusedNormalShell();
  if (!FindWindow(shell)) {
    std::fprintf(stderr,
                 "[PhiClient] url rule: a page routed to Space %s is "
                 "dropped: no normal Phi window is open\n",
                 space_id.c_str());
    return;
  }
  const std::string current =
      source_there ? space_model_.SpaceOfWindow(source_window) : std::string();
  // An Incognito target resolves to a live Incognito Space, made below when
  // there is none (Mac :8066-8071).
  std::string target = IsIncognitoSpaceId(space_id)
                           ? ResolveIncognitoTarget(space_id, current)
                           : space_id;
  // Whether the hit came from a stranded new tab: the framework's
  // source_is_new_tab does not reach the client (phi_bridge_wrapper_stub.cc:
  // 525-533), so the tab is looked at, as Mac's fallback does (:8059-8060).
  // The framework's tidy-up of the source ran before this task.
  const int32_t stranded = source_there ? StrandedNewTab(source_window) : 0;
  // The Space the source Browser is in: no switch, the URL opens there; a
  // stranded new tab takes it in place (Mac :8101-8110).
  if (source_there && target == current) {
    std::fprintf(stderr,
                 "[PhiClient] url rule: a routed page opens in place, Space "
                 "%s is the source's\n",
                 target.c_str());
    if ((stranded || source_is_new_tab) && tab_backend_) {
      tab_backend_->NavigateActiveTabBypassingRouting(source_window, url);
    } else {
      OpenPage(source_window, page);
    }
    return;
  }
  // Another Space: a stranded new tab is reset first, while it is still
  // shown (Mac :8111-8117).
  if (stranded) {
    ResetNewTab(source_window, stranded);
  }
  // No Incognito Space: one is made in the window, which goes to it (Mac
  // createIncognitoSpace, :8783, then the slot's activate).
  if (target.empty()) {
    target = NewIncognitoSpace(shell);
  }
  // An agent Space another Phi window hosts is shown there instead (Mac
  // .surfaceInHost, SpaceManager.swift:10074-10090); this window does not
  // get it, so the URL falls back to the source Browser below.
  if (const SpaceModel::AgentSpace* agent = space_model_.FindAgentSpace(target);
      agent && agent->host != shell) {
    SelectSpace(agent->host, target);
  }
  // The Phi window itself goes to the Space, even when another window shows
  // it (Mac :8119-8137), then the URL opens in that Space's Browser
  // (:8138-8144), or once that Browser is there (:8145-8160; here on the
  // request, as OpenProfilePage's pages).
  const PageWay way =
      target.empty() ? PageWay::kNowhere : OpenInSpace(shell, target, page);
  // One line per routed page: which way it went, never the URL.
  const char* went = source_there
                         ? "opens in its source Browser: no Browser of the "
                           "Space is coming"
                         : "is dropped: no Browser of the Space is coming and "
                           "its source Browser is gone";
  switch (way) {
    case PageWay::kNowhere:
      break;
    case PageWay::kOpened:
      went = "opens in the Space's Browser";
      break;
    case PageWay::kWaitsForBrowser:
      went = "waits for the Browser asked for";
      break;
    case PageWay::kWaitsForRebuild:
      went = "waits for the Space's parked window to be rebuilt";
      break;
  }
  std::fprintf(stderr, "[PhiClient] url rule: a page routed to Space %s %s\n",
               target.c_str(), went);
  if (way != PageWay::kNowhere) {
    return;
  }
  // The Space is gone, or no Browser of it is coming: the source Browser
  // takes the URL, its window raised, "never silently dropped" (Mac's last
  // retry, :8176-8181).
  if (source_there) {
    OpenPage(source_window, page);
    host_->ShowShell(shell, /*activate=*/true);
  }
}

std::string LinuxShellController::ResolveIncognitoTarget(
    const std::string& space_id,
    const std::string& current) const {
  if (space_model_.Find(space_id)) {
    return space_id;
  }
  if (IsIncognitoSpaceId(current) && space_model_.Find(current)) {
    return current;
  }
  for (const SpaceInfo& space : space_model_.listed()) {
    if (IsIncognitoSpaceId(space.id)) {
      return space.id;
    }
  }
  return std::string();
}

namespace {

// Whether `url` is `prefix` or goes on with a path, query or fragment.
bool IsUrlOrUnder(const std::string& url, const std::string& prefix) {
  return url.rfind(prefix, 0) == 0 &&
         (url.size() == prefix.size() ||
          std::string("/?#").find(url[prefix.size()]) != std::string::npos);
}

// A New Tab page under either scheme, Chromium's chrome://new-tab-page too
// (Mac's String.isNTP, Tab.swift:1195-1197).
bool IsNewTabPageUrl(const std::string& url) {
  return IsUrlOrUnder(url, "chrome://newtab") ||
         IsUrlOrUnder(url, "chrome://new-tab-page") ||
         IsUrlOrUnder(url, "phi://newtab") ||
         IsUrlOrUnder(url, "phi://new-tab-page");
}

// A New Tab page, a blank page or none (the framework's IsStrandedSourceURL,
// phi_space_route_handoff.cc:45-58).
bool IsStrandedUrl(const std::string& url) {
  return url.empty() || IsUrlOrUnder(url, "about:blank") ||
         IsNewTabPageUrl(url);
}

}  // namespace

void LinuxShellController::OpenNewWindowPages(int64_t instance,
                                              const WaitingPage& page) {
  TabsSnapshot now;
  int32_t first = 0;
  if (tab_backend_ && tab_backend_->Snapshot(instance, &now) &&
      now.items.size() == 1) {
    const TabItem& own = now.items.front();
    const std::string& shown =
        own.visible_url.empty() ? own.url : own.visible_url;
    if (IsNewTabPageUrl(shown)) {
      // Exempt from the Space's URL rules, as Mac's open is: its Navigate()
      // has a user gesture before the tab is in a strip, which the routing
      // throttle lets through (phi_space_routing_navigation_throttle.cc:
      // 103-110, :690-699); a plain load in place here would be routed.
      tab_backend_->NavigateActiveTabBypassingRouting(instance, page.url);
      first = own.id;
    }
  }
  std::fprintf(
      stderr, "[PhiClient] History page: the new window's first page %s\n",
      first != 0 ? "loads in its own New Tab page" : "opens as a new tab");
  if (first == 0 && page.more_pages.empty()) {
    if (commands_) {
      commands_->NewTab(instance, page.url.c_str());
    }
    return;
  }
  if (!tab_backend_) {
    return;
  }
  if (first == 0) {
    // NewTab's open (phi_framework_impl.cc OpenTabIn) that answers the id.
    first = tab_backend_->OpenTab(instance, page.url);
  }
  for (const std::string& url : page.more_pages) {
    tab_backend_->OpenTab(instance, url);
  }
  if (first != 0 && !page.more_pages.empty()) {
    tab_backend_->ActivateTab(instance, first);
  }
}

int32_t LinuxShellController::StrandedNewTab(int64_t window) const {
  TabsSnapshot snapshot;
  if (!tab_backend_ || !tab_backend_->Snapshot(window, &snapshot)) {
    return 0;
  }
  for (const TabItem& tab : snapshot.items) {
    if (tab.active) {
      // The address the tab shows, as Mac's tab address is the visible URL
      // (Tab.swift:558-562, tabs_proxy.cc:872): a tab just opened for a
      // link shows it before anything commits, and is no stranded new tab.
      // A cancelled navigation's entry is gone by now (the framework posts
      // its discard before the hand-over,
      // phi_space_routing_navigation_throttle.cc:336-355).
      const std::string& shown =
          tab.visible_url.empty() ? tab.url : tab.visible_url;
      return IsStrandedUrl(shown) ? tab.id : 0;
    }
  }
  return 0;
}

void LinuxShellController::ResetNewTab(int64_t window, int32_t tab) {
  // chrome:// is not routed (phi_url_router.cc:199), so no exemption.
  if (tab_backend_) {
    tab_backend_->NavigateTabInPlace(window, tab, "chrome://newtab");
  }
}

void LinuxShellController::PushRoutingTable() {
  if (!instances_host_ || !spaces_) {
    return;
  }
  UrlRuleStore* store = spaces_->UrlRules();
  std::vector<UrlRule> rules;
  if (store && store->Usable()) {
    rules = store->Rules();
  }
  std::set<std::string> live;
  for (const SpaceInfo& space : spaces_->LoadSpaces()) {
    live.insert(space.id);
  }
  pushed_alias_ = IncognitoAliasWindow();
  instances_host_->SetSpaceRoutingTable(
      SpaceRoutingTableJson(rules, live, pushed_alias_).c_str());
}

bool LinuxShellController::IsStoredSpace(const std::string& space_id) {
  if (!spaces_) {
    return false;
  }
  const std::vector<SpaceInfo> stored = spaces_->LoadSpaces();
  return std::any_of(
      stored.begin(), stored.end(),
      [&space_id](const SpaceInfo& space) { return space.id == space_id; });
}

std::vector<UrlRule> LinuxShellController::UrlRulesForSettings() const {
  UrlRuleStore* store = spaces_ ? spaces_->UrlRules() : nullptr;
  return store && store->Usable() ? store->Rules() : std::vector<UrlRule>();
}

bool LinuxShellController::ApplyUrlRuleEditsForSettings(
    const std::vector<UrlRuleEdit>& upserts,
    const std::vector<std::string>& deleted) {
  UrlRuleStore* store = spaces_ ? spaces_->UrlRules() : nullptr;
  if (!store || !store->ApplyEdits(upserts, deleted)) {
    return false;
  }
  PushRoutingTable();
  return true;
}

std::map<std::string, int64_t> LinuxShellController::ShownSpaceWindows() const {
  // The window used last first (Mac's key slot), then the others.
  std::vector<phi_framework::ShellId> order = focus_order_;
  for (const auto& [shell, window] : windows_) {
    if (std::find(order.begin(), order.end(), shell) == order.end()) {
      order.push_back(shell);
    }
  }
  std::map<std::string, int64_t> shown;
  for (const phi_framework::ShellId shell : order) {
    const auto it = windows_.find(shell);
    if (it == windows_.end() || it->second->closing) {
      continue;
    }
    const int64_t presented = it->second->presented;
    if (presented == 0) {
      continue;
    }
    std::string space = space_model_.SpaceOfWindow(presented);
    // An agent Space's Browser is in no instance of the model.
    for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
      if (agent.window == presented) {
        space = agent.info.id;
      }
    }
    if (!space.empty()) {
      shown.emplace(space, presented);  // The first window wins.
    }
  }
  return shown;
}

int64_t LinuxShellController::IncognitoAliasWindow() const {
  // The first Incognito Space in strip order only: shown nowhere, no alias
  // (Mac :8318-8323).
  const std::vector<SpaceInfo>& listed = space_model_.listed();
  const auto first = std::find_if(
      listed.begin(), listed.end(),
      [](const SpaceInfo& space) { return IsIncognitoSpaceId(space.id); });
  if (first == listed.end()) {
    return 0;
  }
  const std::map<std::string, int64_t> shown = ShownSpaceWindows();
  const auto window = shown.find(first->id);
  return window == shown.end() ? 0 : window->second;
}

void LinuxShellController::FollowShownSpaces() {
  if (IncognitoAliasWindow() != pushed_alias_) {
    PushRoutingTable();
  }
  PushSpaceMenu();
}

void LinuxShellController::PushSpaceMenu() {
  std::vector<SpaceMenuRow> rows;
  if (SpacesEnabled()) {
    const std::map<std::string, int64_t> shown = ShownSpaceWindows();
    const auto add = [&](const SpaceInfo& space) {
      const auto window = shown.find(space.id);
      rows.push_back(
          {space.id, space.name, window == shown.end() ? 0 : window->second});
    };
    for (const SpaceInfo& space : space_model_.listed()) {
      add(space);
    }
    for (const SpaceModel::AgentSpace& agent : space_model_.agent_spaces()) {
      add(agent.info);
    }
  }
  const std::string json = SpaceMenuJson(rows);
  if (json != pushed_menu_) {
    PublishSpaceMenu(json);
  }
}

void LinuxShellController::PublishSpaceMenu(const std::string& json) {
  if (instances_host_) {
    pushed_menu_ = json;
    instances_host_->SetSpaceMenu(json.c_str());
  }
}

std::string LinuxShellController::SpaceForProfilePage(
    const Window& window,
    const std::string& profile_id) const {
  std::vector<std::string> shown = {SpacesOf(window).current.id};
  shown.insert(shown.end(), window.left_spaces.begin(),
               window.left_spaces.end());
  for (const std::string& id : shown) {
    const SpaceInfo* space = space_model_.Find(id);
    if (space && space->profile_id == profile_id) {
      return id;
    }
  }
  for (const SpaceInfo& space : space_model_.spaces()) {
    if (space.profile_id == profile_id) {
      return space.id;
    }
  }
  return std::string();
}

void LinuxShellController::RunPageTask(void* context) {
  std::unique_ptr<PostedPage> posted(static_cast<PostedPage*>(context));
  LinuxShellController* controller = posted->controller;
  // Not when the window or the Browser has gone meanwhile.
  const auto owner = controller->instance_shell_.find(posted->instance);
  if (owner != controller->instance_shell_.end() &&
      owner->second == posted->shell) {
    controller->OpenPage(posted->instance, posted->page);
  }
}

std::string LinuxShellController::ProfileForSettings() const {
  // An incognito window's profile is never the settings'.
  auto it = windows_.find(FocusedNormalShell());
  if (it != windows_.end()) {
    // The profile of the Space its sidebar shows.
    // An Incognito Space's profile is none the settings can show.
    const SpaceRef current = SpacesOf(*it->second).current;
    if (!current.profile_id.empty() && !IsIncognitoSpaceId(current.id)) {
      return current.profile_id;
    }
  }
  return "Default";
}

void LinuxShellController::OpenSettings() {
  if (!settings_ || (gate_ && !gate_->CanOpenPhiWindow())) {
    return;
  }
  settings_->Open();
}

void LinuxShellController::OpenAbout() {
  if (about_) {
    about_->Open();
  }
}

void LinuxShellController::CloseAuxiliaryWindows() {
  // The fresh sign-in's window would keep the process alive (rule 38): it
  // goes as if the user closed it, which cancels the sign-in.
  SignInWindowClosedByUser();
  if (settings_) {
    settings_->Close();
  }
  if (about_) {
    about_->Close();
  }
  // A guest's login window goes as if the user closed it: the access
  // side ends the sign-in and closes it. Not behind the gate: a sign-out's
  // onboarding window is the one window left on purpose.
  if (onboarding_ && onboarding_->wanted() && onboarding_->shell() != 0 &&
      gate_ && gate_->CanOpenPhiWindow()) {
    onboarding_->OnCloseRequested(onboarding_->shell());
  }
}

void LinuxShellController::RequestShellClose(phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (window) {
    window->closing = true;
    host_->RequestCloseShell(shell);
  }
}

void LinuxShellController::UserClosesWindow(phi_framework::ShellId shell) {
  AnnounceWindowClose(shell);
  RequestShellClose(shell);
}

std::vector<int64_t> LinuxShellController::SpaceInstancesOf(
    const Window& window) const {
  // Mac windowsBySpaceId: the instances registered in a Space (an agent's is
  // not among a window's instances, nor is a held sign-in Browser in a Space).
  std::vector<int64_t> members;
  for (const int64_t instance : window.instances) {
    if (!space_model_.SpaceOfWindow(instance).empty()) {
      members.push_back(instance);
    }
  }
  return members;
}

void LinuxShellController::AnnounceWindowClose(phi_framework::ShellId shell) {
  const Window* window = FindWindow(shell);
  if (!window || window->closing || !SpacesEnabled() || IsIncognito(*window)) {
    return;  // Mac: a second request while cascading sends nothing.
  }
  const bool last = std::none_of(
      windows_.begin(), windows_.end(), [shell](const auto& entry) {
        return entry.first != shell && !entry.second->closing;
      });
  if (last) {
    return;
  }
  const std::vector<int64_t> members = SpaceInstancesOf(*window);
  if (members.empty()) {
    return;
  }
  const std::string close_id = session_restore::NewWindowCloseId();
  if (close_id.empty()) {
    std::fprintf(stderr,
                 "[PhiClient] window close: no id could be made; Undo Close "
                 "brings the window's Spaces back one by one\n");
    return;
  }
  const int64_t front = window->presented;
  // In the order of their ids; one whose Space resolves to no profile is left
  // out: the framework could not find its record (Mac SpaceManager.swift:
  // 4676-4685).
  std::vector<WindowCloseGhost> ghosts;
  for (const auto& [id, space] : restore_.GhostsOfWindow(shell)) {
    std::string profile = ProfileOfSpace(space);
    if (!profile.empty()) {
      ghosts.push_back({id, space, std::move(profile)});
    }
  }
  std::fprintf(stderr,
               "[PhiClient] window close %s: %zu Space instances, front "
               "%lld, %zu parked\n",
               close_id.c_str(), members.size(), static_cast<long long>(front),
               ghosts.size());
  instances_host_->SetWindowClose(close_id, members, front, ghosts);
  announced_closes_[shell] = std::move(ghosts);
}

void LinuxShellController::RequestQuit() {
  // Mac -tryToTerminateApplication (phi_app_controller_mac.mm:1234-1240): a
  // request arriving while the confirmation is up (the app menu's Quit row,
  // the client's own quit) is answered by it: no second one, no quit
  // underneath it.
  if (quit_confirm_dialog_ != 0 || quit_confirmed_) {
    std::fprintf(stderr,
                 "[PhiClient] quit: asked again while the confirmation is "
                 "up or confirmed; it answers\n");
    return;
  }
  QuitNow();
}

void LinuxShellController::QuitNow() {
  // Mac's Cmd+Q is chrome::CloseAllBrowsersAndQuit (phi_app_controller_mac.mm
  // :1251-1264): every page is asked before the first Browser
  // closes, a refusal takes the whole quit back, and every Browser, popups
  // and the onboarding window's held ones included, closes. The framework
  // does it and then closes the shells (shell interface rule 40); closing the
  // shells one by one here would leave a refused quit half done.
  // The process may end before a shell's close reaches us: the widths are
  // written now (a refused quit leaves them written, which is true anyway).
  for (auto& entry : windows_) {
    FlushSidebarWidth(*entry.second);
  }
  // Until the user's next key, press or menu row (HandleKey, HandleAction,
  // RunMenuCommand; a quit a page took back): the Browsers that close
  // meanwhile are the quit's (OnBrowserWindowClosing).
  quitting_ = true;
  // The session restore record freezes (Mac markTerminating, from
  // AppController.swift:1298-1311 before CloseAllBrowsers).
  FreezeRestoreRecord("a quit");
  host_->RequestQuit();
}

int64_t LinuxShellController::TargetWindow(const Window& window,
                                           int64_t window_id) const {
  if (window_id != 0) {
    return window_id;
  }
  return window.instances.empty() ? 0 : *window.instances.begin();
}

void LinuxShellController::RunKey(const KeyCommand& key,
                                  phi_framework::ShellId shell,
                                  int64_t window_id,
                                  bool placeholder) {
  if (key.command == Command::kQuit) {
    RequestQuit();
    return;
  }
  if (window_id != 0 && reader_view_->IsPanel(window_id)) {
    RunPanelKey(key, window_id);
    return;
  }
  if (key.command == Command::kOpenSettings) {
    OpenSettings();
    return;
  }
  if (key.command == Command::kOpenUrlRules) {
    // The settings window with the URL rules editor open,
    // behind the same gate as Settings.
    if (settings_ && (!gate_ || gate_->CanOpenPhiWindow())) {
      settings_->OpenUrlRules();
    }
    return;
  }
  if (key.command == Command::kOpenAbout) {
    OpenAbout();
    return;
  }
  if (about_ && about_->Owns(shell)) {
    // The same keys as in the settings window (Mac Cmd+W closes the key
    // window, whatever kind it is).
    if (key.command == Command::kCloseTab ||
        key.command == Command::kCloseWindow) {
      about_->Close();
    }
    return;
  }
  if (settings_ && settings_->Owns(shell)) {
    // The settings window's own keys (HandleAuxiliaryWindowKey): Mac Cmd+W
    // closes the key window, whatever kind it is; nothing else of the
    // browser's shortcuts acts there. The user's close: refused while the
    // setup of sync shows.
    if (key.command == Command::kCloseTab ||
        key.command == Command::kCloseWindow) {
      settings_->UserClose();
    }
    return;
  }
  // The layout commands need no page and no Browser (Mac's View rows
  // are not in the placeholder-disabled list, AppController+Menu.swift:3588-
  // 3605): they work in a placeholder Phi window too. The toggle acts on the
  // mode the windows show, which is the stored one (every change reaches
  // base_state_ through SettingsChanged); Mac CommandDispatcher.swift:154-159:
  // Balanced -> Performance, any other mode -> Balanced.
  const bool layout_command = key.command == Command::kToggleBalancedLayout ||
                              key.command == Command::kSetLayoutBalanced ||
                              key.command == Command::kSetLayoutPerformance;
  if (layout_command && gate_ && !gate_->CanOpenPhiWindow()) {
    // Mac greys the View rows while the browser cannot be used
    // (AppController+Menu.swift:3711, canUseBrowser).
    return;
  }
  if (key.command == Command::kToggleBalancedLayout) {
    ApplyLayoutChoice(layout_mode() == LayoutMode::kBalanced
                          ? LayoutMode::kPerformance
                          : LayoutMode::kBalanced);
    return;
  }
  if (key.command == Command::kSetLayoutBalanced ||
      key.command == Command::kSetLayoutPerformance) {
    ApplyLayoutChoice(key.command == Command::kSetLayoutBalanced
                          ? LayoutMode::kBalanced
                          : LayoutMode::kPerformance);
    return;
  }
  if (key.command == Command::kToggleSidebar) {
    // The window's, not an instance's: an empty window and one
    // showing a Peek or a Reader panel toggle too.
    ToggleSidebar(shell);
    return;
  }
  if (key.command == Command::kCloseWindow) {
    // The close button's request (Mac: shellRequestedClose).
    UserClosesWindow(shell);
    return;
  }
  // The window may be gone by now (its id is dead after
  // OnBrowserWindowClosing).
  Window* window = FindWindow(shell);
  if (!window || (window_id != 0 && !HoldsInstance(*window, window_id))) {
    return;
  }
  if (key.command == Command::kToggleReaderView) {
    // No Reader View in a Peek: taken, nothing runs while
    // one is shown.
    if (peek_->Shown(shell) == 0) {
      ToggleReaderView(*window);
    }
    return;
  }
  if (key.command == Command::kToggleFullscreen) {
    RequestShellFullscreen(shell, window->fullscreen.OnUserToggle() ==
                                      WindowFullscreen::Action::kEnter);
    return;
  }
  if (key.command == Command::kSelectSpace) {
    SelectSpace(shell,
                IdAtPosition(space_model_.ListedIn(shell), key.space_index));
    return;
  }
  if (key.command == Command::kNewIncognitoSpace) {
    NewIncognitoSpace(shell);
    return;
  }
  if (key.command == Command::kNextSpace) {
    SelectSpace(shell, NextId(space_model_.ListedIn(shell),
                              SpacesOf(*window).current.id));
    return;
  }
  if (key.command == Command::kPreviousSpace) {
    SelectSpace(shell, PreviousId(space_model_.ListedIn(shell),
                                  SpacesOf(*window).current.id));
    return;
  }
  const int64_t target = TargetWindow(*window, window_id);
  if (key.command == Command::kCloseTab && (placeholder || target == 0)) {
    // Placeholder mode swaps Cmd+W to close window (Mac
    // phi_app_controller_mac.mm:2727-2760); with no instance there is no
    // tab to close either.
    UserClosesWindow(shell);
    return;
  }
  if (key.command == Command::kFocusAddressBar) {
    address_panel_.FocusAddressBar(shell, window_id);
    return;
  }
  if (key.command == Command::kDownloads) {
    downloads_ui_.AskForDownloads(shell);
    return;
  }
  if (key.command == Command::kTabSearch) {
    tab_search_.Open(shell);
    return;
  }
  if (key.command == Command::kBookmarkTab) {
    if (placeholder) {
      return;
    }
    if (const int64_t peek = PageCommandTarget(*window, target);
        peek != target) {
      BookmarkPeek(shell, peek);
    } else {
      pinned_bookmarks_.BookmarkActiveTab(shell, window_id);
    }
    return;
  }
  if (key.command == Command::kNextTab ||
      key.command == Command::kPreviousTab) {
    SwitchTab(shell, window_id, placeholder, key.command == Command::kNextTab);
    return;
  }
  if (key.command == Command::kCopyUrl) {
    // Mac PHI_COPY_URL copies the page command target's address
    // (CommandDispatcher.swift:306-310, BrowserState.swift:4897-4903): the
    // shown Peek's, else the active tab's. The shell page writes the
    // clipboard, so it is told the text. The chord stays taken when there
    // is nothing to copy (CommandDispatcher.swift:444-459).
    if (!placeholder && target != 0) {
      const std::string text = NavOf(*window).copy_url;
      if (!text.empty()) {
        host_->PostToShellPage(shell, MakeCopyUrlMessage(text).c_str());
      }
    }
    return;
  }
  if (!commands_ || target == 0) {
    return;  // Nothing to act on: the chord was consumed all the same.
  }
  switch (key.command) {
    case Command::kNewTab:
      NewTabRequested(shell, target);
      break;
    case Command::kCloseTab: {
      // Chromium closes the active tab; the last one of an Incognito Space
      // asks first.
      std::vector<int32_t> active;
      for (const TabItem& tab : window->tabs.state().items) {
        if (tab.active) {
          active.push_back(tab.id);
        }
      }
      // A pane of a split a bookmark is bound to: the whole split closes
      // (Mac CommandDispatcher.swift:229-239).
      if (active.size() == 1 && pinned_bookmarks_.CloseSplitSavedInSidebar(
                                    shell, target, active[0])) {
        break;
      }
      if (!AskInsteadOfClosingLastTabs(target, active)) {
        commands_->ExecuteChromiumCommand(target, kIdcCloseTab);
      }
      break;
    }
    case Command::kReopenClosedTab:
      ReopenClosedTabIn(target);
      break;
    case Command::kNewWindow:
      // Chromium makes the Browser; it gets a window of its own
      // (OnBrowserNeedsShell). From an incognito window it is a normal one
      // (browser_commands.cc:1444).
      commands_->ExecuteChromiumCommand(target, kIdcNewWindow);
      break;
    case Command::kNewIncognitoWindow:
      // Chromium makes a Browser of the primary off-the-record profile; it
      // gets an incognito Phi window (OnBrowserNeedsShell, rule 50). Not
      // while the gate is shut (as OpenSettings).
      if (!gate_ || gate_->CanOpenPhiWindow()) {
        commands_->ExecuteChromiumCommand(target, kIdcNewIncognitoWindow);
      }
      break;
    case Command::kToggleDevTools:
    case Command::kDevTools:
      // Needs a page, as the menu row does (Needs::kPage): not in
      // placeholder mode.
      if (!placeholder) {
        commands_->ExecuteChromiumCommand(PageCommandTarget(*window, target),
                                          key.command == Command::kDevTools
                                              ? kIdcDevTools
                                              : kIdcDevToolsToggle);
      }
      break;
    case Command::kReload:
      commands_->Reload(PageCommandTarget(*window, target),
                        /*bypass_cache=*/false);
      break;
    case Command::kSplitWithNewTab:
      SplitWithNewTab(shell, target);
      break;
    case Command::kShowHistory:
      ShowHistory(*window, target);
      break;
    case Command::kShowDownloads:
      ShowDownloads(*window, target);
      break;
    case Command::kViewArchive:
      // Mac AppController+Menu.swift:1477-1481: a new tab every time, never
      // off the record.
      if (!IsIncognito(*window) &&
          PresentsOf(*window) != Presents::kIncognitoSpace && tab_backend_) {
        tab_backend_->OpenTab(target, kArchivedHistoryUrl);
      }
      break;
    case Command::kBack:
      // Not under a user tab's mask (Mac
      // SpaceSessionController+Actions.swift:341-357).
      if (!FocusedTabMasked(*window) &&
          !ClosePeekOrReaderForBackForward(*window, target)) {
        commands_->GoBack(target);
      }
      break;
    case Command::kForward:
      if (!FocusedTabMasked(*window) &&
          !ClosePeekOrReaderForBackForward(*window, target)) {
        commands_->GoForward(target);
      }
      break;
    case Command::kChromiumCommand: {
      // Mac's tab commands do nothing in placeholder mode
      // (AppController+Menu.swift:3580-3612; its client commands are rows of
      // the table); Chromium's own command state answers the others.
      constexpr int kPlaceholderDisabled[] = {
          33007, 33009,         // Reload bypassing / clearing the cache.
          35002, 35003, 35004,  // View source, print, save page.
          37000, 37001, 37002,  // Find, next, previous.
          38001, 38002, 38003,  // Zoom in, normal, out.
          40005, 40007, 40023,  // DevTools console, devices, inspect.
      };
      if (placeholder &&
          std::find(std::begin(kPlaceholderDisabled),
                    std::end(kPlaceholderDisabled),
                    key.chromium_id) != std::end(kPlaceholderDisabled)) {
        break;
      }
      // As the app menu's row of the command runs it: a page command acts
      // on the shown Peek or the focused tab's reader page.
      MenuCommand run;
      run.kind = MenuCommand::Kind::kChromium;
      run.idc = key.chromium_id;
      run.browser = target;
      RunMenuCommand(shell, run);
      break;
    }
    default:
      break;
  }
}

void LinuxShellController::ShowHistory(const Window& window, int64_t browser) {
  // Mac CommandDispatcher.swift:174-185.
  if (IsIncognito(window) || PresentsOf(window) == Presents::kIncognitoSpace) {
    // Off the record there is no History page: a tab is opened, which
    // Chromium takes where it takes a typed chrome://history (:177-179).
    // Never IDC_SHOW_HISTORY there: in an Incognito Space it aborts the
    // browser (chrome::ShowHistory's disclaimer dialog CHECKs for the
    // primary off-the-record profile).
    commands_->NewTab(browser, kHistoryUrl);
    return;
  }
  // The strip's first tab showing the visits; the archived tabs' page does
  // not count (:180).
  TabsSnapshot now;
  if (tab_backend_ && tab_backend_->Snapshot(browser, &now)) {
    for (const TabItem& tab : now.items) {
      if (HistoryRouteOf(tab.visible_url) == HistoryRoute::kVisits) {
        tab_backend_->ActivateTab(browser, tab.id);
        return;
      }
    }
  }
  OpenUserNewTab(browser, kHistoryUrl);
}

void LinuxShellController::ShowDownloads(const Window& window,
                                         int64_t browser) {
  // Mac CommandDispatcher.swift:186-198.
  if (ShowsOffTheRecord(window)) {
    // Off the record there is no page of ours: Chromium's command, which
    // shows its own downloads page there.
    commands_->ExecuteChromiumCommand(browser, kIdcShowDownloads);
    return;
  }
  TabsSnapshot now;
  if (tab_backend_ && tab_backend_->Snapshot(browser, &now)) {
    for (const TabItem& tab : now.items) {
      if (IsDownloadsRoute(tab.visible_url)) {
        tab_backend_->ActivateTab(browser, tab.id);
        return;
      }
    }
  }
  if (StrandedNewTab(browser) != 0) {
    // Chromium shows the page in place over a new tab or blank page, and
    // opens a tab of its own over one with no address.
    commands_->ExecuteChromiumCommand(browser, kIdcShowDownloads);
    return;
  }
  OpenUserNewTab(browser, kDownloadsUrl);
}

void LinuxShellController::NewTabRequested(phi_framework::ShellId shell,
                                           int64_t window) {
  if (new_tab_opens_omnibox_) {
    address_panel_.OpenForNewTab(shell);
    return;
  }
  NewTabIn(window);
}

void LinuxShellController::RunEmptiedWindowPanelTask(void* context) {
  std::unique_ptr<PostedEmptied> posted(static_cast<PostedEmptied*>(context));
  LinuxShellController* controller = posted->controller;
  Window* window = controller->FindWindow(posted->shell);
  // Still the window's presented instance, still empty and still Omnibox
  // (Mac checks the same before it opens, :55-62); the panel checks the rest.
  if (!window || window->presented != posted->window ||
      window->placeholder.count(posted->window) == 0 ||
      !controller->new_tab_opens_omnibox_) {
    return;
  }
  controller->address_panel_.OpenForEmptiedWindow(posted->shell);
}

void LinuxShellController::NewTabIn(int64_t window) {
  // The one new-tab path of the key and the page action, also in
  // placeholder mode (Mac CommandDispatcher.swift:188-196).
  OpenUserNewTab(window, "");
}

void LinuxShellController::OpenUserNewTab(int64_t window,
                                          const std::string& url) {
  if (!PlacesNewTabsAtTop(window)) {
    if (commands_) {
      commands_->NewTab(window, url.c_str());
    }
    return;
  }
  // The call may re-enter: PlaceUserNewTab looks the window up again.
  PlaceUserNewTab(window, tab_backend_->OpenTab(window, url));
}

void LinuxShellController::PlaceUserNewTabSince(
    int64_t window,
    const std::vector<TabItem>& before) {
  // Read only when it can matter: at the bottom nothing is placed.
  TabsSnapshot now;
  if (!PlacesNewTabsAtTop(window) || !tab_backend_->Snapshot(window, &now)) {
    return;
  }
  // `before` is the window's model, which may lag the framework; only the
  // active tab can qualify, which is the one the call opened.
  for (const TabItem& item : now.items) {
    if (item.active &&
        std::none_of(before.begin(), before.end(), [&item](const TabItem& old) {
          return old.id == item.id;
        })) {
      PlaceInStrip(window, item.id, now);
      return;
    }
  }
}

bool LinuxShellController::PlacesNewTabsAtTop(int64_t window) {
  // Mac evaluates the policy on the destination window (opensNewTabsAtTop,
  // BrowserState.swift:298-302); Linux has only the sidebar layouts. An
  // agent Space is left as it is.
  Window* shown = WindowOfInstance(window);
  return base_state_.new_tabs_at_top && tab_backend_ && shown &&
         PresentsOf(*shown) != Presents::kAgentSpace;
}

void LinuxShellController::PlaceUserNewTab(int64_t window, int32_t tab) {
  // Asked again: OpenTab may have re-entered. The framework's strip as it is
  // now (the window's model may not have heard of the new tab yet).
  TabsSnapshot now;
  if (tab == 0 || !PlacesNewTabsAtTop(window) ||
      !tab_backend_->Snapshot(window, &now)) {
    return;
  }
  PlaceInStrip(window, tab, now);
}

std::vector<TabItem> LinuxShellController::NormalListOf(
    int64_t window,
    const TabsSnapshot& now) {
  Window* shown = WindowOfInstance(window);
  if (!shown) {
    return {};
  }
  // The strip less the pinned tabs' and bookmarks' tabs: the normal list
  // the page will show.
  return pinned_bookmarks_.ViewTabs(shown->shell, now.items).view.normal;
}

int32_t LinuxShellController::NewTabAnchorIn(int64_t window,
                                             const TabsSnapshot& now) {
  if (!PlacesNewTabsAtTop(window)) {
    return 0;
  }
  const std::vector<TabItem> normal = NormalListOf(window, now);
  return normal.empty() ? 0 : normal.front().id;
}

int32_t LinuxShellController::NewTabAnchor(int64_t window) {
  // Read only when it can matter: at the bottom nothing is placed.
  TabsSnapshot now;
  if (!PlacesNewTabsAtTop(window) || !tab_backend_->Snapshot(window, &now)) {
    return 0;
  }
  return NewTabAnchorIn(window, now);
}

void LinuxShellController::OpenHistoryVisitHere(int32_t panel,
                                                const std::string& url) {
  const std::optional<HistoryTabPages::PanelTab> host =
      history_tab_pages_->TabOfPanel(panel);
  TabsSnapshot now;
  if (!host || !tab_backend_ || !tab_backend_->Snapshot(host->window, &now)) {
    std::fprintf(stderr, "[PhiClient] History page: no tab to open in\n");
    return;
  }
  const auto tab = std::find_if(
      now.items.begin(), now.items.end(),
      [&host](const TabItem& item) { return item.id == host->tab; });
  if (tab == now.items.end() ||
      (!tab->active && !tab_backend_->ActivateTab(host->window, host->tab))) {
    std::fprintf(stderr,
                 "[PhiClient] History page: its tab could not be made "
                 "active\n");
    return;
  }
  tab_backend_->Navigate(host->window, url);
}

std::vector<int> LinuxShellController::OpenHistoryVisitsInTabs(
    int32_t panel,
    const std::vector<HistoryOpenPage>& pages) {
  const std::optional<HistoryTabPages::PanelTab> host =
      history_tab_pages_->TabOfPanel(panel);
  if (!host || !tab_backend_) {
    return {};
  }
  std::vector<PageToOpen> batch;
  batch.reserve(pages.size());
  for (const HistoryOpenPage& page : pages) {
    batch.push_back({page.url, page.title});
  }
  const std::vector<int32_t> ids = tab_backend_->OpenBackgroundTabs(
      host->window, batch, NewTabAnchor(host->window));
  std::vector<int> opened;
  for (size_t i = 0; i < ids.size() && i < pages.size(); ++i) {
    if (ids[i] != 0) {
      opened.push_back(static_cast<int>(i));
    }
  }
  if (!opened.empty()) {
    tab_backend_->ActivateTab(host->window,
                              ids[static_cast<size_t>(opened.front())]);
  }
  return opened;
}

void LinuxShellController::OpenHistoryVisitsInNewWindow(
    int32_t panel,
    const std::vector<std::string>& urls) {
  const std::optional<HistoryTabPages::PanelTab> host =
      history_tab_pages_->TabOfPanel(panel);
  std::string space;
  if (host && !urls.empty()) {
    const auto profile = browser_profiles_.find(host->window);
    const Window* window = FindWindow(host->shell);
    if (profile != browser_profiles_.end() && !profile->second.id.empty()) {
      const SpaceRef current = window ? SpacesOf(*window).current : SpaceRef();
      space = current.profile_id == profile->second.id
                  ? current.id
                  : space_model_.SpaceOfWindow(host->window);
    }
  }
  std::vector<WaitingPage> pages;
  if (!urls.empty()) {
    WaitingPage first{urls.front()};
    first.new_window_pages = true;
    first.more_pages.assign(urls.begin() + 1, urls.end());
    pages.push_back(std::move(first));
  }
  if (space.empty() || OpenNormalWindowWithPages(space, std::move(pages),
                                                 /*activate=*/true) == 0) {
    std::fprintf(stderr, "[PhiClient] History page: no new window opened\n");
  }
}

void LinuxShellController::PlaceInStrip(int64_t window,
                                        int32_t tab,
                                        const TabsSnapshot& now) {
  const std::vector<TabItem> normal = NormalListOf(window, now);
  // Only a tab of the normal list, and only when it is not first already
  // (no call for a no-op, as Mac's relative-order move, :5520-5522).
  if (normal.empty() || normal.front().id == tab ||
      std::none_of(normal.begin(), normal.end(),
                   [tab](const TabItem& item) { return item.id == tab; })) {
    return;
  }
  // Refused or not, nothing else happens: the next snapshot says where it is.
  tab_backend_->PlaceNewTabBefore(window, tab, normal.front().id);
}

void LinuxShellController::ReopenClosedTabIn(int64_t window) {
  // IDC_RESTORE_TAB, as the Mac sends it (TabAreaContextMenuHelper.swift:
  // 123-128).
  if (commands_) {
    commands_->ExecuteChromiumCommand(window, kIdcRestoreTab);
  }
}

void LinuxShellController::SwitchTab(phi_framework::ShellId shell,
                                     int64_t window_id,
                                     bool placeholder,
                                     bool forward) {
  // Chromium's order and wrap rule (IDC_SELECT_NEXT_TAB / PREVIOUS_TAB): the
  // strip order, which is the list the page shows (state.tabs).
  Window* window = FindWindow(shell);
  if (!tab_backend_ || !window || placeholder || window_id == 0 ||
      window_id != window->presented) {
    return;
  }
  // Every tab of the strip, the bound ones too (Chromium's own order).
  const std::vector<TabItem>& tabs = window->tabs.state().items;
  size_t active = 0;
  size_t active_count = 0;
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (tabs[i].active) {
      active = i;
      ++active_count;
    }
  }
  if (tabs.size() < 2 || active_count != 1) {
    return;
  }
  const size_t count = tabs.size();
  const int32_t id =
      tabs[forward ? (active + 1) % count : (active + count - 1) % count].id;
  // `tabs` may change under the call (it may re-enter): not used after.
  tab_backend_->ActivateTab(window_id, id);
}

void LinuxShellController::OnShellPageReady(phi_framework::ShellId shell) {
  if (IsSignInShell(shell)) {
    // The fresh sign-in's window: its page gets its mode and the frame
    // (OnShellFrame came first, shell rule 36), no Phi window's state.
    if (shell == sign_in_.shell) {
      sign_in_.page_ready = true;
      host_->PostToShellPage(shell,
                             MakeSignInWindowState(sign_in_.frame).c_str());
    }
    return;
  }
  if (onboarding_ && onboarding_->Owns(shell)) {
    onboarding_->OnPageReady(shell);
    return;
  }
  if (settings_ && settings_->Owns(shell)) {
    settings_->OnPageReady(shell);
    return;
  }
  if (about_ && about_->Owns(shell)) {
    about_->OnPageReady(shell);
    return;
  }
  Window* window = FindWindow(shell);
  if (shell == 0 || !window) {
    return;
  }
  // The page is ready (and again after a reload): it gets everything,
  // placeholder state included.
  SendState(*window, StateSlices::kAll);
  // The page starts with none open; an event, not state.
  window->overlay_open_told = false;
  TellOverlayOpen(shell);
}

void LinuxShellController::TellOverlayOpen(phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  const bool open =
      overlay_manager_.ModalOpen(shell) || extensions_ui_.MenuOpen(shell);
  if (open == window->overlay_open_told) {
    return;
  }
  window->overlay_open_told = open;
  host_->PostToShellPage(shell, MakeOverlayOpenMessage(open).c_str());
}

void LinuxShellController::SendPlaceholderState(phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  const bool active = window->presented != 0 &&
                      window->placeholder.count(window->presented) != 0;
  if (active == window->state.placeholder_active) {
    return;
  }
  // Kept before the post, which may re-enter and change the state again; a
  // dropped post (page not ready) loses nothing, OnShellPageReady sends the
  // whole state.
  window->state.placeholder_active = active;
  SendState(*window, StateSlices::kPlaceholder);
}

void LinuxShellController::SetNewTabsAtTop(bool at_top) {
  // A page that was never told draws Mac's default (at the bottom), so the
  // same value changes nothing for it; every window's state carries the value
  // for its next full state.
  const bool changed = base_state_.new_tabs_at_top != at_top;
  base_state_.has_new_tabs_at_top = true;
  base_state_.new_tabs_at_top = at_top;
  // Only the row moves; no tab is reordered (README.md:268-271).
  for (auto& [shell, window] : windows_) {
    window->state.has_new_tabs_at_top = true;
    window->state.new_tabs_at_top = at_top;
    if (changed) {
      SendState(*window, StateSlices::kNewTabsAtTop);
    }
  }
}

void LinuxShellController::SetLayoutMode(LayoutMode mode) {
  // Every window's state carries the mode for its next full state; a page
  // that was never told draws Performance, so it is sent only on a change.
  const bool changed = base_state_.layout_mode != mode;
  base_state_.has_layout_mode = true;
  base_state_.layout_mode = mode;
  // By id: a post may re-enter and close a window.
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (const auto& [shell, window] : windows_) {
    shells.push_back(shell);
  }
  for (const phi_framework::ShellId shell : shells) {
    Window* window = FindWindow(shell);
    if (!window) {
      continue;
    }
    // The head row's buttons set the sidebar's narrowest width: a
    // change of it goes to the page with the mode, as a frame change sends
    // it (OnShellFrame); the width the user chose stays as it is.
    const int32_t min_before = SidebarMinWidth(window->state);
    window->state.has_layout_mode = true;
    window->state.layout_mode = mode;
    const bool limit_changed = SidebarMinWidth(window->state) != min_before;
    if (!changed) {
      continue;
    }
    // The corner island is Performance's (rule 62); it hides at once,
    // before the page draws the buttons itself. A Peek's strip follows.
    host_->SetShellIslandEnabled(shell, mode != LayoutMode::kBalanced);
    window = FindWindow(shell);
    if (!window) {
      continue;
    }
    peek_->OnCornerIsland(shell, HasCornerIsland(window->state));
    window = FindWindow(shell);
    if (!window) {
      continue;
    }
    SendState(*window, StateSlices::kLayoutMode);
    window = FindWindow(shell);
    if (limit_changed && window) {
      SendState(*window, StateSlices::kSidebar);
    }
  }
}

void LinuxShellController::SetAlwaysShowUrlPath(bool always) {
  // A page that was never told shows the domain (Mac's default), so the same
  // value changes nothing for it; every window's state carries the value for
  // its next full state.
  const bool changed = base_state_.always_show_url_path != always;
  base_state_.has_always_show_url_path = true;
  base_state_.always_show_url_path = always;
  for (auto& [shell, window] : windows_) {
    window->state.has_always_show_url_path = true;
    window->state.always_show_url_path = always;
    if (changed) {
      SendState(*window, StateSlices::kAlwaysShowUrlPath);
    }
  }
}

void LinuxShellController::SetAlwaysShowUrlPathStore(
    std::function<void(bool)> store) {
  store_always_show_url_path_ = std::move(store);
}

void LinuxShellController::ApplyAlwaysShowUrlPath(bool always) {
  if (store_always_show_url_path_) {
    store_always_show_url_path_(always);
  }
}

void LinuxShellController::SetLayoutModeStore(
    std::function<void(LayoutMode)> store) {
  store_layout_mode_ = std::move(store);
}

void LinuxShellController::ApplyLayoutChoice(LayoutMode mode) {
  if (store_layout_mode_) {
    store_layout_mode_(mode);
  }
}

void LinuxShellController::SetSidebarHidden(bool hidden,
                                            std::function<void(bool)> store) {
  base_state_.sidebar_hidden = hidden;
  store_sidebar_hidden_ = std::move(store);
}

void LinuxShellController::ToggleSidebar(phi_framework::ShellId shell) {
  if (gate_ && !gate_->CanOpenPhiWindow()) {
    // As the layout commands (Mac greys the View rows while
    // the browser cannot be used, AppController+Menu.swift:3564-3577).
    return;
  }
  Window* window = FindWindow(shell);
  // Mac BrowserState.swift toggleSidebar: every layout but the traditional one
  // (Comfortable), which Linux does not have.
  if (!window || !window->state.has_layout_mode) {
    return;
  }
  const bool hidden = !window->state.sidebar_hidden;
  window->state.sidebar_hidden = hidden;
  const bool stores = window->state.mode != WindowMode::kIncognito;
  if (stores) {
    // Mac's one value (PhiPreferences.swift:368-375): a window opened later
    // starts in it. Stored at once (Mac 0.3 s later, ShellSplitView
    // Controller.swift:320-324, the same file content). An
    // Incognito window stores nothing.
    base_state_.sidebar_hidden = hidden;
  }
  SendState(*window, StateSlices::kSidebar);
  if (stores && store_sidebar_hidden_) {
    store_sidebar_hidden_(hidden);
  }
}

void LinuxShellController::SetFooterButtons(
    const FooterButtons& shown,
    std::function<void(const FooterButtons&)> store) {
  store_footer_buttons_ = std::move(store);
  FooterButtons next = shown;
  next.signed_in = base_state_.footer_buttons.signed_in;  // Not a setting.
  next.avatar = base_state_.footer_buttons.avatar;        // Nor is this.
  ShowFooterButtons(next);
}

void LinuxShellController::SetSignedIn(bool signed_in) {
  if (signed_in != base_state_.footer_buttons.signed_in) {
    feedback_.OnAccountChanged();
  }
  FooterButtons next = base_state_.footer_buttons;
  next.signed_in = signed_in;
  ShowFooterButtons(next);
}

void LinuxShellController::SetAccountPicture(const std::string& image) {
  avatar_image_ = image;
  FooterButtons next = base_state_.footer_buttons;
  // A new number for each picture: the page's <img> asks again.
  next.avatar = image.empty() ? 0 : next_avatar_++;
  ShowFooterButtons(next);
}

void LinuxShellController::ShowFeedbackForm() {
  // Mac showFeedbackDialog (PhiChromiumCoordinator.swift:1994-1996): the
  // active window, else any Phi window.
  phi_framework::ShellId shell = FindWindow(active_shell_) ? active_shell_ : 0;
  if (!shell && !windows_.empty()) {
    shell = windows_.begin()->first;
  }
  if (shell) {
    feedback_.Open(shell);
  }
}

bool LinuxShellController::ShowFeedbackGivenUpNotice() {
  // Windows NotifyAbandonedFeedback (phi_account_feedback.cc:24-50): the Phi
  // window in front. None, or the overlay refused it: held for the next one
  // (ShowStoreNotice's moment).
  if (!FindWindow(active_shell_) ||
      overlay_manager_.ShowNotice(active_shell_, FeedbackGivenUpNotice()) ==
          0) {
    feedback_given_up_held_ = true;
    return false;
  }
  return true;
}

void LinuxShellController::PostClosure(int delay_ms,
                                       std::function<void()> task) {
  host_->PostTask(&RunPostedClosure, new std::function<void()>(std::move(task)),
                  delay_ms);
}

void LinuxShellController::ShowFooterButtons(const FooterButtons& shown) {
  // As SetTabIndicators: a page that was never told has both buttons.
  const bool changed = base_state_.footer_buttons != shown;
  base_state_.has_footer_buttons = true;
  base_state_.footer_buttons = shown;
  for (auto& [shell, window] : windows_) {
    window->state.has_footer_buttons = true;
    window->state.footer_buttons = shown;
    if (changed) {
      SendState(*window, StateSlices::kFooterButtons);
    }
  }
}

void LinuxShellController::SetTabIndicators(bool open, bool unloaded) {
  const TabIndicators wanted{open, unloaded};
  // A page that was never told has Mac's defaults, so the same values change
  // nothing for it; the state of the windows opened later carries them.
  const bool changed = base_state_.tab_indicators != wanted;
  base_state_.has_tab_indicators = true;
  base_state_.tab_indicators = wanted;
  if (!changed) {
    return;
  }
  for (auto& [shell, window] : windows_) {
    window->state.has_tab_indicators = true;
    window->state.tab_indicators = wanted;
    SendState(*window, StateSlices::kTabIndicators);
  }
}

void LinuxShellController::SendState(Window& window, StateSlices slices) {
  if (slices == StateSlices::kAll || slices == StateSlices::kExtensions) {
    // The slice the extensions module owns, as it has it now (extensions_ui.h:
    // the one writer); ShellState carries it only to be sent.
    window.state.has_extensions = extensions_ui_.HasList(window.shell);
    window.state.extensions = extensions_ui_.List(window.shell);
  }
  if (slices == StateSlices::kAll || slices == StateSlices::kPinned) {
    // As the extensions: the module's slices (pinned_bookmarks_ui.h).
    window.state.has_pinned = pinned_bookmarks_.HasPinned(window.shell);
    window.state.pinned = pinned_bookmarks_.Pinned(window.shell);
  }
  if (slices == StateSlices::kAll || slices == StateSlices::kBookmarks) {
    window.state.has_bookmarks = pinned_bookmarks_.HasBookmarks(window.shell);
    window.state.bookmarks = pinned_bookmarks_.Bookmarks(window.shell);
  }
  if (slices == StateSlices::kAll ||
      slices == StateSlices::kDownloadIndicator) {
    const std::optional<DownloadIndicatorView> view =
        downloads_ui_.Indicator(window.shell);
    window.state.has_download_indicator = view.has_value();
    window.state.download_indicator = view.value_or(DownloadIndicatorView());
  }
  // A dropped post (the page is not ready) is not kept: OnShellPageReady
  // sends the whole state, with what changed meanwhile.
  if (slices == StateSlices::kAll || slices == StateSlices::kTabs ||
      slices == StateSlices::kTabsAndNav) {
    // The overview module's group (group_overview_ui.h: the one writer).
    window.state.overview_group = group_overview_.ShownGroup(window.shell);
  }
  const std::string message = MakeStateMessage(window.state, slices);
  host_->PostToShellPage(window.shell, message.c_str());
}

void LinuxShellController::OnShellPageMessage(phi_framework::ShellId shell,
                                              const char* json_utf8) {
  if (IsSignInShell(shell)) {
    // Only where its Browser goes and the corner island's colours
    // (rule 51); nothing else of its page is acted on. Its page renders a
    // Phi window's page until its state comes: that content_rect is not it.
    if (shell != sign_in_.shell || !json_utf8) {
      return;
    }
    ContentRect area;
    if (ParseSignInArea(json_utf8, &area)) {
      host_->SetShellContentRect(shell, area.x, area.y, area.width,
                                 area.height);
      // Checked again: the call may have called back (a close).
      if (shell == sign_in_.shell) {
        sign_in_.area_known = true;
        PresentSignInWindowWhenPlaced();
      }
      return;
    }
    IslandColors island;
    if (ParseIslandColors(json_utf8, &island)) {
      host_->SetShellIslandColors(shell, island.ground_argb, island.glyph_argb,
                                  island.hover_argb);
    }
    return;
  }
  if (onboarding_ && onboarding_->Owns(shell)) {
    onboarding_->OnPageMessage(shell, json_utf8);
    return;
  }
  if (settings_ && settings_->Owns(shell)) {
    settings_->OnPageMessage(shell, json_utf8);
    return;
  }
  if (about_ && about_->Owns(shell)) {
    about_->OnPageMessage(shell, json_utf8);
    return;
  }
  Window* window = FindWindow(shell);
  if (shell == 0 || !window || !json_utf8) {
    return;
  }
  ContentRect rect;
  if (ParseContentRect(json_utf8, &rect)) {
    host_->SetShellContentRect(shell, rect.x, rect.y, rect.width, rect.height);
    overlay_manager_.SetContentArea(shell,
                                    {rect.x, rect.y, rect.width, rect.height});
    // The Peek card is placed again (shell header rule 59).
    peek_->OnContentRect(shell, {rect.x, rect.y, rect.width, rect.height});
    // Looked up again: SetShellContentRect may have called back.
    Window* laid_out = FindWindow(shell);
    if (laid_out && rect.width > 0 && address_panel_.TakeOwedPanel(shell)) {
      host_->PostTask(&LinuxShellController::RunEmptiedWindowPanelTask,
                      new PostedEmptied{this, shell, laid_out->presented}, 0);
    }
    return;
  }
  // The sidebar over the web content (shell header rule 66).
  ContentCover cover;
  if (ParseContentCover(json_utf8, &cover)) {
    host_->SetShellContentCover(shell, cover.left, cover.duration_ms);
    return;
  }
  // The corner island's colours, for this window's
  // framework side only (header rule 51).
  IslandColors island;
  if (ParseIslandColors(json_utf8, &island)) {
    host_->SetShellIslandColors(shell, island.ground_argb, island.glyph_argb,
                                island.hover_argb);
    return;
  }
  // Split view: the split chrome's colours, for the window's Browsers.
  phi_framework::SplitViewStyle split_style;
  if (ParseSplitStyle(json_utf8, &split_style)) {
    OnSplitStyle(*window, split_style);
    return;
  }
  int32_t width = 0;
  if (ParseSetSidebarWidth(json_utf8, &width)) {
    const int32_t clamped =
        ClampSidebarWidth(width, SidebarMinWidth(window->state));
    // Against the width the sidebar has, not the one chosen: asking for the
    // raised width again chooses nothing.
    if (clamped != SidebarWidthShown(window->state)) {
      window->state.sidebar_width = clamped;
      window->width_dirty = true;
      host_->PostTask(&LinuxShellController::RunSidebarWidthTask,
                      new PostedWidth{this, shell, ++window->width_generation},
                      kSidebarWidthWriteDelayMs);
    }
    SendState(*window, StateSlices::kSidebar);
    return;
  }
  PageAction action;
  if (ParsePageAction(json_utf8, &action)) {
    HandleAction(shell, action);
  }
}

void LinuxShellController::FlushSidebarWidth(Window& window) {
  // A window that keeps no profile data does not write it (Mac
  // BrowserState.swift:631-636: no persistence off the record).
  if (window.width_dirty && spaces_ && KeepsProfileData(window)) {
    spaces_->SaveSidebarWidth(window.state.sidebar_width);
  }
  window.width_dirty = false;
}

void LinuxShellController::RunSidebarWidthTask(void* context) {
  std::unique_ptr<PostedWidth> posted(static_cast<PostedWidth*>(context));
  Window* window = posted->controller->FindWindow(posted->shell);
  if (window && window->width_generation == posted->generation) {
    posted->controller->FlushSidebarWidth(*window);
  }
}

void LinuxShellController::OnFolderChosen(phi_framework::ShellId shell,
                                          const char* path_utf8) {
  if (settings_ && settings_->Owns(shell)) {
    settings_->OnFolderChosen(shell, path_utf8);
  }
}

void LinuxShellController::OnShellCloseRequested(phi_framework::ShellId shell) {
  if (IsSignInShell(shell)) {
    // The user's close of the fresh sign-in's window means cancel;
    // it is closed by force, no Phi window's close path.
    if (shell == sign_in_.shell) {
      SignInWindowClosedByUser();
    }
    return;
  }
  if (onboarding_ && onboarding_->Owns(shell)) {
    onboarding_->OnCloseRequested(shell);
    return;
  }
  if (settings_ && settings_->Owns(shell)) {
    settings_->OnCloseRequested(shell);
    return;
  }
  if (about_ && about_->Owns(shell)) {
    about_->OnCloseRequested(shell);
    return;
  }
  Window* window = FindWindow(shell);
  if (shell == 0 || !window) {
    return;
  }
  // The user's close (header rules 17-19, Mac shellRequestedClose): the shell
  // and its instances stay alive until OnShellClosed; a veto ends in
  // OnShellCloseCancelled. The host may call back.
  // Closing the last Phi window quits: the record freezes as
  // for Ctrl+Q, its pending write landing first, before the
  // window counts as torn down (Mac flushes ahead of the cascade,
  // SpaceManager.swift:11386).
  const bool last = std::none_of(
      windows_.begin(), windows_.end(), [shell](const auto& entry) {
        return entry.first != shell && !entry.second->closing;
      });
  if (last) {
    FreezeRestoreRecord("the last Phi window closes");
  }
  AnnounceWindowClose(shell);
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  window->closing = true;
  FlushSidebarWidth(*window);
  host_->RequestCloseShell(shell);
}

void LinuxShellController::OnShellClosed(phi_framework::ShellId shell) {
  if (shell == 0) {
    return;
  }
  if (IsSignInShell(shell)) {
    // Not a Phi window: nothing is written for it.
    sign_in_shells_.erase(shell);
    if (shell == sign_in_.shell) {
      sign_in_.shell = 0;
      sign_in_.view = LoginView::kDone;
    }
    return;
  }
  if (onboarding_ && onboarding_->Owns(shell)) {
    onboarding_->OnShellClosed(shell);
    return;
  }
  if (settings_ && settings_->Owns(shell)) {
    settings_->OnShellClosed(shell);
    return;
  }
  if (about_ && about_->Owns(shell)) {
    about_->OnShellClosed(shell);
    return;
  }
  // The framework destroyed its page panels with it (rule 58).
  history_tab_pages_->OnShellClosed(shell);
  // Its saved entry's parked windows go with it, read before the
  // window is forgotten (Mac removeSlot, SpaceManager.swift:1319-1389).
  const session_restore::GhostMap ghosts = restore_.GhostsOfWindow(shell);
  // Those the user's close of the window took along keep Chromium's record
  // (Mac removeSlot, SpaceManager.swift:1381-1387).
  std::set<int64_t> taken_along;
  if (auto announced = announced_closes_.find(shell);
      announced != announced_closes_.end()) {
    for (const WindowCloseGhost& ghost : announced->second) {
      taken_along.insert(ghost.window_id);
    }
  }
  if (restore_froze_) {
    std::fprintf(stderr,
                 "[PhiClient] session restore: a Phi window closed after a "
                 "quit started (%s)\n",
                 restore_.frozen() ? "frozen" : "not frozen");
  }
  ForgetWindow(shell);
  // The window is gone (Mac removeSlot, SpaceManager.swift:1384); an
  // empty record is never written. Its parked windows are left out of
  // the write and dropped only when it landed: a refused write (the
  // last window, a quit) keeps them on both sides.
  std::set<int64_t> retiring;
  for (const auto& [id, space] : ghosts) {
    retiring.insert(id);
  }
  if (WriteRestoreRecord(retiring) && !ghosts.empty()) {
    DropParkedGhosts(ghosts, "Phi window closed", taken_along);
  }
}

void LinuxShellController::OnShellCloseCancelled(phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (shell == 0 || !window) {
    return;
  }
  window->closing = false;
  // A page said "stay" (Mac clearTerminating, SpaceManager.swift:4727-4730).
  ThawRestoreRecord("close cancelled");
  if (auto announced = announced_closes_.find(shell);
      announced != announced_closes_.end()) {
    // The instances that stayed no longer close with the window announced: a
    // later close of one of them comes back on its own (Mac
    // recoverFromVetoedCascade, SpaceManager.swift:13396-13404), and so do
    // the parked windows the close took along, which stay parked. Those that
    // closed keep their record.
    const std::vector<WindowCloseGhost> ghosts = std::move(announced->second);
    announced_closes_.erase(announced);
    const std::vector<int64_t> stayed = SpaceInstancesOf(*window);
    if (!stayed.empty()) {
      instances_host_->SetWindowClose(std::string(), stayed, 0, ghosts);
    }
    window = FindWindow(shell);
    if (!window) {
      return;
    }
  }
  if (window->presented != 0 || window->instances.empty()) {
    FollowShownSpaces();  // It shows its Space again (a push left it out).
    return;
  }
  // Rule 19: instances that closed are gone, so the presented one may be
  // among them; show the lowest remaining id so the shell is not left empty.
  // Recorded before the call, which may re-enter (as in
  // OnBrowserWindowCreated).
  const int64_t instance = *window->instances.begin();
  if (SpacesEnabled()) {
    const std::string space = space_model_.SpaceOfWindow(instance);
    if (!space.empty()) {
      const bool changed = window->current_space != space;
      window->current_space = space;
      SendSpacesState(*window);
      if (changed) {
        // Again: the window shows another Space now. The answer of a
        // menu may re-enter.
        overlay_manager_.OnSpaceSwitched(shell);
      }
    }
  }
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  window->presented = instance;
  const bool presented = host_->PresentInstance(shell, instance);
  window = FindWindow(shell);
  if (!window || window->presented != instance) {
    return;
  }
  if (presented) {
    SendPlaceholderState(shell);
    SyncTabs(shell);
    downloads_ui_.OnBrowserPresented(shell);
  } else {
    window->presented = 0;
  }
  FollowShownSpaces();
}

void LinuxShellController::GetShellResource(const char* path_utf8,
                                            phi_framework::PhiStringSink* body,
                                            bool* found) {
  *found = false;
  if (!path_utf8 || path_utf8[0] != '/') {
    return;
  }
  std::string_view path = path_utf8 + 1;
  if (path.empty()) {
    path = "index.html";
  }
  constexpr std::string_view kPinFaviconPrefix = "pinfavicon/";
  if (path.substr(0, kPinFaviconPrefix.size()) == kPinFaviconPrefix) {
    pinned_bookmarks_.ServeIcon(path.substr(kPinFaviconPrefix.size()), body,
                                found);
    return;
  }
  constexpr std::string_view kPageIconPrefix = "pageicon/";
  if (path.substr(0, kPageIconPrefix.size()) == kPageIconPrefix) {
    ServePageIcon(path.substr(kPageIconPrefix.size()), body, found);
    return;
  }
  constexpr std::string_view kHistoryIconPrefix = "historyicon/";
  if (path.substr(0, kHistoryIconPrefix.size()) == kHistoryIconPrefix) {
    ServeHistoryIcon(path.substr(kHistoryIconPrefix.size()), body, found);
    return;
  }
  constexpr std::string_view kExtensionIconPrefix = "exticon/";
  if (path.substr(0, kExtensionIconPrefix.size()) == kExtensionIconPrefix) {
    extensions_ui_.ServeIcon(path.substr(kExtensionIconPrefix.size()), body,
                             found);
    return;
  }
  constexpr std::string_view kFaviconPrefix = "favicon/";
  if (path.substr(0, kFaviconPrefix.size()) == kFaviconPrefix) {
    ServeFavicon(path.substr(kFaviconPrefix.size()), body, found);
    return;
  }
  // The account's picture under the number the footer was told.
  constexpr std::string_view kAvatarPrefix = "avatar/";
  if (path.substr(0, kAvatarPrefix.size()) == kAvatarPrefix) {
    const int shown = base_state_.footer_buttons.avatar;
    if (shown != 0 && path.substr(kAvatarPrefix.size()) ==
                          base::NumberToString(shown) + ".png") {
      body->Append(avatar_image_.data(), avatar_image_.size());
      *found = true;
    }
    return;
  }
  constexpr std::string_view kThumbnailPrefix = "thumbnail/";
  if (path.substr(0, kThumbnailPrefix.size()) == kThumbnailPrefix) {
    ServeThumbnail(path.substr(kThumbnailPrefix.size()), body, found);
    return;
  }
  std::string_view data;
  if (!lookup_(path, &data)) {
    return;
  }
  body->Append(data.data(), data.size());
  *found = true;
}

void LinuxShellController::OnWindowChanged(
    const phi_framework::WindowSnapshotView& snapshot,
    phi_framework::WindowChangeReason reason) {
  // A page colour cannot change the tab list (phi_framework_api.h,
  // WindowChangeReason::kPageColor: "nothing structural"): only the web
  // header's colour of a presented instance follows it (Mac
  // WebContentHeader.swift:416-423).
  if (reason == phi_framework::WindowChangeReason::kPageColor) {
    if (Window* window = WindowOfInstance(snapshot.window.value);
        window && window->presented == snapshot.window.value) {
      window->tabs.SetPageColor(window->presented, ActivePageColor(snapshot));
      SendNavIfChanged(window->shell);
    }
    return;
  }
  FollowLoadProgressOfTabs(snapshot);
  if (login_browser_ != 0 && snapshot.window.value == login_browser_) {
    PresentLoginBrowserOnCommit(snapshot);
  }
  if (sign_in_.browser != 0 && snapshot.window.value == sign_in_.browser) {
    PresentSignInWindowOnCommit(snapshot);
  }
  // A Reader panel's Browser is no Space instance: its snapshot only says
  // whether it holds the reader page. The first that does
  // is the event the panel is shown on (shell header rule 57: the page is
  // moved in after OnBrowserWindowCreated).
  if (reader_view_->IsPanel(snapshot.window.value)) {
    std::vector<ReaderView::PanelTab> tabs;
    for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
      const phi_framework::TabSnapshotView& tab = snapshot.tabs[i];
      ReaderView::PanelTab panel_tab;
      panel_tab.id = tab.id.value;
      if (tab.surface == phi_framework::TabSurface::kReader) {
        panel_tab.reader_origin = tab.origin.value;
      }
      panel_tab.active = tab.active;
      // What the tab shows (Mac watches Tab.url, TabMetadata.url: the
      // visible address), its committed one while it shows none.
      panel_tab.url = tab.visible_url && *tab.visible_url ? tab.visible_url
                      : tab.url                           ? tab.url
                                                          : "";
      tabs.push_back(std::move(panel_tab));
    }
    reader_view_->OnPanelChanged(snapshot.window.value, tabs);
    return;
  }
  // Every other Browser's tabs, presented or not, feed the address bar's
  // Reader View button (Mac judges every Tab, Tab.swift:
  // 294-305), with the address each shows as the panel's above.
  {
    std::vector<OfferTab> tabs;
    for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
      const phi_framework::TabSnapshotView& tab = snapshot.tabs[i];
      tabs.push_back({tab.id.value,
                      tab.visible_url && *tab.visible_url ? tab.visible_url
                      : tab.url                           ? tab.url
                                                          : "",
                      tab.loading});
    }
    reader_offer_->OnWindowTabs(snapshot.window.value, tabs);
  }
  if (!tab_backend_) {
    return;
  }
  // A favicon the framework was fetching has landed: the records still
  // without an icon may ask for it again.
  // The framework folds a ready that came with other changes into kBulk
  // (phi_framework_impl.cc FoldReason), so a bulk may carry it too.
  if (reason == phi_framework::WindowChangeReason::kFaviconReady ||
      reason == phi_framework::WindowChangeReason::kBulk) {
    pinned_bookmarks_.OnFaviconReady();
    // This Browser's History pages ask again for the rows still
    // without an icon (a downloads panel is not one of HistoryPages').
    if (history_pages_) {
      for (const int32_t panel :
           history_tab_pages_->PanelsOf(snapshot.window.value)) {
        history_pages_->OnIconsReady(panel);
      }
    }
  }
  if (parked_.count(snapshot.window.value) != 0) {
    return;  // A held Browser: its tabs are nobody's.
  }
  // A Peek Browser is no Space instance: its page is what the address row
  // shows while it is the Peek its window shows (Mac SideAddressBar.swift:
  // 279-298, kept current through the peek tab's url); a hidden one is read
  // when it is shown again (ShownPeekChanged).
  if (peek_->IsPeek(snapshot.window.value)) {
    const int64_t peek = snapshot.window.value;
    const std::optional<Peek::Opener> opener = peek_->OpenerOf(peek);
    const Window* shown = opener ? FindWindow(opener->shell) : nullptr;
    if (!shown || PageCommandTarget(*shown, shown->presented) != peek) {
      return;
    }
    const phi_framework::ShellId shell = opener->shell;
    ReadPeekNav(peek);
    SendNavIfChanged(shell);
    return;
  }
  // Only an instance a shell presents is shown: the window whose presented
  // instance changed.
  Window* window = WindowOfInstance(snapshot.window.value);
  if (!window || window->presented != snapshot.window.value) {
    // A Space the window does not present still holds origins and requests:
    // one that left goes now.
    if (window) {
      std::vector<int32_t> tabs;
      for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
        tabs.push_back(snapshot.tabs[i].id.value);
      }
      reader_view_->OnWindowTabs(snapshot.window.value, tabs);
      // Its History tabs that left the route or closed lose their pages.
      std::vector<HistoryTabPages::Tab> history_tabs;
      for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
        const phi_framework::TabSnapshotView& tab = snapshot.tabs[i];
        history_tabs.push_back({tab.id.value, tab.url ? tab.url : ""});
      }
      if (const Window* held = WindowOfInstance(snapshot.window.value)) {
        history_tab_pages_->OnWindowTabs(held->shell, snapshot.window.value,
                                         history_tabs);
      }
      // A Peek whose opener tab left goes.
      peek_->OnWindowTabs(snapshot.window.value, tabs);
    }
    return;
  }
  const int32_t active_before = ActiveTabId(window->tabs.state());
  window->tabs.SetIncognitoSpace(PresentsOf(*window) ==
                                 Presents::kIncognitoSpace);
  window->tabs.SetOffTheRecord(ShowsOffTheRecord(*window));
  window->tabs.Apply(window->presented, CopyWindowSnapshot(snapshot), reason);
  if (ActiveTabId(window->tabs.state()) != active_before) {
    // The input panel was opened on the tab that was focused (Mac
    // observeFocusingTabChange, SpaceSessionController+Actions.swift:180-187).
    // The callback may re-enter: the window is looked up again.
    overlay_manager_.OnFocusedTabChanged(window->shell);
    window = FindWindow(window->shell);
    if (!window) {
      return;
    }
    // Any tab made the active one closes the group overview (Mac
    // BrowserState.swift:1786-1788; a card's own press clears it first).
    group_overview_.Clear(window->shell);
    window = FindWindow(window->shell);
    if (!window) {
      return;
    }
  }
  // An open request whose tab is gone goes with its notice;
  // copied first: the call may re-enter.
  const int64_t presented = window->presented;
  std::vector<int32_t> tabs;
  for (const TabItem& item : window->tabs.state().items) {
    tabs.push_back(item.id);
  }
  const phi_framework::ShellId shell = window->shell;
  reader_view_->OnWindowTabs(presented, tabs);
  // A Peek whose opener tab left goes.
  peek_->OnWindowTabs(presented, tabs);
  window = FindWindow(shell);
  if (!window) {
    return;
  }
  SendTabsState(*window);
  FollowReaders(shell);
  FollowHistoryPages(shell);
  // The shown tab, or the split, changed.
  if (const Window* shown = FindWindow(shell)) {
    UpdateAgentFog(*shown);
  }
}

int64_t LinuxShellController::FocusedReader(const Window& window,
                                            int64_t browser) const {
  // Spec rule 0 (Mac readerViewTarget, BrowserState.swift:4825-4831): the
  // focused tab of the presented instance.
  if (browser == 0 || window.presented != browser) {
    return 0;
  }
  return reader_view_->ReaderOf(ActiveTabId(window.tabs.state()));
}

void LinuxShellController::FocusContent(phi_framework::ShellId shell) {
  // Never into the agent's page while the fog holds the keyboard.
  const Window* window = FindWindow(shell);
  if (!window || AgentLocked(*window)) {
    return;
  }
  host_->FocusPresentedInstance(shell);
  // Then the card shown over the page takes it, as Mac's card does when the
  // omnibox or another in-window overlay over it goes (PeekPanelController.
  // swift:567-572, :585-595: revealed with focusContent), as SelectSpace
  // gives it. Looked up again: the call may re-enter.
  if (FindWindow(shell) && peek_->FocusShown(shell)) {
    return;
  }
  // Then the focused tab's reader takes it back, as Mac's reader does when
  // the omnibox or another in-window overlay closes (ReaderPanelController.
  // swift:178-207, :247-260; only the focused tab's, BrowserState.swift:
  // 4897-4905). A hidden panel ignores FocusPanel (shell header rule 57):
  // the page keeps it. Looked up again: the call may re-enter.
  window = FindWindow(shell);
  if (const int64_t reader =
          window ? FocusedReader(*window, window->presented) : 0) {
    host_->FocusPanel(shell, reader);
    return;
  }
  // Or its History page (Mac focusWebContent, WebContentViewController.
  // swift:768-785; only the focused tab's, :776-781).
  if (window && window->presented != 0) {
    history_tab_pages_->Focus(shell, ActiveTabId(window->tabs.state()));
  }
}

void LinuxShellController::FollowReaders(phi_framework::ShellId shell) {
  // Reader View: the readers follow the
  // focused tab of the window's presented instance and its split's panes
  // (Mac SpaceSessionController.swift:810-838, BrowserState.swift:
  // 4877-4895). Read after the page was told: the call may re-enter.
  const Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  const int32_t focused =
      window->presented != 0 ? ActiveTabId(window->tabs.state()) : 0;
  const std::vector<int32_t> on_screen = TabsOnScreen(*window);
  const int64_t presented = window->presented;
  reader_view_->OnFocus(shell, presented, focused, on_screen);
  // The Peek of what the window shows (Mac visiblePeek,
  // BrowserState.swift:4882-4904).
  peek_->OnFocus(shell, presented, focused, on_screen);
}

std::vector<int32_t> LinuxShellController::TabsOnScreen(
    const Window& window) const {
  const int32_t focused =
      window.presented != 0 ? ActiveTabId(window.tabs.state()) : 0;
  if (const TabSplit* split =
          FindSplitOfTab(window.tabs.state().splits, focused)) {
    return split->tabs;
  }
  if (focused != 0) {
    return {focused};
  }
  return {};
}

void LinuxShellController::FollowHistoryPages(phi_framework::ShellId shell) {
  // A tab on the History route shows the History page over its pane
  // where it is on screen (Mac WebContentViewController.swift:1711-1791),
  // not off the record (:1928-1931). Every window change runs this, since
  // the framework never shows a hidden page panel again (shell header rule
  // 58). Read after the page was told: the calls may re-enter.
  const Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  const int64_t presented = window->presented;
  std::vector<HistoryTabPages::Tab> tabs;
  for (const TabItem& item : window->tabs.state().items) {
    tabs.push_back({item.id, item.url});
  }
  const std::vector<int32_t> on_screen = TabsOnScreen(*window);
  const int32_t focused =
      presented != 0 ? ActiveTabId(window->tabs.state()) : 0;
  // Nothing is taken from the overlay's menu, dialog, input panel, tab
  // search or group overview, nor from the agent's fog.
  const bool may_take_keyboard = !overlay_manager_.ModalOpen(shell) &&
                                 !overlay_manager_.TabSearchOpen(shell) &&
                                 !overlay_manager_.HasGroupOverview(shell) &&
                                 !AgentLocked(*window);
  const bool off_the_record = ShowsOffTheRecord(*window);
  if (presented != 0) {
    history_tab_pages_->OnWindowTabs(shell, presented, tabs);
  }
  history_tab_pages_->OnFocus(shell, presented, off_the_record, focused,
                              on_screen, may_take_keyboard);
}

void LinuxShellController::OnUserOpenedLinkTab(
    int64_t window_id,
    int32_t tab,
    int32_t opener,
    const std::string& search_terms) {
  if (!tab_backend_) {
    return;
  }
  if (const std::optional<ReaderView::Origin> origin =
          reader_view_->OriginOf(window_id)) {
    // A link of a Reader panel's page, whose tab joined the
    // origin's Browser already (ReaderView, at the insert's snapshot): the
    // link's rules run as for a link of the origin tab. This call was
    // posted at the insert, before the origin Browser's snapshot that
    // holds the joined tab: its tabs are read again first.
    if (Window* shown = WindowOfInstance(origin->window);
        shown && shown->presented == origin->window) {
      SyncTabs(shown->shell);
    }
    OnUserOpenedLinkTab(origin->window, tab, origin->tab, search_terms);
    return;
  }
  Window* window = WindowOfInstance(window_id);
  if (!window || window->presented != window_id) {
    return;
  }
  const LinkOpenedTab opened{window_id, tab, opener, search_terms};
  // A link of a pinned or bookmark tab gets Mac's place first, so that it
  // joins its opener's group at the end. Only a regular Space shows such
  // tabs: elsewhere every tab is in the normal list and none is placed.
  link_placement_.OnLinkTab(opened, window->tabs.state().items,
                            window->state.tabs, *tab_backend_);
  // The placement may have re-entered: the window is looked up again.
  window = WindowOfInstance(window_id);
  if (!group_tabs_from_links_ || !window || window->presented != window_id) {
    return;
  }
  // A regular Space or an Incognito window; never an agent Space, also while
  // the user has taken it over (Mac windowAllowsGroupingTabsOpenedFromLinks,
  // BrowserState.swift:3877-3884).
  const TabsSnapshot& now = window->tabs.state();
  const LinkGroupingView view{PresentsOf(*window) != Presents::kAgentSpace,
                              now.items, window->state.tabs, now.groups};
  link_grouping_.OnLinkTab(opened, view, *tab_backend_);
}

void LinuxShellController::SyncTabs(phi_framework::ShellId shell) {
  Window* window = FindWindow(shell);
  if (!tab_backend_ || !window) {
    return;
  }
  if (window->presented == 0) {
    window->tabs
        .Clear();  // The window that was presented is gone: no host call.
  } else {
    window->tabs.SetIncognitoSpace(PresentsOf(*window) ==
                                   Presents::kIncognitoSpace);
    window->tabs.SetOffTheRecord(ShowsOffTheRecord(*window));
    window->tabs.Load(window->presented);
    // The address bar's Reader View button knows the tabs from here too: a
    // Browser presented before any snapshot of it.
    std::vector<OfferTab> offer_tabs;
    for (const TabItem& item : window->tabs.state().items) {
      offer_tabs.push_back(
          {item.id, item.visible_url.empty() ? item.url : item.visible_url,
           item.loading});
    }
    reader_offer_->OnWindowTabs(window->presented, offer_tabs);
    // Not for a window that keeps no profile data: its menu lists no visited
    // page, and the framework would answer with the normal profile's
    // (rule 42, the off-the-record history service is its parent's).
    if (KeepsProfileData(*window) &&
        visited_primed_.insert(window->presented).second) {
      host_->RecentVisitedPagesJson(window->presented);
    }
  }
  SendTabsState(*window);
  // The sending above may have re-entered.
  if (Window* shown = FindWindow(shell)) {
    PushSplitStyle(*shown);
  }
  // A newly presented instance (or none now): its extensions (extensions-ui
  // 03).
  extensions_ui_.SyncIfStale(shell);
  // Its readers (Mac reshowOverlayPanelsAfterPresent,
  // SpaceSessionController.swift:1197-1205).
  FollowReaders(shell);
  FollowHistoryPages(shell);
}

void LinuxShellController::OnSplitStyle(
    Window& window,
    const phi_framework::SplitViewStyle& style) {
  // The page's colours are the Space its sidebar shows: the current one,
  // also in the middle of a switch (window_spaces.h).
  const WindowSpaces spaces = SpacesOf(window);
  const std::string& space = spaces.current.id;
  window.split_styles[space] = style;
  // That Space's Browser, when it exists; the presented one only while it
  // is that Space's (or the window has no Space).
  int64_t browser =
      space.empty() ? 0 : space_model_.InstanceOf(window.shell, space);
  if (browser == 0 && spaces.presented.id == space) {
    browser = window.presented;
  }
  PushSplitStyleTo(window, browser, style);
}

void LinuxShellController::PushSplitStyle(Window& window) {
  const auto style = window.split_styles.find(SpacesOf(window).presented.id);
  if (style != window.split_styles.end()) {
    PushSplitStyleTo(window, window.presented, style->second);
  }
}

void LinuxShellController::PushSplitStyleTo(
    Window& window,
    int64_t browser,
    const phi_framework::SplitViewStyle& style) {
  if (!tab_backend_ || browser == 0) {
    return;
  }
  const auto pushed = window.split_style_pushed.find(browser);
  if (pushed != window.split_style_pushed.end() &&
      SameSplitViewStyle(pushed->second, style)) {
    return;
  }
  window.split_style_pushed[browser] = style;
  tab_backend_->SetSplitViewStyle(browser, style);
}

void LinuxShellController::OnRecentVisitedPagesChanged(int64_t window_id) {
  // The menu reads the list as it opens; reading here keeps the framework's
  // idea of the list handed out current (rule 42).
  if (window_id != 0 && visited_primed_.count(window_id) != 0) {
    if (WindowOfInstance(window_id)) {
      host_->RecentVisitedPagesJson(window_id);
    } else {
      visited_primed_.erase(window_id);  // The Browser is gone (rule 18).
    }
  }
}

void LinuxShellController::SendTabsState(Window& window) {
  const phi_framework::ShellId shell = window.shell;
  const TabsSnapshot& now = window.tabs.state();
  const NavState nav = NavOf(window);
  // One pass: the pinned grid and the bookmark section take their tabs, the
  // rest is the normal list (PinnedBookmarksUi).
  const PinnedBookmarksUi::Pass pass =
      pinned_bookmarks_.ViewTabs(window.shell, RowsWithAgentMarks(window));
  const bool groups_or_splits_changed =
      now.groups != window.state.groups || now.splits != window.state.splits;
  // The shown group gone or emptied: the overview closes (Mac
  // validateActiveGroupOverview); the slice names no group then.
  const bool overview_cleared =
      group_overview_.Validate(window.presented, pass.view.normal, now.groups);
  const bool tabs_changed = pass.view.normal != window.state.tabs ||
                            groups_or_splits_changed || overview_cleared;
  const bool nav_changed = nav != window.state.nav;
  if (tabs_changed || nav_changed || pass.pinned_changed ||
      pass.bookmarks_changed) {
    // Kept before the post, which may re-enter (SendState).
    window.state.tabs = pass.view.normal;
    window.state.groups = now.groups;
    window.state.splits = now.splits;
    window.state.nav = nav;
    pinned_bookmarks_.KeepViews(pass);
    if (tabs_changed || nav_changed) {
      SendState(window, tabs_changed && nav_changed ? StateSlices::kTabsAndNav
                        : tabs_changed              ? StateSlices::kTabs
                                                    : StateSlices::kNav);
    }
    pinned_bookmarks_.SendViews(pass);
  }
  // After the send, from the pass's copies: these calls re-enter and
  // `window` may not be used any more.
  pinned_bookmarks_.AfterSend(pass);
  // The overview's cards follow the list (or it is taken down).
  group_overview_.Present(shell);
  // The address row learned of a new page: an open extensions popup's
  // Website section follows it.
  if (nav_changed) {
    extensions_ui_.SyncSite(shell);
  }
}

void LinuxShellController::OnTabLoadProgress(int64_t window_id,
                                             int64_t tab_id,
                                             double progress) {
  load_progress_[tab_id] = {window_id, progress};
  if (const Window* window = WindowOfInstance(window_id);
      window && window->presented == window_id) {
    SendNavIfChanged(window->shell);
  }
}

void LinuxShellController::FollowLoadProgressOfTabs(
    const phi_framework::WindowSnapshotView& snapshot) {
  const int64_t browser = snapshot.window.value;
  // Mac: a tab's progress is its page's own (Tab.swift:488-490), and Move to
  // Space moves the page (SpaceManager.swift:6243-6249). Snapshots come from
  // posted tasks, coalesced per Browser, in no fixed order across Browsers
  // (phi_framework_api.h OnWindowChanged): the target's may come before or
  // after the source's. Inferred, not in the contract: it comes before the
  // source's next one (both are posted by the move itself); if not, the
  // moved tab shows 1 until its next report.
  std::vector<int64_t> tab_ids;
  for (size_t i = 0; snapshot.tabs && i < snapshot.tab_count; ++i) {
    tab_ids.push_back(snapshot.tabs[i].id.value);
  }
  std::sort(tab_ids.begin(), tab_ids.end());
  for (auto it = load_progress_.begin(); it != load_progress_.end();) {
    TabProgress& record = it->second;
    if (std::binary_search(tab_ids.begin(), tab_ids.end(), it->first)) {
      record.window = browser;
      record.departed = false;
    } else if (record.window == browser) {
      if (record.departed) {
        it = load_progress_.erase(it);
        continue;
      }
      record.departed = true;
    }
    ++it;
  }
}

NavState LinuxShellController::NavOf(const Window& window) const {
  const TabsSnapshot& now = window.tabs.state();
  // The address bar's Reader View button follows the active tab (Mac
  // SideAddressBar.swift:608-617).
  NavState nav = now.nav;
  nav.reader =
      window.presented != 0 && reader_offer_->Readable(ActiveTabId(now));
  // The active tab's load progress (Mac WebContentHeader.swift:425-435
  // reads the current tab's), 1 while none was reported (Tab.swift:76).
  if (const auto found = load_progress_.find(ActiveTabId(now));
      window.presented != 0 && found != load_progress_.end() &&
      found->second.window == window.presented) {
    nav.progress = found->second.progress;
  }
  // A Peek shown over the presented instance is the page in front of the
  // user: the row shows its address, Copy Link copies it (Mac
  // SideAddressBar.swift:279-298, :477-479, :591-600) and the cue describes
  // it; the title, Back, Forward, loading and Reader stay the opener's
  // (SidebarHeaderView.swift:832-865, SideAddressBar.swift:602-617).
  if (const int64_t peek = PageCommandTarget(window, window.presented);
      peek != window.presented) {
    if (const auto read = peek_navs_.find(peek); read != peek_navs_.end()) {
      nav.url = read->second.url;
      nav.copy_url = read->second.copy_url;
      nav.not_secure = read->second.not_secure;
    }
    // The header keeps the opener's page colour, as Mac's stays bound to the
    // opener tab (WebContentViewController.swift:593-600), but shows
    // no progress: the bar shows the Peek's address (Linux-differs).
    nav.progress = 1.0;
  }
  return nav;
}

void LinuxShellController::SendNavIfChanged(phi_framework::ShellId shell) {
  // The nav slice alone: the tab list may be ahead of the framework's next
  // snapshot here (a Peek's page just moved into the strip), which
  // SendTabsState would send and act on too early.
  Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  const NavState nav = NavOf(*window);
  if (nav == window->state.nav) {
    return;
  }
  // Kept before the post, which may re-enter (SendState). An open
  // extensions popup is not told: its site section reads the presented
  // Browser, with or without a card.
  window->state.nav = nav;
  SendState(*window, StateSlices::kNav);
}

void LinuxShellController::RefreshTabsStates() {
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (const auto& [shell, window] : windows_) {
    shells.push_back(shell);
  }
  for (phi_framework::ShellId shell : shells) {
    if (Window* window = FindWindow(shell)) {
      SendTabsState(*window);
    }
  }
}

namespace {

// The page's requests that come from its Space strip and New Space form.
bool IsSpaceRequest(PageActionKind kind) {
  switch (kind) {
    case PageActionKind::kSpaceCreate:
    case PageActionKind::kSpaceSelect:
    case PageActionKind::kSpaceOverflow:
    case PageActionKind::kSpaceProfileMenu:
    case PageActionKind::kSpaceProfileCreate:
    case PageActionKind::kIconPicker:
    case PageActionKind::kThemePicker:
      return true;
    default:
      return false;
  }
}

// The page's requests that come from its pinned cells and bookmark section.
bool IsPinOrBookmarkRequest(PageActionKind kind) {
  switch (kind) {
    case PageActionKind::kPinClick:
    case PageActionKind::kPinReturn:
    case PageActionKind::kPinClose:
    case PageActionKind::kPinMenu:
    case PageActionKind::kPinIconPicker:
    case PageActionKind::kPinMove:
    case PageActionKind::kBmClick:
    case PageActionKind::kBmRootToggle:
    case PageActionKind::kBmMenu:
    case PageActionKind::kBmRename:
      return true;
    default:
      return false;
  }
}

// A tab row dropped in the list (tab_move): `tab` goes before `before`, or,
// when `before` is 0, after the last listed tab outside it (Mac: before the
// next tab, else after the previous one, BrowserState.swift:8175-8193).
// Only an ungrouped tab in no split moves this way, and never into a group:
// a drag joins, leaves and breaks no group and no split (the page offers no
// such drag).
void MoveDraggedTab(TabBackend* backend,
                    int64_t window,
                    const std::vector<TabItem>& items,
                    int32_t tab,
                    int32_t before) {
  const auto index_of = [&items](int32_t id) {
    return std::ranges::find(items, id, &TabItem::id) - items.begin();
  };
  const auto moving = static_cast<size_t>(index_of(tab));
  if (moving == items.size() || !items[moving].group_id.empty() ||
      !items[moving].split_id.empty()) {
    return;
  }
  if (before == 0) {
    const auto last = std::ranges::find_if(
        items.rbegin(), items.rend(),
        [tab](const TabItem& item) { return item.id != tab; });
    if (last != items.rend()) {
      backend->MoveTabAfter(window, tab, last->id, "");
    }
    return;
  }
  const auto anchor = static_cast<size_t>(index_of(before));
  if (anchor == items.size() || anchor == moving) {
    return;
  }
  // Before a group's first tab is before the group; any other member is
  // inside it.
  const std::string& group = items[anchor].group_id;
  if (!group.empty() && anchor > 0 && items[anchor - 1].group_id == group) {
    return;
  }
  backend->MoveTabBefore(window, tab, before);
}

}  // namespace

void LinuxShellController::HandleAction(phi_framework::ShellId shell,
                                        const PageAction& action) {
  // A press in the page: the user acts again, no quit is under way (the two
  // the page sends by itself aside).
  if (action.kind != PageActionKind::kFocusContent &&
      action.kind != PageActionKind::kExtensionsButton) {
    ThawRestoreRecord("a page action");  // Spec choice 2: as quitting_.
    quitting_ = false;
  }
  if (const Window* window = FindWindow(shell)) {
    // The page of a window that takes no part in Spaces draws no Space strip
    // and no New Space form; that of a window that shows no pinned tabs and
    // no bookmarks no pinned cells and no bookmark section: their requests do
    // nothing.
    if ((!TakesPartInSpaces(*window) && IsSpaceRequest(action.kind)) ||
        (!ShowsPinsAndBookmarks(*window) &&
         IsPinOrBookmarkRequest(action.kind))) {
      return;
    }
    // The watched agent Space's tabs and page are the agent's.
    if (AgentLocked(*window) &&
        !AgentLockAllowsPageAction(action, window->current_space)) {
      return;
    }
  }
  // The cards are the app's, not the window's or the Space's:
  // any window's press acts on them.
  if (action.kind == PageActionKind::kNotificationAccept ||
      action.kind == PageActionKind::kNotificationReject) {
    agent_spaces_.DecideNotification(
        action.guid, action.kind == PageActionKind::kNotificationAccept);
    return;
  }
  if (action.kind == PageActionKind::kNotificationPrevious ||
      action.kind == PageActionKind::kNotificationNext) {
    agent_spaces_.PageNotifications(action.kind ==
                                    PageActionKind::kNotificationNext);
    return;
  }
  // The hide button, the bulb, the card head's menu.
  if (action.kind == PageActionKind::kNotificationHide ||
      action.kind == PageActionKind::kNotificationShow) {
    agent_spaces_.ShowNotifications(action.kind ==
                                    PageActionKind::kNotificationShow);
    return;
  }
  if (action.kind == PageActionKind::kNotificationMenu) {
    agent_spaces_.OpenNotificationMenu(shell, action.x, action.y);
    return;
  }
  if (action.kind == PageActionKind::kSpaceCreate) {
    CreateSpace(shell, action);
    return;
  }
  if (action.kind == PageActionKind::kSpaceSelect) {
    SelectSpace(shell,
                action.space_id);  // Also while no instance is presented.
    return;
  }
  switch (action.kind) {
    case PageActionKind::kPinClick:
    case PageActionKind::kPinReturn:
    case PageActionKind::kPinClose:
    case PageActionKind::kPinMenu:
    case PageActionKind::kPinIconPicker:
    case PageActionKind::kPinMove:
      if (action.kind == PageActionKind::kPinClick) {
        // Mac PinnedTabViewController.swift:1082.
        group_overview_.Clear(shell);
      }
      pinned_bookmarks_.OnPinAction(shell, action);
      return;
    case PageActionKind::kGroupOverview:
      group_overview_.Show(shell, action.guid);
      return;
    case PageActionKind::kGroupOverviewClose:
      // Mac: Escape anywhere in the window while the overview shows
      // (GroupOverviewViewController.swift:83-92).
      group_overview_.Clear(shell);
      return;
    case PageActionKind::kBmEditEnd:
      // The overview takes back the keyboard it lent the field.
      overlay_manager_.ReturnKeyboard(shell);
      return;
    case PageActionKind::kBmClick:
    case PageActionKind::kBmRootToggle:
    case PageActionKind::kBmMenu:
    case PageActionKind::kBmRename:
      if (action.kind == PageActionKind::kBmClick) {
        // Mac BrowserState+Bookmark.swift:234 (openBookmark).
        group_overview_.Clear(shell);
      }
      pinned_bookmarks_.OnBookmarkAction(shell, action);
      return;
    case PageActionKind::kWindowMinimize:
      host_->ShellWindowAction(shell, phi_framework::kShellWindowMinimize);
      return;
    case PageActionKind::kWindowMaximize:
      host_->ShellWindowAction(shell, phi_framework::kShellWindowMaximize);
      return;
    case PageActionKind::kWindowRestore:
      host_->ShellWindowAction(shell, phi_framework::kShellWindowRestore);
      return;
    case PageActionKind::kWindowClose:
      // The user's close, as Ctrl+Shift+W asks it (Mac
      // shellRequestedClose).
      UserClosesWindow(shell);
      return;
    case PageActionKind::kAddressPanel:
      address_panel_.Open(shell, action);
      return;
    case PageActionKind::kTabMenu:
      context_menus_.OpenTabMenu(shell, action.id, action.x, action.y);
      return;
    case PageActionKind::kGroupMenu:
      context_menus_.OpenGroupMenu(shell, action.guid, action.x, action.y);
      return;
    case PageActionKind::kAreaMenu:
      context_menus_.OpenAreaMenu(shell, action.x, action.y);
      return;
    case PageActionKind::kAppMenu:
      if (downloads_ui_.TakeMoreToggle(shell)) {
        return;  // The click that closed the downloads popup (Mac's toggle).
      }
      app_menu_.OnButtonClick(shell, action);
      return;
    case PageActionKind::kDownloads:
      downloads_ui_.OpenDownloads(shell, action);
      return;
    case PageActionKind::kMorePress:
      downloads_ui_.OnMorePress(shell, action.left);
      return;
    case PageActionKind::kSearchTabsPress:
      if (Window* window = FindWindow(shell)) {
        window->search_tabs_button.OnPress(
            action.left, {action.x, action.y, action.width, action.height});
      }
      return;
    case PageActionKind::kToggleSidebar:
      // The head-row and header buttons (Mac SidebarHeaderView.swift:
      // 955-957, WebContentHeader.swift:248-249), as Ctrl+S.
      ToggleSidebar(shell);
      return;
    case PageActionKind::kSearchTabs:
      // The head row's Search Tabs button: the menu row's
      // entry (app_menu.cc, Command::kTabSearch), toggled as Mac's button
      // (SidebarHeaderView.swift:959-961), hung under the button
      // (toggleSearchTabs(attachedTo:)).
      if (Window* window = FindWindow(shell);
          window && window->search_tabs_button.OnClick()) {
        tab_search_.Open(shell, OverlayRect{action.x, action.y, action.width,
                                            action.height});
      }
      return;
    case PageActionKind::kDownloadsButton:
      downloads_ui_.OnFooterButton(shell, action);
      return;
    case PageActionKind::kDownloadsButtonPress:
      downloads_ui_.OnFooterPress(shell, action.left);
      return;
    case PageActionKind::kProfileMenu:
      app_menu_.OnProfileButtonClick(shell, action);
      return;
    case PageActionKind::kFeedbackButton:
      feedback_.Open(shell);
      return;
    case PageActionKind::kExtensionsMenu:
      extensions_ui_.OpenPopup(shell, action);
      return;
    case PageActionKind::kSiteMenu:
      extensions_ui_.OpenSiteMenu(shell, action);
      return;
    case PageActionKind::kExtensionsPress:
      extensions_ui_.OnButtonPress(shell, action.left);
      return;
    case PageActionKind::kExtensionAction:
      extensions_ui_.OnAction(shell, action);
      return;
    case PageActionKind::kExtensionContext:
      extensions_ui_.OnContext(shell, action.extension, action.x, action.y);
      return;
    case PageActionKind::kExtensionsButton:
      extensions_ui_.OnButtonReported(
          shell, {action.x, action.y, action.width, action.height});
      return;
    case PageActionKind::kSpaceOverflow:
      context_menus_.OpenOverflowMenu(shell, action.x, action.y);
      return;
    case PageActionKind::kSpaceProfileMenu:
      context_menus_.OpenProfileMenu(shell, action.x, action.y);
      return;
    case PageActionKind::kSpaceProfileCreate:
      if (profile_creator_ && SpacesEnabled()) {
        profile_creator_(shell, action.text);
      }
      return;
    case PageActionKind::kIconPicker:
      icon_picker_.Open(shell, action);
      return;
    case PageActionKind::kThemePicker:
      icon_picker_.OpenTheme(shell, action);
      return;
    case PageActionKind::kSpaceCard:
      overlay_manager_.SetSpaceCard(
          shell, {action.name, action.profile, action.index, action.accent,
                  action.dark, action.x, action.y});
      return;
    case PageActionKind::kSpaceCardHide:
      overlay_manager_.ClearSpaceCard(shell);
      return;
    default:
      break;
  }
  Window* window = FindWindow(shell);
  if (!window || window->presented == 0) {
    return;
  }
  // Recorded: a backend call may re-enter and change the presented instance.
  const int64_t instance = window->presented;
  // New tab and reopen go through the command host, the keys' path.
  if (action.kind == PageActionKind::kTabNew) {
    NewTabRequested(shell, instance);
    return;
  }
  if (action.kind == PageActionKind::kTabReopen) {
    ReopenClosedTabIn(instance);
    return;
  }
  if (action.kind == PageActionKind::kReaderToggle) {
    // The address bar's button (Mac SideAddressBar.swift:
    // 602-606): the toggle of the menu row and the shortcut (rule 3).
    ToggleReaderView(*window);
    return;
  }
  if (action.kind == PageActionKind::kFocusContent) {
    // The address field was left (Esc, navigate, blur): the keyboard goes back
    // to the web content, as Mac's focusWebContent
    // (WebContentViewController.swift:766-790) does, or to the reader over
    // it.
    FocusContent(shell);
    return;
  }
  if (!tab_backend_) {
    return;
  }
  auto listed = [window](int32_t id) {
    for (const TabItem& tab : window->tabs.state().items) {
      if (tab.id == id) {
        return true;
      }
    }
    return false;
  };
  switch (action.kind) {
    case PageActionKind::kTabSelect:
      // Mac Tab+Sidebar.swift:45: also the row of the active tab.
      group_overview_.Clear(shell);
      if (listed(action.id)) {
        tab_backend_->ActivateTab(instance, action.id);
      }
      break;
    case PageActionKind::kTabDoubleClick:
      // Mac Tab.swift:753-762 closeOnDoubleClick: the setting on and none of
      // Command, Shift, Option, Control held, then close(), the close
      // button's path (the agent Space's lock was applied above).
      if (!double_click_closes_tabs_ || action.ctrl || action.shift ||
          action.alt || action.meta) {
        break;
      }
      [[fallthrough]];
    case PageActionKind::kTabClose:
      if (listed(action.id) &&
          !AskInsteadOfClosingLastTabs(instance, {action.id})) {
        tab_backend_->CloseTab(instance, action.id);
      }
      break;
    case PageActionKind::kTabSetMuted:
      if (listed(action.id)) {
        tab_backend_->SetTabMuted(instance, action.id, action.muted);
      }
      break;
    case PageActionKind::kGroupCollapse:
      SetGroupCollapsed(instance, action.guid, action.collapsed);
      break;
    case PageActionKind::kGroupClose:
      CloseGroup(instance, action.guid);
      break;
    case PageActionKind::kTabRemoveFromSplit:
      TakePaneOutOfSplit(instance, action.id);
      break;
    case PageActionKind::kTabMove:
      MoveDraggedTab(tab_backend_, instance, window->tabs.state().items,
                     action.id, action.before);
      break;
    case PageActionKind::kTabNew:
    case PageActionKind::kTabReopen:
    case PageActionKind::kFocusContent:
    case PageActionKind::kReaderToggle:
    case PageActionKind::kAddressPanel:
    case PageActionKind::kSpaceCreate:
    case PageActionKind::kSpaceSelect:
    case PageActionKind::kTabMenu:
    case PageActionKind::kGroupMenu:
    case PageActionKind::kGroupOverview:
    case PageActionKind::kGroupOverviewClose:
    case PageActionKind::kBmEditEnd:
    case PageActionKind::kAreaMenu:
    case PageActionKind::kAppMenu:
    case PageActionKind::kDownloads:
    case PageActionKind::kMorePress:
    case PageActionKind::kDownloadsButton:
    case PageActionKind::kDownloadsButtonPress:
    case PageActionKind::kProfileMenu:
    case PageActionKind::kFeedbackButton:
    case PageActionKind::kSpaceOverflow:
    case PageActionKind::kIconPicker:
    case PageActionKind::kThemePicker:
    case PageActionKind::kSpaceCard:
    case PageActionKind::kSpaceCardHide:
    case PageActionKind::kPinClick:
    case PageActionKind::kPinReturn:
    case PageActionKind::kPinClose:
    case PageActionKind::kPinMenu:
    case PageActionKind::kPinMove:
    case PageActionKind::kPinIconPicker:
    case PageActionKind::kBmClick:
    case PageActionKind::kBmRootToggle:
    case PageActionKind::kBmMenu:
    case PageActionKind::kBmRename:
    case PageActionKind::kWindowMinimize:
    case PageActionKind::kWindowMaximize:
    case PageActionKind::kWindowRestore:
    case PageActionKind::kWindowClose:
    case PageActionKind::kSpaceProfileMenu:
    case PageActionKind::kSpaceProfileCreate:
    case PageActionKind::kNotificationAccept:
    case PageActionKind::kNotificationReject:
    case PageActionKind::kNotificationPrevious:
    case PageActionKind::kNotificationNext:
    case PageActionKind::kNotificationHide:
    case PageActionKind::kNotificationShow:
    case PageActionKind::kNotificationMenu:
    case PageActionKind::kExtensionsMenu:
    case PageActionKind::kSiteMenu:
    case PageActionKind::kExtensionsPress:
    case PageActionKind::kExtensionAction:
    case PageActionKind::kExtensionContext:
    case PageActionKind::kExtensionsButton:
    case PageActionKind::kSearchTabs:
    case PageActionKind::kSearchTabsPress:
    case PageActionKind::kToggleSidebar:
      break;  // Handled above.
    case PageActionKind::kNavBack:
      // As the keys.
      if (!FocusedTabMasked(*window) &&
          !ClosePeekOrReaderForBackForward(*window, instance)) {
        tab_backend_->GoBack(instance);
      }
      break;
    case PageActionKind::kNavForward:
      if (!FocusedTabMasked(*window) &&
          !ClosePeekOrReaderForBackForward(*window, instance)) {
        tab_backend_->GoForward(instance);
      }
      break;
    case PageActionKind::kNavReload:
      tab_backend_->Reload(instance);
      break;
    case PageActionKind::kNavStop:
      tab_backend_->Stop(instance);
      break;
    case PageActionKind::kNavigate:
      tab_backend_->Navigate(instance, action.text);
      break;
  }
}

namespace {

// `text` is entirely decimal digits of an int32_t (not empty).
bool ReadDigits(std::string_view text, int32_t* value) {
  if (text.empty() || text.size() > 10) {
    return false;
  }
  int64_t result = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    result = result * 10 + (c - '0');
  }
  if (result > INT32_MAX) {
    return false;
  }
  *value = static_cast<int32_t>(result);
  return true;
}

// `path` is "<tab id>/<revision>.png", both decimal int32 digits; `*tab` is
// the id (the revision only names the file for the page's cache).
bool ReadTabResource(std::string_view path, int32_t* tab) {
  const size_t slash = path.find('/');
  constexpr std::string_view kSuffix = ".png";
  int32_t revision = 0;
  return slash != std::string_view::npos &&
         ReadDigits(path.substr(0, slash), tab) &&
         path.size() >= slash + 1 + kSuffix.size() &&
         path.substr(path.size() - kSuffix.size()) == kSuffix &&
         ReadDigits(
             path.substr(slash + 1, path.size() - slash - 1 - kSuffix.size()),
             &revision);
}

}  // namespace

namespace {

int HexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// encodeURIComponent's inverse; false on a malformed escape.
bool PercentDecode(std::string_view in, std::string* out) {
  out->clear();
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] != '%') {
      out->push_back(in[i]);
      continue;
    }
    if (i + 2 >= in.size()) {
      return false;
    }
    const int hi = HexValue(in[i + 1]);
    const int lo = HexValue(in[i + 2]);
    if (hi < 0 || lo < 0) {
      return false;
    }
    out->push_back(static_cast<char>(hi * 16 + lo));
    i += 2;
  }
  return true;
}

// A shell id of the /pageicon path (a panel of the /historyicon path):
// digits, not 0.
bool ReadNonZeroId(std::string_view text, int64_t* value) {
  if (text.empty() || text.size() > 18) {
    return false;
  }
  int64_t result = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    result = result * 10 + (c - '0');
  }
  *value = result;
  return result != 0;
}

// "<id>/<epoch>/<percent-encoded page URL>.png" of an icon path: `id` digits,
// not 0; the epoch only names the file (the page asks again under a new one
// when the icon was not there yet).
bool ReadUrlIconPath(std::string_view path, int64_t* id, std::string* url) {
  constexpr std::string_view kSuffix = ".png";
  const size_t first = path.find('/');
  const size_t slash =
      first == std::string_view::npos ? first : path.find('/', first + 1);
  int32_t epoch = 0;
  return slash != std::string_view::npos &&
         ReadNonZeroId(path.substr(0, first), id) &&
         ReadDigits(path.substr(first + 1, slash - first - 1), &epoch) &&
         path.size() > slash + 1 + kSuffix.size() &&
         path.substr(path.size() - kSuffix.size()) == kSuffix &&
         PercentDecode(
             path.substr(slash + 1, path.size() - slash - 1 - kSuffix.size()),
             url) &&
         !url->empty();
}

}  // namespace

void LinuxShellController::ServePageIcon(std::string_view path,
                                         phi_framework::PhiStringSink* body,
                                         bool* found) {
  // "<shell>/<epoch>/<url>.png": the shell is the Phi window whose overlay
  // page asks (it learnt it in the "shell" message), so the icon is of that
  // window's profile, as Mac's history menu is the key window's profile's.
  int64_t shell = 0;
  std::string url;
  if (!ReadUrlIconPath(path, &shell, &url)) {
    return;
  }
  const Window* window = FindWindow(shell);
  ServeUrlIcon(window ? window->presented : 0, url, body, found);
}

void LinuxShellController::ServeHistoryIcon(std::string_view path,
                                            phi_framework::PhiStringSink* body,
                                            bool* found) {
  // "<panel>/<epoch>/<url>.png": the History page's own panel, which
  // it learnt in history_icons, so the icon is of its tab's Browser's
  // profile, as Mac asks with the row's profile
  // (ChromiumHistoryProvider.swift:214-223), whatever the window presents.
  int64_t panel = 0;
  std::string url;
  if (!ReadUrlIconPath(path, &panel, &url) ||
      panel > std::numeric_limits<int32_t>::max()) {
    return;
  }
  const std::optional<HistoryTabPages::PanelTab> host =
      history_tab_pages_->TabOfPanel(static_cast<int32_t>(panel));
  ServeUrlIcon(host ? host->window : 0, url, body, found);
}

void LinuxShellController::ServeUrlIcon(int64_t window,
                                        const std::string& url,
                                        phi_framework::PhiStringSink* body,
                                        bool* found) {
  FaviconBitmap bitmap;
  if (window == 0 || !tab_backend_ ||
      !tab_backend_->FaviconForUrl(window, url, &bitmap) || !bitmap.Valid()) {
    return;
  }
  const std::string png =
      EncodePngFromBgra(bitmap.bgra.data(), bitmap.width, bitmap.height);
  if (png.empty()) {
    return;
  }
  body->Append(png.data(), png.size());
  *found = true;
}

void LinuxShellController::ServeFavicon(std::string_view path,
                                        phi_framework::PhiStringSink* body,
                                        bool* found) {
  // "<tab id>/<revision>.png": the revision only names the file for the
  // page's cache, the pixels served are the tab's current ones.
  int32_t id = 0;
  if (!ReadTabResource(path, &id)) {
    return;
  }
  // The request does not say which shell asked; a tab id is the process's
  // (a session id), so the window whose page lists the tab is the one.
  int64_t instance = 0;
  for (const auto& [shell, window] : windows_) {
    for (const TabItem& tab : window->tabs.state().items) {
      if (tab.id == id && window->presented != 0) {
        instance = window->presented;
      }
    }
  }
  FaviconBitmap bitmap;
  if (!tab_backend_ || instance == 0 ||
      !tab_backend_->FaviconBgra(instance, id, &bitmap)) {
    return;
  }
  if (!bitmap.Valid()) {
    return;
  }
  const std::string png =
      EncodePngFromBgra(bitmap.bgra.data(), bitmap.width, bitmap.height);
  if (png.empty()) {
    return;
  }
  body->Append(png.data(), png.size());
  *found = true;
}

void LinuxShellController::ServeThumbnail(std::string_view path,
                                          phi_framework::PhiStringSink* body,
                                          bool* found) {
  // "<tab id>/<revision>.png": a group overview card's picture, the
  // pixels the overview's last read kept.
  int32_t id = 0;
  if (!ReadTabResource(path, &id)) {
    return;
  }
  const std::string png = group_overview_.PicturePng(id);
  if (png.empty()) {
    return;
  }
  body->Append(png.data(), png.size());
  *found = true;
}

}  // namespace phi_client
