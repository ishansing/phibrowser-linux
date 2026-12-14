// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_TAB_ARCHIVE_STORE_H_
#define CLIENT_STORE_TAB_ARCHIVE_STORE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct sqlite3;

// Auto Archive's local store: the Mac's three V15 models (TabArchiveModel,
// TabArchivePreferenceModel, TabArchiveActivityModel; Mac
// Sources/LocalStorage/LocalStore+TabArchive .swift) as SQLite tables in a file
// of the Linux client's own, <account>/localDB/TabArchive.sqlite, beside the
// account's core store; the layout is Windows's
// (client/phi_tab_archive_store.h). None of these rows is synced. This
// directory is compiled with the core's flags (build-client.py store_sources)
// for the vendored SQLite; this header names no core type. Used on the UI
// thread only, like the core's store.

namespace phi_client {

// "Archive tabs after" (Mac TabArchivePreference.Interval,
// TabArchiveRecord.swift:91-103, without the developer-only 15 seconds and 1
// minute): minutes, 0 is Off.
inline constexpr int kTabArchiveIntervals[] = {0,    720,   1440,
                                               4320, 10080, 43200};
bool IsTabArchiveInterval(int minutes);

// One profile's setting (Mac TabArchivePreference, TabArchiveRecord.swift:
// 90-134).
struct TabArchivePreference {
  int idle_minutes = 0;       // 0 is Off.
  int64_t enabled_at_ms = 0;  // 0: not enabled (Mac enabledAt nil).
  // Mac isDue (:130-133): on, enabled, and the later of the last use and the
  // moment it was enabled lies the interval or more before `now_ms`.
  bool IsDue(int64_t last_used_ms, int64_t now_ms) const;
};

// One idle tab or split Auto Archive closed (Mac TabArchiveRecord,
// TabArchiveRecord.swift:6-54). Times are ms since 1970.
struct TabArchiveRecord {
  struct Member {
    std::string url;
    std::string title;
  };
  std::string id;
  int64_t archived_at_ms = 0;
  int64_t last_active_at_ms = 0;  // 0: unknown (Mac nil).
  std::string source_profile_id;
  std::string source_space_id;
  std::string source_space_name;
  bool from_kiosk = false;
  std::string reason = "autoArchived";  // Or "manuallyArchived".
  std::vector<Member> members;
  std::string split_layout;  // "" for one page, "vertical", "horizontal".
  std::optional<double> split_ratio;
  std::vector<double> split_fractions;  // Splits wider than two.
  // The close is in flight (Mac TabArchiveModel.isPending).
  bool pending = false;

  // The shape Mac's isValid asks for (:43-54), without the URL policy
  // (isArchivableURL), which is the scanner's.
  bool IsValid() const;
};

// Mac TabArchiveActivity.key (TabArchiveRecord.swift:172-177): profile, Space
// and URL joined by U+001F.
std::string TabArchiveActivityKey(const std::string& profile_id,
                                  const std::string& space_id,
                                  const std::string& url);

// A new record id: an upper-case UUID, as Mac's UUID().uuidString
// (TabArchiveCoordinator.swift:207).
std::string NewTabArchiveRecordId();

// The localDB directory of `account_id` under `<user_data_dir>/Phi` (the
// empty id is the guest account), where the core's store of that account
// lives (port::AccountDirPath). Nothing is created.
std::string TabArchiveDirectory(const std::string& user_data_dir,
                                const std::string& account_id);

class TabArchiveStore {
 public:
  enum class OpenResult {
    kOk,
    // No directory, or the file cannot be opened or written.
    kFailed,
    // The file is not a database this store can read; it is left as it is.
    kUnreadable,
    // Written by a newer Phi (a higher format number); left as it is.
    kNewerFormat,
  };

  TabArchiveStore();
  ~TabArchiveStore();
  TabArchiveStore(const TabArchiveStore&) = delete;
  TabArchiveStore& operator=(const TabArchiveStore&) = delete;

  // Closes any open file, then opens (or makes) TabArchive.sqlite in `dir`.
  // Anything but kOk leaves the store closed: every read answers nothing and
  // every write is false.
  OpenResult Open(const std::string& dir);
  void Close();
  // Called after every write of the records (AddPending, Finalize, Delete,
  // RemoveProfile) and after Open and Close, which change what the records
  // are (Mac LocalStore.tabArchiveChanged, LocalStore+TabArchive.swift:53,
  // :69). Null: nobody. It may not call back into the store. The destructor
  // closes the store and so calls it too: an owner whose listener dies
  // first clears it before.
  void SetOnRecordsChanged(std::function<void()> changed) {
    changed_ = std::move(changed);
  }
  bool is_open() const { return db_ != nullptr; }
  // Counts the successful Opens: a caller that kept it knows whether the
  // records it read are still those of the open file (another account's file
  // is another count).
  uint64_t open_count() const { return open_count_; }

  // --- Preference ---
  // `profile_id`'s setting; Off for a profile with none. Nullopt when the
  // store is closed or the read failed.
  std::optional<TabArchivePreference> Preference(
      const std::string& profile_id) const;
  // Mac setTabArchivePreference (LocalStore+TabArchive.swift:81-92): from Off
  // to on starts the idle clock at `now_ms`, from on to another interval
  // keeps it, Off clears it. False for a value that is not an interval.
  bool SetPreference(const std::string& profile_id,
                     int idle_minutes,
                     int64_t now_ms);
  // Every profile's stored setting by profile id (Mac tabArchivePreferences,
  // LocalStore+TabArchive.swift), each read as Preference reads it. Nullopt
  // when the store is closed or the read failed.
  std::optional<std::map<std::string, TabArchivePreference>> Preferences()
      const;

  // --- Activity ---
  // The last use of each key that has one.
  std::map<std::string, int64_t> Activity(
      const std::set<std::string>& keys) const;
  // key -> (profile id, last use). A stored use that is later stays (Mac
  // saveTabArchiveActivity, :103-114).
  bool UpsertActivity(
      const std::map<std::string, std::pair<std::string, int64_t>>& updates);
  // Drops every use before `before_ms` (Mac :116-122).
  bool PruneActivity(int64_t before_ms);

  // --- Archive records ---
  // Writes `record` as pending (Mac saveTabArchive(pending: true)); a record
  // with its id is replaced. False for a record that is not valid.
  bool AddPending(const TabArchiveRecord& record);
  // The close went through: the record is no longer pending. False when
  // there is no record with that id.
  bool Finalize(const std::string& id);
  // Removes these records, only `profile_id`'s unless it is "" (Mac
  // removeTabArchives, :56-71). Returns the ids removed.
  std::set<std::string> Delete(const std::set<std::string>& ids,
                               const std::string& profile_id);
  // `profile_id`'s records ("" for every profile), newest first; pending ones
  // only with `include_pending`. A row that cannot be read is skipped.
  std::vector<TabArchiveRecord> List(const std::string& profile_id,
                                     bool include_pending) const;
  // A deleted profile's records, setting and activity (Mac
  // deleteTabArchiveData, :124-128).
  bool RemoveProfile(const std::string& profile_id);

 private:
  bool Exec(const char* sql) const;

  sqlite3* db_ = nullptr;
  std::function<void()> changed_;
  uint64_t open_count_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_TAB_ARCHIVE_STORE_H_
