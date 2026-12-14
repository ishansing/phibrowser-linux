// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/tab_archive_store.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/phi_local_store.h"
#include "port/store/phi_store_files.h"

#include "third_party/sqlite/sqlite3.h"

namespace phi_client {

namespace {

constexpr char kFilename[] = "TabArchive.sqlite";
// PRAGMA user_version of the format below. A file with a higher one was
// written by a newer Phi and is not opened (Windows has no number; Linux adds
// it so a later format cannot be misread).
constexpr int kFormat = 1;

// The V15 models, one table each, as Windows has them
// (phi_tab_archive_store.cc:24-42).
constexpr char kSchema[] =
    "CREATE TABLE IF NOT EXISTS tabArchive ("
    " id TEXT PRIMARY KEY NOT NULL,"
    " profileId TEXT NOT NULL,"
    " spaceId TEXT NOT NULL,"
    " archivedAt INTEGER NOT NULL,"
    " reason TEXT NOT NULL DEFAULT 'autoArchived',"
    " payload TEXT NOT NULL,"
    " isPending INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS tabArchiveProfile"
    " ON tabArchive(profileId, archivedAt);"
    "CREATE TABLE IF NOT EXISTS tabArchivePreference ("
    " profileId TEXT PRIMARY KEY NOT NULL,"
    " idleMinutes INTEGER NOT NULL DEFAULT 0,"
    " enabledAt INTEGER);"
    "CREATE TABLE IF NOT EXISTS tabArchiveActivity ("
    " key TEXT PRIMARY KEY NOT NULL,"
    " profileId TEXT NOT NULL,"
    " lastUsedAt INTEGER NOT NULL);";

// One prepared statement; every call is a no-op on a failed prepare.
class Statement {
 public:
  Statement(sqlite3* db, const char* sql) {
    if (db) {
      sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr);
    }
  }
  ~Statement() { sqlite3_finalize(stmt_); }
  Statement(const Statement&) = delete;
  Statement& operator=(const Statement&) = delete;

  bool ok() const { return stmt_ != nullptr; }
  void Text(int index, const std::string& value) {
    sqlite3_bind_text(stmt_, index, value.data(),
                      static_cast<int>(value.size()), SQLITE_TRANSIENT);
  }
  void Int(int index, int64_t value) {
    sqlite3_bind_int64(stmt_, index, value);
  }
  void Null(int index) { sqlite3_bind_null(stmt_, index); }
  int Step() { return stmt_ ? sqlite3_step(stmt_) : SQLITE_MISUSE; }
  bool Done() { return Step() == SQLITE_DONE; }
  void Reset() {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
  }
  std::string ColumnText(int index) const {
    const unsigned char* text = sqlite3_column_text(stmt_, index);
    const int size = sqlite3_column_bytes(stmt_, index);
    return text ? std::string(reinterpret_cast<const char*>(text),
                              static_cast<size_t>(size))
                : std::string();
  }
  int64_t ColumnInt(int index) const {
    return sqlite3_column_int64(stmt_, index);
  }
  bool ColumnNull(int index) const {
    return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
  }

 private:
  sqlite3_stmt* stmt_ = nullptr;
};

// The setting in the row `select` is on, its minutes in column `first` and
// its start in the next. A value that is not a choice (another client's)
// reads as Off (Mac tabArchivePreference, LocalStore+TabArchive.swift:
// 75-77).
TabArchivePreference PreferenceOfRow(const Statement& select, int first) {
  TabArchivePreference preference;
  const int64_t minutes = select.ColumnInt(first);
  if (minutes == static_cast<int>(minutes) &&
      IsTabArchiveInterval(static_cast<int>(minutes))) {
    preference.idle_minutes = static_cast<int>(minutes);
    preference.enabled_at_ms =
        select.ColumnNull(first + 1) ? 0 : select.ColumnInt(first + 1);
  }
  return preference;
}

}  // namespace

