// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SITE_INFO_H_
#define CLIENT_SITE_INFO_H_

#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// What the extensions popup's "Website" section needs of the framework's
// site menu (PhiFramework::SiteMenuJson, phi_framework_api.h): the page's
// address and its connection state.
struct SiteInfo {
  // The page's address as the framework gave it ("" when it gave none).
  std::string url;
  // "secure", "partial", "insecure" or "unknown"; "" when the section does
  // not apply (a chrome: or phi: page: the framework's own empty string),
  // when the member is missing or anything else, or when `json` is not a
  // JSON object (Mac shouldShowSecuritySection, ExtensionList.swift:212-215).
  std::string security;
  // The framework's hasCertificate: the page has a certificate (Mac shows
  // the certificate row when its chain is not empty,
  // ExtensionList.swift:146-153). False when missing or not a bool.
  bool has_certificate = false;
  // The framework's Linux key certificateValid (phi_site_menu.cc): the
  // certificate's status holds no error. False when missing or not a bool.
  bool certificate_valid = false;
  // The framework's contentBlocking: whether blocking applies to the page's
  // site (false: the site is excepted). Nothing when the page has no such row
  // (the framework leaves the member out: an off-the-record profile, every
  // switch of the profile off, a page that is not http or https) or when the
  // member is not {domain: a non-empty string, blocking: a bool}.
  std::optional<bool> content_blocking;
};

// In client/store (the core's JSON reader).
SiteInfo ParseSiteMenu(std::string_view json);

// The certificate row of the section: "valid" or "invalid" (Mac's
// "Certificate is valid / invalid", ExtensionList.swift:188-190), or "" for
// no row (no section, or no certificate).
std::string CertificateRow(const SiteInfo& info);

// The content blocking row of the section: "on" (ticked: blocking applies to
// the site) or "off" (the site is excepted), or "" for no row (no section, or
// a page without the row; Mac ExtensionList.swift:160-164).
std::string ContentBlockingRow(const SiteInfo& info);

// The page "More Settings" opens for the page at `page_url` (Mac
// URLProcessor.siteSettingsURL(for:)): for http and https
// chrome://settings/content/siteDetails?site=<the origin, percent-escaped>,
// without user info and default port; for every other address, "" included,
// chrome://settings/content.
std::string SiteDetailsUrl(const std::string& page_url);

}  // namespace phi_client

#endif  // CLIENT_SITE_INFO_H_
