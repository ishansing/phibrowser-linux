// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The archive store through its interface, on a real
// file in a temporary directory.

#include "client/store/tab_archive_store.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "client/phi_local_store.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"
#include "third_party/sqlite/sqlite3.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// `profile`'s stored minutes and start; -1 when the store answered nothing.
int Minutes(const TabArchiveStore& store, const std::string& profile) {
  return store.Preference(profile)
      .value_or(TabArchivePreference{.idle_minutes = -1})
      .idle_minutes;
}
int64_t EnabledAt(const TabArchiveStore& store, const std::string& profile) {
  return store.Preference(profile)
      .value_or(TabArchivePreference{.enabled_at_ms = -1})
      .enabled_at_ms;
}

class TabArchiveStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_tab_archive_store_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "a");
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string Dir(const char* name = "a") const {
    return (root_ / name).string();
  }

  fs::path root_;
};

TEST_F(TabArchiveStoreTest, APreferenceIsOffUntilSetAndSurvivesAReopen) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.Preference("Default").has_value());
  EXPECT_EQ(Minutes(store, "Default"), 0);
  EXPECT_EQ(EnabledAt(store, "Default"), 0);

  ASSERT_TRUE(store.SetPreference("Default", 4320, 1000));
  store.Close();
  EXPECT_FALSE(store.is_open());

  TabArchiveStore again;
  ASSERT_EQ(again.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(Minutes(again, "Default"), 4320);
  EXPECT_EQ(EnabledAt(again, "Default"), 1000);
  // Another profile is untouched.
  EXPECT_EQ(Minutes(again, "Profile 1"), 0);
}

// Mac tabArchivePreference (LocalStore+TabArchive.swift:75-77): a stored
// interval that is not one of the choices (another client's, say) reads as
// Off.
TEST_F(TabArchiveStoreTest, AStoredValueThatIsNotAChoiceReadsAsOff) {
  {
    TabArchiveStore store;
    ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  }
  const fs::path file = root_ / "a" / "TabArchive.sqlite";
  sqlite3* db = nullptr;
  ASSERT_EQ(sqlite3_open(file.c_str(), &db), SQLITE_OK);
  ASSERT_EQ(sqlite3_exec(db,
                         "INSERT INTO tabArchivePreference (profileId,"
                         " idleMinutes, enabledAt) VALUES ('Default', 1, 500);",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  sqlite3_close(db);

  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(Minutes(store, "Default"), 0);
  EXPECT_FALSE(store.Preference("Default")
                   .value_or(TabArchivePreference{.idle_minutes = 720})
                   .IsDue(0, int64_t{100} * 60 * 1000));
}

// Mac setTabArchivePreference (LocalStore+TabArchive.swift:81-92).
TEST_F(TabArchiveStoreTest,
       EnabledAtStartsWhenTurnedOnKeptOnAChangeClearedOnOff) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.SetPreference("Default", 720, 5000));
  EXPECT_EQ(EnabledAt(store, "Default"), 5000);
  // From one interval to another: the idle clock keeps its start.
  ASSERT_TRUE(store.SetPreference("Default", 43200, 9000));
  EXPECT_EQ(Minutes(store, "Default"), 43200);
  EXPECT_EQ(EnabledAt(store, "Default"), 5000);
  // Off clears it.
  ASSERT_TRUE(store.SetPreference("Default", 0, 12000));
  EXPECT_EQ(Minutes(store, "Default"), 0);
  EXPECT_EQ(EnabledAt(store, "Default"), 0);
  // On again: a new start.
  ASSERT_TRUE(store.SetPreference("Default", 1440, 15000));
  EXPECT_EQ(EnabledAt(store, "Default"), 15000);
}

