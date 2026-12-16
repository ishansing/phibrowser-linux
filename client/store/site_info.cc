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

// "https://example.com:8080" for an http or https address: no user info and
// no default port. "" for every other address. The framework's addresses are
// canonical (GURL), so only the scheme's case is not taken for granted.
std::string WebOrigin(const std::string& url) {
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) {
    return "";
  }
  std::string scheme = url.substr(0, scheme_end);
  for (char& c : scheme) {
    c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  }
  if (scheme != "http" && scheme != "https") {
    return "";
  }
  const size_t start = scheme_end + 3;
  std::string host = url.substr(start, url.find_first_of("/?#", start) - start);
  const size_t at = host.rfind('@');
  if (at != std::string::npos) {
    host.erase(0, at + 1);
  }
  const std::string_view default_port = scheme == "https" ? ":443" : ":80";
  if (host.ends_with(default_port)) {
    host.resize(host.size() - default_port.size());
  }
  return host.empty() ? "" : scheme + "://" + host;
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
  const std::string settings = "chrome://settings/content";
  const std::string origin = WebOrigin(page_url);
  return origin.empty()
             ? settings
             : settings + "/siteDetails?site=" + EscapeQueryValue(origin);
}

}  // namespace phi_client
