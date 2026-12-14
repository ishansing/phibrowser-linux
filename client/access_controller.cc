// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/access_controller.h"
#include <string>
#include "client/access_state.h"

namespace phi_client {

AccessController::AccessController(GlobalPreferences* preferences,
                                   AccessEffects* effects,
                                   bool skip_onboarding_switch,
                                   bool supports_authentication)
    : preferences_(preferences),
      effects_(effects),
      skip_onboarding_switch_(skip_onboarding_switch),
      supports_authentication_(supports_authentication) {}

std::string AccessController::CurrentDataAccount() const {
  if (!supports_authentication_) {
    return kGuestDataAccountId;
  }
  const SessionView session = effects_->Session();
  return DataAccountFor(
      session.signed_in, session.sub,
      session.signed_in ? preferences_->LoginPhase(session.sub) : 0,
      preferences_->GuestModeEnabled());
}

void AccessController::Resolve() {
  SessionView session = effects_->Session();
  AccessInputs in;
  in.skip_onboarding = skip_onboarding_switch_;
  in.has_session = session.signed_in && !session.sub.empty();
  in.phase = in.has_session ? preferences_->LoginPhase(session.sub) : 0;
  in.guest_mode_enabled = preferences_->GuestModeEnabled();
  in.supports_authentication = supports_authentication_;
  const AccessResolution resolution = ResolveInitialAccess(in);
  if (resolution.clear_guest_flag) {
    preferences_->SetGuestModeEnabled(false);
  }
  if (resolution.discard_session) {
    effects_->DiscardSession();
  }
  if (resolution.start_phase_one) {
    preferences_->SetLoginPhase(session.sub, 1);
  }
  access_ = resolution.access;
  if (!supports_authentication_) {
    // Mac AppController.swift:156-162: Chromium's metrics reporting is
    // turned off once at launch.
    effects_->SetMetricsReporting(false);
  }
  // The data account is open before any window (Mac SpaceManager.bind;
  // Windows OnFrameworkReady -> OpenDataAccount).
  effects_->OpenDataAccount(CurrentDataAccount());
  if (access_ == Access::kLoginRequired) {
    effects_->ShowOnboarding(resolution.page);
  }
}

void AccessController::Grant(Access access) {
  // Every grant comes from the onboarding: its usage session finishes before
  // the window closes (Mac LoginController.swift:389-390,
  // :986-987). A guest's finish only after the guest's own choice, which
  // ContinueAsGuest has just saved; every other grant cleared it.
  effects_->OnboardingCompleted(preferences_->GuestModeEnabled());
  // Before anything of the windows shows again (Windows GrantAccess).
  effects_->ConsumeSignOutSessionDiscard();
  access_ = access;
  // Mac Account.swift:104-110: the analytics identity follows every change
  // of the browser access.
  effects_->SyncTelemetryIdentity(access_);
  effects_->OpenDataAccount(CurrentDataAccount());
  // The new Phi window first, then the onboarding window: closing the last
  // Browser first would make the framework start to shut down (Windows
  // phi_coordinator.cc:5322-5328).
  effects_->OpenPhiWindow();
  effects_->CloseOnboarding();
}

void AccessController::ContinueAsGuest(bool share_metrics) {
  if (access_ != Access::kLoginRequired) {
    return;
  }
  // Mac LoginController.continueAsGuest (:306-372).
  effects_->ClearCredentials();
  effects_->ConsumeSignOutSessionDiscard();
  preferences_->SetGuestModeEnabled(true);
  preferences_->SetAnalyticsEnabled(share_metrics);
  effects_->SetMetricsReporting(share_metrics);
  // Mac LoginController.swift:389, after the consent, before
  // completeGuestOOBE.
  effects_->CaptureAccountEvent("guest_mode_entered");
  // Mac completeGuestOOBE (OnboardingWindowController.swift:236-240): a
  // guest gets the Omnibox new-tab behaviour; the layout half does not apply.
  preferences_->SetSetting(kOpenNewTabPageOnCmdT, false);
  effects_->SettingsChanged();
  Grant(Access::kGuest);
}

void AccessController::OnSignedIn() {
  if (!SignInAllowed()) {
    return;
  }
  const SessionView session = effects_->Session();
  if (!session.signed_in || session.sub.empty()) {
    return;
  }
  // An interactive sign-in returned credentials (Mac
  // LoginViewController.swift:418-421).
  effects_->CaptureAccountEvent("user_logged_in");
  int phase = preferences_->LoginPhase(session.sub);
  if (phase == 0) {
    phase = 1;
    preferences_->SetLoginPhase(session.sub, phase);
  }
  if (phase >= kLoginPhaseDone) {
    // Mac OnboardingWindowController.swift:176-186 calls finish() for a
    // finished account: straight in, no page.
    EnterAccount();
    return;
  }
  if (guest_sign_in_) {
    // A guest who signs in to a new account stays a guest, with the guest's
    // windows and data, until the last page (Mac
    // completeCurrentLogin, LoginController.swift:511-560, runs only when the
    // flow is complete): only the page moves.
    effects_->ShowOnboarding(PageForPhase(phase));
    return;
  }
  effects_->OpenDataAccount(CurrentDataAccount());
  effects_->ShowOnboarding(PageForPhase(phase));
}

void AccessController::EnterAccount() {
  if (access_ == Access::kGuest) {
    // A guest's sign-in is complete. Mac moves the guest's data
    // into the account and keeps the windows (LoginController.swift:504-
    // 515); here the guest's data stays the guest's: the
    // guest's windows close as at a sign-out, under the discard mark, so
    // neither they nor their Undo Close entries reach the account (Grant
    // consumes it before the account's window opens). The onboarding window
    // is up all along, so the process keeps a window. The gate is shut
    // first: with it open the last Phi window would take the onboarding
    // window with it (LinuxShellController::CloseAuxiliaryWindows).
    guest_sign_in_ = false;
    preferences_->SetGuestModeEnabled(false);
    access_ = Access::kLoginRequired;
    effects_->MarkSignOutSessionDiscard();
    effects_->CloseAllPhiWindows();
    // Their Browsers close from later tasks, and the discard's consume
    // (Grant) empties Undo Close at once: it waits for them, or the guest's
    // windows land in the account's Undo Close (phi_framework_api.h:
    // 985-990, the Windows client closes the tabs first).
    entering_account_ = true;
    effects_->WaitForClosedPhiWindows();
    return;
  }
  preferences_->SetGuestModeEnabled(false);
  Grant(Access::kSignedIn);
}

void AccessController::OnPhiWindowsClosed() {
  if (!entering_account_) {
    return;
  }
  entering_account_ = false;
  Grant(Access::kSignedIn);
}

void AccessController::ShowSignIn() {
  // No sign-in in a build without it (Mac LoginController.swift:161-165,
  // which enters guest mode again: here the user is a guest already, and the
  // guest choice is not written, see ResolveInitialAccess).
  if (!supports_authentication_ || access_ != Access::kGuest) {
    return;
  }
  // Mac LoginController.showLoginWindow (:159-193): the window that is up is
  // reused and put in front.
  if (guest_sign_in_) {
    effects_->RaiseOnboarding();
    return;
  }
  guest_sign_in_ = true;
  // A sign-in closed after the web sign-in left its session, uncommitted:
  // the account's own page again, no new web sign-in (Mac
  // OnboardingWindowController.swift:173-198 finds currentCredentials). The
  // next start discards it (Resolve; Mac LoginController.swift:442-452).
  const SessionView session = effects_->Session();
  if (session.signed_in && !session.sub.empty()) {
    const int phase = preferences_->LoginPhase(session.sub);
    // Its name field as at the web sign-in (Mac OnboardingWindowController.
    // swift:300-303); the window's state started afresh when it reopened.
    effects_->PrefillName();
    effects_->ShowOnboarding(PageForPhase(phase > 0 ? phase : 1));
    return;
  }
  effects_->ShowOnboarding(OnboardingPage::kLogin);
}

bool AccessController::SignInAllowed() const {
  return !entering_account_ &&
         (access_ == Access::kLoginRequired || guest_sign_in_);
}

void AccessController::SetOnboardingPhase(int phase) {
  const SessionView session = effects_->Session();
  if (session.signed_in && !session.sub.empty()) {
    preferences_->SetLoginPhase(session.sub, phase);
  }
}

void AccessController::FinishOnboarding(bool share_metrics) {
  if (entering_account_ ||
      (access_ != Access::kLoginRequired && !guest_sign_in_)) {
    return;
  }
  const SessionView session = effects_->Session();
  const bool signed_in = session.signed_in && !session.sub.empty();
  if (guest_sign_in_ && !signed_in) {
    return;  // A guest's pages are reached only by a signed-in account.
  }
  preferences_->SetAnalyticsEnabled(share_metrics);
  effects_->SetMetricsReporting(share_metrics);
  if (signed_in) {
    preferences_->SetLoginPhase(session.sub, kLoginPhaseDone);
  }
  if (guest_sign_in_) {
    // The end of a guest's sign-in (Mac OnboardingWindowController
    // finish() -> LoginController.completeCurrentLogin).
    EnterAccount();
    return;
  }
  preferences_->SetGuestModeEnabled(false);
  Grant(signed_in ? Access::kSignedIn : Access::kGuest);
}

void AccessController::SignOut() {
  if (access_ != Access::kSignedIn) {
    return;
  }
  // Before the local clear and the identity reset (Mac AuthManager.swift:
  // 1391-1399).
  effects_->CaptureAccountEvent("user_logged_out");
  // Mac AccountSettingViewController.swift:610-628.
  effects_->ClearCredentials();
  preferences_->SetGuestModeEnabled(false);
  access_ = Access::kLoginRequired;
  // Mac AuthManager.swift:1393-1399: back to anonymous after the logged-out
  // event and the local clear.
  effects_->SyncTelemetryIdentity(access_);
  effects_->MarkSignOutSessionDiscard();
  // The onboarding window first: with it up the process has a window left
  // while the Phi windows go, and closing the last Browser cannot start the
  // framework's shutdown (the order Grant uses the other way round).
  effects_->ShowOnboarding(OnboardingPage::kLogin);
  effects_->CloseAllPhiWindows();
  effects_->OpenDataAccount(CurrentDataAccount());
}

void AccessController::OnOnboardingClosedByUser() {
  if (entering_account_) {
    // The last page was confirmed: the account comes, and Grant closes the
    // window then (nothing is quit).
    return;
  }
  if (guest_sign_in_) {
    // Mac LoginController.swift:194-203: the web sign-in is cancelled and
    // the window goes; the guest stays a guest.
    guest_sign_in_ = false;
    effects_->AbandonSignIn();
    effects_->CloseOnboarding();
    return;
  }
  if (!CanUseBrowser()) {
    effects_->QuitApplication();
  }
}

}  // namespace phi_client
