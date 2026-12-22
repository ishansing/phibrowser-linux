// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/client_delegate.h"

#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <vector>
#include "client/access_controller.h"
#include "client/agent_autoview.h"
#include "client/agent_capture_files.h"
#include "client/agent_channel.h"
#include "client/agent_drive_table.h"
#include "client/agent_page_theme.h"
#include "client/agent_user_space.h"
#include "client/archive_pages.h"
#include "client/archive_restore.h"
#include "client/auto_archive.h"
#include "client/auto_archiver.h"
#include "client/build_capabilities.h"
#include "client/footer_buttons.h"
#include "client/space_host.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <utility>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/about_window.h"
#include "client/access_state.h"
#include "client/account_avatar.h"
#include "client/auth_json.h"
#include "client/auth_session.h"
#include "client/auth_wiring.h"
#include "client/cached_secret_store.h"
#include "client/channel.h"
#include "client/content_blocking.h"
#include "client/content_blocking_state.h"
#include "client/default_browser.h"
#include "client/feedback_job.h"
#include "client/feedback_ui.h"
#include "client/feedback_upload.h"
#include "client/framework_tab_backend.h"
#include "client/fresh_sign_in_opener.h"
#include "client/history_page.h"
#include "client/http_client.h"
#include "client/layout_mode.h"
#include "client/link_opener.h"
#include "client/linux_shell_controller.h"
#include "client/locale_region.h"
#include "client/log_file.h"
#include "client/nickname_save.h"
#include "client/onboarding_window.h"
#include "client/oobe_analytics.h"
#include "client/overlay_content.h"
#include "client/phi_version.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/reader_channel.h"
#include "client/search_engines.h"
#include "client/settings_window.h"
#include "client/shell_json.h"
#include "client/shortcut_pane.h"
#include "client/shortcut_table.h"
#include "client/sign_in_wait.h"
#include "client/skill_installer.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/custom_shortcuts_file.h"
#include "client/store/data_core/account_sync.h"
#include "client/store/data_core_host.h"
#include "client/store/global_preferences_file.h"
#include "client/store/sync_pane_source.h"
#include "client/store/tab_archive_store.h"
#include "client/store/telemetry_uploader.h"
#include "client/sync_gate.h"
#include "client/synced_settings.h"
#include "client/telemetry_identity.h"
#include "client/telemetry_launch_events.h"
#include "client/telemetry_properties.h"
#include "client/url_rule_store.h"

#ifdef PHI_CLIENT_OVERLAY_DEMO
#include "client/demo/overlay_demo.h"
#include "client/peek.h"
#endif

namespace phi_client {

namespace {

// Whether "Auto picture-in-picture" is on (see kAutoPictureInPictureMode).
bool AutoPictureInPictureOn(const GlobalPreferences& preferences) {
  return preferences.StringSetting(kAutoPictureInPictureMode) != "off";
}

// The window's active tab for Auto Archive: a Reader View surface counts as
// the tab it was opened from (as CopyWindowSnapshot shows it); 0 for none.
int32_t ActiveTabOf(const phi_framework::WindowSnapshotView& snapshot) {
  for (size_t i = 0; i < snapshot.tab_count; ++i) {
    const phi_framework::TabSnapshotView& tab = snapshot.tabs[i];
    if (tab.active) {
      return tab.surface == phi_framework::TabSurface::kContent
                 ? tab.id.value
                 : tab.origin.value;
    }
  }
  return 0;
}

class PhiFrameworkPort final : public FrameworkPort {
 public:
  explicit PhiFrameworkPort(phi_framework::PhiFramework* framework)
      : framework_(framework) {}
  void SetPeekPreferences(bool enabled, bool auto_enabled) override {
    framework_->SetPeekPreferences(enabled, auto_enabled);
  }
  void SetAutoPeekSameSiteLinks(bool enabled) override {
    framework_->SetAutoPeekSameSiteLinks(enabled);
  }
  void MarkSignOutSessionDiscard() override {
    framework_->MarkSignOutSessionDiscard();
  }
  void ConsumeSignOutSessionDiscard() override {
    framework_->ConsumeSignOutSessionDiscard();
  }
  void SetMetricsReportingEnabled(bool enabled) override {
    framework_->SetMetricsReportingEnabled(enabled);
  }
  void SetNewTabOpensOmnibox(bool enabled) override {
    framework_->SetNewTabOpensOmnibox(enabled);
  }
  void SetAppearance(int appearance) override {
    framework_->SetAppearance(appearance);
  }
  void SetRestoreOnStartup(const std::string& profile_id,
                           bool restore) override {
    framework_->SetRestoreOnStartup(profile_id.c_str(), restore);
  }
  bool FetchFeedbackSystemLogs(int64_t window_id, int request_id) override {
    return framework_->FetchFeedbackSystemLogs(window_id, request_id);
  }
  std::string ListSearchEnginesJson(const std::string& profile) override {
    const char* json = framework_->ListSearchEnginesJson(profile.c_str());
    return json ? json : "";
  }
  bool SetDefaultSearchEngine(const std::string& profile,
                              const std::string& keyword) override {
    return framework_->SetDefaultSearchEngine(profile.c_str(), keyword.c_str());
  }
  std::string DownloadDirectory(const std::string& profile) override {
    const char* dir = framework_->DownloadDirectoryUtf8(profile.c_str());
    return dir ? dir : "";
  }
  bool SetDownloadDirectory(const std::string& profile,
                            const std::string& dir) override {
    return framework_->SetDownloadDirectory(profile.c_str(), dir.c_str());
  }
  std::string ListProfilesJson() override {
    const char* json = framework_->ListProfilesJson();
    return json ? json : "";
  }
  void CreateProfile(const std::string& display_name) override {
    framework_->CreateProfile(display_name.c_str());
  }
  void RenameProfile(const std::string& profile_id,
                     const std::string& display_name) override {
    framework_->RenameProfile(profile_id.c_str(), display_name.c_str());
  }
  void DeleteProfile(const std::string& profile_id) override {
    framework_->DeleteProfile(profile_id.c_str());
  }
  void CloseBrowserWindow(int64_t window_id) override {
    framework_->CloseBrowserWindow(window_id);
  }
  uint64_t RequestIncognitoSpaceBrowser() override {
    phi_framework::CreateRequest request;
    request.kind = phi_framework::WindowKind::kSpace;
    request.incognito = true;
    return framework_->RequestBrowser(request).value;
  }

 private:
  phi_framework::PhiFramework* framework_;
};

// Chromium's metrics client id, read into a client-owned string (header
// rule 64: 36 characters). More than kMaxLength is no id: nothing is kept.
class MetricsClientIdSink final : public phi_framework::PhiStringSink {
 public:
  explicit MetricsClientIdSink(std::string* out) : out_(out) {}
  void Append(const char* data, size_t length) override {
    if (!data || overflow_ || length > kMaxLength - out_->size()) {
      overflow_ = true;
      out_->clear();
      return;
    }
    out_->append(data, length);
  }

