// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ACCESS_CONTROLLER_H_
#define CLIENT_ACCESS_CONTROLLER_H_

#include <string>
#include <vector>

#include "client/access_state.h"

namespace phi_client {

// An application setting: Mac's UserDefaults.standard key and its default.
// The names are the sync keys too (SyncableSettings.swift:115-160), so they
// are Mac's spelling; Windows uses the same in the same file
// (phi_app_model.h:189-347).
struct BoolSettingKey {
  const char* name;
  bool fallback;
};
// An application setting that is a list of strings: Mac's UserDefaults name
// (Mac PhiPreferences.swift:549; Windows phi_app_model.h:317).
struct StringListSettingKey {
  const char* name;
};
// An application setting that is text: Mac's UserDefaults name (the Reader
// View style's axes, PhiPreferences.swift:795-799).
struct StringSettingKey {
  const char* name;
};
// An application setting that is an integer of a closed range: Mac's
// UserDefaults name; a missing value, one of another type or one outside
// [min, max] reads as `fallback`.
struct IntSettingKey {
  const char* name;
  int fallback;
  int min;
  int max;
};
// "Color appearance": 0 System, 1 Light, 2 Dark (Mac UserAppearanceChoice,
// ThemeManager.swift:20-35; key PhiPreferences.swift:898; default System,
// ThemeManager.swift:65). The framework's SetAppearance takes the same
// numbers (phi_framework_api.h:1966-1975).
inline constexpr IntSettingKey kUserAppearanceChoice{"PhiUserAppearanceChoice",
                                                     0, 0, 2};
// "New tab behavior": true is New Tab Page, false is Omnibox (Mac
// PhiPreferences GeneralSettings.openNewTabPageOnCmdT, default true).
inline constexpr BoolSettingKey kOpenNewTabPageOnCmdT{"openNewTabPageOnCmdT",
                                                      true};
// "Open new tabs": true is "At the top" (Mac PhiPreferences GeneralSettings.
// newTabsAtTop, PhiPreferences.swift:140, default false :185-186).
inline constexpr BoolSettingKey kNewTabsAtTop{"newTabsAtTop", false};
// "Double-click to close tabs" (Mac PhiPreferences GeneralSettings.
// doubleClickToCloseTabs, PhiPreferences.swift:151, default false :207-208).
inline constexpr BoolSettingKey kDoubleClickToCloseTabs{
    "doubleClickToCloseTabs", false};
// "Group tabs opened from links" (Mac PhiPreferences GeneralSettings.
// groupTabsOpenedFromLinks, PhiPreferences.swift:153, default false
// :211-212).
inline constexpr BoolSettingKey kGroupTabsOpenedFromLinks{
    "groupTabsOpenedFromLinks", false};
// "Restore last session" (Mac SessionRestorePreference.isEnabled, kept in
// Chromium's Local State on Mac; the interface has no read, so the client
// keeps its own copy here under the Windows client's key, phi_app_model.cc:441;
// default on).
inline constexpr BoolSettingKey kRestoreLastSession{"restoreLastSession", true};
// "Show open tab indicators" and "Show unloaded tab indicators" (Mac
// PhiPreferences GeneralSettings.showOpenTabIndicators, default false, and
// showUnloadedTabIndicators, default true: PhiPreferences.swift:229-234).
inline constexpr BoolSettingKey kShowOpenTabIndicators{"showOpenTabIndicators",
                                                       false};
inline constexpr BoolSettingKey kShowUnloadedTabIndicators{
    "showUnloadedTabIndicators", true};
// "Keep pinned tabs loaded" (Mac PhiPreferences GeneralSettings.
// keepPinnedTabsLoaded, PhiPreferences.swift:172, default true :235-236; kept
// on this machine, not synced).
inline constexpr BoolSettingKey kKeepPinnedTabsLoaded{"keepPinnedTabsLoaded",
                                                      true};
// "Enable Peek View" (Mac PhiPreferences GeneralSettings.peekViewEnabled,
// default true, PhiPreferences.swift:176, :243-244).
inline constexpr BoolSettingKey kPeekViewEnabled{"peekViewEnabled", true};
// "Automatically peek from pinned tabs and bookmarks" and "Also peek links to
// the same site" (Mac PhiPreferences GeneralSettings.autoPeekViewEnabled and
// autoPeekSameSiteLinksEnabled, PhiPreferences.swift:177-178, defaults true
// and false :245-248).
inline constexpr BoolSettingKey kAutoPeekViewEnabled{"autoPeekViewEnabled",
                                                     true};
inline constexpr BoolSettingKey kAutoPeekSameSiteLinksEnabled{
    "autoPeekSameSiteLinksEnabled", false};
// "Peek panel size": "large", "medium" or "small", any other value read as
// "large" (Mac loadPeekPanelSize, PhiPreferences.swift:283-288; kept on this
// machine, not synced).
inline constexpr StringSettingKey kPeekPanelSize{"peekPanelSize"};
// "Auto picture-in-picture": Mac's key and raw texts (PhiPreferences.swift:
// 323-341). "off" is off; "normal", which is the default, and any other text
// ("parked" among them: parking is not offered here) is on. The client writes
// "off" or "normal" from the switch. It is a synced setting
// (synced_settings.h): a value from the account's store is written as it is,
// "parked" too.
inline constexpr StringSettingKey kAutoPictureInPictureMode{
    "autoPictureInPictureMode"};
// The Phi window's layout mode: Mac's key, PhiPreferences.swift:
// 381, whose raw values Windows stores under the same key
// (phi_app_model.cc:78, :399). Read and written through client/layout_mode.h.
inline constexpr StringSettingKey kLayoutMode{"layoutMode"};
// "Always Show URL Path": whether the Balanced address bar shows
// the address's path (Mac PhiPreferences GeneralSettings.alwaysShowURLPath,
// PhiPreferences.swift:149, default false :203-204; Windows' key,
// phi_app_model.cc:131). Set from the bar's menu; no row in the settings
// window yet.
inline constexpr BoolSettingKey kAlwaysShowUrlPath{"alwaysShowURLPath", false};
// "Bottom Buttons" of the tab area's menu: whether the sidebar's bottom bar
// draws the profile button and the downloads button (Mac PhiPreferences
// GeneralSettings.sidebarBottomBarShowsProfile and ...Downloads,
// PhiPreferences.swift:160-161, default true :215-230).
inline constexpr BoolSettingKey kSidebarBottomBarShowsProfile{
    "sidebarBottomBarShowsProfile", true};
inline constexpr BoolSettingKey kSidebarBottomBarShowsDownloads{
    "sidebarBottomBarShowsDownloads", true};
// ... and the feedback button (PhiPreferences.swift:
// 163, default true).
inline constexpr BoolSettingKey kSidebarBottomBarShowsFeedback{
    "sidebarBottomBarShowsFeedback", true};
// "Do not ask again" of the close-Incognito-Space confirmation (Mac
// PhiPreferences GeneralSettings.suppressCloseIncognitoSpaceWarning,
// PhiPreferences.swift:175, :241; default false). No setting turns it back.
inline constexpr BoolSettingKey kSuppressCloseIncognitoSpaceWarning{
    "suppressCloseIncognitoSpaceWarning", false};
// The agent notification cards' popup mode, "mute" when true.
// Linux-differs: Mac keeps notificationPopupMode ("popup", the default, or
// "mute") in the account's defaults (AccountUserDefaults.swift:361-386);
// the Linux client has no per-account preferences, so it is this device's.
inline constexpr BoolSettingKey kAgentNotificationPopupMuted{
    "PhiAgentNotificationPopupMuted", false};
// Whether the sidebar of a Balanced Phi window is hidden: Mac's
// one value for every shell window, in the app's defaults, not synced
// (PhiPreferences.swift:368-375, key sidebarCollapsed).
inline constexpr BoolSettingKey kSidebarCollapsed{"sidebarCollapsed", false};

// The device-wide preferences the access state reads and writes: Windows
// PhiPreferences (phi_preferences.h:249-263, "Browser access") over
// PhiPreferences.json. The real implementation is
// client/store/global_preferences_file.h.
class GlobalPreferences {
 public:
  virtual ~GlobalPreferences() = default;
  // The user's persisted "continue as guest" choice (key guestModeEnabled).
  virtual bool GuestModeEnabled() const = 0;
  virtual void SetGuestModeEnabled(bool enabled) = 0;
  // The onboarding phase of the account `sub` (0 = unknown or brand new).
  // Windows keeps it in the account's defaults (loginPhase) and mirrors it
  // into the app-level phiLoginPhase (phi_preferences.cc:806-835).
  virtual int LoginPhase(const std::string& sub) const = 0;
  virtual void SetLoginPhase(const std::string& sub, int phase) = 0;
  // The usage-metrics consent (key analyticsEnabled).
  virtual void SetAnalyticsEnabled(bool enabled) = 0;
  // An application setting; unset or of another type: its default.
  virtual bool Setting(const BoolSettingKey& key) const = 0;
  virtual void SetSetting(const BoolSettingKey& key, bool value) = 0;
  // An integer setting; see IntSettingKey.
  virtual int IntSetting(const IntSettingKey& key) const = 0;
  virtual void SetIntSetting(const IntSettingKey& key, int value) = 0;
  // A list of strings; unset or of another type: empty. Items
  // that are not text are left out.
  virtual std::vector<std::string> StringList(
      const StringListSettingKey& key) const = 0;
  virtual void SetStringList(const StringListSettingKey& key,
                             const std::vector<std::string>& value) = 0;
  // A text setting; unset or of another type: "".
  virtual std::string StringSetting(const StringSettingKey& key) const = 0;
  virtual void SetStringSetting(const StringSettingKey& key,
                                const std::string& value) = 0;
};

// What a signed-in session looks like to the access state. The Auth0 session
// itself is client/auth_session.h.
struct SessionView {
  bool signed_in = false;
  std::string sub;
};

// Everything the access state does to the rest of the client. One method
// per effect, so a transition is a sequence of calls a test can compare.
// All on the UI thread.
class AccessEffects {
 public:
  virtual ~AccessEffects() = default;
  virtual SessionView Session() const = 0;
  // Throws the restored session away (Windows account_.DiscardSession).
  virtual void DiscardSession() = 0;
  // Cancels a sign-in under way, deletes the saved credentials and the
  // cached profile (Mac clearLocalAccountData; Windows PhiAuth::SignOut).
  virtual void ClearCredentials() = 0;
  // Opens the local store of `account_id` and closes the one open.
  virtual void OpenDataAccount(const std::string& account_id) = 0;
  // Shows (or moves to a page of) the onboarding window.
  virtual void ShowOnboarding(OnboardingPage page) = 0;
  // Puts the onboarding window in front, on the page it is on.
  virtual void RaiseOnboarding() = 0;
  // Ends a sign-in under way, if any: the web sign-in is cancelled and the
  // Browser it runs in closes. Saved credentials are not touched.
  virtual void AbandonSignIn() = 0;
  // Starts the onboarding's name field with the signed-in account's name
  // (Mac: its name, else the part of its email before the @).
  virtual void PrefillName() = 0;
  virtual void CloseOnboarding() = 0;
  // Access is granted from the onboarding, as a guest or as an account: its
  // usage session finishes (Mac completeGuestOOBE /
  // completeAuthenticatedOOBE, OnboardingWindowController.swift:233-241).
  virtual void OnboardingCompleted(bool guest) = 0;
  // Opens the default Phi window (after access is granted).
  virtual void OpenPhiWindow() = 0;
  // Closes every Phi window and the Browsers in them, without asking
  // (Mac SpaceSessionControllersManager closeAllWindows).
  virtual void CloseAllPhiWindows() = 0;
  // Calls AccessController::OnPhiWindowsClosed, from a later task, once the
  // Browsers of the Phi windows CloseAllPhiWindows closed are gone.
  virtual void WaitForClosedPhiWindows() = 0;
  // PhiFramework::MarkSignOutSessionDiscard / ConsumeSignOutSessionDiscard
  // (phi_framework_api.h:856-867).
  virtual void MarkSignOutSessionDiscard() = 0;
  virtual void ConsumeSignOutSessionDiscard() = 0;
  // PhiFramework::SetMetricsReportingEnabled.
  virtual void SetMetricsReporting(bool enabled) = 0;
  // The onboarding window was closed with the browser still blocked.
  virtual void QuitApplication() = 0;
  // An application setting changed in the preferences: whoever acts on it
  // reads it again.
  virtual void SettingsChanged() = 0;
  // An analytics event of the account module, without properties.
  virtual void CaptureAccountEvent(const char* event) = 0;
  // The access state became `access`: the analytics identity follows it
  // (Mac Account.swift:104-110, :151-154, :169-178):
  // linked to the account when signed in with the metrics consent, else
  // anonymous.
  virtual void SyncTelemetryIdentity(Access access) = 0;
};

// The browser-access state machine: the state, and
// the sequences that move it. It does no I/O of its own.
class AccessController {
 public:
  // `supports_authentication`: kSupportsAuthentication
  // (client/build_capabilities.h); without it every start is a guest's.
  AccessController(GlobalPreferences* preferences,
                   AccessEffects* effects,
                   bool skip_onboarding_switch,
                   bool supports_authentication);

