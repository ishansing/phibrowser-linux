// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TRIM_H_
#define CLIENT_TRIM_H_

#include <string>

namespace phi_client {

// White space cut from both ends, nothing else (Mac's name rules: Space
// names and the rename dialog).
inline std::string TrimSpaces(const std::string& text) {
  const char* const kSpace = " \t\n\r\f\v";
  const size_t first = text.find_first_not_of(kSpace);
  if (first == std::string::npos) {
    return std::string();
  }
  return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

}  // namespace phi_client

#endif  // CLIENT_TRIM_H_
