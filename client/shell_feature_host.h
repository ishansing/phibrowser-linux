// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SHELL_FEATURE_HOST_H_
#define CLIENT_SHELL_FEATURE_HOST_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_autoview.h"
#include "client/bookmark_store.h"
#include "client/extension_list.h"
#include "client/footer_buttons.h"
#include "client/layout_mode.h"
#include "client/menu_command.h"
#include "client/overlay_port.h"
#include "client/profile_list.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/window_spaces.h"

namespace phi_client {

class CommandHost;
class OverlayManager;
class TabBackend;

// What a feature module of the Phi windows (the downloads popup and toasts,
// downloads_ui.h; the extensions, extensions_ui.h; the pinned grid and the
// bookmark section, pinned_bookmarks_ui.h; the address panel,
// address_panel_ui.h; the "..." menu, app_menu_ui.h; the sidebar's context
// menus, context_menus_ui.h) is given by the shell
// controller: the narrow view of the windows it needs, and nothing of the
// controller itself. Any call a module makes may re-enter the controller and
// end a window or change what it presents (ADR 0001), so a module asks again
// after every call out and keeps no answer across one.
class ShellFeatureHost {
 public:
  virtual ~ShellFeatureHost() = default;

  // Whether `shell` is a live Phi window.
  virtual bool HasWindow(phi_framework::ShellId shell) const = 0;
  // The Browser the Phi window `shell` presents now: 0 for none, and for a
  // shell that is not a live Phi window.
  virtual int64_t PresentedBrowser(phi_framework::ShellId shell) const = 0;
  // Posts `json` to the Phi window's shell page.
  virtual void PostToShellPage(phi_framework::ShellId shell,
                               const std::string& json) = 0;
  // The overlay of the shells: menus, popups, toasts.
  virtual OverlayManager& Overlay() = 0;
  // Where Chromium's commands run; null while there is none.
  virtual CommandHost* Commands() = 0;
  // The wall clock in Unix ms (a test sets its own, LinuxShellController::
  // SetClock).
  virtual int64_t UnixNowMs() const = 0;
  // The "..." button's box in the Phi window's client area as the page last
  // gave it (with the app menu's or the downloads popup's anchor). The box is
  // the button's, not one feature's: the app menu, the downloads popup and
  // the extensions run from that menu all use it.
  virtual OverlayRect MoreButton(phi_framework::ShellId shell) const = 0;
  virtual void SetMoreButton(phi_framework::ShellId shell,
                             const OverlayRect& box) = 0;

  // The framework side of the tabs and the extensions; null while there is
  // none.
  virtual TabBackend* Tabs() = 0;
  // Sends the slice `slice` of the Phi window's page state, as the modules
  // that own a slice have it now (see LinuxShellController::SendState).
  virtual void SendStateSlice(phi_framework::ShellId shell,
                              StateSlices slice) = 0;
  // Runs the action of the extension `id` in the Browser `browser` the Phi
  // window presents, its popup anchored at `anchor` (shell rule 49).
  virtual void TriggerExtensionAction(phi_framework::ShellId shell,
                                      int64_t browser,
                                      const std::string& id,
                                      const OverlayRect& anchor) = 0;
  // Opens the context menu of the extension `id` at (x, y); its completion
  // names `request` (ExtensionsUi::OnMenuClosed, shell rule 49).
  virtual void ShowExtensionContextMenu(phi_framework::ShellId shell,
                                        int64_t browser,
                                        const std::string& id,
                                        int32_t x,
                                        int32_t y,
                                        uint64_t request) = 0;
  // Show Downloads on the Browser `browser` the Phi window `shell` holds
  // (the downloads popup's footer; LinuxShellController::ShowDownloads);
  // nothing when it holds no such Browser.
  virtual void ShowDownloads(phi_framework::ShellId shell, int64_t browser) = 0;
  // Milliseconds for intervals: the test clock when a test set one (the one
  // UnixNowMs reads too, LinuxShellController::SetClock), else a steady
  // clock.
  virtual int64_t SteadyNowMs() const = 0;

