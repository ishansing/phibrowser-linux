// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SETTINGS_WINDOW_H_
#define CLIENT_SETTINGS_WINDOW_H_

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/content_blocking.h"
#include "client/default_browser.h"
#include "client/layout_mode.h"
#include "client/one_shell.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
#include "client/space_model.h"
#include "client/sync_pane.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"

namespace phi_client {

// What the settings page can ask of the client and what it shows of the
// client's state (ui/src/settings/host.ts SettingsHost). Implemented by the
// access side of ClientDelegate. UI thread.
// SignedIn (a signed-in user, else a guest: what the Account page shows) and
// the Sync pane's calls are SyncPaneActions' (client/sync_pane.h).
class SettingsActions : public SyncPaneActions {
 public:
  ~SettingsActions() override = default;
  // The user confirmed "Sign out" (Mac AccountSettingViewController.swift:
  // 531-539): AccessController::SignOut.
  virtual void SignOut() = 0;
  // "New tab behavior" (Mac openNewTabPageOnCmdT, inverted): read, and the
  // user's choice applied at once (Mac GeneralSettingView.swift:411-445).
  virtual bool NewTabOpensOmnibox() const = 0;
  virtual void SetNewTabOpensOmnibox(bool omnibox) = 0;
  // `profile`'s search engines as the framework has them now, and in
  // `selected` the default's keyword (Mac ProfileDetailSettingsView.swift:
  // 320-330). Empty when the framework has none to give. Asking about a
  // profile that is not loaded starts loading it.
  virtual std::vector<SettingsSearchEngine> SearchEngines(
      const std::string& profile,
      std::string* selected) const = 0;
  // Makes `keyword` `profile`'s default; false when refused, which leaves the
  // old one (Mac :337-350).
  virtual bool SetDefaultSearchEngine(const std::string& profile,
                                      const std::string& keyword) = 0;
  // Opens `url`, one of Chromium's own settings pages (Mac
  // ProfileDetailSettingsView.swift:253-265), in a new tab of a Browser of
  // `profile` in the Phi window used last (Mac ProfileManager.swift:591-604).
  // The caller has checked that a Space uses the profile.
  virtual void OpenDataPage(const std::string& profile,
                            const std::string& url) = 0;
  // "Open Account Page" after a declined request to start sync over
  // (Mac DataCoreSyncPaneView.swift:
  // 894-903): the account web page of this build's tenant, in a new tab as
  // OpenDataPage's, of the settings profile.
  virtual void OpenAccountPage() = 0;
  // The profile whose settings the state carries until the page names one:
  // that of the Phi window used last. And a profile's download folder (Mac
  // downloadPath, ProfileDetailSettingsView.swift:330): "" when it has none
  // or is not loaded. SetDownloadDirectory points the profile's downloads at
  // an absolute folder; false when the framework refuses (Mac :367-369).
  virtual std::string SettingsProfile() const = 0;
  virtual std::string DownloadDirectory(const std::string& profile) const = 0;
  virtual bool SetDownloadDirectory(const std::string& profile,
                                    const std::string& dir) = 0;
  // "Archive tabs after" of `profile` (Mac
  // TabArchiveSettingsView.swift:46-58, :81-93): its minutes in the data
  // account's archive store (0 is Off), nullopt while that store cannot be
  // used. The set is one of kTabArchiveIntervals, stored with the store's
  // rules (the idle clock starts when it is turned on); false when the store
  // refused or cannot be used.
  virtual std::optional<int> ArchiveAfterMinutes(
      const std::string& profile) const = 0;
  virtual bool SetArchiveAfterMinutes(const std::string& profile,
                                      int minutes) = 0;
  // `profile`'s content blocking as the client has it, nullopt before its
  // first read, which asking starts; every change of it sends the state again.
  virtual std::optional<SettingsContentBlocking> ContentBlockingOf(
      const std::string& profile) const = 0;
  // Reads it from the framework again.
  virtual void RefreshContentBlocking(const std::string& profile) = 0;
  // The user's changes. What comes of each is in the state read after it; a
  // refusal shows as the old value (Mac ContentBlockingSettings.swift:
  // 307-347).
  virtual void SetContentBlockingCategory(const std::string& profile,
                                          ContentBlockingCategory category,
                                          bool on) = 0;
  virtual void SetContentBlockingList(const std::string& profile,
                                      const std::string& list_id,
                                      bool checked) = 0;
  virtual void DownloadContentBlockingList(const std::string& profile,
                                           const std::string& list_id) = 0;
  // A custom list from an address or from typed rules: exactly one of `url`
  // and `rules` is not empty. The answer comes later, in
  // SettingsWindow::ContentBlockingAdded with the page's token `request`.
  virtual void AddContentBlockingCustomList(const std::string& profile,
                                            const std::string& name,
                                            const std::string& url,
                                            const std::string& rules,
                                            const std::string& request) = 0;
  // A refusal sends the state again, with the list in it.
  virtual void RemoveContentBlockingCustomList(const std::string& profile,
                                               const std::string& list_id) = 0;
  // Every profile the framework knows, with the number of Spaces bound to
  // each (the Profiles pane, Mac ProfilesSettingsView.swift:170-190).
  virtual std::vector<ProfileEntry> Profiles() const = 0;
  // The stored Spaces in the strip's order (never an Incognito or agent
  // Space) and the id of the one holding the default role (Mac
  // currentDefaultSpaceId): the Spaces pane (Mac
  // SpacesSettingsView.swift:133-139,224-235,738-746).
  virtual std::vector<SpaceInfo> StoredSpaces() const = 0;
  virtual std::string DefaultSpaceId() const = 0;
  // The Shortcuts pane's groups of rows (shortcut_pane.h).
  virtual std::vector<SettingsShortcutGroup> ShortcutGroups() const = 0;
  // The user recorded a key for command `command_id`, removed its key
  // (kDisabled) or reset it (nullopt; Mac ShortcutsViewModel.swift:450-487).
  // The checks and the write are the client's; a write that failed is told
  // with SettingsWindow::ShortcutSaveFailed.
  virtual void SetShortcut(int command_id,
                           const std::optional<ShortcutOverride>& state) = 0;
  // The user asked for a profile with this name (the page's create dialog,
  // Mac ProfilesSettingsView.swift:301-305). The name is as typed: the rule
  // and the framework call are the client's.
  virtual void CreateProfile(const std::string& name) = 0;
  // The user asked to rename `profile_id` to `name` (a row's name field, Mac
  // ProfilesSettingsView.swift:336-352). As typed: the rule, the framework
  // call and the check that it took are the client's.
  virtual void RenameProfile(const std::string& profile_id,
                             const std::string& name) = 0;
  // The user confirmed deleting `profile_id` (the "-" and its confirmation,
  // Mac SyncedDeletionConfirmation.swift:77-132). The checks (never Default,
  // not while a Space uses it), the framework call and the check that it
  // took are the client's.
  virtual void DeleteProfile(const std::string& profile_id) = 0;
  // The Spaces pane's icon and colour: the stored icon
  // value of a Phi icon, a built-in theme's id. They are the Space strip's own
  // functions and keep its rules (an unknown value changes nothing).
  virtual void SetSpaceIcon(const std::string& space_id,
                            const std::string& icon) = 0;
  virtual void SetSpaceTheme(const std::string& space_id,
                             const std::string& theme) = 0;
  // The user typed `name` in the row of Space `space_id` (Mac
  // SpacesSettingsView.swift:824-830). As typed: the rule (trimmed; empty
  // or unchanged does nothing; an id that is not a stored Space does nothing)
  // is the Space strip's rename.
  virtual void RenameSpace(const std::string& space_id,
                           const std::string& name) = 0;
  // The user confirmed the deletion of Space `space_id` in the Spaces pane
  // (Mac SpacesSettingsView.swift:850-855). The rule is
  // the client's: an id that is not a stored Space, or the last stored Space,
  // changes nothing; otherwise it is the Space strip's Delete.
  virtual void DeleteSpace(const std::string& space_id) = 0;
  // The user confirmed profile `profile_id` for Space `space_id` in its row
  // of the Spaces pane (Mac SpacesSettingsView.swift:
  // 832-848). The rule is the client's (LinuxShellController::
  // ChangeSpaceProfileForSettings): what it refuses changes nothing.
  virtual void ChangeSpaceProfile(const std::string& space_id,
                                  const std::string& profile_id) = 0;
  // The user pressed Create in the Spaces pane's new Space dialog
  // (Mac CreateSpacePanel.swift:428-444). As typed: the
  // rules are the Space strip's creation (LinuxShellController::
  // CreateSpaceForSettings). True when the Space was made.
  virtual bool CreateSpace(const std::string& name,
                           const std::string& profile_id,
                           const std::string& icon,
                           const std::string& theme,
                           const std::string& color) = 0;
  // "Pinned tab scope" (Mac SpacesSettingsView.swift:
  // 479-531): the store's scope, and the user's confirmed change of it
  // (:567-678). `selected_space_id` is the Space selected in the pane, the
  // preferred owner when the Phi window used last shows no stored Space
  // (Mac PhiChromiumCoordinator.swift:1144-1151). The client writes the
  // profile list, changes the store and recomputes every Phi window's
  // pinned area; the answer says what came of it.
  virtual PinnedTabScope PinScope() const = 0;
  virtual PinScopeChange ChangePinScope(
      PinnedTabScope scope,
      const std::string& selected_space_id) = 0;
  // Developer mode and the agents' switch (Windows
  // phi_settings_window.cc:1939-1947, :4026-4029). Turning Developer mode
  // off also turns the agents' switch off and cuts every agent connection
  // (Mac AppController+Settings.swift:54-90, Windows
  // phi_coordinator.cc:4463-4481); the client does that, not the page.
  virtual bool DeveloperMode() const = 0;
  virtual void SetDeveloperMode(bool on) = 0;
  // "Open new tabs": true is "At the top" (Mac PhiPreferences newTabsAtTop,
  // default false). The client stores it and tells the
  // shell controller; every open settings window is sent the new state.
  virtual bool NewTabsAtTop() const = 0;
  virtual void SetNewTabsAtTop(bool at_top) = 0;
  // "Layout mode" (Mac PhiPreferences layoutMode, GeneralSettingView.swift:
  // 162-173). The client stores it and tells the shell
  // controller, which changes every Phi window at once; every open settings
  // window is sent the new state.
  virtual LayoutMode LayoutModeSetting() const = 0;
  virtual void SetLayoutMode(LayoutMode mode) = 0;
  // "Double-click to close tabs" (Mac PhiPreferences doubleClickToCloseTabs,
  // default off). The client stores it and applies the
  // rule; every open settings window is sent the new state.
  virtual bool DoubleClickToCloseTabs() const = 0;
  virtual void SetDoubleClickToCloseTabs(bool on) = 0;
  // "Group tabs opened from links" (Mac PhiPreferences
  // groupTabsOpenedFromLinks, default off). The client stores
  // it and the shell controller applies the rule from the next link on; every
  // open settings window is sent the new state.
  virtual bool GroupTabsOpenedFromLinks() const = 0;
  virtual void SetGroupTabsOpenedFromLinks(bool on) = 0;
  // "Restore last session" (Mac SessionRestorePreference, default
  // on). The client stores it, tells the shell controller
  // and sends it to every loaded profile; every open settings window is sent
  // the new state.
  virtual bool RestoreLastSession() const = 0;
  virtual void SetRestoreLastSession(bool on) = 0;
  // "Always show full URL" (Mac AdvancedSettingsView.swift:186, PhiPreferences
  // alwaysShowURLPath, default off), the same value as the bar
  // menu's "Always Show URL Path". The client stores it and tells every Phi
  // window's page; every open settings window is sent the new state.
  virtual bool AlwaysShowUrlPath() const = 0;
  virtual void SetAlwaysShowUrlPath(bool always) = 0;
  // "Show open tab indicators" (default off) and "Show unloaded tab
  // indicators" (default on), Mac PhiPreferences showOpenTabIndicators and
  // showUnloadedTabIndicators. The client stores them
  // and tells every Phi window's page; every open settings window is sent the
  // new state.
  virtual bool ShowOpenTabIndicators() const = 0;
  virtual void SetShowOpenTabIndicators(bool on) = 0;
  virtual bool ShowUnloadedTabIndicators() const = 0;
  virtual void SetShowUnloadedTabIndicators(bool on) = 0;
  // "Enable Peek View" (default on) and "Peek panel size" (default Large),
  // Mac PhiPreferences peekViewEnabled and peekPanelSize. The client stores
  // them, tells the framework and the shell controller; every open settings
  // window is sent the new state.
  virtual bool PeekViewEnabled() const = 0;
  virtual void SetPeekViewEnabled(bool on) = 0;
  // "Automatically peek from pinned tabs and bookmarks" (default on) and
  // "Also peek links to the same site" (default off), Mac PhiPreferences
  // autoPeekViewEnabled and autoPeekSameSiteLinksEnabled; stored and pushed
  // as the two above. Turning Peek View on or off sets the first to the same
  // value (Mac NavigationsSettingsView.swift:110-116).
  virtual bool AutoPeekViewEnabled() const = 0;
  virtual void SetAutoPeekViewEnabled(bool on) = 0;
  virtual bool AutoPeekSameSiteLinks() const = 0;
  virtual void SetAutoPeekSameSiteLinks(bool on) = 0;
  virtual PeekSize PeekPanelSize() const = 0;
  virtual void SetPeekPanelSize(PeekSize size) = 0;
  // "Keep pinned tabs loaded" (default on), Mac PhiPreferences
  // keepPinnedTabsLoaded. The client stores it; every
  // open settings window is sent the new state.
  virtual bool KeepPinnedTabsLoaded() const = 0;
  virtual void SetKeepPinnedTabsLoaded(bool on) = 0;
  // "Auto picture-in-picture" (default on; Mac's mode without its parked
  // one). The client stores it and answers the framework's question from it;
  // every open settings window is sent the new state.
  virtual bool AutoPictureInPicture() const = 0;
  virtual void SetAutoPictureInPicture(bool on) = 0;
  // "Color appearance" (Mac GeneralSettingView.swift:211-225): 0 System,
  // 1 Light, 2 Dark (kUserAppearanceChoice). The client stores it and pushes
  // it to the framework; every open settings window is sent the new
  // state.
  virtual int Appearance() const = 0;
  virtual void SetAppearance(int choice) = 0;
  virtual bool AgentAccess() const = 0;
  virtual void SetAgentAccess(bool on) = 0;
  // "Show operated pages exactly as rendered" (Mac
  // PhiPreferences.swift:617-623): stored and applied at once to the agents'
  // tasks; every open settings window is sent the new state.
  virtual bool UnstyledOperatingPage() const = 0;
  virtual void SetUnstyledOperatingPage(bool on) = 0;
  // "Allow agents to operate your Spaces" (Mac
  // DeveloperSettingsView.swift:467-471): stored at once; every open
  // settings window is sent the new state.
  virtual bool UserSpaceOperations() const = 0;
  virtual void SetUserSpaceOperations(bool on) = 0;
  // The Account pane's default-browser card (Mac
  // DefaultBrowserViewModel, AccountSettingViewController.swift:370-429):
  // what was read last; a new read, whose answer refreshes every open
  // settings window when it changes the state; and "Set as default": set,
  // then read, by the client (Mac setAsDefault, :405-408).
  virtual DefaultBrowserState DefaultBrowserStatus() const = 0;
  virtual void CheckDefaultBrowser() = 0;
  virtual void SetAsDefaultBrowser() = 0;
  // "Profiles agents can use": the ids that are NOT allowed, as stored
  // (including ids of profiles that no longer exist); and one profile's
  // switch. Unknown ids stay in the store.
  virtual std::vector<std::string> AgentDisallowedProfiles() const = 0;
  virtual void SetAgentProfileAllowed(const std::string& profile_id,
                                      bool allowed) = 0;
  // The URL rules editor: the store's rules now (none when
  // it is not open), and one Save's writes in one all-or-nothing write,
  // after which the routing table is pushed again (Mac applyRuleEdits
  // refreshes routing after the commit, SpaceURLRulesEditor.swift:317-318).
  // False when the store refused: nothing changed and nothing is pushed.
  virtual std::vector<UrlRule> UrlRules() const = 0;
  virtual bool ApplyUrlRuleEdits(const std::vector<UrlRuleEdit>& upserts,
                                 const std::vector<std::string>& deleted) = 0;
};

// The settings window: a shell of kind settings
// (phi_linux_shell_api.h rule 38) showing chrome://phi-shell/settings.html.
// One for the application, not modal: Open on an open window raises it (Mac
// AppController.swift:23 settingsWindowController,
// AppController+Settings.swift:117-199). Closing it forgets it; the next
// Open makes a new one (Mac settingsWindowWillClose drops the controller).
// It keeps what the page shows, validates what the page sends and hands the
// intents to SettingsActions.
class SettingsWindow {
 public:
  // The content size of every Mac settings pane (GeneralSettingView.swift:63,
  // AccountSettingViewController.swift:102).
  static constexpr int32_t kWidth = 680;
  static constexpr int32_t kHeight = 561;
  // A card is read twice more, this long after its first data: the framework
  // answers for a profile whose engine service is not loaded yet with the
  // fallback engine as default and says nothing when the service has loaded
  // (phi_framework_impl.cc:3261-3283, against its header :975-977). The
  // first is Windows's poll interval (phi_settings_window.cc:3203-3207), the
  // second is there for a load that takes longer, on a busy machine.
  static constexpr int32_t kRereadMs[] = {700, 2500};

