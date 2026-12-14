// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/secret_store.h"
#include <cstddef>
#include <ios>
#include <string>
#include <string_view>

#include <fstream>
#include <iterator>

namespace phi_client {

TokenStorage ChooseTokenStorage(bool keyring_available, bool on_fydeos) {
  if (on_fydeos) {
    return TokenStorage::kCryptohome;
  }
  return keyring_available ? TokenStorage::kKeyring : TokenStorage::kNone;
}

bool IsFydeOs(std::string_view lsb_release) {
  constexpr std::string_view kKeyPrefix = "CHROMEOS_RELEASE_";
  while (!lsb_release.empty()) {
    const size_t end = lsb_release.find('\n');
    const std::string_view line = end == std::string_view::npos
                                      ? lsb_release
                                      : lsb_release.substr(0, end);
    lsb_release = end == std::string_view::npos ? std::string_view()
                                                : lsb_release.substr(end + 1);
    if (line.substr(0, kKeyPrefix.size()) == kKeyPrefix &&
        line.find('=') != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

std::string ReadLsbRelease(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

}  // namespace phi_client
