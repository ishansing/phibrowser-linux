// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/archive_pages.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base/values.h"
#include "client/archive_pages_json.h"
#include "client/archive_restore.h"
#include "client/history_page_json.h"
#include "client/i18n.h"
#include "client/json_write.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

namespace {

// The framework's history statuses (phi_framework_api.h, OnHistoryReply),
// which the page already reads for Visits.
constexpr int kStatusOk = 0;
constexpr int kStatusInvalidProfile = 1;
constexpr int kStatusInvalidQuery = 2;
constexpr int kStatusInvalidCursor = 3;
constexpr int kStatusTooMany = 5;
constexpr int kStatusUnavailable = 6;

// Mac historyPage (HistoryTypes.swift:289): 1 to 150 records a page.
constexpr double kMaxLimit = 150;
// Mac keeps the last three snapshots (LocalArchiveProvider.swift:32).
constexpr size_t kSnapshots = 3;

// The members every message of the channel starts with.
base::DictValue Envelope(const char* type) {
  return base::DictValue()
      .Set("v", kHistoryPageProtocolVersion)
      .Set("type", type);
}

// The page's sub-page.
std::string SubpageMessage(bool archived) {
  return WriteJson(Envelope("history_subpage")
                       .Set("subpage", archived ? "archived" : "visits"));
}

// ---- Text as Mac compares it -------------------------------------------

// The base letter of U+00C0..U+00FF and U+0100..U+017F with its diacritic
// removed, lower case; '?' where the letter has none (AE, ETH, sharp s, OE,
// ...).
constexpr std::string_view kLatin1 =
    "aaaaaa?ceeeeiiii?nooooo?ouuuuy??aaaaaa?ceeeeiiii?nooooo?ouuuuy?y";
constexpr std::string_view kLatinExtendedA =
    "aaaaaaccccccccdd"
    "ddeeeeeeeeeegggg"
    "gggghhhhiiiiiiii"
    "ii??jjkk?lllllll"
    "lllnnnnnn???oooo"
    "oo??rrrrrrssssss"
    "ssttttttuuuuuuuu"
    "uuuuwwyyyzzzzzzs";
static_assert(kLatin1.size() == 0x40);
static_assert(kLatinExtendedA.size() == 0x80);

// Decodes UTF-8; a byte that does not start a sequence stands for itself.
std::u32string Decode(std::string_view text) {
  std::u32string out;
  for (size_t i = 0; i < text.size();) {
    const auto byte = static_cast<unsigned char>(text[i]);
    size_t length = 1;
    char32_t code = byte;
    if (byte >= 0xC0 && byte < 0xE0) {
      length = 2;
      code = byte & 0x1F;
    } else if (byte >= 0xE0 && byte < 0xF0) {
      length = 3;
      code = byte & 0x0F;
    } else if (byte >= 0xF0 && byte < 0xF8) {
      length = 4;
      code = byte & 0x07;
    }
    if (length > 1 && i + length <= text.size()) {
      for (size_t k = 1; k < length; ++k) {
        code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
      }
    } else {
      length = 1;
      code = byte;
    }
    out.push_back(code);
    i += length;
  }
  return out;
}

// An approximation of the folding of Mac's localizedStandardContains and
// localizedStandardCompare (case- and diacritic-insensitive): ASCII and the
// Latin-1 and Latin Extended-A letters lose case and accent, combining
// accents (U+0300..U+036F) are dropped; other characters stay as they are.
std::u32string Fold(std::string_view text) {
  std::u32string out;
  for (char32_t code : Decode(text)) {
    if (code >= 0x300 && code <= 0x36F) {
      continue;
    }
    if (code < 0x80) {
      code = static_cast<char32_t>(std::tolower(static_cast<int>(code)));
    } else if (code >= 0xC0 && code <= 0xFF) {
      const char base = kLatin1[code - 0xC0];
      if (base != '?') {
        code = static_cast<char32_t>(base);
      } else if (code <= 0xDE && code != 0xD7) {
        code += 0x20;  // AE, ETH and THORN to lower case.
      }
    } else if (code >= 0x100 && code <= 0x17F) {
      const char base = kLatinExtendedA[code - 0x100];
      if (base != '?') {
        code = static_cast<char32_t>(base);
      } else if (code == 0x132 || code == 0x14A || code == 0x152) {
        ++code;  // IJ, ENG and OE to lower case.
      }
    }
    out.push_back(code);
  }
  return out;
}

bool IsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

// Mac HistoryQuery.matches' keyword part (HistoryTypes.swift:149-152).
bool ContainsEveryWord(const std::u32string& haystack,
                       const std::vector<std::u32string>& words) {
  return std::all_of(words.begin(), words.end(),
                     [&haystack](const std::u32string& word) {
                       return haystack.find(word) != std::u32string::npos;
                     });
}

std::vector<std::u32string> Words(std::string_view keyword) {
  std::vector<std::u32string> words;
  size_t i = 0;
  while (i < keyword.size()) {
    while (i < keyword.size() && IsSpace(keyword[i])) {
      ++i;
    }
    size_t end = i;
    while (end < keyword.size() && !IsSpace(keyword[end])) {
      ++end;
    }
    if (end > i) {
      words.push_back(Fold(keyword.substr(i, end - i)));
    }
    i = end;
  }
  return words;
}

// Mac localizedStandardCompare: folded, digit runs by value.
bool NameLess(const std::string& a, const std::string& b) {
  const std::u32string x = Fold(a);
  const std::u32string y = Fold(b);
  const auto digit = [](char32_t c) { return c >= '0' && c <= '9'; };
  size_t i = 0;
  size_t j = 0;
  while (i < x.size() && j < y.size()) {
    if (digit(x[i]) && digit(y[j])) {
      size_t i_end = i;
      size_t j_end = j;
      while (i_end < x.size() && digit(x[i_end])) {
        ++i_end;
      }
      while (j_end < y.size() && digit(y[j_end])) {
        ++j_end;
      }
      size_t i_start = i;
      size_t j_start = j;
      while (i_start + 1 < i_end && x[i_start] == '0') {
        ++i_start;
      }
      while (j_start + 1 < j_end && y[j_start] == '0') {
        ++j_start;
      }
      const std::u32string left = x.substr(i_start, i_end - i_start);
      const std::u32string right = y.substr(j_start, j_end - j_start);
      if (left.size() != right.size()) {
        return left.size() < right.size();
      }
      if (left != right) {
        return left < right;
      }
      i = i_end;
      j = j_end;
      continue;
    }
    if (x[i] != y[j]) {
      return x[i] < y[j];
    }
    ++i;
    ++j;
  }
  if (x.size() - i != y.size() - j) {
    return x.size() - i < y.size() - j;
  }
  return a < b;
}

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return out;
}

