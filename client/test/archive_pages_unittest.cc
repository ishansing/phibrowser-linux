// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Archived Tabs channel of the History page (ArchivePages) through its
// interface, with a real archive store on a temporary directory and fakes
// for the closes in flight and the Spaces. Mac: LocalArchiveProvider.swift
// (LAP), HistoryTypes.swift (HT), LocalStore+TabArchive.swift (LST).

#include "client/archive_pages.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/archive_restore.h"
#include "client/store/tab_archive_store.h"
#include "client/test/json_equal.h"
#include "client/test/message_list.h"
#include "gtest/gtest.h"
#include "third_party/sqlite/sqlite3.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr char kProfile[] = "Default";
constexpr char kOtherProfile[] = "Profile 1";
constexpr char kWork[] = "SPACE-WORK";
constexpr char kHome[] = "SPACE-HOME";
constexpr char kGone[] = "SPACE-GONE";
// A moment in ms since 1970; records are archived a minute apart after it.
constexpr int64_t kBase = 1'800'000'000'000;

class FakeArchivePort final : public ArchivePagesPort {
 public:
  TabArchiveStore* Store() override { return store_open ? &store : nullptr; }
  std::set<std::string> ClosingRecordIds() override { return closing; }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) override {
    if (!spaces_known) {
      return std::nullopt;
    }
    const auto found = spaces.find(profile_id);
    return found == spaces.end() ? std::map<std::string, std::string>()
                                 : found->second;
  }
  // Recorded; answered at once with `answer` when one is set, else held for
  // the test to answer later or never.
  void Restore(const std::vector<std::string>& ids,
               const std::string& target_space_id,
               std::function<void(const ArchiveRestoreResult&)> done) override {
    restores.push_back({ids, target_space_id, done});
    if (answer) {
      done(*answer);
    }
  }

  struct RestoreCall {
    std::vector<std::string> ids;
    std::string space;
    std::function<void(const ArchiveRestoreResult&)> done;
  };

  TabArchiveStore store;
  bool store_open = true;
  std::set<std::string> closing;
  bool spaces_known = true;
  std::map<std::string, std::map<std::string, std::string>> spaces;
  std::vector<RestoreCall> restores;
  std::optional<ArchiveRestoreResult> answer;
};

struct Member {
  std::string title;
  std::string url;
};

class ArchivePagesTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_archive_pages_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
    ASSERT_EQ(port_.store.Open(root_.string()),
              TabArchiveStore::OpenResult::kOk);
    port_.spaces[kProfile] = {{kWork, "Work"}, {kHome, "Home"}};
    pages_.AddPage(1, kProfile, false,
                   [this](const std::string& json) { posts_.push_back(json); });
  }
  void TearDown() override {
    port_.store.Close();
    fs::remove_all(root_);
  }

  // Writes a finalized record `id` archived `minute` minutes after kBase.
  void Add(const std::string& id,
           int minute,
           const std::vector<Member>& members,
           const std::string& space = kWork,
           const std::string& profile = kProfile,
           bool pending = false) {
    TabArchiveRecord record;
    record.id = id;
    record.archived_at_ms = kBase + (int64_t{minute} * 60'000);
    record.source_profile_id = profile;
    record.source_space_id = space;
    record.source_space_name = space == kGone ? "Old Space" : space;
    for (const Member& member : members) {
      record.members.push_back({member.url, member.title});
    }
    if (members.size() > 1) {
      record.split_layout = "vertical";
      record.split_ratio = 0.5;
    }
    ASSERT_TRUE(port_.store.AddPending(record));
    if (!pending) {
      ASSERT_TRUE(port_.store.Finalize(id));
    }
  }

  // Sends an archive_query with these members; `begin` and `end` in s.
  void Query(int64_t id,
             const std::string& keyword = "",
             const std::string& host = "",
             const std::string& source = "",
             const std::string& cursor = "",
             double begin = 0,
             double end = 4'000'000'000,
             int limit = 150) {
    base::DictValue query;
    query.Set("keyword", keyword);
    query.Set("host", host);
    query.Set("begin", begin);
    query.Set("end", end);
    query.Set("source", source);
    query.Set("cursor", cursor);
    query.Set("limit", limit);
    base::DictValue message;
    message.Set("v", 1);
    message.Set("type", "archive_query");
    message.Set("id", static_cast<int>(id));
    message.Set("query", std::move(query));
    std::string json;
    base::JSONWriter::Write(base::Value(std::move(message)), &json);
    pages_.OnPageMessage(1, json);
  }

  // The last post, read.
  base::DictValue Last() const {
    EXPECT_FALSE(posts_.empty());
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(posts_.empty() ? "{}" : posts_.back());
    EXPECT_TRUE(dict.has_value());
    return dict ? std::move(*dict) : base::DictValue();
  }
  int Status() const { return Last().FindInt("status").value_or(-1); }
  // The entries of the last reply's result list `key`, copied.
  std::vector<base::DictValue> Entries(const char* key) const {
    std::vector<base::DictValue> out;
    const base::DictValue reply = Last();
    const base::DictValue* result = reply.FindDict("result");
    const base::ListValue* list = result ? result->FindList(key) : nullptr;
    if (list) {
      for (const base::Value& item : *list) {
        out.push_back(item.GetDict().Clone());
      }
    }
    return out;
  }
  // The ids of the last reply's records, in order.
  std::vector<std::string> Ids() const {
    std::vector<std::string> ids;
    for (const base::DictValue& item : Entries("archives")) {
      ids.push_back(*item.FindString("id"));
    }
    return ids;
  }
  std::string NextCursor() const {
    const base::DictValue reply = Last();
    const base::DictValue* result = reply.FindDict("result");
    const std::string* cursor =
        result ? result->FindString("nextCursor") : nullptr;
    return cursor ? *cursor : "<none>";
  }
  // The last reply's source Spaces as "id=name".
  std::vector<std::string> Sources() const {
    std::vector<std::string> out;
    for (const base::DictValue& item : Entries("sources")) {
      out.push_back(*item.FindString("id") + "=" + *item.FindString("name"));
    }
    return out;
  }
  // A record of the last reply by id.
  base::DictValue Item(const std::string& id) const {
    for (base::DictValue& item : Entries("archives")) {
      if (*item.FindString("id") == id) {
        return std::move(item);
      }
    }
    ADD_FAILURE() << "no record " << id;
    return base::DictValue();
  }

  fs::path root_;
  FakeArchivePort port_;
  ArchivePages pages_{port_};
  std::vector<std::string> posts_;
};