 private:
  static constexpr size_t kMaxLength = 64;
  std::string* out_;
  bool overflow_ = false;
};

// The framework's word for a status (phi_framework_api.h), which the state
// was read from and the settings page gets.
const char* ContentBlockingStatusName(ContentBlockingState::Status status) {
  switch (status) {
    case ContentBlockingState::Status::kActive:
      return "active";
    case ContentBlockingState::Status::kBuilding:
      return "building";
    case ContentBlockingState::Status::kDegraded:
      return "degraded";
    case ContentBlockingState::Status::kNoLists:
      return "no_lists";
    case ContentBlockingState::Status::kDisabled:
      break;
  }
  return "disabled";
}

}  // namespace

// The access state with the preferences behind it, and the ways it reaches
// the rest of the client (AccessEffects) and is reached by the shell
// controller (AccessGate).
struct ClientDelegate::Account final
    : public AccessEffects,
      public AccessGate,
      public OnboardingActions,
      public SettingsActions,
      public ContentBlockingObserver,
      public AgentAutoviewSettings,
      public LinuxShellController::LoginBrowserListener {
  Account(ClientDelegate* owner, const std::string& user_data_dir)
      : owner(owner),
        // A write of a synced key asks the mirror to
        // send (Mac watches the places, DataCoreSettings.swift:121-139).
        preferences(WatchSyncedWrites(OpenGlobalPreferences(user_data_dir),
                                      [this] {
                                        if (synced_settings) {
                                          synced_settings->RequestSend();
                                        }
                                      })),
        access(preferences.get(),
               this,
               SkipOnboardingRequested(owner->args_),
               kSupportsAuthentication) {
    synced_settings = std::make_unique<SyncedSettingsMirror>(
        *preferences, [this] { SettingsChanged(); },
        [owner](std::function<void()> task) {
          if (!owner->shell_) {
            return false;
          }
          owner->shell_->PostClosure(0, std::move(task));
          return true;
        });
  }

  // AccessGate: without an onboarding window nothing can be withheld.
  bool CanOpenPhiWindow() const override {
    return !owner->presenter_ || access.CanUseBrowser();
  }

  // AccessEffects.
  SessionView Session() const override {
    return owner->auth_ ? owner->auth_->View() : SessionView();
  }
  void DiscardSession() override {
    if (owner->auth_) {
      owner->auth_->DiscardSession();
    }
  }
  void ClearCredentials() override {
    if (owner->auth_) {
      // Mac clears the tenant's own session in the external browser
      // (/v2/logout, best effort, AuthManager clearSession); Windows has the
      // URL (PhiAuth::LogoutUrl) and nothing opens it
      // (docs/login-port.md section 3). Here the URL SignOut returns is not
      // used either: the login runs in an off-the-record Browser whose
      // cookies end with it, and opening the page needs that Browser. The
      // refresh token is revoked, which is what ends
      // the session for this client.
      // What was kept for the account goes with it (Mac
      // clearLocalAccountData -> clearCachedAccount, AuthManager.swift:1217,
      // Account.swift:376-400).
      if (owner->avatar_) {
        owner->avatar_->Forget(owner->auth_->user().sub);
      }
      owner->auth_->SignOut();
      // The remove is tried before the page is told "signed out" (the caller
      // shows the login page next), and before the process can end.
      if (owner->wiring_) {
        owner->wiring_->FlushTokenWrites();
      }
    }
  }
  void OpenDataAccount(const std::string& account_id) override {
    owner->OpenDataAccount(account_id);
    // The access state is set before this effect (access_controller.cc):
    // the footer's feedback button follows it.
    owner->shell_->SetSignedIn(access.access() == Access::kSignedIn);
    // The picture is the signed-in account's (Mac
    // activateAuthenticatedAccountIfNeeded, Account.swift:170-178: only
    // once the access state says signed in); a guest, nobody and the
    // onboarding's pages have the placeholder.
    if (owner->avatar_) {
      owner->avatar_->SetAccount(access.access() == Access::kSignedIn &&
                                         owner->auth_ &&
                                         owner->auth_->signed_in()
                                     ? owner->auth_->user().sub
                                     : std::string());
    }
    // Mac FeedbackOutbox.swift:1442-1455: a run whenever the main account
    // or the access state changes, and at the start (Resolve). Every such
    // change ends here (access_controller.cc), after the state is set.
    if (owner->feedback_uploader_) {
      owner->feedback_uploader_->RequestRun();
    }
  }
  void ShowOnboarding(OnboardingPage page) override {
    if (owner->onboarding_) {
      // A guest who asked to sign in is not offered the guest mode again
      // (Mac LoginViewController.swift:26-30). Set before the page.
      owner->onboarding_->SetGuestOffered(access.access() ==
                                          Access::kLoginRequired);
    }
    if (owner->presenter_) {
      owner->presenter_->Show(page);
      return;
    }
    std::fprintf(stderr,
                 "[PhiClient] login is required (onboarding page %d) but "
                 "there is no onboarding window yet: continuing without it\n",
                 static_cast<int>(page));
  }
  void RaiseOnboarding() override {
    if (owner->presenter_) {
      owner->presenter_->Raise();
    }
  }
  void AbandonSignIn() override {
    // As the page's Cancel, without moving the page: the window goes next.
    authorize_url.clear();
    if (owner->auth_) {
      owner->auth_->CancelSignIn();
    }
    CloseLoginBrowser();
    UpdateSignInWait();
  }
  void CloseOnboarding() override {
    if (owner->presenter_) {
      owner->presenter_->Close();
    }
  }
  void OnboardingCompleted(bool guest) override {
    if (owner->onboarding_) {
      owner->onboarding_->FinishOobe(guest);
    }
  }
  void OpenPhiWindow() override {
    if (owner->shell_) {
      owner->shell_->OpenPhiWindow();
    }
  }
  void CloseAllPhiWindows() override {
    if (owner->shell_) {
      owner->shell_->CloseAllWindows();
    }
  }
  void WaitForClosedPhiWindows() override {
    if (owner->shell_) {
      owner->shell_->AfterClosedBrowsersGone(
          [this] { access.OnPhiWindowsClosed(); });
    }
  }
  void MarkSignOutSessionDiscard() override {
    if (FrameworkPort* port = owner->port()) {
      port->MarkSignOutSessionDiscard();
    }
  }
  void ConsumeSignOutSessionDiscard() override {
    if (FrameworkPort* port = owner->port()) {
      port->ConsumeSignOutSessionDiscard();
    }
  }
  void SetMetricsReporting(bool enabled) override {
    if (FrameworkPort* port = owner->port()) {
      port->SetMetricsReportingEnabled(enabled);
    }
    // The framework stores the push from a later task,
    // so this run's identity decisions use the pushed value; the
    // uploader hears it at once (off resets).
    pushed_metrics_reporting = enabled;
    if (owner->telemetry_) {
      owner->telemetry_->SetConsent(enabled);
    }
  }
  void QuitApplication() override {
    // Windows closes every Browser and Chromium exits with the last one
    // (phi_coordinator.cc:5460-5475); so does the shell interface's quit,
    // which also reaches a Browser that is in none of our windows (behind
    // the gate it has no window of ours).
    if (owner->shell_) {
      owner->shell_->RequestQuit();
    }
  }

  // AccessEffects::SettingsChanged, and once at start: every reader of the
  // application settings takes them again. "New tab behavior" (Mac
  // openNewTabPageOnCmdT): the framework decides an emptied or new window's
  // tab from it (phi_framework_api.h:1026-1038), the controller what Ctrl+T
  // does, the settings page shows it.
  void SettingsChanged() override {
    const bool omnibox = !preferences->Setting(kOpenNewTabPageOnCmdT);
    if (FrameworkPort* port = owner->port()) {
      port->SetNewTabOpensOmnibox(omnibox);
      // "Color appearance": Chromium's surfaces, web
      // pages and Phi's own pages follow the profile's colour scheme that
      // this sets (phi_framework_api.h:1966-1975); here, at start, it comes
      // before the first profile loads.
      port->SetAppearance(preferences->IntSetting(kUserAppearanceChoice));
      // The link menu's "Open Link in Peek View" and Shift+click follow the
      // Peek switch in the framework; a pinned tab's or bookmark's link to
      // another site opens as a Peek while the automatic switch is on too,
      // and one to the same site while the same-site switch is on as well.
      port->SetPeekPreferences(PeekViewEnabled(), AutoPeekViewEnabled());
      port->SetAutoPeekSameSiteLinks(AutoPeekSameSiteLinks());
    }
    if (owner->shell_) {
      // Off, every live Peek becomes a tab; a new size places shown cards
      // again.
      owner->shell_->SetPeekSettings(PeekViewEnabled(), PeekPanelSize());
      owner->shell_->SetNewTabOpensOmnibox(omnibox);
      // "Double-click to close tabs": the controller decides a tab row's
      // double click.
      owner->shell_->SetDoubleClickClosesTabs(
          preferences->Setting(kDoubleClickToCloseTabs));
      // "Group tabs opened from links".
      owner->shell_->SetGroupTabsOpenedFromLinks(
          preferences->Setting(kGroupTabsOpenedFromLinks));
      // "Restore last session": read by the start when
      // the first profile loads, so it is set here first.
      owner->shell_->SetRestoreLastSession(
          preferences->Setting(kRestoreLastSession));
      // The tab indicators the pages draw.
      owner->shell_->SetTabIndicators(
          preferences->Setting(kShowOpenTabIndicators),
          preferences->Setting(kShowUnloadedTabIndicators));
      // "Keep pinned tabs loaded".
      owner->shell_->SetKeepPinnedTabsLoaded(
          preferences->Setting(kKeepPinnedTabsLoaded));
      // Where the New Tab row is and where a user's new tab goes.
      owner->shell_->SetNewTabsAtTop(preferences->Setting(kNewTabsAtTop));
      // The layout mode: every Phi window follows at once.
      owner->shell_->SetLayoutMode(ReadLayoutMode(*preferences));
      // "Always Show URL Path": the Balanced bar's text.
      owner->shell_->SetAlwaysShowUrlPath(
          preferences->Setting(kAlwaysShowUrlPath));
      // "Show operated pages exactly as rendered".
      owner->shell_->SetUnstyledOperatingPage(
          preferences->Setting(kAgentUnstyledOperatingPage));
      // "Allow agents to operate your Spaces" decides whether the agents'
      // debugging scope holds the user's named windows.
      owner->shell_->AgentSettingsChanged();
    }
    if (owner->settings_) {
      owner->settings_->Refresh();
    }
    // The agent channel's master switch.
    if (owner->agent_channel_) {
      owner->agent_channel_->SetSwitch(AgentControlSwitchOn(*preferences));
    }
  }
  // Without a configured uploader nothing is sent.
  void CaptureAccountEvent(const char* event) override {
    if (owner->telemetry_) {
      owner->telemetry_->Capture("account", event, base::DictValue());
    }
  }
  void SyncTelemetryIdentity(Access state) override {
    ApplyTelemetryIdentity(state, /*at_launch=*/false);
  }

  // Chromium's metrics consent as this run decides
  // with it: the value pushed in this run, else the framework's answer
  // (shell interface rule 64), with the metrics client id appended to
  // `client_id` when the framework gives one (null: the consent only).
  bool TelemetryConsent(std::string* client_id) const {
    phi_framework::PhiLinuxShellHost* host =
        owner->shell_ ? owner->shell_->shell_host() : nullptr;
    MetricsClientIdSink sink(client_id);
    const bool read =
        host && host->GetMetricsReporting(client_id ? &sink : nullptr);
    return EffectiveTelemetryConsent(pushed_metrics_reporting, read);
  }
  // Links the analytics to the account or makes them anonymous, as the
  // access state `state` and the consent say (telemetry_identity.h). Only
  // with a configured uploader: otherwise nothing of the framework is read.
  void ApplyTelemetryIdentity(Access state, bool at_launch) {
    Telemetry* telemetry = owner->telemetry_.get();
    if (!telemetry || !telemetry->configured()) {
      return;
    }
    std::string client_id;
    const bool consent = TelemetryConsent(&client_id);
    const SessionView session = Session();
    const std::string sub = session.signed_in ? session.sub : std::string();
    const TelemetryIdentityInputs inputs{state, consent, sub};
    const TelemetryIdentityStep step =
        at_launch ? DecideLaunchTelemetryIdentity(inputs)
                  : DecideTelemetryIdentity(inputs);
    // The consent before an Identify.
    telemetry->SetConsent(consent);
    if (step == TelemetryIdentityStep::kIdentify) {
      telemetry->Identify(sub, client_id);
    } else if (step == TelemetryIdentityStep::kReset) {
      telemetry->Reset();
    }
  }

  // SettingsActions: the settings page's Sign out, after its own
  // confirmation (Mac AccountSettingViewController.swift:531-539, the flow
  // :552-627). The
  // access state ignores it unless a user is signed in.
  void SignOut() override { access.SignOut(); }
  // SettingsActions: the Sync pane.
  bool SyncOffered() const override { return owner->SyncOffered(); }
  std::unique_ptr<SyncPaneSource> OpenSyncPane() override {
    return owner->OpenSyncPane();
  }
  // The guest's "Sign in" in the pane is the profile menu's.
  void RequestSignIn() override {
    if (owner->shell_) {
      owner->shell_->RequestSignIn();
    }
  }
  bool SignedIn() const override {
    return access.access() == Access::kSignedIn;
  }
  bool NewTabOpensOmnibox() const override {
    return !preferences->Setting(kOpenNewTabPageOnCmdT);
  }
  void SetNewTabOpensOmnibox(bool omnibox) override {
    preferences->SetSetting(kOpenNewTabPageOnCmdT, !omnibox);
    SettingsChanged();
  }
  // The Peek settings: SettingsChanged tells the framework and the shell
  // controller and refreshes every settings window.
  bool PeekViewEnabled() const override {
    return preferences->Setting(kPeekViewEnabled);
  }
  void SetPeekViewEnabled(bool on) override {
    preferences->SetSetting(kPeekViewEnabled, on);
    // The automatic switch follows the master's change (Mac
    // NavigationsSettingsView.swift:110-116).
    preferences->SetSetting(kAutoPeekViewEnabled, on);
    SettingsChanged();
  }
  bool AutoPeekViewEnabled() const override {
    return preferences->Setting(kAutoPeekViewEnabled);
  }
  void SetAutoPeekViewEnabled(bool on) override {
    preferences->SetSetting(kAutoPeekViewEnabled, on);
    SettingsChanged();
  }
  bool AutoPeekSameSiteLinks() const override {
    return preferences->Setting(kAutoPeekSameSiteLinksEnabled);
  }
  void SetAutoPeekSameSiteLinks(bool on) override {
    preferences->SetSetting(kAutoPeekSameSiteLinksEnabled, on);
    SettingsChanged();
  }
  PeekSize PeekPanelSize() const override {
    return PeekSizeFromName(preferences->StringSetting(kPeekPanelSize));
  }
  void SetPeekPanelSize(PeekSize size) override {
    preferences->SetStringSetting(kPeekPanelSize, PeekSizeName(size));
    SettingsChanged();
  }
  // "Open new tabs": SettingsChanged hands it to the
  // shell controller, which tells every page, and refreshes every settings
  // window.
  bool NewTabsAtTop() const override {
    return preferences->Setting(kNewTabsAtTop);
  }
  void SetNewTabsAtTop(bool at_top) override {
    preferences->SetSetting(kNewTabsAtTop, at_top);
    SettingsChanged();
  }
  // "Layout mode": stored at once; SettingsChanged hands it to
  // the shell controller, which changes every Phi window, and refreshes every
  // settings window.
  LayoutMode LayoutModeSetting() const override {
    return ReadLayoutMode(*preferences);
  }
  void SetLayoutMode(LayoutMode mode) override {
    StoreLayoutMode(*preferences, mode);
    SettingsChanged();
  }
  // "Always Show URL Path", chosen in the Balanced bar's menu or
  // by the settings row: stored at once; SettingsChanged hands it to
  // the shell controller and refreshes every settings window.
  bool AlwaysShowUrlPath() const override {
    return preferences->Setting(kAlwaysShowUrlPath);
  }
  void SetAlwaysShowUrlPath(bool always) override {
    preferences->SetSetting(kAlwaysShowUrlPath, always);
    SettingsChanged();
  }
  std::vector<SettingsSearchEngine> SearchEngines(
      const std::string& profile,
      std::string* selected) const override {
    FrameworkPort* port = owner->port();
    if (!port || profile.empty()) {
      selected->clear();
      return {};
    }
    const std::string json = port->ListSearchEnginesJson(profile);
    return ParseSearchEngines(json.c_str(), selected);
  }
  bool SetDefaultSearchEngine(const std::string& profile,
                              const std::string& keyword) override {
    FrameworkPort* port = owner->port();
    const bool took = port && !profile.empty() &&
                      port->SetDefaultSearchEngine(profile, keyword);
    if (!took) {
      std::fprintf(stderr, "[PhiClient] the search engine was not set\n");
    }
    return took;
  }
  void OpenDataPage(const std::string& profile,
                    const std::string& url) override {
    if (owner->shell_) {
      owner->shell_->OpenProfilePage(profile, url);
    }
  }
  void OpenAccountPage() override {
    // Mac DataCoreSyncPaneView.swift:894-903 (accountPageURL, the tenant's
    // account host with a trailing "/"); a Phi tab of the
    // settings profile as OpenDataPage's.
    if (!owner->shell_ || !owner->auth_) {
      return;
    }
    const std::string base = owner->auth_->AccountBaseUrl();
    const std::string profile = owner->shell_->ProfileForSettings();
    if (!base.empty() && !profile.empty()) {
      owner->shell_->OpenProfilePage(profile, base + "/");
    }
  }
  std::string SettingsProfile() const override {
    return owner->shell_ ? owner->shell_->ProfileForSettings() : std::string();
  }
  std::string DownloadDirectory(const std::string& profile) const override {
    FrameworkPort* port = owner->port();
    return port && !profile.empty() ? port->DownloadDirectory(profile)
                                    : std::string();
  }
  bool SetDownloadDirectory(const std::string& profile,
                            const std::string& dir) override {
    FrameworkPort* port = owner->port();
    return port && !profile.empty() && port->SetDownloadDirectory(profile, dir);
  }

  std::vector<ProfileEntry> Profiles() const override {
    return owner->ProfileEntries();
  }
  std::vector<SpaceInfo> StoredSpaces() const override {
    return owner->shell_ ? owner->shell_->spaces() : std::vector<SpaceInfo>();
  }
  std::vector<SettingsShortcutGroup> ShortcutGroups() const override {
    return owner->shell_ ? owner->shell_->ShortcutGroupsForSettings()
                         : std::vector<SettingsShortcutGroup>();
  }
  void SetShortcut(int command_id,
                   const std::optional<ShortcutOverride>& state) override {
    owner->SetShortcutRequest(command_id, state);
  }
  std::string DefaultSpaceId() const override {
    return owner->shell_ ? owner->shell_->DefaultSpaceForSettings()
                         : std::string();
  }
  void RenameSpace(const std::string& space_id,
                   const std::string& name) override {
    if (owner->shell_) {
      owner->shell_->RenameSpaceForSettings(space_id, name);
    }
  }
  void DeleteSpace(const std::string& space_id) override {
    if (owner->shell_) {
      owner->shell_->DeleteSpaceForSettings(space_id);
    }
  }
  bool CreateSpace(const std::string& name,
                   const std::string& profile_id,
                   const std::string& icon,
                   const std::string& theme,
                   const std::string& color) override {
    return owner->shell_ && owner->shell_->CreateSpaceForSettings(
                                name, profile_id, icon, theme, color);
  }
  void ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id) override {
    if (owner->shell_) {
      owner->shell_->ChangeSpaceProfileForSettings(space_id, profile_id);
    }
  }
  // "Archive tabs after": the data account's archive
  // store; a profile without a row is Off (Mac TabArchiveSettingsView.swift:
  // 53).
  std::optional<int> ArchiveAfterMinutes(
      const std::string& profile) const override {
    if (!owner->archive_) {
      return std::nullopt;
    }
    const std::optional<TabArchivePreference> preference =
        owner->archive_->Preference(profile);
    return preference ? std::optional<int>(preference->idle_minutes)
                      : std::nullopt;
  }
  bool SetArchiveAfterMinutes(const std::string& profile,
                              int minutes) override {
    if (!owner->archive_ || !owner->archive_->SetPreference(
                                profile, minutes, owner->WallClockMs())) {
      return false;
    }
    // The scan starts, waits again or stops (TAC:61-70).
    if (owner->auto_archive_) {
      owner->auto_archive_->OnPreferenceChanged();
    }
    return true;
  }
  // Content blocking: the controller's model. Without a controller there is
  // no settings window either.
  std::optional<SettingsContentBlocking> ContentBlockingOf(
      const std::string& profile) const override {
    const ContentBlockingState* state =
        owner->shell_ ? owner->shell_->content_blocking()->State(profile)
                      : nullptr;
    if (!state) {
      return std::nullopt;
    }
    SettingsContentBlocking blocking{
        .block_ads = state->block_ads,
        .block_cookie_banners = state->block_cookie_banners,
        .block_trackers = state->block_trackers,
        .status = ContentBlockingStatusName(state->status),
        .status_detail = state->status_detail,
        .lists = {}};
    for (const ContentBlockingList& list : state->lists) {
      blocking.lists.push_back({.id = list.id,
                                .category = list.category,
                                .name = list.name,
                                .custom = list.custom,
                                .checked = list.checked,
                                .available = list.available,
                                .downloading = list.downloading,
                                .last_error = list.last_error,
                                .source_url = list.source_url,
                                .homepage = list.homepage,
                                .license = list.license,
                                .downloaded_bytes = list.downloaded_bytes,
                                .total_bytes = list.total_bytes,
                                .fetched_at_ms = list.fetched_at_ms});
    }
    return blocking;
  }
  void RefreshContentBlocking(const std::string& profile) override {
    if (owner->shell_) {
      owner->shell_->content_blocking()->Refresh(profile);
    }
  }
  void SetContentBlockingCategory(const std::string& profile,
                                  ContentBlockingCategory category,
                                  bool on) override {
    if (owner->shell_) {
      owner->shell_->content_blocking()->SetCategory(profile, category, on,
                                                     SendAgainIfRefused());
    }
  }
  void SetContentBlockingList(const std::string& profile,
                              const std::string& list_id,
                              bool checked) override {
    if (owner->shell_) {
      owner->shell_->content_blocking()->SetList(profile, list_id, checked,
                                                 SendAgainIfRefused());
    }
  }
  void DownloadContentBlockingList(const std::string& profile,
                                   const std::string& list_id) override {
    if (owner->shell_) {
      owner->shell_->content_blocking()->DownloadLists(profile, {list_id});
    }
  }
  void AddContentBlockingCustomList(const std::string& profile,
                                    const std::string& name,
                                    const std::string& url,
                                    const std::string& rules,
                                    const std::string& request) override {
    if (!owner->shell_) {
      return;
    }
    // The controller's model can outlive the delegate, and the window may be
    // gone by the time of the answer.
    owner->shell_->content_blocking()->AddCustomList(
        profile, name, url, rules,
        [this, held = std::weak_ptr<bool>(alive), request](
            bool ok, const std::string& text) {
          if (!held.expired() && owner->settings_) {
            owner->settings_->ContentBlockingAdded(request, ok,
                                                   ok ? std::string() : text);
          }
        });
  }
  void RemoveContentBlockingCustomList(const std::string& profile,
                                       const std::string& list_id) override {
    if (owner->shell_) {
      owner->shell_->content_blocking()->RemoveCustomList(profile, list_id,
                                                          SendAgainIfRefused());
    }
  }
  // The page shows a change (a switch, a tick, a removed row) until the next
  // state. A refused one changes nothing, so no state would follow by itself:
  // it is sent again (Mac puts it back,
  // ContentBlockingSettings.swift:321-326, :341-345, :389-403).
  ContentBlocking::Done SendAgainIfRefused() {
    // The controller's model can outlive the delegate.
    return
        [this, held = std::weak_ptr<bool>(alive)](bool ok, const std::string&) {
          if (!ok && !held.expired() && owner->settings_) {
            owner->settings_->Refresh();
          }
        };
  }
  // ContentBlockingObserver: the settings page alone shows it.
  void OnContentBlockingStateChanged(const std::string&) override {
    if (owner->settings_) {
      owner->settings_->Refresh();
    }
  }
  // The URL rules editor: the controller's store, and its
  // write that pushes the routing table again once it landed.
  std::vector<UrlRule> UrlRules() const override {
    return owner->shell_ ? owner->shell_->UrlRulesForSettings()
                         : std::vector<UrlRule>();
  }
  bool ApplyUrlRuleEdits(const std::vector<UrlRuleEdit>& upserts,
                         const std::vector<std::string>& deleted) override {
    return owner->shell_ &&
           owner->shell_->ApplyUrlRuleEditsForSettings(upserts, deleted);
  }
  // "Pinned tab scope": the controller's, with the
  // store it was given (no controller: the core's default, no store).
  PinnedTabScope PinScope() const override {
    return owner->shell_ ? owner->shell_->PinScopeForSettings()
                         : PinnedTabScope::kProfile;
  }
  PinScopeChange ChangePinScope(PinnedTabScope scope,
                                const std::string& selected_space_id) override {
    return owner->shell_ ? owner->shell_->ChangePinScopeForSettings(
                               scope, selected_space_id)
                         : PinScopeChange::kUnavailable;
  }
  void CreateProfile(const std::string& name) override {
    owner->RequestProfile(name);
  }
  void RenameProfile(const std::string& profile_id,
                     const std::string& name) override {
    owner->RenameProfileRequest(profile_id, name);
  }
  void DeleteProfile(const std::string& profile_id) override {
    owner->DeleteProfileRequest(profile_id);
  }
  void SetSpaceIcon(const std::string& space_id,
                    const std::string& icon) override {
    if (owner->shell_) {
      owner->shell_->SetSpaceIconForSettings(space_id, icon);
    }
  }
  void SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    if (owner->shell_) {
      owner->shell_->SetSpaceThemeForSettings(space_id, theme);
    }
  }

  // "Double-click to close tabs"; SettingsChanged
  // hands it to the shell controller and refreshes every settings window.
  bool DoubleClickToCloseTabs() const override {
    return preferences->Setting(kDoubleClickToCloseTabs);
  }
  void SetDoubleClickToCloseTabs(bool on) override {
    preferences->SetSetting(kDoubleClickToCloseTabs, on);
    SettingsChanged();
  }

  // "Group tabs opened from links"; SettingsChanged hands
  // it to the shell controller and refreshes every settings window.
  bool GroupTabsOpenedFromLinks() const override {
    return preferences->Setting(kGroupTabsOpenedFromLinks);
  }
  void SetGroupTabsOpenedFromLinks(bool on) override {
    preferences->SetSetting(kGroupTabsOpenedFromLinks, on);
    SettingsChanged();
  }

  // "Restore last session": stored here, handed to the
  // shell controller by SettingsChanged, and sent to every loaded profile.
  bool RestoreLastSession() const override {
    return preferences->Setting(kRestoreLastSession);
  }
  void SetRestoreLastSession(bool on) override {
    preferences->SetSetting(kRestoreLastSession, on);
    SettingsChanged();
    owner->PushRestoreLastSession(nullptr);
  }

  // "Color appearance"; SettingsChanged pushes it to
  // the framework and refreshes every settings window.
  int Appearance() const override {
    return preferences->IntSetting(kUserAppearanceChoice);
  }
  void SetAppearance(int choice) override {
    preferences->SetIntSetting(kUserAppearanceChoice, choice);
    SettingsChanged();
  }

  // "Show open tab indicators" and "Show unloaded tab indicators"
  // SettingsChanged hands them to the shell
  // controller, which tells every page, and refreshes every settings window.
  bool ShowOpenTabIndicators() const override {
    return preferences->Setting(kShowOpenTabIndicators);
  }
  void SetShowOpenTabIndicators(bool on) override {
    preferences->SetSetting(kShowOpenTabIndicators, on);
    SettingsChanged();
  }
  bool ShowUnloadedTabIndicators() const override {
    return preferences->Setting(kShowUnloadedTabIndicators);
  }
  void SetShowUnloadedTabIndicators(bool on) override {
    preferences->SetSetting(kShowUnloadedTabIndicators, on);
    SettingsChanged();
  }

  // "Keep pinned tabs loaded"; SettingsChanged
  // hands it to the shell controller and refreshes every settings window.
  bool KeepPinnedTabsLoaded() const override {
    return preferences->Setting(kKeepPinnedTabsLoaded);
  }
  void SetKeepPinnedTabsLoaded(bool on) override {
    preferences->SetSetting(kKeepPinnedTabsLoaded, on);
    SettingsChanged();
  }

  // "Auto picture-in-picture". A stored text other than "off" shows as on and
  // is rewritten only by a press.
  bool AutoPictureInPicture() const override {
    return AutoPictureInPictureOn(*preferences);
  }
  void SetAutoPictureInPicture(bool on) override {
    preferences->SetStringSetting(kAutoPictureInPictureMode,
                                  on ? "normal" : "off");
    SettingsChanged();
  }

  // Developer mode and the agents' switch. Each change goes
  // through SettingsChanged, which pushes the master switch to the agent
  // channel; the channel cuts what is open when it goes off.
  bool DeveloperMode() const override {
    return preferences->Setting(kDeveloperModeEnabled);
  }
  void SetDeveloperMode(bool on) override {
    preferences->SetSetting(kDeveloperModeEnabled, on);
    if (!on) {
      // Mac AppController+Settings.swift:54-90, Windows
      // phi_coordinator.cc:4463-4481: off is a kill switch, and turning it
      // on again does not let agents in by itself.
      preferences->SetSetting(kCDPAgentAccessEnabled, false);
      // Also when the agents' switch was off already: a connection held for
      // "Agent access request" is cut too.
      if (owner->agent_channel_) {
        owner->agent_channel_->Sever();
      }
    }
    SettingsChanged();
  }
  // AgentAutoviewSettings: the preference, and both keys of
  // the agents' master switch.
  bool On() const override { return preferences->Setting(kAgentSpaceAutoView); }
  void SetOn(bool on) override {
    preferences->SetSetting(kAgentSpaceAutoView, on);
  }
  bool AgentsAllowed() const override {
    return AgentControlSwitchOn(*preferences);
  }
  bool AgentAccess() const override {
    return preferences->Setting(kCDPAgentAccessEnabled);
  }
  void SetAgentAccess(bool on) override {
    if (on && !DeveloperMode()) {
      return;  // The switch is on the Developer pane: no Developer mode, no.
    }
    preferences->SetSetting(kCDPAgentAccessEnabled, on);
    SettingsChanged();
  }
  // "Show operated pages exactly as rendered";
  // SettingsChanged hands it to the shell controller and refreshes every
  // settings window.
  bool UnstyledOperatingPage() const override {
    return preferences->Setting(kAgentUnstyledOperatingPage);
  }
  void SetUnstyledOperatingPage(bool on) override {
    preferences->SetSetting(kAgentUnstyledOperatingPage, on);
    SettingsChanged();
  }
  // "Allow agents to operate your Spaces". The agent verbs
  // read it at each request
  // (AgentUserSpaceOperationsRefusal); SettingsChanged refreshes every
  // settings window.
  bool UserSpaceOperations() const override {
    return preferences->Setting(kAgentUserSpaceOperationsEnabled);
  }
  void SetUserSpaceOperations(bool on) override {
    preferences->SetSetting(kAgentUserSpaceOperationsEnabled, on);
    SettingsChanged();
  }

  // The default-browser card. Its answer refreshes the settings
  // window (SetDefaultBrowser).
  DefaultBrowserState DefaultBrowserStatus() const override {
    return owner->default_browser_ ? owner->default_browser_->state()
                                   : DefaultBrowserState::kUnknown;
  }
  void CheckDefaultBrowser() override {
    if (owner->default_browser_) {
      owner->default_browser_->Check();
    }
  }
  // Set, then check, by the client itself (not the
  // framework's RequestDefaultBrowser, which reports nothing). Nothing is
  // run without a desktop file name (DefaultBrowser::Set).
  void SetAsDefaultBrowser() override {
    if (owner->default_browser_) {
      owner->default_browser_->Set();
    }
  }
  std::vector<std::string> AgentDisallowedProfiles() const override {
    return preferences->StringList(kAgentDisallowedProfileIds);
  }
  void SetAgentProfileAllowed(const std::string& profile_id,
                              bool allowed) override {
    std::vector<std::string> list =
        preferences->StringList(kAgentDisallowedProfileIds);
    const auto at = std::find(list.begin(), list.end(), profile_id);
    if (allowed && at != list.end()) {
      list.erase(at);
    } else if (!allowed && at == list.end()) {
      list.push_back(profile_id);
    } else {
      return;  // Already so.
    }
    preferences->SetStringList(kAgentDisallowedProfileIds, list);
    if (owner->settings_) {
      owner->settings_->Refresh();
    }
  }

  // OnboardingActions: what the page asks. Each is an intent; the access
  // state decides.
  void SignIn() override {
    // One sign-in at a time, and only while access is withheld or a guest
    // asked for it: the page may send this any time.
    if (!access.SignInAllowed() || !authorize_url.empty()) {
      return;
    }
    if (!owner->auth_ || !owner->port() || !owner->shell_ ||
        !owner->onboarding_) {
      FailSignIn();
      return;
    }
    owner->onboarding_->SetTokenSaveFailed(false);  // A new attempt.
    authorize_url = owner->auth_->BeginSignIn();
    if (authorize_url.empty()) {
      FailSignIn();
      return;
    }
    owner->onboarding_->SetSignInFailed(false);
    owner->onboarding_->Show(OnboardingPage::kSigningIn);
    // The Browser the sign-in runs in: off the record, so the tenant's
    // cookies never reach a browsing profile and go with it.
    const uint64_t token = owner->port()->RequestIncognitoSpaceBrowser();
    if (token == 0) {
      // The sign-in ends here, not as the session's own failure.
      authorize_url.clear();
      owner->auth_->CancelSignIn();
      FailSignIn();
      return;
    }
    owner->shell_->ExpectLoginBrowser(token);
    UpdateSignInWait();
  }
  void CancelSignIn() override {
    // The page sends this only from the button it shows with a hint: Mac's
    // retry (LoginViewController.swift:612-621, login_retried :619).
    // Read before AbandonSignIn clears the time-out hint.
    if (owner->onboarding_ && (owner->onboarding_->sign_in_failed() ||
                               owner->onboarding_->sign_in_timed_out())) {
      CaptureAccountEvent("login_retried");
    }
    // Forgotten first: the session's own change is then no failure to show.
    AbandonSignIn();
    if (owner->onboarding_) {
      owner->onboarding_->SetSignInFailed(false);
      owner->onboarding_->Show(OnboardingPage::kLogin);
    }
  }
  void ContinueAsGuest(bool share_metrics) override {
    CloseLoginBrowser();
    access.ContinueAsGuest(share_metrics);
  }
  void SubmitName(const std::string& name) override {
    // The page checked it too; this is the check that counts (Mac
    // SetNameViewController.validateUserName).
    if (CheckNickname(name) != NicknameProblem::kNone) {
      if (owner->onboarding_) {
        owner->onboarding_->SetNameStatus("failed");
      }
      return;
    }
    NicknameSave* save = owner->nickname_save_.get();
    if (!save) {
      NameSettled(name, true);  // No session to save it with.
      return;
    }
    // Mac SetNameViewController.swift:144-212: a changed name is saved at
    // the account service first; one save at a time.
    if (!save->Submit(name,
                      [this, name](bool go_on) { NameSettled(name, go_on); })) {
      return;
    }
    if (save->busy() && owner->onboarding_) {
      owner->onboarding_->SetNameStatus("saving");
    }
  }
  // The save's outcome: on to the last page, or the failure shown on the
  // name page (Mac SetNameViewController.swift:190-208).
  void NameSettled(const std::string& name, bool go_on) {
    if (!go_on) {
      if (owner->onboarding_) {
        owner->onboarding_->SetNameStatus("failed");
      }
      return;
    }
    submitted_name = name;
    access.SetOnboardingPhase(kLoginPhaseLayout);
    if (owner->onboarding_) {
      owner->onboarding_->SetNameStatus("idle");
      owner->onboarding_->Show(OnboardingPage::kLayout);
    }
  }
  // The layout page's Next (Mac LayoutSelectionViewController.
  // swift:133-136 and OnboardingWindowController.swift:87-90, :345-348): the
  // choice is stored the way the settings window stores it (every open Phi
  // window and the one that opens after onboarding follow at once), the phase
  // moves on, the last page shows. Nothing is stored before this.
  void ChooseLayout(LayoutMode mode) override {
    SetLayoutMode(mode);
    access.SetOnboardingPhase(kLoginPhaseNextSteps);
    if (owner->onboarding_) {
      owner->onboarding_->Show(OnboardingPage::kNextSteps);
    }
  }
  void Finish(bool share_metrics) override {
    // The last page is only reached by a signed-in account; a guest enters
    // through its own privacy page (ContinueAsGuest).
    if (!Session().signed_in) {
      return;
    }
    CloseLoginBrowser();
    access.FinishOnboarding(share_metrics);
  }
  // From the layout page to the name page, from the last page to the layout
  // page; each writes the page it goes to (Mac OnboardingWindowController.
  // swift:84-86, :337-343, Windows phi_onboarding_window.cc:1960-1970).
  void Back() override {
    if (!owner->onboarding_) {
      return;
    }
    if (owner->onboarding_->page() == OnboardingPage::kNextSteps) {
      access.SetOnboardingPhase(kLoginPhaseLayout);
      owner->onboarding_->Show(OnboardingPage::kLayout);
    } else {
      access.SetOnboardingPhase(kLoginPhaseSetName);
      owner->onboarding_->Show(OnboardingPage::kSetName);
    }
  }
  void OpenLink(const std::string& url) override {
    // No window of ours is there to show the page behind the gate, so the
    // system's browser takes it (Windows OnboardingOpenLink). `url` is one of
    // the two the window allows. One program at a time, reaped by a task
    // (link_opener.h).
    if (owner->links_ && !owner->links_->Open(url)) {
      // One program at a time: a click while the last one runs is dropped.
      std::fprintf(stderr,
                   "[PhiClient] a link was not opened (one is still starting, "
                   "or the program could not start)\n");
    }
  }
  void SetLoginArea(const ContentRect& area) override {
    if (owner->shell_) {
      owner->shell_->SetLoginArea(area);
    }
  }
  void ClosedByUser() override { access.OnOnboardingClosedByUser(); }
  bool MetricsDefault() const override {
    return MetricsDefaultFromEnvironment();
  }

  // LoginBrowserListener.
  void OnLoginBrowserReady(int64_t window_id) override {
    if (owner->tab_backend_ && !authorize_url.empty()) {
      owner->tab_backend_->Navigate(window_id, authorize_url);
    }
  }
  void OnLoginBrowserShown(int64_t) override { UpdateSignInWait(); }
  void OnLoginBrowserClosed(int64_t) override { UpdateSignInWait(); }
  void OpenLoginLink(const std::string& url) override { OpenLink(url); }

  // The auth session changed: a finished sign-in goes on, a failed one is
  // shown as failed.
  void OnAuthChanged() {
    if (!owner->auth_ || owner->auth_->signing_in()) {
      return;
    }
    if (!access.SignInAllowed() || authorize_url.empty()) {
      return;
    }
    if (owner->auth_->signed_in()) {
      authorize_url.clear();
      CloseLoginBrowser();
      PrefillName();
      UpdateSignInWait();
      access.OnSignedIn();
    } else if (!owner->auth_->last_error().empty()) {
      authorize_url.clear();
      CloseLoginBrowser();
      FailSignIn();
    }
  }

  void PrefillName() override {
    if (owner->onboarding_ && owner->auth_) {
      // Mac SetNameViewController.swift:14-36: the account's name, an
      // email-like one cut at its @, an empty one left empty.
      owner->onboarding_->SetPrefilledName(
          PrefillNickname(owner->auth_->user()));
    }
    // The name the field was prefilled from is the one a save compares with
    // (Mac originalUserName, SetNameViewController.swift:14-38).
    if (owner->nickname_save_ && owner->auth_) {
      owner->nickname_save_->SetAccount(owner->auth_->user());
    }
  }

  void FailSignIn() {
    if (owner->onboarding_) {
      owner->onboarding_->SetSignInFailed(true);
      owner->onboarding_->Show(OnboardingPage::kSigningIn);
    }
    UpdateSignInWait();  // The failure's hint replaces a timeout's.
  }
  // The waiting state is what the sign-in area shows while a sign-in runs
  // and its Browser is not on screen: before the identity page has
  // committed, and after the callback until the token exchange ends
  // Called after every change of either.
  void UpdateSignInWait() {
    sign_in_wait.SetWaiting(!authorize_url.empty() && owner->shell_ &&
                            !owner->shell_->login_browser_shown());
  }
  void CloseLoginBrowser() {
    if (!owner->shell_) {
      return;
    }
    // One that is still on its way is closed when it comes.
    owner->shell_->ForgetLoginBrowser();
    const int64_t login = owner->shell_->login_browser();
    if (login == 0) {
      return;
    }
    // From a task: this may run inside the auth callback, which the
    // framework calls from the navigation throttle of this Browser's own
    // tab. Closing it there destroys the navigation under the throttle.
    // A Browser already gone by then is not found and nothing happens.
    ClientDelegate* const delegate = owner;
    owner->shell_->PostClosure(0, [delegate, login] {
      if (FrameworkPort* port = delegate->port()) {
        port->CloseBrowserWindow(login);
      }
    });
  }

  ClientDelegate* owner;
  // The mirror between the file and the open store; made
  // after the file, null before (the file's hook checks). Declared first,
  // so it is destroyed last: nothing calls it once the file is gone.
  std::unique_ptr<SyncedSettingsMirror> synced_settings;
  std::unique_ptr<GlobalPreferences> preferences;
  AccessController access;
  // The metrics consent this run pushed to the framework, if any.
  std::optional<bool> pushed_metrics_reporting;
  // Gone with this object: an answer that comes later does nothing then.
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  std::string authorize_url;
  std::string submitted_name;
  // The signing-in page's 90 s: over the shell host's PostTask, as the
  // client's other timers.
  SignInWait sign_in_wait{[this](int delay_ms, std::function<void()> task) {
                            if (owner->shell_) {
                              owner->shell_->PostClosure(delay_ms,
                                                         std::move(task));
                            }
                          },
                          [this](bool shown) {
                            if (owner->onboarding_) {
                              owner->onboarding_->SetSignInTimedOut(shown);
                            }
                          }};
};

