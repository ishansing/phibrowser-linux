// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DOWNLOADS_PAGE_JSON_H_
#define CLIENT_DOWNLOADS_PAGE_JSON_H_

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "client/downloads_page.h"

namespace phi_client {

// The JSON half of the downloads page's channel (client/downloads_page.h).
// Declared here, written in client/store/downloads_page_json.cc, which is
// compiled with the core's JSON reader (the rest of the client has none).

// The version every message of the channel carries ("v").
inline constexpr int kDownloadsPageProtocolVersion = 1;

// One message of the page: a downloads_query or a downloads_action.
struct DownloadsPageMessage {
  enum class Type { kQuery, kAction };
  Type type = Type::kQuery;
  int64_t request = 0;                   // query: the page's own, above 0
  std::vector<std::string> profile_ids;  // query
  std::string profile_id;                // action
  std::string guid;                      // action
  std::string action;                    // action: one of rule 60's verbs
};

// The message `json` is, or nullopt when it is not one: not an object of
// this version, another type, a member missing or of another kind, a
// request that is not a whole number above 0, a profile id that is not a
// string, an action with an empty profile id or guid or an unknown verb.
std::optional<DownloadsPageMessage> ParseDownloadsPageMessage(
    std::string_view json);

// The JSON array of `ids` (QueryProfileDownloads' argument).
std::string ProfileIdsJson(const std::vector<std::string>& ids);

// The downloads_profiles message for `profiles`.
std::string DownloadsProfilesMessage(
    const std::vector<DownloadsProfile>& profiles);

// The target paths of the items of `items_json` that are complete and can be
// shown in their folder (canShowInFolder and not fileExternallyRemoved): the
// files Mac checks on disk (DownloadsManager.swift:426). None when
// `items_json` is not an array.
std::vector<std::string> CompletedFilePaths(std::string_view items_json);

// The downloads_reply message answering the page's `request`: the items of
// `items_json`, each complete one whose target path is in `missing` with
// canShowInFolder and canOpenDownload false, and the ids of `failed_json`.
// When either is not a JSON array (of objects, of strings), the reply has no
// items and every id of `asked` failed.
std::string DownloadsReplyMessage(int64_t request,
                                  std::string_view items_json,
                                  std::string_view failed_json,
                                  const std::set<std::string>& missing,
                                  const std::vector<std::string>& asked);

// The downloads_event message, or nullopt when `event` is no kPhiDownload...
// constant or, for an event other than removed and destroyed, `item_json` is
// no JSON object. The item is null for removed and destroyed.
std::optional<std::string> DownloadsEventMessage(std::string_view profile_id,
                                                 std::string_view guid,
                                                 int32_t event,
                                                 std::string_view item_json);

}  // namespace phi_client

#endif  // CLIENT_DOWNLOADS_PAGE_JSON_H_
