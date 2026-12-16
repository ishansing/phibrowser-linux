// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ParseSiteMenu and SiteDetailsUrl (client/site_info.h). In client/store
// because the framework's JSON is read with the core's reader.

#include "client/site_info.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

namespace {

// The origin of `url` ("https://example.com:8080"), or `url` itself when it
// has no authority to cut at (Windows phi_shell_window.cc:6518-6527).
std::string Origin(const std::string& url) {
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) {
    return url;
  }
  const size_t path = url.find_first_of("/?#", scheme_end + 3);
  return path == std::string::npos ? url : url.substr(0, path);
}

// A query value, percent-encoded but for the unreserved characters
// (Windows phi_shell_window.cc:6529-6546).
std::string EscapeQueryValue(const std::string& value) {
  static constexpr std::string_view kHex = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : value) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~') {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 0xF];
    }
  }
  return out;
}

}  // namespace

SiteInfo ParseSiteMenu(std::string_view json) {
  SiteInfo info;
  const std::optional<base::Value> root =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::DictValue* dict = root ? root->GetIfDict() : nullptr;
  if (!dict) {
    return info;
  }
  if (const std::string* url = dict->FindString("url")) {
    info.url = *url;
  }
  const std::string* security = dict->FindString("security");
  if (security && (*security == "secure" || *security == "partial" ||
                   *security == "insecure" || *security == "unknown")) {
    info.security = *security;
  }
  info.has_certificate = dict->FindBool("hasCertificate").value_or(false);
  info.certificate_valid = dict->FindBool("certificateValid").value_or(false);
  const base::DictValue* blocking = dict->FindDict("contentBlocking");
  const std::string* domain =
      blocking ? blocking->FindString("domain") : nullptr;
  if (domain && !domain->empty()) {
    info.content_blocking = blocking->FindBool("blocking");
  }
  return info;
}

std::string CertificateRow(const SiteInfo& info) {
  if (info.security.empty() || !info.has_certificate) {
    return "";
  }
  return info.certificate_valid ? "valid" : "invalid";
}

std::string ContentBlockingRow(const SiteInfo& info) {
  if (info.security.empty() || !info.content_blocking) {
    return "";
  }
  return *info.content_blocking ? "on" : "off";
}

std::string SiteDetailsUrl(const std::string& page_url) {
  return "chrome://settings/content/siteDetails?site=" +
         EscapeQueryValue(Origin(page_url));
}

}  // namespace phi_client