// Mac HistoryQuery.normalizedHost (HistoryTypes.swift:120-132): "" for an
// empty input, nullopt for one that is not an exact http(s) host.
std::optional<std::string> NormalizedHost(std::string_view input) {
  while (!input.empty() && IsSpace(input.front())) {
    input.remove_prefix(1);
  }
  while (!input.empty() && IsSpace(input.back())) {
    input.remove_suffix(1);
  }
  if (input.empty()) {
    return std::string();
  }
  if (std::any_of(input.begin(), input.end(),
                  [](char c) { return IsSpace(c) || c == '*'; })) {
    return std::nullopt;
  }
  const std::string value = input.find("://") == std::string_view::npos
                                ? "https://" + std::string(input)
                                : std::string(input);
  const size_t scheme_end = value.find("://");
  const std::string scheme = Lower(value.substr(0, scheme_end));
  if (scheme != "http" && scheme != "https") {
    return std::nullopt;
  }
  std::string authority = value.substr(scheme_end + 3);
  authority = authority.substr(0, authority.find_first_of("/?#"));
  if (authority.find('@') != std::string::npos) {
    return std::nullopt;  // A user or a password.
  }
  std::string host;
  if (!authority.empty() && authority.front() == '[') {
    const size_t close = authority.find(']');
    if (close == std::string::npos) {
      return std::nullopt;
    }
    host = authority.substr(1, close - 1);
  } else {
    host = authority.substr(0, authority.find(':'));
  }
  host = Lower(host);
  while (!host.empty() && host.back() == '.') {
    host.pop_back();
  }
  if (host.empty()) {
    return std::nullopt;
  }
  return host;
}

// A member's host as the filter compares it: only a URL with a scheme.
std::optional<std::string> MemberHost(const std::string& url) {
  if (url.find("://") == std::string::npos) {
    return std::nullopt;
  }
  std::optional<std::string> host = NormalizedHost(url);
  if (host && host->empty()) {
    return std::nullopt;
  }
  return host;
}

// The cursor of `snapshot` at `offset`: "<snapshot>:<offset>".
std::string Cursor(int64_t snapshot, size_t offset) {
  return std::to_string(snapshot) + ":" + std::to_string(offset);
}

