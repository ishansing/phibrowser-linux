// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/history_route.h"

#include <cctype>
#include <cstddef>
#include <string_view>

namespace phi_client {

namespace {

bool EqualsIgnoringCase(std::string_view text, std::string_view lower) {
  if (text.size() != lower.size()) {
    return false;
  }
  for (size_t i = 0; i < text.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(text[i])) != lower[i]) {
      return false;
    }
  }
  return true;
}

// The host and the path (without a query or a fragment) of a "chrome://"
// address whose authority is the host alone; false for any other text. White
// space around the text is dropped (Mac HistoryRoute.swift:23-25). A user, a
// password or a port (an '@' or a ':' in the authority) is not Mac's History
// route; the downloads route is read the same way.
bool ChromeHostAndPath(std::string_view url,
                       std::string_view* host,
                       std::string_view* path) {
  constexpr std::string_view kSpace = " \t\n\r\f\v";
  const size_t first = url.find_first_not_of(kSpace);
  if (first == std::string_view::npos) {
    return false;
  }
  url = url.substr(first, url.find_last_not_of(kSpace) - first + 1);
  constexpr std::string_view kScheme = "chrome://";
  if (url.size() < kScheme.size() ||
      !EqualsIgnoringCase(url.substr(0, kScheme.size()), kScheme)) {
    return false;
  }
  url.remove_prefix(kScheme.size());
  const size_t authority_end = url.find_first_of("/?#");
  *host = url.substr(0, authority_end);
  if (host->find_first_of("@:") != std::string_view::npos) {
    return false;
  }
  if (authority_end == std::string_view::npos) {
    *path = std::string_view();
    return true;
  }
  url.remove_prefix(authority_end);
  *path = url.substr(0, url.find_first_of("?#"));
  return true;
}

}  // namespace

HistoryRoute HistoryRouteOf(std::string_view url) {
  std::string_view host;
  std::string_view path;
  if (!ChromeHostAndPath(url, &host, &path) ||
      !EqualsIgnoringCase(host, "history")) {
    return HistoryRoute::kNone;
  }
  return path == "/archived" ? HistoryRoute::kArchived : HistoryRoute::kVisits;
}

bool IsDownloadsRoute(std::string_view url) {
  std::string_view host;
  std::string_view path;
  return ChromeHostAndPath(url, &host, &path) &&
         EqualsIgnoringCase(host, "downloads");
}

}  // namespace phi_client
