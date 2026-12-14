// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_HISTORY_PAGE_JSON_H_
#define CLIENT_HISTORY_PAGE_JSON_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The JSON half of the History page's channel (client/history_page.h).
// Declared here, written in client/store/history_page_json.cc, which is
// compiled with the core's JSON reader (the rest of the client has none).

// The version every message of the channel carries ("v").
inline constexpr int kHistoryPageProtocolVersion = 1;

// How many visits around one visit a page of "Visits Around This" holds
// (Mac ChromiumHistoryProvider.swift:28 contextLimit).
inline constexpr int kHistoryContextLimit = 20;

// The most visit ids one delete or existing check takes (phi_framework_api.h
// DeleteHistoryVisits; Mac's selection limit, NativeHistoryModel.swift:384-
// 413).
inline constexpr int kHistoryMaxIds = 500;

// ClearHistoryData's last period, all time (phi_framework_api.h; the first,
// last hour, is 0).
inline constexpr int kHistoryLastClearPeriod = 4;

// The most pages one open in new tabs takes (Mac NativeHistoryModel.swift:
// 539).
inline constexpr int kHistoryMaxOpenPages = 50;

// A visit to open in a new tab: its address and the title its tab shows.
struct HistoryOpenPage {
  std::string url;
  std::string title;
};

// One request of the page: a history_query (kind visits, groups or
// groupVisits), a history_around (kind context), a history_delete (kind
// delete), a history_existing (kind existing), a history_confirm_delete
// (kind confirm), a history_clear (kind clear), a history_open_here (kind
// openHere), a history_open_tabs (kind openTabs) or a history_open_window
// (kind openWindow). A query's numbers are as
// the page sent them; the framework checks their ranges
// (phi_framework_api.h, QueryHistory).
struct HistoryPageRequest {
  int64_t id = 0;  // the page's own request id, above 0
  std::string kind;
  std::string keyword;
  std::string host;  // as typed; the caller puts the framework's exact host
  double begin = 0;
  double end = 0;
  std::vector<double> day_starts;  // groups and groupVisits
  std::string group_id;            // groupVisits
  std::string anchor;              // context
  bool older = false;              // context
  std::string cursor;
  double limit = 0;
  std::vector<std::string> ids;        // delete and existing: 1 to 500 ids
  int count = 0;                       // confirm: 1 to 500
  int period = 0;                      // clear: 0 to 4
  bool include_site_data = false;      // clear
  std::string url;                     // openHere
  std::vector<HistoryOpenPage> pages;  // openTabs: at least one
  std::vector<std::string> urls;       // openWindow: at least one
};

// The request `json` (a message of the page) is, or nullopt when it is not
// one: not an object of this version, another type, a field missing or of
// another type, an id that is not a whole number above 0.
std::optional<HistoryPageRequest> ParseHistoryPageRequest(
    std::string_view json);

// The framework's query_json for `request`, with `host` as its host.
std::string HistoryQueryJson(const HistoryPageRequest& request,
                             const std::string& host);

// The JSON array of `ids`, DeleteHistoryVisits' and ExistingHistoryVisits'
// visit_ids_json.
std::string HistoryVisitIdsJson(const std::vector<std::string>& ids);

// Whether `text` is one JSON object (a reply payload the page can read).
bool IsHistoryPayloadObject(std::string_view text);

}  // namespace phi_client

#endif  // CLIENT_HISTORY_PAGE_JSON_H_
