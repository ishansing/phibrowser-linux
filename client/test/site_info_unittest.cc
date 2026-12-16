// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The "Website" section's data: the framework's SiteMenuJson
// read (phi_framework_api.h, phi_site_menu.cc:65-110) and the page More
// Settings opens (Windows phi_shell_window.cc:6518-6552, :6599-6603).

#include "client/site_info.h"

#include <optional>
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

// --- the content blocking row ----------------------------------------------
//
// Mac SiteContentBlockingToggle.swift:32-43: a row only where an exception
// can be set, ticked while the site is not excepted. The framework leaves the
// member out where there is no row (phi_site_menu.cc:43-66).

std::string BlockingMenu(const std::string& member) {
  return "{\"url\":\"http://a.test/\",\"security\":\"insecure\","
         "\"hasCertificate\":true,\"certificateValid\":true" +
         member + "}";
}

TEST(SiteMenuParseTest, TheContentBlockingRowIsRead) {
  const SiteInfo on = ParseSiteMenu(BlockingMenu(
      ",\"contentBlocking\":{\"domain\":\"a.test\",\"blocking\":true}"));
  EXPECT_EQ(std::optional<bool>(true), on.content_blocking);
  const SiteInfo off = ParseSiteMenu(BlockingMenu(
      ",\"contentBlocking\":{\"domain\":\"a.test\",\"blocking\":false}"));
  EXPECT_EQ(std::optional<bool>(false), off.content_blocking);
  // The other members are read as without it.
  for (const SiteInfo& info : {on, off}) {
    EXPECT_EQ("http://a.test/", info.url);
    EXPECT_EQ("insecure", info.security);
    EXPECT_TRUE(info.has_certificate);
    EXPECT_TRUE(info.certificate_valid);
  }
}

TEST(SiteMenuParseTest, AnythingElseIsNoContentBlockingRow) {
  for (const char* member :
       {"", ",\"contentBlocking\":true", ",\"contentBlocking\":null",
        ",\"contentBlocking\":[]", ",\"contentBlocking\":{}",
        ",\"contentBlocking\":{\"blocking\":true}",
        ",\"contentBlocking\":{\"domain\":\"\",\"blocking\":true}",
        ",\"contentBlocking\":{\"domain\":3,\"blocking\":true}",
        ",\"contentBlocking\":{\"domain\":\"a.test\"}",
        ",\"contentBlocking\":{\"domain\":\"a.test\",\"blocking\":1}",
        ",\"contentBlocking\":{\"domain\":\"a\",\"blocking\":\"true\"}"}) {
    const SiteInfo info = ParseSiteMenu(BlockingMenu(member));
    EXPECT_EQ(std::nullopt, info.content_blocking) << member;
    EXPECT_EQ("insecure", info.security) << member;
  }
}

TEST(SiteContentBlockingRowTest, TheRowSaysOnOffOrNothing) {
  SiteInfo info;
  info.security = "insecure";
  EXPECT_EQ("", ContentBlockingRow(info));
  info.content_blocking = true;
  EXPECT_EQ("on", ContentBlockingRow(info));
  info.content_blocking = false;
  EXPECT_EQ("off", ContentBlockingRow(info));
  // No section, no row.
  info.security = "";
  EXPECT_EQ("", ContentBlockingRow(info));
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