// LST:12-22 sorted newest first; LAP:83 pending included.
TEST_F(ArchivePagesTest, RecordsAreNewestFirstPendingIncluded) {
  Add("A", 1, {{"Alpha", "http://127.0.0.1/a"}});
  Add("B", 3, {{"Beta", "http://127.0.0.1/b"}});
  Add("C", 2, {{"Gamma", "http://127.0.0.1/c"}}, kWork, kProfile,
      /*pending=*/true);
  Query(5);
  EXPECT_EQ(Status(), 0);
  EXPECT_EQ(Last().FindInt("id"), 5);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"B", "C", "A"}));
  EXPECT_EQ(NextCursor(), "");
}

// Times far outside the store's range are bounds, not overflows.
TEST_F(ArchivePagesTest, HugeOrNegativeTimesAreBounds) {
  Add("A", 1, {{"Alpha", "http://127.0.0.1/a"}});
  Query(1, "", "", "", "", 0, 1e300);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"A"}));
  Query(2, "", "", "", "", 1e300, 1e301);
  EXPECT_EQ(Ids(), std::vector<std::string>());
  Query(3, "", "", "", "", -1e300, 1e300);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"A"}));
}

// LAP:85, :89: a record whose close is still running is hidden.
TEST_F(ArchivePagesTest, ARecordWhoseCloseIsInFlightIsHidden) {
  Add("A", 1, {{"Alpha", "http://127.0.0.1/a"}}, kWork, kProfile, true);
  Add("B", 2, {{"Beta", "http://127.0.0.1/b"}}, kWork, kProfile, true);
  port_.closing = {"B"};
  Query(1);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"A"}));
}

// LAP:83: only the page's profile.
TEST_F(ArchivePagesTest, AnotherProfilesRecordsAreNeverListed) {
  Add("A", 1, {{"Alpha", "http://127.0.0.1/a"}});
  Add("X", 2, {{"Other", "http://127.0.0.1/x"}}, kWork, kOtherProfile);
  Query(1);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"A"}));
}

// HT:146-153: every word, case- and diacritic-insensitive, in title + " " +
// url.
TEST_F(ArchivePagesTest, KeywordMatchesEveryWordIgnoringCaseAndAccents) {
  Add("A", 1, {{"Caf\xc3\xa9 Menu", "http://127.0.0.1/food"}});
  Add("B", 2, {{"Cafe", "http://127.0.0.1/drink"}});
  Add("C", 3, {{"Menu", "http://127.0.0.1/cafe"}});
  Query(1, "cafe MENU");
  EXPECT_EQ(Ids(), (std::vector<std::string>{"C", "A"}));
  Query(2, "CAF\xc3\x89");
  EXPECT_EQ(Ids(), (std::vector<std::string>{"C", "B", "A"}));
  Query(3, "food drink");
  EXPECT_TRUE(Ids().empty());
}

