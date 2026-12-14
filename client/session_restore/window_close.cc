// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/session_restore/window_close.h"

#include "client/session_restore/lazy_restore.h"

#include <sys/random.h>
#include <sys/types.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace phi_client::session_restore {

std::string NewWindowCloseId() {
  std::array<uint8_t, 16> bytes = {};
  size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t got = getrandom(bytes.data() + done, bytes.size() - done, 0);
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got <= 0) {
      return std::string();
    }
    done += static_cast<size_t>(got);
  }
  // RFC 4122 version 4, variant 1.
  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string id;
  id.reserve(36);
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      id.push_back('-');
    }
    id.push_back(kHex[bytes[i] >> 4]);
    id.push_back(kHex[bytes[i] & 0x0f]);
  }
  return id;
}

bool DiscardsWindowCloseMember(const std::string& window_close_id,
                               const std::string& restored_space,
                               const std::string& profile_id,
                               const std::vector<SpaceCandidate>& known) {
  if (window_close_id.empty() || restored_space.empty()) {
    return false;
  }
  const auto space = std::find_if(
      known.begin(), known.end(),
      [&](const SpaceCandidate& c) { return c.space_id == restored_space; });
  if (space == known.end() || !space->is_switch_target) {
    return true;  // Deleted since, or an agent's or an Incognito Space.
  }
  return !profile_id.empty() && space->profile_id != profile_id;
}

}  // namespace phi_client::session_restore