ClientDelegate::ClientDelegate() = default;
// The About window's links: a new tab of the normal Phi window used last,
// which is raised, or a new normal one when only incognito
// windows are open; nothing without a Phi window.
struct ClientDelegate::AboutLinks final : public AboutActions {
  explicit AboutLinks(ClientDelegate* owner) : owner(owner) {}
  void OpenLink(const std::string& url) override {
    if (owner->shell_) {
      owner->shell_->OpenTabInLastWindow(url);
    }
  }
  ClientDelegate* const owner;
};

// The feedback form's view of the account and the device: the signed-in
// account of the access state, the framework's logs
// call, and the job written into that account's directory.
struct ClientDelegate::FeedbackLink final : public FeedbackPort,
                                            public FeedbackUploadPort {
  explicit FeedbackLink(ClientDelegate* owner) : owner(owner) {}
  FeedbackAccount Account() const override {
    FeedbackAccount account;
    const AccessController* access = owner->access();
    if (access && access->access() == Access::kSignedIn && owner->auth_ &&
        owner->auth_->signed_in() && !owner->auth_->user().sub.empty()) {
      account.signed_in = true;
      account.sub = owner->auth_->user().sub;
      account.email = owner->auth_->user().email;
      account.data_dir = FeedbackAccountDir(owner->user_data_dir_, account.sub);
    }
    return account;
  }
  bool FetchSystemLogs(int64_t window_id, int request_id) override {
    FrameworkPort* port = owner->port();
    return port && port->FetchFeedbackSystemLogs(window_id, request_id);
  }
  FeedbackJob NewJob() override {
    FeedbackJob job;
    job.id = NewFeedbackJobId();
    job.created_at = static_cast<int64_t>(std::time(nullptr));
    // Mac makeMetadata (FeedbackOutbox.swift:1265-1295) with Linux's values:
    // the About window's version and build (phi_version.h), the channel word
    // the agents are told (agent_json.h AgentAppInfoJson).
    job.version = kPhiVersion;
    job.build_number = kPhiBuild;
    job.channel = kCanaryChannel ? "canary" : "stable";
    job.use_ntp = !owner->account_ ||
                  owner->account_->preferences->Setting(kOpenNewTabPageOnCmdT);
    job.locale = FeedbackLocale(LocaleOf(std::getenv));
    const std::string os_release = ReadOsRelease();
    job.os_version = OsVersionFromOsRelease(os_release);
    // Which Linux it ran on. uname's machine and
    // release only, never its nodename (the host name).
    job.os_name = OsNameFromOsRelease(os_release);
    job.os_id = OsIdFromOsRelease(os_release);
    struct utsname host = {};
    if (::uname(&host) == 0) {
      job.cpu_arch = host.machine;
      job.kernel_version = host.release;
    }
    const auto env = [](const char* name) {
      const char* value = std::getenv(name);
      return std::string(value ? value : "");
    };
    job.desktop = env("XDG_CURRENT_DESKTOP");
    job.session_type = env("XDG_SESSION_TYPE");
    job.input_method = InputMethodOf(std::getenv);
    job.chromium_version = FrameworkChromiumVersion();
    job.framework_commit = FrameworkCommit();
    // The report carries the browser's own log (Mac captureLogSnapshot,
    // FeedbackOutbox.swift:424).
    job.phi_logs_dir = PhiLogsDirectory(owner->user_data_dir_);
    return job;
  }
  std::string WriteJob(const std::string& account_dir,
                       const FeedbackJob& job,
                       const std::function<bool()>& same_account) override {
    std::string error = WriteFeedbackJob(account_dir, job, same_account);
    // Mac FeedbackOutbox.swift:132-133: a stored report asks for a run.
    if (error.empty() && owner->feedback_uploader_) {
      owner->feedback_uploader_->RequestRun();
    }
    return error;
  }
  // FeedbackUploadPort: the session's token and account service.
  // The uploader never ends the session; it only drops the cached token on
  // a 401.
  void GetAccessToken(std::function<void(std::string)> done) override {
    if (!owner->auth_) {
      done(std::string());
      return;
    }
    owner->auth_->GetAccessToken(std::move(done));
  }
  std::string AccountBaseUrl() const override {
    return owner->auth_ ? owner->auth_->AccountBaseUrl() : std::string();
  }
  void DropAccessToken() override {
    if (owner->auth_) {
      owner->auth_->InvalidateAccessToken();
    }
  }
  int64_t Now() const override {
    return static_cast<int64_t>(std::time(nullptr));
  }
  // The uploader's waits and rescans, over the shell host's PostTask.
  void PostDelayed(int delay_ms, std::function<void()> task) override {
    if (owner->shell_) {
      owner->shell_->PostClosure(delay_ms, std::move(task));
    }
  }
  bool TellGivenUp() override {
    return owner->shell_ && owner->shell_->ShowFeedbackGivenUpNotice();
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  static std::string ReadOsRelease() {
    // VERSION_ID is near the top; a longer file is read in part.
    std::string text(4096, '\0');
    size_t read = 0;
    if (FILE* file = std::fopen("/etc/os-release", "rb")) {
      read = std::fread(text.data(), 1, text.size(), file);
      std::fclose(file);
    }
    text.resize(read);
    return text;
  }
  ClientDelegate* const owner;
};

// The fresh sign-in's view of the session, the framework and the shell:
// the opener's port and the sign-in window's
// listener.
struct ClientDelegate::FreshSignInLink final
    : public FreshSignInPort,
      public LinuxShellController::SignInWindowListener {
  explicit FreshSignInLink(ClientDelegate* owner) : owner(owner) {}
  // FreshSignInPort.
  std::string BeginFreshSignIn(std::function<void(Outcome)> done) override {
    return owner->auth_ ? owner->auth_->BeginFreshSignIn(std::move(done))
                        : std::string();
  }
  void CancelSignIn() override {
    if (owner->auth_) {
      owner->auth_->CancelSignIn();
    }
  }
  uint64_t RequestBrowser() override {
    // Off the record, as the onboarding's sign-in Browser (the shared
    // session of the Incognito Spaces).
    FrameworkPort* port = owner->port();
    return port ? port->RequestIncognitoSpaceBrowser() : 0;
  }
  void ExpectBrowserInWindow(uint64_t token) override {
    if (owner->shell_) {
      owner->shell_->ExpectSignInWindowBrowser(token);
    }
  }
  void Navigate(int64_t window_id, const std::string& url) override {
    if (owner->tab_backend_) {
      owner->tab_backend_->Navigate(window_id, url);
    }
  }
  void CloseWindow() override {
    if (owner->shell_) {
      owner->shell_->CloseSignInWindow();
    }
  }
  // LinuxShellController::SignInWindowListener.
  void OnSignInWindowReady(int64_t window_id) override {
    if (owner->fresh_sign_in_) {
      owner->fresh_sign_in_->OnWindowReady(window_id);
    }
  }
  void OnSignInWindowClosedByUser() override {
    if (owner->fresh_sign_in_) {
      owner->fresh_sign_in_->OnWindowClosedByUser();
    }
  }
  void OnSignInWindowBrowserGone() override {
    if (owner->fresh_sign_in_) {
      owner->fresh_sign_in_->OnBrowserGone();
    }
  }
  ClientDelegate* const owner;
};

// The avatar's view of the account and the windows:
// the session's token and account service, the shell's footer.
struct ClientDelegate::AvatarLink final : public AccountAvatarPort {
  explicit AvatarLink(ClientDelegate* owner) : owner(owner) {}
  void GetAccessToken(std::function<void(std::string)> done) override {
    if (!owner->auth_) {
      done(std::string());
      return;
    }
    owner->auth_->GetAccessToken(std::move(done));
  }
  void DropAccessToken() override {
    if (owner->auth_) {
      owner->auth_->InvalidateAccessToken();
    }
  }
  std::string AccountBaseUrl() const override {
    return owner->auth_ ? owner->auth_->AccountBaseUrl() : std::string();
  }
  void Show(const std::string& image) override {
    if (owner->shell_) {
      owner->shell_->SetAccountPicture(image);
    }
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  ClientDelegate* const owner;
};

// The nickname save's view of the account (the onboarding's name step): the
// session's token and account service, the account's kept profile.
struct ClientDelegate::NicknameLink final : public NicknameSavePort {
  explicit NicknameLink(ClientDelegate* owner) : owner(owner) {}
  void GetAccessToken(std::function<void(std::string)> done) override {
    if (!owner->auth_) {
      done(std::string());
      return;
    }
    owner->auth_->GetAccessToken(std::move(done));
  }
  void DropAccessToken() override {
    if (owner->auth_) {
      owner->auth_->InvalidateAccessToken();
    }
  }
  std::string AccountBaseUrl() const override {
    return owner->auth_ ? owner->auth_->AccountBaseUrl() : std::string();
  }
  void KeepProfile(const AccountProfile& profile) override {
    if (!KeepAccountProfile(owner->user_data_dir_, profile)) {
      Log("nickname save: the profile could not be kept");
    }
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  ClientDelegate* const owner;
};

// The reader channel's framework calls: the answers and the
// broadcast go straight to the framework; its waits are the shell host's
// PostTask, as the feedback upload's.
struct ClientDelegate::ReaderLink final : public ReaderChannelPort {
  explicit ReaderLink(ClientDelegate* owner) : owner(owner) {}
  void Respond(const std::string& request_id,
               const std::string& response_json) override {
    owner->framework_->RespondToExtensionMessage(request_id.c_str(),
                                                 response_json.c_str());
  }
  void Fail(const std::string& request_id, const std::string& error) override {
    owner->framework_->FailExtensionMessage(request_id.c_str(), error.c_str());
  }
  bool Broadcast(const std::string& type,
                 const std::string& payload_json) override {
#ifdef PHI_CLIENT_OVERLAY_DEMO
    // The demo's E chord (client/demo/overlay_demo.h): the extension is
    // silent, the channel waits out its limit.
    if (type == "reader.extract" && DemoReaderExtensionSilent()) {
      return true;
    }
#endif
    return owner->framework_->BroadcastToExtensions(type.c_str(),
                                                    payload_json.c_str());
  }
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    if (!owner->shell_) {
      return false;
    }
    owner->shell_->PostClosure(delay_ms, std::move(task));
    return true;
  }
  int64_t NowMs() override {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  ClientDelegate* const owner;
};

// The History pages' framework calls (phi_framework_api.h:2136-2195).
struct ClientDelegate::HistoryLink final : public HistoryBackend {
  explicit HistoryLink(ClientDelegate* owner) : owner(owner) {}
  int64_t QueryHistory(const std::string& profile_id,
                       const std::string& query_json) override {
    return owner->framework_->QueryHistory(profile_id.c_str(),
                                           query_json.c_str());
  }
  void CancelHistoryRequest(const std::string& profile_id,
                            int64_t request_id) override {
    owner->framework_->CancelHistoryRequest(profile_id.c_str(), request_id);
  }
  std::string NormalizeHistoryHost(const std::string& input) override {
    // Scratch text: copied at once.
    const char* host = owner->framework_->NormalizeHistoryHost(input.c_str());
    return host ? host : "";
  }
  int64_t DeleteHistoryVisits(const std::string& profile_id,
                              const std::string& ids_json) override {
    return owner->framework_->DeleteHistoryVisits(profile_id.c_str(),
                                                  ids_json.c_str());
  }
  int64_t ExistingHistoryVisits(const std::string& profile_id,
                                const std::string& ids_json) override {
    return owner->framework_->ExistingHistoryVisits(profile_id.c_str(),
                                                    ids_json.c_str());
  }
  int64_t ClearHistoryData(const std::string& profile_id,
                           int period,
                           bool include_site_data) override {
    return owner->framework_->ClearHistoryData(profile_id.c_str(), period,
                                               include_site_data);
  }
  ClientDelegate* const owner;
};

// The content blocking calls (phi_framework_api.h:2057-2078).
struct ClientDelegate::ContentBlockingLink final
    : public ContentBlockingBackend {
  explicit ContentBlockingLink(ClientDelegate* owner) : owner(owner) {}
  int64_t RequestContentBlockingSettings(
      const std::string& profile_id) override {
    return owner->framework_->RequestContentBlockingSettings(
        profile_id.c_str());
  }
  int64_t SetContentBlockingCategory(const std::string& profile_id,
                                     ContentBlockingCategory category,
                                     bool enabled) override {
    return owner->framework_->SetContentBlockingCategory(profile_id.c_str(),
                                                         category, enabled);
  }
  int64_t SetContentBlockingList(const std::string& profile_id,
                                 const std::string& list_id,
                                 bool checked) override {
    return owner->framework_->SetContentBlockingList(profile_id.c_str(),
                                                     list_id.c_str(), checked);
  }
  int64_t AddContentBlockingCustomList(const std::string& profile_id,
                                       const std::string& name,
                                       const std::string& url,
                                       const std::string& rules) override {
    return owner->framework_->AddContentBlockingCustomList(
        profile_id.c_str(), name.c_str(), url.c_str(), rules.c_str());
  }
  int64_t RemoveContentBlockingCustomList(const std::string& profile_id,
                                          const std::string& list_id) override {
    return owner->framework_->RemoveContentBlockingCustomList(
        profile_id.c_str(), list_id.c_str());
  }
  int64_t DownloadContentBlockingLists(
      const std::string& profile_id,
      const std::string& list_ids_json) override {
    return owner->framework_->DownloadContentBlockingLists(
        profile_id.c_str(), list_ids_json.c_str());
  }
  ClientDelegate* const owner;
};

// The drive table's framework calls: the
// take-backs go straight to the framework; the check is the shell host's
// PostTask, as the reader channel's waits.
struct ClientDelegate::DriveLink final : public AgentDriveTablePort {
  explicit DriveLink(ClientDelegate* owner) : owner(owner) {}
  void SetUserReclaimedTabs(const std::vector<int32_t>& tabs) override {
    owner->framework_->SetUserReclaimedTabs(
        tabs.empty() ? nullptr : tabs.data(), static_cast<int>(tabs.size()));
  }
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    if (!owner->shell_) {
      return false;
    }
    owner->shell_->PostClosure(delay_ms, std::move(task));
    return true;
  }
  // CLOCK_BOOTTIME: monotonic, and it counts a suspend (Windows'
  // GetTickCount64 does too), so a take-back runs out across a sleep.
  int64_t NowMs() override {
    timespec now{};
    // <time.h> is the header for CLOCK_BOOTTIME; include-cleaner wants
    // glibc's <bits/time.h>, which is not one to include.
    clock_gettime(CLOCK_BOOTTIME, &now);  // NOLINT(misc-include-cleaner)
    return (static_cast<int64_t>(now.tv_sec) * 1000) + (now.tv_nsec / 1000000);
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  ClientDelegate* const owner;
};

// The Archived Tabs channel's port (archive_pages.h).
struct ClientDelegate::ArchivePagesLink final : public ArchivePagesPort {
  explicit ArchivePagesLink(ClientDelegate* owner) : owner(owner) {}
  TabArchiveStore* Store() override {
    return owner->archive_ && owner->archive_->is_open() ? owner->archive_.get()
                                                         : nullptr;
  }
  std::set<std::string> ClosingRecordIds() override {
    return owner->auto_archiver_ ? owner->auto_archiver_->ClosingRecordIds()
                                 : std::set<std::string>();
  }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) override {
    return owner->StoredSpacesOf(profile_id);
  }
  void Restore(const std::vector<std::string>& ids,
               const std::string& target_space_id,
               std::function<void(const ArchiveRestoreResult&)> done) override {
    if (!owner->archive_restore_) {
      done(ArchiveRestoreResult{ArchiveRestoreError::kUnavailable, {}});
      return;
    }
    owner->archive_restore_->Restore(ids, target_space_id, std::move(done));
  }

  ClientDelegate* const owner;
};

// The Archived Tabs restore's calls (archive_restore.h): the account's store
// and stored Spaces as Archived Tabs reads them, the Space's Browser and its
// strip from the shell, the batch from the framework, the closes as the tab
// backend's.
struct ClientDelegate::ArchiveRestoreLink final : public ArchiveRestorePort {
  explicit ArchiveRestoreLink(ClientDelegate* owner) : owner(owner) {}
  TabArchiveStore* Store() override {
    return owner->archive_ && owner->archive_->is_open() ? owner->archive_.get()
                                                         : nullptr;
  }
  std::set<std::string> ClosingRecordIds() override {
    return owner->auto_archiver_ ? owner->auto_archiver_->ClosingRecordIds()
                                 : std::set<std::string>();
  }
  bool ProfileLoaded(const std::string& profile_id) override {
    const ProfileInfo* profile = owner->profiles_.Find(profile_id);
    return profile && profile->loaded;
  }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) override {
    return owner->StoredSpacesOf(profile_id);
  }
  void RequestBrowser(const std::string& space_id,
                      std::function<void(int64_t window)> done) override {
    if (!owner->shell_) {
      done(0);
      return;
    }
    owner->shell_->ActivateUserSpaceBrowser(space_id, std::move(done));
  }
  std::optional<AutoArchiveWindow> LiveWindow(int64_t window) override {
    return owner->shell_ ? owner->shell_->AutoArchiveWindowOf(window)
                         : std::nullopt;
  }
  int32_t NewTabAnchor(int64_t window) override {
    return owner->shell_ ? owner->shell_->ArchiveRestoreNewTabAnchor(window)
                         : 0;
  }
  std::string RestoreTabs(int64_t window,
                          const std::string& order_json,
                          const std::string& groups_json,
                          const std::string& splits_json) override {
    if (owner->restore_tabs_override_) {
      return owner->restore_tabs_override_(window, order_json, groups_json,
                                           splits_json);
    }
    // Framework-owned scratch (rule 5): copied at once.
    const char* answer = owner->framework_
                             ? owner->framework_->RestoreTabs(
                                   window, order_json.c_str(),
                                   groups_json.c_str(), splits_json.c_str())
                             : nullptr;
    return answer ? std::string(answer) : std::string("{}");
  }
  bool CloseTab(int64_t window, int32_t tab) override {
    return owner->tab_backend_ && owner->tab_backend_->CloseTab(window, tab);
  }
  bool ActivateTab(int64_t window, int32_t tab) override {
    return owner->tab_backend_ && owner->tab_backend_->ActivateTab(window, tab);
  }
  ClientDelegate* const owner;
};

// Auto Archive's framework calls (the scan's and the archiver's): the Phi
// windows' live Browsers from the shell, the timers as the drive table's,
// the closes as the tab backend's, the notice as the overlay's.
struct ClientDelegate::ArchiveLink final : public AutoArchiverPort {
  explicit ArchiveLink(ClientDelegate* owner) : owner(owner) {}
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    if (!owner->shell_) {
      return false;
    }
    owner->shell_->PostClosure(delay_ms, std::move(task));
    return true;
  }
  // CLOCK_BOOTTIME: a sleep counts, so a tick that comes late after one
  // shows it (client/auto_archive.h).
  int64_t MonotonicMs() override {
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);  // NOLINT(misc-include-cleaner)
    return (static_cast<int64_t>(now.tv_sec) * 1000) + (now.tv_nsec / 1000000);
  }
  int64_t WallClockMs() override {
#ifdef PHI_CLIENT_OVERLAY_DEMO
    // The demo's H chord (client/demo/overlay_demo.h): 13 idle hours for the
    // auto-archive scenario.
    return owner->WallClockMs() + DemoAutoArchiveAheadMs();
#else
    return owner->WallClockMs();
#endif
  }
  TabArchiveStore* Store() override {
    return owner->archive_ && owner->archive_->is_open() ? owner->archive_.get()
                                                         : nullptr;
  }
  std::vector<AutoArchiveWindow> LiveWindows() override {
    return owner->shell_ ? owner->shell_->AutoArchiveWindows()
                         : std::vector<AutoArchiveWindow>();
  }
  std::optional<AutoArchiveWindow> LiveWindow(int64_t window) override {
    return owner->shell_ ? owner->shell_->AutoArchiveWindowOf(window)
                         : std::nullopt;
  }
  std::string TabArchiveStateJson(int64_t window) override {
    // Framework-owned scratch (rule 5): copied at once.
    const char* json = owner->framework_
                           ? owner->framework_->TabArchiveStateJson(window)
                           : nullptr;
#ifdef PHI_CLIENT_OVERLAY_DEMO
    return DemoAutoArchiveStates(json ? std::string(json) : std::string("[]"));
#else
    return json ? std::string(json) : std::string("[]");
#endif
  }
  bool IsDriven(int32_t tab) override {
    return owner->drives_ && owner->drives_->IsDriven(tab);
  }
  bool Quitting() override {
    return owner->shell_ && owner->shell_->quitting();
  }
  void Log(const std::string& line) override {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  }
  bool CloseTab(int64_t window, int32_t tab) override {
    return owner->tab_backend_ && owner->tab_backend_->CloseTab(window, tab);
  }
  std::string NewRecordId() override { return NewTabArchiveRecordId(); }
  int64_t ShellOf(int64_t window) override {
    return owner->shell_ ? owner->shell_->AutoArchiveShellOf(window) : 0;
  }
  uint32_t ShowNotice(int64_t shell,
                      const NoticeSpec& notice,
                      OverlayCallback callback) override {
    return owner->shell_ ? owner->shell_->overlay().ShowNotice(
                               shell, notice, std::move(callback))
                         : 0;
  }
  int32_t OpenTab(int64_t window, const std::string& url) override {
    return owner->tab_backend_ ? owner->tab_backend_->OpenTab(window, url) : 0;
  }
  void CloseNotice(int64_t shell, uint32_t id) override {
    if (owner->shell_) {
      owner->shell_->overlay().CloseNotice(shell, id);
    }
  }
  void ClosingArchivesChanged() override {
    if (owner->shell_) {
      owner->shell_->OnArchivesChanged();
    }
  }
  int32_t OpenBackgroundTab(int64_t window,
                            const std::string& url,
                            const std::string& title,
                            int32_t after_tab) override {
    return owner->tab_backend_ ? owner->tab_backend_->OpenBackgroundTab(
                                     window, url, title, after_tab)
                               : 0;
  }
  std::string CreateSplit(int64_t window,
                          int32_t primary,
                          int32_t secondary,
                          bool horizontal) override {
    return owner->tab_backend_ ? owner->tab_backend_->CreateSplit(
                                     window, primary, secondary, horizontal)
                               : std::string();
  }
  bool AddTabToSplit(int64_t window,
                     const std::string& split,
                     int32_t tab,
                     int slot) override {
    return owner->tab_backend_ &&
           owner->tab_backend_->AddTabToSplit(window, split, tab, slot);
  }
  bool SetSplitFractions(int64_t window,
                         const std::string& split,
                         const std::vector<double>& fractions) override {
    return owner->framework_ && !fractions.empty() &&
           owner->framework_->UpdateSplitFractions(
               window, split.c_str(), fractions.data(),
               static_cast<int>(fractions.size()));
  }
  bool ActivateTab(int64_t window, int32_t tab) override {
    return owner->tab_backend_ && owner->tab_backend_->ActivateTab(window, tab);
  }
  int32_t TabDialogState(int64_t window, int32_t tab) override {
    return owner->shell_ ? owner->shell_->AutoArchiveTabDialog(window, tab)
                         : phi_framework::kTabDialogNone;
  }
  ClientDelegate* const owner;
};

