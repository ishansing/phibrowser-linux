// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LOCALE_REGION_H_
#define CLIENT_LOCALE_REGION_H_

#include <functional>
#include <string>
#include <string_view>

namespace phi_client {

// The system locale's name as POSIX defines it: LC_ALL, else LC_MESSAGES,
// else LANG, the first that is set and not empty ("" when none is).
// `getenv` is the environment lookup (a test passes its own).
std::string LocaleOf(const std::function<const char*(const char*)>& getenv);

// The two-letter region of a locale name of the form
// language[_REGION][.codeset][@modifier], upper-cased; "" when there is none
// ("C", "POSIX", "de", a three-letter territory).
std::string RegionOfLocale(std::string_view locale);

// Whether "share usage metrics" starts ticked: off for a
// European region, on elsewhere, off when no region can be read. Mac
// NextStepViewController.swift:75-95 (continent Europe or an EU member);
// Windows MetricsDefaultForLocale (phi_onboarding_window.cc:224-243), whose
// explicit list of European regions is the one used here.
bool MetricsDefaultForLocale(std::string_view locale);

// MetricsDefaultForLocale for this process's environment.
bool MetricsDefaultFromEnvironment();

}  // namespace phi_client

#endif  // CLIENT_LOCALE_REGION_H_