bool ReadCursor(std::string_view cursor, int64_t* snapshot, size_t* offset) {
  const size_t colon = cursor.find(':');
  if (colon == std::string_view::npos) {
    return false;
  }
  const std::string_view left = cursor.substr(0, colon);
  const std::string_view right = cursor.substr(colon + 1);
  const auto a =
      std::from_chars(left.data(), left.data() + left.size(), *snapshot);
  const auto b =
      std::from_chars(right.data(), right.data() + right.size(), *offset);
  return a.ec == std::errc() && a.ptr == left.data() + left.size() &&
         b.ec == std::errc() && b.ptr == right.data() + right.size();
}

// Mac spaceName (LocalArchiveProvider.swift:110-114).
std::string SpaceName(
    const TabArchiveRecord& record,
    const std::optional<std::map<std::string, std::string>>& spaces) {
  if (!spaces) {
    return record.source_space_name;
  }
  const auto live = spaces->find(record.source_space_id);
  return live != spaces->end() ? live->second
                               : i18n::Tf("history.archive.deletedSpaceName",
                                          {record.source_space_name});
}

// The name the page reads for `error` (ArchiveRestoreError; Mac
// HistoryFailure, HistoryTypes.swift:180-215).
const char* ErrorName(ArchiveRestoreError error) {
  switch (error) {
    case ArchiveRestoreError::kNone:
      return "none";
    case ArchiveRestoreError::kUnsafeUrl:
      return "unsafeURL";
    case ArchiveRestoreError::kMissingProfile:
      return "missingProfile";
    case ArchiveRestoreError::kUnavailable:
      return "unavailable";
    case ArchiveRestoreError::kArchiveSpaceMissing:
      return "archiveSpaceMissing";
  }
  return "unavailable";
}

// Sorted by name as Mac localizedStandardCompare, then by id.
void SortByName(std::vector<ArchiveSourceSpace>* spaces) {
  std::sort(spaces->begin(), spaces->end(),
            [](const ArchiveSourceSpace& a, const ArchiveSourceSpace& b) {
              return NameLess(a.name, b.name) ||
                     (!NameLess(b.name, a.name) && a.id < b.id);
            });
}

}  // namespace

ArchivePages::ArchivePages(ArchivePagesPort& port) : port_(port) {}

ArchivePages::~ArchivePages() = default;

void ArchivePages::AddPage(PageId page,
                           const std::string& profile_id,
                           bool incognito,
                           Post post,
                           Confirm confirm) {
  Page entry;
  entry.profile_id = profile_id;
  entry.incognito = incognito;
  entry.post = std::move(post);
  entry.confirm = std::move(confirm);
  entry.generation = ++next_generation_;
  pages_[page] = std::move(entry);
}

void ArchivePages::RemovePage(PageId page) {
  pages_.erase(page);
}

void ArchivePages::SetPageSubpage(PageId page, bool archived) {
  const auto it = pages_.find(page);
  if (it == pages_.end() || it->second.archived == archived) {
    return;
  }
  it->second.archived = archived;
  if (it->second.ready) {
    const Post post = it->second.post;
    post(SubpageMessage(archived));
  }
}

void ArchivePages::OnPageReady(PageId page) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  // A reloaded page forgets its queries.
  it->second.ready = true;
  it->second.generation = ++next_generation_;
  it->second.snapshots.clear();
  it->second.listed_store = 0;
  const Post post = it->second.post;
  post(SubpageMessage(it->second.archived));
}

void ArchivePages::OnPageMessage(PageId page, std::string_view json) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  const std::optional<ArchivePageRequest> request =
      ParseArchivePageRequest(json);
  if (!request) {
    return;
  }
  switch (request->kind) {
    case ArchivePageRequest::Kind::kQuery:
      Query(it->second, *request);
      return;
    case ArchivePageRequest::Kind::kDelete:
      Delete(it->second, *request);
      return;
    case ArchivePageRequest::Kind::kRestore:
      Restore(page, it->second, *request);
      return;
    case ArchivePageRequest::Kind::kConfirmDelete: {
      // An Incognito window's page deletes nothing: no question either.
      if (it->second.incognito || !it->second.confirm) {
        OnDeleteConfirmed(page, request->id, false);
        return;
      }
      // A copy: the question may answer at once and remove the page.
      const Confirm confirm = it->second.confirm;
      confirm(request->count, request->id);
      return;
    }
  }
}

void ArchivePages::OnDeleteConfirmed(PageId page,
                                     int64_t page_request,
                                     bool confirmed) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  const Post post = it->second.post;
  post(WriteJson(Envelope("archive_confirmed")
                     .Set("id", JsonNumber(page_request))
                     .Set("confirmed", confirmed)));
}