ReaderChannelPort* ClientDelegate::reader_port() {
  if (reader_port_override_) {
    return reader_port_override_;
  }
  return reader_link_.get();
}

// The account store's Space table holds every stored Space of every
// profile (core_space_source.cc LoadSpaces, phi_local_store.cc Spaces); a
// store that did not open gives only a built-in stand-in.
std::optional<std::map<std::string, std::string>>
ClientDelegate::StoredSpacesOf(const std::string& profile_id) {
  SpaceSource* source = space_source_.get();
  PinStore* store = source ? source->Pins() : nullptr;
  if (!store || !store->Usable()) {
    return std::nullopt;
  }
  std::map<std::string, std::string> spaces;
  for (const SpaceInfo& space : source->LoadSpaces()) {
    if (space.profile_id == profile_id) {
      spaces[space.id] = space.name;
    }
  }
  return spaces;
}

ClientDelegate::~ClientDelegate() {
  // The fresh sign-in's window tells nobody from now on.
  if (shell_ && fresh_sign_in_link_) {
    shell_->SetSignInWindowListener(nullptr);
  }
  // Nothing of Auto Archive or of a restore runs after this (their posted
  // tasks and late Browsers see them stopped).
  if (archive_restore_) {
    archive_restore_->Stop();
  }
  if (auto_archive_) {
    auto_archive_->Stop();
  }
  if (auto_archiver_) {
    auto_archiver_->Stop();
  }
  // The Reader channel goes before the agent tasks' framework calls.
  agent_browsers_.set_reader(nullptr);
  // The table goes with the delegate: the shell stops drawing from it.
  if (shell_ && drives_) {
    shell_->SetAgentDrives(nullptr);
  }
  // Nor from the history calls that go with it.
  if (shell_ && history_backend()) {
    shell_->SetHistoryBackend(nullptr);
  }
  // Nor from the content blocking calls, of which it tells nobody from now on.
  if (shell_) {
    if (account_) {
      shell_->content_blocking()->RemoveObserver(account_.get());
    }
    shell_->SetContentBlockingBackend(nullptr);
  }
  // Nor from the archive, which tells nobody from now on.
  if (archive_) {
    archive_->SetOnRecordsChanged(nullptr);
  }
  if (shell_ && archive_pages_link_) {
    shell_->SetArchiveSource(nullptr);
  }
  // The card outlives the delegate; a later answer must not reach it.
  if (default_browser_) {
    default_browser_->SetOnChanged(nullptr);
  }
}

