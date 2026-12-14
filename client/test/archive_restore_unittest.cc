// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Archived Tabs restore through its interface,
// over the fake account, shell and framework of archive_restore_fakes.h and
// a real archive store in a temporary directory. Expected behaviour is
// Mac's TabArchiveCoordinator.restore (TabArchiveCoordinator.swift:511-575,
// TAC) and LocalArchiveProvider.restore (LocalArchiveProvider.swift:48-63,
// LAP) at 6a51b1a9.

#include "client/archive_restore.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/auto_archive.h"
#include "client/store/tab_archive_store.h"
#include "client/test/archive_restore_fakes.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"
#include "third_party/sqlite/sqlite3.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr int64_t kWindow = 21;
const char kProfile[] = "Default";
const char kSpace[] = "space-1";

// The answer that came; the tests assert that one came first.
ArchiveRestoreResult Got(const std::optional<ArchiveRestoreResult>& answer) {
  return answer.value_or(ArchiveRestoreResult{});
}

class ArchiveRestoreTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_archive_restore_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "a");
    fs::create_directories(root_ / "b");
    ASSERT_EQ(store_.Open((root_ / "a").string()),
              TabArchiveStore::OpenResult::kOk);
    port_.store = &store_;
    port_.loaded = {kProfile, "Other"};
    port_.spaces[kSpace] = {kProfile, "Work"};
    port_.spaces["space-2"] = {kProfile, "Home"};
    port_.spaces["space-other"] = {"Other", "Theirs"};
    port_.browser_for[kSpace] = kWindow;
    AutoArchiveWindow window;
    window.window = kWindow;
    window.profile_id = kProfile;
    window.space_id = kSpace;
    window.stored_space = true;
    AutoArchiveTab tab;
    tab.id = 1;
    tab.url = "https://live.test/";
    tab.title = "Live";
    window.tabs.push_back(tab);
    port_.windows[kWindow] = window;
  }
  void TearDown() override {
    restore_.Stop();
    store_.Close();
    fs::remove_all(root_);
  }

  // A record of `profile` with one page per URL; two or more make a split.
  TabArchiveRecord Record(const std::string& id,
                          std::vector<std::string> urls,
                          const std::string& profile = kProfile) {
    TabArchiveRecord record;
    record.id = id;
    record.archived_at_ms = 1000;
    record.source_profile_id = profile;
    record.source_space_id = kSpace;
    record.source_space_name = "Work";
    for (size_t i = 0; i < urls.size(); ++i) {
      record.members.push_back({urls[i], "Title " + id + std::to_string(i)});
    }
    if (urls.size() > 1) {
      record.split_layout = "vertical";
    }
    return record;
  }
  void Save(const TabArchiveRecord& record, bool finalize = true) {
    ASSERT_TRUE(store_.AddPending(record));
    if (finalize) {
      ASSERT_TRUE(store_.Finalize(record.id));
    }
  }
  std::set<std::string> StoredIds() {
    std::set<std::string> out;
    for (const TabArchiveRecord& record : store_.List("", true)) {
      out.insert(record.id);
    }
    return out;
  }
  // Restores and returns the answer; nullopt when none came (yet). A later
  // answer lands in `last_`.
  std::optional<ArchiveRestoreResult> Run(const std::vector<std::string>& ids,
                                          const std::string& space = kSpace) {
    last_.reset();
    restore_.Restore(ids, space, [this](const ArchiveRestoreResult& r) {
      ++answers_;
      last_ = r;
    });
    return last_;
  }

  fs::path root_;
  TabArchiveStore store_;
  ArchiveRestoreFakePort port_;
  ArchiveRestore restore_{port_};
  int answers_ = 0;
  std::optional<ArchiveRestoreResult> last_;
};