  explicit SettingsWindow(phi_framework::PhiLinuxShellHost* host);
  SettingsWindow(const SettingsWindow&) = delete;
  SettingsWindow& operator=(const SettingsWindow&) = delete;

  // Before the first Open.
  void SetActions(SettingsActions* actions) {
    actions_ = actions;
    sync_.SetActions(actions);
  }
  // Before the first Open: the home directory and the package's skill
  // directory the skill installer works with, read once by the
  // caller (skill_installer.h HomeDirectory, BundledSkillDirectory).
  void SetSkillLocations(std::string home, std::string skill_dir) {
    skill_home_ = std::move(home);
    skill_dir_ = std::move(skill_dir);
  }

  // Opens the window, or raises and focuses the open one.
  void Open();
  // The Spaces menu's "URL Rules...": Open, and the
  // next state tells the page to show its URL Rules page with the editor
  // open.
  void OpenUrlRules();
  // Closes the window; nothing when none is open.
  void Close();
  // The user's close of the window (its frame's button, Ctrl+W, the page's
  // Escape): Close, unless a setup of sync shows (Mac's
  // sheet holds its window; the window then stays,
  // shell interface rule 10). Forced closes call Close.
  void UserClose();
  // Sends the state again (it changed).
  void Refresh() { Send(); }
  // The account's mount was replaced, and with it its sync host: a
  // Sync pane that shows reads the new one.
  void SyncHostChanged() { sync_.HostChanged(); }
  // Sends the state once more, naming `profile_id` as the profile just
  // created, which the page selects. Only this state names it, so what the
  // user picks next is not undone by a later one.
  void ProfileCreated(const std::string& profile_id);
  // The answer to AddContentBlockingCustomList's `request`: added, or why
  // not. This state and every later one of the window carries it, until the
  // next answer. Nothing when no window is open.
  void ContentBlockingAdded(const std::string& request,
                            bool ok,
                            const std::string& error);
  // Sends the state once more saying the rename did not take; the page tells
  // the user. Only this state says so.
  void RenameFailed();
  // Sends the state once more saying why the deletion did not happen; the
  // page tells the user. Only this state says so.
  void DeleteFailed(SettingsView::DeleteFailure why);
  // True while the page records a shortcut (Mac ShortcutsSettingsView.swift:
  // 167-178 swallows every key then): the shell's keys go to the page with
  // ShortcutKeyTaken and run nothing.
  bool recording() const { return recording_; }
  // Sends the state once more with `chord`, a key the window's shell took
  // while the page records. Only this state carries it.
  void ShortcutKeyTaken(phi_framework::PhiShellChord chord);
  // Sends the state once more saying the shortcut change was not written.
  // Only this state says so.
  void ShortcutSaveFailed();