#ifdef PHI_CLIENT_OVERLAY_DEMO
void ClientDelegate::DemoAutoArchiveScanSoon() {
  if (auto_archive_) {
    auto_archive_->ScanSoon();
  }
}
#endif

void ClientDelegate::SetDefaultBrowser(DefaultBrowser* browser) {
  if (default_browser_) {
    default_browser_->SetOnChanged(nullptr);
  }
  default_browser_ = browser;
  if (browser) {
    browser->SetOnChanged([this] {
      if (settings_) {
        settings_->Refresh();
      }
    });
  }
}

void ClientDelegate::SetAboutWindow(AboutWindow* window) {
  about_links_ = std::make_unique<AboutLinks>(this);
  window->SetActions(about_links_.get());
}

void ClientDelegate::EnableAccess(std::vector<std::string> args) {
  access_enabled_ = true;
  args_ = std::move(args);
}

AccessController* ClientDelegate::access() const {
  return account_ ? &account_->access : nullptr;
}

InstanceHost* ClientDelegate::instances() {
  return instances_override_ ? instances_override_ : &instance_host_;
}

FrameworkPort* ClientDelegate::port() {
  return port_override_ ? port_override_ : port_.get();
}

void ClientDelegate::OpenDataAccount(const std::string& account_id) {
  const std::string wanted =
      account_id == kGuestDataAccountId ? std::string() : account_id;
  if (store_open_ && wanted == data_account_) {
    return;
  }
  // The new store goes to the shell before the old one closes: the shell's
  // pinned and bookmark actions hold the old one until then.
  std::unique_ptr<SpaceSource> next = OpenSpaceSource(wanted);
  // The old store tells the shell nothing more.
  if (space_source_) {
    space_source_->SetObserver(nullptr);
  }
  shell_->SetSpaces(next.get(), instances());
  space_source_ = std::move(next);
  FollowSyncedSettings();
  // The archive follows the account (Mac TabArchiveCoordinator.swift:132-136;
  // Windows reopens it with the account's localDB): the old file is closed
  // and the new account's opened now, in the directory the core's store was
  // just opened in. A file that cannot be used leaves Auto Archive without a
  // store for this account; the file is not touched.
  if (!archive_) {
    archive_ = std::make_unique<TabArchiveStore>();
    // Every change of the records reaches the History pages (Mac
    // LocalStore.tabArchiveChanged, NativeHistoryViewController.swift:
    // 45-48), the account switch below included.
    archive_->SetOnRecordsChanged([this] {
      if (shell_) {
        shell_->OnArchivesChanged();
      }
    });
  }
  const TabArchiveStore::OpenResult archive =
      archive_->Open(TabArchiveDirectory(user_data_dir_, wanted));
  if (archive != TabArchiveStore::OpenResult::kOk) {
    std::fprintf(stderr,
                 "[PhiClient] the tab archive store could not be opened (%s)\n",
                 archive == TabArchiveStore::OpenResult::kNewerFormat
                     ? "needs a newer Phi"
                 : archive == TabArchiveStore::OpenResult::kUnreadable
                     ? "unreadable, left as it is"
                     : "failed");
  }
  // The account's custom shortcuts (Mac Account.swift:158 reloads them in the
  // account setter). A file that cannot be used hands the shell nothing of
  // the previous account; the file itself is not touched.
  if (!custom_shortcuts_.Reload(CustomShortcutsPath(user_data_dir_, wanted))) {
    std::fprintf(stderr,
                 "[PhiClient] custom shortcuts could not be loaded (%s); the "
                 "default keys apply and the file is left as it is\n",
                 custom_shortcuts_.load_error().c_str());
  }
  shell_->SetShortcutOverrides(custom_shortcuts_.overrides());
  data_account_ = wanted;
  store_open_ = true;
  StoreChangedForArchives();
  TellSettingsOfSyncHost();
}

void ClientDelegate::ReopenDataAccount() {
  // Try Again of the "couldn't be opened" dialog (Mac
  // AccountDataCore.swift:945-947, open() = start(), :526-528): the same
  // account, opened again in place. The new store goes to the shell first
  // and the failed one is destroyed after (its mount is released then); the
  // windows stay. The tab archive does not depend on the store: not opened
  // again.
  if (!store_open_ || !shell_) {
    return;
  }
  std::unique_ptr<SpaceSource> next = OpenSpaceSource(data_account_);
  if (space_source_) {
    space_source_->SetObserver(nullptr);
  }
  shell_->ReplaceStore(next.get());
  space_source_ = std::move(next);
  FollowSyncedSettings();
  StoreChangedForArchives();
  TellSettingsOfSyncHost();
}

void ClientDelegate::FollowSyncedSettings() {
  if (account_) {
    account_->synced_settings->Follow(space_source_ ? space_source_->Settings()
                                                    : nullptr);
  }
}

void ClientDelegate::StoreChangedForArchives() {
  if (auto_archiver_) {
    auto_archiver_->OnStoreChanged();
  }
  if (auto_archive_) {
    auto_archive_->OnStoreChanged();
  }
  if (archive_restore_) {
    archive_restore_->OnStoreChanged();
  }
}

std::unique_ptr<SpaceSource> ClientDelegate::OpenSpaceSource(
    const std::string& wanted) {
  // The store is the data core's (the default; PHI_LINUX_DATA_CORE=0 opens
  // the old store): what it
  // needs of the client, standard types only.
  DataCoreHost data_core;
  data_core.list_profiles_json = [this] {
    FrameworkPort* framework = port();
    return framework ? framework->ListProfilesJson() : std::string();
  };
  // The data core's delete_profile effect: it
  // reads the list back itself.
  data_core.delete_native_profile = [this](const std::string& profile_id) {
    if (FrameworkPort* framework = port()) {
      framework->DeleteProfile(profile_id);
    }
  };
  // The data core's create_profile: its native
  // creation joins the agent's queue: one framework creation at a
  // time, since OnProfileCreated names no request; the name and the
  // account are checked again when its turn comes, and either refusal
  // makes nothing (""). The
  // mount's account is the client's while this store's account is the
  // open data account.
  const auto current = [this, wanted] {
    return store_open_ && data_account_ == wanted;
  };
  data_core.create_native_profile =
      [this, current](const std::string& name,
                      std::function<void(const std::string&)> done) {
        agent_creates_.push_back({name, std::move(done), current});
        StartAgentCreate();
      };
  data_core.is_current_account = current;
  if (phi_framework::PhiLinuxShellHost* host =
          shell_ ? shell_->shell_host() : nullptr) {
    data_core.post_from_any_thread = [host](DataCoreTask task, void* context) {
      return host->PostTaskFromAnyThread(task, context);
    };
  }
  // The native profiles' directories and the record of their incarnations.
  if (!user_data_dir_.empty()) {
    std::error_code error;
    const std::filesystem::path absolute =
        std::filesystem::absolute(user_data_dir_, error);
    if (!error) {
      data_core.user_data_dir = absolute.string();
    }
  }
  data_core.backend = SyncBackendName();
  data_core.sync = SyncConfigFor(wanted, data_core);
  if (account_ && account_->preferences) {
    // The capture reads as the mirror does.
    const GlobalPreferences& preferences = *account_->preferences;
    const auto read = [&preferences](SyncedSetting key) {
      return ReadSyncedSetting(preferences, key);
    };
    data_core.settings.open_new_tab_page_on_cmd_t =
        std::get<bool>(read(SyncedSetting::kOpenNewTabPageOnCmdT));
    data_core.settings.always_show_url_path =
        std::get<bool>(read(SyncedSetting::kAlwaysShowUrlPath));
    data_core.settings.suppress_close_incognito_space_warning = std::get<bool>(
        read(SyncedSetting::kSuppressCloseIncognitoSpaceWarning));
    data_core.settings.layout_mode =
        std::get<std::string>(read(SyncedSetting::kLayoutMode));
    data_core.settings.auto_picture_in_picture_mode =
        std::get<std::string>(read(SyncedSetting::kAutoPictureInPictureMode));
    data_core.settings.appearance =
        std::get<int64_t>(read(SyncedSetting::kAppearance));
    data_core.settings.new_tabs_at_top =
        std::get<bool>(read(SyncedSetting::kNewTabsAtTop));
  }
  // The test probe sees the whole host, sync configuration included.
  if (data_core_host_probe_) {
    data_core_host_probe_(data_core);
  }
  return space_source_opener_
             ? space_source_opener_(wanted)
             : OpenCoreSpaceSource(user_data_dir_, wanted, &data_core);
}