  // The Space and profile of the Browser the Phi window presents (whose tabs
  // it shows), or of its current Space with none presented (client/
  // window_spaces.h WindowSpaces::presented). Empty for a gone window.
  virtual SpaceRef PresentedSpace(phi_framework::ShellId shell) const = 0;
  // The theme of the window's CURRENT Space (the one its sidebar shows),
  // for a dialog's accent; unset when that Space is not in the list.
  virtual std::optional<std::string> CurrentSpaceTheme(
      phi_framework::ShellId shell) const = 0;
  // The name of the Space `space_id`, "" when the list does not hold it.
  virtual std::string SpaceName(const std::string& space_id) const = 0;
  // Whether what the window shows keeps profile data (client/
  // window_answers.h): no history rows and no writes without it.
  virtual bool KeepsProfileData(phi_framework::ShellId shell) const = 0;
  // Whether the window shows the profile's pinned tabs and bookmarks (client/
  // window_answers.h).
  virtual bool ShowsPinsAndBookmarks(phi_framework::ShellId shell) const = 0;
  // The tabs of the presented Browser as the window's tab model has them
  // (every tab), and the normal ones the page lists (what is left after the
  // pinned grid and the bookmark section took theirs). Copies; none for a
  // gone window.
  virtual std::vector<TabItem> RawTabs(phi_framework::ShellId shell) const = 0;
  virtual std::vector<TabItem> NormalTabs(
      phi_framework::ShellId shell) const = 0;
  // The split views the window's tab model has; none for a gone window.
  virtual std::vector<TabSplit> Splits(phi_framework::ShellId shell) const = 0;
  // The tab groups the window's tab model has (the page draws their
  // headers); none for a gone window.
  virtual std::vector<TabGroup> Groups(phi_framework::ShellId shell) const = 0;
  // "Open new tabs": opens `url` in a new foreground
  // tab of the Browser `browser` as a new tab the user asked for, which goes
  // first in the normal list when the setting says "At the top"
  // (LinuxShellController::OpenUserNewTab). PlaceUserNewTabSince does the
  // same for a tab the framework has just opened for the user (an address
  // panel's row into a new tab): the active tab that is not among `before`,
  // the Browser's tabs before the call; none, nothing.
  virtual void OpenUserNewTab(int64_t browser, const std::string& url) = 0;
  virtual void PlaceUserNewTabSince(int64_t browser,
                                    const std::vector<TabItem>& before) = 0;
  // The tab new tabs of `browser` go before, 0 for the end of the strip:
  // the first tab of the normal list while "new tabs at top" applies
  // (LinuxShellController::NewTabAnchor). PinnedActions puts an unpinned tab
  // there.
  virtual int32_t NewTabAnchor(int64_t browser) = 0;
  // The group whose overview the window's presented Browser shows, "" for
  // none (group_overview_ui.h).
  virtual std::string OverviewGroup(phi_framework::ShellId shell) const = 0;
  // Clears that overview (nothing when none is shown).
  virtual void CloseOverview(phi_framework::ShellId shell) = 0;
  // Opens a new tab page in the foreground as the last member of the group
  // `group` of the Browser `browser`; nothing when it has no such group.
  virtual void NewTabInGroup(int64_t browser, const std::string& group) = 0;
  // Makes the tab `tab`, just opened and in no group, the FIRST member of
  // `group` (Mac BrowserState+GroupOverview.swift createTabInCurrentOverview
  // Group, groupIndex 0); nothing when the group has no member.
  virtual void PutTabFirstInGroup(int64_t browser,
                                  const std::string& group,
                                  int32_t tab) = 0;
  // Closes the tabs `tabs` of the Browser `browser`, one by one.
  virtual void CloseTabs(int64_t browser, const std::vector<int32_t>& tabs) = 0;
  // Moves the tab bound to the pinned record `guid` from another Browser of
  // `shell` (another Space of the presented Space's profile) into the
  // Browser `shell` presents: true when it moved there, so the press that
  // asked is done. A live page cannot cross a profile, and a pane of a
  // split stays in its split, so what is open only in another profile, or
  // as a split pane, is not moved.
  virtual bool MovePinnedTabHere(phi_framework::ShellId shell,
                                 const std::string& guid) = 0;
  // Gives the keyboard to the window's shell page (shell rule 24).
  virtual void FocusShellPage(phi_framework::ShellId shell) = 0;
  // Runs `task(context)` from a later task, `delay_ms` from now (shell rule
  // PostTask: outside every callback).
  virtual void PostTask(phi_framework::ShellTask task,
                        void* context,
                        int32_t delay_ms) = 0;
  // Every Phi window sends its tabs, pinned and bookmark slices again, as
  // far as they changed (a record of the account changed).
  virtual void RefreshAllTabs() = 0;

  // The Phi window that holds the Browser `browser` as one of its Space
  // instances; 0 for none (a closed Browser, another kind of window).
  virtual phi_framework::ShellId ShellOfBrowser(int64_t browser) const = 0;
  // Gives the keyboard to the web content of the Browser the window presents
  // (shell rule 24).
  virtual void FocusPresentedInstance(phi_framework::ShellId shell) = 0;

  // Which buttons the bottom bar draws, for the empty area menu's "Bottom
  // Buttons" ticks.
  virtual FooterButtons ShownFooterButtons() const = 0;

  // The layout mode the windows show, for the "Layout Mode" menus' ticks.
  virtual LayoutMode CurrentLayoutMode() const = 0;
  // "Always Show URL Path": the Balanced address bar menu's tick, and
  // the row's store (the owner's one entry: it stores the preference and
  // tells every window).
  virtual bool AlwaysShowUrlPath() const = 0;
  virtual void SetAlwaysShowUrlPath(bool always) = 0;