// Two records land; the first tab of the first record is activated
// (TAC:567) and both records leave the store (TAC:569).
TEST_F(ArchiveRestoreTest, TwoRecordsLandAndAreRemoved) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/"}));

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A", "B"}));
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{1, 501, 502}));
  EXPECT_EQ(port_.activations,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
  EXPECT_TRUE(port_.closes.empty());
  EXPECT_TRUE(StoredIds().empty());
  EXPECT_EQ(answers_, 1);
}

// Nothing was asked of the shell or the framework.
#define EXPECT_NOTHING_MADE()                    \
  do {                                           \
    EXPECT_TRUE(port_.browser_requests.empty()); \
    EXPECT_TRUE(port_.restores.empty());         \
    EXPECT_TRUE(port_.closes.empty());           \
  } while (false)

// A member whose address is not file, or http / https with a host,
// fails the request before anything is made (LAP:49; historyURLIsSafe,
// HistoryTypes.swift:299-302).
TEST_F(ArchiveRestoreTest, AnUnsafeMemberFailsTheRequest) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/", "javascript:alert(1)"}));

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnsafeUrl);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_NOTHING_MADE();
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A", "B"}));
}

// Which addresses are safe (HistoryTypes.swift:299-302).
TEST_F(ArchiveRestoreTest, OnlyFileAndHttpWithAHostAreSafe) {
  const std::vector<std::pair<std::string, bool>> cases = {
      {"https://a.test/x", true},
      {"HTTP://A.test", true},
      {"http://user@a.test:8080/", true},
      {"http://[::1]/", true},
      {"file:///tmp/a.html", true},
      {"FILE:///tmp/a.html", true},
      {"http:///path", false},
      {"https://", false},
      {"http:a.test", false},
      {"chrome://settings", false},
      {"about:blank", false},
      {"data:text/html,x", false},
      {"ftp://a.test/", false},
      {"no scheme", false},
      {"", false},
  };
  for (const auto& [url, safe] : cases) {
    SCOPED_TRACE(url);
    const std::string id = "R" + std::to_string(answers_);
    store_.Delete({}, "");
    TabArchiveRecord record = Record(id, {"https://ok.test/"});
    record.members[0].url = url;
    if (url.empty()) {
      // The store keeps no record without an address; the check still
      // must refuse one.
      continue;
    }
    Save(record);
    const std::optional<ArchiveRestoreResult> result = Run({id});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(Got(result).error == ArchiveRestoreError::kUnsafeUrl, !safe);
  }
}

// Records of two profiles: missingProfile (LAP:50-51, which Mac checks
// before the coordinator's unavailable, TAC:520-521).
TEST_F(ArchiveRestoreTest, RecordsOfTwoProfilesAreRefused) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/"}, "Other"));

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kMissingProfile);
  EXPECT_NOTHING_MADE();
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A", "B"}));
}

// The records' profile is not loaded: missingProfile (LAP:51).
TEST_F(ArchiveRestoreTest, AProfileThatIsNotLoadedIsRefused) {
  Save(Record("A", {"https://a.test/"}));
  port_.loaded = {"Other"};

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kMissingProfile);
  EXPECT_NOTHING_MADE();
}

// No open store: unavailable (LAP:52).
TEST_F(ArchiveRestoreTest, NoStoreIsUnavailable) {
  port_.store = nullptr;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  EXPECT_NOTHING_MADE();
}

// An id with no record is skipped; the others restore (TAC:517-519).
TEST_F(ArchiveRestoreTest, AnIdWithNoRecordIsSkipped) {
  Save(Record("A", {"https://a.test/"}));

  const std::optional<ArchiveRestoreResult> result = Run({"gone", "A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A"}));
  EXPECT_TRUE(StoredIds().empty());
}