// Every profile's setting at once (Mac tabArchivePreferences), what the
// scan reads.
TEST_F(TabArchiveStoreTest, PreferencesListsEveryStoredProfile) {
  TabArchiveStore store;
  EXPECT_FALSE(store.Preferences().has_value());
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  using All = std::map<std::string, TabArchivePreference>;
  ASSERT_TRUE(store.Preferences().has_value());
  EXPECT_TRUE(store.Preferences().value_or(All{{"x", {}}}).empty());
  ASSERT_TRUE(store.SetPreference("Default", 720, 1000));
  ASSERT_TRUE(store.SetPreference("P2", 4320, 2000));
  ASSERT_TRUE(store.SetPreference("P3", 1440, 3000));
  ASSERT_TRUE(store.SetPreference("P3", 0, 4000));
  ASSERT_TRUE(store.Preferences().has_value());
  const All all = store.Preferences().value_or(All());
  ASSERT_EQ(all.size(), 3u);
  EXPECT_EQ(all.at("Default").idle_minutes, 720);
  EXPECT_EQ(all.at("Default").enabled_at_ms, 1000);
  EXPECT_EQ(all.at("P2").idle_minutes, 4320);
  EXPECT_EQ(all.at("P2").enabled_at_ms, 2000);
  EXPECT_EQ(all.at("P3").idle_minutes, 0);
  EXPECT_EQ(all.at("P3").enabled_at_ms, 0);
}

TEST_F(TabArchiveStoreTest, OnlyTheOfferedIntervalsAreStored) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.SetPreference("Default", 4320, 1));
  // Mac's developer-only 15 seconds (-15) and 1 minute are not offered here
  // (as Mac), nor anything else.
  for (const int bad : {-15, 1, 60, 721, 99999}) {
    EXPECT_FALSE(store.SetPreference("Default", bad, 2)) << bad;
  }
  EXPECT_FALSE(store.SetPreference("", 720, 2));
  EXPECT_EQ(Minutes(store, "Default"), 4320);
  for (const int good : {0, 720, 1440, 4320, 10080, 43200}) {
    EXPECT_TRUE(store.SetPreference("Default", good, 3)) << good;
  }
}

TEST_F(TabArchiveStoreTest, AClosedStoreAnswersNothing) {
  TabArchiveStore store;
  EXPECT_FALSE(store.is_open());
  EXPECT_FALSE(store.Preference("Default").has_value());
  EXPECT_FALSE(store.SetPreference("Default", 720, 1));
  EXPECT_EQ(store.Open(""), TabArchiveStore::OpenResult::kFailed);
  EXPECT_EQ(store.Open(Dir("missing")), TabArchiveStore::OpenResult::kFailed);
  EXPECT_FALSE(store.is_open());
}

// Mac TabArchivePreference.isDue (TabArchiveRecord.swift:130-133).
TEST(TabArchivePreferenceTest, IsDueCountsFromTheLaterOfLastUseAndEnabledAt) {
  constexpr int64_t kHour = 60LL * 60 * 1000;
  constexpr int64_t kDay = 24 * kHour;
  const TabArchivePreference three_days{4320, 10 * kDay};
  // Used before it was enabled: counted from enabledAt.
  EXPECT_FALSE(three_days.IsDue(1 * kDay, 13 * kDay - 1));
  EXPECT_TRUE(three_days.IsDue(1 * kDay, 13 * kDay));
  // Used after: counted from the use.
  EXPECT_FALSE(three_days.IsDue(11 * kDay, 14 * kDay - 1));
  EXPECT_TRUE(three_days.IsDue(11 * kDay, 14 * kDay));
  // Twelve hours.
  const TabArchivePreference twelve_hours{720, 0 + 1};
  EXPECT_TRUE(twelve_hours.IsDue(0, 12 * kHour + 1));
  EXPECT_FALSE(twelve_hours.IsDue(0, 12 * kHour));
  // Off, or on without a start, is never due.
  EXPECT_FALSE((TabArchivePreference{0, 10 * kDay}).IsDue(0, 100 * kDay));
  EXPECT_FALSE((TabArchivePreference{4320, 0}).IsDue(0, 100 * kDay));
  // Thirty days.
  EXPECT_TRUE((TabArchivePreference{43200, 1}).IsDue(1, 1 + 30 * kDay));
  EXPECT_FALSE((TabArchivePreference{43200, 1}).IsDue(1, 30 * kDay));
}