  // Whether the window shows an agent Space whose agent holds control
  // (agent_lock.h): its menus grey what does not act.
  virtual bool AgentLocked(phi_framework::ShellId shell) const = 0;
  // Whether what the window shows takes part in Spaces (client/
  // window_answers.h): no Space rows in its menus without it.
  virtual bool TakesPartInSpaces(phi_framework::ShellId shell) const = 0;
  // Whether the Browser the window presents is in placeholder mode (its last
  // tab closed and the window stayed); false with none presented.
  virtual bool PresentsPlaceholder(phi_framework::ShellId shell) const = 0;
  // Whether the window's current tab can take a new tab beside it as a split
  // ("Split with New Tab").
  virtual bool CanSplitWithNewTab(phi_framework::ShellId shell) const = 0;
  // The window's current tab when it is a pinned tab in no split, or the
  // panes of the live pinned split it is in, as RawTabs has them; none
  // otherwise ("Split with Current" routes to them although they are not
  // normal tabs).
  virtual std::vector<TabItem> FocusedPinnedTabs(
      phi_framework::ShellId shell) const = 0;
  // Whether the extension reports Reader View active for the window's
  // current tab (the "..." menu's tick).
  virtual bool ReaderViewOn(phi_framework::ShellId shell) const = 0;
  // The Peek Browser the window shows now (Peek::Shown), 0 for none.
  virtual int64_t ShownPeek(phi_framework::ShellId shell) const = 0;
  // The address panel is about to navigate the window's current tab: its
  // open Reader closes first (Mac BrowserState.swift:
  // 5197-5208); nothing when it has none.
  virtual void CloseReaderForAddressBarNavigation(
      phi_framework::ShellId shell) = 0;
  // The extensions kept for the Browser `browser` the window presents
  // (ExtensionsUi::ListFor); none when the list is of another one.
  virtual std::vector<ExtensionItem> ExtensionsFor(phi_framework::ShellId shell,
                                                   int64_t browser) const = 0;
  // The pages the profile of `browser` visited last, as the shell host keeps
  // them (shell rule 42): JSON, "[]" when the host has none.
  virtual std::string RecentVisitedPagesJson(int64_t browser) = 0;
  // The Spaces window `shell` shows, in the strip's order (its agent Spaces
  // last); none while Spaces are off.
  virtual std::vector<SpaceInfo> Spaces(phi_framework::ShellId shell) const = 0;
  // The window's CURRENT Space (the one its sidebar shows); empty for a gone
  // window.
  virtual SpaceRef CurrentSpace(phi_framework::ShellId shell) const = 0;
  // The client's profiles, in the order the page lists them.
  virtual std::vector<ProfileInfo> Profiles() const = 0;
  // Whether Spaces are on (the store and the instances host are there).
  virtual bool SpacesOn() const = 0;
  // The nodes of the window's bookmark section (folders and pages), for the
  // tab menu's "Add to Folder" (PinnedBookmarksUi::BookmarkNodes).
  virtual std::vector<BookmarkNode> BookmarkNodes(
      phi_framework::ShellId shell) = 0;
  // Gives the Space `space_id` the icon `icon` (a Space icon value) in the
  // store; nothing when Spaces are off, there is no such Space, it is not an
  // icon value or the store does not take it.
  virtual void SetSpaceIcon(const std::string& space_id,
                            const std::string& icon) = 0;
  // Gives the Space `space_id` the built-in theme `theme` in the store;
  // nothing when Spaces are off, `theme` is no built-in theme id, there is no
  // such stored Space (an Incognito Space is none) or the store does not take
  // it.
  virtual void SetSpaceTheme(const std::string& space_id,
                             const std::string& theme) = 0;
  // Runs what a chosen menu row decoded into (client/menu_command.h), in the
  // window `shell`. The controller routes it to Space management, the tab
  // operations, the key table or a feature.
  virtual void RunMenuCommand(phi_framework::ShellId shell,
                              const MenuCommand& command) = 0;
  // The Phi window an agent task's Browser goes into: the normal one used
  // last (Mac keySlot ?? slots.first, AgentSpaceManager.swift:771-795); 0
  // when there is none or the access gate is shut.
  virtual phi_framework::ShellId AgentHostShell() const = 0;
  // The agent tasks' pips may have changed: the host windows'
  // Space strips are sent again where they did.
  virtual void AgentSpacesChanged() = 0;
  // The agents' notification cards changed: every Phi
  // window's sidebar is sent them again.
  virtual void AgentNotificationsChanged() = 0;
  // The agent reported its cursor, or played an input effect, in the agent
  // Space `space_id` (points in the page's CSS pixels from the
  // web area's top left). The window that shows the Space and whose agent
  // holds control draws it; no other does anything.
  virtual void AgentCursorMoved(const std::string& space_id,
                                double x,
                                double y) = 0;
  virtual void AgentEffectPlayed(const std::string& space_id,
                                 const AgentEffectSpec& effect) = 0;
  // A run-state event of the agent tasks that Agent Autoview answers
  // (Mac's autoViewReevaluate moments): `settle` waits kAutoviewSettleMs
  // first (a task got its window, completed, or ended), otherwise the rule
  // is evaluated now (setState with a state).
  virtual void AgentRunStateChanged(bool settle) = 0;
  // The "Agent Autoview" row of the "..." menu, read as it opens.
  virtual AutoviewMenuState AgentAutoviewMenu() const = 0;
};

}  // namespace phi_client

#endif  // CLIENT_SHELL_FEATURE_HOST_H_