  Access access() const { return access_; }
  // False behind the gate: no Phi window may open. Windows CanUseBrowser
  // (phi_coordinator.h:301).
  bool CanUseBrowser() const { return access_ != Access::kLoginRequired; }

  // Start: resolves the state from the saved session, the guest choice and
  // the switches, opens the matching data account before any window, and
  // shows onboarding when login is required.
  void Resolve();

  // The user chose "continue as guest" (privacy page confirmed).
  // `share_metrics` is the page's usage-metrics tick. Ignored unless login
  // is required.
  void ContinueAsGuest(bool share_metrics);

  // A sign-in just completed while login is required: onboarding goes on
  // at the page the account's phase names. A guest who signed in
  // (ShowSignIn) stays a guest on those pages; the guest's windows close
  // under the session discard mark when the account takes over, at once for
  // a finished account, at the last page for a new one; the
  // guest's data stays.
  void OnSignedIn();

  // "Sign in" of the avatar button's menu: a guest
  // asks for the login page, or for the account's page when an earlier
  // sign-in of this run was closed after the web sign-in. Ignored
  // unless the user is a guest.
  void ShowSignIn();

  // Whether a sign-in may start or finish now: the first login behind the
  // gate, or a guest who asked for it (ShowSignIn) and has not closed the
  // window since.
  bool SignInAllowed() const;

