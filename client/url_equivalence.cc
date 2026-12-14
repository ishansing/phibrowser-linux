// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/url_equivalence.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

namespace {

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

bool IsSchemeChar(char c, bool first) {
  const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
  return letter || (!first && ((c >= '0' && c <= '9') || c == '+' || c == '-' ||
                               c == '.'));
}

// Whether Foundation's URLComponents(string:) takes the text: only the
// characters of RFC 3986, a percent sign always followed by two hex digits,
// one fragment mark at most. Anything else is compared as text, as Mac does
// (URLProcessor.swift:36-39). Bytes above ASCII are taken as refused: the
// framework hands over GURL specs, whose hosts are punycode.
bool ParsesLikeUrlComponents(std::string_view url) {
  bool fragment = false;
  for (size_t i = 0; i < url.size(); ++i) {
    const char c = url[i];
    const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9');
    if (c == '%') {
      const auto hex = [](char h) {
        return (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') ||
               (h >= 'A' && h <= 'F');
      };
      if (i + 2 >= url.size() || !hex(url[i + 1]) || !hex(url[i + 2])) {
        return false;
      }
      i += 2;
    } else if (c == '#') {
      if (fragment) {
        return false;
      }
      fragment = true;
    } else if (!word && std::string_view("-._~:/?[]@!$&'()*+,;=").find(c) ==
                            std::string_view::npos) {
      return false;
    }
  }
  return true;
}

// Mac normalizedForOriginNavigation (URLProcessor.swift:85-102): nullopt when
// there is no scheme or the text does not parse.
std::optional<std::string> Normalized(std::string_view url) {
  if (!ParsesLikeUrlComponents(url)) {
    return std::nullopt;
  }
  size_t colon = 0;
  while (colon < url.size() && IsSchemeChar(url[colon], colon == 0)) {
    ++colon;
  }
  if (colon == 0 || colon >= url.size() || url[colon] != ':') {
    return std::nullopt;
  }
  const std::string scheme = Lower(url.substr(0, colon));
  std::string_view rest = url.substr(colon + 1);
  std::string out = scheme + ":";
  if (rest.substr(0, 2) == "//") {
    rest.remove_prefix(2);
    const size_t end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, end);
    rest =
        end == std::string_view::npos ? std::string_view() : rest.substr(end);
    const size_t at = authority.rfind('@');
    const std::string_view userinfo = at == std::string_view::npos
                                          ? std::string_view()
                                          : authority.substr(0, at + 1);
    std::string_view hostport =
        at == std::string_view::npos ? authority : authority.substr(at + 1);
    const size_t port_at = hostport.rfind(':');
    const bool has_port = port_at != std::string_view::npos &&
                          hostport.find(']', port_at) == std::string_view::npos;
    std::string host = Lower(has_port ? hostport.substr(0, port_at) : hostport);
    const std::string_view port =
        has_port ? hostport.substr(port_at) : std::string_view();
    if ((scheme == "http" || scheme == "https") && host.size() > 4 &&
        host.compare(0, 4, "www.") == 0) {
      host.erase(0, 4);
    }
    out += "//" + std::string(userinfo) + host + std::string(port);
  }
  // A path that is only "/" equals no path.
  const size_t path_end = rest.find_first_of("?#");
  std::string_view path = rest.substr(0, path_end);
  if (path == "/") {
    path = std::string_view();
  }
  out += std::string(path);
  if (path_end != std::string_view::npos) {
    out += std::string(rest.substr(path_end));
  }
  return out;
}

}  // namespace

bool UrlsEquivalentForOrigin(std::string_view a, std::string_view b) {
  const std::optional<std::string> na = Normalized(a);
  const std::optional<std::string> nb = Normalized(b);
  if (!na || !nb) {
    return a == b;
  }
  return *na == *nb;
}

}  // namespace phi_client