bool TabArchiveStore::Exec(const char* sql) const {
  return db_ && sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

bool IsTabArchiveInterval(int minutes) {
  for (const int value : kTabArchiveIntervals) {
    if (value == minutes) {
      return true;
    }
  }
  return false;
}

bool TabArchivePreference::IsDue(int64_t last_used_ms, int64_t now_ms) const {
  if (idle_minutes == 0 || enabled_at_ms == 0) {
    return false;
  }
  constexpr int64_t kMinuteMs = 60 * 1000;
  return now_ms - std::max(last_used_ms, enabled_at_ms) >=
         static_cast<int64_t>(idle_minutes) * kMinuteMs;
}

std::string NewTabArchiveRecordId() {
  return store::NewUppercaseUuid();
}

std::string TabArchiveDirectory(const std::string& user_data_dir,
                                const std::string& account_id) {
  // The directory OpenCoreSpaceSource opens the core's store in
  // (core_space_source.cc, port::OpenAccountStore).
  return port::AccountDirPath(user_data_dir + "/Phi",
                              account_id.empty()
                                  ? std::string(port::kGuestAccountId)
                                  : account_id) +
         "/localDB";
}

TabArchiveStore::TabArchiveStore() = default;

TabArchiveStore::~TabArchiveStore() {
  Close();
}

namespace {

// Tells the store's listener when the function it guards returns, on every
// path (a failed write may still have changed nothing, and telling then
// costs only a refresh offer).
class TellOnReturn {
 public:
  explicit TellOnReturn(const std::function<void()>& changed)
      : changed_(changed) {}
  TellOnReturn(const TellOnReturn&) = delete;
  TellOnReturn& operator=(const TellOnReturn&) = delete;
  ~TellOnReturn() {
    if (changed_) {
      changed_();
    }
  }

 private:
  const std::function<void()>& changed_;
};

}  // namespace

TabArchiveStore::OpenResult TabArchiveStore::Open(const std::string& dir) {
  Close();
  const TellOnReturn tell(changed_);
  if (dir.empty()) {
    return OpenResult::kFailed;
  }
  const std::string path = dir + "/" + kFilename;
  if (sqlite3_open_v2(path.c_str(), &db_,
                      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                      nullptr) != SQLITE_OK) {
    Close();
    return OpenResult::kFailed;
  }
  const auto fail = [this](OpenResult result) {
    Close();
    return result;
  };
  // Read before anything is written: a file that is not a database, or one
  // of a newer format, is left exactly as it is.
  // The statement is finalized before any Close(): an open statement makes
  // sqlite3_close() refuse, and the connection would leak.
  std::optional<int64_t> format;
  {
    Statement version(db_, "PRAGMA user_version;");
    if (version.Step() == SQLITE_ROW) {
      format = version.ColumnInt(0);
    }
  }
  if (!format) {
    return fail(OpenResult::kUnreadable);
  }
  if (*format > kFormat) {
    return fail(OpenResult::kNewerFormat);
  }
  sqlite3_busy_timeout(db_, 2000);
  if (!Exec("PRAGMA journal_mode=WAL;") || !Exec("BEGIN;") || !Exec(kSchema) ||
      !Exec(("PRAGMA user_version=" + std::to_string(kFormat) + ";").c_str()) ||
      !Exec("COMMIT;")) {
    return fail(OpenResult::kFailed);
  }
  ++open_count_;
  return OpenResult::kOk;
}

void TabArchiveStore::Close() {
  if (db_) {
    const TellOnReturn tell(changed_);
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

std::optional<TabArchivePreference> TabArchiveStore::Preference(
    const std::string& profile_id) const {
  if (!db_) {
    return std::nullopt;
  }
  Statement select(db_,
                   "SELECT idleMinutes, enabledAt FROM tabArchivePreference"
                   " WHERE profileId = ?;");
  if (!select.ok()) {
    return std::nullopt;
  }
  select.Text(1, profile_id);
  const int step = select.Step();
  if (step == SQLITE_ROW) {
    return PreferenceOfRow(select, 0);
  }
  if (step != SQLITE_DONE) {
    return std::nullopt;
  }
  return TabArchivePreference();
}

std::optional<std::map<std::string, TabArchivePreference>>
TabArchiveStore::Preferences() const {
  if (!db_) {
    return std::nullopt;
  }
  Statement select(db_,
                   "SELECT profileId, idleMinutes, enabledAt"
                   " FROM tabArchivePreference;");
  if (!select.ok()) {
    return std::nullopt;
  }
  std::map<std::string, TabArchivePreference> all;
  int step = select.Step();
  for (; step == SQLITE_ROW; step = select.Step()) {
    all[select.ColumnText(0)] = PreferenceOfRow(select, 1);
  }
  if (step != SQLITE_DONE) {
    return std::nullopt;
  }
  return all;
}

bool TabArchiveStore::SetPreference(const std::string& profile_id,
                                    int idle_minutes,
                                    int64_t now_ms) {
  if (profile_id.empty() || !IsTabArchiveInterval(idle_minutes)) {
    return false;
  }
  const std::optional<TabArchivePreference> previous = Preference(profile_id);
  if (!previous) {
    return false;
  }
  int64_t enabled_at = previous->enabled_at_ms;
  if (idle_minutes == 0) {
    enabled_at = 0;
  } else if (previous->idle_minutes == 0) {
    enabled_at = now_ms;
  }
  Statement upsert(db_,
                   "INSERT OR REPLACE INTO tabArchivePreference"
                   " (profileId, idleMinutes, enabledAt) VALUES (?, ?, ?);");
  upsert.Text(1, profile_id);
  upsert.Int(2, idle_minutes);
  if (enabled_at != 0) {
    upsert.Int(3, enabled_at);
  } else {
    upsert.Null(3);
  }
  return upsert.Done();
}

std::string TabArchiveActivityKey(const std::string& profile_id,
                                  const std::string& space_id,
                                  const std::string& url) {
  // Unit separator: never present in ids or in a parsed URL string (Mac).
  return profile_id + '\x1F' + space_id + '\x1F' + url;
}

std::map<std::string, int64_t> TabArchiveStore::Activity(
    const std::set<std::string>& keys) const {
  std::map<std::string, int64_t> out;
  Statement select(db_,
                   "SELECT lastUsedAt FROM tabArchiveActivity WHERE key = ?;");
  if (!select.ok()) {
    return out;
  }
  for (const std::string& key : keys) {
    select.Text(1, key);
    if (select.Step() == SQLITE_ROW) {
      out[key] = select.ColumnInt(0);
    }
    select.Reset();
  }
  return out;
}

bool TabArchiveStore::UpsertActivity(
    const std::map<std::string, std::pair<std::string, int64_t>>& updates) {
  // A later stored use wins (Mac max(row.lastUsedAt, value.date)).
  Statement upsert(db_,
                   "INSERT INTO tabArchiveActivity (key, profileId, lastUsedAt)"
                   " VALUES (?1, ?2, ?3) ON CONFLICT(key) DO UPDATE SET"
                   " lastUsedAt = MAX(lastUsedAt, excluded.lastUsedAt);");
  if (!upsert.ok() || !Exec("BEGIN;")) {
    return false;
  }
  for (const auto& [key, value] : updates) {
    upsert.Text(1, key);
    upsert.Text(2, value.first);
    upsert.Int(3, value.second);
    if (!upsert.Done()) {
      Exec("ROLLBACK;");
      return false;
    }
    upsert.Reset();
  }
  return Exec("COMMIT;");
}

bool TabArchiveStore::PruneActivity(int64_t before_ms) {
  Statement prune(db_, "DELETE FROM tabArchiveActivity WHERE lastUsedAt < ?;");
  prune.Int(1, before_ms);
  return prune.ok() && prune.Done();
}

bool TabArchiveRecord::IsValid() const {
  // At most four panes (Mac SplitGroup.maxPaneCount).
  constexpr size_t kMaxPanes = 4;
  const auto share = [](double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
  };
  if (id.empty() || source_profile_id.empty() || source_space_id.empty() ||
      members.empty() || members.size() > kMaxPanes) {
    return false;
  }
  if (members.size() > 1 && split_layout != "vertical" &&
      split_layout != "horizontal") {
    return false;
  }
  if (members.size() > 2 && split_fractions.size() != members.size()) {
    return false;
  }
  if (!split_fractions.empty()) {
    double sum = 0;
    for (const double fraction : split_fractions) {
      if (!share(fraction)) {
        return false;
      }
      sum += fraction;
    }
    if (split_fractions.size() != members.size() || sum <= 0) {
      return false;
    }
  }
  return !split_ratio || share(*split_ratio);
}

namespace {

// The Mac's Codable keys (TabArchiveRecord.swift:32-35); dates as seconds
// since 1970, as Windows writes them (phi_tab_archive_store.cc:146-180).
double Seconds(int64_t ms) {
  return static_cast<double>(ms) / 1000.0;
}

int64_t Millis(double seconds) {
  return static_cast<int64_t>(std::llround(seconds * 1000.0));
}

std::string PayloadJson(const TabArchiveRecord& record) {
  base::DictValue out;
  out.Set("id", record.id);
  out.Set("archivedAt", Seconds(record.archived_at_ms));
  if (record.last_active_at_ms > 0) {
    out.Set("lastActiveAt", Seconds(record.last_active_at_ms));
  }
  out.Set("sourceProfileId", record.source_profile_id);
  out.Set("sourceSpaceId", record.source_space_id);
  out.Set("sourceSpaceName", record.source_space_name);
  out.Set("fromKiosk", record.from_kiosk);
  base::ListValue members;
  for (const TabArchiveRecord::Member& member : record.members) {
    base::DictValue item;
    item.Set("url", member.url);
    item.Set("title", member.title);
    members.Append(std::move(item));
  }
  out.Set("members", std::move(members));
  if (!record.split_layout.empty()) {
    out.Set("splitLayout", record.split_layout);
  }
  if (record.split_ratio) {
    out.Set("splitRatio", *record.split_ratio);
  }
  if (!record.split_fractions.empty()) {
    base::ListValue fractions;
    for (const double fraction : record.split_fractions) {
      fractions.Append(fraction);
    }
    out.Set("splitFractions", std::move(fractions));
  }
  std::string json;
  base::JSONWriter::Write(out, &json);
  return json;
}

// Nullopt for a payload that is not a record (Mac archiveRecord drops it).
std::optional<TabArchiveRecord> FromPayload(const std::string& json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  const auto text = [&](const char* key) {
    const std::string* value = dict->FindString(key);
    return value ? *value : std::string();
  };
  TabArchiveRecord out;
  out.id = text("id");
  out.archived_at_ms = Millis(dict->FindDouble("archivedAt").value_or(0));
  out.last_active_at_ms = Millis(dict->FindDouble("lastActiveAt").value_or(0));
  out.source_profile_id = text("sourceProfileId");
  out.source_space_id = text("sourceSpaceId");
  out.source_space_name = text("sourceSpaceName");
  out.from_kiosk = dict->FindBool("fromKiosk").value_or(false);
  if (const base::ListValue* members = dict->FindList("members")) {
    for (const base::Value& value : *members) {
      const base::DictValue* item = value.GetIfDict();
      const std::string* url = item ? item->FindString("url") : nullptr;
      const std::string* title = item ? item->FindString("title") : nullptr;
      if (!url || !title) {
        return std::nullopt;
      }
      out.members.push_back({*url, *title});
    }
  }
  out.split_layout = text("splitLayout");
  out.split_ratio = dict->FindDouble("splitRatio");
  if (const base::ListValue* fractions = dict->FindList("splitFractions")) {
    for (const base::Value& value : *fractions) {
      if (!value.is_double() && !value.is_int()) {
        return std::nullopt;
      }
      out.split_fractions.push_back(value.GetDouble());
    }
  }
  if (!out.IsValid()) {
    return std::nullopt;
  }
  return out;
}

}  // namespace

bool TabArchiveStore::AddPending(const TabArchiveRecord& record) {
  const TellOnReturn tell(changed_);
  if (!record.IsValid()) {
    return false;
  }
  Statement insert(db_,
                   "INSERT OR REPLACE INTO tabArchive (id, profileId, spaceId,"
                   " archivedAt, reason, payload, isPending)"
                   " VALUES (?, ?, ?, ?, ?, ?, 1);");
  insert.Text(1, record.id);
  insert.Text(2, record.source_profile_id);
  insert.Text(3, record.source_space_id);
  insert.Int(4, record.archived_at_ms);
  insert.Text(5, record.reason);
  insert.Text(6, PayloadJson(record));
  return insert.ok() && insert.Done();
}

bool TabArchiveStore::Finalize(const std::string& id) {
  const TellOnReturn tell(changed_);
  Statement update(db_, "UPDATE tabArchive SET isPending = 0 WHERE id = ?;");
  update.Text(1, id);
  return update.ok() && update.Done() && sqlite3_changes(db_) == 1;
}

std::set<std::string> TabArchiveStore::Delete(const std::set<std::string>& ids,
                                              const std::string& profile_id) {
  const TellOnReturn tell(changed_);
  std::set<std::string> removed;
  Statement remove(db_,
                   "DELETE FROM tabArchive WHERE id = ?1"
                   " AND (?2 = '' OR profileId = ?2);");
  if (!remove.ok() || !Exec("BEGIN;")) {
    return removed;
  }
  for (const std::string& id : ids) {
    remove.Text(1, id);
    remove.Text(2, profile_id);
    if (!remove.Done()) {
      Exec("ROLLBACK;");
      return {};
    }
    if (sqlite3_changes(db_) > 0) {
      removed.insert(id);
    }
    remove.Reset();
  }
  return Exec("COMMIT;") ? removed : std::set<std::string>();
}

std::vector<TabArchiveRecord> TabArchiveStore::List(
    const std::string& profile_id,
    bool include_pending) const {
  std::vector<TabArchiveRecord> out;
  Statement select(db_,
                   "SELECT payload, reason, isPending FROM tabArchive"
                   " WHERE (?1 = '' OR profileId = ?1)"
                   " AND (?2 = 1 OR isPending = 0)"
                   " ORDER BY archivedAt DESC, id DESC;");
  if (!select.ok()) {
    return out;
  }
  select.Text(1, profile_id);
  select.Int(2, include_pending ? 1 : 0);
  while (select.Step() == SQLITE_ROW) {
    std::optional<TabArchiveRecord> record = FromPayload(select.ColumnText(0));
    const std::string reason = select.ColumnText(1);
    // The column is the truth for the reason (Mac archiveRecord, :133-136).
    if (!record || (reason != "autoArchived" && reason != "manuallyArchived")) {
      continue;
    }
    record->reason = reason;
    record->pending = select.ColumnInt(2) != 0;
    out.push_back(std::move(*record));
  }
  return out;
}

bool TabArchiveStore::RemoveProfile(const std::string& profile_id) {
  const TellOnReturn tell(changed_);
  if (!Exec("BEGIN;")) {
    return false;
  }
  for (const char* sql :
       {"DELETE FROM tabArchive WHERE profileId = ?;",
        "DELETE FROM tabArchivePreference WHERE profileId = ?;",
        "DELETE FROM tabArchiveActivity WHERE profileId = ?;"}) {
    Statement remove(db_, sql);
    remove.Text(1, profile_id);
    if (!remove.ok() || !remove.Done()) {
      Exec("ROLLBACK;");
      return false;
    }
  }
  return Exec("COMMIT;");
}

}  // namespace phi_client
