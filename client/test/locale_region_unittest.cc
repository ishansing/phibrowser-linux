// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/locale_region.h"

#include <map>
#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The usage-metrics tick starts off for a European region and
// on elsewhere, the region taken from the system locale (Mac
// NextStepViewController.swift:75-95; Windows MetricsDefaultForLocale,
// phi_onboarding_window.cc:224-243, whose list is used here).
std::string FromEnv(const std::map<std::string, std::string>& env) {
  return LocaleOf([&](const char* name) -> const char* {
    auto it = env.find(name);
    return it == env.end() ? nullptr : it->second.c_str();
  });
}

TEST(LocaleRegionTest, TakesTheRegionAfterTheUnderscore) {
  EXPECT_EQ("DE", RegionOfLocale("de_DE.UTF-8"));
  EXPECT_EQ("US", RegionOfLocale("en_US"));
  EXPECT_EQ("GB", RegionOfLocale("en_GB@euro"));
  EXPECT_EQ("CN", RegionOfLocale("zh_CN.UTF-8@x"));
  EXPECT_EQ("DE", RegionOfLocale("de_de.utf8"));
}

TEST(LocaleRegionTest, NoRegionIsEmpty) {
  EXPECT_EQ("", RegionOfLocale(""));
  EXPECT_EQ("", RegionOfLocale("C"));
  EXPECT_EQ("", RegionOfLocale("POSIX"));
  EXPECT_EQ("", RegionOfLocale("C.UTF-8"));
  EXPECT_EQ("", RegionOfLocale("de"));
  EXPECT_EQ("", RegionOfLocale("de_"));
  EXPECT_EQ("", RegionOfLocale("de_DEU"));  // Not a two-letter region.
}

TEST(LocaleRegionTest, LcAllBeatsLcMessagesBeatsLang) {
  EXPECT_EQ("de_DE.UTF-8", FromEnv({{"LC_ALL", "de_DE.UTF-8"},
                                    {"LC_MESSAGES", "en_US"},
                                    {"LANG", "fr_FR"}}));
  EXPECT_EQ("en_US", FromEnv({{"LC_MESSAGES", "en_US"}, {"LANG", "fr_FR"}}));
  EXPECT_EQ("fr_FR", FromEnv({{"LANG", "fr_FR"}}));
  EXPECT_EQ("", FromEnv({}));
}

TEST(LocaleRegionTest, AnEmptyVariableIsSkipped) {
  EXPECT_EQ("fr_FR", FromEnv({{"LC_ALL", ""}, {"LANG", "fr_FR"}}));
}

TEST(MetricsDefaultTest, EuropeanRegionsStartOff) {
  for (const char* locale : {"de_DE.UTF-8", "fr_FR", "en_GB", "pl_PL", "ru_RU",
                             "uk_UA", "nb_NO", "de_CH", "en_IE", "is_IS"}) {
    EXPECT_FALSE(MetricsDefaultForLocale(locale)) << locale;
  }
}

TEST(MetricsDefaultTest, OtherRegionsStartOn) {
  for (const char* locale :
       {"en_US.UTF-8", "ja_JP", "zh_CN", "pt_BR", "en_AU", "tr_TR", "en_CA"}) {
    EXPECT_TRUE(MetricsDefaultForLocale(locale)) << locale;
  }
}

TEST(MetricsDefaultTest, NoReadableRegionStartsOff) {
  EXPECT_FALSE(MetricsDefaultForLocale(""));
  EXPECT_FALSE(MetricsDefaultForLocale("C"));
  EXPECT_FALSE(MetricsDefaultForLocale("en"));
}

}  // namespace
}  // namespace phi_client
