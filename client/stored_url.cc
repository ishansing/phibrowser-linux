// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/stored_url.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace phi_client {

namespace {

// DC crates/phi-core/src/url_input.rs Component, the three this copy needs.
enum class Component { kPath, kFirstPath, kQuery };

bool IsAsciiAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsAsciiDigit(char c) {
  return c >= '0' && c <= '9';
}

bool IsHexDigit(char c) {
  return IsAsciiDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// url_input.rs allowed, :49-63.
bool Allowed(char c, Component component) {
  if (IsAsciiAlpha(c) || IsAsciiDigit(c) ||
      std::string_view("-._~!$&'()*+,;=").find(c) != std::string_view::npos) {
    return true;
  }
  switch (component) {
    case Component::kPath:
      return c == ':' || c == '@' || c == '/';
    case Component::kFirstPath:
      return c == '@' || c == '/';
    case Component::kQuery:
      return c == ':' || c == '@' || c == '/' || c == '?';
  }
  return false;
}

// url_input.rs valid, :65-79, with escapes: a "%" needs two hex digits.
bool Valid(std::string_view value, Component component) {
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '%') {
      if (i + 2 >= value.size() || !IsHexDigit(value[i + 1]) ||
          !IsHexDigit(value[i + 2])) {
        return false;
      }
      i += 2;
    } else if (!Allowed(value[i], component)) {
      return false;
    }
  }
  return true;
}

// url_input.rs encode, :81-94: every byte not allowed as upper-case %HH,
// "%" included.
std::string Encode(std::string_view value, Component component) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(value.size());
  for (const char c : value) {
    if (Allowed(c, component)) {
      out.push_back(c);
    } else {
      const auto byte = static_cast<unsigned char>(c);
      out.push_back('%');
      out.push_back(kHex[byte >> 4]);
      out.push_back(kHex[byte & 15]);
    }
  }
  return out;
}

// url_input.rs encoded, :96-103: the whole component when one byte is
// refused, its existing escapes included.
std::string Encoded(std::string_view value, Component component) {
  return Valid(value, component) ? std::string(value)
                                 : Encode(value, component);
}

}  // namespace

std::string StoredUrlForm(std::string_view url) {
  // The scheme, url_input.rs:200-223: up to the first ":" that comes before
  // any of "/?#[]@"; a bad scheme makes the core refuse the text.
  std::string_view rest = url;
  size_t prefix_end = 0;
  for (size_t i = 0; i < url.size(); ++i) {
    const char c = url[i];
    if (c == ':') {
      const std::string_view scheme = url.substr(0, i);
      if (!scheme.empty()) {
        if (!IsAsciiAlpha(scheme.front())) {
          return std::string(url);
        }
        for (const char s : scheme) {
          if (!IsAsciiAlpha(s) && !IsAsciiDigit(s) &&
              std::string_view("+-.").find(s) == std::string_view::npos) {
            return std::string(url);
          }
        }
      }
      prefix_end = i + 1;
      break;
    }
    if (std::string_view("/?#[]@").find(c) != std::string_view::npos) {
      break;
    }
  }
  rest = url.substr(prefix_end);
  // The authority, :226-271, copied unchanged (see the header).
  if (rest.substr(0, 2) == "//") {
    const size_t end = rest.find_first_of("/?#", 2);
    prefix_end += end == std::string_view::npos ? rest.size() : end;
    rest = url.substr(prefix_end);
  }
  // Fragment at the first "#", query at the first "?" before it,
  // :272-277.
  std::string_view path_query = rest;
  std::string_view fragment;
  bool has_fragment = false;
  if (const size_t hash = rest.find('#'); hash != std::string_view::npos) {
    path_query = rest.substr(0, hash);
    fragment = rest.substr(hash + 1);
    has_fragment = true;
  }
  std::string_view path = path_query;
  std::string_view query;
  bool has_query = false;
  if (const size_t mark = path_query.find('?');
      mark != std::string_view::npos) {
    path = path_query.substr(0, mark);
    query = path_query.substr(mark + 1);
    has_query = true;
  }
  std::string out(url.substr(0, prefix_end));
  // :278-284: the path's first segment has its own set.
  if (Valid(path, Component::kPath)) {
    out.append(path);
  } else {
    const size_t first_end = path.find('/');
    const size_t split =
        first_end == std::string_view::npos ? path.size() : first_end;
    out += Encode(path.substr(0, split), Component::kFirstPath);
    out += Encode(path.substr(split), Component::kPath);
  }
  // :285-286: query and fragment use the query set.
  if (has_query) {
    out += '?';
    out += Encoded(query, Component::kQuery);
  }
  if (has_fragment) {
    out += '#';
    out += Encoded(fragment, Component::kQuery);
  }
  return out;
}

bool SameStoredUrl(std::string_view a, std::string_view b) {
  return StoredUrlForm(a) == StoredUrlForm(b);
}

}  // namespace phi_client
