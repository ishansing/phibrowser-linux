// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CONTENT_BLOCKING_STATE_H_
#define CLIENT_CONTENT_BLOCKING_STATE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// One filter list as the framework reports it.
struct ContentBlockingList {
  std::string id;
  // ads | trackers | cookies | regional | phi | custom.
  std::string category;
  std::string name;  // The user's name of a custom list, "" for the others.
  bool custom = false;
  std::string source_url;  // A custom list's address, "" for typed rules.
  // A catalog list's home page and licence text, "" for none.
  std::string homepage;
  std::string license;
  // The list's own tick, whatever the three switches say.
  bool checked = false;
  bool available = false;  // Its text is on disk.
  bool downloading = false;
  int64_t downloaded_bytes = 0;
  int64_t total_bytes = -1;  // -1: the server gave no size.
  std::string last_error;    // The last download's failure, "" for none.
  // When it was downloaded (typed rules: added), ms since 1970; 0: never.
  int64_t fetched_at_ms = 0;

  bool operator==(const ContentBlockingList&) const = default;
};

// A profile's content blocking state.
struct ContentBlockingState {
  enum class Status {
    kActive,
    kBuilding,
    kDegraded,
    kDisabled,
    kNoLists,  // A switch is on and none of its lists is on disk.
  };

  bool block_ads = false;
  bool block_cookie_banners = false;
  bool block_trackers = false;
  Status status = Status::kDisabled;
  std::string status_detail;
  int64_t generation_id = 0;  // The published rule set, 0 for none.
  std::vector<std::string> site_exceptions;
  std::vector<ContentBlockingList> lists;

  bool operator==(const ContentBlockingState&) const = default;
};

// The state in `json`, RequestContentBlockingSettings' reply payload
// (phi_framework_api.h). A missing member, or one of another type, is its
// default, an unknown status is kDisabled (Mac ContentBlockingSettings.swift,
// projected) and a list without an id is left out (Windows
// phi_content_blocking.cc:129-132). nullopt when `json` is not a JSON object.
std::optional<ContentBlockingState> ParseContentBlockingState(
    std::string_view json);

}  // namespace phi_client

#endif  // CLIENT_CONTENT_BLOCKING_STATE_H_