  phi_framework::ShellId shell() const { return one_.shell(); }
  bool Owns(phi_framework::ShellId shell) const { return one_.Owns(shell); }

  // The shell's events, forwarded by LinuxShellController.
  void OnPageReady(phi_framework::ShellId shell);
  void OnPageMessage(phi_framework::ShellId shell, const char* json);
  void OnCloseRequested(phi_framework::ShellId shell);
  // The framework closed the window; the next Open makes a new one. A folder
  // dialog went with it (rule 46).
  void OnShellClosed(phi_framework::ShellId shell);
  // The answer to ChooseFolder (shell interface rule 46): the chosen
  // folder's absolute path, "" when none was chosen.
  void OnFolderChosen(phi_framework::ShellId shell, const char* path);

 private:
  enum class Intent {
    kSignOut,
    kClose,
    kNewTab,
    kEngine,
    kOpenPage,
    kOpenSettings,
    kSetDefaultBrowser,
    kCheckDefaultBrowser,
    kChooseFolder,
    kCreateProfile,
    kRenameProfile,
    kDeleteProfile,
    kRenameSpace,
    kDeleteSpace,
    kCreateSpace,
    kSpaceProfile,
    kShowProfile,
    kHideProfile,
    kDeveloperMode,
    kDoubleClickClose,
    kGroupTabsFromLinks,
    kRestoreLastSession,
    kNewTabsAtTop,
    kLayoutMode,
    kAlwaysShowUrlPath,
    kOpenTabIndicators,
    kUnloadedTabIndicators,
    kKeepPinnedTabsLoaded,
    kAutoPictureInPicture,
    kPeekView,
    kAutoPeekView,
    kAutoPeekSameSite,
    kPeekPanelSize,
    kAppearance,
    kAgentAccess,
    kUnstyledOperatingPage,
    kUserSpaceOperations,
    kAgentProfile,
    kSkillInstall,
    kSkillAnswer,
    kSpaceIcon,
    kSpaceTheme,
    kPinScope,
    kArchiveAfter,
    kContentBlockingOn,
    kContentBlockingOff,
    kContentBlockingListOn,
    kContentBlockingListOff,
    kContentBlockingDownload,
    kContentBlockingOpenSource,
    kContentBlockingAdd,
    kContentBlockingRemove,
    kSaveUrlRules,
    kSyncPaneShow,
    kSyncPaneHide,
    kSyncNow,
    kSyncSetUp,
    kSyncSignIn,
    kSyncKeyRetry,
    kSyncRemoveThisDevice,
    kSyncReset,
    kSyncSetUpAgain,
    kSyncCleanupRetry,
    kSyncRequestApprove,
    kSyncRequestDeny,
    // The answer to a request to start sync over: the
    // join row's id as `request`, the step's code as `text`.
    kSyncStartOverApprove,
    kSyncStartOverDecline,
    kSyncStartOverAnswerSeen,
    kSyncOpenAccountPage,
    kSyncSetupBegin,
    kSyncSetupCodeSaved,
    kSyncSetupShowAgain,
    kSyncSetupConfirm,
    kSyncSetupRetry,
    kSyncSetupCancel,
    kSyncSetupDone,
    // The pairing pages: kSyncSetupChooseProfile carries the
    // device Profile in profile_id and the account Profile in text ("": a
    // new one); kSyncSetupChooseAccountProfile the account Profile in
    // profile_id, the choice in text and the adopter in request;
    // kSyncSetupChooseSpace the Space in space_id and the account Space in
    // text ("": a new one).
    kSyncSetupChooseProfile,
    kSyncSetupChooseAccountProfile,
    kSyncSetupChooseSpace,
    kSyncSetupPairingContinue,
    kSyncSetupPairingBack,
    kSyncSetupFinish,
    // "Use your account's data".
    kSyncSetupMerge,
    kSyncSetupUseAccount,
    kSyncSetupBackToMethod,
    kSyncSetupReplace,
    kSyncSetupReplaceRetry,
    kSyncSetupRequestApproval,
    kSyncSetupChooseCode,
    kSyncSetupUseCode,
    kSyncSetupJoin,
    // Starting sync over.
    kSyncSetupStartOver,
    kSyncSetupStartOverBack,
    kSyncSetupStartOverAgain,
    kSyncSetupStartOverContinue,
    kSyncSetupStartOverSignInCancel,
    kSyncSetupStartOverCancelRequest,
    kSyncSetupStartOverFinish,
    kSetShortcut,  // A new key, none, or the defaults again.
    kReread        // The client's own, see kRereadMs.
  };
  struct Posted;
  static void RunPosted(void* context);
  void Send();
  // The client's list entry of this profile.
  std::optional<ProfileEntry> Find(const std::string& profile) const;
  // True when the client's list has this profile: the only ids a request of
  // the page may name.
  bool Listed(const std::string& profile) const;
  // The filter list `list_id` in the content blocking state the client has
  // of this listed profile.
  std::optional<SettingsContentBlockingList> FilterList(
      const std::string& profile,
      const std::string& list_id) const;
  // True when a Space uses this listed profile (the count the Profiles list
  // shows; Mac ProfileDetailSettingsView.swift:44-50): its data pages need a
  // Browser, and only a Space can hold one.
  bool HasSpace(const std::string& profile) const;
  // True when `id` is one of the stored Spaces the state lists.
  bool HasStoredSpace(const std::string& id) const;
  // The profile whose settings the state carries: the one the page shows,
  // while the list has it, else the Phi window's used last.
  std::string CardProfile() const;
  void SetEngine(const std::string& profile, const std::string& keyword);
  // At a re-read: the refused pick again, forgotten once it takes or when
  // this was the last read.
  void RetryEngine();
  void DropRetry();
  // What belongs to the window that is going: the card, its reads, its pick
  // and the folder dialog (which goes with its shell and gives no answer,
  // rule 46).
  void Forget();
  void Reread(const std::string& profile, int generation);
  void ChooseFolder(const std::string& profile);
  // "Add skill to...": `which` is a target's id or "all".
  void StartSkillInstall(const std::string& which);
  // The answer to the open question: "replace" or "cancel".
  void AnswerSkillQuestion(bool replace);
  // Installs the queued targets in order until one asks or all are done;
  // then sends the state, with the notice when the install has ended.
  void ContinueSkillInstall();
  void RecordSkillResult(size_t target, const std::string& error);
  // The page's URL rules Save: the edit set against the store, written when
  // there is one and every new target is offered. True when it landed or
  // there was nothing to write.
  bool SaveUrlRules(const std::vector<UrlRuleRow>& rows,
                    const std::vector<std::string>& removed_ids);

