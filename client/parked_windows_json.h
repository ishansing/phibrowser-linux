// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PARKED_WINDOWS_JSON_H_
#define CLIENT_PARKED_WINDOWS_JSON_H_

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace phi_client {

// Every window id of a park receipt's `parked` list
// (phi_framework_api.h OnSessionRestoreSettled / OnColdStartParkedWindows:
// [{"profile":"Default","windowIds":[3,7]}, ...]), across its profiles.
// None when `json` is null or not such a list; a row or an id of another
// shape is left out. An empty list is a real answer: nothing is parked.
std::optional<std::set<int64_t>> ParkedWindowIds(const char* json);

// One parked window of a receipt with the profile of its row.
struct ParkedWindow {
  std::string profile;
  int64_t window_id = 0;
};
// Every window of a receipt's `parked` list with its row's profile, in the
// list's order. None as for ParkedWindowIds; a row without a profile name,
// and an id of another shape, are left out.
std::optional<std::vector<ParkedWindow>> ParkedWindowsByProfile(
    const char* json);

}  // namespace phi_client

#endif  // CLIENT_PARKED_WINDOWS_JSON_H_