// LAP:91: a split matches when one member matches, and is shown whole.
TEST_F(ArchivePagesTest, ASplitMatchingByItsSecondMemberIsShownWhole) {
  Add("S", 1,
      {{"Left", "http://127.0.0.1/l"}, {"Zebra", "http://127.0.0.1/r"}});
  Add("A", 2, {{"Alpha", "http://127.0.0.1/a"}});
  Query(1, "zebra");
  EXPECT_EQ(Ids(), (std::vector<std::string>{"S"}));
  const base::DictValue item = Item("S");
  const base::ListValue* members = item.FindList("members");
  ASSERT_TRUE(members);
  ASSERT_EQ(members->size(), 2u);
  EXPECT_EQ(*(*members)[0].GetDict().FindString("title"), "Left");
  EXPECT_EQ(*(*members)[1].GetDict().FindString("url"), "http://127.0.0.1/r");
  EXPECT_EQ(*item.FindString("layout"), "vertical");
}

// HT:120-132, :148: the member's host exactly; no subdomain; file: never.
TEST_F(ArchivePagesTest, HostMatchesExactlyNoSubdomainNoFile) {
  Add("A", 1, {{"A", "https://example.com/a"}});
  Add("B", 2, {{"B", "https://www.example.com/b"}});
  Add("C", 3, {{"C", "file:///tmp/example.com"}});
  Add("D", 4, {{"D", "http://EXAMPLE.com./d"}});
  Query(1, "", "example.com");
  EXPECT_EQ(Ids(), (std::vector<std::string>{"D", "A"}));
  Query(2, "", "https://Example.COM/path");
  EXPECT_EQ(Ids(), (std::vector<std::string>{"D", "A"}));
}

// HT:120-128: a host that is not one asks nothing (status 2, reason host).
TEST_F(ArchivePagesTest, AnUnusableHostIsRefused) {
  Add("A", 1, {{"A", "https://example.com/a"}});
  Query(4, "", "*.example.com");
  EXPECT_EQ(Status(), 2);
  EXPECT_EQ(*Last().FindString("reason"), "host");
  EXPECT_EQ(Last().Find("result")->is_none(), true);
  Query(5, "", "ftp://example.com");
  EXPECT_EQ(Status(), 2);
}

// HT:147: begin <= archived < end; begin 0 is no lower bound (HT:104).
TEST_F(ArchivePagesTest, TheDateRangeIncludesBeginAndExcludesEnd) {
  Add("A", 0, {{"A", "http://127.0.0.1/a"}});
  Add("B", 1, {{"B", "http://127.0.0.1/b"}});
  Add("C", 2, {{"C", "http://127.0.0.1/c"}});
  const double minute_1 = (kBase + 60'000) / 1000.0;
  const double minute_2 = (kBase + 120'000) / 1000.0;
  Query(1, "", "", "", "", minute_1, minute_2);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"B"}));
  Query(2, "", "", "", "", 0, minute_2);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"B", "A"}));
}

// HT:62-74: a source Space matches its records.
TEST_F(ArchivePagesTest, TheSourceSpaceFilterKeepsThatSpacesRecords) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}}, kWork);
  Add("B", 2, {{"B", "http://127.0.0.1/b"}}, kHome);
  Add("C", 3, {{"C", "http://127.0.0.1/c"}}, kGone);
  Query(1, "", "", kGone);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"C"}));
  Query(2, "", "", kWork);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"A"}));
}

// LAP:65-72, :102-114: one entry per source Space, the live name or the
// stored one marked "(Deleted)", sorted by name; each record carries its
// Space's name and whether it is there (HT:35-51).
TEST_F(ArchivePagesTest, SourceSpacesAreDistinctSortedAndMarkTheDeleted) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}}, kWork);
  Add("B", 2, {{"B", "http://127.0.0.1/b"}}, kHome);
  Add("C", 3, {{"C", "http://127.0.0.1/c"}}, kGone);
  Add("D", 4, {{"D", "http://127.0.0.1/d"}}, kWork, kProfile, true);
  port_.closing = {"D"};
  Query(1);
  EXPECT_EQ(Sources(), (std::vector<std::string>{
                           "SPACE-HOME=Home", "SPACE-GONE=Old Space (Deleted)",
                           "SPACE-WORK=Work"}));
  EXPECT_EQ(*Item("C").FindString("spaceName"), "Old Space (Deleted)");
  EXPECT_EQ(Item("C").FindBool("spaceAvailable"), false);
  EXPECT_EQ(*Item("A").FindString("spaceName"), "Work");
  EXPECT_EQ(Item("A").FindBool("spaceAvailable"), true);
  EXPECT_EQ(*Item("A").FindString("spaceId"), kWork);
}