// Mac TabArchiveActivity.key (TabArchiveRecord.swift:172-177).
TEST(TabArchiveActivityKeyTest, JoinsProfileSpaceAndUrlWithTheUnitSeparator) {
  EXPECT_EQ(TabArchiveActivityKey("Default", "s1", "https://a.test/"),
            std::string("Default\x1F"
                        "s1\x1F"
                        "https://a.test/"));
}

// Mac UUID().uuidString (TabArchiveCoordinator.swift:207).
TEST(TabArchiveRecordIdTest, IsANewUpperCaseUuid) {
  const std::string a = NewTabArchiveRecordId();
  const std::string b = NewTabArchiveRecordId();
  EXPECT_NE(a, b);
  ASSERT_EQ(a.size(), 36U);
  for (size_t i = 0; i < a.size(); ++i) {
    const char c = a[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      EXPECT_EQ(c, '-') << a;
    } else {
      EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) << a;
    }
  }
}

// Mac saveTabArchiveActivity / tabArchiveActivity / pruneTabArchiveActivity
// (LocalStore+TabArchive.swift:94-122).
TEST_F(TabArchiveStoreTest, ActivityKeepsTheLatestUseAndIsPruned) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  const std::string a = TabArchiveActivityKey("Default", "s1", "https://a/");
  const std::string b = TabArchiveActivityKey("Default", "s1", "https://b/");
  const std::string c = TabArchiveActivityKey("P2", "s2", "https://a/");
  ASSERT_TRUE(store.UpsertActivity(
      {{a, {"Default", 100}}, {b, {"Default", 200}}, {c, {"P2", 300}}}));
  // A later use replaces, an earlier one does not.
  ASSERT_TRUE(
      store.UpsertActivity({{a, {"Default", 150}}, {b, {"Default", 50}}}));
  std::map<std::string, int64_t> read = store.Activity({a, b, c, "unknown"});
  EXPECT_EQ(read,
            (std::map<std::string, int64_t>{{a, 150}, {b, 200}, {c, 300}}));
  EXPECT_TRUE(store.Activity({}).empty());

  ASSERT_TRUE(store.PruneActivity(200));
  store.Close();
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(store.Activity({a, b, c}),
            (std::map<std::string, int64_t>{{b, 200}, {c, 300}}));
}

TabArchiveRecord Single(const std::string& id,
                        const std::string& profile,
                        int64_t archived_at) {
  TabArchiveRecord record;
  record.id = id;
  record.archived_at_ms = archived_at;
  record.source_profile_id = profile;
  record.source_space_id = "space-" + profile;
  record.source_space_name = "Work";
  record.members = {{"https://a.test/" + id, "Page " + id}};
  return record;
}

std::vector<std::string> Ids(const std::vector<TabArchiveRecord>& records) {
  std::vector<std::string> ids;
  ids.reserve(records.size());
  for (const TabArchiveRecord& record : records) {
    ids.push_back(record.id);
  }
  return ids;
}

// Mac saveTabArchive(pending:) and tabArchives(profileId:includePending:)
// (LocalStore+TabArchive.swift:12-54).
TEST_F(TabArchiveStoreTest, APendingRecordIsHiddenUntilFinalized) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.AddPending(Single("r1", "Default", 100)));
  EXPECT_TRUE(store.List("Default", /*include_pending=*/false).empty());
  std::vector<TabArchiveRecord> pending = store.List("Default", true);
  ASSERT_EQ(pending.size(), 1u);
  EXPECT_TRUE(pending[0].pending);

  ASSERT_TRUE(store.Finalize("r1"));
  std::vector<TabArchiveRecord> done = store.List("Default", false);
  ASSERT_EQ(done.size(), 1u);
  EXPECT_FALSE(done[0].pending);
  EXPECT_FALSE(store.Finalize("unknown"));
}

