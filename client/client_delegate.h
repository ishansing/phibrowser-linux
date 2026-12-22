// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CLIENT_DELEGATE_H_
#define CLIENT_CLIENT_DELEGATE_H_

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/account_avatar.h"
#include "client/agent_drive_table.h"
#include "client/agent_profiles.h"
#include "client/agent_spaces_ui.h"
#include "client/command_host.h"
#include "client/downloads_model.h"
#include "client/feedback_upload.h"
#include "client/http_client.h"
#include "client/nickname_save.h"
#include "client/profile_list.h"
#include "client/reader_channel.h"
#include "client/reader_image_inliner.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/store/custom_shortcuts_file.h"
#include "client/sync_gate.h"

namespace phi_client {

class AgentChannel;
class AgentDevTools;
class ArchiveRestore;
class AutoArchive;
class AutoArchiver;
class AuthSession;
class AuthWiring;
struct DataCoreHost;
class DefaultBrowser;
class FreshSignInOpener;
class LinkOpener;
class FrameworkTabBackend;
class ContentBlockingBackend;
class HistoryBackend;
class OnboardingWindow;
class AboutWindow;
class SettingsWindow;
class TabArchiveStore;
class LinuxShellController;
class SyncInputs;
class Telemetry;
class TelemetryPorts;
struct DataCoreHost;
struct SyncHostConfig;

// The framework calls the start-up and account code makes, apart from the
// instance and command ones: a seam so a unit test needs no framework.
class FrameworkPort {
 public:
  virtual ~FrameworkPort() = default;
  virtual void SetPeekPreferences(bool enabled, bool auto_enabled) = 0;
  // PhiFramework::SetAutoPeekSameSiteLinks (phi_framework_api.h:2082-2090).
  virtual void SetAutoPeekSameSiteLinks(bool enabled) = 0;
  // phi_framework_api.h:856-867.
  virtual void MarkSignOutSessionDiscard() = 0;
  virtual void ConsumeSignOutSessionDiscard() = 0;
  virtual void SetMetricsReportingEnabled(bool enabled) = 0;
  // PhiFramework::SetNewTabOpensOmnibox (phi_framework_api.h:1026-1038).
  virtual void SetNewTabOpensOmnibox(bool enabled) = 0;
  // PhiFramework::SetAppearance (phi_framework_api.h:1966-1975): 0 System,
  // 1 Light, 2 Dark.
  virtual void SetAppearance(int appearance) = 0;
  // PhiFramework::SetRestoreOnStartup (phi_framework_api.h:1352-1357): the
  // profile's startup preference, and the app-wide cold-start switch; a no-op
  // for a profile that is not loaded.
  virtual void SetRestoreOnStartup(const std::string& profile_id,
                                   bool restore) = 0;
  // PhiFramework::ListSearchEnginesJson / SetDefaultSearchEngine
  // (phi_framework_api.h:973-982); the text is copied.
  virtual std::string ListSearchEnginesJson(const std::string& profile) = 0;
  virtual bool SetDefaultSearchEngine(const std::string& profile,
                                      const std::string& keyword) = 0;
  // PhiFramework::DownloadDirectoryUtf8 / SetDownloadDirectory
  // (phi_framework_api.h:983-988); the text is copied. "" for a profile that
  // is not loaded.
  virtual std::string DownloadDirectory(const std::string& profile) = 0;
  virtual bool SetDownloadDirectory(const std::string& profile,
                                    const std::string& dir) = 0;
  // PhiFramework::ListProfilesJson (phi_framework_api.h:952-956); the text
  // is copied.
  virtual std::string ListProfilesJson() = 0;
  // PhiFramework::CreateProfile (phi_framework_api.h:958-960): asynchronous,
  // the answer is OnProfileCreated.
  virtual void CreateProfile(const std::string& display_name) = 0;
  // PhiFramework::RenameProfile (phi_framework_api.h:966-968): no result;
  // the caller reads the list again.
  virtual void RenameProfile(const std::string& profile_id,
                             const std::string& display_name) = 0;
  // PhiFramework::DeleteProfile (phi_framework_api.h:962-964): no result,
  // and it refuses nothing (it closes the profile's Browsers and deletes);
  // the caller guards and reads the list again.
  virtual void DeleteProfile(const std::string& profile_id) = 0;
  // PhiFramework::CloseBrowserWindow.
  virtual void CloseBrowserWindow(int64_t window_id) = 0;
  // PhiFramework::FetchFeedbackSystemLogs (phi_framework_api.h:1570-1576):
  // asynchronous, OnFeedbackSystemLogs answers; false when nothing will.
  virtual bool FetchFeedbackSystemLogs(int64_t window_id, int request_id) = 0;
  // PhiFramework::RequestBrowser for a Browser in the Incognito Space's
  // off-the-record session (WindowKind::kSpace, incognito); its token, 0 if
  // refused. The embedded sign-in runs in it (Windows
  // phi_coordinator.cc:5331-5353).
  virtual uint64_t RequestIncognitoSpaceBrowser() = 0;
};

// The onboarding window, as far as the access state needs it: the second
// kind of shell window of the Linux shell interface (version 13), client/
// onboarding_window.h. A library with no presenter (a unit test, a framework
// with no shell interface) resolves and records access but never withholds.
class OnboardingPresenter {
 public:
  virtual ~OnboardingPresenter() = default;
  // Opens the window, or moves it to `page`.
  virtual void Show(OnboardingPage page) = 0;
  virtual void Close() = 0;
  // Puts the window that is up in front, on its page.
  virtual void Raise() = 0;
};

// The client's PhiFrameworkDelegate (what PhiClientCreateDelegate returns).
// It keeps the framework, asks the shell controller to open the shell when the
// first profile loads, and forwards the browser window callbacks (created,
// show, closing) that decide which instance the shell presents.
class ClientDelegate : public phi_framework::PhiFrameworkDelegate,
                       public AgentProfileHost {
 public:
  // `shell` is the Linux shell controller, or null when the framework did not
  // bind a shell (then there is nothing to open). It outlives the delegate.
  void SetShell(LinuxShellController* shell);

  // The tab backend to hand the framework to when OnFrameworkReady delivers
  // it (null: none). It outlives the delegate.
  void SetTabBackend(FrameworkTabBackend* backend);

  // Makes OnFrameworkReady open the account's local store under the user
  // data directory and turn on Spaces in the shell. The library's entry
  // point sets it; a unit test that does not want a store on disk does not.
  void EnableSpaces() { spaces_enabled_ = true; }

  // Turns on the browser access state: at OnFrameworkReady the
  // saved session, the guest choice and `args` (--skip-onboarding) decide
  // whether a Phi window may open, and which account's data is open. The
  // library's entry point passes the process's command line; needs
  // EnableSpaces.
  void EnableAccess(std::vector<std::string> args);
  // The process's exact command line (the Linux shell interface's
  // GetCommandLineArguments); before OnFrameworkReady. --skip-onboarding is
  // read from it and from nothing else.
  void SetCommandLine(std::vector<std::string> args) {
    args_ = std::move(args);
  }
  // Called by the library entry point with the objects the sign-in uses: the
  // onboarding window (to set page state), and the sink that opens one of the
  // consent links.
  void SetOnboardingWindow(OnboardingWindow* window) { onboarding_ = window; }
  // The settings window: its page's intents (sign out) end in the
  // access state. Outlives the delegate; null: none.
  void SetSettingsWindow(SettingsWindow* window) { settings_ = window; }
  // The About window: its links open tabs through the
  // shell.
  void SetAboutWindow(AboutWindow* window);
  // The onboarding window. Without one, access is not enforced (see
  // OnboardingPresenter). Outlives the delegate.
  void SetOnboardingPresenter(OnboardingPresenter* presenter) {
    presenter_ = presenter;
  }
  // The Auth0 session, null while there is none (no HTTP client yet): the
  // access state then sees no saved session. Outlives the delegate.
  void SetAuthSession(AuthSession* auth) { auth_ = auth; }
  // Makes the session at OnFrameworkReady, when the user data directory is
  // known. Outlives the delegate; null: no sign-in.
  void SetAuthWiring(AuthWiring* wiring) { wiring_ = wiring; }
  // Opens the consent links in the system's browser; null: they open nowhere.
  // Outlives the delegate.
  void SetLinkOpener(LinkOpener* links) { links_ = links; }
  // The settings window's default-browser card: its state, its
  // reads and its set. Its changes refresh the settings
  // window. Outlives the delegate or is replaced first (null
  // forgets it); null: the card is never read and the button asks nothing.
  void SetDefaultBrowser(DefaultBrowser* browser);
#ifdef PHI_CLIENT_OVERLAY_DEMO
  // The demo's H chord (client/demo/overlay_demo.h): Auto Archive's T2 scan.
  void DemoAutoArchiveScanSoon();
#endif
  // The agent control channel: started at OnFrameworkReady with
  // the framework's DevTools calls and the user data directory, and told
  // the master switch whenever the application settings change. Outlives
  // the delegate; null: none.
  void SetAgentChannel(AgentChannel* channel) { agent_channel_ = channel; }
  // Where the agents' saved articles take their images from. Outlives the
  // delegate; null: nowhere.
  void SetReaderImageFetcher(ReaderImageFetcher* images) {
    agent_browsers_.set_image_fetcher(images);
  }
  // Starts the browser's log file in a user data directory
  // (client/log_file.h). Called first at OnFrameworkReady, so
  // the client's lines from then on are in the file; only with a framework
  // (the browser process) and a directory. Unset: no log file.
  void SetLogFileStarter(std::function<void(const std::string&)> starter) {
    log_file_starter_ = std::move(starter);
  }
  // For a unit test: stand-ins for the framework calls and the instance host.
  void SetFrameworkPortForTest(FrameworkPort* port) { port_override_ = port; }
  // For a unit test: opens the account's store (the raw account id, "" the
  // guest) in place of OpenCoreSpaceSource.
  void SetSpaceSourceOpenerForTest(
      std::function<std::unique_ptr<SpaceSource>(const std::string&)> opener) {
    space_source_opener_ = std::move(opener);
  }
  void SetInstanceHostForTest(InstanceHost* host) {
    instances_override_ = host;
  }
  // For a unit test: the HTTP client the feedback upload uses instead of
  // the sign-in's (AuthWiring::http).
  void SetFeedbackHttpForTest(HttpClient* http) { feedback_http_ = http; }
  // The analytics configuration file: beside the
  // executable in the product (phi_client_main.cc); "" (the default) reads
  // nothing and reports nothing.
  void SetTelemetryConfigPath(std::string path) {
    telemetry_config_path_ = std::move(path);
  }
  // For a unit test: the HTTP client the analytics use instead of the
  // sign-in's (AuthWiring::http).
  void SetTelemetryHttpForTest(HttpClient* http) { telemetry_http_ = http; }
  // The analytics, made at OnFrameworkReady once the access state is
  // resolved; null before, or without an HTTP client.
  Telemetry* telemetry() { return telemetry_.get(); }
  // At exit: the analytics' queue to its file, once; no
  // network, no wait.
  void WriteTelemetrySpoolAtExit();
  // The HTTP client of the avatar's fetches and of
  // the onboarding's nickname save, which use the same.
  void SetAvatarHttpForTest(HttpClient* http) { avatar_http_ = http; }
  // For a unit test: the framework calls of the reader channel.
  void SetReaderPortForTest(ReaderChannelPort* port) {
    reader_port_override_ = port;
  }
  // For a unit test: the framework calls of the drive table.
  void SetDriveTablePortForTest(AgentDriveTablePort* port) {
    drive_port_override_ = port;
  }
  // For a unit test: the framework's history calls.
  void SetHistoryBackendForTest(HistoryBackend* backend) {
    history_backend_override_ = backend;
  }
  // For a unit test: the framework's content blocking calls.
  void SetContentBlockingBackendForTest(ContentBlockingBackend* backend) {
    content_blocking_backend_override_ = backend;
  }
  // The wall clock (ms since 1970) the archive store's times come from;
  // the system's by default.
  void SetWallClockForTest(std::function<int64_t()> clock) {
    wall_clock_ = std::move(clock);
  }
  // For a unit test: the framework's RestoreTabs as the Archived Tabs
  // restore calls it (window, order, groups, splits; the answer's text).
  using RestoreTabsCall = std::function<std::string(int64_t,
                                                    const std::string&,
                                                    const std::string&,
                                                    const std::string&)>;
  void SetArchiveRestoreTabsForTest(RestoreTabsCall call) {
    restore_tabs_override_ = std::move(call);
  }
  // For a unit test: sees what each opened store is given of the client
  // (its profile functions), the opener above or not.
  void SetDataCoreHostProbeForTest(
      std::function<void(const DataCoreHost&)> probe) {
    data_core_host_probe_ = std::move(probe);
  }
  // Which user tab an agent drives, and the user's take-backs, null before
  // OnFrameworkReady gave a framework.
  AgentDriveTable* agent_drives() const { return drives_.get(); }
  // The extension message channel, null before
  // OnFrameworkReady gave a framework. RequestArticle asks the Reader
  // extension for a tab's article.
  ReaderChannel* reader() const { return reader_.get(); }
  // The access state, null unless EnableAccess ran and the framework is
  // ready. The onboarding window's page actions end here.
  AccessController* access() const;
  // The fresh sign-in of the signed-in account in a window of its own,
  // made with the auth session when the framework
  // is ready; null before or without a session.
  FreshSignInOpener* fresh_sign_in() const { return fresh_sign_in_.get(); }

  // The framework given to OnFrameworkReady, null before.
  phi_framework::PhiFramework* framework() const { return framework_; }

  ClientDelegate();
  ~ClientDelegate() override;

  void OnFrameworkReady(phi_framework::PhiFramework* framework,
                        const char* user_data_dir_utf8) override;
  void OnProfileLoaded(const char* profile_id) override;
  // Lazy Space restore at a cold start: the shell controller answers from
  // the session restore record.
  void OnColdStartRestorePlan(phi_framework::ColdStartPlan* plan,
                              bool* armed) override;
  void OnColdStartParkedWindows(const char* parked_json,
                                const char* reporting_profile) override;
  void OnColdStartReplayedWindows(const char* reporting_profile,
                                  const int32_t* window_ids,
                                  int count) override;
  void OnWindowCloseSetSettled(const char* close_id) override;
  void OnGhostWindowRebuildFailed(
      const char* profile_basename,
      int32_t window_id,
      phi_framework::GhostRebuildFailure reason) override;
  void OnProfileCreated(const char* profile_id) override;
  void OnBrowserWindowCreated(
      const phi_framework::WindowCreation& creation) override;
  void OnHostedWindowShow(int64_t window_id,
                          bool activate,
                          bool* handled) override;
  void OnHostedWindowFullscreen(int64_t window_id,
                                bool fullscreen,
                                int x,
                                int y,
                                int width,
                                int height,
                                bool* handled) override;
  void GetAutoPictureInPicturePreferences(bool* enabled,
                                          bool* park_at_edge) override;
  void OnBrowserWindowClosing(int64_t window_id) override;
  void OnPlaceholderModeChanged(int64_t window_id, bool entered) override;
  void OnWindowChanged(const phi_framework::WindowSnapshotView& snapshot,
                       phi_framework::WindowChangeReason reason) override;
  void OnTabLoadProgress(int64_t window_id,
                         int64_t tab_id,
                         double progress) override;
  void OnOmniboxResults(int64_t window_id, const char* json) override;
  // The History tabs' pages' answers and change notices
  // (phi_framework_api.h:795-812): the shell controller routes them.
  void OnHistoryReply(int64_t request_id,
                      int status,
                      const char* payload) override;
  void OnHistoryChanged(const char* profile_id, int change) override;
  // The answers to the client's content blocking requests and the change
  // notices (phi_framework_api.h:749-765), for the shell controller's model.
  void OnContentBlockingReply(int64_t request_id,
                              bool success,
                              const char* payload) override;
  void OnContentBlockingChanged(const char* profile_id) override;
  // The user opened `tab_id` from a link of `opener_tab_id`.
  void OnUserOpenedLinkTab(int64_t window_id,
                           int64_t tab_id,
                           int64_t opener_tab_id,
                           const char* opener_search_terms) override;
  // The extensions of `window_id`'s profile (or its action states) changed:
  // the shell controller reads them again.
  void OnExtensionsChanged(int64_t window_id) override;
  // An extension's message (phi_framework_api.h:620-630): the reader
  // channel answers it before this returns.
  void OnExtensionMessage(const char* request_id,
                          const char* sender_id,
                          const char* type,
                          const char* payload_json) override;
  // The page's own menu row "Open in reading mode" (phi_framework_api.h
  // OnOpenReaderView, a session tab id): the shell controller enters Reader
  // View for that tab.
  void OnOpenReaderView(int64_t window_id, int64_t tab_id) override;
  // "Open Link in Split View" on a link in a hosted surface's page
  // (phi_framework_api.h OnOpenLinkAsSplitFromSurface): the shell
  // controller pairs a Reader panel's page with the link.
  void OnOpenLinkAsSplitFromSurface(int64_t surface_window_id,
                                    int64_t surface_tab_id,
                                    const char* url) override;
  // Chromium's distillability verdict for a tab (phi_framework_api.h
  // OnTabDistillable): the address bar's Reader View button.
  void OnTabDistillable(int64_t window_id,
                        int tab_id,
                        bool distillable) override;
  // A Reader extraction the agent tasks started finished
  // (phi_framework_api.h:607-613): the tasks answer from it.
  void OnReaderArticleExtracted(int request_id, const char* json) override;
  // A URL rule marked "ask every time" matched; the shell controller shows
  // the Space chooser.
  void OnAskSpaceForURL(const char* url,
                        const char* default_space_id,
                        int64_t source_window_id,
                        bool source_is_new_tab) override;
  // A silent Space URL rule matched; the shell controller surfaces the
  // Space and opens the URL there.
  void OnRouteURLToSpace(const char* space_id,
                         const char* url,
                         int64_t source_window_id) override;
  // A Space chosen in the page context menu's "Open Link in Space": the link
  // opens there by the path of a routed URL.
  void OnOpenLinkInSpace(int64_t source_window_id,
                         const char* space_id,
                         const char* url) override;
  // The framework routed a navigation typed into a new tab straight to
  // another Browser; the shell controller resets that new tab.
  void OnRefreshNewTab(int64_t window_id) override;
  // The Auth0 redirect of the embedded sign-in (phi_framework_api.h:626-635):
  // taken when it is this application's, which cancels the navigation.
  void OnAuthCallbackUrl(const char* url, bool* taken) override;
  // Chromium asked for the feedback form (phi_framework_api.h:635-639): the
  // shell shows it in the Phi window the user is looking at.
  void OnShowFeedbackRequested() override;
  // The answer to FetchFeedbackSystemLogs (:641-645).
  void OnFeedbackSystemLogs(int request_id, const char* text) override;
  // The operating mask's reports (phi_framework_api.h:508-534): the drive
  // table keeps them.
  void OnAgentDroveUserSpaceTab(int64_t tab_id,
                                int64_t window_id,
                                int64_t session_id) override;
  void OnAgentObservedUserSpaceTab(int64_t tab_id,
                                   int64_t window_id,
                                   int64_t session_id) override;
  void OnAgentStoppedUserSpaceTab(int64_t tab_id, int64_t session_id) override;
  void OnUnhandledPageKey(int64_t window_id,
                          int vk,
                          bool ctrl,
                          bool shift,
                          bool alt,
                          bool* handled) override;

 private:
  struct Account;
  struct AboutLinks;
  struct FeedbackLink;
  struct AvatarLink;
  struct FreshSignInLink;
  struct NicknameLink;
  struct ReaderLink;
  struct DriveLink;
  struct HistoryLink;
  struct ContentBlockingLink;
  struct ArchiveLink;
  struct ArchivePagesLink;
  struct ArchiveRestoreLink;
  // Every stored Space of `profile_id` (id -> name); nullopt when the
  // account's store cannot list them. What Archived Tabs lists and its
  // restore checks a target against.
  std::optional<std::map<std::string, std::string>> StoredSpacesOf(
      const std::string& profile_id);
  InstanceHost* instances();
  FrameworkPort* port();
  // The reader channel's framework calls (the test's stand-in when set);
  // null before the framework is ready.
  ReaderChannelPort* reader_port();
  // "Restore last session": the stored value to `profile_id`, or to
  // every loaded profile when it is null (Windows phi_coordinator.cc:685,
  // PushRestorePreference :4201-4223).
  void PushRestoreLastSession(const char* profile_id);
  // Opens the store of `account_id` (empty: the guest account) and gives it
  // to the shell; the old one closes. No Phi window is open then.
  void OpenDataAccount(const std::string& account_id);
  // Try Again of the data core's "couldn't be opened" dialog: the account
  // that is open, opened again in place; the
  // Phi windows stay (LinuxShellController::ReplaceStore).
  void ReopenDataAccount();
  // The store of `wanted` (empty: the guest account), opened.
  std::unique_ptr<SpaceSource> OpenSpaceSource(const std::string& wanted);
  // Auto Archive and the archive restore follow the account's store.
  void StoreChangedForArchives();
  // The synced settings follow the store that was just opened: before any
  // Phi window of its account is built.
  void FollowSyncedSettings();
  // The sync of the account's store: the
  // configuration of the mount of `wanted` that OpenSpaceSource opens (null:
  // the guest, a process that may not sync, no session or no UI poster),
  // the sign-in into the live mount and the Phi windows' activation.
  std::shared_ptr<const SyncHostConfig> SyncConfigFor(const std::string& wanted,
                                                      const DataCoreHost& host);
  bool SyncAccountSignedIn() const;
  // The Sync pane: whether this process offers
  // sync (the plan made at the first store); the pane's source on the
  // current account's mount (null for the guest, without a sync host and
  // when not offered); the settings window told of a replaced store.
  bool SyncOffered() const;
  std::unique_ptr<SyncPaneSource> OpenSyncPane();
  void TellSettingsOfSyncHost();
  void TellSyncOfSignIn(bool signed_in_before,
                        const std::shared_ptr<SyncInputs>& inputs_before);
  void OnPhiWindowActive(bool active);
  // Reads the framework's profile list again and sends the settings window
  // the new state.
  // `loaded`, when given, is a profile that has just finished loading.
  // `created`, when given, is the profile the user asked for that has just
  // been made: the settings page selects it.
  // `wall_clock_`, or the system's, in ms since 1970.
  int64_t WallClockMs() const;
  void RefreshProfiles(const char* loaded = nullptr,
                       const char* created = nullptr);
  // The settings page asked for a profile named `name` (Mac
  // ProfileManager.createProfile, ProfileManager.swift:217-247): the
  // list is read again, the name checked again, the framework asked. One
  // request at a time. `for_shell` non-zero: the New Space form of that Phi
  // window asked; the new profile becomes its choice.
  void RequestProfile(const std::string& name,
                      phi_framework::ShellId for_shell = 0);
  // The settings page asked to rename `profile_id` (Mac
  // ProfilesSettingsView.swift:336-352): the list is read again, the name
  // checked again (the profile's own excepted), an unchanged name calls
  // nothing, and the list read after the call says whether the name took.
  void RenameProfileRequest(const std::string& profile_id,
                            const std::string& name);
  // The Shortcuts pane asked for `state` of command `id` (nullopt: the
  // defaults). A command that has no row there, or a key no recorder may
  // send, changes nothing; the command's own default key is no override (Mac
  // Shortcuts+Custom.swift:401-413). Written to the account's file first; a
  // write that fails is told to the page and leaves the keys as they were
  // (Mac ShortcutConfiguration.swift:192-202).
  void SetShortcutRequest(int id, std::optional<ShortcutOverride> state);
  // The settings page asked to delete `profile_id`, or,
  // with `for_shell` non-zero, the app menu of that Phi window did:
  // the same guards; a failure is told where it was
  // asked.
  void DeleteProfileRequest(const std::string& profile_id,
                            phi_framework::ShellId for_shell = 0);
  // Today's deletion, for a store that does not handle it: the framework
  // call, the list read back, then PinStore::ForgetProfile. False when the
  // framework did not take it (the failure is reported).
  bool DeleteNativeProfile(const std::string& profile_id,
                           phi_framework::ShellId for_shell);
  void ReportDeletionFailure(SettingsView::DeleteFailure why,
                             phi_framework::ShellId for_shell);
  // The profile list with each profile's count of the Phi windows' Spaces.
  std::vector<ProfileEntry> ProfileEntries() const;
  // AgentProfileHost: an agent's
  // profiles.create and .rename, through the page's paths.
  const ProfileList& AgentProfileList() override;
  void CreateAgentProfile(const std::string& name, Created done) override;
  bool RenameAgentProfile(const std::string& profile_id,
                          const std::string& name) override;
  // Asks the framework for the next waiting agent creation once no creation
  // is in flight: OnProfileCreated names no request, so one at a time is
  // what tells whose answer it is. A name taken by then makes nothing.
  void StartAgentCreate();

  phi_framework::PhiFramework* framework_ = nullptr;
  FrameworkCommandHost commands_;
  FrameworkDownloadsSource downloads_;
  FrameworkInstanceHost instance_host_;
  // The framework calls of the agent tasks.
  FrameworkAgentBrowsers agent_browsers_;
  // The DevTools calls the agent's pages are recoloured through; the shell
  // controller is given it.
  std::unique_ptr<AgentDevTools> agent_page_devtools_;
  std::unique_ptr<SpaceSource> space_source_;
  std::function<std::unique_ptr<SpaceSource>(const std::string&)>
      space_source_opener_;
  // Auto Archive's store of the same data account,
  // opened and closed with `space_source_`; closed when its file cannot be
  // used.
  std::unique_ptr<TabArchiveStore> archive_;
  // The open data account's custom shortcuts, read when the account opens
  // and handed to the shell.
  CustomShortcutsFile custom_shortcuts_;
  // The time a change of its setting is stored with; the system's when
  // unset (SetWallClockForTest).
  std::function<int64_t()> wall_clock_;
  RestoreTabsCall restore_tabs_override_;
  std::function<void(const DataCoreHost&)> data_core_host_probe_;
  bool spaces_enabled_ = false;
  LinuxShellController* shell_ = nullptr;
  FrameworkTabBackend* tab_backend_ = nullptr;
  bool access_enabled_ = false;
  std::vector<std::string> args_;
  OnboardingPresenter* presenter_ = nullptr;
  OnboardingWindow* onboarding_ = nullptr;
  SettingsWindow* settings_ = nullptr;
  AuthSession* auth_ = nullptr;
  AuthWiring* wiring_ = nullptr;
  // Sync (SyncConfigFor): decided once, at the first store; the inputs of
  // the mount opened last.
  std::optional<SyncPlan> sync_plan_;
  std::shared_ptr<SyncInputs> sync_inputs_;
  PhiWindowFocus sync_focus_;
  LinkOpener* links_ = nullptr;
  DefaultBrowser* default_browser_ = nullptr;
  AgentChannel* agent_channel_ = nullptr;
  std::function<void(const std::string&)> log_file_starter_;
  FrameworkPort* port_override_ = nullptr;
  InstanceHost* instances_override_ = nullptr;
  std::unique_ptr<FrameworkPort> port_;
  // The one list of profiles.
  ProfileList profiles_;
  // CreateProfile was asked and OnProfileCreated has not come yet; by the
  // Phi window `create_for_` (0: the settings window).
  bool create_pending_ = false;
  phi_framework::ShellId create_for_ = 0;
  // An agent's creations not yet asked of the framework, in order, and the
  // answer of the one in flight (set: create_pending_ is the agent's).
  struct AgentCreate {
    std::string name;
    Created done;
    // The data core's creation: asked again when its
    // turn comes; false makes nothing (Mac DataCoreProfiles.swift:325-
    // 329 checks the account right before the creation).
    std::function<bool()> still_current;
  };
  std::deque<AgentCreate> agent_creates_;
  Created agent_create_done_;
  // The page's (or a New Space form's) request that came while an agent's
  // creation was in flight: asked right after that one is answered.
  struct PageCreate {
    std::string name;
    phi_framework::ShellId for_shell = 0;
  };
  std::optional<PageCreate> page_create_waiting_;
  std::string user_data_dir_;
  std::string data_account_;
  // Every Browser the framework announced and has not closed.
  std::set<int64_t> browsers_;
  bool store_open_ = false;
  std::unique_ptr<Account> account_;
  std::unique_ptr<AboutLinks> about_links_;
  // The feedback form's account, logs and queue.
  std::unique_ptr<FeedbackLink> feedback_link_;
  // The feedback upload: with the session, for the signed-in
  // account; after feedback_link_, whose upload port it uses.
  HttpClient* feedback_http_ = nullptr;
  std::unique_ptr<FeedbackUploader> feedback_uploader_;
  // The analytics, with their ports.
  std::string telemetry_config_path_;
  HttpClient* telemetry_http_ = nullptr;
  std::unique_ptr<TelemetryPorts> telemetry_ports_;
  std::unique_ptr<Telemetry> telemetry_;
  // The account's picture on the avatar button: with the session; its
  // link first, which it uses.
  HttpClient* avatar_http_ = nullptr;
  std::unique_ptr<AvatarLink> avatar_link_;
  // The fresh sign-in: the link outlives the opener it serves.
  std::unique_ptr<FreshSignInLink> fresh_sign_in_link_;
  std::unique_ptr<FreshSignInOpener> fresh_sign_in_;
  std::unique_ptr<AccountAvatar> avatar_;
  // The onboarding name step's save at the account service: with the
  // session, over the avatar's HTTP client; its link first, which it uses.
  std::unique_ptr<NicknameLink> nickname_link_;
  std::unique_ptr<NicknameSave> nickname_save_;
  // The extension message channel; its link first, which it uses.
  ReaderChannelPort* reader_port_override_ = nullptr;
  std::unique_ptr<ReaderLink> reader_link_;
  std::unique_ptr<ReaderChannel> reader_;
  // The History pages' framework calls, given to the shell (the test's
  // stand-in when set; null before the framework is ready).
  HistoryBackend* history_backend();
  HistoryBackend* history_backend_override_ = nullptr;
  std::unique_ptr<HistoryLink> history_link_;
  // The framework's content blocking calls, given to the shell as the
  // History pages' are.
  ContentBlockingBackend* content_blocking_backend();
  ContentBlockingBackend* content_blocking_backend_override_ = nullptr;
  std::unique_ptr<ContentBlockingLink> content_blocking_link_;
  // The drive table; its link first, which it uses.
  AgentDriveTablePort* drive_port_override_ = nullptr;
  std::unique_ptr<DriveLink> drive_link_;
  std::unique_ptr<AgentDriveTable> drives_;
  // Auto Archive's scan: with the framework and the
  // shell; its link first, which it uses. Told when the store, a setting or
  // a window's active tab changes.
  // The archiver is the scan's sink: after the link,
  // before the scan.
  std::unique_ptr<ArchiveLink> archive_link_;
  // What the History pages' Archived Tabs read (archive_pages.h): this
  // account's archive store, the closes in flight and the stored Spaces.
  std::unique_ptr<ArchivePagesLink> archive_pages_link_;
  std::unique_ptr<AutoArchiver> auto_archiver_;
  std::unique_ptr<AutoArchive> auto_archive_;
  // The Archived Tabs restore (archive_restore.h):
  // built with Auto Archive, told when the store changes, stopped when the
  // delegate ends; its link first, which it uses.
  std::unique_ptr<ArchiveRestoreLink> archive_restore_link_;
  std::unique_ptr<ArchiveRestore> archive_restore_;
  // The sync configuration's fresh sign-in reaches the opener
  // only while this holds. Declared last, so destroyed first: a mount that
  // ends while the members go (space_source_ outlives fresh_sign_in_)
  // reads no destroyed member.
  std::shared_ptr<bool> sync_sign_in_alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_CLIENT_DELEGATE_H_
