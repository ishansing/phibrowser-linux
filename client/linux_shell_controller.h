// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LINUX_SHELL_CONTROLLER_H_
#define CLIENT_LINUX_SHELL_CONTROLLER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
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

#include "client/address_panel_ui.h"
#include "client/agent_access_ui.h"
#include "client/agent_autoview.h"
#include "client/agent_bookmarks.h"
#include "client/agent_handoff.h"
#include "client/agent_page_theme.h"
#include "client/agent_pinned_tabs.h"
#include "client/agent_profiles.h"
#include "client/agent_space_management.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_url_rules.h"
#include "client/agent_user_space_open.h"
#include "client/agent_user_space_verbs.h"
#include "client/app_menu_ui.h"
#include "client/archive_pages.h"
#include "client/auto_archive.h"
#include "client/bookmark_actions.h"
#include "client/command_host.h"
#include "client/content_blocking.h"
#include "client/context_menus_ui.h"
#include "client/default_browser.h"
#include "client/downloads_page.h"
#include "client/downloads_ui.h"
#include "client/extensions_ui.h"
#include "client/feedback_ui.h"
#include "client/group_overview_ui.h"
#include "client/history_page.h"
#include "client/history_page_json.h"
#include "client/history_tab_pages.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/link_tab_grouping.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/parked_windows_json.h"
#include "client/peek.h"
#include "client/pin_store.h"
#include "client/pinned_actions.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/profile_list.h"
#include "client/reader_offer.h"
#include "client/reader_view.h"
#include "client/recent_history.h"
#include "client/session_restore/session_restore.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
#include "client/space_host.h"
#include "client/space_icon_picker_ui.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_model.h"
#include "client/tab_search_ui.h"
#include "client/tab_state.h"
#include "client/url_rule_store.h"
#include "client/window_answers.h"
#include "client/window_fullscreen.h"
#include "client/window_spaces.h"