TEST_F(TabArchiveStoreTest, ARecordKeepsEveryFieldAcrossAReopen) {
  TabArchiveRecord split;
  split.id = "split-1";
  split.archived_at_ms = 1765000000123;
  split.last_active_at_ms = 1764000000456;
  split.source_profile_id = "Profile 1";
  split.source_space_id = "s-9";
  split.source_space_name = "Reading";
  split.from_kiosk = true;
  split.reason = "manuallyArchived";
  split.members = {{"https://a.test/", "A"},
                   {"chrome://settings/", "Settings"},
                   {"file:///tmp/x.html", "X \xE6\x97\xA5"}};
  split.split_layout = "horizontal";
  split.split_ratio = 0.25;
  split.split_fractions = {0.25, 0.5, 0.25};
  {
    TabArchiveStore store;
    ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
    ASSERT_TRUE(store.AddPending(split));
    ASSERT_TRUE(store.Finalize("split-1"));
  }
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  std::vector<TabArchiveRecord> read = store.List("Profile 1", false);
  ASSERT_EQ(read.size(), 1u);
  const TabArchiveRecord& got = read[0];
  EXPECT_EQ(got.id, "split-1");
  EXPECT_EQ(got.archived_at_ms, 1765000000123);
  EXPECT_EQ(got.last_active_at_ms, 1764000000456);
  EXPECT_EQ(got.source_profile_id, "Profile 1");
  EXPECT_EQ(got.source_space_id, "s-9");
  EXPECT_EQ(got.source_space_name, "Reading");
  EXPECT_TRUE(got.from_kiosk);
  EXPECT_EQ(got.reason, "manuallyArchived");
  ASSERT_EQ(got.members.size(), 3u);
  EXPECT_EQ(got.members[1].url, "chrome://settings/");
  EXPECT_EQ(got.members[2].title, "X \xE6\x97\xA5");
  EXPECT_EQ(got.split_layout, "horizontal");
  EXPECT_DOUBLE_EQ(got.split_ratio.value_or(-1), 0.25);
  EXPECT_EQ(got.split_fractions, (std::vector<double>{0.25, 0.5, 0.25}));
  EXPECT_FALSE(got.pending);

  // A single page without the optional fields reads back without them.
  ASSERT_TRUE(store.AddPending(Single("one", "Profile 1", 5)));
  ASSERT_TRUE(store.Finalize("one"));
  const TabArchiveRecord single = store.List("Profile 1", false).back();
  EXPECT_EQ(single.id, "one");
  EXPECT_EQ(single.last_active_at_ms, 0);
  EXPECT_FALSE(single.from_kiosk);
  EXPECT_EQ(single.reason, "autoArchived");
  EXPECT_EQ(single.split_layout, "");
  EXPECT_FALSE(single.split_ratio.has_value());
  EXPECT_TRUE(single.split_fractions.empty());
}

TEST_F(TabArchiveStoreTest, ListIsNewestFirstAndPerProfile) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  for (const TabArchiveRecord& record :
       {Single("old", "Default", 100), Single("new", "Default", 300),
        Single("mid", "Default", 200), Single("other", "P2", 250)}) {
    ASSERT_TRUE(store.AddPending(record));
    ASSERT_TRUE(store.Finalize(record.id));
  }
  EXPECT_EQ(Ids(store.List("Default", false)),
            (std::vector<std::string>{"new", "mid", "old"}));
  EXPECT_EQ(Ids(store.List("P2", false)), (std::vector<std::string>{"other"}));
  EXPECT_EQ(Ids(store.List("", false)),
            (std::vector<std::string>{"new", "other", "mid", "old"}));
}

// Mac removeTabArchives(ids:profileId:) (LocalStore+TabArchive.swift:56-71).
TEST_F(TabArchiveStoreTest, DeleteRemovesOnlyTheNamedProfilesRecords) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  for (const TabArchiveRecord& record :
       {Single("a", "Default", 1), Single("b", "Default", 2),
        Single("c", "P2", 3)}) {
    ASSERT_TRUE(store.AddPending(record));
  }
  EXPECT_EQ(store.Delete({"a", "c", "missing"}, "Default"),
            (std::set<std::string>{"a"}));
  EXPECT_EQ(Ids(store.List("", true)), (std::vector<std::string>{"c", "b"}));
  EXPECT_EQ(store.Delete({"b", "c"}, ""), (std::set<std::string>{"b", "c"}));
  EXPECT_TRUE(store.List("", true).empty());
}

