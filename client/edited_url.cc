// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/edited_url.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

namespace {

// Foundation's .whitespacesAndNewlines (url_input.rs:33-37), in UTF-8:
// U+0009-000D, U+0020, U+0085, U+00A0, U+1680, U+2000-200B, U+2028, U+2029,
// U+202F, U+205F and U+3000.
constexpr auto kSpaces = std::to_array<std::string_view>(
    {"\t",           "\n",           "\v",
     "\f",           "\r",           " ",
     "\xC2\x85",     "\xC2\xA0",     "\xE1\x9A\x80",
     "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82",
     "\xE2\x80\x83", "\xE2\x80\x84", "\xE2\x80\x85",
     "\xE2\x80\x86", "\xE2\x80\x87", "\xE2\x80\x88",
     "\xE2\x80\x89", "\xE2\x80\x8A", "\xE2\x80\x8B",
     "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF",
     "\xE2\x81\x9F", "\xE3\x80\x80"});

std::string_view Trimmed(std::string_view text) {
  for (bool cut = true; cut;) {
    cut = false;
    for (const std::string_view space : kSpaces) {
      if (text.starts_with(space)) {
        text.remove_prefix(space.size());
        cut = true;
      }
      if (text.ends_with(space)) {
        text.remove_suffix(space.size());
        cut = true;
      }
    }
  }
  return text;
}

bool IsAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsDigit(char c) {
  return c >= '0' && c <= '9';
}

bool IsHexDigit(char c) {
  return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool IsSchemeChar(char c) {
  return IsAlpha(c) || IsDigit(c) || c == '+' || c == '-' || c == '.';
}

// Unreserved and sub-delims (url_input.rs:49-57).
bool IsNameChar(char c) {
  return IsAlpha(c) || IsDigit(c) ||
         std::string_view("-._~!$&'()*+,;=").find(c) != std::string_view::npos;
}

// The core's scheme (url_input.rs:202-223): what is before the first ':' that
// comes ahead of any of /?#[]@, empty or ALPHA *( ALPHA / DIGIT / "+-." ).
bool HasScheme(std::string_view text) {
  const size_t end = text.find_first_of(":/?#[]@");
  if (end == std::string_view::npos || text[end] != ':') {
    return false;
  }
  const std::string_view scheme = text.substr(0, end);
  return scheme.empty() ||
         (IsAlpha(scheme[0]) && std::ranges::all_of(scheme, IsSchemeChar));
}

// An ASCII host name: name characters and %HH (url_input.rs:63-79).
bool IsAsciiName(std::string_view host) {
  for (size_t i = 0; i < host.size(); ++i) {
    if (host[i] == '%') {
      if (i + 2 >= host.size() || !IsHexDigit(host[i + 1]) ||
          !IsHexDigit(host[i + 2])) {
        return false;
      }
      i += 2;
    } else if (!IsNameChar(host[i])) {
      return false;
    }
  }
  return true;
}

// Whether the core can read "https://" + `text`, which fails only in the
// authority (url_input.rs:226-271). A host with a byte beyond ASCII is left to
// the core: it takes IDNA to tell, which the client does not have.
bool HasReadableAuthority(std::string_view text) {
  std::string_view authority = text.substr(0, text.find_first_of("/?#"));
  // The userinfo, up to the last '@', is never refused.
  if (const size_t at = authority.rfind('@'); at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  const size_t close =
      authority.starts_with('[') ? authority.find(']') : std::string_view::npos;
  std::string_view port;
  if (close != std::string_view::npos) {
    // [address] or [address%zone]; a zone is never refused (:105-120).
    std::string_view address = authority.substr(1, close - 1);
    address = address.substr(0, address.find('%'));
    if (!std::ranges::all_of(
            address, [](char c) { return IsNameChar(c) || c == ':'; })) {
      return false;
    }
    port = authority.substr(close + 1);
    if (!port.empty()) {
      if (port.front() != ':') {
        return false;
      }
      port.remove_prefix(1);
    }
  } else {
    const size_t colon = authority.find(':');
    if (colon != std::string_view::npos) {
      port = authority.substr(colon + 1);
    }
    const std::string_view host = authority.substr(0, colon);
    const bool ascii = std::ranges::all_of(
        host, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    if (ascii && !IsAsciiName(host)) {
      return false;
    }
  }
  return std::ranges::all_of(port, IsDigit);
}

}  // namespace

std::optional<std::string> NormalizeEditedUrl(std::string_view typed) {
  typed = Trimmed(typed);
  if (typed.empty()) {
    return std::nullopt;
  }
  // A blank or a control character inside: refused here. A Linux choice, not
  // Mac's rule: Mac stores such a text percent-encoded.
  for (const char c : typed) {
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7f) {
      return std::nullopt;
    }
  }
  if (HasScheme(typed)) {
    return std::string(typed);
  }
  if (!HasReadableAuthority(typed)) {
    return std::nullopt;
  }
  return "https://" + std::string(typed);
}

std::string ForFrameworkUrl(std::string_view url) {
  constexpr std::string_view kPhi = "phi://";
  if (url.size() < kPhi.size()) {
    return std::string(url);
  }
  for (size_t i = 0; i < kPhi.size(); ++i) {
    char c = url[i];
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
    if (c != kPhi[i]) {
      return std::string(url);
    }
  }
  return "chrome://" + std::string(url.substr(kPhi.size()));
}

}  // namespace phi_client
