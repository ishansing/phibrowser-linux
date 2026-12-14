// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The "Website" section's data: the framework's SiteMenuJson
// read (phi_framework_api.h, phi_site_menu.cc:65-110) and the page More
// Settings opens (Windows phi_shell_window.cc:6518-6552, :6599-6603).

#include "client/site_info.h"

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::string Menu(const std::string& security) {
  return "{\"url\":\"http://a.test/\",\"security\":\"" + security +
         "\",\"hasCertificate\":false}";
}

TEST(SiteMenuParseTest, TheFourValuesAreKept) {
  for (const char* value : {"secure", "partial", "insecure", "unknown"}) {
    const SiteInfo info = ParseSiteMenu(Menu(value));
    EXPECT_EQ(value, info.security);
    EXPECT_EQ("http://a.test/", info.url);
  }
}

// Mac ExtensionList.swift:212-215: chrome:// and phi:// pages have no section;
// the framework says so with the empty string.
TEST(SiteMenuParseTest, AnEmptySecurityIsNoSection) {
  EXPECT_EQ("", ParseSiteMenu(Menu("")).security);
}

TEST(SiteMenuParseTest, AnythingElseIsNoSection) {
  EXPECT_EQ("", ParseSiteMenu(Menu("Secure")).security);
  EXPECT_EQ("", ParseSiteMenu(Menu("dangerous")).security);
  EXPECT_EQ("", ParseSiteMenu("{\"url\":\"http://a.test/\"}").security);
  EXPECT_EQ("", ParseSiteMenu("{\"security\":3}").security);
  EXPECT_EQ("", ParseSiteMenu("{}").security);
}

TEST(SiteMenuParseTest, BadJsonIsNoSection) {
  EXPECT_EQ("", ParseSiteMenu("").security);
  EXPECT_EQ("", ParseSiteMenu("{\"security\":\"secure\"").security);
  EXPECT_EQ("", ParseSiteMenu("[\"secure\"]").security);
  EXPECT_EQ("", ParseSiteMenu("secure").security);
}

TEST(SiteMenuParseTest, MoreSettingsPassesTheEscapedOriginWithItsPort) {
  EXPECT_EQ(
      "chrome://settings/content/"
      "siteDetails?site=http%3A%2F%2F127.0.0.1%3A8080",
      SiteDetailsUrl("http://127.0.0.1:8080/a/b?x=1#y"));
}

TEST(SiteMenuParseTest, MoreSettingsEscapesWhatAnOriginCanCarry) {
  EXPECT_EQ(
      "chrome://settings/content/siteDetails?site=https%3A%2F%2Fa-b_c.example."
      "com",
      SiteDetailsUrl("https://a-b_c.example.com"));
  // An address with a user part or a space in the host name: every byte that
  // is not unreserved is escaped.
  EXPECT_EQ(
      "chrome://settings/content/siteDetails?site=https%3A%2F%2Fu%40h%20x",
      SiteDetailsUrl("https://u@h x/p"));
}

TEST(SiteMenuParseTest, MoreSettingsOfAnAddressWithoutAuthorityPassesItWhole) {
  EXPECT_EQ("chrome://settings/content/siteDetails?site=about%3Ablank",
            SiteDetailsUrl("about:blank"));
}

// --- the certificate row ---------------------------------------------------
//
// hasCertificate is the framework's (phi_site_menu.cc); certificateValid is
// its Linux key: the certificate's status holds no error.

TEST(SiteMenuParseTest, TheCertificateFieldsAreRead) {
  const SiteInfo valid = ParseSiteMenu(
      "{\"url\":\"https://a.test/\",\"security\":\"secure\","
      "\"hasCertificate\":true,\"certificateValid\":true}");
  EXPECT_TRUE(valid.has_certificate);
  EXPECT_TRUE(valid.certificate_valid);
  const SiteInfo invalid = ParseSiteMenu(
      "{\"url\":\"https://a.test/\",\"security\":\"insecure\","
      "\"hasCertificate\":true,\"certificateValid\":false}");
  EXPECT_TRUE(invalid.has_certificate);
  EXPECT_FALSE(invalid.certificate_valid);
}

// A framework without the key (Windows' answer, an older build) says
// nothing about validity: invalid, as Mac's test defaults to an error
// (ExtensionList.swift:197-208 returns 1 without the value).
TEST(SiteMenuParseTest, MissingCertificateFieldsAreFalse) {
  const SiteInfo info = ParseSiteMenu(
      "{\"url\":\"https://a.test/\",\"security\":\"secure\","
      "\"hasCertificate\":true}");
  EXPECT_TRUE(info.has_certificate);
  EXPECT_FALSE(info.certificate_valid);
  const SiteInfo none =
      ParseSiteMenu("{\"url\":\"https://a.test/\",\"security\":\"secure\"}");
  EXPECT_FALSE(none.has_certificate);
  EXPECT_FALSE(none.certificate_valid);
}

TEST(SiteMenuParseTest, CertificateFieldsOfAnotherTypeAreFalse) {
  const SiteInfo info = ParseSiteMenu(
      "{\"url\":\"https://a.test/\",\"security\":\"secure\","
      "\"hasCertificate\":1,\"certificateValid\":\"true\"}");
  EXPECT_FALSE(info.has_certificate);
  EXPECT_FALSE(info.certificate_valid);
}

std::string Info(const std::string& security,
                 bool has_certificate,
                 bool valid) {
  return std::string("{\"url\":\"https://a.test/\",\"security\":\"") +
         security +
         "\",\"hasCertificate\":" + (has_certificate ? "true" : "false") +
         ",\"certificateValid\":" + (valid ? "true" : "false") + "}";
}

// Mac ExtensionList.swift:146-153: the row is there when the page has
// certificates, whatever the connection state; with no section there is no
// row either.
TEST(SiteCertificateRowTest, TheRowFollowsTheCertificateInEachState) {
  for (const char* security : {"secure", "partial", "insecure", "unknown"}) {
    EXPECT_EQ("valid",
              CertificateRow(ParseSiteMenu(Info(security, true, true))))
        << security;
    EXPECT_EQ("invalid",
              CertificateRow(ParseSiteMenu(Info(security, true, false))))
        << security;
    EXPECT_EQ("", CertificateRow(ParseSiteMenu(Info(security, false, false))))
        << security;
    // The key without a certificate claims nothing.
    EXPECT_EQ("", CertificateRow(ParseSiteMenu(Info(security, false, true))))
        << security;
  }
}

TEST(SiteCertificateRowTest, NoSectionNoRow) {
  EXPECT_EQ("", CertificateRow(ParseSiteMenu(Info("", true, true))));
  EXPECT_EQ("", CertificateRow(ParseSiteMenu("{")));
}

}  // namespace
}  // namespace phi_client