  // The onboarding page reached `phase` (only a signed-in user's phase is
  // saved; a guest's is not).
  void SetOnboardingPhase(int phase);

  // The last onboarding page was confirmed: the account's phase becomes done
  // and access is granted (for a guest who signed in, after the guest's
  // windows closed).
  void FinishOnboarding(bool share_metrics);

  // Sign out: credentials gone, the next account must not inherit the
  // windows, every Phi window and Browser closes, back to onboarding.
  // Ignored unless signed in.
  void SignOut();

  // The Browsers of the guest's closed windows are gone: the account
  // that was waiting for it takes over. Ignored when nothing waits.
  void OnPhiWindowsClosed();

  // The user closed the onboarding window: behind the gate the program
  // quits; a guest's sign-in is given up and the window closes, a
  // session it produced kept for this run, uncommitted.
  void OnOnboardingClosedByUser();

 private:
  // Windows GrantAccess (phi_coordinator.cc:5232-5250).
  void Grant(Access access);
  // The signed-in account takes over: a guest's windows close first,
  // then access is granted.
  void EnterAccount();
  std::string CurrentDataAccount() const;

  GlobalPreferences* preferences_;
  AccessEffects* effects_;
  bool skip_onboarding_switch_;
  bool supports_authentication_;
  Access access_ = Access::kLoginRequired;
  // A guest asked to sign in and the onboarding window is up for it, until
  // the account takes over or the window is closed.
  bool guest_sign_in_ = false;
  // A guest's windows were closed for the account, whose access waits for
  // their Browsers to be gone (OnPhiWindowsClosed).
  bool entering_account_ = false;
};

}  // namespace phi_client

#endif  // CLIENT_ACCESS_CONTROLLER_H_
