// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/archive_restore.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/values.h"
#include "client/auto_archive.h"
#include "client/json_write.h"
#include "client/restore_answer.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

namespace {

// Mac TabArchiveRecord.paneFractions (TabArchiveRecord.swift:37-41): the
// stored fractions, else [ratio, 1 - ratio] with 0.5 for a missing ratio.
std::vector<double> PaneFractions(const TabArchiveRecord& record) {
  if (!record.split_fractions.empty()) {
    return record.split_fractions;
  }
  const double ratio = record.split_ratio.value_or(0.5);
  return {ratio, 1 - ratio};
}

std::string Lower(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// Mac historyURLIsSafe (HistoryTypes.swift:299-302): a file address, or an
// http / https one with a host. A scheme is a letter followed by letters,
// digits, "+", "-" or "." (what Foundation's URL parses as one).
bool IsRestorableUrl(const std::string& url) {
  const size_t colon = url.find(':');
  if (colon == std::string::npos || colon == 0) {
    return false;
  }
  for (size_t i = 0; i < colon; ++i) {
    const char c = url[i];
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool other =
        (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    if (!letter && (i == 0 || !other)) {
      return false;
    }
  }
  const std::string scheme = Lower(url.substr(0, colon));
  if (scheme == "file") {
    return true;
  }
  if (scheme != "http" && scheme != "https") {
    return false;
  }
  const std::string_view rest = std::string_view(url).substr(colon + 1);
  if (rest.substr(0, 2) != "//") {
    return false;
  }
  std::string_view authority = rest.substr(2);
  authority = authority.substr(0, authority.find_first_of("/?#"));
  const size_t at = authority.rfind('@');
  if (at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  const std::string_view host =
      !authority.empty() && authority.front() == '['
          ? authority.substr(0, authority.find(']') + 1)
          : authority.substr(0, authority.find(':'));
  return !host.empty();
}

// One RestoreTabs batch (TAC:533-546) and the keys of each record.
struct Batch {
  std::string order;
  std::string splits;
  std::vector<std::vector<std::string>> keys_by_record;
};

// Record r's member m is "r:m" (never all digits, which the framework takes
// for Clear All Tabs' Undo entries); each member {"key","url","title"} in
// record and slot order; a record of two or more members adds a split with
// its layout and pane fractions. With `anchor` (new tabs at the top,
// TAC:543-545) the first normal tab follows the pages, so they land before
// it; else they land at the end.
Batch BuildBatch(const std::vector<TabArchiveRecord>& records, int32_t anchor) {
  Batch batch;
  base::ListValue order;
  base::ListValue splits;
  for (size_t r = 0; r < records.size(); ++r) {
    std::vector<std::string> keys;
    for (size_t m = 0; m < records[r].members.size(); ++m) {
      const std::string key = std::to_string(r) + ":" + std::to_string(m);
      order.Append(base::DictValue()
                       .Set("key", key)
                       .Set("url", records[r].members[m].url)
                       .Set("title", records[r].members[m].title));
      keys.push_back(key);
    }
    if (keys.size() > 1) {
      base::ListValue key_list;
      for (const std::string& key : keys) {
        key_list.Append(key);
      }
      base::ListValue fractions;
      for (const double fraction : PaneFractions(records[r])) {
        fractions.Append(fraction);
      }
      splits.Append(base::DictValue()
                        .Set("keys", std::move(key_list))
                        .Set("layout", records[r].split_layout)
                        .Set("fractions", std::move(fractions)));
    }
    batch.keys_by_record.push_back(std::move(keys));
  }
  if (anchor != 0) {
    order.Append(base::DictValue().Set("tabId", anchor));
  }
  batch.order = WriteJson(order);
  batch.splits = WriteJson(splits);
  return batch;
}

// A record's tabs landed (TAC:552-555): each is in the strip, and the tabs
// of a split are exactly the panes of one split, in this order.
bool Landed(const std::optional<AutoArchiveWindow>& live,
            const std::vector<int32_t>& tabs) {
  if (!live || tabs.empty()) {
    return false;
  }
  for (const int32_t tab : tabs) {
    if (std::none_of(live->tabs.begin(), live->tabs.end(),
                     [tab](const AutoArchiveTab& t) { return t.id == tab; })) {
      return false;
    }
  }
  return tabs.size() == 1 ||
         std::any_of(live->splits.begin(), live->splits.end(),
                     [&tabs](const AutoArchiveSplit& split) {
                       return split.tabs == tabs;
                     });
}

}  // namespace

ArchiveRestore::ArchiveRestore(ArchiveRestorePort& port) : port_(port) {}

ArchiveRestore::~ArchiveRestore() {
  *alive_ = false;
}

void ArchiveRestore::Restore(const std::vector<std::string>& ids,
                             const std::string& target_space_id,
                             Done done) {
  if (stopped_) {
    return;
  }
  const auto fail = [&done](ArchiveRestoreError error) { done({error, {}}); };
  // LAP:52 (the store is still the account's).
  TabArchiveStore* store = port_.Store();
  if (!store) {
    fail(ArchiveRestoreError::kUnavailable);
    return;
  }
  // TAC:517-519: each id's record, pending or not, in the order asked; an
  // id with no record is skipped.
  std::map<std::string, TabArchiveRecord> by_id;
  for (TabArchiveRecord& record : store->List("", true)) {
    by_id[record.id] = std::move(record);
  }
  Request request;
  request.space_id = target_space_id;
  for (const std::string& id : ids) {
    const auto it = by_id.find(id);
    if (it != by_id.end()) {
      request.records.push_back(it->second);
      by_id.erase(it);
    }
  }
  // LAP:49: every address can be opened.
  for (const TabArchiveRecord& record : request.records) {
    for (const TabArchiveRecord::Member& member : record.members) {
      if (!IsRestorableUrl(member.url)) {
        fail(ArchiveRestoreError::kUnsafeUrl);
        return;
      }
    }
  }
  // TAC:520: no record at all.
  if (request.records.empty()) {
    fail(ArchiveRestoreError::kUnavailable);
    return;
  }
  // LAP:50-51: one profile, and it is loaded.
  request.profile_id = request.records.front().source_profile_id;
  for (const TabArchiveRecord& record : request.records) {
    if (record.source_profile_id != request.profile_id) {
      fail(ArchiveRestoreError::kMissingProfile);
      return;
    }
  }
  if (!port_.ProfileLoaded(request.profile_id)) {
    fail(ArchiveRestoreError::kMissingProfile);
    return;
  }
  // TAC:512-515: ids another request is restoring, or whose archive close
  // is in flight, are left out; nothing left is unavailable.
  const std::set<std::string> closing = port_.ClosingRecordIds();
  std::erase_if(request.records, [this, &closing](const auto& record) {
    return restoring_.count(record.id) > 0 || closing.count(record.id) > 0;
  });
  if (request.records.empty()) {
    fail(ArchiveRestoreError::kUnavailable);
    return;
  }
  // TAC:522-523: the target is a stored Space of the profile (an agent
  // Space never is one). A list that cannot be known is unavailable.
  const std::optional<std::map<std::string, std::string>> spaces =
      port_.SpacesOf(request.profile_id);
  if (!spaces) {
    fail(ArchiveRestoreError::kUnavailable);
    return;
  }
  if (spaces->count(target_space_id) == 0) {
    fail(ArchiveRestoreError::kArchiveSpaceMissing);
    return;
  }
  for (const TabArchiveRecord& record : request.records) {
    restoring_.insert(record.id);
  }
  request.store_generation = store_generation_;
  request.done = std::move(done);
  const uint64_t id = ++next_request_;
  requests_[id] = std::move(request);
  // TAC:524-529: the Space's Browser, as long as it takes.
  port_.RequestBrowser(target_space_id,
                       [this, alive = alive_, id](int64_t window) {
                         if (*alive) {
                           OnBrowser(id, window);
                         }
                       });
}

void ArchiveRestore::OnStoreChanged() {
  ++store_generation_;
}

void ArchiveRestore::Stop() {
  stopped_ = true;
  requests_.clear();
  restoring_.clear();
}

void ArchiveRestore::OnBrowser(uint64_t id, int64_t window) {
  const auto it = requests_.find(id);
  if (it == requests_.end()) {
    return;
  }
  Request request = std::move(it->second);
  requests_.erase(it);
  // TAC:527: no Browser.
  if (window == 0) {
    Finish(request, {ArchiveRestoreError::kArchiveSpaceMissing, {}});
    return;
  }
  // TAC:530-531: the store is still the account's, and the Browser is of
  // the profile and the Space.
  const auto still_valid = [this, &request, window] {
    const std::optional<AutoArchiveWindow> live = port_.LiveWindow(window);
    return request.store_generation == store_generation_ && port_.Store() &&
           live && live->profile_id == request.profile_id &&
           live->space_id == request.space_id;
  };
  if (!still_valid()) {
    Finish(request, {ArchiveRestoreError::kUnavailable, {}});
    return;
  }
  const std::vector<TabArchiveRecord>& records = request.records;
  const Batch batch = BuildBatch(records, port_.NewTabAnchor(window));
  // TAC:546: no groups. Linux-differs: no background loading; restored tabs
  // load when they are selected.
  const std::shared_ptr<bool> alive = alive_;
  const std::string answer =
      port_.RestoreTabs(window, batch.order, "[]", batch.splits);
  // The port may end this object or Stop it (the quit) from inside a call;
  // nothing more is done then, and the tabs made stay.
  const auto ended = [this, &alive] { return !*alive || stopped_; };
  if (ended()) {
    return;
  }

  // TAC:547-558: a record succeeds when every key came back and its tabs
  // landed, while the store, the Browser's Space and profile are still the
  // same; otherwise none does. RestoreTabs is synchronous and a split it
  // skipped never forms later, so this is judged at once (Mac polls up to
  // 5 s for its strip to catch up, TAC:556).
  const bool valid = still_valid();
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(window);
  std::vector<int32_t> failed_tabs;
  std::vector<int32_t> succeeded_tabs;
  std::set<std::string> succeeded;
  for (size_t r = 0; r < records.size(); ++r) {
    std::vector<int32_t> tabs;
    for (const std::string& key : batch.keys_by_record[r]) {
      if (const std::optional<int32_t> tab = RestoredTabId(answer, key)) {
        tabs.push_back(*tab);
      }
    }
    const bool complete = tabs.size() == batch.keys_by_record[r].size();
    if (valid && complete && Landed(live, tabs)) {
      succeeded.insert(records[r].id);
      succeeded_tabs.insert(succeeded_tabs.end(), tabs.begin(), tabs.end());
    } else {
      failed_tabs.insert(failed_tabs.end(), tabs.begin(), tabs.end());
    }
  }
  // TAC:560-565: only the tabs this call made for a record that did not
  // succeed.
  for (const int32_t tab : failed_tabs) {
    port_.CloseTab(window, tab);
  }
  if (ended()) {
    return;
  }
  if (succeeded.empty()) {
    Finish(request, {ArchiveRestoreError::kNone, {}});
    return;
  }
  // TAC:567: the first tab of the first record restored.
  port_.ActivateTab(window, succeeded_tabs.front());
  if (ended()) {
    return;
  }
  // TAC:568-573: the records go; when that fails, their tabs go too. A
  // record someone else removed meanwhile is no failure (Mac's removal
  // throws only on a store error, LocalStore+TabArchive.swift:56-71).
  if (!RemoveRecords(succeeded, request.profile_id)) {
    for (const int32_t tab : succeeded_tabs) {
      port_.CloseTab(window, tab);
    }
    if (ended()) {
      return;
    }
    Finish(request, {ArchiveRestoreError::kUnavailable, {}});
    return;
  }
  Finish(request, {ArchiveRestoreError::kNone, succeeded});
}

bool ArchiveRestore::RemoveRecords(const std::set<std::string>& ids,
                                   const std::string& profile_id) {
  TabArchiveStore* store = port_.Store();
  if (!store) {
    return false;
  }
  if (store->Delete(ids, profile_id) == ids) {
    return true;
  }
  // Delete answers the ids it removed, nothing when it failed: a record
  // that is still there was not removed.
  if (!store->is_open()) {
    return false;
  }
  std::set<std::string> left;
  for (const TabArchiveRecord& record : store->List(profile_id, true)) {
    left.insert(record.id);
  }
  return std::none_of(ids.begin(), ids.end(), [&left](const std::string& id) {
    return left.count(id) > 0;
  });
}

void ArchiveRestore::Finish(Request& request,
                            const ArchiveRestoreResult& result) {
  // TAC:515: the ids are free again.
  for (const TabArchiveRecord& record : request.records) {
    restoring_.erase(record.id);
  }
  request.done(result);
}

}  // namespace phi_client