// Mac TabArchiveRecord.isValid (TabArchiveRecord.swift:43-54), its shape.
TEST_F(TabArchiveStoreTest, AnInvalidRecordIsRefused) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  TabArchiveRecord no_profile = Single("x", "", 1);
  TabArchiveRecord no_space = Single("x", "Default", 1);
  no_space.source_space_id.clear();
  TabArchiveRecord no_id = Single("", "Default", 1);
  TabArchiveRecord no_members = Single("x", "Default", 1);
  no_members.members.clear();
  TabArchiveRecord five = Single("x", "Default", 1);
  five.members.assign(5, {"https://a.test/", "A"});
  five.split_layout = "vertical";
  five.split_fractions.assign(5, 0.2);
  TabArchiveRecord pair_without_layout = Single("x", "Default", 1);
  pair_without_layout.members.push_back({"https://b.test/", "B"});
  TabArchiveRecord three_without_fractions = pair_without_layout;
  three_without_fractions.split_layout = "vertical";
  three_without_fractions.members.push_back({"https://c.test/", "C"});
  TabArchiveRecord bad_ratio = pair_without_layout;
  bad_ratio.split_layout = "vertical";
  bad_ratio.split_ratio = 1.5;
  TabArchiveRecord bad_fractions = three_without_fractions;
  bad_fractions.split_fractions = {0.5, -0.1, 0.6};
  for (const TabArchiveRecord& bad :
       {no_profile, no_space, no_id, no_members, five, pair_without_layout,
        three_without_fractions, bad_ratio, bad_fractions}) {
    EXPECT_FALSE(bad.IsValid());
    EXPECT_FALSE(store.AddPending(bad));
  }
  EXPECT_TRUE(store.List("", true).empty());

  TabArchiveRecord pair = pair_without_layout;
  pair.split_layout = "vertical";
  pair.split_ratio = 0.4;
  EXPECT_TRUE(pair.IsValid());
  EXPECT_TRUE(store.AddPending(pair));
}

// Mac deleteTabArchiveData (LocalStore+TabArchive.swift:124-128).
TEST_F(TabArchiveStoreTest, RemoveProfileTakesItsRecordsSettingAndActivity) {
  TabArchiveStore store;
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.AddPending(Single("gone", "P2", 1)));
  ASSERT_TRUE(store.AddPending(Single("kept", "Default", 2)));
  ASSERT_TRUE(store.SetPreference("P2", 720, 10));
  ASSERT_TRUE(store.SetPreference("Default", 1440, 10));
  const std::string p2 = TabArchiveActivityKey("P2", "s", "https://a/");
  const std::string def = TabArchiveActivityKey("Default", "s", "https://a/");
  ASSERT_TRUE(store.UpsertActivity({{p2, {"P2", 5}}, {def, {"Default", 6}}}));

  ASSERT_TRUE(store.RemoveProfile("P2"));
  EXPECT_EQ(Ids(store.List("", true)), (std::vector<std::string>{"kept"}));
  EXPECT_EQ(Minutes(store, "P2"), 0);
  EXPECT_EQ(Minutes(store, "Default"), 1440);
  EXPECT_EQ(store.Activity({p2, def}),
            (std::map<std::string, int64_t>{{def, 6}}));
}

std::string Bytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

// A file that is not a database is never opened, emptied or rebuilt: the
// browser goes on without the archive.
TEST_F(TabArchiveStoreTest, AFileThatIsNotADatabaseIsLeftAsItIs) {
  const fs::path file = root_ / "a" / "TabArchive.sqlite";
  std::string garbage = "this is not a database";
  garbage.resize(4096, '\x5A');
  {
    std::ofstream out(file, std::ios::binary);
    out << garbage;
  }
  TabArchiveStore store;
  EXPECT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kUnreadable);
  EXPECT_FALSE(store.is_open());
  EXPECT_FALSE(store.Preference("Default").has_value());
  EXPECT_FALSE(store.SetPreference("Default", 720, 1));
  store.Close();
  EXPECT_EQ(Bytes(file), garbage);
  EXPECT_FALSE(fs::exists(root_ / "a" / "TabArchive.sqlite-wal"));
}

