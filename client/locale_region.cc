// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/locale_region.h"

#include <cstdlib>
#include <functional>
#include <string>
#include <string_view>

namespace phi_client {

namespace {

// Windows phi_onboarding_window.cc:229-235.
constexpr std::string_view kEurope[] = {
    "AD", "AL", "AT", "AX", "BA", "BE", "BG", "BY", "CH", "CY", "CZ",
    "DE", "DK", "EE", "ES", "FI", "FO", "FR", "GB", "GG", "GI", "GR",
    "HR", "HU", "IE", "IM", "IS", "IT", "JE", "LI", "LT", "LU", "LV",
    "MC", "MD", "ME", "MK", "MT", "NL", "NO", "PL", "PT", "RO", "RS",
    "RU", "SE", "SI", "SJ", "SK", "SM", "UA", "VA", "XK"};

}  // namespace

std::string LocaleOf(const std::function<const char*(const char*)>& getenv) {
  for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    const char* value = getenv(name);
    if (value && *value) {
      return value;
    }
  }
  return std::string();
}

std::string RegionOfLocale(std::string_view locale) {
  const size_t end = locale.find_first_of(".@");
  const std::string_view name = locale.substr(0, end);
  const size_t underscore = name.find('_');
  if (underscore == std::string_view::npos) {
    return std::string();
  }
  const std::string_view region = name.substr(underscore + 1);
  if (region.size() != 2) {
    return std::string();
  }
  std::string out;
  for (char c : region) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
    if (c < 'A' || c > 'Z') {
      return std::string();
    }
    out += c;
  }
  return out;
}

bool MetricsDefaultForLocale(std::string_view locale) {
  const std::string region = RegionOfLocale(locale);
  if (region.empty()) {
    return false;
  }
  for (std::string_view code : kEurope) {
    if (code == region) {
      return false;
    }
  }
  return true;
}

bool MetricsDefaultFromEnvironment() {
  return MetricsDefaultForLocale(
      LocaleOf([](const char* name) { return std::getenv(name); }));
}

}  // namespace phi_client