// No id has a record: unavailable, nothing made (TAC:520).
TEST_F(ArchiveRestoreTest, NoRecordAtAllIsUnavailable) {
  const std::optional<ArchiveRestoreResult> result = Run({"gone"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  EXPECT_NOTHING_MADE();
}

// A pending record (its close settled with no write, so it is listed) is
// restored as Mac reads any record by id (TAC:517-519).
TEST_F(ArchiveRestoreTest, APendingRecordIsRestored) {
  Save(Record("A", {"https://a.test/"}), /*finalize=*/false);

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A"}));
  EXPECT_TRUE(StoredIds().empty());
}

// An id another request is restoring is left out of this one; a
// request left with none is unavailable (TAC:512-515).
TEST_F(ArchiveRestoreTest, AnIdInFlightIsLeftOut) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/"}));
  port_.hold_browser = true;
  ASSERT_FALSE(Run({"A"}));

  const std::optional<ArchiveRestoreResult> alone = Run({"A"});
  ASSERT_TRUE(alone.has_value());
  EXPECT_EQ(Got(alone).error, ArchiveRestoreError::kUnavailable);
  EXPECT_EQ(port_.browser_requests.size(), 1u);

  std::optional<ArchiveRestoreResult> second;
  restore_.Restore({"A", "B"}, kSpace,
                   [&second](const ArchiveRestoreResult& r) { second = r; });
  ASSERT_EQ(port_.pending_browser.size(), 2u);
  port_.AnswerBrowser(kWindow);
  port_.AnswerBrowser(kWindow);

  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(Got(second).restored, (std::set<std::string>{"B"}));
  EXPECT_TRUE(StoredIds().empty());
}

// The ids are free again once the request ended (TAC:515).
TEST_F(ArchiveRestoreTest, TheIdsAreFreeOnceTheRequestEnded) {
  Save(Record("A", {"https://a.test/"}));
  port_.browser_for.clear();  // The Browser cannot be had.
  ASSERT_TRUE(Run({"A"}));
  port_.browser_for[kSpace] = kWindow;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A"}));
}

// An id whose archive close is in flight is left out (TAC:512).
TEST_F(ArchiveRestoreTest, AnIdWhoseCloseIsInFlightIsLeftOut) {
  Save(Record("A", {"https://a.test/"}), /*finalize=*/false);
  Save(Record("B", {"https://b.test/"}));
  port_.closing = {"A"};

  const std::optional<ArchiveRestoreResult> both = Run({"A", "B"});
  ASSERT_TRUE(both.has_value());
  EXPECT_EQ(Got(both).restored, (std::set<std::string>{"B"}));
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));

  port_.browser_requests.clear();
  port_.restores.clear();
  const std::optional<ArchiveRestoreResult> alone = Run({"A"});
  ASSERT_TRUE(alone.has_value());
  EXPECT_EQ(Got(alone).error, ArchiveRestoreError::kUnavailable);
  EXPECT_NOTHING_MADE();
}