std::shared_ptr<const SyncHostConfig> ClientDelegate::SyncConfigFor(
    const std::string& wanted,
    const DataCoreHost& host) {
  if (!sync_plan_) {
    // PHI_LINUX_SYNC is read once, at the first store.
    sync_plan_ = PlanSync(args_, std::getenv(kPhiLinuxSyncSwitch),
                          kSupportsAuthentication);
    std::fprintf(stderr, "[PhiClient] sync: %s\n",
                 sync_plan_->offered        ? "on for a signed-in account"
                 : !kSupportsAuthentication ? "off (this build has no sign-in)"
                                            : "off");
  }
  sync_inputs_.reset();
  // Never the guest's store (Mac DataCoreMountOwner.swift:55-58); an
  // account's store whatever its onboarding phase (Mac
  // syncAllowed, AccountDataCore.swift:257-259).
  if (wanted.empty() || !sync_plan_->offered || !auth_ ||
      !host.post_from_any_thread) {
    return nullptr;
  }
  auto inputs = std::make_shared<SyncInputs>();
  AccountSyncSetup setup;
  setup.sub = wanted;
  setup.user_data_dir = user_data_dir_;
  setup.base_url = sync_plan_->base_url;
  setup.start_over_requests = sync_plan_->start_over_requests;
  setup.session = auth_;
  setup.post = ClosurePoster(host.post_from_any_thread);
  setup.inputs = inputs;
  // The host duties of "Use your account's data", in Mac's
  // order (DataCoreReplace.swift:219-245, DataCoreAppBridges.swift:56-117).
  setup.replace_duties = [this, wanted](const std::vector<std::string>& removed)
      -> std::optional<std::string> {
    // (a) The windows are this mount's: its account is the open data
    // account (as is_current_account).
    if (!store_open_ || data_account_ != wanted) {
      return std::string("not_current");
    }
    // (b) No import runs: Linux imports nothing into Spaces, so
    // there is nothing to check. Without the shell the rest cannot be told.
    if (!shell_) {
      return std::string("unknown");
    }
    // (c)-(f): the Spaces, the agent tasks, the default Space, the windows.
    return shell_->TakeSpacesOffForReplace(removed);
  };
  // Mac AccountDataCore.swift:281-286: the fresh sign-in of a
  // request to start sync over, through the process's one opener,
  // looked up at each call: this store may open before the
  // framework is ready. No opener yet (or the delegate going): kFailed at
  // once.
  const std::weak_ptr<bool> alive = sync_sign_in_alive_;
  setup.begin_fresh_sign_in =
      [this, alive](std::function<void(AuthSession::FreshLoginOutcome)> done) {
        FreshSignInOpener* const opener =
            alive.lock() ? fresh_sign_in() : nullptr;
        if (!opener) {
          done(AuthSession::FreshLoginOutcome::kFailed);
          return;
        }
        opener->Begin(std::move(done));
      };
  setup.cancel_fresh_sign_in = [this, alive] {
    if (!alive.lock()) {
      return;
    }
    if (FreshSignInOpener* const opener = fresh_sign_in()) {
      opener->Cancel();
    }
  };
  std::shared_ptr<const SyncHostConfig> config = MakeAccountSyncConfig(setup);
  if (config) {
    sync_inputs_ = std::move(inputs);
  }
  return config;
}

bool ClientDelegate::SyncOffered() const {
  return sync_plan_ && sync_plan_->offered;
}

std::unique_ptr<SyncPaneSource> ClientDelegate::OpenSyncPane() {
  // The guest's mount has no inputs; nor has a store opened while sync
  // is not offered.
  phi_framework::PhiLinuxShellHost* const host =
      shell_ ? shell_->shell_host() : nullptr;
  if (!SyncOffered() || !sync_inputs_ || !host) {
    return nullptr;
  }
  return sync_inputs_->OpenPane(
      ClosurePoster([host](DataCoreTask task, void* context) {
        return host->PostTaskFromAnyThread(task, context);
      }));
}

void ClientDelegate::TellSettingsOfSyncHost() {
  // The store was replaced, and its mount's sync host with it: a Sync pane
  // that shows reads the new one (Mac DataCoreSyncPaneView.swift:
  // 97-101). The store opened synchronously, so a new host is ready.
  if (settings_) {
    settings_->SyncHostChanged();
  }
}

bool ClientDelegate::SyncAccountSignedIn() const {
  return auth_ && auth_->signed_in() && !auth_->reauth_required() &&
         !data_account_.empty() && auth_->user().sub == data_account_;
}

void ClientDelegate::TellSyncOfSignIn(
    bool signed_in_before,
    const std::shared_ptr<SyncInputs>& inputs_before) {
  // A sign-in into the store that stayed open (re-authentication); a
  // sign-in that opened the store anew is covered by the mount's own
  // unlock.
  if (SignInReachesTheOpenStore(signed_in_before, SyncAccountSignedIn(),
                                inputs_before.get(), sync_inputs_.get())) {
    sync_inputs_->OnSignInCompleted();
  }
}

void ClientDelegate::OnPhiWindowActive(bool active) {
  // Mac AccountDataCore.swift:239-243.
  const PhiWindowFocus::Step step = sync_focus_.OnPhiWindowActive(active);
  // Mac's application activation (AppControlle+LaunchInfo.swift:425-434).
  if (step.foreground && telemetry_ && account_) {
    CaptureApplicationOpenedIfDue(*telemetry_, *account_->preferences,
                                  account_->access.access() == Access::kGuest,
                                  WallClockMs());
  }
  if (!sync_inputs_) {
    return;
  }
  if (step.retry_keys) {
    sync_inputs_->RetryHeldKeys();
  }
  if (step.foreground) {
    sync_inputs_->OnForeground();
  }
}

