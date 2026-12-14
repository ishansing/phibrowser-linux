// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ARCHIVE_PAGES_JSON_H_
#define CLIENT_ARCHIVE_PAGES_JSON_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The JSON half of the Archived Tabs channel (client/archive_pages.h).
// Declared here, written in client/store/archive_pages_json.cc, which is
// compiled with the core's JSON reader. The messages carry the History
// page's version (kHistoryPageProtocolVersion).

// One message of the page: an archive_query, an archive_delete, an
// archive_confirm_delete or an archive_restore. A query's times in seconds
// since 1970; `begin` 0 is no lower bound (Mac "All Dates" has none for
// archives, HistoryTypes.swift: 104).
struct ArchivePageRequest {
  enum class Kind { kQuery, kDelete, kConfirmDelete, kRestore };
  Kind kind = Kind::kQuery;
  int64_t id = 0;  // the page's own request id, above 0
  std::string keyword;
  std::string host;  // as the page sent it; normalized again here
  double begin = 0;
  double end = 0;
  std::string source;  // "" for All, else a source Space id
  std::string cursor;  // "" for the first page
  double limit = 0;
  // kDelete, kRestore: the record ids, at least one.
  std::vector<std::string> ids;
  int count = 0;      // kConfirmDelete: 1 to kMaxArchiveDeletion
  std::string space;  // kRestore: the target Space id, not empty
};

// The most records one delete holds (Mac LocalArchiveProvider.swift:38).
inline constexpr int kMaxArchiveDeletion = 500;

// The request `json` is, or nullopt when it is not one: not an object of
// this version, another type, a member missing or of another kind, an id
// that is not a whole number above 0, an empty id list, a count outside 1 to
// kMaxArchiveDeletion, a restore with no target Space. A delete of more ids
// is read: it is answered "too many", not dropped.
std::optional<ArchivePageRequest> ParseArchivePageRequest(
    std::string_view json);

// One record as the page shows it (Mac ArchivedHistoryTab,
// HistoryTypes.swift:35-51).
struct ArchiveItem {
  struct Member {
    std::string title;
    std::string url;
  };
  std::string id;
  double time = 0;  // the archive time, seconds since 1970
  std::vector<Member> members;
  std::string space_id;
  std::string space_name;
  bool space_available = false;
  std::string layout;  // "" for one page, "vertical", "horizontal"
};

// One entry of the source filter (Mac ArchiveSpace).
struct ArchiveSourceSpace {
  std::string id;
  std::string name;
};

// A page of results.
struct ArchiveResult {
  std::vector<ArchiveItem> items;
  std::string next_cursor;  // "" when there is no next page
  std::vector<ArchiveSourceSpace> sources;
  // The profile's Spaces a record may be restored to, sorted by name (Mac
  // LocalArchiveProvider.restoreSpaces, LocalArchiveProvider.swift:74-79).
  std::vector<ArchiveSourceSpace> restore_spaces;
};

// The archive_reply to request `id`: `result` null when it failed;
// `bad_host` adds "reason":"host".
std::string ArchiveReplyJson(int64_t id,
                             int status,
                             const ArchiveResult* result,
                             bool bad_host);

// What a delete did, by record id.
struct ArchiveDeletion {
  std::vector<std::string> deleted;
  std::vector<std::string> already_gone;
  std::vector<std::string> failed;
};

// The archive_deleted to request `id`: `result` null when the request failed.
std::string ArchiveDeletedJson(int64_t id,
                               int status,
                               const ArchiveDeletion* result);

// The archive_restored to request `id`: `error` "none" or why the request
// failed (ArchiveRestoreError's name), `restored` the record ids restored.
std::string ArchiveRestoredJson(int64_t id,
                                std::string_view error,
                                const std::vector<std::string>& restored);

}  // namespace phi_client

#endif  // CLIENT_ARCHIVE_PAGES_JSON_H_