// Answer 7: without the complete Space list nothing is marked deleted.
TEST_F(ArchivePagesTest, WithoutTheCompleteSpaceListNothingIsMarked) {
  Add("C", 3, {{"C", "http://127.0.0.1/c"}}, kGone);
  port_.spaces_known = false;
  Query(1);
  EXPECT_EQ(Sources(), (std::vector<std::string>{"SPACE-GONE=Old Space"}));
  EXPECT_EQ(*Item("C").FindString("spaceName"), "Old Space");
}

// Mac localizedStandardCompare: numbers by value, case ignored.
TEST_F(ArchivePagesTest, SourceSpacesSortNumbersByValue) {
  port_.spaces[kProfile] = {{"S10", "space 10"}, {"S9", "Space 9"}};
  Add("A", 1, {{"A", "http://127.0.0.1/a"}}, "S10");
  Add("B", 2, {{"B", "http://127.0.0.1/b"}}, "S9");
  Query(1);
  EXPECT_EQ(Sources(),
            (std::vector<std::string>{"S9=Space 9", "S10=space 10"}));
}

// HT:282-292, LAP:25-35: pages of at most 150 from one snapshot; a record
// written meanwhile does not shift the next page.
TEST_F(ArchivePagesTest, PagesOf150ComeFromOneSnapshot) {
  for (int i = 0; i < 151; ++i) {
    Add("R" + std::to_string(i), i, {{"T", "http://127.0.0.1/t"}});
  }
  Query(1, "", "", "", "", 0, 4'000'000'000, 500);
  EXPECT_EQ(Ids().size(), 150u);
  EXPECT_EQ(Ids().front(), "R150");
  const std::string cursor = NextCursor();
  ASSERT_FALSE(cursor.empty());
  Add("NEW", 200, {{"T", "http://127.0.0.1/t"}});
  Query(2, "", "", "", cursor);
  EXPECT_EQ(Status(), 0);
  EXPECT_EQ(Ids(), (std::vector<std::string>{"R0"}));
  EXPECT_EQ(NextCursor(), "");
}

// LAP:28, :32, HT:190-192: only the last three snapshots are kept; the
// cursor of a dropped one is stale (status 3).
TEST_F(ArchivePagesTest, ADroppedSnapshotsCursorIsStale) {
  for (int i = 0; i < 3; ++i) {
    Add("R" + std::to_string(i), i, {{"T", "http://127.0.0.1/t"}});
  }
  Query(1, "", "", "", "", 0, 4'000'000'000, 1);
  const std::string first = NextCursor();
  Query(2, "", "", "", "", 0, 4'000'000'000, 1);
  Query(3, "", "", "", "", 0, 4'000'000'000, 1);
  Query(4, "", "", "", "", 0, 4'000'000'000, 1);
  Query(5, "", "", "", first, 0, 4'000'000'000, 1);
  EXPECT_EQ(Status(), 3);
  Query(6, "", "", "", "garbage");
  EXPECT_EQ(Status(), 3);
}

// LAP:21-23, :82, :84: no open store of the account: unavailable.
TEST_F(ArchivePagesTest, AClosedStoreAnswersUnavailable) {
  port_.store_open = false;
  Query(1);
  EXPECT_EQ(Status(), 6);
  EXPECT_TRUE(Last().Find("result")->is_none());
}

// An Incognito window's page is refused (status 1).
TEST_F(ArchivePagesTest, AnIncognitoPageIsRefused) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  pages_.AddPage(2, kProfile, true,
                 [this](const std::string& json) { posts_.push_back(json); });
  posts_.clear();
  pages_.OnPageMessage(
      2, R"({"v":1,"type":"archive_query","id":3,"query":{"keyword":"",)"
         R"("host":"","begin":0,"end":4000000000,"source":"","cursor":"",)"
         R"("limit":150}})");
  EXPECT_EQ(Status(), 1);
  EXPECT_TRUE(Last().Find("result")->is_none());
}

// What is not an archive query is dropped.
TEST_F(ArchivePagesTest, OtherMessagesAreDropped) {
  posts_.clear();
  pages_.OnPageMessage(1, R"({"v":1,"type":"history_query","id":1})");
  pages_.OnPageMessage(1, R"({"v":2,"type":"archive_query","id":1})");
  pages_.OnPageMessage(1, R"({"v":1,"type":"archive_query","id":0,)"
                          R"("query":{}})");
  pages_.OnPageMessage(7, R"({"v":1,"type":"archive_query","id":1})");
  EXPECT_TRUE(posts_.empty());
}

// NHVC:45-48: the store changed: every page is told; an Incognito window's
// page shows no list and is not.
TEST_F(ArchivePagesTest, ArchivesChangedReachesThePages) {
  std::vector<std::string> incognito;
  pages_.AddPage(2, kProfile, true, [&incognito](const std::string& json) {
    incognito.push_back(json);
  });
  posts_.clear();
  pages_.OnArchivesChanged();
  ASSERT_EQ(posts_.size(), 1u);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"archive_changed"})", posts_[0]));
  EXPECT_TRUE(incognito.empty());
}

// The page is told its sub-page when it is ready and when it changes, never
// before it is ready (shell header rule 58 drops such posts).
TEST_F(ArchivePagesTest, TheSubPageIsToldAtReadyAndOnChange) {
  posts_.clear();
  pages_.SetPageSubpage(1, /*archived=*/true);
  EXPECT_TRUE(posts_.empty());
  pages_.OnPageReady(1);
  ASSERT_EQ(posts_.size(), 1u);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_subpage","subpage":"archived"})",
                     posts_[0]));
  pages_.SetPageSubpage(1, true);
  EXPECT_EQ(posts_.size(), 1u);
  pages_.SetPageSubpage(1, false);
  ASSERT_EQ(posts_.size(), 2u);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_subpage","subpage":"visits"})",
                     posts_[1]));
  pages_.OnPageReady(1);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_subpage","subpage":"visits"})",
                     posts_.back()));
}