int64_t ClientDelegate::WallClockMs() const {
  if (wall_clock_) {
    return wall_clock_();
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

void ClientDelegate::SetShell(LinuxShellController* shell) {
  // The store outlives the controller it told of its changes:
  // PhiClientBindLinuxShell takes the shell away here before it deletes
  // it, and the next controller is given the store at the next account.
  // In the product no second bind comes while a store is open: the
  // framework binds once, before OnFrameworkReady opens the first store
  // (phi_framework_impl.cc:6090, BindLinuxShell's `if (Host()) return;`
  // at linux_shell_host.cc:651-653), so no store is handed over here.
  if (shell != shell_ && space_source_) {
    space_source_->SetObserver(nullptr);
  }
  if (shell != shell_ && shell_) {
    shell_->SetPhiWindowActivation(nullptr);
    if (account_) {
      shell_->content_blocking()->RemoveObserver(account_.get());
    }
  }
  if (shell != shell_ && shell && account_) {
    shell->content_blocking()->AddObserver(account_.get());
  }
  shell_ = shell;
  if (shell_) {
    // The agent drives (null until the framework is ready).
    shell_->SetAgentDrives(drives_.get());
    shell_->SetHistoryBackend(history_backend());
    shell_->SetContentBlockingBackend(content_blocking_backend());
    if (!archive_pages_link_) {
      archive_pages_link_ = std::make_unique<ArchivePagesLink>(this);
    }
    shell_->SetArchiveSource(archive_pages_link_.get());
    shell_->SetCommandHost(&commands_);
    shell_->SetDownloadsSource(&downloads_);
    shell_->SetStoreReopener([this] { ReopenDataAccount(); });
    shell_->SetPhiWindowActivation(
        [this](bool active) { OnPhiWindowActive(active); });
    // The framework's close of a Browser, for the closers below.
    const auto close_browser = [this](int64_t window_id) {
      if (FrameworkPort* port = this->port()) {
        port->CloseBrowserWindow(window_id);
      }
    };
    // A Browser of a finished sign-in that no shell could hold is closed from
    // a task of the controller (never inside OnBrowserWindowCreated).
    shell_->SetStrayCloser(close_browser);
    // Reader View: the broadcast and the clock of the
    // extension's channel, and the framework's close.
    shell_->SetReaderPorts(
        [this](const std::string& type, const std::string& payload) {
          ReaderChannelPort* link = reader_port();
          return link && link->Broadcast(type, payload);
        },
        [this] {
          ReaderChannelPort* link = reader_port();
          return link ? link->NowMs() : 0;
        },
        close_browser);
    // Peek: the framework's close of a Peek Browser.
    shell_->SetPeekCloser(close_browser);
    // The profile menu's "Sign in".
    shell_->SetSignInRequester([this] {
      if (account_) {
        account_->access.ShowSignIn();
      }
    });
    // The New Space form's New Profile dialog.
    shell_->SetProfileCreator(
        [this](phi_framework::ShellId shell, const std::string& name) {
          RequestProfile(name, shell);
        });
    // The app menu's Delete Profile, once confirmed.
    shell_->SetProfileDeleter(
        [this](phi_framework::ShellId shell, const std::string& profile_id) {
          DeleteProfileRequest(profile_id, shell);
        });
    // An agent's profiles.create and .rename.
    shell_->SetAgentProfiles(this);
  }
}

void ClientDelegate::OnFrameworkReady(phi_framework::PhiFramework* framework,
                                      const char* user_data_dir_utf8) {
  // First, so the lines of everything below are in the file too.
  if (log_file_starter_ && framework && user_data_dir_utf8 &&
      *user_data_dir_utf8) {
    log_file_starter_(user_data_dir_utf8);
  }
  framework_ = framework;
  commands_.set_framework(framework);
  downloads_.set_framework(framework);
  if (tab_backend_) {
    tab_backend_->SetFramework(framework);
  }
  if (!port_override_) {
    port_ = framework ? std::make_unique<PhiFrameworkPort>(framework) : nullptr;
  }
  // The extension message channel: every message is answered
  // from the start on, whatever else is enabled.
  if (framework && !reader_) {
    if (!reader_port_override_) {
      reader_link_ = std::make_unique<ReaderLink>(this);
    }
    reader_ = std::make_unique<ReaderChannel>(*reader_port());
    // Mirage's reports reach Reader View.
    reader_->SetStateListener([this](const std::string& payload) {
      if (shell_) {
        shell_->OnReaderState(payload);
      }
    });
    // And its reader.offerable reports reach the address bar's button.
    reader_->SetOfferableListener([this](const std::string& payload) {
      if (shell_) {
        shell_->OnReaderOfferable(payload);
      }
    });
    // The reader's style lives in the device-wide preferences, as Mac's
    // UserDefaults; none before the access state opens
    // them.
    reader_->SetStylePreferences([this]() -> GlobalPreferences* {
      return account_ ? account_->preferences.get() : nullptr;
    });
  }
  // The History tabs' pages query through the framework.
  if (framework && !history_link_) {
    history_link_ = std::make_unique<HistoryLink>(this);
    if (shell_) {
      shell_->SetHistoryBackend(history_backend());
    }
  }
  // The profiles' content blocking asks the framework.
  if (framework && !content_blocking_link_) {
    content_blocking_link_ = std::make_unique<ContentBlockingLink>(this);
    if (shell_) {
      shell_->SetContentBlockingBackend(content_blocking_backend());
    }
  }
  // The drive table: the framework reports
  // drives from the first agent connection on.
  if (framework && !drives_) {
    if (!drive_port_override_) {
      drive_link_ = std::make_unique<DriveLink>(this);
    }
    drives_ = std::make_unique<AgentDriveTable>(
        drive_port_override_ ? *drive_port_override_ : *drive_link_);
    // The shell draws what the table holds.
    if (shell_) {
      shell_->SetAgentDrives(drives_.get());
    }
  }
  // Auto Archive: armed once a store with a profile
  // that is on is open (OpenDataAccount).
  if (framework && !auto_archive_) {
    archive_link_ = std::make_unique<ArchiveLink>(this);
    auto_archiver_ = std::make_unique<AutoArchiver>(*archive_link_);
    auto_archive_ =
        std::make_unique<AutoArchive>(*archive_link_, *auto_archiver_);
    auto_archiver_->SetScanner(auto_archive_.get());
    // The Archived Tabs restore.
    archive_restore_link_ = std::make_unique<ArchiveRestoreLink>(this);
    archive_restore_ = std::make_unique<ArchiveRestore>(*archive_restore_link_);
  }
  if (spaces_enabled_ && shell_ && user_data_dir_utf8 && *user_data_dir_utf8) {
    // The store is opened here, on the UI thread, before the first profile
    // loads (Windows opens it on the UI thread too).
    // Explicit and automatic Peek are on, as Mac's defaults
    // (PhiPreferences.swift:243-246): a Shift+click and the link menu's "Open
    // Link in Peek View" open the link in a Peek card over its tab, and so
    // does a pinned tab's or bookmark's link to another site. With the access
    // state the stored switches are pushed with the other settings
    // (SettingsChanged); without it there are no preferences and the
    // defaults hold (same-site Peek is off in the framework already).
    if (port() && !access_enabled_) {
      port()->SetPeekPreferences(/*enabled=*/true, /*auto_enabled=*/true);
    }
    instance_host_.set_framework(framework);
    user_data_dir_ = user_data_dir_utf8;
    // The agent control channel is up for the whole run, before the access
    // state is known (Mac AppController.swift:186-191; Windows
    // phi_coordinator.cc:289): it reaches nothing, and the switch is read
    // at each admission. The account's settings push the switch below.
    if (agent_channel_ && framework) {
      // The agent tasks live in the shell controller; the
      // channel reaches them on the UI thread.
      agent_browsers_.set_framework(framework);
      // agentSpace.readerArticle and readerDocument.
      agent_browsers_.set_reader(reader_.get());
      shell_->SetAgentBrowsers(&agent_browsers_);
      // agentSpace.spaces.openTab and activate.
      shell_->SetUserSpaceTabs(&agent_browsers_);
      agent_channel_->SetTaskHost(shell_->agent_tasks());
      // The client's own sessions on the agent's pages: never
      // through the channel or an agent's connection.
      agent_page_devtools_ = FrameworkAgentDevTools(framework);
      shell_->SetAgentPageDevTools(agent_page_devtools_.get());
      // Who asks the user when an agent connects with the switch off.
      agent_channel_->SetAccessHost(shell_->agent_access());
      const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
      agent_channel_->Start(FrameworkAgentDevTools(framework), user_data_dir_,
                            runtime_dir ? runtime_dir : "");
      // agentSpace.captureWindow's pictures: beside the
      // channel's directory; what an earlier run left goes now, this run's
      // at exit (phi_client_main.cc).
      const std::string captures = ResolveAgentCaptureDirectory(
          user_data_dir_, runtime_dir ? runtime_dir : "", geteuid());
      ClearAgentCaptures(captures);
      RememberAgentCapturesForExit(captures);
      agent_browsers_.set_capture_directory(captures);
    }
    if (access_enabled_) {
      // The data account is chosen (and opened) from the access state, before
      // any window (Mac SpaceManager.bind; Windows OnFrameworkReady).
      // A build without sign-in starts no session (Mac LoginController.swift:
      // 161-165, AppController.swift:135-151 skip the sign-in and its
      // refresh): a session another build saved is neither read nor
      // refreshed, and the auth test switch reaches nothing.
      if (kSupportsAuthentication && wiring_ && !auth_) {
        // The keyring refused a write: the page says so.
        wiring_->SetTokenOutcomeHandler([this](WriteOutcome outcome) {
          if (outcome == WriteOutcome::kSaveFailed) {
            std::fprintf(stderr,
                         "[PhiClient] the sign-in could not be saved\n");
          } else if (outcome == WriteOutcome::kSessionMayReturn) {
            std::fprintf(stderr,
                         "[PhiClient] the sign-out could not be saved: the "
                         "old session may come back\n");
          }
          if (onboarding_) {
            // A write that works drops either message (a later save replaces
            // the old session, a later remove takes it away).
            onboarding_->SetTokenSaveFailed(outcome ==
                                            WriteOutcome::kSaveFailed);
            onboarding_->SetSessionMayReturn(outcome ==
                                             WriteOutcome::kSessionMayReturn);
          }
        });
        // Waits for the first read of the keyring; nothing is shown
        // meanwhile.
        auth_ = wiring_->Start(user_data_dir_);
      }
      account_ = std::make_unique<Account>(this, user_data_dir_);
      feedback_link_ = std::make_unique<FeedbackLink>(this);
      shell_->SetFeedbackPort(feedback_link_.get());
      // The feedback upload, over the sign-in's HTTP client: made
      // before the access state is resolved, whose first effect asks for
      // the start's run.
      HttpClient* feedback_http = feedback_http_
                                      ? feedback_http_
                                      : (wiring_ ? wiring_->http() : nullptr);
      if (auth_ && feedback_http) {
        feedback_uploader_ =
            std::make_unique<FeedbackUploader>(*feedback_link_, *feedback_http);
      }
      // The avatar, over the same client: made before the access state
      // is resolved, whose first effect names the account.
      HttpClient* avatar_http =
          avatar_http_ ? avatar_http_ : (wiring_ ? wiring_->http() : nullptr);
      if (auth_ && avatar_http) {
        avatar_link_ = std::make_unique<AvatarLink>(this);
        avatar_ = std::make_unique<AccountAvatar>(*avatar_link_, *avatar_http,
                                                  user_data_dir_);
        nickname_link_ = std::make_unique<NicknameLink>(this);
        nickname_save_ =
            std::make_unique<NicknameSave>(*nickname_link_, *avatar_http);
      }
      shell_->SetAccessGate(account_.get());
      shell_->content_blocking()->AddObserver(account_.get());
      shell_->SetLoginBrowserListener(account_.get());
      // The fresh sign-in of the signed-in account: its own window, never
      // the onboarding's sign-in.
      if (auth_) {
        fresh_sign_in_link_ = std::make_unique<FreshSignInLink>(this);
        fresh_sign_in_ =
            std::make_unique<FreshSignInOpener>(fresh_sign_in_link_.get());
        shell_->SetSignInWindowListener(fresh_sign_in_link_.get());
      }
      // The close-Incognito-Space confirmation's "Do not ask again":
      // one key of the preferences, not the object.
      GlobalPreferences* preferences = account_->preferences.get();
      // The profiles agents may not use, read at each create.
      agent_browsers_.set_preferences(preferences);
      shell_->SetAgentAutoview(account_.get());
      shell_->SetCloseIncognitoWarning(
          [preferences] {
            return preferences->Setting(kSuppressCloseIncognitoSpaceWarning);
          },
          [preferences] {
            preferences->SetSetting(kSuppressCloseIncognitoSpaceWarning, true);
          });
      // Session restore: whether this installation
      // has written a restore record.
      shell_->SetRestoreMark(
          preferences->Setting(kRestoreRecordWritten), [preferences] {
            preferences->SetSetting(kRestoreRecordWritten, true);
          });
      // The agent notification cards' popup mode, chosen in
      // a card's menu.
      shell_->SetNotificationMute(
          preferences->Setting(kAgentNotificationPopupMuted),
          [preferences](bool muted) {
            preferences->SetSetting(kAgentNotificationPopupMuted, muted);
          });
      // Whether the sidebar is hidden: Mac's one value, read
      // before any window opens and stored at each toggle of a normal window.
      shell_->SetSidebarHidden(
          preferences->Setting(kSidebarCollapsed), [preferences](bool hidden) {
            preferences->SetSetting(kSidebarCollapsed, hidden);
          });
      // A layout mode chosen in a menu or by Ctrl+Shift+L: the settings
      // cards' own path, so every Phi window and an open
      // settings window follow.
      shell_->SetLayoutModeStore([account = account_.get()](LayoutMode mode) {
        account->SetLayoutMode(mode);
      });
      // "Always Show URL Path" chosen in the Balanced bar's menu.
      shell_->SetAlwaysShowUrlPathStore(
          [account = account_.get()](bool always) {
            account->SetAlwaysShowUrlPath(always);
          });
      // "Bottom Buttons" of the tab area's menu.
      shell_->SetFooterButtons(
          {preferences->Setting(kSidebarBottomBarShowsProfile),
           preferences->Setting(kSidebarBottomBarShowsDownloads),
           preferences->Setting(kSidebarBottomBarShowsFeedback)},
          [preferences](const FooterButtons& shown) {
            preferences->SetSetting(kSidebarBottomBarShowsProfile,
                                    shown.profile);
            preferences->SetSetting(kSidebarBottomBarShowsDownloads,
                                    shown.downloads);
            preferences->SetSetting(kSidebarBottomBarShowsFeedback,
                                    shown.feedback);
          });
      // "Agent access request"'s Allow: Developer mode, then the switch,
      // through the settings' own paths, so an open settings window shows
      // both at once (Mac openAccessGates,
      // AgentCDPListener.swift:928-940).
      Account* account = account_.get();
      shell_->agent_access()->SetTurnOn([account] {
        if (!account->DeveloperMode()) {
          account->SetDeveloperMode(true);
        }
        account->SetAgentAccess(true);
      });
      if (onboarding_) {
        onboarding_->SetActions(account_.get());
        // The onboarding's usage events, to the uploader
        // made below, looked up at each event.
        onboarding_->SetOobeSink([this](
                                     const OobeAnalyticsSession::Event& event) {
          if (telemetry_) {
            telemetry_->Capture("oobe", event.name, OobeEventProperties(event));
          }
        });
        // A close of the window while a quit is under way is the quit's.
        onboarding_->SetQuitUnderWay(
            [this] { return shell_ && shell_->quitting(); });
      }
      if (settings_) {
        settings_->SetActions(account_.get());
        // Read once, here: the skill installer's home and the
        // package's skill directory beside the executable.
        settings_->SetSkillLocations(HomeDirectory(std::getenv("HOME")),
                                     BundledSkillDirectory());
      }
      account_->SettingsChanged();
      if (auth_) {
        auth_->SetOnChanged([this] {
          const bool signed_in_before = SyncAccountSignedIn();
          const std::shared_ptr<SyncInputs> inputs_before = sync_inputs_;
          if (account_) {
            account_->OnAuthChanged();
          }
          TellSyncOfSignIn(signed_in_before, inputs_before);
        });
        auth_->Restore();
      }
      account_->access.Resolve();
      std::fprintf(stderr, "[PhiClient] access: %s\n",
                   account_->access.access() == Access::kSignedIn ? "signed in"
                   : account_->access.access() == Access::kGuest
                       ? "guest"
                       : "login required");
      // The analytics, once the access state is
      // resolved (it may clear the guest choice) and before the session is
      // validated. Mac sets up PostHog at launch and captures Application
      // Opened right after (AppController.swift:316-372); here only with a
      // configuration file. Over the sign-in's HTTP
      // client, as the feedback upload.
      HttpClient* telemetry_http = telemetry_http_
                                       ? telemetry_http_
                                       : (wiring_ ? wiring_->http() : nullptr);
      // Every pass runs from a task posted through the shell; without one
      // the first wake would never run (and none would follow).
      if (shell_ && telemetry_http) {
        telemetry_ports_ = std::make_unique<TelemetryProcessPorts>(
            [this](int delay_ms, std::function<void()> task) {
              if (shell_) {
                shell_->PostClosure(delay_ms, std::move(task));
              }
            });
        telemetry_ = std::make_unique<Telemetry>(
            *telemetry_ports_, *telemetry_http, *account_->preferences);
        Account* account = account_.get();
        telemetry_->Start(
            telemetry_config_path_,
            user_data_dir_ + "/Phi/" + kTelemetrySpoolName,
            TelemetrySenderProperties(),
            [account] { return account->TelemetryConsent(nullptr); },
            kSupportsAuthentication);
        // Before the launch events (Mac AppController.swift:368-374, the
        // anonymous launch; the account set at launch, Account.swift:
        // 151-178).
        account->ApplyTelemetryIdentity(account->access.access(),
                                        /*at_launch=*/true);
        // Installed / Updated, Opened and the settings snapshot (Mac
        // AppController.swift:371-374).
        CaptureLaunchEvents(
            *telemetry_, *account_->preferences,
            {.is_guest = account_->access.access() == Access::kGuest,
             .default_browser = default_browser_
                                    ? default_browser_->state()
                                    : DefaultBrowserState::kUnknown,
             .now_ms = WallClockMs()});
      }
      if (auth_) {
        auth_->Validate();
      }
    } else {
      OpenDataAccount(std::string());
    }
  }
}

void ClientDelegate::WriteTelemetrySpoolAtExit() {
  if (!telemetry_) {
    return;
  }
  // An onboarding under way ends as app_terminated (Mac
  // AppController.swift:402), recorded without a posted task: the shell
  // host may be gone at exit. Then the spool is written with it.
  if (onboarding_) {
    Telemetry* telemetry = telemetry_.get();
    onboarding_->SetOobeSink([telemetry](
                                 const OobeAnalyticsSession::Event& event) {
      telemetry->CaptureAtExit("oobe", event.name, OobeEventProperties(event));
    });
    onboarding_->RecordAppTermination();
  }
  telemetry_->WriteSpoolAtExit();
}

void ClientDelegate::SetTabBackend(FrameworkTabBackend* backend) {
  tab_backend_ = backend;
  if (backend && framework_) {
    backend->SetFramework(framework_);
  }
}

void ClientDelegate::RefreshProfiles(const char* loaded, const char* created) {
  if (FrameworkPort* port = this->port()) {
    const std::string json = port->ListProfilesJson();
    profiles_.Update(json.c_str());
  }
  // The store follows the list before the shell and the settings window
  // hear of it, so that a Space created into a new profile right after
  // (the New Space form, an agent's creation) finds it there (the data
  // core's FollowNativeProfiles). Mac sets no
  // order here: its client keeps no profile rows in a data core yet.
  if (space_source_) {
    space_source_->FollowNativeProfiles();
  }
  if (loaded) {
    profiles_.MarkLoaded(loaded);
  }
  if (shell_) {
    shell_->SetProfiles(profiles_.profiles());
  }
  if (settings_) {
    if (created) {
      settings_->ProfileCreated(created);
    } else {
      settings_->Refresh();
    }
  }
}

void ClientDelegate::RequestProfile(const std::string& name,
                                    phi_framework::ShellId for_shell) {
  FrameworkPort* port = this->port();
  if (agent_create_done_ && !page_create_waiting_) {
    // An agent's creation is in flight: the user's waits for it,
    // rather than being dropped as a second request of the page is.
    page_create_waiting_ = PageCreate{name, for_shell};
    return;
  }
  if (!port || create_pending_) {
    return;
  }
  // The page checked the name against the list it had; the list may have
  // changed under an open dialog (Mac refreshes first, :219-228).
  const std::string json = port->ListProfilesJson();
  profiles_.Update(json.c_str());
  if (profiles_.CheckName(name) != ProfileList::NameCheck::kOk) {
    return;
  }
  create_pending_ = true;  // Before the call: the answer may come inside it.
  create_for_ = for_shell;
  port->CreateProfile(ProfileList::TrimName(name));
}

void ClientDelegate::RenameProfileRequest(const std::string& profile_id,
                                          const std::string& name) {
  FrameworkPort* port = this->port();
  if (!port) {
    return;
  }
  profiles_.Update(port->ListProfilesJson().c_str());
  const ProfileInfo* profile = profiles_.Find(profile_id);
  if (!profile) {
    // Gone since the page last heard: nothing to call, the user is told.
    if (settings_) {
      settings_->RenameFailed();
    }
    return;
  }
  // The page keeps the field open on these; a request that still arrives
  // is dropped.
  if (profiles_.CheckName(name, profile_id) != ProfileList::NameCheck::kOk) {
    return;
  }
  const std::string trimmed = ProfileList::TrimName(name);
  if (trimmed == profile->name) {
    return;
  }
  port->RenameProfile(profile_id, trimmed);
  profiles_.Update(port->ListProfilesJson().c_str());
  const ProfileInfo* after = profiles_.Find(profile_id);
  const bool took = after && after->name == trimmed;
  if (!took && settings_) {
    settings_->RenameFailed();
    return;
  }
  RefreshProfiles();
}

namespace {

// True for the code of a key that types a character: space, digits, letters,
// the number pad, punctuation.
bool TypesCharacter(int32_t vk) {
  return vk == 0x20 || (vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') ||
         (vk >= 0x60 && vk <= 0x6F) || (vk >= 0xBA && vk <= 0xC0) ||
         (vk >= 0xDB && vk <= 0xDF) || vk == 0xE2;
}

// What the page's recorder may send (Mac Shortcuts.swift:378-413), checked
// again so that no fault of the page writes a key that breaks typing.
bool IsRecordable(phi_framework::PhiShellChord key) {
  constexpr int32_t kEscape = 0x1B;
  const int32_t vk = key.vk;
  if (vk < 1 || vk > 254 || (vk >= 0x10 && vk <= 0x12) ||
      (vk >= 0x5B && vk <= 0x5D) || (vk >= 0xA0 && vk <= 0xA5)) {
    return false;  // No key, or a modifier's own.
  }
  if (vk == kEscape && !(key.modifiers & phi_framework::kShellKeyCtrl)) {
    return false;
  }
  if (key.modifiers == 0) {
    return vk >= 0x70 && vk <= 0x83;  // F1 to F20.
  }
  return key.modifiers != phi_framework::kShellKeyShift || !TypesCharacter(vk);
}

}  // namespace

void ClientDelegate::SetShortcutRequest(int id,
                                        std::optional<ShortcutOverride> state) {
  if (!shell_) {
    return;
  }
  const bool custom = state && state->kind == ShortcutOverride::Kind::kCustom;
  if (!HasShortcutRow(shell_->ShortcutGroupsForSettings(), id) ||
      (custom && !IsRecordable(state->key))) {
    std::fprintf(stderr,
                 "[PhiClient] a shortcut change of command %d was refused\n",
                 id);
    return;
  }
  if (custom) {
    const std::optional<phi_framework::PhiShellChord> default_key =
        shell_->shortcut_table().DefaultKeyOf(id);
    if (default_key && default_key->vk == state->key.vk &&
        default_key->modifiers == state->key.modifiers) {
      state.reset();
    }
  }
  if (!store_open_ ||
      !custom_shortcuts_.Set(CustomShortcutsPath(user_data_dir_, data_account_),
                             id, state)) {
    if (settings_) {
      settings_->ShortcutSaveFailed();
    }
    return;
  }
  shell_->SetShortcutOverrides(custom_shortcuts_.overrides());
}

std::vector<ProfileEntry> ClientDelegate::ProfileEntries() const {
  return profiles_.Entries(shell_ ? shell_->spaces()
                                  : std::vector<SpaceInfo>());
}

void ClientDelegate::ReportDeletionFailure(SettingsView::DeleteFailure why,
                                           phi_framework::ShellId for_shell) {
  if (for_shell != 0) {
    if (shell_) {
      shell_->ProfileDeletionFailed(for_shell, why);
    }
  } else if (settings_) {
    settings_->DeleteFailed(why);
  }
}

bool ClientDelegate::DeleteNativeProfile(const std::string& profile_id,
                                         phi_framework::ShellId for_shell) {
  FrameworkPort* port = this->port();
  port->DeleteProfile(profile_id);
  // The framework drops a profile it scheduled for deletion from its list at
  // once (phi_profile_manager.cc ListProfiles skips one marked for deletion;
  // seen in the real binary), so the list read now
  // says whether it took.
  profiles_.Update(port->ListProfilesJson().c_str());
  if (profiles_.Find(profile_id)) {
    // Still listed: the framework did not take it (Mac :122-132).
    ReportDeletionFailure(SettingsView::DeleteFailure::kUnknown, for_shell);
    return false;
  }
  // It took: what the profile left in the store goes (Mac
  // ProfileManager.swift:383-388, :427-439). No Space uses it (checked
  // before), so no Phi window shows those records. A store that is not open
  // is skipped; a failure is only logged and the deletion stays a success
  // (Mac :436-438).
  PinStore* pins = space_source_ ? space_source_->Pins() : nullptr;
  if (pins && pins->Usable() && !pins->ForgetProfile(profile_id)) {
    std::fprintf(stderr,
                 "[PhiClient] the deleted profile's rows were not removed "
                 "from the store\n");
  }
  return true;
}

void ClientDelegate::DeleteProfileRequest(const std::string& profile_id,
                                          phi_framework::ShellId for_shell) {
  FrameworkPort* port = this->port();
  // Default is never deleted, whatever the page sends (Mac
  // SyncedDeletionConfirmation.swift:79; the shells live in it).
  if (!port || profile_id == kDefaultProfileId) {
    return;
  }
  profiles_.Update(port->ListProfilesJson().c_str());
  if (!profiles_.Find(profile_id)) {
    // Gone already: nothing to ask, the page gets the list as it is.
    RefreshProfiles();
    return;
  }
  // Checked again now: a Space may have been bound to it while the
  // confirmation was up (Mac :110-121). The framework would close that
  // Space's Browsers and delete. Without the Space list
  // nothing can be counted: refused.
  if (!shell_) {
    ReportDeletionFailure(SettingsView::DeleteFailure::kUnknown, for_shell);
    return;
  }
  for (const ProfileEntry& entry : ProfileEntries()) {
    if (entry.id == profile_id && entry.space_count > 0) {
      ReportDeletionFailure(SettingsView::DeleteFailure::kInUse, for_shell);
      return;
    }
  }
  // A store that keeps profile rows deletes the native profile and its
  // rows itself (the data core: DeleteLocalProfile and its delete_profile
  // effect, native first and the rows after, as Mac :393, :435-445).
  // kNotHandled: today's path below.
  switch (space_source_ ? space_source_->DeleteProfile(profile_id)
                        : ProfileDeletion::kNotHandled) {
    case ProfileDeletion::kInUse:
      ReportDeletionFailure(SettingsView::DeleteFailure::kInUse, for_shell);
      return;
    case ProfileDeletion::kFailed:
      ReportDeletionFailure(SettingsView::DeleteFailure::kUnknown, for_shell);
      return;
    case ProfileDeletion::kDeleted:
      break;
    case ProfileDeletion::kNotHandled:
      if (!DeleteNativeProfile(profile_id, for_shell)) {
        return;
      }
      break;
  }
  // Its archive rows too (Mac ProfileManager.swift:398-408, a failure only
  // logged): the setting must not come back for a new profile of that id.
  if (archive_ && archive_->is_open() && !archive_->RemoveProfile(profile_id)) {
    std::fprintf(stderr,
                 "[PhiClient] the deleted profile's archive rows were not "
                 "removed\n");
  }
  if (auto_archive_) {
    auto_archive_->OnPreferenceChanged();
  }
  RefreshProfiles();
}

const ProfileList& ClientDelegate::AgentProfileList() {
  if (FrameworkPort* port = this->port()) {
    profiles_.Update(port->ListProfilesJson().c_str());
  }
  return profiles_;
}

void ClientDelegate::CreateAgentProfile(const std::string& name, Created done) {
  agent_creates_.push_back({name, std::move(done), nullptr});
  StartAgentCreate();
}

void ClientDelegate::StartAgentCreate() {
  while (!create_pending_ && !agent_creates_.empty()) {
    AgentCreate next = std::move(agent_creates_.front());
    agent_creates_.pop_front();
    FrameworkPort* port = this->port();
    // Checked again now (Mac ProfileManager.swift:255-263): another
    // creation may have taken the name while this one waited.
    if (!port || (next.still_current && !next.still_current()) ||
        AgentProfileList().CheckName(next.name) !=
            ProfileList::NameCheck::kOk) {
      next.done(std::string());
      continue;
    }
    create_pending_ = true;  // Before the call: the answer may come inside it.
    create_for_ = 0;
    agent_create_done_ = std::move(next.done);
    port->CreateProfile(next.name);
  }
}

bool ClientDelegate::RenameAgentProfile(const std::string& profile_id,
                                        const std::string& name) {
  FrameworkPort* port = this->port();
  if (!port) {
    return false;
  }
  const ProfileInfo* profile = AgentProfileList().Find(profile_id);
  if (!profile) {
    return false;
  }
  if (profile->name == name) {
    return true;  // Mac renames to the same name and answers ok.
  }
  // As the page's rename (RenameProfileRequest): the list read after the
  // call says whether the name took; the page is not told of a failure, it
  // was not the user's.
  port->RenameProfile(profile_id, name);
  const ProfileInfo* after = AgentProfileList().Find(profile_id);
  if (!after || after->name != name) {
    return false;
  }
  RefreshProfiles();
  return true;
}

void ClientDelegate::OnProfileCreated(const char* profile_id) {
  if (agent_create_done_) {
    // An agent's creation: the lists go out first, then the agent is
    // answered, the profile in the list (Mac ProfileManager.swift:283-287).
    // Nothing is selected: the user did not ask.
    Created done = std::move(agent_create_done_);
    agent_create_done_ = nullptr;
    create_pending_ = false;
    create_for_ = 0;
    RefreshProfiles();
    done(profile_id ? profile_id : "");
    if (page_create_waiting_) {
      const PageCreate waiting = std::move(*page_create_waiting_);
      page_create_waiting_.reset();
      RequestProfile(waiting.name, waiting.for_shell);
    }
    StartAgentCreate();
    return;
  }
  // An empty id: the creation failed; the list is read all the same, and
  // nothing is selected (Mac ProfilesSettingsView.swift:303, `if let newId`).
  // A profile nobody here asked for is listed but not selected.
  const bool asked = create_pending_;
  const phi_framework::ShellId form = create_for_;
  create_pending_ = false;
  create_for_ = 0;
  const bool made = asked && profile_id && *profile_id;
  if (form != 0) {
    // The New Space form asked (Mac CreateSpacePanel.swift:421-423): the
    // list goes out first, then that form takes the new profile.
    RefreshProfiles();
    if (made && shell_) {
      shell_->ProfileCreatedFor(form, profile_id);
    }
    StartAgentCreate();  // An agent's creation may be waiting.
    return;
  }
  RefreshProfiles(nullptr, made ? profile_id : nullptr);
  StartAgentCreate();
}

void ClientDelegate::PushRestoreLastSession(const char* profile_id) {
  FrameworkPort* port = this->port();
  if (!port || !account_) {
    return;
  }
  const bool restore = account_->preferences->Setting(kRestoreLastSession);
  if (profile_id) {
    port->SetRestoreOnStartup(profile_id, restore);
    return;
  }
  for (const ProfileInfo& profile : profiles_.profiles()) {
    if (profile.loaded) {
      port->SetRestoreOnStartup(profile.id, restore);
    }
  }
}

void ClientDelegate::OnProfileLoaded(const char* profile_id) {
  RefreshProfiles(profile_id);
  // A profile loading later gets the stored value, whatever loaded it.
  if (profile_id) {
    PushRestoreLastSession(profile_id);
  }
  if (shell_) {
    shell_->OnProfileLoaded();
  }
}

void ClientDelegate::OnColdStartRestorePlan(phi_framework::ColdStartPlan* plan,
                                            bool* armed) {
  if (!shell_ || !plan || !armed) {
    return;  // Unfiltered: the safe default (phi_framework_api.h).
  }
  if (const std::optional<std::vector<int64_t>> eager =
          shell_->ColdStartPlan()) {
    for (const int64_t id : *eager) {
      plan->AddEagerWindow(static_cast<int32_t>(id));
    }
    *armed = true;
  }
}

void ClientDelegate::OnColdStartParkedWindows(
    const char* parked_json,
    const char* /*reporting_profile*/) {
  // The whole registry each time (session_restore.cc): the profile that
  // reported does not matter.
  if (shell_) {
    shell_->OnColdStartParkedWindows(parked_json);
  }
}

void ClientDelegate::OnColdStartReplayedWindows(const char* reporting_profile,
                                                const int32_t* window_ids,
                                                int count) {
  // The ids are valid for the call only (phi_framework_api.h).
  if (!shell_ || !reporting_profile || count < 0 ||
      (count > 0 && !window_ids)) {
    return;
  }
  // The ABI hands a pointer and a count; a span over them, not indexing.
  const std::span<const int32_t> ids(window_ids, static_cast<size_t>(count));
  const std::vector<int64_t> replayed(ids.begin(), ids.end());
  shell_->OnColdStartReplayedWindows(reporting_profile, replayed);
}

void ClientDelegate::OnWindowCloseSetSettled(const char* close_id) {
  // Valid for the call only; nothing is created or closed in it
  // (phi_framework_api.h OnWindowCloseSetSettled).
  if (shell_ && close_id) {
    shell_->OnWindowCloseSetSettled(close_id);
  }
}

void ClientDelegate::OnGhostWindowRebuildFailed(
    const char* profile_basename,
    int32_t window_id,
    phi_framework::GhostRebuildFailure reason) {
  // From a posted task; the basename is valid for the call only
  // (phi_framework_api.h OnGhostWindowRebuildFailed).
  if (shell_) {
    shell_->OnGhostWindowRebuildFailed(profile_basename ? profile_basename : "",
                                       window_id, reason);
  }
}

void ClientDelegate::OnBrowserWindowCreated(
    const phi_framework::WindowCreation& creation) {
  browsers_.insert(creation.window.value);
  if (shell_ && creation.kind == phi_framework::WindowKind::kReaderPanel) {
    // The Reader View page's panel: its origin is the
    // opener (shared ABI WindowCreation).
    shell_->OnReaderPanelCreated(creation.window.value,
                                 creation.opener_window.value,
                                 creation.opener_tab.value);
    return;
  }
  if (shell_ && creation.kind == phi_framework::WindowKind::kPeek) {
    // A Peek Browser: a card over its opener tab, or,
    // while the switch is off, a tab (one the framework made before it was
    // told).
    shell_->OnPeekCreated(creation.window.value, creation.opener_window.value,
                          creation.opener_tab.value, creation.incognito);
    return;
  }
  if (shell_) {
    shell_->OnBrowserWindowCreated(creation.window.value, creation.kind,
                                   creation.request_token.value,
                                   creation.profile_id, creation.incognito);
  }
}

void ClientDelegate::OnHostedWindowShow(int64_t window_id,
                                        bool activate,
                                        bool* handled) {
  if (shell_) {
    shell_->OnHostedWindowShow(window_id, activate, handled);
  }
}

void ClientDelegate::OnHostedWindowFullscreen(int64_t window_id,
                                              bool fullscreen,
                                              int x,
                                              int y,
                                              int width,
                                              int height,
                                              bool* handled) {
  if (shell_) {
    shell_->OnHostedWindowFullscreen(window_id, fullscreen, handled);
  }
}

void ClientDelegate::GetAutoPictureInPicturePreferences(bool* enabled,
                                                        bool* park_at_edge) {
  // Asked on the UI thread; the preferences are held in memory. Before they
  // are loaded the framework's defaults stay.
  *park_at_edge = false;
  if (account_) {
    *enabled = AutoPictureInPictureOn(*account_->preferences);
  }
}

void ClientDelegate::OnBrowserWindowClosing(int64_t window_id) {
  browsers_.erase(window_id);
  if (auto_archive_) {
    auto_archive_->OnWindowClosed(window_id);
  }
  if (auto_archiver_) {
    auto_archiver_->OnWindowClosed(window_id);
  }
  if (drives_) {
    drives_->OnWindowClosed(window_id);
  }
  if (shell_) {
    shell_->OnBrowserWindowClosing(window_id);
  }
}

void ClientDelegate::OnPlaceholderModeChanged(int64_t window_id, bool entered) {
  if (shell_) {
    shell_->OnPlaceholderModeChanged(window_id, entered);
  }
}

void ClientDelegate::OnWindowChanged(
    const phi_framework::WindowSnapshotView& snapshot,
    phi_framework::WindowChangeReason reason) {
  if (drives_) {
    std::vector<int32_t> tabs;
    for (size_t i = 0; i < snapshot.tab_count; ++i) {
      tabs.push_back(snapshot.tabs[i].id.value);
    }
    drives_->OnWindowTabs(snapshot.window.value, tabs);
  }
  if (shell_) {
    shell_->OnWindowChanged(snapshot, reason);
  }
  // After the shell has taken the change in (Mac notes the use when
  // focusingTab changes, BrowserState.swift:317-330).
  if (auto_archive_) {
    auto_archive_->OnActiveTab(snapshot.window.value, ActiveTabOf(snapshot));
  }
  // A unit in flight whose tabs left the Browser is finalized.
  if (auto_archiver_) {
    auto_archiver_->OnWindowChanged(snapshot.window.value);
  }
}

void ClientDelegate::OnTabLoadProgress(int64_t window_id,
                                       int64_t tab_id,
                                       double progress) {
  if (shell_) {
    shell_->OnTabLoadProgress(window_id, tab_id, progress);
  }
}

void ClientDelegate::OnUserOpenedLinkTab(int64_t window_id,
                                         int64_t tab_id,
                                         int64_t opener_tab_id,
                                         const char* opener_search_terms) {
  if (shell_) {
    shell_->OnUserOpenedLinkTab(window_id, static_cast<int32_t>(tab_id),
                                static_cast<int32_t>(opener_tab_id),
                                opener_search_terms ? opener_search_terms : "");
  }
}

void ClientDelegate::OnOmniboxResults(int64_t window_id, const char* json) {
  if (shell_) {
    shell_->OnOmniboxResults(window_id, json);
  }
}

void ClientDelegate::OnExtensionsChanged(int64_t window_id) {
  if (shell_) {
    shell_->OnExtensionsChanged(window_id);
  }
}

void ClientDelegate::OnExtensionMessage(const char* request_id,
                                        const char* sender_id,
                                        const char* type,
                                        const char* payload_json) {
  if (reader_) {
    reader_->OnMessage(request_id, sender_id, type, payload_json);
  }
}

void ClientDelegate::OnOpenReaderView(int64_t window_id, int64_t tab_id) {
  if (shell_) {
    shell_->OpenReaderViewFromPage(window_id, tab_id);
  }
}

void ClientDelegate::OnOpenLinkAsSplitFromSurface(int64_t surface_window_id,
                                                  int64_t surface_tab_id,
                                                  const char* url) {
  // `url` lives only for this call: copied here.
  if (shell_ && url) {
    shell_->OpenLinkAsSplitFromSurface(surface_window_id, surface_tab_id,
                                       std::string(url));
  }
}

void ClientDelegate::OnTabDistillable(int64_t window_id,
                                      int tab_id,
                                      bool distillable) {
  if (shell_) {
    shell_->OnTabDistillable(window_id, tab_id, distillable);
  }
}

void ClientDelegate::OnHistoryReply(int64_t request_id,
                                    int status,
                                    const char* payload) {
  if (shell_) {
    shell_->OnHistoryReply(request_id, status, payload);
  }
}

void ClientDelegate::OnHistoryChanged(const char* profile_id, int change) {
  if (shell_) {
    shell_->OnHistoryChanged(profile_id, change);
  }
}

void ClientDelegate::OnContentBlockingReply(int64_t request_id,
                                            bool success,
                                            const char* payload) {
  if (shell_) {
    shell_->OnContentBlockingReply(request_id, success, payload);
  }
}

void ClientDelegate::OnContentBlockingChanged(const char* profile_id) {
  if (shell_) {
    shell_->OnContentBlockingChanged(profile_id);
  }
}

ContentBlockingBackend* ClientDelegate::content_blocking_backend() {
  return content_blocking_backend_override_ ? content_blocking_backend_override_
                                            : content_blocking_link_.get();
}

HistoryBackend* ClientDelegate::history_backend() {
  return history_backend_override_ ? history_backend_override_
                                   : history_link_.get();
}

void ClientDelegate::OnReaderArticleExtracted(int request_id,
                                              const char* json) {
  if (shell_) {
    shell_->agent_tasks()->OnReaderArticleExtracted(request_id,
                                                    json ? json : "");
  }
}

void ClientDelegate::OnAgentDroveUserSpaceTab(int64_t tab_id,
                                              int64_t window_id,
                                              int64_t session_id) {
  if (drives_) {
    drives_->OnDrove(tab_id, window_id, session_id);
  }
}

void ClientDelegate::OnAgentObservedUserSpaceTab(int64_t tab_id,
                                                 int64_t window_id,
                                                 int64_t session_id) {
  if (drives_) {
    drives_->OnObserved(tab_id, window_id, session_id);
  }
}

void ClientDelegate::OnAgentStoppedUserSpaceTab(int64_t tab_id,
                                                int64_t session_id) {
  if (drives_) {
    drives_->OnStopped(tab_id, session_id);
  }
}

void ClientDelegate::OnShowFeedbackRequested() {
  if (shell_) {
    shell_->ShowFeedbackForm();
  }
}

void ClientDelegate::OnFeedbackSystemLogs(int request_id, const char* text) {
  if (shell_) {
    shell_->OnFeedbackSystemLogs(request_id, text ? text : "");
  }
}

void ClientDelegate::OnAskSpaceForURL(const char* url,
                                      const char* default_space_id,
                                      int64_t source_window_id,
                                      bool source_is_new_tab) {
  if (shell_ && url && default_space_id) {
    shell_->AskSpaceForUrl(url, default_space_id, source_window_id,
                           source_is_new_tab);
  }
}

void ClientDelegate::OnRouteURLToSpace(const char* space_id,
                                       const char* url,
                                       int64_t source_window_id) {
  if (shell_ && space_id && url) {
    shell_->RouteUrlToSpace(space_id, url, source_window_id);
  }
}

void ClientDelegate::OnOpenLinkInSpace(int64_t source_window_id,
                                       const char* space_id,
                                       const char* url) {
  // Mac openLink(inSpace:) takes the "ask" path with no new tab behind it
  // (PhiChromiumCoordinator.swift:2306-2318), as a silent rule's hit does.
  // The callback comes from inside the menu command: the controller works
  // from a task.
  if (shell_ && space_id && url) {
    shell_->RouteUrlToSpace(space_id, url, source_window_id);
  }
}

void ClientDelegate::OnRefreshNewTab(int64_t window_id) {
  if (shell_) {
    shell_->RefreshNewTab(window_id);
  }
}

void ClientDelegate::OnAuthCallbackUrl(const char* url, bool* taken) {
  if (!auth_ || !url || !taken) {
    return;
  }
  // The exchange runs through the HttpClient, which never blocks here (the
  // header says to return fast).
  const AuthSession::CallbackResult result = auth_->HandleCallbackUrl(url);
  *taken = result != AuthSession::CallbackResult::kNotOurs;
  // A taken callback's tab gets a new tab page from the framework
  // (phi_auth_callback_navigation_throttle.cc:44-69, :114-122): a sign-in
  // Browser is hidden first, so that page never shows there.
  if (*taken && shell_) {
    shell_->HideLoginBrowser();
    // The waiting state shows again (a fresh 90 s), unless the
    // sign-in ended above.
    if (account_) {
      account_->UpdateSignInWait();
    }
  }
  // A fresh sign-in's window closed above (HideLoginBrowser): the opener
  // waits for the exchange, or ends one that cannot go on.
  if (*taken && fresh_sign_in_) {
    fresh_sign_in_->OnCallback(result);
  }
}

void ClientDelegate::OnUnhandledPageKey(int64_t window_id,
                                        int vk,
                                        bool ctrl,
                                        bool shift,
                                        bool alt,
                                        bool* handled) {
  if (shell_) {
    shell_->OnPageKey(window_id, vk, ctrl, shift, alt, handled);
  }
}

}  // namespace phi_client