  phi_framework::PhiLinuxShellHost* const host_;
  SettingsActions* actions_ = nullptr;
  OneShell one_;
  // The folder dialog that is up (at most one, rule 46): the shell it was
  // asked for and the profile it was asked in, which the answer is written
  // to (Mac captures profileId before the panel, :364).
  phi_framework::ShellId folder_shell_ = 0;
  std::string folder_profile_;
  // The profile the page said it shows (set_profile_show), "" for none.
  std::string shown_;
  // The card whose first data has had its re-reads posted, "" for none; the
  // number of that posting (an earlier one's tasks do nothing) and how many
  // of its reads are still to come.
  std::string reread_for_;
  int reread_generation_ = 0;
  size_t rereads_left_ = 0;
  // A search engine pick the framework refused, as it does while the
  // profile's engine service is loading (phi_framework_impl.cc
  // SetDefaultSearchEngine): tried again at the card's re-reads and shown as
  // picked meanwhile. Profile "" for none.
  std::string retry_profile_;
  std::string retry_keyword_;
  // Engine picks of the page whose tasks have not run yet: a re-read between
  // a pick and its task would send the engine the pick is about to replace.
  size_t picks_posted_ = 0;
  // The profile named in the state being sent, see ProfileCreated.
  std::string created_;
  bool rename_failed_ = false;
  // The page records a shortcut (set_shortcut_recording).
  bool recording_ = false;
  // For the one state being sent, see ShortcutKeyTaken, ShortcutSaveFailed.
  std::optional<phi_framework::PhiShellChord> shortcut_key_;
  bool shortcut_save_failed_ = false;
  // The answer to the last new Space the page asked for, kept in every state
  // after it, named by the page's request ("" before the first).
  std::string space_create_request_;
  bool space_create_ok_ = false;
  // The last answer to an added custom list, in every state of this window
  // after it.
  std::optional<SettingsContentBlockingAdd> content_blocking_add_;
  SettingsView::DeleteFailure delete_failed_ =
      SettingsView::DeleteFailure::kNone;
  // The answer to the change of the pinned tab scope just made, for the one
  // state that follows it ("" otherwise).
  std::string pin_scope_result_;
  // The next state opens the URL rules editor; the answer to the save
  // just asked for ("saved" or "failed") for the one state that follows it.
  bool open_url_rules_ = false;
  std::string url_rules_result_;
  // The profile whose last "Archive tabs after" choice
  // was not saved, "" for none; its card shows the error until a choice of
  // it is saved (Mac TabArchiveSettingsView.swift:88-91).
  std::string archive_failed_;
  // The skill installer's home and the package's skill directory.
  std::string skill_home_;
  std::string skill_dir_;
  // The install in progress (Mac installSkill / installAll): the targets
  // still to do, by index into SkillTargets(), the first of them waiting
  // for an answer while `skill_question_` is set; whether it is "All
  // agents"; what has come of the targets done so far. At most one at a
  // time: a request while one is in progress is dropped.
  std::vector<size_t> skill_queue_;
  std::string skill_question_;
  bool skill_all_ = false;
  std::vector<std::string> skill_succeeded_;
  std::vector<std::string> skill_failed_;
  // The notice of the state being sent: only that one carries it.
  std::vector<std::string> notice_installed_;
  std::vector<std::string> notice_failed_;
  // The Sync pane; its changes send the state.
  SyncPane sync_;
};

}  // namespace phi_client

#endif  // CLIENT_SETTINGS_WINDOW_H_