// The target Space deleted, of another profile, or not a stored Space
// (an agent Space never is): archiveSpaceMissing, nothing made
// (TAC:522-523; LAP:56-57).
TEST_F(ArchiveRestoreTest, ATargetThatIsNoSpaceOfTheProfileIsMissing) {
  Save(Record("A", {"https://a.test/"}));
  for (const std::string space : {"deleted", "space-other", "agent-1"}) {
    SCOPED_TRACE(space);
    port_.browser_for[space] = kWindow;
    const std::optional<ArchiveRestoreResult> result = Run({"A"}, space);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(Got(result).error, ArchiveRestoreError::kArchiveSpaceMissing);
    EXPECT_NOTHING_MADE();
  }
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// Another Space of the profile than the record's own is a destination
// (Mac checks only the profile, TAC:522).
TEST_F(ArchiveRestoreTest, AnotherSpaceOfTheProfileIsADestination) {
  Save(Record("A", {"https://a.test/"}));
  port_.windows[kWindow].space_id = "space-2";
  port_.browser_for["space-2"] = kWindow;

  const std::optional<ArchiveRestoreResult> result = Run({"A"}, "space-2");

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A"}));
  EXPECT_EQ(port_.browser_requests, (std::vector<std::string>{"space-2"}));
}

// Choice: the profile's Space list cannot be known (the account's store
// is not open): unavailable, nothing made.
TEST_F(ArchiveRestoreTest, AnUnknownSpaceListIsUnavailable) {
  Save(Record("A", {"https://a.test/"}));
  port_.spaces_known = false;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  EXPECT_NOTHING_MADE();
}

// The Browser cannot be had (a refused request, a window that went
// away): archiveSpaceMissing, as Mac maps every failed open (TAC:527).
TEST_F(ArchiveRestoreTest, NoBrowserIsArchiveSpaceMissing) {
  Save(Record("A", {"https://a.test/"}));
  port_.browser_for[kSpace] = 0;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kArchiveSpaceMissing);
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The Browser that came is gone, or not of the Space or the profile:
// unavailable, nothing made (TAC:530-531).
TEST_F(ArchiveRestoreTest, ABrowserOfAnotherSpaceIsUnavailable) {
  Save(Record("A", {"https://a.test/"}));
  port_.windows[kWindow].space_id = "space-2";
  port_.browser_for["space-3"] = 99;  // No such Browser.
  port_.spaces["space-3"] = {kProfile, "Gone"};

  for (const std::string space : {kSpace, "space-3"}) {
    SCOPED_TRACE(space);
    const std::optional<ArchiveRestoreResult> result = Run({"A"}, space);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  }
  port_.windows[kWindow].space_id = kSpace;
  port_.windows[kWindow].profile_id = "Other";
  const std::optional<ArchiveRestoreResult> result = Run({"A"});
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The account changes while the Browser is awaited: unavailable,
// nothing made, nothing removed from the new account's store (TAC:530).
TEST_F(ArchiveRestoreTest, AnAccountSwitchWhileWaitingIsUnavailable) {
  Save(Record("A", {"https://a.test/"}));
  port_.hold_browser = true;
  ASSERT_FALSE(Run({"A"}));
  ASSERT_EQ(store_.Open((root_ / "b").string()),
            TabArchiveStore::OpenResult::kOk);
  Save(Record("A", {"https://a.test/"}));
  restore_.OnStoreChanged();

  port_.AnswerBrowser(kWindow);

  ASSERT_EQ(answers_, 1);
  ASSERT_TRUE(last_.has_value());
  EXPECT_EQ(Got(last_).error, ArchiveRestoreError::kUnavailable);
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The account changes during the batch: the tabs it made are closed,
// nothing is removed, and the answer is empty with no error, as Mac's
// `return []` when no entry is current (TAC:557-566).
TEST_F(ArchiveRestoreTest, AnAccountSwitchAfterTheBatchClosesItsTabs) {
  Save(Record("A", {"https://a.test/"}));
  port_.on_restore = [this] {
    ASSERT_EQ(store_.Open((root_ / "b").string()),
              TabArchiveStore::OpenResult::kOk);
    Save(Record("A", {"https://a.test/"}));
    restore_.OnStoreChanged();
  };
  std::optional<ArchiveRestoreResult> result;
  restore_.Restore({"A"}, kSpace,
                   [&result](const ArchiveRestoreResult& r) { result = r; });

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{1}));
  EXPECT_TRUE(port_.activations.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// RestoreTabs answers "{}" (an agent drives the Browser, the strip is
// changing): nothing restored, nothing closed, records kept, the answer
// empty (TAC:547-566).
TEST_F(ArchiveRestoreTest, AnEmptyAnswerRestoresNothing) {
  Save(Record("A", {"https://a.test/"}));
  port_.answer_empty = true;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_TRUE(port_.closes.empty());
  EXPECT_TRUE(port_.activations.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// A key missing from the answer fails its record; that record's other
// new tab is closed; the other record succeeds (TAC:547-550, :560-565).
TEST_F(ArchiveRestoreTest, AMissingKeyFailsOnlyItsRecord) {
  Save(Record("A", {"https://a.test/", "https://a2.test/"}));
  Save(Record("B", {"https://b.test/"}));
  port_.drop_keys = {"0:1"};

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"B"}));
  // A's first page was 501, B's page 502.
  EXPECT_EQ(port_.closes,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{1, 502}));
  EXPECT_EQ(port_.activations,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 502}}));
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// A split the framework skipped (its keys answered, no split formed)
// fails its record, whose tabs are closed (TAC:551-555).
TEST_F(ArchiveRestoreTest, ASkippedSplitFailsItsRecord) {
  Save(Record("A", {"https://a.test/", "https://a2.test/"}));
  port_.skip_splits = true;

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(port_.closes, (std::vector<std::pair<int64_t, int32_t>>{
                              {kWindow, 501}, {kWindow, 502}}));
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// A split that formed with other panes, or in another order, has not
// landed (TAC:554: the split holding the first tab has exactly these tabs).
TEST_F(ArchiveRestoreTest, ASplitInAnotherOrderHasNotLanded) {
  Save(Record("A", {"https://a.test/", "https://a2.test/"}));
  port_.on_restore = [this] {
    std::vector<int32_t>& panes = port_.windows[kWindow].splits[0].tabs;
    std::swap(panes[0], panes[1]);
  };

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(port_.closes.size(), 2u);
}

// A split record that landed whole is restored; its first pane is
// activated.
TEST_F(ArchiveRestoreTest, ASplitThatLandedIsRestored) {
  Save(Record("A", {"https://a.test/", "https://a2.test/"}));

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A"}));
  ASSERT_EQ(port_.windows[kWindow].splits.size(), 1u);
  EXPECT_EQ(port_.windows[kWindow].splits[0].tabs,
            (std::vector<int32_t>{501, 502}));
  EXPECT_EQ(port_.activations,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
  EXPECT_TRUE(port_.closes.empty());
}

// A tab that left the strip before the judgement has not landed
// (TAC:553).
TEST_F(ArchiveRestoreTest, ATabThatLeftTheStripHasNotLanded) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/"}));
  port_.on_restore = [this] {
    std::vector<AutoArchiveTab>& tabs = port_.windows[kWindow].tabs;
    tabs.erase(tabs.begin() + 1);  // A's page, 501.
  };

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"B"}));
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The Browser closed during the batch: no record counts (TAC:557).
TEST_F(ArchiveRestoreTest, ABrowserGoneAfterTheBatchRestoresNothing) {
  Save(Record("A", {"https://a.test/"}));
  port_.on_restore = [this] { port_.windows.erase(kWindow); };

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The records cannot be removed after the tabs landed: those tabs are
// closed too and the request fails as unavailable (TAC:568-573; LAP:60).
TEST_F(ArchiveRestoreTest, AFailedRemovalClosesTheRestoredTabs) {
  Save(Record("A", {"https://a.test/"}));
  // Another connection makes every delete of a record fail; the store
  // stays open and readable.
  port_.on_restore = [this] {
    sqlite3* db = nullptr;
    const std::string file = (root_ / "a" / "TabArchive.sqlite").string();
    ASSERT_EQ(sqlite3_open(file.c_str(), &db), SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(db,
                           "CREATE TRIGGER no_delete BEFORE DELETE ON "
                           "tabArchive BEGIN SELECT RAISE(ABORT, 'no'); END;",
                           nullptr, nullptr, nullptr),
              SQLITE_OK);
    sqlite3_close(db);
  };

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kUnavailable);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(port_.activations,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
  EXPECT_EQ(port_.closes,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The store closed during the batch: no record counts, the tabs made are
// closed, the answer is empty (TAC:557-566).
TEST_F(ArchiveRestoreTest, AStoreClosedDuringTheBatchRestoresNothing) {
  Save(Record("A", {"https://a.test/"}));
  port_.on_restore = [this] { store_.Close(); };

  const std::optional<ArchiveRestoreResult> result = Run({"A"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).error, ArchiveRestoreError::kNone);
  EXPECT_TRUE(Got(result).restored.empty());
  EXPECT_EQ(port_.closes,
            (std::vector<std::pair<int64_t, int32_t>>{{kWindow, 501}}));
}

// A record another hand removed while the Browser was awaited (the page's
// Delete): its tabs stay and it counts as restored, as Mac's removal throws
// only on a store error (LocalStore+TabArchive.swift:56-71).
TEST_F(ArchiveRestoreTest, ARecordRemovedMeanwhileStillCounts) {
  Save(Record("A", {"https://a.test/"}));
  port_.hold_browser = true;
  ASSERT_FALSE(Run({"A"}));
  store_.Delete({"A"}, "");

  port_.AnswerBrowser(kWindow);

  ASSERT_EQ(answers_, 1);
  ASSERT_TRUE(last_.has_value());
  EXPECT_EQ(Got(last_).error, ArchiveRestoreError::kNone);
  EXPECT_EQ(Got(last_).restored, (std::set<std::string>{"A"}));
  EXPECT_TRUE(port_.closes.empty());
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{1, 501}));
}

// With new tabs at the top the batch ends with the first normal tab
// as an anchor, so the pages land before it (TAC:543-545).
TEST_F(ArchiveRestoreTest, NewTabsAtTheTopLandBeforeTheFirstTab) {
  Save(Record("A", {"https://a.test/"}));
  port_.new_tabs_at_top = true;

  ASSERT_TRUE(Run({"A"}));

  ASSERT_EQ(port_.restores.size(), 1u);
  EXPECT_TRUE(
      JsonEq("[{\"key\":\"0:0\",\"url\":\"https://a.test/\","
             "\"title\":\"Title A0\"},{\"tabId\":1}]",
             port_.restores[0].order));
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{501, 1}));
}