// A removed page is told nothing more.
TEST_F(ArchivePagesTest, ARemovedPageIsToldNothing) {
  pages_.RemovePage(1);
  posts_.clear();
  pages_.OnArchivesChanged();
  pages_.OnPageReady(1);
  Query(1);
  EXPECT_TRUE(posts_.empty());
}

// ---- Delete and its confirmation -----------------------------------------

// The ids the store holds for `profile`.
std::set<std::string> Held(TabArchiveStore& store, const std::string& profile) {
  std::set<std::string> ids;
  for (const TabArchiveRecord& record : store.List(profile, true)) {
    ids.insert(record.id);
  }
  return ids;
}

std::string DeleteMessage(int id, const std::vector<std::string>& ids) {
  std::string json = R"({"v":1,"type":"archive_delete","id":)" +
                     std::to_string(id) + R"(,"ids":[)";
  for (size_t i = 0; i < ids.size(); ++i) {
    json += (i ? ",\"" : "\"") + ids[i] + "\"";
  }
  return json + "]}";
}

// LAP:37-42, LST:56-71: only the page's profile's ids go; removed and missing
// are reported.
TEST_F(ArchivePagesTest, ADeleteRemovesThisProfilesIdsAndReportsTheMissing) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Add("B", 2, {{"B", "http://127.0.0.1/b"}});
  Add("X", 3, {{"X", "http://127.0.0.1/x"}}, kWork, kOtherProfile);
  Query(1);
  pages_.OnPageMessage(1, DeleteMessage(7, {"A", "X", "NOPE"}));
  EXPECT_EQ(posts_.back(),
            R"({"id":7,"result":{"alreadyGone":["NOPE","X"],"deleted":["A"],)"
            R"("failed":[]},"status":0,"type":"archive_deleted","v":1})");
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"B"}));
  EXPECT_EQ(Held(port_.store, kOtherProfile), (std::set<std::string>{"X"}));
}

// LAP:38, HT:197-199: more than 500 are refused (status 5); 500 are not.
TEST_F(ArchivePagesTest, MoreThan500IdsAreRefused) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  std::vector<std::string> ids{"A"};
  for (int i = 0; i < 500; ++i) {
    ids.push_back("N" + std::to_string(i));
  }
  pages_.OnPageMessage(1, DeleteMessage(2, ids));
  EXPECT_EQ(Status(), 5);
  EXPECT_TRUE(Last().Find("result")->is_none());
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"A"}));
  ids.pop_back();
  pages_.OnPageMessage(1, DeleteMessage(3, ids));
  EXPECT_EQ(Status(), 0);
  EXPECT_TRUE(Held(port_.store, kProfile).empty());
}

// LAP:39: a closed store refuses.
TEST_F(ArchivePagesTest, ADeleteWithTheStoreClosedIsRefused) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  port_.store_open = false;
  pages_.OnPageMessage(1, DeleteMessage(2, {"A"}));
  EXPECT_EQ(Status(), 6);
  EXPECT_EQ(*Last().FindString("type"), "archive_deleted");
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"A"}));
}