void ArchivePages::Delete(const Page& page, const ArchivePageRequest& request) {
  // Copied: the store's change reaches the pages from inside the delete, and
  // a post may remove the page.
  const Post post = page.post;
  const std::string profile_id = page.profile_id;
  const uint64_t listed_store = page.listed_store;
  const auto fail = [&post, &request](int status) {
    post(ArchiveDeletedJson(request.id, status, nullptr));
  };
  if (page.incognito) {
    fail(kStatusInvalidProfile);
    return;
  }
  // Mac LocalArchiveProvider.swift:38-39: too many, then a store that is no
  // longer the one the list is of.
  if (request.ids.size() > static_cast<size_t>(kMaxArchiveDeletion)) {
    fail(kStatusTooMany);
    return;
  }
  TabArchiveStore* store = port_.Store();
  if (!store || store->open_count() != listed_store) {
    fail(kStatusUnavailable);
    return;
  }
  const std::set<std::string> ids(request.ids.begin(), request.ids.end());
  const std::set<std::string> removed = store->Delete(ids, profile_id);
  // The store answers a failed write as "nothing removed": a record still
  // there means the request failed (Mac's store throws,
  // LocalStore+TabArchive.swift:60; nothing is half done).
  for (const TabArchiveRecord& record :
       store->List(profile_id, /*include_pending=*/true)) {
    if (ids.count(record.id) != 0) {
      fail(kStatusUnavailable);
      return;
    }
  }
  // Mac LocalArchiveProvider.swift:40-41.
  ArchiveDeletion deletion;
  for (const std::string& id : ids) {
    (removed.count(id) != 0 ? deletion.deleted : deletion.already_gone)
        .push_back(id);
  }
  post(ArchiveDeletedJson(request.id, kStatusOk, &deletion));
}

void ArchivePages::Restore(PageId id,
                           const Page& page,
                           const ArchivePageRequest& request) {
  // Copied: the answer may come at once, and a post may remove the page.
  const Post post = page.post;
  const int64_t request_id = request.id;
  if (page.incognito) {
    post(ArchiveRestoredJson(
        request_id, ErrorName(ArchiveRestoreError::kMissingProfile), {}));
    return;
  }
  // Only the page's own profile's records (Mac restores the records of the
  // page's profile, NativeHistoryModel.swift:583, LocalArchiveProvider.swift:
  // 50-51); none left: unavailable (TabArchiveCoordinator.swift:520).
  TabArchiveStore* store = port_.Store();
  std::set<std::string> own;
  if (store) {
    for (const TabArchiveRecord& record :
         store->List(page.profile_id, /*include_pending=*/true)) {
      own.insert(record.id);
    }
  }
  std::vector<std::string> ids;
  for (const std::string& record : request.ids) {
    if (own.count(record) != 0) {
      ids.push_back(record);
    }
  }
  if (ids.empty()) {
    post(ArchiveRestoredJson(request_id,
                             ErrorName(ArchiveRestoreError::kUnavailable), {}));
    return;
  }
  // The answer is the asking page's only: not after the page went, was
  // ready again or was replaced, nor after this channel went. The restore
  // itself still completes, as Mac's (it has no cancel).
  const std::weak_ptr<bool> alive = alive_;
  const uint64_t generation = page.generation;
  port_.Restore(
      ids, request.space,
      [this, alive, id, generation,
       request_id](const ArchiveRestoreResult& result) {
        if (alive.expired()) {
          return;
        }
        const auto it = pages_.find(id);
        if (it == pages_.end() || it->second.generation != generation) {
          return;
        }
        const Post answer = it->second.post;
        answer(ArchiveRestoredJson(
            request_id, ErrorName(result.error),
            std::vector<std::string>(result.restored.begin(),
                                     result.restored.end())));
      });
}

void ArchivePages::OnArchivesChanged() {
  const std::string message = WriteJson(Envelope("archive_changed"));
  // A post may remove pages: copy first.
  std::vector<Post> posts;
  for (const auto& [id, page] : pages_) {
    if (!page.incognito) {
      posts.push_back(page.post);
    }
  }
  for (const Post& post : posts) {
    post(message);
  }
}