// At the bottom there is no anchor and the pages land at the end.
TEST_F(ArchiveRestoreTest, NewTabsAtTheBottomLandAtTheEnd) {
  Save(Record("A", {"https://a.test/"}));

  ASSERT_TRUE(Run({"A"}));

  ASSERT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(port_.restores[0].order.find("tabId"), std::string::npos);
  EXPECT_EQ(port_.Strip(kWindow), (std::vector<int32_t>{1, 501}));
}

// The batch: keys "r:m" in record and slot order (never all digits),
// titles and URLs from the record, a split per record of two or more pages
// with its layout and pane fractions (TabArchiveRecord.swift:37-41), no
// groups (TAC:533-546).
TEST_F(ArchiveRestoreTest, TheBatchCarriesTheRecords) {
  TabArchiveRecord a = Record("A", {"https://a.test/"});
  a.members[0].title = "Say \"hi\"";
  TabArchiveRecord b =
      Record("B", {"https://b.test/", "file:///tmp/b.html", "http://c.test/"});
  b.split_layout = "horizontal";
  b.split_fractions = {0.5, 0.25, 0.25};
  TabArchiveRecord c = Record("C", {"https://d.test/", "https://e.test/"});
  c.split_ratio = 0.25;
  TabArchiveRecord d = Record("D", {"https://f.test/", "https://g.test/"});
  for (const TabArchiveRecord& record : {a, b, c, d}) {
    Save(record);
  }

  const std::optional<ArchiveRestoreResult> result = Run({"A", "B", "C", "D"});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(Got(result).restored, (std::set<std::string>{"A", "B", "C", "D"}));
  ASSERT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(port_.restores[0].window, kWindow);
  EXPECT_TRUE(
      JsonEq("[{\"key\":\"0:0\",\"url\":\"https://a.test/\","
             "\"title\":\"Say \\\"hi\\\"\"},"
             "{\"key\":\"1:0\",\"url\":\"https://b.test/\","
             "\"title\":\"Title B0\"},"
             "{\"key\":\"1:1\",\"url\":\"file:///tmp/b.html\","
             "\"title\":\"Title B1\"},"
             "{\"key\":\"1:2\",\"url\":\"http://c.test/\","
             "\"title\":\"Title B2\"},"
             "{\"key\":\"2:0\",\"url\":\"https://d.test/\","
             "\"title\":\"Title C0\"},"
             "{\"key\":\"2:1\",\"url\":\"https://e.test/\","
             "\"title\":\"Title C1\"},"
             "{\"key\":\"3:0\",\"url\":\"https://f.test/\","
             "\"title\":\"Title D0\"},"
             "{\"key\":\"3:1\",\"url\":\"https://g.test/\","
             "\"title\":\"Title D1\"}]",
             port_.restores[0].order));
  EXPECT_TRUE(
      JsonEq("[{\"keys\":[\"1:0\",\"1:1\",\"1:2\"],\"layout\":\"horizontal\","
             "\"fractions\":[0.5,0.25,0.25]},"
             "{\"keys\":[\"2:0\",\"2:1\"],\"layout\":\"vertical\","
             "\"fractions\":[0.25,0.75]},"
             "{\"keys\":[\"3:0\",\"3:1\"],\"layout\":\"vertical\","
             "\"fractions\":[0.5,0.5]}]",
             port_.restores[0].splits));
  EXPECT_EQ(port_.restores[0].groups, "[]");
}

