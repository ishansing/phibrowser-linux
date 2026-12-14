// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/access_state.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

OnboardingPage PageForPhase(int phase) {
  if (phase <= 0) {
    return OnboardingPage::kLogin;
  }
  if (phase == kLoginPhaseSetName) {
    return OnboardingPage::kSetName;
  }
  return phase <= 3 ? OnboardingPage::kLayout : OnboardingPage::kNextSteps;
}

AccessResolution ResolveInitialAccess(const AccessInputs& in) {
  AccessResolution out;
  if (!in.supports_authentication) {
    // Always a guest, as Mac ApplicationState.swift:152-159. A Linux
    // difference: Mac also saves the guest choice, in storage its
    // open-source build has to itself (a bundle id of its own); here the
    // user data directory may be another build's, so what it saved stays
    // as it is: nothing is cleared, discarded, started or written.
    out.access = Access::kGuest;
    return out;
  }
  const int phase = in.has_session ? in.phase : 0;
  if (in.has_session && phase >= kLoginPhaseDone) {
    out.access = Access::kSignedIn;
    out.clear_guest_flag = true;
    return out;
  }
  if (in.guest_mode_enabled) {
    out.access = Access::kGuest;
    out.discard_session = in.has_session;
    return out;
  }
  if (in.skip_onboarding) {
    out.access = in.has_session ? Access::kSignedIn : Access::kGuest;
    return out;
  }
  out.access = Access::kLoginRequired;
  if (in.has_session) {
    out.start_phase_one = phase == 0;
    out.page = PageForPhase(phase == 0 ? 1 : phase);
  }
  return out;
}

std::string DataAccountFor(bool has_session,
                           std::string_view sub,
                           int phase,
                           bool guest_mode_enabled) {
  if (has_session && !sub.empty() && phase >= kLoginPhaseDone) {
    return std::string(sub);
  }
  if (guest_mode_enabled) {
    return kGuestDataAccountId;
  }
  // Behind the login wall: an unfinished account is the one onboarding is
  // setting up; with no session at all nothing is known yet.
  if (has_session && !sub.empty()) {
    return std::string(sub);
  }
  return kGuestDataAccountId;
}

bool HasSwitch(const std::vector<std::string>& args, std::string_view name) {
  const std::string bare = "--" + std::string(name);
  // args[0] is the program.
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "--") {
      return false;
    }
    if (arg == bare) {
      return true;
    }
  }
  return false;
}

bool SkipOnboardingRequested(const std::vector<std::string>& args) {
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  (void)args;
  return false;
#else
  return HasSwitch(args, "skip-onboarding");
#endif
}

std::vector<std::string> SplitNulSeparated(const std::string& text) {
  std::vector<std::string> args;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\0', start);
    if (end == std::string::npos) {
      end = text.size();
    }
    args.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  return args;
}

}  // namespace phi_client