void ArchivePages::Query(Page& page, const ArchivePageRequest& request) {
  // Copied: the post may remove the page.
  const Post post = page.post;
  const auto fail = [&post, &request](int status, bool bad_host) {
    post(ArchiveReplyJson(request.id, status, nullptr, bad_host));
  };
  if (page.incognito) {
    fail(kStatusInvalidProfile, false);
    return;
  }
  const std::optional<std::string> host = NormalizedHost(request.host);
  if (!host) {
    fail(kStatusInvalidQuery, true);
    return;
  }
  ArchiveResult result;
  const std::vector<ArchiveItem>* items = nullptr;
  int64_t snapshot = 0;
  size_t offset = 0;
  if (request.cursor.empty()) {
    if (!port_.Store()) {
      fail(kStatusUnavailable, false);
      return;
    }
    page.listed_store = port_.Store()->open_count();
    snapshot = ++next_snapshot_;
    page.snapshots.emplace_back(
        snapshot,
        Load(page, request, *host, &result.sources, &result.restore_spaces));
    while (page.snapshots.size() > kSnapshots) {
      page.snapshots.pop_front();
    }
    items = &page.snapshots.back().second;
  } else {
    if (!ReadCursor(request.cursor, &snapshot, &offset)) {
      fail(kStatusInvalidCursor, false);
      return;
    }
    for (const auto& [id, kept] : page.snapshots) {
      if (id == snapshot) {
        items = &kept;
      }
    }
    if (!items || offset > items->size()) {
      fail(kStatusInvalidCursor, false);
      return;
    }
  }
  const size_t limit =
      static_cast<size_t>(std::max(1.0, std::min(request.limit, kMaxLimit)));
  const size_t end = std::min(items->size(), offset + limit);
  result.items.assign(items->begin() + static_cast<std::ptrdiff_t>(offset),
                      items->begin() + static_cast<std::ptrdiff_t>(end));
  if (end < items->size()) {
    result.next_cursor = Cursor(snapshot, end);
  }
  post(ArchiveReplyJson(request.id, kStatusOk, &result, false));
}

std::vector<ArchiveItem> ArchivePages::Load(
    const Page& page,
    const ArchivePageRequest& request,
    const std::string& host,
    std::vector<ArchiveSourceSpace>* sources,
    std::vector<ArchiveSourceSpace>* restore_spaces) {
  TabArchiveStore* store = port_.Store();
  const std::vector<TabArchiveRecord> rows =
      store ? store->List(page.profile_id, /*include_pending=*/true)
            : std::vector<TabArchiveRecord>();
  const std::set<std::string> closing = port_.ClosingRecordIds();
  const std::optional<std::map<std::string, std::string>> spaces =
      port_.SpacesOf(page.profile_id);
  // The source Spaces of every record, pending ones included (LAP:65-72).
  std::set<std::string> seen;
  for (const TabArchiveRecord& record : rows) {
    if (seen.insert(record.source_space_id).second) {
      sources->push_back({record.source_space_id, SpaceName(record, spaces)});
    }
  }
  SortByName(sources);
  // The Spaces a record may go to (LocalArchiveProvider.swift:74-79).
  if (spaces) {
    for (const auto& [id, name] : *spaces) {
      restore_spaces->push_back({id, name});
    }
    SortByName(restore_spaces);
  }
  // LAP:88-99.
  const std::vector<std::u32string> words = Words(request.keyword);
  // The page's seconds, clamped before the cast (a double out of the
  // integer's range would be undefined behaviour).
  const auto to_ms = [](double seconds) {
    constexpr double kLimit = 9e15;
    return static_cast<int64_t>(std::clamp(seconds * 1000, -kLimit, kLimit));
  };
  const int64_t begin_ms = to_ms(request.begin);
  const int64_t end_ms = to_ms(request.end);
  std::vector<ArchiveItem> items;
  for (const TabArchiveRecord& record : rows) {
    if (closing.count(record.id) != 0 ||
        (!request.source.empty() && record.source_space_id != request.source) ||
        record.archived_at_ms >= end_ms ||
        (request.begin > 0 && record.archived_at_ms < begin_ms)) {
      continue;
    }
    const bool matches =
        std::any_of(record.members.begin(), record.members.end(),
                    [&](const TabArchiveRecord::Member& member) {
                      if (!host.empty() && MemberHost(member.url) != host) {
                        return false;
                      }
                      return ContainsEveryWord(
                          Fold(member.title + " " + member.url), words);
                    });
    if (!matches) {
      continue;
    }
    ArchiveItem item;
    item.id = record.id;
    item.time = static_cast<double>(record.archived_at_ms) / 1000.0;
    for (const TabArchiveRecord::Member& member : record.members) {
      item.members.push_back({member.title, member.url});
    }
    item.space_id = record.source_space_id;
    item.space_name = SpaceName(record, spaces);
    item.space_available = spaces && spaces->count(record.source_space_id) != 0;
    item.layout = record.split_layout;
    items.push_back(std::move(item));
  }
  return items;
}

}  // namespace phi_client