// LAP:21-23, :39: the store the page listed from was switched away (another
// account): refused, nothing deleted.
TEST_F(ArchivePagesTest, ADeleteAfterTheStoreWasSwitchedIsRefused) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  const fs::path other = root_ / "other";
  fs::create_directories(other);
  ASSERT_EQ(port_.store.Open(other.string()), TabArchiveStore::OpenResult::kOk);
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  pages_.OnPageMessage(1, DeleteMessage(2, {"A"}));
  EXPECT_EQ(Status(), 6);
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"A"}));
  // Listing the new store makes it the page's.
  Query(3);
  pages_.OnPageMessage(1, DeleteMessage(4, {"A"}));
  EXPECT_EQ(Status(), 0);
  EXPECT_TRUE(Held(port_.store, kProfile).empty());
}

// LST:60: a write that fails is the request failing (Mac's throw,
// NativeHistoryModel.swift:484-488), not records that were missing.
TEST_F(ArchivePagesTest, AFailedWriteFailsTheRequest) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  sqlite3* db = nullptr;
  const std::string file = (root_ / "TabArchive.sqlite").string();
  ASSERT_EQ(sqlite3_open(file.c_str(), &db), SQLITE_OK);
  ASSERT_EQ(sqlite3_exec(db,
                         "CREATE TRIGGER keep BEFORE DELETE ON tabArchive "
                         "BEGIN SELECT RAISE(ABORT, 'kept'); END;",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  sqlite3_close(db);
  pages_.OnPageMessage(1, DeleteMessage(2, {"A"}));
  EXPECT_EQ(Status(), 6);
  EXPECT_TRUE(Last().Find("result")->is_none());
}

// LST:69: every page is told, the deleting one before its answer, so that
// its busy guard ignores the offer (NativeHistoryModel.swift:256-257).
TEST_F(ArchivePagesTest, ADeleteTellsThePagesBeforeItAnswers) {
  std::vector<std::string> other;
  pages_.AddPage(2, kProfile, false,
                 [&other](const std::string& json) { other.push_back(json); });
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  port_.store.SetOnRecordsChanged([this] { pages_.OnArchivesChanged(); });
  posts_.clear();
  pages_.OnPageMessage(1, DeleteMessage(2, {"A"}));
  port_.store.SetOnRecordsChanged(nullptr);
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{R"({"v":1,"type":"archive_changed"})"}),
      other));
  ASSERT_EQ(posts_.size(), 2u);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"archive_changed"})", posts_[0]));
  EXPECT_EQ(*Last().FindString("type"), "archive_deleted");
}

// Choice (as for queries): an Incognito window's page deletes nothing and is
// not asked.
TEST_F(ArchivePagesTest, AnIncognitoPageDeletesNothing) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  int asked = 0;
  std::vector<std::string> posts;
  pages_.AddPage(
      2, kProfile, true,
      [&posts](const std::string& json) { posts.push_back(json); },
      [&asked](int, int64_t) { ++asked; });
  pages_.OnPageMessage(2, DeleteMessage(2, {"A"}));
  pages_.OnPageMessage(
      2, R"({"v":1,"type":"archive_confirm_delete","id":3,"count":1})");
  EXPECT_EQ(asked, 0);
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{R"({"id":2,"result":null,"status":1,)"
                                R"("type":"archive_deleted","v":1})",
                                R"({"v":1,"type":"archive_confirmed","id":3,)"
                                R"("confirmed":false})"}),
      posts));
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"A"}));
}

// Mac NativeHistoryViewController.swift:74-96: the confirmation is asked for
// the page and answered to it. Choice: without a way to ask it is declined.
TEST_F(ArchivePagesTest, TheConfirmationIsAskedAndAnswered) {
  std::vector<std::pair<int, int64_t>> asked;
  std::vector<std::string> posts;
  pages_.AddPage(
      2, kProfile, false,
      [&posts](const std::string& json) { posts.push_back(json); },
      [&asked](int count, int64_t request) {
        asked.emplace_back(count, request);
      });
  pages_.OnPageMessage(
      2, R"({"v":1,"type":"archive_confirm_delete","id":9,"count":3})");
  EXPECT_EQ(asked, (std::vector<std::pair<int, int64_t>>{{3, 9}}));
  EXPECT_TRUE(posts.empty());
  pages_.OnDeleteConfirmed(2, 9, true);
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{R"({"v":1,"type":"archive_confirmed","id":9,)"
                                R"("confirmed":true})"}),
      posts));
  posts_.clear();
  pages_.OnPageMessage(
      1, R"({"v":1,"type":"archive_confirm_delete","id":4,"count":1})");
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{R"({"v":1,"type":"archive_confirmed","id":4,)"
                                R"("confirmed":false})"}),
      posts_));
}