// A newer Phi's file (a higher format number) is not opened or changed.
TEST_F(TabArchiveStoreTest, ANewerFormatIsLeftAsItIs) {
  const fs::path file = root_ / "a" / "TabArchive.sqlite";
  {
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open(file.c_str(), &db), SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(db,
                           "CREATE TABLE future (x INTEGER);"
                           "PRAGMA user_version=2;",
                           nullptr, nullptr, nullptr),
              SQLITE_OK);
    sqlite3_close(db);
  }
  const std::string before = Bytes(file);
  TabArchiveStore store;
  EXPECT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kNewerFormat);
  EXPECT_FALSE(store.is_open());
  store.Close();
  EXPECT_EQ(Bytes(file), before);
}

// Each data account has its own file, in the localDB directory of its core
// store (Windows <account>/localDB/TabArchive.sqlite).
TEST_F(TabArchiveStoreTest, EachAccountHasItsOwnFileBesideItsCoreStore) {
  const std::string user_data = root_.string();
  std::string guest_dir;
  std::string account_dir;
  {
    store::LocalStore core;
    ASSERT_EQ(port::OpenAccountStore(core, user_data + "/Phi",
                                     port::kGuestAccountId, &guest_dir),
              store::LocalStore::OpenResult::kOk);
  }
  {
    store::LocalStore core;
    ASSERT_EQ(port::OpenAccountStore(core, user_data + "/Phi", "acct-1",
                                     &account_dir),
              store::LocalStore::OpenResult::kOk);
  }
  EXPECT_EQ(TabArchiveDirectory(user_data, ""), guest_dir + "/localDB");
  EXPECT_EQ(TabArchiveDirectory(user_data, "acct-1"), account_dir + "/localDB");

  TabArchiveStore store;
  ASSERT_EQ(store.Open(TabArchiveDirectory(user_data, "acct-1")),
            TabArchiveStore::OpenResult::kOk);
  ASSERT_TRUE(store.SetPreference("Default", 4320, 7));
  ASSERT_EQ(store.Open(TabArchiveDirectory(user_data, "")),
            TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(Minutes(store, "Default"), 0);
  EXPECT_TRUE(fs::exists(account_dir + "/localDB/TabArchive.sqlite"));
  EXPECT_TRUE(fs::exists(guest_dir + "/localDB/TabArchive.sqlite"));
  ASSERT_EQ(store.Open(TabArchiveDirectory(user_data, "acct-1")),
            TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(Minutes(store, "Default"), 4320);
}

}  // namespace
}  // namespace phi_client

namespace phi_client {
namespace {

// Mac posts tabArchiveChanged after every write of the records
// (LocalStore+TabArchive.swift:53, :69) and the account's store changes
// with an account switch: the store tells its listener after each.
TEST_F(TabArchiveStoreTest, EveryRecordWriteAndReopenIsTold) {
  TabArchiveStore store;
  int told = 0;
  store.SetOnRecordsChanged([&told] { ++told; });
  ASSERT_EQ(store.Open(Dir()), TabArchiveStore::OpenResult::kOk);
  EXPECT_EQ(told, 1);
  TabArchiveRecord record;
  record.id = "R";
  record.archived_at_ms = 1000;
  record.source_profile_id = "Default";
  record.source_space_id = "S";
  record.source_space_name = "S";
  record.members.push_back({"http://127.0.0.1/a", "A"});
  ASSERT_TRUE(store.AddPending(record));
  EXPECT_EQ(told, 2);
  ASSERT_TRUE(store.Finalize("R"));
  EXPECT_EQ(told, 3);
  store.Delete({"R"}, "");
  EXPECT_EQ(told, 4);
  ASSERT_TRUE(store.RemoveProfile("Default"));
  EXPECT_EQ(told, 5);
  // The setting and the uses are not the list.
  ASSERT_TRUE(store.SetPreference("Default", 720, 1));
  ASSERT_TRUE(store.UpsertActivity({{"k", {"Default", 5}}}));
  EXPECT_EQ(told, 5);
  store.Close();
  EXPECT_EQ(told, 6);
}

}  // namespace
}  // namespace phi_client