// Stop while the Browser is awaited: nothing fires afterwards, no
// tab is made, no record removed.
TEST_F(ArchiveRestoreTest, StopWhileWaitingEndsEverything) {
  Save(Record("A", {"https://a.test/"}));
  port_.hold_browser = true;
  ASSERT_FALSE(Run({"A"}));

  restore_.Stop();
  port_.AnswerBrowser(kWindow);

  EXPECT_EQ(answers_, 0);
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// The module is gone while the Browser is awaited (the delegate's
// end): a late Browser does nothing.
TEST_F(ArchiveRestoreTest, AGoneModuleIgnoresALateBrowser) {
  Save(Record("A", {"https://a.test/"}));
  port_.hold_browser = true;
  int answers = 0;
  {
    ArchiveRestore gone(port_);
    gone.Restore({"A"}, kSpace,
                 [&answers](const ArchiveRestoreResult&) { ++answers; });
  }

  port_.AnswerBrowser(kWindow);

  EXPECT_EQ(answers, 0);
  EXPECT_TRUE(port_.restores.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// A Browser that arrives for a request that already ended (a port
// that answers twice) restores nothing into it.
TEST_F(ArchiveRestoreTest, ABrowserForAnEndedRequestDoesNothing) {
  Save(Record("A", {"https://a.test/"}));
  Save(Record("B", {"https://b.test/"}));
  port_.hold_browser = true;
  ASSERT_FALSE(Run({"A"}));
  std::function<void(int64_t)> twice = port_.pending_browser.front();
  port_.AnswerBrowser(kWindow);
  ASSERT_EQ(answers_, 1);
  ASSERT_EQ(port_.restores.size(), 1u);

  twice(kWindow);

  EXPECT_EQ(answers_, 1);
  EXPECT_EQ(port_.restores.size(), 1u);
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"B"}));
}

// Choice: Stop from inside the batch (the quit began): nothing more runs,
// no answer, no record removed.
TEST_F(ArchiveRestoreTest, StopDuringTheBatchEndsEverything) {
  Save(Record("A", {"https://a.test/"}));
  port_.on_restore = [this] { restore_.Stop(); };

  EXPECT_FALSE(Run({"A"}));

  EXPECT_EQ(answers_, 0);
  EXPECT_TRUE(port_.activations.empty());
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

// After Stop a new request does nothing: no answer, no Browser asked for.
TEST_F(ArchiveRestoreTest, ARequestAfterStopDoesNothing) {
  Save(Record("A", {"https://a.test/"}));
  restore_.Stop();

  EXPECT_FALSE(Run({"A"}));
  EXPECT_FALSE(Run({"missing"}));

  EXPECT_EQ(answers_, 0);
  EXPECT_NOTHING_MADE();
  EXPECT_EQ(StoredIds(), (std::set<std::string>{"A"}));
}

}  // namespace
}  // namespace phi_client