// Choice: what is not a well-formed message is dropped, as for queries.
TEST_F(ArchivePagesTest, BadDeleteAndConfirmMessagesAreDropped) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  posts_.clear();
  for (const char* message : {
           R"({"v":1,"type":"archive_delete","id":2,"ids":[]})",
           R"({"v":1,"type":"archive_delete","id":2,"ids":["A",1]})",
           R"({"v":1,"type":"archive_delete","id":2,"ids":"A"})",
           R"({"v":1,"type":"archive_delete","id":0,"ids":["A"]})",
           R"({"v":1,"type":"archive_confirm_delete","id":2,"count":0})",
           R"({"v":1,"type":"archive_confirm_delete","id":2,"count":501})",
           R"({"v":1,"type":"archive_confirm_delete","id":2,"count":1.5})",
       }) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(posts_.empty());
  EXPECT_EQ(Held(port_.store, kProfile), (std::set<std::string>{"A"}));
}

// ---- Restore (Mac LocalArchiveProvider.swift:48-79) -----------------------

std::string RestoreMessage(int64_t id,
                           const std::string& ids_json,
                           const std::string& space) {
  return R"({"v":1,"type":"archive_restore","id":)" + std::to_string(id) +
         R"(,"ids":)" + ids_json + R"(,"space":")" + space + R"("})";
}

std::string Restored(int64_t id,
                     const std::string& restored_json,
                     const std::string& error) {
  return R"({"error":")" + error + R"(","id":)" + std::to_string(id) +
         R"(,"restored":)" + restored_json +
         R"(,"type":"archive_restored","v":1})";
}

// LAP:74-79: the profile's Spaces, sorted by name (Mac
// localizedStandardCompare); another profile's are not among them; none
// when the list cannot be known. Agent and Incognito Spaces are never
// stored, so SpacesOf never names one.
TEST_F(ArchivePagesTest, TheRestoreSpacesAreTheProfilesSortedByName) {
  port_.spaces[kOtherProfile] = {{"SPACE-OTHER", "Another"}};
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Query(1);
  std::vector<std::string> spaces;
  for (const base::DictValue& item : Entries("restoreSpaces")) {
    spaces.push_back(*item.FindString("id") + "=" + *item.FindString("name"));
  }
  EXPECT_EQ(spaces,
            (std::vector<std::string>{"SPACE-HOME=Home", "SPACE-WORK=Work"}));
  port_.spaces_known = false;
  Query(2);
  EXPECT_TRUE(Entries("restoreSpaces").empty());
  EXPECT_EQ(Status(), 0);
}

// A restore reaches the port with its ids and Space; the answer reaches the
// page with the request's id.
TEST_F(ArchivePagesTest, ARestoreReachesThePortAndItsAnswerThePage) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Add("B", 2, {{"B", "http://127.0.0.1/b"}});
  port_.answer = ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}};
  pages_.OnPageMessage(1, RestoreMessage(7, R"(["A","B"])", kHome));
  ASSERT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(port_.restores[0].ids, (std::vector<std::string>{"A", "B"}));
  EXPECT_EQ(port_.restores[0].space, kHome);
  EXPECT_EQ(posts_,
            (std::vector<std::string>{Restored(7, R"(["A"])", "none")}));
}

// The answer may come later; each error by its name (HistoryTypes.swift:
// 180-215).
TEST_F(ArchivePagesTest, ALaterAnswerCarriesTheErrorsName) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  const std::vector<std::pair<ArchiveRestoreError, std::string>> errors = {
      {ArchiveRestoreError::kUnsafeUrl, "unsafeURL"},
      {ArchiveRestoreError::kMissingProfile, "missingProfile"},
      {ArchiveRestoreError::kUnavailable, "unavailable"},
      {ArchiveRestoreError::kArchiveSpaceMissing, "archiveSpaceMissing"},
  };
  int64_t id = 10;
  for (const auto& [error, name] : errors) {
    posts_.clear();
    pages_.OnPageMessage(1, RestoreMessage(id, R"(["A"])", kWork));
    EXPECT_TRUE(posts_.empty());
    ASSERT_FALSE(port_.restores.empty());
    port_.restores.back().done(ArchiveRestoreResult{error, {}});
    EXPECT_EQ(posts_, (std::vector<std::string>{Restored(id, "[]", name)}));
    ++id;
  }
}

// An Incognito window's page restores nothing (as its reads, status 1).
TEST_F(ArchivePagesTest, ARestoreFromAnIncognitoPageIsRefused) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  std::vector<std::string> posts;
  pages_.AddPage(2, kProfile, true,
                 [&posts](const std::string& json) { posts.push_back(json); });
  pages_.OnPageMessage(2, RestoreMessage(3, R"(["A"])", kWork));
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(posts,
            (std::vector<std::string>{Restored(3, "[]", "missingProfile")}));
}

