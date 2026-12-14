// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/url_equivalence.h"

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The rules are Mac's (URLProcessor.swift:32-42, 85-102).
TEST(UrlEquivalenceTest, TheSameTextIsEquivalent) {
  EXPECT_TRUE(UrlsEquivalentForOrigin("https://a.com/x?q=1#f",
                                      "https://a.com/x?q=1#f"));
}

TEST(UrlEquivalenceTest, ARootSlashEqualsNoPath) {
  EXPECT_TRUE(UrlsEquivalentForOrigin("https://a.com/", "https://a.com"));
}

TEST(UrlEquivalenceTest, ATrailingSlashOfARealPathIsSignificant) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://a.com/x/", "https://a.com/x"));
}

TEST(UrlEquivalenceTest, TheFragmentIsSignificant) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://a.com/#top", "https://a.com/"));
}

TEST(UrlEquivalenceTest, TheQueryIsSignificant) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://a.com/?a=1", "https://a.com/"));
}

TEST(UrlEquivalenceTest, ThePortAndTheSchemeAreSignificant) {
  EXPECT_FALSE(
      UrlsEquivalentForOrigin("https://a.com:8443/", "https://a.com/"));
  EXPECT_FALSE(UrlsEquivalentForOrigin("http://a.com/", "https://a.com/"));
}

TEST(UrlEquivalenceTest, WwwOfAnHttpHostIsIgnored) {
  EXPECT_TRUE(
      UrlsEquivalentForOrigin("https://www.a.com/x", "https://a.com/x"));
  EXPECT_TRUE(UrlsEquivalentForOrigin("http://www.a.com", "http://a.com/"));
}

TEST(UrlEquivalenceTest, WwwOfAnotherSchemeIsSignificant) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("ftp://www.a.com/", "ftp://a.com/"));
}

TEST(UrlEquivalenceTest, SchemeAndHostCaseDoNotMatterThePathCaseDoes) {
  EXPECT_TRUE(UrlsEquivalentForOrigin("HTTPS://A.COM/x", "https://a.com/x"));
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://a.com/X", "https://a.com/x"));
}

TEST(UrlEquivalenceTest, ABareWwwHostIsNotStrippedToNothing) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://www./", "https:///"));
}

// Mac parses with URLComponents(string:), which refuses a string with a space
// or a broken percent escape; the comparison is then plain text
// (URLProcessor.swift:36-39).
TEST(UrlEquivalenceTest, AUrlMacCannotParseIsComparedAsText) {
  EXPECT_FALSE(
      UrlsEquivalentForOrigin("https://A.com/a b", "https://a.com/a b"));
  EXPECT_TRUE(
      UrlsEquivalentForOrigin("https://a.com/a b", "https://a.com/a b"));
  EXPECT_FALSE(
      UrlsEquivalentForOrigin("https://A.com/%zz", "https://a.com/%zz"));
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://A.com/%4", "https://a.com/%4"));
  EXPECT_TRUE(
      UrlsEquivalentForOrigin("https://A.com/%4a", "https://a.com/%4a"));
  EXPECT_FALSE(
      UrlsEquivalentForOrigin("https://A.com/x#a#b", "https://a.com/x#a#b"));
}

// A host with bytes above ASCII does not reach this code from the framework
// (a GURL spec has a punycode host), and a stored one is compared as text
// rather than lowered by a rule only ASCII has.
TEST(UrlEquivalenceTest, ANonAsciiUrlIsComparedAsText) {
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://M\xC3\x9CNCHEN.de/",
                                       "https://m\xC3\xBCnchen.de/"));
  EXPECT_TRUE(UrlsEquivalentForOrigin("https://m\xC3\xBCnchen.de/",
                                      "https://m\xC3\xBCnchen.de/"));
}

TEST(UrlEquivalenceTest, WwwAloneIsAHostLikeAnyOther) {
  EXPECT_TRUE(UrlsEquivalentForOrigin("https://www./", "https://www."));
  EXPECT_FALSE(UrlsEquivalentForOrigin("https://www./", "https://./"));
}

TEST(UrlEquivalenceTest, TextWithoutASchemeIsComparedAsText) {
  EXPECT_TRUE(UrlsEquivalentForOrigin("a.com/x", "a.com/x"));
  EXPECT_FALSE(UrlsEquivalentForOrigin("a.com/x", "A.com/x"));
}

}  // namespace
}  // namespace phi_client