namespace phi_client {

// How many recorded shortcuts are kept.
inline constexpr size_t kMaxRecorded = 256;

// A shortcut whose UI does not exist yet: the chord was consumed and
// nothing else happened.
struct RecordedCommand {
  Command command;
  int space_index;
  int64_t window_id;  // The window the key came with, 0 for none.
};

// Looks up an embedded page file (FindEmbeddedResource's signature).
using ResourceLookup = bool (*)(std::string_view path, std::string_view* data);

// The client's half of the Linux shell interface (phi_linux_shell_api.h) for
// the shell pages: opens a shell for each window, serves its page, keeps the
// state each page shows (protocol/README.md), answers each page's ready with
// it and closes a shell when the user asks. It holds the host by pointer and
// keeps no standard-library object across the boundary, so a unit test can
// drive it with a fake host.
//
// A window is one shell with its own current Space, its own instance table
// (the Space instances the framework attached to it), its own tab list and
// page state. What the windows share is the Space list. Without
// Spaces there is one window and the single-instance behaviour.
//
// An incognito window (WindowMode::kIncognito) is the
// other kind: it holds the one standalone Incognito Browser it was made for
// (shell header rule 50) and belongs to no Space, so it has no current Space,
// no pinned tabs and no bookmarks, is not told the Space list, and is never
// "the window used last" for what needs a Space or a normal profile (a new
// window's Space, a link of the About or settings window, the settings'
// profile). Nothing of its off-the-record profile is kept: Chromium makes the
// profile again after its last Browser closed.
//
// Every callback may be re-entered from inside a host call (header, rules
// 5-7): the controller records its state before each host call, looks a
// window up again by its shell id afterwards and never uses an id after the
// shell closed (OnShellClosed).
// Whether a Phi window may open now (the browser access state: Mac
// ApplicationState canUseBrowser, Windows PhiCoordinator::CanUseBrowser).
class AccessGate {
 public:
  virtual ~AccessGate() = default;
  virtual bool CanOpenPhiWindow() const = 0;
};

class AgentDriveTable;
class OnboardingWindow;
class AboutWindow;
class SettingsWindow;

// How long the onboarding window waits for the Phi window it lets the user
// into to show its Browser before it goes anyway. No Mac or Windows
// counterpart (Windows closes it at once).
inline constexpr int32_t kOnboardingCloseWaitMs = 10000;

class LinuxShellController final : public phi_framework::PhiLinuxShellDelegate,
                                   public UserSpaceWindows,
                                   private AgentUrlRuleHost,
                                   private AgentBookmarkHost {
 public:
  // `host` lives until the process ends. The state sent to the page carries the
  // two ABI versions it is given.
  LinuxShellController(phi_framework::PhiLinuxShellHost* host,
                       ResourceLookup lookup,
                       uint32_t framework_abi,
                       uint32_t shell_abi);

  // The framework side of the tab list and the page's tab and navigation
  // actions (null: the pages show no tabs). `backend` outlives the controller;
  // set before the first shell opens.
  void SetTabBackend(TabBackend* backend);

  // Turns on Spaces: each window switches between Space instances, each
  // its own Browser; with them several windows. Both outlive the
  // controller; set before the first shell opens. Without them the shell
  // presents its first instance only.
  void SetSpaces(SpaceSource* source, InstanceHost* instances);
  // "Try Again" of the data core's "couldn't be opened" dialog (Mac
  // AccountDataCore.swift:945-947): opens the same
  // account's data again, from a posted task. The delegate answers with
  // ReplaceStore. Unset: Try Again only closes the dialog.
  void SetStoreReopener(std::function<void()> reopen) {
    store_reopener_ = std::move(reopen);
  }
  // The same account's store opened again in place (Try Again): `source`
  // replaces the one the shell holds, whose owner destroys it after. Unlike
  // an account switch (SetSpaces) the Phi windows and the Incognito Spaces
  // stay; the pins and bookmarks are made again from `source`, and every
  // part is shown again as after a store change of all four parts.
  void ReplaceStore(SpaceSource* source);

  // Tests: the windows' three questions (TakesPartInSpaces, KeepsProfileData,
  // ShowsPinsAndBookmarks) are answered by `answers_for` instead of
  // AnswersFor, so that a test can pretend a window whose answers differ and
  // check which question a surface asks. Set before the first shell opens.
  void SetAnswersForTest(WindowAnswers (*answers_for)(Presents)) {
    answers_for_ = answers_for;
  }

  // A profile was loaded (the host cannot create a shell before that): opens
  // the first shell unless one was opened already (or the access gate is
  // shut: then OpenPhiWindow does it once access is granted).
  void OnProfileLoaded();

  // The device's mark "this installation has written a session restore
  // record" (PhiPreferences.json, a key of Linux's own): `marked` now, and
  // `mark` called once when the first record write of a run without it
  // lands. Unset: marked, nothing is stored.
  void SetRestoreMark(bool marked, std::function<void()> mark) {
    restore_marked_ = marked;
    mark_restore_ = std::move(mark);
  }
  // Lazy Space restore at a cold start. The eager window ids
  // to rebuild at once, everything else parks; none to leave the replay
  // unfiltered (phi_framework_api.h OnColdStartRestorePlan): behind the
  // access gate, without Spaces, or without a record and with the mark (Mac
  // coldStartClassifiedAnswer, SpaceManager.swift:3724-3761). Without a
  // record and without the mark this is the first start of this version:
  // armed and empty, every saved window parks and is
  // dropped (OnColdStartParkedWindows). The same answer each time it is
  // asked (once per profile).
  std::optional<std::vector<int64_t>> ColdStartPlan();
  // A cold-start receipt (OnColdStartParkedWindows): what is parked now,
  // the whole registry. Replaces the park records; the record is written when
  // that changed them (Mac applyColdStartParkedGhostReceipt,
  // SpaceManager.swift:3768-3781).
  void OnColdStartParkedWindows(const char* parked_json);
  // The receipt's replay half (OnColdStartReplayedWindows, right after each
  // OnColdStartParkedWindows): the saved ids `reporting_profile`'s replay
  // rebuilt. An entry whose shown Space's window neither came back nor
  // parked is repaired: a Phi window on that Space claims it (Mac
  // applyColdStartReplayReceipt, SpaceManager.swift:3889-3901).
  void OnColdStartReplayedWindows(const std::string& reporting_profile,
                                  const std::vector<int64_t>& replayed);
  // Every member of the close `close_id` that one Undo Close brings back has
  // arrived (PhiFrameworkDelegate::OnWindowCloseSetSettled): a Browser with
  // that id arriving later opens a window of its own (Mac
  // windowCloseSetDidSettle, SpaceManager.swift:4605-4607). Sent from
  // inside the restore: nothing is created or closed here.
  void OnWindowCloseSetSettled(const std::string& close_id);
  // The rebuild a MaterializeGhostWindow answer 0 promised did not happen
  // (PhiFrameworkDelegate::OnGhostWindowRebuildFailed, ABI 13): it ends as a
  // rebuild the call itself refused (Mac failMaterialize, SpaceManager.swift:
  // 10260-10264, 10376-10392): the record kept or dropped by `reason`, the
  // repeat gate released, the window back on
  // the Space it showed, a routed page waiting for it to its source.
  void OnGhostWindowRebuildFailed(const std::string& profile_id,
                                  int64_t ghost,
                                  phi_framework::GhostRebuildFailure reason);

  // Told whether a Phi window is the active window: true at
  // each Phi window's activation, false once none is
  // active any more (its deactivation or close, another window's
  // activation). UI thread.
  void SetPhiWindowActivation(std::function<void(bool active)> told) {
    phi_window_activation_ = std::move(told);
  }

  // Who shows a guest the login page: the access
  // side; RequestSignIn calls it (the profile menu's "Sign in").
  void SetSignInRequester(std::function<void()> requester) {
    sign_in_requester_ = std::move(requester);
  }
  void RequestSignIn() {
    if (sign_in_requester_) {
      sign_in_requester_();
    }
  }
  // Asks for a profile named as the New Space form's New Profile dialog of
  // the Phi window `shell` said; the answer comes back
  // through ProfileCreatedFor. Set by the delegate; unset: nothing happens.
  void SetProfileCreator(
      std::function<void(phi_framework::ShellId, const std::string&)> creator) {
    profile_creator_ = std::move(creator);
  }
  // The profile `profile_id` was made for the form of `shell`: that form
  // takes it. Nothing when the window has closed since.
  void ProfileCreatedFor(phi_framework::ShellId shell,
                         const std::string& profile_id);
  // Deletes a profile the user confirmed in a dialog of the Phi window
  // `shell` (the app menu's Delete Profile): the guards
  // are the deleter's, and a refusal comes back through
  // ProfileDeletionFailed. Set by the delegate; unset: nothing happens.
  void SetProfileDeleter(
      std::function<void(phi_framework::ShellId, const std::string&)> deleter) {
    profile_deleter_ = std::move(deleter);
  }
  // Who makes and renames profiles for an agent: the
  // delegate. Outlives this.
  void SetAgentProfiles(AgentProfileHost* profiles) {
    agent_spaces_.set_agent_profiles(profiles);
  }
  // Says in that Phi window why the profile was not deleted. Nothing when it
  // has closed since.
  void ProfileDeletionFailed(phi_framework::ShellId shell,
                             SettingsView::DeleteFailure why);
  // True when the client's list (SetProfiles) holds `profile_id`.
  bool ListsProfile(const std::string& profile_id) const;

  // The client's list of profiles changed (a profile loaded, created or
  // renamed): the Space strip's hover card and list name each Space's
  // profile from it. A list that changes no name sends nothing.
  void SetProfiles(const std::vector<ProfileInfo>& profiles);

  // The access gate: while it says no, no Phi window is opened by any
  // path (the first profile, a Browser that needs a shell). Null: always
  // open. Outlives the controller; set before the first profile loads.
  void SetAccessGate(AccessGate* gate) { gate_ = gate; }

  // The agent tasks: the framework calls they make, and the
  // UI thread's half the agent channel reaches (agent_task_host.h).
  void SetAgentBrowsers(AgentBrowsers* browsers) {
    agent_spaces_.set_browsers(browsers);
    // The agent's reads of the user's Spaces see these windows.
    if (!agent_user_spaces_) {
      agent_user_spaces_ = MakeAgentUserSpaces();
      agent_spaces_.set_user_spaces(agent_user_spaces_.get());
    }
    // The agent's pinned tabs, over the same reads.
    if (!agent_pinned_tabs_) {
      agent_pinned_tabs_ = MakeAgentPinnedTabs(agent_user_spaces_.get());
      agent_spaces_.set_pinned_tabs(agent_pinned_tabs_.get());
    }
  }
  AgentTaskHost* agent_tasks() { return &agent_spaces_; }
  // The settings changed: "Allow agents to
  // operate your Spaces" may have, and with it the agents' debugging scope.
  void AgentSettingsChanged() { agent_spaces_.RefreshScope(); }
  // agentSpace.spaces.openTab and activate, and
  // the spaceId path of the tab group and split verbs: their
  // framework calls and the switch; null: they are refused.
  void SetUserSpaceTabs(UserSpaceTabs* tabs) {
    user_space_open_.set_tabs(tabs);
    agent_spaces_.set_user_space_tabs(tabs);
  }
  // UserSpaceWindows (agent_user_space_open.h; linux_shell_user_space.cc).
  SpaceKind KindOfSpace(const std::string& space_id) const override;
  int64_t UserSpaceBrowser(const std::string& space_id,
                           std::optional<int64_t> window) const override;
  void OpenUserSpaceBrowser(const std::string& space_id,
                            bool activate,
                            Opened done) override;
  bool HasUserWindow() const override;
  void ActivateUserSpace(const std::string& space_id) override;
  // Shows the user Space `space_id` in a normal Phi window and answers with
  // its Browser, or with 0 when none comes (Mac SpaceManager
  // .openWindow(forSpaceId:activate: true), SpaceManager.swift:6151-6187;
  // the Archived Tabs restore asks it, TabArchiveCoordinator.swift:524-529).
  // A Space that has a Browser: the Phi window holding it switches to it and
  // is raised when it is not the focused one; otherwise the Phi window used
  // last switches to it (OpenUserSpaceBrowser). `done` once, from a later
  // task. No deadline (Mac has none).
  void ActivateUserSpaceBrowser(const std::string& space_id,
                                std::function<void(int64_t browser)> done);
  // The DevTools calls the agent's pages are recoloured through
  // (agent_page_theme.h); null: none are. Outlives the controller, or
  // is reset to null first.
  void SetAgentPageDevTools(AgentDevTools* devtools);
  // Agent Autoview's preference and master switch. Unset: the
  // row is grey and the rule never runs.
  void SetAgentAutoview(AgentAutoviewSettings* settings) {
    autoview_settings_ = settings;
  }
  // "Agent access request": asked in the window AgentHostShell
  // names when an agent connects while the switch is off.
  AgentAccessUi* agent_access() { return &agent_access_; }

  // The onboarding window: a second kind of shell. Its page and
  // close events are its own; behind the access gate the Browser Chromium
  // makes at start-up is held in it, never presented (Mac: the dangling
  // window, SpaceSessionControllersManager.swift:121-131; Windows: the held
  // shell, phi_coordinator.cc:2425-2440). Null: none. Outlives the
  // controller; before the first profile loads.
  void SetOnboarding(OnboardingWindow* window) { onboarding_ = window; }
  // The settings window: another kind of shell, opened by Ctrl+,
  // and the app menu's Settings row while the access gate is open. Its page,
  // close and key events are its own; it closes when the last Phi window
  // does. Null: none. Outlives the controller.
  void SetSettings(SettingsWindow* window) { settings_ = window; }
  // The framework's shell host (its PostTaskFromAnyThread reaches the UI
  // thread from the data core's pump thread).
  phi_framework::PhiLinuxShellHost* shell_host() const { return host_; }
  // The About window: another small kind of shell,
  // opened by the app menu's About Phi row, with no access gate (Mac
  // validates About as allowed when the browser cannot be used,
  // AppController+Menu.swift:3979-3982). Its page, close and key events are
  // its own; it closes when the last Phi window does. Null: none. Outlives
  // the controller.
  void SetAbout(AboutWindow* window) { about_ = window; }
  // Opens (or raises) the About window.
  void OpenAbout();
  // "New tab behavior" is Omnibox (Mac openNewTabPageOnCmdT false): a new
  // tab request opens the input panel centred instead of a tab, and an
  // emptied window opens it over its placeholder.
  void SetNewTabOpensOmnibox(bool omnibox) { new_tab_opens_omnibox_ = omnibox; }
  // "Double-click to close tabs" is on (Mac PhiPreferences
  // doubleClickToCloseTabs): a double click on a normal tab's row, with none
  // of Ctrl, Shift, Alt, Meta held, closes it the way its close button does
  // (Mac Tab.swift:753-762). The page reports the click; this is the rule.
  void SetDoubleClickClosesTabs(bool on) { double_click_closes_tabs_ = on; }
  bool DoubleClickClosesTabs() const { return double_click_closes_tabs_; }
  // "Group tabs opened from links" is on (Mac PhiPreferences
  // groupTabsOpenedFromLinks): OnUserOpenedLinkTab applies the rule.
  void SetGroupTabsOpenedFromLinks(bool on) { group_tabs_from_links_ = on; }
  bool GroupTabsOpenedFromLinks() const { return group_tabs_from_links_; }
  // "Restore last session" (Mac SessionRestorePreference,
  // default on). Off: the start reads no record, so its first window is a new
  // one on the Space last switched to and nothing of the previous run is
  // reattached (Mac claims by profile only with the switch on,
  // SpaceManager.swift:2833-2841); the record is still written. Read when the
  // record is loaded, so set before the first profile loads.
  void SetRestoreLastSession(bool on) { restore_enabled_ = on; }
  bool RestoreLastSession() const { return restore_enabled_; }
  // The user opened `tab` from a link of `opener` on purpose
  // (PhiFrameworkDelegate:: OnUserOpenedLinkTab, one posted task after the
  // insert's OnWindowChanged): a link of a pinned or bookmark tab is placed
  // (LinkTabPlacement), and with the setting on the tab is grouped
  // (Mac BrowserState.swift:3783-3897). Only the presented
  // instance's tabs are known; never grouped in an agent Space.
  void OnUserOpenedLinkTab(int64_t window_id,
                           int32_t tab,
                           int32_t opener,
                           const std::string& search_terms);
  // "Show open tab indicators" and "Show unloaded tab indicators" (Mac
  // PhiPreferences showOpenTabIndicators, showUnloadedTabIndicators): the
  // pages draw them; every Phi window is told when a value changes, a window
  // opened later has them in its first state.
  void SetTabIndicators(bool open, bool unloaded);
  // The stored "Bottom Buttons" values: `shown` now,
  // and `store` called with the user's choice from the empty area's menu.
  // Every Phi window's page is told when they change; a window opened later
  // has them in its first state. Unset: both buttons, nothing is stored.
  void SetFooterButtons(const FooterButtons& shown,
                        std::function<void(const FooterButtons&)> store);
  // Whether the windows show a signed-in account:
  // the footer's feedback button and its "Bottom Buttons" row follow it,
  // and a change drops the feedback form's kept text.
  void SetSignedIn(bool signed_in);
  // The signed-in account's picture on every window's avatar button:
  // an image's bytes, served to the pages as
  // /avatar/<n>.png under a new number each time, or "" for the
  // placeholder.
  void SetAccountPicture(const std::string& image);
  // The feedback form: its account, logs and queue; Chromium's request
  // for it (shown in the Phi window the user is looking at); the logs'
  // answer.
  void SetFeedbackPort(FeedbackPort* port) { feedback_.SetPort(port); }
  void ShowFeedbackForm();
  void OnFeedbackSystemLogs(int request_id, const std::string& text) {
    feedback_.OnSystemLogs(request_id, text);
  }
  // The feedback upload gave up queued reports (Windows
  // phi_account_feedback.cc:24-50): the notice, staying until
  // dismissed, in the active Phi window. With none active it is held for
  // this process and shown once in the next Phi window that is shown and
  // activated, where the local store's notice is (ShowStoreNotice); false
  // then.
  bool ShowFeedbackGivenUpNotice();
  // Runs `task` on the UI thread after at least `delay_ms` (the host's
  // PostTask: it may never run when the browser shuts down).
  void PostClosure(int delay_ms, std::function<void()> task);
  // Auto Archive: every live Space Browser of the Phi
  // windows, and one of them (nullopt for a Browser of no Space instance),
  // as client/auto_archive.h judges them. client/linux_shell_auto_archive.cc.
  std::vector<AutoArchiveWindow> AutoArchiveWindows();
  std::optional<AutoArchiveWindow> AutoArchiveWindowOf(int64_t browser);
  // The Phi window that holds the Browser `browser`, 0 for none (the
  // archiver's notice).
  phi_framework::ShellId AutoArchiveShellOf(int64_t browser);
  // The dialog the tab `tab` of the Browser `browser` shows (the host's
  // TabDialogState, rule 61): the archiver waits on while it is the leave
  // dialog.
  int32_t AutoArchiveTabDialog(int64_t browser, int32_t tab);
  // The tab the Archived Tabs restore's pages go before in the Browser
  // `browser` (NewTabAnchor: the first normal tab while new tabs open at the
  // top, else 0; Mac TabArchiveCoordinator.swift:543-545).
  int32_t ArchiveRestoreNewTabAnchor(int64_t browser);
  // The quit has started and no page has taken it back yet (QuitNow).
  bool quitting() const { return quitting_; }
  // "Keep pinned tabs loaded" (Mac PhiPreferences keepPinnedTabsLoaded,
  // default true): the opened pinned tabs of every Phi window are marked or
  // unmarked at once.
  void SetKeepPinnedTabsLoaded(bool on) {
    pinned_bookmarks_.SetKeepPinnedTabsLoaded(on);
  }
  bool KeepsPinnedTabsLoaded() const {
    return pinned_bookmarks_.KeepsPinnedTabsLoaded();
  }
  // "Show operated pages exactly as rendered" (Mac
  // PhiPreferences.swift:606-623): while on, no agent task's page is
  // recoloured, the fog draws nothing and the pill starts minimised; a
  // change applies at once to every task and window.
  void SetUnstyledOperatingPage(bool on);
  bool UnstyledOperatingPage() const { return unstyled_operating_page_; }
  // The drive table (agent_drive_table.h): a
  // shown tab of the user's own Space it holds wears the mask and the pill,
  // whose buttons go to it. The controller takes its change notice. Null:
  // nothing is drawn. Outlives the controller, or is reset to null first.
  void SetAgentDrives(AgentDriveTable* drives);
  // "Open new tabs" (Mac PhiPreferences newTabsAtTop, default false:
  // PhiPreferences.swift:140, :185-186): where the
  // shell pages draw the New Tab row and where a new tab the user opens goes
  // (OpenUserNewTab). Every Phi window is told when it changes; existing tabs
  // do not move (Mac States/TabOrder/README.md:268-271).
  void SetNewTabsAtTop(bool at_top);
  bool NewTabsAtTop() const { return base_state_.new_tabs_at_top; }
  // The layout mode (Mac LayoutMode, PhiPreferences.swift:30-33):
  // every shell page is told it as the slice `layout_mode` when it changes,
  // and a page that comes up later in its full state. The page draws the
  // web header from it and measures the content area again; nothing here
  // computes a rectangle. Performance until it is set.
  void SetLayoutMode(LayoutMode mode);
  LayoutMode layout_mode() const { return base_state_.layout_mode; }
  // "Always Show URL Path" (Mac PhiPreferences alwaysShowURLPath,
  // default false): every Phi window is told it as the slice
  // `always_show_url_path` when it changes and in its full state while it is
  // on; the Balanced bar's text follows it. Only the Balanced bar reads it
  // (Mac WebContentAddressBar.swift:75-81).
  void SetAlwaysShowUrlPath(bool always);
  bool always_show_url_path() const { return base_state_.always_show_url_path; }
  // Where the bar's menu row stores a chosen value: `store` is the owner's
  // one entry (it stores the preference and calls SetAlwaysShowUrlPath).
  // Unset: a choice does nothing.
  void SetAlwaysShowUrlPathStore(std::function<void(bool)> store);
  // The one caller of that callback.
  void ApplyAlwaysShowUrlPath(bool always);
  // Where a menu row or Ctrl+Shift+L stores a chosen mode: `store` is
  // the owner's one entry (it stores the preference, calls SetLayoutMode for
  // every window and refreshes the settings window, as a Settings card
  // does). Unset: a choice does nothing.
  void SetLayoutModeStore(std::function<void(LayoutMode)> store);
  // The one caller of that callback.
  void ApplyLayoutChoice(LayoutMode mode);
  bool ShowsOpenTabIndicators() const {
    return base_state_.tab_indicators.open;
  }
  bool ShowsUnloadedTabIndicators() const {
    return base_state_.tab_indicators.unloaded;
  }
  // The stored popup mode of the agents' notification cards:
  // `muted` now, and `store` called with the user's choice from the card's
  // menu. Unset: "popup", and nothing is stored.
  void SetNotificationMute(bool muted, std::function<void(bool)> store) {
    agent_spaces_.SetNotificationMute(muted, std::move(store));
  }
  // Whether the sidebar is hidden (Mac's one value for every
  // window, PhiPreferences.swift:368-375): `hidden` is the stored value a
  // window opened from now on starts in (Mac reads it when a window is made,
  // ShellSplitViewController.swift:493-510); `store` is called with a normal
  // window's new value at each toggle. Windows already open keep theirs.
  void SetSidebarHidden(bool hidden, std::function<void(bool)> store);
  bool sidebar_hidden() const { return base_state_.sidebar_hidden; }
  // The "Do not ask again" of the close-Incognito-Space confirmation (Mac
  // PhiPreferences suppressCloseIncognitoSpaceWarning, PhiPreferences.swift:
  // 175, :241): `suppressed` is read when the question would be asked,
  // `suppress` called when "Close" is pressed with the box on. Unset: it
  // always asks and stores nothing.
  void SetCloseIncognitoWarning(std::function<bool()> suppressed,
                                std::function<void()> suppress) {
    close_incognito_suppressed_ = std::move(suppressed);
    suppress_close_incognito_ = std::move(suppress);
  }
  // Opens `url` in a new foreground tab of the current Space of the normal
  // Phi window used last and raises that window (the About window's links);
  // with only incognito windows open, in a new normal window
  // (OpenNormalWindowWith); nothing without a window.
  void OpenTabInLastWindow(const std::string& url);
  // A settings data link of `profile_id`: `url` in a new
  // tab of a Browser of that profile, never another's, in the Phi window used
  // last, which is raised and, when the Space it shows is of another profile,
  // switched to one of this profile; with only incognito windows open, in a
  // new normal window on a Space of the profile.
  // Nothing without a window or a Space of the profile. (Mac takes the
  // profile's last active Browser or makes one, chrome_pages.cc:476-496; the
  // client does not track that across windows.)
  void OpenProfilePage(const std::string& profile_id, const std::string& url);
  // A silent Space URL rule matched a navigation of the Browser
  // `source_window` and the framework cancelled it (OnRouteURLToSpace,
  // phi_framework_api.h:377-384). From a task: the Phi window of that Browser
  // switches to `space_id` and `url` opens there as a foreground tab by the
  // bypassing open, once the Space's Browser is there (Mac routeAskedURL,
  // SpaceManager.swift:8018-8162).
  void RouteUrlToSpace(const std::string& space_id,
                       const std::string& url,
                       int64_t source_window);
  // A URL rule marked "ask every time" matched a navigation of the Browser
  // `source_window` and the framework cancelled it (OnAskSpaceForURL,
  // phi_framework_api.h:364-375). From a task, as Mac's presentChooser
  // (PhiChromiumCoordinator.swift:2113-2279): the Space chooser in that
  // Browser's Phi window, or straight to `rule_target` when the Browser is
  // gone, or kept in its Space when its window shows another. One chooser
  // per window; a further ask of the same Browser waits for it.
  void AskSpaceForUrl(const std::string& url,
                      const std::string& rule_target,
                      int64_t source_window,
                      bool source_is_new_tab);
  // The framework routed a navigation typed into the new tab of the Browser
  // `window` straight to another Browser (OnRefreshNewTab,
  // phi_framework_api.h:386-390): from a task, that new tab is reset to a
  // clean New Tab page when it is still a stranded one (Mac
  // refreshActiveNewTab, SpaceManager.swift:8278-8292).
  void RefreshNewTab(int64_t window);
  // The profile the settings window's profile rows act on: that of the
  // current Space of the Phi window used last, else "Default" (Chromium's
  // first profile directory). One profile for now (Mac shows the sole
  // profile inside General, GeneralSettingView.swift:610-650).
  std::string ProfileForSettings() const;
  // The Space holding the default role, for the Spaces pane (Mac
  // currentDefaultSpaceId).
  std::string DefaultSpaceForSettings() const { return DefaultSpaceId(); }
  // The Shortcuts pane's groups: the shortcut table's keys and the listed
  // Spaces' names (stored Spaces, then Incognito ones).
  std::vector<SettingsShortcutGroup> ShortcutGroupsForSettings() const;
  // The Spaces pane's icon and colour: the strip's own
  // SetSpaceIcon / SetSpaceTheme with their rules (private members).
  void SetSpaceIconForSettings(const std::string& space_id,
                               const std::string& icon) {
    SetSpaceIcon(space_id, icon);
  }
  void SetSpaceThemeForSettings(const std::string& space_id,
                                const std::string& theme) {
    SetSpaceTheme(space_id, theme);
  }
  // The settings window's rename of a Space: the strip
  // dialog's own rule.
  void RenameSpaceForSettings(const std::string& space_id,
                              const std::string& name) {
    RenameSpace(space_id, name);
  }
  // The settings window's delete of a Space: the strip's
  // Delete after the client's own rule. Only a stored Space goes (not an
  // Incognito or agent Space, not an unknown id); the last one stays.
  void DeleteSpaceForSettings(const std::string& space_id) {
    if (space_model_.FindStored(space_id)) {
      DeleteSpace(space_id);  // Refuses the last stored Space itself.
    }
  }
  // The host duties of "Use your account's data"
  // after the account check: (c) the Spaces loaded, (d) no agent task
  // of a Profile in |removed_profiles|, (e) default-space stored on a
  // Profile that stays, (f) every other stored Space's windows retreat to
  // default-space, its Browsers close without beforeunload and its parked
  // windows go; no row is deleted. The refusal's wire word ("unknown",
  // "agent_running", "default_space", "windows_stayed"), nullopt when met.
  std::optional<std::string> TakeSpacesOffForReplace(
      const std::vector<std::string>& removed_profiles);
  // The settings window's change of a Space's profile
  // (Mac SpacesSettingsView.swift:832-848 -> SpaceManager.changeProfile):
  // ChangeProfileRefusal without its window condition, and only a stored
  // Space. A Phi window that shows the Space's Browser: the strip's change,
  // from the most recently used such window. Else the store changes, the
  // hidden Browsers of the Space close and their tabs wait for the next
  // Browser of the Space in the new profile (Mac SpaceManager.swift:
  // 7327-7349, 8506-8516).
  void ChangeSpaceProfileForSettings(const std::string& space_id,
                                     const std::string& profile_id);
  // The settings window's new Space (Mac
  // CreateSpacePanel.swift:428-444, :462-476): the strip's own creation (its
  // rules, its place after the window's current Space, that window going to
  // it, the Space taken back when it cannot show it) from the Phi window used
  // last. False when nothing was made, also when there is no normal Phi
  // window.
  bool CreateSpaceForSettings(const std::string& name,
                              const std::string& profile,
                              const std::string& icon,
                              const std::string& theme,
                              const std::string& color);
  // The settings window's "Pinned tab scope" (Mac
  // SpacesSettingsView.swift:479-531): the store's scope (Profile without a
  // store), and the user's confirmed change of it. The preferred owner is the
  // stored Space the normal Phi window used last shows, else
  // `selected_space_id` (the pane's selection) when it is a stored Space,
  // else none (Mac PhiChromiumCoordinator.swift:1144-1151), with that
  // Space's profile. The profile list is written into the store first (Mac
  // ProfileManager.swift:144-155); after a change every Phi window's pinned
  // area and tab list are worked out again.
  PinnedTabScope PinScopeForSettings() const;
  PinScopeChange ChangePinScopeForSettings(
      PinnedTabScope scope,
      const std::string& selected_space_id);
  // The settings window's URL rules editor: the store's
  // rules (none without an open store), and one Save's writes; once they
  // landed the routing table is pushed again at once, so that a new rule
  // works without a restart (Mac applyRuleEdits, SpaceURLRulesEditor.swift:
  // 317-318). False when there is no store or it refused: nothing pushed.
  std::vector<UrlRule> UrlRulesForSettings() const;
  bool ApplyUrlRuleEditsForSettings(const std::vector<UrlRuleEdit>& upserts,
                                    const std::vector<std::string>& deleted);
  // The Spaces as the client keeps them, in list order.
  const std::vector<SpaceInfo>& spaces() const { return space_model_.spaces(); }
  // The Browser the embedded sign-in runs in was asked for with `token`
  // (RequestBrowser, off the record): it goes to the onboarding window and is
  // presented there, over the area the page reported (SetLoginArea), once
  // its active tab has committed a web page.
  void ExpectLoginBrowser(uint64_t token) {
    if (login_token_ != 0 && login_token_ != token) {
      forgotten_tokens_.insert(login_token_);  // A retry: the old one is off.
    }
    login_token_ = token;
  }
  // The sign-in ended (cancelled, failed, finished, or the user chose guest)
  // before its Browser arrived: that Browser, when it comes, is closed and
  // never shown. Nothing when no sign-in Browser is awaited.
  void ForgetLoginBrowser();
  // The auth callback was taken: the sign-in Browser is hidden, from a task,
  // before the framework loads a new tab page into its only tab
  // (phi_auth_callback_navigation_throttle.cc:44-69), and the signing-in
  // page's waiting state shows until the sign-in ends and closes it, as Mac's
  // waiting view stays until then (LoginViewController.swift:147-170,
  // :569-584). Nothing without a sign-in Browser.
  void HideLoginBrowser();
  // Closes a Browser of a forgotten sign-in that found no shell to be held
  // in (no onboarding window, no Phi window). It is called from a task, only
  // while the Browser still exists (shared ABI rule 2: no Browser is closed
  // inside OnBrowserWindowCreated). Set by the delegate.
  void SetStrayCloser(std::function<void(int64_t)> closer) {
    stray_closer_ = std::move(closer);
  }
  // Reader View: what it needs of the framework, set by the
  // delegate: the extension broadcast (PhiFramework::BroadcastToExtensions;
  // false: nobody received it), a monotonic clock in milliseconds (the open
  // requests' age) and the close of a Browser
  // (PhiFramework::CloseBrowserWindow). Unset: nothing is broadcast, the
  // clock is the process's steady clock, nothing is closed.
  void SetReaderPorts(
      std::function<bool(const std::string&, const std::string&)> broadcast,
      std::function<int64_t()> monotonic_ms,
      std::function<void(int64_t)> close_browser) {
    reader_broadcast_ = std::move(broadcast);
    reader_now_ = std::move(monotonic_ms);
    reader_close_ = std::move(close_browser);
  }
  // Mirage's reader.state report (the reader channel's listener).
  void OnReaderState(const std::string& payload_json);
  // The address bar's Reader View button: Chromium's
  // verdict (PhiFrameworkDelegate::OnTabDistillable) and Mirage's
  // reader.offerable report (the reader channel's listener).
  void OnTabDistillable(int64_t window_id, int32_t tab, bool distillable);
  void OnReaderOfferable(const std::string& payload_json);
  const ReaderOffer& reader_offer() const { return *reader_offer_; }
  // The shared ABI announced a Reader panel Browser (OnBrowserWindowCreated,
  // WindowKind::kReaderPanel) for `origin_tab` of `origin_window`.
  void OnReaderPanelCreated(int64_t panel,
                            int64_t origin_window,
                            int32_t origin_tab);
  // The page's own menu row "Open in reading mode" (the framework's
  // OnOpenReaderView) for session tab `tab_id` of Browser
  // `window_id`: enters Reader View for it; nothing for a tab the presented
  // instance does not hold.
  void OpenReaderViewFromPage(int64_t window_id, int64_t tab_id);
  // The framework's OnOpenLinkAsSplitFromSurface (phi_framework_api.h):
  // "Open Link in Split View" on a link in the page of `surface_window`'s
  // tab `surface_tab`. A Reader panel's reader page pairs with the link in
  // its origin's Browser (ReaderView::OpenLinkAsSplit); any other
  // surface: nothing.
  void OpenLinkAsSplitFromSurface(int64_t surface_window,
                                  int64_t surface_tab,
                                  const std::string& url);
  const ReaderView& reader_view() const { return *reader_view_; }
  // Peek: the shared ABI announced a Peek Browser
  // (OnBrowserWindowCreated, WindowKind::kPeek) for `opener_tab` of
  // `opener_window`; `off_the_record` as announced. Inside that callback.
  void OnPeekCreated(int64_t peek,
                     int64_t opener_window,
                     int32_t opener_tab,
                     bool off_the_record);
  // How a Peek Browser is closed (PhiFramework::CloseBrowserWindow), set by
  // the delegate. Unset: nothing is closed.
  void SetPeekCloser(std::function<void(int64_t)> closer) {
    peek_close_ = std::move(closer);
  }
  const Peek& peek() const { return *peek_; }
  // The Peek switch and the card's size, at start and after every change of
  // a setting (Peek::SetEnabled, SetSize).
  void SetPeekSettings(bool enabled, PeekSize size);
  // The sign-in Browser, 0 for none; set when it is attached.
  int64_t login_browser() const { return login_browser_; }
  // Whether the sign-in Browser is on screen over the sign-in area: from its
  // present until HideLoginBrowser or its close.
  bool login_browser_shown() const {
    return login_browser_ != 0 && login_view_ == LoginView::kShown;
  }
  // Tells a listener the sign-in Browser is ready for a page.
  class LoginBrowserListener {
   public:
    virtual ~LoginBrowserListener() = default;
    // The sign-in Browser `window_id` is in the onboarding window and has
    // its tab: the sign-in page may be loaded into it. It is presented once
    // a web page has committed in it.
    virtual void OnLoginBrowserReady(int64_t window_id) = 0;
    // It was presented: the identity page is what the sign-in area shows
    // (the waiting state is not).
    virtual void OnLoginBrowserShown(int64_t window_id) = 0;
    // It is gone (closed, or its window died).
    virtual void OnLoginBrowserClosed(int64_t window_id) = 0;
    // The sign-in Browser asked for a new tab or window to `url` (http or
    // https): the system's browser opens it.
    virtual void OpenLoginLink(const std::string& url) = 0;
  };
  void SetLoginBrowserListener(LoginBrowserListener* listener) {
    login_listener_ = listener;
  }

  // The fresh sign-in's window:
  // the identity page of a sign-in asked for while signed in is shown in a
  // Phi window of its own that holds only its Browser. Its slot is not the
  // onboarding's (ExpectLoginBrowser): neither takes the other's Browser.
  // The window is in no list of Phi windows: no Space, no state for its
  // page, no session restore record, not counted as the last Phi window.
  // It is shown only once the Browser's active tab has committed a web page
  // and closes, from a task, at the callback (HideLoginBrowser).
  class SignInWindowListener {
   public:
    virtual ~SignInWindowListener() = default;
    // The Browser `window_id` has its tab, from a task: load the page.
    virtual void OnSignInWindowReady(int64_t window_id) = 0;
    // The user closed the window (its close button), or the last Phi window
    // went: the window closes from a task.
    virtual void OnSignInWindowClosedByUser() = 0;
    // The Browser is gone (closed, or it could not be given a window).
    virtual void OnSignInWindowBrowserGone() = 0;
  };
  void SetSignInWindowListener(SignInWindowListener* listener) {
    sign_in_listener_ = listener;
  }
  // The fresh sign-in's Browser was asked for with `token` (off the record);
  // a token asked for before and not come yet is forgotten.
  void ExpectSignInWindowBrowser(uint64_t token);
  // Ends the window: a Browser still on its way is forgotten (closed when it
  // comes), an open window is closed from a task. Nothing when there is none.
  void CloseSignInWindow();
  // The fresh sign-in's open window, 0 for none.
  phi_framework::ShellId sign_in_shell() const { return sign_in_.shell; }
  // Where the onboarding window places the sign-in Browser (the page's own
  // report, DIPs in the window's client area).
  void SetLoginArea(const ContentRect& area);
  // True for a Browser held in the onboarding window (the start-up one and
  // any other that came behind the gate), not the sign-in Browser.
  bool IsParked(int64_t window_id) const {
    return parked_.count(window_id) != 0;
  }

  // Access was granted: opens the default Phi window when none is open (the
  // window's Browser is requested in the default Space's profile). Before any
  // profile is loaded it does nothing; the first profile then opens the
  // window the normal way.
  void OpenPhiWindow();

  // Quit: the user's close of every window. While the quit confirmation is
  // up it does nothing: that dialog answers it (Mac
  // phi_app_controller_mac.mm:1234-1240).
  void RequestQuit();

  // Whether the Browser `window_id` is held by a window of this controller.
  bool OwnsInstance(int64_t window_id) const {
    return instance_shell_.count(window_id) != 0;
  }

  // Closes every Phi window and the Browsers in them, forced (sign-out;
  // Mac SpaceSessionControllersManager.closeAllWindows). The controller keeps
  // no window afterwards; OpenPhiWindow opens a fresh one.
  void CloseAllWindows();
  // Runs `done` from a posted task once every Browser the last
  // CloseAllWindows closed is gone (OnBrowserWindowClosing), at once (from a
  // task) when none is left. One wait at a time; a new one replaces it.
  void AfterClosedBrowsersGone(std::function<void()> done);

  // The shared ABI's browser callbacks, forwarded by ClientDelegate with the
  // window id and kind (WindowCreation) they carry.
  // `request_token` is WindowCreation::request_token (0: not requested by
  // us), `profile_id` its profile basename, `off_the_record`
  // WindowCreation::incognito.
  void OnBrowserWindowCreated(int64_t window_id,
                              phi_framework::WindowKind kind,
                              uint64_t request_token = 0,
                              const char* profile_id = "",
                              bool off_the_record = false);
  void OnHostedWindowShow(int64_t window_id, bool activate, bool* handled);
  // Chromium's fullscreen state of an instance changed (the shared
  // ABI's callback). Whether a tab is fullscreen comes with the frame state.
  void OnHostedWindowFullscreen(int64_t window_id,
                                bool fullscreen,
                                bool* handled);
  void OnBrowserWindowClosing(int64_t window_id);
  // The framework's history calls the History tabs' pages query through
  // (history_page.h); null: none. Not owned, outlives the controller or is
  // reset first. Set before a History tab shows its page.
  void SetHistoryBackend(HistoryBackend* backend);
  // PhiFrameworkDelegate::OnHistoryReply and OnHistoryChanged.
  void OnHistoryReply(int64_t request_id, int status, const char* payload);
  void OnHistoryChanged(const char* profile_id, int change);
  // The profiles' content blocking as the client knows it
  // (content_blocking.h); it asks nothing until somebody asks it.
  ContentBlocking* content_blocking() { return &content_blocking_; }
  // The framework's content blocking calls; null: none, every request fails.
  // Not owned, outlives the controller or is reset first.
  void SetContentBlockingBackend(ContentBlockingBackend* backend);
  // PhiFrameworkDelegate::OnContentBlockingReply and OnContentBlockingChanged.
  void OnContentBlockingReply(int64_t request_id,
                              bool success,
                              const char* payload);
  void OnContentBlockingChanged(const char* profile_id);
  // What the History tabs' Archived Tabs pages read (archive_pages.h); null:
  // none. Not owned, outlives the controller or is reset first.
  void SetArchiveSource(ArchivePagesPort* source);
  // The account's archive store changed (a write, a close that settled,
  // another account): the History pages are told.
  void OnArchivesChanged();
  // A Space instance entered or left placeholder mode (its last tab closed
  // and the window survived; a new tab ends it).
  void OnPlaceholderModeChanged(int64_t window_id, bool entered);
  // A window's tabs or navigation state changed (PhiFrameworkDelegate::
  // OnWindowChanged). Only a presented instance's window is read; `snapshot`
  // is copied before this returns.
  void OnWindowChanged(const phi_framework::WindowSnapshotView& snapshot,
                       phi_framework::WindowChangeReason reason);
  // The main frame's load progress of tab `tab_id` in `window_id`
  // (PhiFrameworkDelegate::OnTabLoadProgress, 0 to 1). The last value of each
  // tab is kept until the tab or its Browser goes; the active tab's is the
  // nav slice's `progress`.
  void OnTabLoadProgress(int64_t window_id, int64_t tab_id, double progress);
  size_t LoadProgressCountForTest() const { return load_progress_.size(); }
  // A result set of the window's address-bar query (PhiFrameworkDelegate::
  // OnOmniboxResults). Goes to the input panel when it is open and its query
  // runs in this instance; anything else is dropped. `json` is copied.
  void OnOmniboxResults(int64_t window_id, const char* json);

  // Where the shortcuts run (null: they do nothing). Lives as long as the
  // controller.
  void SetCommandHost(CommandHost* commands) { commands_ = commands; }

  // A key the instance `window_id` left unhandled (shared ABI
  // OnUnhandledPageKey). Sets `*handled` for a chord of the table.
  void OnPageKey(int64_t window_id,
                 int vk,
                 bool ctrl,
                 bool shift,
                 bool alt,
                 bool* handled);

  // The shortcuts recorded without effect, oldest first (at most the last
  // kMaxRecorded).
  const std::vector<RecordedCommand>& recorded_commands() const {
    return recorded_;
  }

  void OnShellPageReady(phi_framework::ShellId shell) override;
  void OnShellPageMessage(phi_framework::ShellId shell,
                          const char* json_utf8) override;
  void OnShellCloseRequested(phi_framework::ShellId shell) override;
  void OnShellClosed(phi_framework::ShellId shell) override;
  void OnShellCloseCancelled(phi_framework::ShellId shell) override;
  void GetShellResource(const char* path_utf8,
                        phi_framework::PhiStringSink* body,
                        bool* found) override;
  phi_framework::ShellId OnBrowserNeedsShell(int64_t window_id) override;
  void OnShellActivated(phi_framework::ShellId shell) override;
  void OnShellFrame(phi_framework::ShellId shell,
                    uint32_t state,
                    const char* button_layout_utf8) override;
  void OnShellWindowRect(phi_framework::ShellId shell,
                         int32_t x,
                         int32_t y,
                         int32_t width,
                         int32_t height,
                         bool has_position) override;
  bool OnNewTabRequest(phi_framework::ShellId shell,
                       int64_t window_id,
                       const char* url_utf8,
                       bool user_gesture) override;
  void OnBrowserCreating(int64_t window_id,
                         uint64_t request_token,
                         const char* restored_space_id,
                         int32_t restored_from,
                         bool standalone_incognito,
                         int32_t restored_closed_window_id,
                         const char* window_close_id,
                         bool is_window_close_front,
                         const char* profile_id) override;
  void OnShellKey(phi_framework::ShellId shell,
                  int64_t window_id,
                  int32_t vk,
                  uint32_t modifiers,
                  bool* handled) override;
  void OnOverlayReady(phi_framework::ShellId shell) override;
  void OnOverlayMessage(phi_framework::ShellId shell,
                        const char* json_utf8) override;
  void OnOverlayDismissed(phi_framework::ShellId shell,
                          int32_t reason) override;
  void OnOverlayOutsidePress(phi_framework::ShellId shell,
                             int32_t x,
                             int32_t y) override;

  // The overlay of the shells (shell ABI 8, 9; overlay_manager.h). `port`
  // outlives the controller; the default is the host's.
  void SetOverlayPort(OverlayPort* port) {
    overlay_ = port;
    overlay_manager_.set_port(port);
  }
  // What menus, dialogs and notices are opened with, and where their answers
  // come from.
  OverlayManager& overlay() { return overlay_manager_; }

  void OnShellDeactivated(phi_framework::ShellId shell) override;
  // Version 16 (rule 42): the visited pages changed; they are read again.
  void OnRecentVisitedPagesChanged(int64_t window_id) override;
  // Version 17 (rule 44): the downloads of the shell's profile changed: they
  // are read again for the toasts and an open downloads popup
  // (downloads_ui.h).
  void OnDownloadsChanged(phi_framework::ShellId shell) override;
  // The shared interface's OnExtensionsChanged, forwarded by the delegate:
  // every Phi window reads the extensions of the
  // instance it presents again (extensions_ui.h).
  void OnExtensionsChanged(int64_t window_id);
  // Version 20 (rule 49): the extensions menu button's box in
  // `shell`'s client area as the page last reported it, when `window_id` is
  // the presented instance and not a placeholder.
  bool ExtensionsButtonRectInShell(phi_framework::ShellId shell,
                                   int64_t window_id,
                                   int32_t* x,
                                   int32_t* y,
                                   int32_t* width,
                                   int32_t* height) override;
  // Version 18 (rule 46): the answer to the settings window's folder dialog.
  void OnFolderChosen(phi_framework::ShellId shell,
                      const char* path_utf8) override;
  // Version 24 (rule 55): the answer to the feedback form's file dialog.
  void OnFilesChosen(phi_framework::ShellId shell,
                     const char* paths_json_utf8) override {
    feedback_.OnFilesChosen(shell, paths_json_utf8);
  }
  // Version 27 (rule 58): a page panel's page is ready, or sent a message
  // (the Peek backdrop).
  void OnPagePanelReady(phi_framework::ShellId shell, int32_t panel) override;
  // Version 28 (rule 60): the downloads pages' answers and events.
  void OnProfileDownloadsReply(int64_t request_id,
                               const char* items_json,
                               const char* failed_profile_ids_json) override;
  void OnProfileDownloadEvent(const char* profile_id,
                              const char* guid,
                              int32_t event,
                              const char* item_json) override;
  void OnStoredFaviconReply(int64_t request_id,
                            const uint8_t* bgra,
                            int32_t width,
                            int32_t height) override;
  void OnShellPointerZone(phi_framework::ShellId shell, int32_t zone) override;
  void OnPagePanelMessage(phi_framework::ShellId shell,
                          int32_t panel,
                          const char* json_utf8) override;
  // Where the downloads page's file checks run (DownloadsPages): off the UI
  // thread, answering on it. Default: at once, on the calling thread.
  void SetDownloadsOffUiThread(OffUiThread off_ui) {
    downloads_off_ui_ = std::move(off_ui);
  }
  // Where the downloads are read and acted on (null: the popup lists none).
  // Outlives the controller.
  void SetDownloadsSource(DownloadsSource* source) {
    downloads_ui_.set_source(source);
  }
  // The wall clock in Unix ms, for "a download started within 5 s" (a test
  // sets its own). Default: the system clock.
  void SetClock(std::function<int64_t()> now_ms) {
    now_ms_ = std::move(now_ms);
  }

  // Shortcuts a development build adds on top of the table (the overlay
  // demo, client/demo/). The shipped library sets none. Before the first
  // shell opens: the chords are declared with the reserved keys.
  class ExtraShortcuts {
   public:
    virtual ~ExtraShortcuts() = default;
    virtual std::vector<phi_framework::PhiShellChord> Chords() = 0;
    // A chord of Chords() was pressed in `shell`; called from a later task.
    virtual void OnChord(phi_framework::ShellId shell,
                         int32_t vk,
                         uint32_t modifiers) = 0;
  };
  void SetExtraShortcuts(ExtraShortcuts* extra) { extra_ = extra; }

  // The user's shortcut overrides (shortcut_table.h), all of them: every key
  // press is answered from the defaults, these and Chromium's own table from
  // now on, and the reserved keys are declared again when they were already.
  void SetShortcutOverrides(const ShortcutOverrides& overrides);

 private:
  // AgentUrlRuleHost: the editor's store and push, and the
  // Spaces the store holds (the routing table's live targets).
  std::vector<UrlRule> AgentUrlRules() override {
    return UrlRulesForSettings();
  }
  bool IsStoredSpace(const std::string& space_id) override;
  bool WriteAgentUrlRules(const std::vector<UrlRuleEdit>& upserts,
                          const std::vector<std::string>& deleted) override {
    return ApplyUrlRuleEditsForSettings(upserts, deleted);
  }
  // AgentBookmarkHost: the store the bookmark areas read, the
  // Spaces the windows show, the default role, and the refresh a write by
  // hand makes (ShellFeatureHost::RefreshAllTabs).
  BookmarkStore* AgentBookmarkStore() override {
    return spaces_ ? spaces_->Bookmarks() : nullptr;
  }
  std::vector<SpaceInfo> AgentBookmarkSpaces() override {
    return space_model_.listed();
  }
  std::string AgentBookmarkDefaultSpace() override { return DefaultSpaceId(); }
  void AgentBookmarksChanged() override { RefreshTabsStates(); }

  // One window: a shell and everything the client keeps for it.
  struct Window {
    phi_framework::ShellId shell = 0;
    // The presented instance's tabs; state.tabs and state.nav are what was
    // last sent to the page (what actions are checked against).
    TabModel tabs;
    ShellState state;
    // The page was last told that something is open (overlay_open).
    bool overlay_open_told = false;
    // Space instances the framework attached to this shell (we answered
    // OnBrowserNeedsShell for them) and whose Browser has not closed.
    std::set<int64_t> instances;
    // The instances in placeholder mode (a subset of instances).
    std::set<int64_t> placeholder;
    // The instance this client presented, 0 for none.
    int64_t presented = 0;
    // The Space the window shows (state.current_space follows it). Written
    // and read by the switch itself; an action asks SpacesOf.
    std::string current_space;
    // The user's close of the shell is in progress (RequestShellClose).
    bool closing = false;
    // Who owns the window's fullscreen.
    WindowFullscreen fullscreen;
    // The overlay page was last told that the current Space is an Incognito
    // Space (the `shell` message).
    bool overlay_in_incognito_space = false;
    // The Space the window showed before the current one ("" for none): where
    // it retreats to when the current one is deleted.
    std::string previous_space;
    // The windowed rectangle as last reported (rule 54); none before the
    // first report. Kept in memory; the record takes it when it is written.
    std::optional<session_restore::WindowRect> rect;
    // Maximized underneath fullscreen: the maximized bit of the last
    // frame that was not fullscreen, or of a fullscreen frame that has it
    // (X11), and cleared by a fullscreen frame that has lost it (an X11
    // window manager's unmaximize). On Wayland a fullscreen frame has no
    // maximized bit. A window brought back from the record starts with the
    // entry's value.
    bool maximized_under_fullscreen = false;
    // The Spaces the window has switched away from, the latest first
    // (SpaceForProfilePage). Deleted ones stay and are skipped.
    std::vector<std::string> left_spaces;
    // The sidebar width changed since it was last written to the account's
    // defaults; `width_generation` counts the changes, so only the newest
    // 0.3 s timer writes (Mac ShellSplitViewController.swift:478, :535-550).
    bool width_dirty = false;
    uint32_t width_generation = 0;
    // The split view's colours the page sent for each Space (split_style,
    // computed from the Space the sidebar shows; "" for a window of no
    // Space), and what each Browser of the window was given
    // (SetSplitViewStyle), so an unchanged style is not pushed again.
    std::map<std::string, phi_framework::SplitViewStyle> split_styles;
    std::map<int64_t, phi_framework::SplitViewStyle> split_style_pushed;
    // The head row's Search Tabs button (Balanced).
    TabSearchButton search_tabs_button;
  };
  // A tab's move to a Space whose Browser did not exist yet: it waits for the
  // Browser (Mac moveTab runs when the target controller is registered).
  struct PendingMove {
    phi_framework::ShellId shell;
    std::string space;
    int64_t source;  // The Browser the tab is in.
    int32_t tab;
    std::string url;
    bool same_profile;
  };
  // A page that opens in a Space's Browser once it is there: a settings
  // page (OpenProfilePage) or a URL a Space URL rule routed there, which
  // opens by the bypassing call (RouteUrlToSpace).
  struct WaitingPage {
    std::string url;
    bool bypass_routing = false;
    // A routed page's source Browser: it takes the page when the parked
    // window it waits for is not rebuilt (Mac routeAskedURL's last attempt,
    // SpaceManager.swift:8176-8181). 0: the page is dropped then.
    int64_t fallback = 0;
    // History's Open in New Window (Mac phi_browser_proxy_factory.cc:
    // 155-171: the first navigation makes the window, the rest are
    // background tabs of it): OpenNewWindowPages opens this page and
    // `more_pages`. The empty braces keep the brace-initialized pages of
    // other code free of -Wmissing-field-initializers, which clang-tidy
    // calls redundant.
    bool new_window_pages = false;
    std::vector<std::string>
        more_pages{};  // NOLINT(readability-redundant-member-init)
  };
  // Where OpenInSpace put a page.
  enum class PageWay {
    kNowhere,          // The window did not switch, or no Browser is coming.
    kOpened,           // In the Space's Browser.
    kWaitsForBrowser,  // On the request for the Space's Browser.
    kWaitsForRebuild,  // On the rebuild of the Space's parked window.
  };
  struct PostedPage {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
    int64_t instance;
    WaitingPage page;
  };
  // A requested Browser not announced yet.
  struct PendingBrowser {
    phi_framework::ShellId shell;
    std::string space;
    // The pages that open in it when it is there.
    std::vector<WaitingPage> pages;
  };
  // What OnBrowserCreating said about a Browser, for its OnBrowserNeedsShell.
  struct Creation {
    uint64_t token = 0;
    std::string restored_space;
    int32_t restored_from = 0;
    // A standalone Incognito window (shell header rule 50).
    bool standalone_incognito = false;
    // The whole Phi window's close its tab restore entry was recorded under
    // ("" for none) and the Browser's profile (rule 28, version 24).
    std::string window_close_id;
    std::string profile;
  };

  // The live window of `shell`, null for a dead or unknown id. Never kept
  // across a host call.
  Window* FindWindow(phi_framework::ShellId shell);
  // The live window the instance `window_id` was attached to, or null.
  Window* WindowOfInstance(int64_t window_id);
  // Records a window for a shell the host just made; it is the most recently
  // used one.
  Window& AddWindow(phi_framework::ShellId shell,
                    const std::string& current_space,
                    WindowMode mode = WindowMode::kNormal);
  // The window is a standalone incognito window (shell header rule 50). Only
  // for a rule about that kind of window itself (it holds its one Browser and
  // closes with it); a surface that asks whether the window takes part in
  // Spaces or keeps profile data asks that by name, below.
  static bool IsIncognito(const Window& window) {
    return window.state.mode == WindowMode::kIncognito;
  }
  // What `window` presents: its mode tells a standalone incognito window;
  // else the Space of the Browser it presents (the current Space while none
  // is presented, client/window_spaces.h), as Mac's isIncognito is the
  // presented session's own (BrowserState.swift:631-636).
  Presents PresentsOf(const Window& window) const {
    if (IsIncognito(window)) {
      return Presents::kIncognitoWindow;
    }
    const std::string presented = SpacesOf(window).presented.id;
    if (IsAgentSpaceId(presented)) {
      return Presents::kAgentSpace;
    }
    return IsIncognitoSpaceId(presented) ? Presents::kIncognitoSpace
                                         : Presents::kSpace;
  }
  // The three questions of client/window_answers.h about what `window`
  // presents, answered in one place (AnswersFor).
  bool TakesPartInSpaces(const Window& window) const {
    return answers_for_(PresentsOf(window)).takes_part_in_spaces;
  }
  bool KeepsProfileData(const Window& window) const {
    return answers_for_(PresentsOf(window)).keeps_profile_data;
  }
  bool ShowsPinsAndBookmarks(const Window& window) const {
    return answers_for_(PresentsOf(window)).shows_pins_and_bookmarks;
  }
  // `window` shows an off-the-record Browser: an incognito Phi window or an
  // Incognito Space. The client's History and downloads pages are not shown
  // there (Mac WebContentViewController.swift:1928-1931).
  bool ShowsOffTheRecord(const Window& window) const {
    return IsIncognito(window) ||
           PresentsOf(window) == Presents::kIncognitoSpace;
  }
  // Forgets a window whose shell died; its record is kept (see closed_).
  void ForgetWindow(phi_framework::ShellId shell);
  // Posts the end of AfterClosedBrowsersGone's wait, if one waits.
  void PostBrowsersGone();
  // The shell the user used last, 0 when there is none.
  phi_framework::ShellId FocusedShell() const;
  // The normal Phi window the user used last (an incognito window is
  // skipped), 0 when there is none.
  phi_framework::ShellId FocusedNormalShell() const;
  // Whether a Phi window of either kind, normal or incognito, is open: the
  // one answer to "is the app still open" (Windows
  // phi_coordinator.cc:7484-7497 counts every
  // Browser). The settings and About windows close, and a Browser of
  // Chromium's own falls back to its bare window, only when it is false.
  bool AnyPhiWindowOpen() const { return !windows_.empty(); }
  // A new normal Phi window on `space_id`, whose Browser is asked for in the
  // Space's profile and opens `url` in a new tab when it comes, as Chromium
  // makes a normal Browser for a link of a profile that has no tabbed one
  // (chrome_pages.cc:312-319). Nothing behind the gate or for an unknown
  // Space. An empty `url` opens no tab; `activate` false shows the window
  // without the keyboard. The new window, 0 for
  // none.
  phi_framework::ShellId OpenNormalWindowWith(const std::string& space_id,
                                              const std::string& url,
                                              bool activate = true);

  // Posts `slices` of the window's state to its page; a dropped post (the
  // page is not ready) is not kept: OnShellPageReady sends the whole state.
  void SendState(Window& window, StateSlices slices);
  // Recomputes whether the presented instance is in placeholder mode; when
  // that differs from the state the page has, updates the state and sends
  // the placeholder slice.
  void SendPlaceholderState(phi_framework::ShellId shell);
  // Follows the presented instance with the tab model (reads its state, or
  // empties it) and sends what changed.
  void SyncTabs(phi_framework::ShellId shell);
  // Split view: each Browser of the window gets its own Space's split
  // style, once per change (Windows PushSplitViewStyle, phi_shell_window.cc:
  // 1249-1328). OnSplitStyle keeps what the page sent for the Space the
  // sidebar shows and gives it to that Space's Browser; PushSplitStyle gives
  // the presented Browser its Space's style, when the page sent one.
  void OnSplitStyle(Window& window, const phi_framework::SplitViewStyle& style);
  void PushSplitStyle(Window& window);
  void PushSplitStyleTo(Window& window,
                        int64_t browser,
                        const phi_framework::SplitViewStyle& style);
  // Sends the slices `tabs`, `nav`, `pinned` and `bookmarks` that differ
  // from what the page has, in that order. The pinned grid, the bookmark
  // section (both PinnedBookmarksUi's) and the normal list are made from the
  // same tab list in one pass; the module's upkeep runs after the
  // send.
  void SendTabsState(Window& window);
  // Which Space, and which profile, an action of `window` acts on: its
  // current Space (the sidebar's) or the Space of its presented Browser; the
  // two differ only in the middle of a switch (client/window_spaces.h). The
  // one place they are worked out; never kept across a host call.
  WindowSpaces SpacesOf(const Window& window) const {
    return phi_client::SpacesOf(space_model_, window.current_space,
                                window.presented);
  }
  // Every window's tabs, pinned and bookmark slices again, after a record
  // changed (ShellFeatureHost::RefreshAllTabs).
  void RefreshTabsStates();
  // Tells `shell`'s page when its overlay or an extension's context menu
  // opened, and when neither is open any more.
  void TellOverlayOpen(phi_framework::ShellId shell);
  // A page action on the shell's presented instance (ignored without one).
  void HandleAction(phi_framework::ShellId shell, const PageAction& action);
  // The completion of an extension's context menu (rule 49): `request` is
  // closed (ExtensionsUi::OnMenuClosed).
  static void OnExtensionMenuClosed(uint64_t request);
  // The PNG of a page URL's favicon (FaviconForUrlBgra), for GetShellResource.
  void ServePageIcon(std::string_view path,
                     phi_framework::PhiStringSink* body,
                     bool* found);
  void ServeFavicon(std::string_view path,
                    phi_framework::PhiStringSink* body,
                    bool* found);
  // The PNG of a page URL's favicon from a History panel's own Browser,
  // for GetShellResource.
  void ServeHistoryIcon(std::string_view path,
                        phi_framework::PhiStringSink* body,
                        bool* found);
  // The PNG of `url`'s favicon (FaviconForUrlBgra) in the Browser `window`
  // (0: none, nothing is served).
  void ServeUrlIcon(int64_t window,
                    const std::string& url,
                    phi_framework::PhiStringSink* body,
                    bool* found);
  // A group overview card's picture, for GetShellResource.
  void ServeThumbnail(std::string_view path,
                      phi_framework::PhiStringSink* body,
                      bool* found);

  // Both key entry points end here: maps the chord, and for one of the
  // table sets `*handled` and runs the command from a later task.
  void HandleKey(phi_framework::ShellId shell,
                 int64_t window_id,
                 int32_t vk,
                 uint32_t modifiers,
                 bool* handled);
  // The window a command acts on: `window_id`, else the lowest known
  // instance of the shell, else 0.
  int64_t TargetWindow(const Window& window, int64_t window_id) const;
  // The task HandleKey posts; frees its context. The quit chord goes to
  // QuitShortcut, every other key to RunKey.
  static void RunKeyTask(void* context);
  // The quit chord pressed in `shell` (a Phi window, the settings, the About
  // or a sign-in window), after Mac -confirmQuitIfNeeded
  // (phi_app_controller_mac.mm:1385-1428): with no Phi window it quits;
  // with the confirmation up it confirms it (PhiAlert.swift:1229-1236);
  // otherwise it opens the confirmation on `shell`, or on the Phi window
  // used last, raised, when `shell` is not a Phi window.
  void QuitShortcut(phi_framework::ShellId shell);
  // The quit itself (RequestQuit's work, with no confirmation in the way).
  void QuitNow();
  // The task the confirmation's Quit button posts.
  static void RunConfirmedQuitTask(void* context);
  // Asks the window to enter or leave fullscreen (at once), or
  // ends an instance's page fullscreen (from a later task).
  void RequestShellFullscreen(phi_framework::ShellId shell, bool enter);
  void ReleaseInstanceFullscreen(int64_t window_id);
  static void RunReleaseTask(void* context);
  // The task HandleKey posts for a chord of the extra shortcuts.
  struct PostedExtra {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
    int32_t vk;
    uint32_t modifiers;
  };
  static void RunExtraTask(void* context);
  // The task OnShellActivated posts: a modal item takes the keyboard.
  struct PostedActivated {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
  };
  static void RunActivatedTask(void* context);
  // Asks a window that left fullscreen to normal for maximized again
  // (OnShellFrame).
  struct PostedMaximizeAgain {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
  };
  static void RunMaximizeAgainTask(void* context);
  // Gives the shell page the keyboard for a field of its own (rule 24). A
  // cover that holds it (the fog, the group overview) lends it first: the
  // framework would refuse while the overlay has it.
  void FocusShellPageFor(phi_framework::ShellId shell);
  // The task RunMenuCommand posts for it, after the menu is gone.
  struct PostedShellFocus {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
  };
  static void RunShellFocusTask(void* context);
  // The notice for a local store that did not open, in the first window:
  // once per launch; and a held feedback give-up's. Called
  // where a Phi window is shown activated.
  void ShowStoreNotice(phi_framework::ShellId shell);
  // The data core's store problems (Mac DataCoreStoreProblem,
  // DataCoreSyncReport.swift:165-208): which sentence its dialog has.
  enum class StoreProblem { kMountFailed, kRefused, kRuntimeEnded };
  enum class StoreDialog { kShown, kShownBefore, kRefused };
  // The problem a source that did not open has; none for any other.
  static std::optional<StoreProblem> StoreProblemOf(StoreOpenFailure failure);
  // The data core's store-problem dialog: once
  // in a run, until Try Again. And what its Try Again runs from a posted
  // task.
  StoreDialog ShowStoreProblem(phi_framework::ShellId shell,
                               StoreProblem problem);
  void ReopenStore(phi_framework::ShellId shell);
  // The store ended without the client asking (the source's
  // OnStoreEnded, maybe from inside a call into it): posts the showing of
  // its dialog, which does nothing once the store was replaced. The dialog
  // goes to `shell`, or with 0 to the active Phi window, else any.
  void OnStoreEnded();
  void ShowStoreEnded(uint64_t generation, phi_framework::ShellId shell);
  // The user's close of the shell, if it is still alive.
  void RequestShellClose(phi_framework::ShellId shell);
  // The user closes the whole Phi window `shell` (its close button,
  // Ctrl+Shift+W): announced first (AnnounceWindowClose), then closed.
  void UserClosesWindow(phi_framework::ShellId shell);
  // Before the user's close of a whole Phi window that is not the last one
  // and not already closing, tells the framework which Space instances close
  // together and which one it presents (PhiFramework::SetWindowClose; Mac
  // shellRequestedClose, SpaceManager.swift:11383-11397), so that Undo Close
  // brings them back as one window, with the parked windows of its record
  // entry whose Space has a profile (Mac windowCloseGhosts(for:), :4676-4685).
  // The last one's close is the quit, which announces nothing, as Mac's
  // quit (SpaceManager.swift:4699-4716).
  void AnnounceWindowClose(phi_framework::ShellId shell);
  // A Browser Undo Close brings back as a member of a whole Phi window's
  // close, its Space usable: into the window the close's first arriving
  // member opened, else a new window on its Space that the next members
  // join (Mac slotForTabRestoredWindow, SpaceManager.swift:4595-4603).
  phi_framework::ShellId PlaceUndoCloseMember(int64_t window_id,
                                              const Creation& creation);
  // A member of a whole Phi window's close that has no Space to go back into
  // (`why`): no window and no Space instance of its own; held hidden in a
  // Phi window that is not closing (none: the bare window of rule 12), then
  // marked to record nothing and closed from a task, since nothing may be
  // closed inside its creation (Mac discardWindow and closeDiscardedWindow,
  // PhiChromiumCoordinator.swift:2781-2791, SpaceManager.swift:4627-4641).
  phi_framework::ShellId DiscardUndoCloseMember(int64_t window_id,
                                                const Creation& creation,
                                                const char* why);
  static void RunDiscardTask(void* context);
  // Every Space the client knows, agent and Incognito ones included, as
  // session_restore::DiscardsWindowCloseMember reads them.
  std::vector<session_restore::SpaceCandidate> KnownSpaces() const;
  // The instances of `window` registered in a Space, in id order.
  std::vector<int64_t> SpaceInstancesOf(const Window& window) const;
  // New tab: the framework's NewTab(window, "") through commands_.
  void NewTabIn(int64_t window);
  // A new tab the user opens as an ordinary one (Mac's typedNewTab and
  // typedNavigation, BrowserState.swift:5452-5457): with "Open new tabs" at
  // the bottom (Mac's default) the framework's NewTab, which appends, and no
  // placement call ("it can rewrite opener children", :5462-5465); at the top
  // OpenTab, which answers with the tab's id (the same OpenTabIn,
  // phi_framework_impl.cc:1852-1860, :2125-2133), then PlaceUserNewTab.
  void OpenUserNewTab(int64_t window, const std::string& url);
  // At the top: the tab `tab` just opened in the Browser `window` for the
  // user goes before the first tab of the window's normal list
  // (placeOrdinaryNewTabAtStart, :5504-5529); not in an agent Space. A
  // refused placement leaves it where Chromium put it.
  void PlaceUserNewTab(int64_t window, int32_t tab);
  // The same for the tab the framework has just opened for the user in
  // `window`: the active tab that is not among `before` (ShellFeatureHost).
  void PlaceUserNewTabSince(int64_t window, const std::vector<TabItem>& before);
  // Whether a user's new tab in the Browser `window` is placed: "At the top"
  // and not an agent Space.
  bool PlacesNewTabsAtTop(int64_t window);
  // The normal list of the window of `window` as the page will show it
  // (the strip less the pinned and bookmark tabs), on the strip `now`.
  std::vector<TabItem> NormalListOf(int64_t window, const TabsSnapshot& now);
  // The tab a new tab of `window` goes before: the first of the normal list
  // while PlacesNewTabsAtTop, else 0 (the end of the strip). The one rule of
  // the new-tab position: PlaceInStrip and the unpinning of a tab or split
  // use it. The first form reads the framework's strip.
  int32_t NewTabAnchor(int64_t window);
  int32_t NewTabAnchorIn(int64_t window, const TabsSnapshot& now);
  // The History page of `panel` opens a visit in its own tab (Mac
  // NativeHistoryViewController.swift:28-34): the tab's Browser navigates as
  // the address bar does, so URL rules apply; a History tab that is not the
  // active one is made active first (Navigate reaches the active tab only).
  void OpenHistoryVisitHere(int32_t panel, const std::string& url);
  // ...or in new tabs: one batch at the new-tab position, the first page
  // that opened made active (Mac BrowserState.swift:6711-6727). The indices
  // of the pages that opened.
  std::vector<int> OpenHistoryVisitsInTabs(
      int32_t panel,
      const std::vector<HistoryOpenPage>& pages);
  // ...or in a new Phi window, of the page's profile, on the window's current
  // Space when it is of that profile, else on the History tab's Browser's
  // Space (Mac NativeHistoryViewController.swift:120-123,
  // PhiChromiumCoordinator.swift:3114-3127, SpaceManager.swift:4582-4605).
  // Nothing is shown when no window opens, as Mac's call is void.
  void OpenHistoryVisitsInNewWindow(int32_t panel,
                                    const std::vector<std::string>& urls);
  // The placement itself, on the strip `now` read after the tab opened.
  void PlaceInStrip(int64_t window, int32_t tab, const TabsSnapshot& now);
  // A new tab asked for (Ctrl+T, the menu's New Tab, the sidebar's +): with
  // "New tab behavior" Omnibox the centred input panel whose submission opens
  // the tab (AddressPanelUi::OpenForNewTab), else NewTabIn (Mac newBrowserTab,
  // SpaceSessionController+Actions.swift:11-35).
  void NewTabRequested(phi_framework::ShellId shell, int64_t window);
  // Show History (Ctrl+H, the menu's Show Full History) on `browser`, a
  // Browser of `window` (Mac CommandDispatcher.swift:174-185): its History
  // tab made the active one, else a new one at the new-tab position; off the
  // record, a plain new tab, never Chromium's History command.
  void ShowHistory(const Window& window, int64_t browser);
  // Show Downloads (the "..." menu's Downloads row, the profile menu's
  // Download List and the downloads popup's footer) on `browser`, a Browser
  // of `window` (Mac CommandDispatcher.swift:186-198): its downloads tab
  // made the active one; else over a new tab, a blank page or no address
  // Chromium's command (in place over the first two, singleton_tabs.cc); else
  // a new tab at the new-tab position. Off the record, always Chromium's
  // command.
  void ShowDownloads(const Window& window, int64_t browser);
  // The task that opens it over a window that just emptied (placeholder
  // mode; Mac openOmniBoxForEmptyWindowIfConfigured, :37-63).
  static void RunEmptiedWindowPanelTask(void* context);
  // Reopen the last closed tab (IDC_RESTORE_TAB); key and page action.
  void ReopenClosedTabIn(int64_t window);
  // Selects the next or previous tab of the presented window's last sent
  // list, wrapping; nothing unless `window` is presented, not in placeholder
  // mode, with two or more tabs and exactly one active.
  void SwitchTab(phi_framework::ShellId shell,
                 int64_t window,
                 bool placeholder,
                 bool forward);
  // Switches the window to the Space: presents its instance, or
  // asks for a Browser first. Ignored for an unknown Space, the current
  // one, or a dead shell.
  // `take_focus` false: the keyboard stays where it is (Agent Autoview, which
  // changes what the window shows and nothing else).
  void SelectSpace(phi_framework::ShellId shell,
                   const std::string& space_id,
                   bool take_focus = true);
  // Ctrl+Alt+N and the "..." menu's New Incognito Space (incognito-space
  // 01a): a new Incognito Space in the Phi window `shell` (or, from a window
  // outside Spaces, the normal one used last), which switches to it. Undone
  // when its Browser cannot be asked for. Its id, "" when it was undone or
  // not made.
  std::string NewIncognitoSpace(phi_framework::ShellId shell);
  // The page's new-Space form: makes the Space in the
  // store after the window's current one, tells every window the new list,
  // switches this window to it, and answers the form with a
  // space_create_result event.
  void CreateSpace(phi_framework::ShellId shell, const PageAction& action);
  // The creation of both entries (the form above and the settings window's):
  // nullptr when made and `shell`'s window shows it, else the reason (nothing
  // is left half-made).
  const char* MakeSpace(phi_framework::ShellId shell,
                        const std::string& name,
                        const std::string& icon,
                        const std::string& theme,
                        const std::string& color,
                        const std::string& profile);
  // The Space actions behind the menus (the menus are
  // AppMenuUi and ContextMenusUi, their rows run in RunMenuCommand,
  // linux_shell_menu_commands.cc; the Space actions in linux_shell_spaces.cc
  // and linux_shell_profile_change.cc, the tab operations in
  // linux_shell_tab_actions.cc).
  // The app menu's Delete Profile row: the Profiles pane's confirmation, in
  // a dialog of the window.
  void AskDeleteProfile(phi_framework::ShellId shell,
                        const std::string& profile_id);
  // Runs what a chosen menu row decoded into (client/menu_command.h; the
  // "..." menu, AppMenuUi, and the sidebar's menus, ContextMenusUi): the one
  // place a menu's row reaches Space management, the tab operations, the key
  // table or a feature.
  void RunMenuCommand(phi_framework::ShellId shell, const MenuCommand& command);
  // Takes the bottom bar's values and tells every page when they change.
  void ShowFooterButtons(const FooterButtons& shown);
  // The "Bottom Buttons" row `row` (menu_id::kFooterProfile or
  // kFooterDownloads) was chosen.
  void ToggleFooterButton(const std::string& row);
  void CloseTabsOf(int64_t instance, const std::vector<int32_t>& tabs);
  void DuplicateTab(int64_t instance, int32_t tab);
  // "New Tab Group" on a tab's menu: the tab into a fresh group. Nothing is
  // drawn before the next snapshot (Mac BrowserState.swift:6242-6261).
  void NewTabGroupFor(int64_t instance, int32_t tab);
  // Split view: "Split with Current" (the active tab left, `tab` right;
  // or `tab` into the active pane's split right after it) and "Open
  // as Split" (`tab` left, a new tab page right) on a tab's menu. Nothing is
  // drawn before the next snapshot.
  void SplitWithCurrent(int64_t instance, int32_t tab);
  void OpenAsSplit(int64_t instance, int32_t tab);
  // "Split with New Tab": the current tab of `shell` that can take a
  // new pane beside it (or after it, as a pane of a split with room),
  // 0 when none can; and the command itself, on the presented Browser
  // `instance`.
  int32_t SplitWithNewTabAnchor(phi_framework::ShellId shell);
  // The presented Browser's active tab when it is a pinned tab in no split,
  // or the panes of the live pinned split it is in (as the tab model lists
  // them); none otherwise. They are not in the normal list, yet both commands
  // put a pane beside them once they are freed
  // (PinnedBookmarksUi::FreeForNewPane).
  std::vector<TabItem> FocusedPinnedTabs(phi_framework::ShellId shell);
  // The first tab of the window's normal list, 0 for none: where a freed
  // pinned tab or split goes (Mac movePinnedTabOut(to: 0) and
  // unpinSplitPanesIntoNormalList(insertIndex: 0), BrowserState+Split.swift:
  // 1679, :1780).
  int32_t TopOfNormalList(const Window& window) const;
  void SplitWithNewTab(phi_framework::ShellId shell, int64_t instance);
  // The split's menu rows, on the split `tab` is a pane of when the row
  // runs; nothing when it is in none by then.
  const TabSplit* SplitOfTab(int64_t instance, int32_t tab);
  void DuplicateSplit(int64_t instance, int32_t tab);
  void ReverseSplitOf(int64_t instance, int32_t tab);
  void ConvertSplitOf(int64_t instance, int32_t tab);
  void RemoveSplitOf(int64_t instance, int32_t tab);
  // The focused pane of the split `tab` is a pane of one slot back (`step`
  // -1) or forward (1), if it can move so (Mac movePaneBackward /
  // movePaneForward, Tab+Sidebar.swift:1186-1203).
  void MoveFocusedPaneOf(int64_t instance, int32_t tab, int step);
  // A split segment's close button with Alt: `tab` out of its split, the
  // others stay split; a pair ends (Mac removeTabFromSplit,
  // BrowserState+Split.swift:1111-1122).
  void TakePaneOutOfSplit(int64_t instance, int32_t tab);
  // Add to Group / Move to Group, Move to New Group, Remove from Group (Mac
  // Tab+Sidebar.swift:1050-1110).
  void AddTabToGroupFor(int64_t instance,
                        int32_t tab,
                        const std::string& group);
  void MoveTabToNewGroupFor(int64_t instance, int32_t tab);
  void RemoveTabFromGroupFor(int64_t instance, int32_t tab);
  // The tab group header's requests, on the Browser `instance`. Each
  // is dropped for a group the window no longer lists, calls the interface
  // and draws nothing: the next snapshot says what happened (Mac
  // BrowserState.swift:6242-6261).
  void SetGroupCollapsed(int64_t instance,
                         const std::string& group,
                         bool collapsed);
  void ToggleGroupCollapsed(int64_t instance, const std::string& group);
  void CloseGroup(int64_t instance, const std::string& group);
  void SetGroupColor(int64_t instance,
                     const std::string& group,
                     const std::string& color);
  void UngroupGroup(int64_t instance, const std::string& group);
  // A new tab page, foreground, as the group's last member (Mac
  // TabGroupsProxy::CreateTabInGroup).
  void NewTabInGroup(int64_t instance, const std::string& group);
  // The just opened tab `tab` becomes the first member of `group` (what
  // is typed over the group's overview).
  void PutTabFirstInGroup(int64_t instance,
                          const std::string& group,
                          int32_t tab);
  // The Rename Group dialog; Save sends the field's text as it is.
  void AskRenameGroup(phi_framework::ShellId shell,
                      int64_t instance,
                      const std::string& group);
  const TabGroup* FindGroup(int64_t instance, const std::string& group);
  // Whether every tab of the Browser's strip is a member of `group`.
  bool GroupHoldsEveryTab(int64_t instance, const std::string& group);
  void MoveTabToSpace(phi_framework::ShellId shell,
                      int32_t tab,
                      const std::string& target);
  bool MoveTabNow(int64_t source,
                  int32_t tab,
                  const std::string& url,
                  bool same_profile,
                  int64_t destination);
  // Unloads `tab` of `browser` (Linux only, issue #7): an unloaded tab of
  // the same page stands at its place (its group too), the loaded one is
  // closed. Nothing for the active tab, an unloaded or sounding one, a
  // split pane, or a tab bound to a pinned or bookmark record.
  void UnloadTab(int64_t browser, int32_t tab);
  // The Space of `profile_id` a settings page of that profile opens in from
  // `window`: the one it shows, else the one of the profile it showed last,
  // else the first in the strip's order. "" when no Space uses the profile.
  std::string SpaceForProfilePage(const Window& window,
                                  const std::string& profile_id) const;
  // Opens a page that waited for its Browser, from a posted task: a Browser
  // has no tab yet while it is being announced, and its first tab would
  // cover one opened then.
  static void RunPageTask(void* context);
  // Switches `shell` to `space` and opens `page` in that Space's Browser:
  // at once, or from a task once the Browser asked for or the parked window
  // being rebuilt is there.
  PageWay OpenInSpace(phi_framework::ShellId shell,
                      const std::string& space,
                      WaitingPage page);
  // Pages that waited for a rebuild that did not happen: each goes to its
  // source Browser, raised, when that is still there; else it is dropped.
  void FallBackPages(const std::string& space,
                     const std::vector<WaitingPage>& pages);
  // Opens `page` in the Browser `instance` as a foreground tab: the
  // bypassing open for a routed URL, OpenNewWindowPages for History's new
  // window, NewTab for any other.
  void OpenPage(int64_t instance, const WaitingPage& page);
  // The first page into the Browser's own New Tab page when that is its one
  // tab (Mac's window has only the page), else into a new tab; then
  // `more_pages` in order as new tabs, and the first page's tab made active
  // again (Mac's are background tabs that load at once, which Linux has no
  // call for). No tab the request did not make is closed.
  void OpenNewWindowPages(int64_t instance, const WaitingPage& page);
  // OpenNormalWindowWith with the `pages` its Browser opens when it comes.
  phi_framework::ShellId OpenNormalWindowWithPages(
      const std::string& space_id,
      std::vector<WaitingPage> pages,
      bool activate);
  // RouteUrlToSpace's task.
  struct PostedRoute {
    LinuxShellController* controller;
    std::string space_id;
    std::string url;
    int64_t source_window;
  };
  static void RunRouteTask(void* context);
  // `source_is_new_tab`: the framework said the hit came from a new tab
  // (an ask's; the silent callback does not say, so the tab is looked at).
  void RouteUrlNow(const std::string& space_id,
                   const std::string& url,
                   int64_t source_window,
                   bool source_is_new_tab = false);
  // An Incognito target of a hit as Mac resolves it (resolveIncognitoRoute
  // Target, SpaceManager.swift:8772-8784): a live Incognito Space's own id,
  // else `current` when that is an Incognito Space, else the first one in
  // strip order; "" when there is none (one is to be made).
  std::string ResolveIncognitoTarget(const std::string& space_id,
                                     const std::string& current) const;
  // The active tab of the Browser `window` when it is a stranded new tab: it
  // shows a New Tab page, a blank or no page (Mac isStrandedNewTab,
  // SpaceManager.swift:8302-8304, and the framework's IsStrandedSourceURL,
  // phi_space_route_handoff.cc:45-58), else 0.
  int32_t StrandedNewTab(int64_t window) const;
  // Loads a clean New Tab page into that tab (Mac resetToCleanNewTab,
  // WebContentViewController.swift:1817-1824).
  void ResetNewTab(int64_t window, int32_t tab);
  // RefreshNewTab's task.
  struct PostedRefresh {
    LinuxShellController* controller;
    int64_t window;
  };
  static void RunRefreshTask(void* context);
  // One hit of an "ask every time" rule (AskSpaceForUrl).
  struct SpaceAsk {
    std::string url;
    std::string rule_target;
    int64_t source = 0;
    bool new_tab = false;
  };
  // A Phi window's asks: the one its Space chooser shows, and those of the
  // same Browser that wait for it, oldest first (Mac activeChoosers and
  // pendingChooserRequests, PhiChromiumCoordinator.swift:2114-2121).
  struct SpaceAsks {
    std::optional<SpaceAsk> shown;
    std::deque<SpaceAsk> waiting;
  };
  // AskSpaceForUrl's task, and the chooser's answer's.
  struct PostedAsk {
    LinuxShellController* controller;
    SpaceAsk ask;
  };
  static void RunAskTask(void* context);
  struct PostedAnswer {
    LinuxShellController* controller;
    phi_framework::ShellId shell;
    OverlayResult result;
  };
  static void RunAnswerTask(void* context);
  // Mac presentChooser (:2113-2279): waits behind the shown ask of the same
  // Browser, goes to the rule's target when the Browser is gone, stays in
  // its Space when its window shows another, else shows the chooser.
  void AskNow(const SpaceAsk& ask);
  // What the chooser's answer opens (Mac :2231-2238, :2264-2278,
  // :2367-2383), then the next waiting ask (:2282-2295).
  void AnswerAsk(phi_framework::ShellId shell, const OverlayResult& result);
  // Shows the window's waiting asks until one shows a chooser.
  void ShowNextAsk(phi_framework::ShellId shell);
  // Keeps the URL in the source Browser (Mac routeAskedURL with no Space,
  // SpaceManager.swift:8084-8091): in place in a new tab it came from, else
  // a new tab; nothing when the Browser is gone.
  void KeepUrlHere(const SpaceAsk& ask);
  // The chooser's rows for a hit of the Browser `source` (Mac :2165-2230).
  SpaceChooserSpec ChooserFor(int64_t source) const;
  // Pushes the Space URL routing table of the store, the Spaces it holds and
  // the Incognito alias (url_routing_table.h). Mac pushes it whenever the
  // rules, the Spaces or the shown windows change (SpaceManager.swift:
  // 7906-7914): here when the store is set, from SendSpaceList (a Space
  // added or deleted, an Incognito Space made or gone) and, through
  // FollowShownSpaces, when what a Phi window shows or which window was
  // used last changes.
  void PushRoutingTable();
  // For each Space a Phi window presents, its Browser there, the window used
  // last first (Mac currentSpaceWindowMap, :8305-8325).
  std::map<std::string, int64_t> ShownSpaceWindows() const;
  // The Browser of the first Incognito Space in strip order in that map; 0
  // for none.
  int64_t IncognitoAliasWindow() const;
  // Publishes the Space list of the page context menu's "Open Link in
  // Space" (space_menu.h) when it differs from the one published last: every
  // Space, as the strips list them, agent Spaces after the others, each with
  // its shown Browser (Mac pushOpenLinkSpaceMenuToChromium, :7979-7996).
  // Mac publishes it with the routing table (:8000-8004) and for name, icon
  // and order changes (:9127): here from SendSpaceList and FollowShownSpaces.
  void PushSpaceMenu();
  void PublishSpaceMenu(const std::string& json);
  // After what a Phi window shows, or which window was used last, changed:
  // the table again when the alias moved, and the Space list.
  void FollowShownSpaces();
  void RunPendingMoves(phi_framework::ShellId shell,
                       const std::string& space,
                       int64_t instance);
  void AskRenameSpace(phi_framework::ShellId shell,
                      const std::string& space_id);
  void AskDeleteSpace(phi_framework::ShellId shell,
                      const std::string& space_id);
  void RenameSpace(const std::string& space_id, const std::string& name);
  // The Space the user may rename, re-icon, re-theme or delete: a stored
  // one, or an agent Space the user holds control of (Mac
  // AppController+Menu.swift:2347-2352). Null for none.
  const SpaceInfo* EditableSpace(const std::string& space_id) const;
  // ShellFeatureHost::SetSpaceIcon.
  void SetSpaceIcon(const std::string& space_id, const std::string& icon);
  // ShellFeatureHost::SetSpaceTheme.
  void SetSpaceTheme(const std::string& space_id, const std::string& theme);
  // The deletion of a Space (linux_shell_spaces.cc).
  void DeleteSpace(const std::string& space_id);
  // DeleteSpace's steps 1 and 2 and its parked windows, shared with
  // TakeSpacesOffForReplace: every Phi window showing |space_id| selects
  // |retreat_of|'s Space; false, and nothing more done, when one could not
  // leave; then its waits and moves are void, its Browsers close without
  // beforeunload and its parked windows are dropped for |reason|. No row is
  // deleted.
  bool TakeWindowsOffSpace(
      const std::string& space_id,
      const std::function<std::string(const Window&)>& retreat_of,
      const char* reason);
  // Closing an Incognito Space
  // (linux_shell_incognito_spaces.cc): the confirmation (Mac
  // SpaceManager.swift:8793-8816), skipped once "Do not ask again" was
  // ticked, then the close.
  void AskCloseIncognitoSpace(phi_framework::ShellId shell,
                              const std::string& space_id);
  // Every Phi window that shows it goes to the default Space; one that
  // cannot stops the close. Then its Browsers close without unload and the
  // record leaves every strip (Mac :8824-8835, :7062-7146).
  void CloseIncognitoSpace(const std::string& space_id);
  // The requests for the Incognito Space `space_id` are void; a Browser that
  // still comes for one is held hidden and closed (forgotten_tokens_).
  void VoidIncognitoRequests(const std::string& space_id);
  // Closing `tabs` of the Browser `instance` would leave it empty and it is
  // the presented Browser of an Incognito Space: the question is asked
  // instead and true returned; the caller closes nothing (Mac Tab.swift:
  // 775-791, CommandDispatcher.swift:215-232, BrowserState.swift:
  // 6509-6514: the command is swallowed either way).
  bool AskInsteadOfClosingLastTabs(int64_t instance,
                                   const std::vector<int32_t>& tabs);
  // A Browser of the Incognito Space `space_id` closed under `shell` while
  // it was presented (a page's window.close, its last tab gone): the window
  // goes to the default Space, or closes when it cannot; then
  // ReapIncognitoSpaces. From a task (RunIncognitoGoneTask).
  void LeaveGoneIncognitoSpace(phi_framework::ShellId shell,
                               const std::string& space_id);
  void PostIncognitoGone(phi_framework::ShellId shell,
                         const std::string& space_id);
  static void RunIncognitoGoneTask(void* context);
  // Agent Spaces (linux_shell_agent_spaces.cc). The agent tasks'
  // pips may have changed: the model's agent Spaces are made again from
  // them, each in the Phi window that hosts its Browser; the strips are
  // sent again when they changed, and a window that showed an agent Space
  // that is gone leaves it (from a task: this runs inside the framework's
  // callbacks).
  void OnAgentSpacesChanged();
  // The agents' notification cards changed: every Phi
  // window's sidebar is sent them, and a window opened later has them in
  // its first state (Mac: every sidebar observes the one manager,
  // SidebarViewController.swift:1166-1186).
  void OnAgentNotificationsChanged();
  // The agent's cursor and input effects, drawn over the fog of
  // the window that shows the Space.
  void OnAgentCursorMoved(const std::string& space_id, double x, double y);
  void OnAgentEffectPlayed(const std::string& space_id,
                           const AgentEffectSpec& effect);
  // Agent Autoview (linux_shell_agent_autoview.cc).
  void OnAgentRunStateChanged(bool settle);
  void ToggleAgentAutoview();
  AutoviewMenuState AutoviewMenu() const;
  void EvaluateAutoview();
  static void RunAutoviewTask(void* context);
  // `shell` shows the agent Space `space_id`, which is gone: it goes to the
  // Space it showed before, else the default Space (Mac
  // SpaceManager.swift:7126-7127, slot.lastRegularSpaceId ?? the default).
  void LeaveGoneAgentSpace(phi_framework::ShellId shell,
                           const std::string& space_id);
  static void RunAgentGoneTask(void* context);
  // Whether `window` holds the Browser `window_id`: one of its instances,
  // or the agent task's Browser it presents (an agent Browser is
  // never one of `instances`, and counts only while
  // it is shown).
  bool HoldsInstance(const Window& window, int64_t window_id) const;
  // The window shows an agent Space whose agent holds control:
  // the fog is over its page and only Space navigation and the window's own
  // commands act (agent_lock.h).
  bool AgentLocked(const Window& window) const;
  // Sets or clears the window's fog to match AgentLocked, and its agent
  // pill to match the agent Space it shows; a window that shows
  // one of the user's own Spaces gets UpdateUserTabCover instead.
  void UpdateAgentFog(const Window& window);
  // The user Spaces' driven tabs (Mac WebContentViewController.swift:
  // 4157-4165: no agent task, so a user Space, the pill mounts per tab): the
  // fog and the pill over the shown tab the drive table holds, by
  // CoverOfShownTabs (agent_user_tab_cover.h).
  void UpdateUserTabCover(const Window& window);
  // The window's focused tab wears a user tab's mask: Back, Forward and
  // Home do nothing (Mac SpaceSessionController+Actions.swift:341-357,
  // CommandDispatcher.swift:205-210).
  bool FocusedTabMasked(const Window& window) const;
  // The rows the page is sent for the window's presented Browser: its
  // snapshot, each tab an agent drives marked (MarkDrivenTabs);
  // in an agent Space, its active tab while the agent holds control.
  std::vector<TabItem> RowsWithAgentMarks(const Window& window) const;
  // The drive table changed (its notice): every window's cover is brought
  // in line from a task, at most one waiting.
  void PostDriveRefresh();
  static void RunDriveRefresh(void* context);
  // A press of a user tab's pill `button` for `tab`, run from a task (the
  // table's notice is not re-entered).
  void PostUserTabPillPress(int32_t tab, const std::string& button);
  static void RunUserTabPillPress(void* context);
  // The pages of every agent Space the agent holds carry its
  // theme's sheet; no other page does.
  void UpdateAgentPageTheme();
  // The handoff card: its life by agent_handoff.h from the
  // agent Spaces' pending handoffs, what each window shows and which is
  // active, set in the overlay of the card's window and cleared from every
  // other.
  void UpdateHandoffCard();
  // The attention request of the window with the card (header
  // rule 53), kept to match the card.
  void UpdateHandoffAttention();
  // The card whose window closed is placed again, once the desktop has had
  // time to say which window is active now.
  static void RunHandoffPlaceTask(void* context);
  // A press of the card's `button` ("switch" or "later") for the card of
  // `space_id` and its `serial`, run from a task.
  void PostHandoffCardPress(const std::string& space_id,
                            uint64_t serial,
                            const std::string& button);
  static void RunHandoffCardPress(void* context);
  // A press of the pill's `button` in the agent Space `space_id`, run from
  // a task.
  void PostAgentPillPress(const std::string& space_id,
                          const std::string& button);
  static void RunAgentPillPress(void* context);
  // Every Incognito Space no Phi window holds a Browser of, waits for one,
  // or shows (but one closing), leaves every strip, unasked (Mac
  // reapIncognitoSpaceIfWindowless, SpaceManager.swift:8842-8848). From a
  // task (RunReapTask), as Mac defers it a turn (:13255-13258).
  void ReapIncognitoSpaces();
  void PostReap();
  static void RunReapTask(void* context);
  // Change Profile: Mac's confirmation, then the change
  // (SpaceManager.swift:7062-7278). Both do nothing for what
  // ChangeProfileRefusal refuses.
  void AskChangeProfile(phi_framework::ShellId shell,
                        const std::string& space_id,
                        const std::string& profile_id);
  void ChangeProfile(phi_framework::ShellId shell,
                     const std::string& space_id,
                     const std::string& profile_id);
  // Why the Space shown in `shell` cannot move to `profile_id` now; null when
  // it can.
  const char* ChangeProfileRefusal(phi_framework::ShellId shell,
                                   const std::string& space_id,
                                   const std::string& profile_id) const;
  // What ChangeProfileRefusal refuses apart from the window condition: why
  // `space_id` cannot move to `profile_id` now, null when it can.
  const char* SpaceProfileRefusal(const std::string& space_id,
                                  const std::string& profile_id) const;
  // ChangeProfileRefusal, its reason logged: true when the change may go on.
  bool ChangeProfileAllowed(phi_framework::ShellId shell,
                            const std::string& space_id,
                            const std::string& profile_id) const;
  // Ends the change under way without its Browser (its window or its Space
  // went): the hidden instances it took from other windows close, and the
  // other windows that show the Space leave it as RunChangeEndTask does.
  void DropProfileChange();
  // The addresses of the normal tabs of the Browser `where` names, in strip
  // order: no pinned or bookmark tab, no empty address, no new-tab page (Mac
  // SpaceManager.swift:7207-7228, BrowserState.swift:1355-1377).
  std::vector<std::string> NormalTabUrls(const PinnedActions::Where& where);
  // The new profile's Browser `window_id` of the change arrived in `shell`:
  // it takes the old one's place (Mac respawnWindow, :13463-13486).
  void FinishProfileChange(phi_framework::ShellId shell, int64_t window_id);
  // A change of a Space that has a parked window, in any record entry, first
  // rebuilds that window under the Space's profile as it is still stored,
  // hidden in the Phi window used last that holds no Browser of the Space;
  // the change runs again once its Browser is there, and is refused when the
  // rebuild is (Mac prepareProfileChange, SpaceManager.swift:7286-7318).
  // True when the Space had a parked window: the change does not go on now.
  // `strip_shell`: the window of the strip's change, 0 for the settings'.
  bool RebuildBeforeChange(phi_framework::ShellId strip_shell,
                           const std::string& space_id,
                           const std::string& profile_id);
  // The rebuild of the change waiting for `ghost` did not bring a Browser:
  // the change is refused, logged as a refused change is.
  void EndChangeRebuild(int64_t ghost, const std::string& why);
  struct ChangeRebuild {
    int64_t ghost = 0;
    std::string space;
    std::string profile;
    phi_framework::ShellId strip_shell = 0;
    int64_t rebuilt = 0;  // Its Browser, once Chromium made it.
  };
  struct PostedChangeRebuilt {
    LinuxShellController* controller;
    int64_t rebuilt;
  };
  static void RunChangeRebuiltTask(void* context);
  // The tabs a settings change of a Space no window showed took from its
  // hidden Browsers, for the next Browser of the Space
  // in `profile_id` (Mac pendingProfileChangeReopens, SpaceManager.swift:
  // 1064-1073).
  struct WaitingTabs {
    std::string profile_id;
    std::vector<std::string> urls;
  };
  // A requested Browser `window_id` of `profile_id` joined Space `space_id`:
  // the tabs waiting for it, if any, are reopened in it from a task
  // (RunHandOverTask), which takes them only if the Browser is still there.
  void HandWaitingTabs(const std::string& space_id,
                       const std::string& profile_id,
                       int64_t window_id);
  struct PostedHandOver {
    LinuxShellController* controller;
    std::string space;
    std::string profile_id;
    int64_t instance;
  };
  static void RunHandOverTask(void* context);
  // A change whose Browser has not come yet.
  struct ProfileChange {
    phi_framework::ShellId shell = 0;
    std::string space;
    std::string old_profile;
    int64_t old_instance = 0;  // The Browser it replaces.
    uint64_t token = 0;
    std::vector<std::string> urls;  // To reopen in the new Browser.
    // The Space's hidden instances in other windows, out of the table: they
    // close with the old one.
    std::vector<int64_t> others;
    // Other windows that show the Space, with their Browser of it: they go
    // to the default Space when the new Browser is there.
    std::vector<std::pair<phi_framework::ShellId, int64_t>> shown_elsewhere;
  };
  struct PostedChangeEnd {
    LinuxShellController* controller;
    std::vector<int64_t> closing;  // The replaced Browsers.
    int64_t instance;
    std::vector<std::string> urls;
    std::string space;
    std::vector<std::pair<phi_framework::ShellId, int64_t>> shown_elsewhere;
  };
  // Where another window showing `space_id` goes when the Space changes
  // profile: the default Space (Mac currentDefaultSpaceId), else the first
  // other Space of the list; "" when the list has no other Space (the
  // window then stays, SelectSpace ignoring an unknown Space).
  std::string RetreatFrom(const std::string& space_id) const;
  // Moves the other windows that show the Space to the default Space, closes
  // the replaced Browsers and reopens the captured tabs, from a task
  // (no Browser is closed inside its announcement, shared ABI rule 2; the
  // new one has no tab yet then).
  static void RunChangeEndTask(void* context);
  // Reads the list from the source again and sends it to every window.
  void RefreshSpaces();
  // The source's store changed under the shell: shows
  // the named parts again.
  void OnStoreChanged(const StoreChange& change);
  // Takes `spaces` as the list: fills each one's profile name, sends it to
  // every window. RefreshSpaces without the bookmark header and the settings
  // window.
  void ApplySpaces(std::vector<SpaceInfo> spaces);
  // Sends the combined list (the stored Spaces and the Incognito Spaces) to
  // every window that takes part in Spaces.
  void SendSpaceList();
  // `spaces` with each one's profile name from the client's list ("" when the
  // list does not hold its profile).
  std::vector<SpaceInfo> NamedSpaces(std::vector<SpaceInfo> spaces) const;
  // The Space holding the default role (Mac currentDefaultSpaceId).
  std::string DefaultSpaceId() const;
  // SpaceSourceObserver::Holds: kHeld while a
  // Phi window shows the Space or one of its windows is parked. A Browser
  // of the Space does not count: DeleteSpace asks those to close just
  // before the store's call, and they close from a later task (shell rule
  // 35); the model has no mark for "asked to close" to tell them apart.
  SpaceHold SpaceHoldOf(const std::string& space_id) const;
  // Tells the window's page to open its create form.
  void OpenCreateFormIn(phi_framework::ShellId shell);

  // A standalone Incognito Browser (OnBrowserCreating said so): a new
  // incognito Phi window for it. 0 when no shell can be made.
  phi_framework::ShellId OpenIncognitoWindow(int64_t window_id);
  // Its Browser arrived: presented in it, the page given the keyboard as on
  // a first visit; no Space, no SetWindowSpace.
  void OnIncognitoBrowserCreated(int64_t window_id);
  // Presents `window_id` in `shell` and sends what follows from that (the
  // placeholder state, the tabs, the downloads).
  void PresentInstanceIn(phi_framework::ShellId shell, int64_t window_id);
  // The Browser of a Space (requested, Chromium's startup one, or a new
  // window's) arrived. `off_the_record`: a Browser of the
  // Incognito Spaces' session.
  void OnSpaceBrowserCreated(int64_t window_id,
                             uint64_t request_token,
                             const char* profile_id,
                             bool off_the_record);
  // A window for a Browser of Chromium's own: a new shell on the
  // restored Space, else the current Space of the window used last. 0 when no
  // shell can be made.
  // `restored`: a window session restore brings back, shown without taking
  // the keyboard and last in the order of use (the landing window keeps it,
  // Mac SM:5047-5060).
  // `entry`: the saved entry the window stands for, whose rectangle it is
  // created with.
  phi_framework::ShellId OpenNewWindow(
      int64_t window_id,
      const std::string& restored_space,
      bool restored = false,
      std::optional<size_t> entry = std::nullopt);
  // A Phi shell for a window session restore brings back: the saved entry's
  // size, and its place where it has one (CreateShellAt, rule 54; the
  // framework keeps it on a display); the usual size with no entry, with no
  // rectangle in it, or with "Restore last session" off.
  phi_framework::ShellId CreateRestoredShell(std::optional<size_t> entry);
  // Session restore:
  // the window for a restored Browser the record claimed by its id, 0 when
  // none can be made. The startup window is the landing entry's (choice A);
  // every other entry opens its own window on its active Space.
  phi_framework::ShellId PlaceRestoredBrowser(
      int64_t window_id,
      const session_restore::Claim& claim);
  // Writes the layout of the Phi windows as the session restore record, if
  // the gates let it (session_restore.h); true when it landed. `retiring`:
  // parked windows left out of it.
  bool WriteRestoreRecord(const std::set<int64_t>& retiring = {});
  // Binds a saved entry to its Phi window and gives the window the entry's
  // state (maximized, fullscreen) when it is newly bound.
  void BindEntryWindow(size_t entry, phi_framework::ShellId shell);
  // What the record keeps of a window's own state.
  static bool RecordedMaximized(const Window& window);
  static bool RecordedFullscreen(const Window& window);
  void WriteRestoreRecordIfStateChanged(const Window& window,
                                        bool was_maximized,
                                        bool was_fullscreen);
  // Retires parked windows on both sides: the records, then Chromium's
  // (DropGhostWindow, by the profile its Space is bound to now; a refusal
  // is logged and accepted, Mac dropParkedGhosts, SpaceManager.swift:
  // 4149-4180). `kept` keep Chromium's record: the parked windows a whole
  // Phi window's close took along, which Undo Close of that window rebuilds
  // from there (Mac keepingChromiumRecordsOf, :4150-4153, 1381-1387).
  void DropParkedGhosts(const session_restore::GhostMap& ghosts,
                        const char* reason,
                        const std::set<int64_t>& kept = {});
  // A switch of `shell` to `space`, which has no Browser there, whose entry
  // has the parked window `ghost` for it: rebuilt from a posted task, never
  // inside a framework callback.
  void StartMaterialize(phi_framework::ShellId shell,
                        const std::string& space,
                        int64_t ghost);
  static void RunMaterializeTask(void* context);
  // A cold-start receipt of the first start of this version:
  // every window it lists not asked for yet in this run is dropped,
  // with its row's profile, from a posted task (the receipt comes from
  // inside the replay); a refusal is logged, not retried.
  void DropFirstStartWindows(const char* parked_json);
  // The windows of a receipt that no record entry maps and whose
  // profile no Space uses are dropped from a task; how many there are.
  size_t RetireUnmappedWindows(const char* parked_json,
                               const std::vector<int64_t>& unmapped);
  // Whether no Space uses `profile_id` (session_restore::IsProfileWithoutSpace
  // over the Spaces the model knows, agent Spaces included).
  bool ProfileHasNoSpace(const std::string& profile_id) const;
  // The Phi window `shell` is left with no Browser and stays: a Browser of
  // the Space it shows.
  void RequestBrowserForShownSpace(phi_framework::ShellId shell);
  // Closes a restored Browser of a profile no Space uses. When that leaves
  // its Phi window with no other Browser and none asked for, the window
  // closes if another Phi window is open and not closing, else it gets a
  // Browser of the Space it shows.
  static void RunCloseStrayWindowTask(void* context);
  // Whether every Browser in `window` is a discarded one and none is asked
  // for it.
  bool HoldsOnlyDiscarded(const Window& window) const;
  // Whether a Phi window other than `shell` is open and not closing.
  bool AnotherWindowStays(phi_framework::ShellId shell) const;
  // Drops a PostedParkedDrops' windows and logs each with its reason.
  static void RunParkedDropsTask(void* context);
  // The gate opened after a start behind it parked every window. The
  // entering account's record is read and each of its on-screen entries
  // gets a Phi window with its landing Space's parked window rebuilt; what
  // the record does not claim is retired. False when no window was opened
  // that way (no record, a first start, nothing to claim): the caller opens
  // its one plain window.
  bool ClaimParkedAfterGate();
  // The claim of one receipt after the gate opened (also each later
  // profile's): what the record maps is recorded parked, the rest retired,
  // and each on-screen entry without a window gets one. True when a window
  // opened.
  bool ClaimReceiptAfterGate(const char* parked_json);
  // A Phi window for record entry `entry` on `space`, `ghost` rebuilt into
  // it; true when the window opened.
  bool OpenEntryWindow(size_t entry,
                       const std::string& space,
                       int64_t ghost,
                       bool activate);
  // Drops the parked windows `ids` of `windows` from a task (the receipt's
  // rows give their profiles); `why` goes into the log line.
  void RetireAfterGate(const std::vector<ParkedWindow>& windows,
                       const std::set<int64_t>& ids,
                       const char* why);
  static void RunGateClaimTask(void* context);
  // The saved entries the receipts so far say to repair, each marked
  // repaired (Mac settleColdStartRepairs, SpaceManager.swift:3914-3955).
  // None behind the gate, at the first start of this version, without a
  // record, or before any replay half came.
  std::vector<size_t> AdjudicateColdStartRepairs();
  // Brings entry `entry` back as a Phi window on the Space it showed (Mac
  // performColdStartRepair, SpaceManager.swift:3963-4019): the entry's
  // window, else the startup window for the landing entry, else a new one;
  // a new tab of that Space unless the window has one. True when a window
  // claimed the entry.
  bool RepairEntry(size_t entry);
  static void RunColdStartRepairTask(void* context);
  // The profile a Space is bound to now, "" for none.
  std::string ProfileOfSpace(const std::string& space_id) const;
  void Materialize(phi_framework::ShellId shell,
                   const std::string& space,
                   int64_t ghost);
  struct Materializing;
  // A rebuild that did not happen, at once (Materialize) or later
  // (OnGhostWindowRebuildFailed): the record is reinstated when `kept`, the
  // window goes back, the pages waiting fall back. `why` goes into the log.
  void FailMaterialize(int64_t ghost,
                       Materializing note,
                       bool kept,
                       const std::string& why);
  // The start of a quit: a pending write lands, then the record freezes.
  // `cause` names the start in the log line.
  void FreezeRestoreRecord(const char* cause);
  // Lifts the freeze; `cause` names the kind of event in the log line (never
  // the key itself). Called before quitting_ is cleared: the line also says
  // that an event reached a quit whose record was not frozen.
  void ThawRestoreRecord(const char* cause);
  // The one stderr line of a Browser request the framework refused (token
  // 0): which Space, and whether the client lists its profile (multi-profile
  // 07, as Mac's log keeps the two cases apart).
  void LogRefusedRequest(const std::string& space_id,
                         const std::string& profile_id) const;
  // The Space a new window shows for a Browser of `profile_id` when the
  // Space it was given is of another profile (Mac fallbackMintSpaceId): a
  // Space of that profile that a window shows (the window used last first),
  // else the first one of the list. "" for none.
  std::string SpaceForProfile(const std::string& profile_id,
                              phi_framework::ShellId except) const;
  // The task that ends a new Browser's own show calls (fresh_).
  static void RunFreshTask(void* context);
  // The task of RequestShellClose.
  static void RunCloseTask(void* context);
  static void RunSidebarWidthTask(void* context);
  // Writes the window's sidebar width to the account when it changed.
  void FlushSidebarWidth(Window& window);
  // Presents the instance `window` of the Space as the shell's current one.
  void PresentSpaceInstance(phi_framework::ShellId shell,
                            const std::string& space_id,
                            int64_t window);
  // The Space the first window shows when it opens.
  std::string StartupSpace() const;
  // Sends the spaces slice of the window.
  void SendSpacesState(Window& window);
  bool SpacesEnabled() const { return spaces_ != nullptr && instances_host_; }
  // Runs `key` (posted by HandleKey) now.
  void RunKey(const KeyCommand& key,
              phi_framework::ShellId shell,
              int64_t window,
              bool placeholder);

  phi_framework::PhiLinuxShellHost* const host_;
  HostOverlayPort host_overlay_{host_};
  OverlayPort* overlay_ = &host_overlay_;
  OverlayManager overlay_manager_{overlay_};
  ExtraShortcuts* extra_ = nullptr;
  const ResourceLookup lookup_;
  TabBackend* tab_backend_ = nullptr;
  // What a new window's state starts from: the versions, whether tabs and
  // Spaces are shown, the Space list.
  ShellState base_state_;
  // Keeps the "Bottom Buttons" choice (SetFooterButtons).
  std::function<void(const FooterButtons&)> store_footer_buttons_;
  // Stores a layout mode chosen in a menu or by key (SetLayoutModeStore).
  std::function<void(LayoutMode)> store_layout_mode_;
  // Stores the sidebar's hidden state (SetSidebarHidden).
  std::function<void(bool)> store_sidebar_hidden_;
  // Stores "Always Show URL Path" chosen in the bar's menu.
  std::function<void(bool)> store_always_show_url_path_;
  // The account's picture: its bytes and the number it is served under
  // (footer_buttons.avatar); the next number to give.
  std::string avatar_image_;
  int next_avatar_ = 1;
  // The live windows, by shell id.
  std::map<phi_framework::ShellId, std::unique_ptr<Window>> windows_;
  // Windows whose shell died, already emptied by ForgetWindow. A host call
  // can end a window while the controller is still inside a method that holds
  // it (tab backends call back too), so the record is not freed before the
  // controller is: one small struct per window ever closed.
  std::vector<std::unique_ptr<Window>> closed_;
  // Which shell holds each attached instance.
  std::map<int64_t, phi_framework::ShellId> instance_shell_;
  // The Browsers of the windows CloseAllWindows closed that have not
  // announced their closing yet, and who waits for them.
  std::set<int64_t> closing_browsers_;
  std::function<void()> browsers_gone_;
  // The asks of each Phi window (AskSpaceForUrl); none for most.
  std::map<phi_framework::ShellId, SpaceAsks> space_asks_;
  // The shells in the order the user used them, the latest first.
  std::vector<phi_framework::ShellId> focus_order_;
  // The Incognito alias of the routing table pushed last (PushRoutingTable).
  int64_t pushed_alias_ = 0;
  // The Space menu published last (PublishSpaceMenu); "" before the first.
  std::string pushed_menu_;
  // The Phi window that is the active window now, 0 when none is (header
  // rules 27, 34).
  phi_framework::ShellId active_shell_ = 0;
  // A feedback give-up no Phi window was active for.
  bool feedback_given_up_held_ = false;
  // Try Again's way back to the delegate, and whether
  // this run already showed the "couldn't be opened" dialog (Mac
  // storeAlertShown, AccountDataCore.swift:160-164); Try Again clears it.
  std::function<void()> store_reopener_;
  bool store_alert_shown_ = false;
  // Which store `spaces_` is (a new number each time it is set:
  // a source's address may be reused), and the end of the store of that
  // number whose dialog waits for a Phi window.
  uint64_t store_generation_ = 0;
  std::optional<uint64_t> store_ended_held_;
  // The first shell: the Browser Chromium opens at startup goes to it.
  phi_framework::ShellId startup_shell_ = 0;
  // A shell was created: the first one is opened once, so a closed shell is
  // not recreated by the next profile.
  bool opened_ = false;
  // A profile has loaded (the host can create a shell).
  bool profile_loaded_ = false;
  std::function<void(phi_framework::ShellId, const std::string&)>
      profile_creator_;
  std::function<void(phi_framework::ShellId, const std::string&)>
      profile_deleter_;
  // Profile id -> display name, from SetProfiles.
  std::map<std::string, std::string> profile_names_;
  AccessGate* gate_ = nullptr;
  // SetReservedKeys was called (first before the first shell is created,
  // again whenever the table changes).
  bool reserved_declared_ = false;
  // The keys: the defaults, the overrides and Chromium's table, read from
  // the host once before the first declaration.
  ShortcutTable shortcuts_;
  // Sends the reserved chords of `shortcuts_` and the extra shortcuts, the
  // whole set (each call replaces it).
  void DeclareReservedKeys();
  CommandHost* commands_ = nullptr;
  std::vector<RecordedCommand> recorded_;
  bool creating_ = false;

  // Spaces; null source: the single-instance behaviour.
  SpaceSource* spaces_ = nullptr;
  // Hands the source's store changes to OnStoreChanged; set on `spaces_`.
  class StoreObserver final : public SpaceSourceObserver {
   public:
    explicit StoreObserver(LinuxShellController* owner) : owner_(owner) {}
    void OnStoreChanged(const StoreChange& change) override {
      owner_->OnStoreChanged(change);
    }
    SpaceHold Holds(const std::string& space_id) const override {
      return owner_->SpaceHoldOf(space_id);
    }
    void OnStoreEnded() override { owner_->OnStoreEnded(); }

   private:
    LinuxShellController* owner_;
  };
  // The controller's destructor does not clear it from `spaces_`: the
  // source may be gone by then. The source's owner does, before the
  // controller or the source goes (ClientDelegate::SetShell and
  // ClientDelegate::OpenDataAccount).
  StoreObserver store_observer_{this};
  InstanceHost* instances_host_ = nullptr;
  SpaceModel space_model_;
  // AnswersFor, or a test's pretend answers (SetAnswersForTest).
  WindowAnswers (*answers_for_)(Presents) = &AnswersFor;
  // Requested Browsers not announced yet: token -> window and Space.
  std::map<uint64_t, PendingBrowser> pending_;
  // What OnBrowserCreating said, until OnBrowserNeedsShell takes it.
  std::map<int64_t, Creation> creations_;
  // Instances inside the creation that announced them: their show and
  // activate calls are Chromium's own, not an activation request.
  std::set<int64_t> fresh_;

  // Browsers whose visited pages were asked for once: the first call starts
  // the history query and answers "[]" (rule 42), so it is made when the
  // Browser is presented, not when the menu opens.
  std::set<int64_t> visited_primed_;
  // The Chromium-made startup Browser was taken as the first instance.
  bool startup_taken_ = false;
  // Browsers held hidden, never an instance of a Space: the Browser of a
  // sign-in that is over.
  std::set<int64_t> kept_hidden_;
  // The popups of off-the-record profiles: no Phi window holds them, and
  // their Ctrl+H must not reach Chromium's accelerator (see ShowHistory).
  std::set<int64_t> off_record_popups_;
  // SetRestoreLastSession.
  bool restore_enabled_ = true;
  // SetRestoreMark.
  bool restore_marked_ = true;
  std::function<void()> mark_restore_;
  std::function<void()> sign_in_requester_;
  std::function<void(bool)> phi_window_activation_;
  // This run is the first start of this version (ColdStartPlan), and the
  // windows its receipts were dropped for.
  bool first_start_ = false;
  std::set<int64_t> first_start_drops_;
  // Parked windows of a profile no Space uses already asked to be dropped.
  std::set<int64_t> unmapped_drops_;
  // This start's plan was asked behind the gate and parked every
  // window; until the gate opens and they are claimed (ClaimParkedAfterGate).
  bool gate_parked_ = false;
  // The newest receipt while gate_parked_ (each is the whole store).
  std::optional<std::string> gate_receipt_;
  // The gate opened before that receipt came: the receipt opens the windows.
  bool gate_claim_waiting_ = false;
  // The claim ran: later receipts of this run are claimed the same way.
  bool gate_claimed_ = false;
  // Parked windows the claim asked to be dropped.
  std::set<int64_t> gate_drops_;
  // The cold-start receipts of this run (Mac coldStartReplayedWindowIds...,
  // SpaceManager.swift:3889-3896), kept behind the gate too; the parked ids
  // of the newest receipt, which its replay half follows; the entries
  // repaired at this start.
  session_restore::ColdStartReceipts cold_start_receipts_;
  std::set<int64_t> receipt_parked_;
  std::set<size_t> repaired_entries_;
  // Browsers whose window OpenNewWindow made for a restored or reopened
  // Browser, until OnSpaceBrowserCreated has put them on a Space.
  std::set<int64_t> reopened_;
  // The session restore record and its writes.
  session_restore::SessionRestore restore_;
  // Restored Browsers claimed by the record -> the Space they come back to.
  std::map<int64_t, std::string> restore_claims_;
  // Restored Browsers of a profile no Space uses, from their discard until
  // their end is announced (RunCloseStrayWindowTask).
  std::set<int64_t> discarded_restored_;
  // A parked window being rebuilt for a switch: the previous-session id ->
  // the Phi window and the Space it comes back to (Mac currentSpawn,
  // SpaceManager.swift:10243-10247). Kept from the switch until the Browser
  // arrives or the attempt fails: it is also the repeat gate (Mac
  // pendingSpawnSpaceIds, :10183-10188).
  struct Materializing {
    phi_framework::ShellId shell = 0;
    std::string space;
    // Routed pages waiting for the rebuilt Browser, in order.
    std::vector<WaitingPage> pages;
    // The park record the call retired, while a rebuild it answered 0 for
    // is still to come: reinstated if that rebuild fails with the record
    // kept.
    std::optional<session_restore::SessionRestore::ConsumedGhost> consumed;
  };
  std::map<int64_t, Materializing> materializing_;
  // Rebuilt Browsers -> their Space and the pages waiting for them, from
  // their birth to their registration.
  struct Materialized {
    std::string space;
    std::vector<WaitingPage> pages;
  };
  std::map<int64_t, Materialized> materialized_;
  // Restored siblings not presented yet: their requests to be shown are not
  // the user's switch (Mac restoredSiblingsAwaitingPresent, SM:9458-9461).
  std::set<int64_t> restored_siblings_;
  // Phi windows whose close was announced (AnnounceWindowClose), until the
  // close ends or a page takes it back (OnShellCloseCancelled), with the
  // parked windows the close took along (Mac windowCloseGhosts,
  // SpaceManager.swift:11375-11381).
  std::map<phi_framework::ShellId, std::vector<WindowCloseGhost>>
      announced_closes_;
  // Undo Close of a whole Phi window: the close id -> the Phi window its
  // first arriving member opened, until OnWindowCloseSetSettled (Mac
  // slotsByWindowCloseId, SpaceManager.swift:4587-4603).
  std::map<std::string, phi_framework::ShellId> close_windows_;
  // Members that joined such a window -> their Space, from their birth to
  // their registration (OnSpaceBrowserCreated).
  std::map<int64_t, std::string> undo_close_members_;
  // The agent tasks' Browsers this client hosts: hidden instances of a Phi
  // window, in no Space, never presented. Not in that window's
  // `instances`, which presenting, keys and the close's fallback read.
  std::set<int64_t> agent_instances_;
  // The onboarding window; null for none.
  OnboardingWindow* onboarding_ = nullptr;
  // The settings window; null for none.
  SettingsWindow* settings_ = nullptr;
  // The About window; null for none.
  AboutWindow* about_ = nullptr;
  bool new_tab_opens_omnibox_ = false;
  bool double_click_closes_tabs_ = false;
  bool group_tabs_from_links_ = false;
  LinkTabPlacement link_placement_;
  LinkTabGrouping link_grouping_;
  // The quit confirmation that is up (QuitShortcut): its Phi window and its
  // dialog's id; 0 when none is.
  phi_framework::ShellId quit_confirm_shell_ = 0;
  uint32_t quit_confirm_dialog_ = 0;
  // Its Quit was pressed and the quit is posted (RunConfirmedQuitTask): a
  // quit request meanwhile asks nothing more and quits nothing more.
  bool quit_confirmed_ = false;
  // A quit was asked for and the user has not acted since (RequestQuit;
  // cleared by HandleKey, HandleAction, RunMenuCommand).
  bool quitting_ = false;
  // The record froze once in this run: every write after it is logged, also
  // after a thaw, for a test that reads them.
  bool restore_froze_ = false;
  // A rectangle was reported that no write has carried yet: a quit writes
  // it before the freeze (there is no timer).
  bool rect_unwritten_ = false;
  std::function<bool()> close_incognito_suppressed_;
  std::function<void()> suppress_close_incognito_;
  // Opens (or raises) the settings window when the gate allows.
  void OpenSettings();
  // The windows that live only as long as a Phi window does (the settings
  // and About windows) close: the last Phi window went.
  void CloseAuxiliaryWindows();
  // A key in the settings or About window, or the quit chord in a sign-in
  // window beside the Phi windows (rules 21-22: `handled` as for a shell).
  void HandleAuxiliaryWindowKey(phi_framework::ShellId shell,
                                int32_t vk,
                                uint32_t modifiers,
                                bool* handled);
  LoginBrowserListener* login_listener_ = nullptr;
  uint64_t login_token_ = 0;
  // Tokens of Browsers asked for and no longer wanted: a sign-in's, an
  // Incognito Space's that went meanwhile.
  std::set<uint64_t> forgotten_tokens_;
  // The Incognito Spaces whose close is under way (Mac
  // pendingDeletionSpaceIds): not closed twice, not reaped meanwhile.
  std::set<std::string> closing_incognito_;
  std::function<void(int64_t)> stray_closer_;
  // Strays with no shell whose close task has not run and whose Browser has
  // not closed.
  std::set<int64_t> stray_pending_;
  static void RunStrayCloserTask(void* context);
  static void RunCloseStrayTask(void* context);
  int64_t login_browser_ = 0;
  // Whether the sign-in Browser is on screen: unseen until its active
  // tab has committed a web page (it loads meanwhile: the framework does not
  // hold the client's off-the-record sign-in Browser), then presented, and
  // never again once HideLoginBrowser ran.
  enum class LoginView { kUnseen, kShown, kDone };
  LoginView login_view_ = LoginView::kUnseen;
  void PresentLoginBrowserOnCommit(
      const phi_framework::WindowSnapshotView& snapshot);
  // The fresh sign-in's window (SignInWindowListener above).
  struct SignInWindow {
    uint64_t token = 0;  // Asked for, not come yet.
    int64_t browser = 0;
    phi_framework::ShellId shell = 0;  // 0 once its close was asked.
    LoginView view = LoginView::kUnseen;
    // Its page draws a drag strip from the frame and reports
    // where the Browser goes (sign_in_area); shown once both that area and
    // a web commit have come, in either order.
    WindowFrame frame;
    bool page_ready = false;
    bool committed = false;
    bool area_known = false;
  };
  SignInWindow sign_in_;
  // Every sign-in window made and not closed yet (the current one and one
  // whose close task has not run).
  std::set<phi_framework::ShellId> sign_in_shells_;
  SignInWindowListener* sign_in_listener_ = nullptr;
  bool IsSignInShell(phi_framework::ShellId shell) const {
    return shell != 0 && sign_in_shells_.count(shell) != 0;
  }
  // Claims the Browser of `token` for a new sign-in window: the shell, or 0
  // when it is not the sign-in's Browser or no window could be made (the
  // token is then forgotten and the listener told).
  phi_framework::ShellId ClaimSignInBrowser(int64_t window_id, uint64_t token);
  void PresentSignInWindowOnCommit(
      const phi_framework::WindowSnapshotView& snapshot);
  // Presents and shows the sign-in window once its Browser has committed a
  // web page and its page has placed it; else nothing.
  void PresentSignInWindowWhenPlaced();
  // The user's close of the window (rule 10), the last Phi window's close.
  void SignInWindowClosedByUser();
  // Browsers held, hidden, in the onboarding window behind the gate. They load
  // no link (the framework's page guard); nothing of theirs is carried on.
  std::set<int64_t> parked_;
  // The first presented Phi instance after a grant: lets the onboarding
  // window go.
  void OnPhiInstancePresented(int64_t window_id);
  void HoldOnboardingClose();
  uint32_t hold_generation_ = 0;
  static void RunOnboardingReleaseTask(void* context);
  static void RunLoginReadyTask(void* context);
  static void RunHideLoginTask(void* context);
  // The Change Profile under way (one at a time).
  std::optional<ProfileChange> profile_change_;
  // A Change Profile waiting for a parked window of its Space to be rebuilt
  // (RebuildBeforeChange); counts as the change under way.
  std::optional<ChangeRebuild> change_rebuild_;
  // By Space id (HandWaitingTabs).
  std::map<std::string, WaitingTabs> waiting_tabs_;
  // Tab moves waiting for the target Space's Browser (RunPendingMoves).
  std::vector<PendingMove> pending_moves_;
  std::function<int64_t()> now_ms_;
  // What the feature modules are given of the windows (FeatureHost, in the
  // .cc), and the modules; last, so they are destroyed before what they
  // use.
  class FeatureHost;
  std::unique_ptr<ShellFeatureHost> feature_host_;
  DownloadsUi downloads_ui_;
  ExtensionsUi extensions_ui_;
  PinnedBookmarksUi pinned_bookmarks_;
  AddressPanelUi address_panel_;
  AppMenuUi app_menu_;
  ContextMenusUi context_menus_;
  SpaceIconPickerUi icon_picker_;
  GroupOverviewUi group_overview_;
  TabSearchUi tab_search_;
  AgentAutoviewSettings* autoview_settings_ = nullptr;
  // The rule is waiting for its settling time (one at a time).
  bool autoview_posted_ = false;
  // The rule is switching a window: the switch's own notices evaluate
  // nothing.
  bool autoview_running_ = false;
  // What agentSpace.spaces.list, focus and listTabs read of the windows
  // (linux_shell_agent_user_spaces.cc); before agent_spaces_,
  // which keeps a pointer to it, so it outlives that.
  class AgentUserSpacesView;
  std::unique_ptr<AgentUserSpaces> MakeAgentUserSpaces();
  std::unique_ptr<AgentUserSpaces> agent_user_spaces_;
  // agentSpace.pinnedTabs.* (linux_shell_agent_pinned_tabs.cc),
  // over agent_user_spaces_ (declared before it); before agent_spaces_.
  class AgentPinnedTabsView;
  std::unique_ptr<AgentPinnedTabHost> MakeAgentPinnedTabs(
      AgentUserSpaces* spaces);
  std::unique_ptr<AgentPinnedTabHost> agent_pinned_tabs_;
  AgentSpacesUi agent_spaces_;
  // spaces.openTab and activate, and the opens that wait for
  // a Space's Browser (linux_shell_user_space.cc).
  AgentUserSpaceOpen user_space_open_{*this};
  struct UserSpaceWait {
    phi_framework::ShellId shell = 0;
    std::string space;
    Opened done;
  };
  std::vector<UserSpaceWait> user_space_waits_;
  // The Browser `browser` of `space` registered in `shell` (`fresh`: made
  // for a request, not rebuilt): the opens waiting for it are answered from
  // a later task.
  void ResolveUserSpaceWaits(phi_framework::ShellId shell,
                             const std::string& space,
                             int64_t browser,
                             bool fresh);
  // No Browser of `space` (any, when empty) is coming to `shell` any more:
  // the opens waiting for it are answered with none.
  void FailUserSpaceWaits(phi_framework::ShellId shell,
                          const std::string& space);
  HandoffCardLife handoff_life_;
  // The card whose window was asked for attention, until the card goes.
  std::optional<HandoffCard> attention_card_;
  AgentAccessUi agent_access_;
  // The feedback form.
  FeedbackUi feedback_;
  // The agent's pages recoloured while the agent holds control.
  std::unique_ptr<AgentPageTheme> agent_page_theme_;
  // SetUnstyledOperatingPage's value.
  bool unstyled_operating_page_ = false;
  // SetAgentDrives's table, and a refresh of the user tabs' covers is
  // posted (its change notice may not call it back).
  AgentDriveTable* agent_drives_ = nullptr;
  bool drive_refresh_posted_ = false;
  // The shells whose user-tab mask holds the keyboard (its tab is the focused
  // one): when the mask goes, the keyboard goes back to the page.
  std::set<phi_framework::ShellId> user_tab_keyboard_;
  // Reader View and what it is given (ReaderLink, in the
  // .cc); last, so it goes first.
  std::function<bool(const std::string&, const std::string&)> reader_broadcast_;
  std::function<int64_t()> reader_now_;
  std::function<void(int64_t)> reader_close_;
  class ReaderLink;
  std::unique_ptr<ReaderViewPort> reader_link_;
  std::unique_ptr<ReaderView> reader_view_;
  // The address bar's Reader View button and its port
  // (ReaderOfferLink, in the .cc).
  class ReaderOfferLink;
  std::unique_ptr<ReaderOfferPort> reader_offer_link_;
  std::unique_ptr<ReaderOffer> reader_offer_;
  // The History page over each tab on the History route, and the channel
  // between those pages and the framework's history (null without a
  // backend). The link (HistoryPanelLink, in the .cc) adds a page to the
  // channel for each panel history_tab_pages_ makes.
  class HistoryPanelLink;
  std::unique_ptr<HistoryPages> history_pages_;
  ContentBlocking content_blocking_{
      [this](std::function<void()> task) { PostClosure(0, std::move(task)); }};
  // The downloads page over each tab on the downloads route: its channel to
  // rule 60 and the client's profiles (DownloadsLink, in the .cc), and where
  // its file checks run (SetDownloadsOffUiThread). The channel goes before
  // its link.
  class DownloadsLink;
  std::unique_ptr<ProfileDownloadsBackend> downloads_link_;
  OffUiThread downloads_off_ui_ = [](const std::function<void()>& work,
                                     const std::function<void()>& done) {
    work();
    done();
  };
  std::unique_ptr<DownloadsPages> downloads_pages_;
  // The Archived Tabs half of the History pages' channel (null without an
  // archive source, SetArchiveSource).
  std::unique_ptr<ArchivePages> archive_pages_;
  std::unique_ptr<HistoryPanelObserver> history_panel_link_;
  std::unique_ptr<HistoryTabPages> history_tab_pages_;
  // Every Browser announced and not closed: the profile its pages belong to
  // and whether it is off the record. A Browser's profile never changes.
  struct BrowserProfile {
    std::string id;
    bool off_the_record = false;
  };
  std::map<int64_t, BrowserProfile> browser_profiles_;
  // Peek and its port (PeekLink, in the .cc).
  std::function<void(int64_t)> peek_close_;
  // The Browser a Peek's tab is being moved into (PeekLink), 0 for none:
  // the framework's Show of it during the move is nobody asking for it.
  int64_t peek_move_target_ = 0;
  class PeekLink;
  std::unique_ptr<PeekPort> peek_link_;
  std::unique_ptr<Peek> peek_;
  // What the address row shows of each shown Peek's page (ReadPeekNav):
  // `url`, `copy_url` and `not_secure`; dropped when its Browser closes.
  std::map<int64_t, NavState> peek_navs_;
  // The last load progress of each tab (OnTabLoadProgress) and the
  // Browser that holds the tab: the one it was reported in, or the one whose
  // snapshot has it since (a tab moved to another Browser keeps its
  // progress). Forgotten when the Browser closes, and when its next snapshot
  // still lacks a tab that had `departed` (closed, as no other Browser took
  // it).
  struct TabProgress {
    int64_t window = 0;
    double progress = 1.0;
    // The last snapshot of `window` lacked the tab: it moved to a Browser
    // whose snapshot has not come yet, or it was closed.
    bool departed = false;
  };
  std::map<int64_t, TabProgress> load_progress_;
  // The user's Spaces as agentSpace.spaces.create and .update
  // reach them (linux_shell_agent_space_management.cc); made by the
  // constructor, handed to agent_spaces_.
  class AgentSpaceLink;
  static std::unique_ptr<AgentUserSpaceHost> MakeAgentSpaceLink(
      LinuxShellController* controller);
  std::unique_ptr<AgentUserSpaceHost> agent_space_link_;
  // Back or Forward aimed at `target`: true when it closed the window's
  // shown Peek or the reader of its focused tab
  // instead; the caller then does not navigate.
  bool ClosePeekOrReaderForBackForward(const Window& window, int64_t target);
  // The menu row and Ctrl+Alt+R on `window`'s focused tab.
  void ToggleReaderView(Window& window);
  // Ctrl+S, the "..." row and the page's buttons: hides or shows the sidebar
  // of the Phi window `shell`.
  void ToggleSidebar(phi_framework::ShellId shell);
  // The Reader View target for `tab` of `window`'s presented instance.
  ReaderTarget ReaderTargetOf(const Window& window, int32_t tab) const;
  // The panel of the reader open on the focused tab of `browser`, the
  // window's presented instance; 0 for none.
  int64_t FocusedReader(const Window& window, int64_t browser) const;
  // Shows the readers of what `shell`'s window shows now.
  void FollowReaders(phi_framework::ShellId shell);
  // The tabs `window` shows now: the panes of its focused tab's split, else
  // the focused tab; none while it presents nothing.
  std::vector<int32_t> TabsOnScreen(const Window& window) const;
  // Shows the History pages of what `shell`'s window shows now.
  void FollowHistoryPages(phi_framework::ShellId shell);
  // Something of `shell`'s window closed or was left (the address field, a
  // press that hands the keyboard back before a menu opens, the input
  // panel): the keyboard goes back to the presented page and then to the
  // focused tab's reader. Nothing while the agent holds
  // the window.
  void FocusContent(phi_framework::ShellId shell);
  // A key pressed in a Peek (OnShellKey and OnPageKey with the Peek
  // Browser's id).
  void PeekKey(int64_t peek, int32_t vk, uint32_t modifiers, bool* handled);
  // A key pressed in a Reader panel's page (OnShellKey and OnPageKey with the
  // panel Browser's id), and what it runs from its task.
  void PanelKey(int64_t panel, int32_t vk, uint32_t modifiers, bool* handled);
  void RunPanelKey(const KeyCommand& key, int64_t panel);
  // What a key pressed in the Peek `peek` runs from its task: nothing once
  // `peek` is no longer the Peek its opener's window shows (closed, hidden,
  // replaced, its opener gone).
  void RunPeekKey(const KeyCommand& key, int64_t peek);
  // The Browser the page commands act on (Mac pageCommandTarget,
  // BrowserState.swift:4864-4870): the Peek `window` shows over `browser`,
  // its presented instance; else `browser`.
  int64_t PageCommandTarget(const Window& window, int64_t browser) const;
  // Ctrl+D on the Peek `peek` shown in `shell`: its page's committed address
  // and title, once (Mac toggleBookmark, SpaceSessionController+Actions.
  // swift:283-320); nothing for a Peek that has committed nothing.
  void BookmarkPeek(phi_framework::ShellId shell, int64_t peek);
  // The one tab of the Peek Browser `peek` (empty when it holds none).
  TabItem PeekPage(int64_t peek) const;
  // View Source of the Peek `peek`: a new tab of `window`, its opener's
  // Browser, on "view-source:" and the Peek page's committed address, at the
  // new-tab position; nothing for a Peek that has committed nothing.
  void ViewSourceOfPeek(int64_t peek, int64_t window);
  // Peek's notice (PeekPort::ShownChanged): the Peek `shell` shows changed.
  // An address panel opened over the one that went closes, and the address
  // row describes the one shown now (Mac SideAddressBar.swift:279-298).
  void ShownPeekChanged(phi_framework::ShellId shell);
  // Reads what the address row shows of the Peek `peek`'s page into
  // peek_navs_: its address, Copy Link's text and the "Not secure" cue.
  void ReadPeekNav(int64_t peek);
  // The nav slice of `window`: its active tab's, with a shown Peek's address
  // (ReadPeekNav) in place of the opener's.
  NavState NavOf(const Window& window) const;
  // Gives `snapshot`'s Browser the load progress of the tabs it
  // has, marks those it no longer has as departed and drops those that
  // had departed before.
  void FollowLoadProgressOfTabs(
      const phi_framework::WindowSnapshotView& snapshot);
  // Sends `shell`'s nav slice alone when it changed.
  void SendNavIfChanged(phi_framework::ShellId shell);
};

}  // namespace phi_client

#endif  // CLIENT_LINUX_SHELL_CONTROLLER_H_
