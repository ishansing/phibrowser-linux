// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ACCESS_STATE_H_
#define CLIENT_ACCESS_STATE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The three-valued browser access state. Mac: ApplicationState.swift
// (loginRequired / guest / signedIn, resolved by resolveInitialAccess before
// Chromium is asked whether it may show a window); Windows:
// phi_coordinator.h Access::kLoginRequired / kGuest / kSignedIn.
enum class Access { kLoginRequired, kGuest, kSignedIn };

// The onboarding phase of a finished account. Mac LoginController.swift:87-95
// (login 0, setName 1, ..., done 6); Windows phi_coordinator.cc:5185 tests
// `phase >= 6`.
inline constexpr int kLoginPhaseDone = 6;

// The pages of the onboarding window: three steps and the layout step.
// Mac's phases are login 0, setName 1,
// setTheme 2, layoutSelection 3, passwordManager 4, nextStep 5
// (LoginController.swift:87-95); Windows maps 2-3 to its layout page and 4-5 to
// its next steps (phi_onboarding_window.cc:338-366), and so does PageForPhase.
// The theme and password manager pages have no page here.
enum class OnboardingPage {
  kLogin,         // Sign in or continue as guest (step 1).
  kSigningIn,     // The embedded hosted login is up (step 1).
  kGuestPrivacy,  // The guest's privacy and consent page (step 2, guest).
  kSetName,       // The nickname of a signed-in user (step 2).
  kLayout,        // The layout choice of a signed-in user.
  kNextSteps,     // Legal consent and usage metrics (step 3).
};

// The phases the layout step writes (Mac's numbers): the layout page's, and
// the last page's, which the layout page's Next moves to.
inline constexpr int kLoginPhaseSetName = 1;
inline constexpr int kLoginPhaseLayout = 3;
inline constexpr int kLoginPhaseNextSteps = 5;

// The page a signed-in account resumes at for its saved phase (Windows
// PhiOnboardingWindow::PageForPhase, phi_onboarding_window.h): 0 login, 1 set
// name, 2-3 layout, 4 and later the last page. A phase 2 that an earlier
// Linux build wrote meant "next steps"; it now resumes at the layout page,
// which was not chosen yet.
OnboardingPage PageForPhase(int phase);

struct AccessInputs {
  bool skip_onboarding = false;     // The test switch (Canary only).
  bool has_session = false;         // A saved Auth0 session was restored.
  int phase = 0;                    // That account's onboarding phase.
  bool guest_mode_enabled = false;  // The persisted guest choice.
  // kSupportsAuthentication (client/build_capabilities.h): false in a build
  // that has no sign-in.
  bool supports_authentication = true;
};

struct AccessResolution {
  Access access = Access::kLoginRequired;
  // The persisted guest choice was set and a session exists: the session is
  // dropped (Windows phi_coordinator.cc:5191-5196; Mac
  // discardUncommittedLoginCredentials).
  bool discard_session = false;
  // Access is signed-in: the guest choice is cleared (Windows :5187).
  bool clear_guest_flag = false;
  // Login required with a session of phase 0: the phase becomes 1 (Windows
  // :5214-5216).
  bool start_phase_one = false;
  // Login required: the page onboarding opens at.
  OnboardingPage page = OnboardingPage::kLogin;
};

// Windows ResolveInitialAccess (phi_coordinator.cc:5174-5222), which copies
// the Mac's resolveInitialAccess (ApplicationState.swift:147-205): a finished
// account, else the persisted guest choice, else (test rig) skip, else the
// sign-in screen. A build without sign-in is always a guest.
AccessResolution ResolveInitialAccess(const AccessInputs& in);

// Guest Mode's data account id: Mac Account.swift:91, Windows
// phi_account_storage.h:29. A test in the store unit tests pins it to the
// core's port::kGuestAccountId.
inline constexpr char kGuestDataAccountId[] = "default-account-id";

// The account whose local data the windows show: Windows PhiDataAccountFor
// (phi_account_storage.cc:47-63). `sub` is the session's subject.
std::string DataAccountFor(bool has_session,
                           std::string_view sub,
                           int phase,
                           bool guest_mode_enabled);

// True when `args` holds exactly `--name` before any `--` (Chromium's switch
// spelling; Mac: -skip-onboarding, LoginController.swift:1169-1170). A value
// (`--name=0`) does not count.
bool HasSwitch(const std::vector<std::string>& args, std::string_view name);

// The framework's command line (PhiLinuxShellHost::GetCommandLineArguments,
// rule 39): each argument followed by one NUL. An argument with a space, or
// one that looks like a switch, stays one argument, so HasSwitch cannot be
// fooled by a URL or a file name. A last argument
// with no NUL after it still counts.
std::vector<std::string> SplitNulSeparated(const std::string& text);

// Whether `args` ask to start straight into a Phi window: Mac
// -skip-onboarding, Windows --skip-onboarding (phi_coordinator.cc:5178). Only
// the Canary channel has the switch (client/channel.h); a Release build
// answers false and does not carry its name.
bool SkipOnboardingRequested(const std::vector<std::string>& args);

}  // namespace phi_client

#endif  // CLIENT_ACCESS_STATE_H_