// Choice: only the page's own profile's records are passed on (Mac's page
// restores records of its profile, NativeHistoryModel.swift:583); with none
// left the request is unavailable (TabArchiveCoordinator.swift:520).
TEST_F(ArchivePagesTest, RecordsOfAnotherProfileAreNotRestored) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  Add("X", 2, {{"X", "http://127.0.0.1/x"}}, kWork, kOtherProfile);
  pages_.OnPageMessage(1, RestoreMessage(4, R"(["X","A"])", kWork));
  ASSERT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(port_.restores[0].ids, (std::vector<std::string>{"A"}));
  pages_.OnPageMessage(1, RestoreMessage(5, R"(["X","GONE"])", kWork));
  EXPECT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(posts_.back(), Restored(5, "[]", "unavailable"));
  port_.store_open = false;
  pages_.OnPageMessage(1, RestoreMessage(6, R"(["A"])", kWork));
  EXPECT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(posts_.back(), Restored(6, "[]", "unavailable"));
}

TEST_F(ArchivePagesTest, ALateRestoreAnswerForARemovedPageIsDropped) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  pages_.OnPageMessage(1, RestoreMessage(7, R"(["A"])", kWork));
  pages_.RemovePage(1);
  ASSERT_FALSE(port_.restores.empty());
  port_.restores.back().done(
      ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}});
  EXPECT_TRUE(posts_.empty());
  // Added again under the same id: still not the page that asked.
  pages_.AddPage(1, kProfile, false,
                 [this](const std::string& json) { posts_.push_back(json); });
  pages_.OnPageMessage(1, RestoreMessage(8, R"(["A"])", kWork));
  pages_.RemovePage(1);
  pages_.AddPage(1, kProfile, false,
                 [this](const std::string& json) { posts_.push_back(json); });
  ASSERT_FALSE(port_.restores.empty());
  port_.restores.back().done(
      ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}});
  EXPECT_TRUE(posts_.empty());
}

TEST_F(ArchivePagesTest, ARestoreAnswerAfterThePageWasReadyAgainIsDropped) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  pages_.OnPageMessage(1, RestoreMessage(7, R"(["A"])", kWork));
  pages_.OnPageReady(1);
  posts_.clear();
  ASSERT_FALSE(port_.restores.empty());
  port_.restores.back().done(
      ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}});
  EXPECT_TRUE(posts_.empty());
}

TEST_F(ArchivePagesTest, ARestoreAnswerAfterThePageChangedProfileIsDropped) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  pages_.OnPageMessage(1, RestoreMessage(7, R"(["A"])", kWork));
  pages_.AddPage(1, kOtherProfile, false,
                 [this](const std::string& json) { posts_.push_back(json); });
  ASSERT_FALSE(port_.restores.empty());
  port_.restores.back().done(
      ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}});
  EXPECT_TRUE(posts_.empty());
}

// The channel went (another archive source, the controller's end) before
// the answer: nothing is posted, nothing crashes.
TEST_F(ArchivePagesTest, ARestoreAnswerAfterTheChannelWentDoesNothing) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  std::vector<std::string> posts;
  auto pages = std::make_unique<ArchivePages>(port_);
  pages->AddPage(1, kProfile, false,
                 [&posts](const std::string& json) { posts.push_back(json); });
  pages->OnPageMessage(1, RestoreMessage(7, R"(["A"])", kWork));
  pages.reset();
  ASSERT_FALSE(port_.restores.empty());
  port_.restores.back().done(
      ArchiveRestoreResult{ArchiveRestoreError::kNone, {"A"}});
  EXPECT_TRUE(posts.empty());
}

// Choice: a restore message that is not well formed is dropped.
TEST_F(ArchivePagesTest, BadRestoreMessagesAreDropped) {
  Add("A", 1, {{"A", "http://127.0.0.1/a"}});
  for (
      const char* message : {
          R"({"v":1,"type":"archive_restore","id":2,"ids":[],"space":"S"})",
          R"({"v":1,"type":"archive_restore","id":2,"ids":["A",1],"space":"S"})",
          R"({"v":1,"type":"archive_restore","id":2,"ids":["A"]})",
          R"({"v":1,"type":"archive_restore","id":2,"ids":["A"],"space":""})",
          R"({"v":1,"type":"archive_restore","id":0,"ids":["A"],"space":"S"})",
      }) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(posts_.empty());
  EXPECT_TRUE(port_.restores.empty());
}

}  // namespace
}  // namespace phi_client
