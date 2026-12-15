// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The store behind SpaceSource, on a real store in a temporary directory.

#include "client/store/core_space_source.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/tab_backend.h"
#include "client/url_rule_store.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/phi_local_store.h"
#include "client/pinned_actions.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/space_source_contract.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"
#include "third_party/sqlite/sqlite3.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

class CoreSpaceSourceTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_core_space_source_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string UserDataDir() const { return root_.string(); }

  // Adds Spaces to the store the way the (future) UI will: through the core.
  void Seed(const std::vector<std::pair<std::string, std::string>>& spaces) {
    store::LocalStore store;
    ASSERT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    store.EnsureDefaultSpace(store::kDefaultProfileId);
    for (const auto& [id, profile] : spaces) {
      ASSERT_TRUE(store.CreateSpace(id, profile, "Name " + id, "#112233",
                                    "icon-" + id));
    }
  }

  fs::path root_;
};

// The contract (space_source_contract.h) over this store.
class CoreStoreImplementation final : public SpaceSourceImplementation {
 public:
  std::unique_ptr<SpaceSource> Open(
      const std::string& user_data_dir,
      const std::string& account_id) const override {
    return OpenCoreSpaceSource(user_data_dir, account_id);
  }
  std::unique_ptr<SpaceSource> OpenUnopenable(
      const std::string& user_data_dir) const override {
    // "Phi" is a file: no directory can be made under it.
    std::ofstream file(fs::path(user_data_dir) / "Phi");
    return OpenCoreSpaceSource(user_data_dir);
  }
  StoreOpenFailure UnopenableFailure() const override {
    return StoreOpenFailure::kOther;
  }
  fs::path AccountDir(const fs::path& root,
                      const std::string& account_id) const override {
    return root / "Phi" / "users" /
           port::AccountDirName(account_id.empty()
                                    ? std::string(port::kGuestAccountId)
                                    : account_id);
  }
  std::string Name() const override { return "CoreStore"; }
};

const CoreStoreImplementation kCoreStore;

INSTANTIATE_TEST_SUITE_P(CoreStore,
                         SpaceSourceContractTest,
                         testing::Values(&kCoreStore),
                         SpaceSourceName);
// DIFFERENCE 13 (data_core_contract_unittest.cc):
// the themes are the account defaults file's on this store.
INSTANTIATE_TEST_SUITE_P(CoreStore,
                         DefaultsThemeContractTest,
                         testing::Values(&kCoreStore),
                         SpaceSourceName);

// DIFFERENCE 1 (data_core_contract_unittest.cc):
// no Space has been handed the default role yet.
TEST_F(CoreSpaceSourceTest, TheDefaultSpaceIsNamedFromTheStart_Core) {
  EXPECT_EQ("", OpenCoreSpaceSource(UserDataDir())->DefaultSpace());
}

// DIFFERENCE 4 (data_core_contract_unittest.cc): the client core's store keeps
// any url that is not empty, one that is not in its stored form included
// (Linux differs).
// This store keeps a pinned split of two panes only (its PinUnit has two
// rows): a unit of three or four is refused and nothing is written; the
// data core keeps them (UnitsOfTwoThreeAndFourComeBackWhole).
TEST_F(CoreSpaceSourceTest, AUnitOfThreeOrFourIsRefused_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  const PinStore::PinPane pane = {"https://a/", "A"};
  EXPECT_TRUE(pins->CreatePinUnit("Default", "SPACE-A", {pane, pane, pane},
                                  "vertical", std::nullopt)
                  .empty());
  EXPECT_TRUE(pins->CreatePinUnit("Default", "SPACE-A",
                                  {pane, pane, pane, pane}, "vertical",
                                  std::nullopt)
                  .empty());
  EXPECT_TRUE(pins->Pins("Default", "SPACE-A").empty());
}

// Pin Split of three asks this store first: its panes stay in their tab
// group and nothing is pinned, rather than leaving the group for a unit the
// store then refuses.
TEST_F(CoreSpaceSourceTest, PinSplitOfThreeChangesNothingOnThisStore_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  EXPECT_EQ(source->Pins()->MaxPinUnitPanes(), 2u);
  FakeTabBackend backend;
  PinnedActions actions(&backend, source->Pins());
  PinnedActions::Where where;
  where.instance = 7;
  where.profile_id = "Default";
  where.space_id = "SPACE-A";
  std::vector<TabItem> tabs;
  TabSplit split;
  split.id = "s1";
  for (int32_t id = 5; id <= 7; ++id) {
    TabItem pane;
    pane.id = id;
    pane.url = "https://p" + std::to_string(id) + "/";
    pane.split_id = "s1";
    pane.group_id = "g1";
    tabs.push_back(pane);
    split.tabs.push_back(id);
  }
  actions.PinSplit(where, tabs, split);
  EXPECT_TRUE(backend.calls.empty());
  EXPECT_TRUE(source->Pins()->Pins("Default", "SPACE-A").empty());
}

TEST_F(CoreSpaceSourceTest, AUrlNotInItsStoredFormIsKept_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  const std::string guid = source->Bookmarks()->CreateBookmark(
      "Default", "default-space", "", "https://a b/", "A", nullptr);
  ASSERT_FALSE(guid.empty());
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", "default-space");
  ASSERT_EQ(nodes.size(), 1u);
  EXPECT_EQ(nodes[0].url, "https://a b/");
}

// DIFFERENCE 5 (data_core_contract_unittest.cc): the client core's store writes
// a url onto a folder (phi_local_store.cc UpdateBookmark takes any bookmark or
// folder); no caller does it (bookmark_actions.cc ReplaceSavedUrl, Edit;
// agent_bookmarks.cc Update).
TEST_F(CoreSpaceSourceTest, AFoldersUrlIsWritten_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  BookmarkStore* marks = source->Bookmarks();
  const std::string folder =
      marks->CreateFolder("Default", "default-space", "", "F");
  ASSERT_FALSE(folder.empty());
  EXPECT_TRUE(marks->UpdateUrl(folder, "https://x/"));
  EXPECT_TRUE(marks->Update(folder, "G", "https://y/"));
}

// DIFFERENCE 6 (data_core_contract_unittest.cc): the client core's store keeps
// a sync id on every rule.
TEST_F(CoreSpaceSourceTest, ARuleHasASyncId_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  UrlRuleEdit rule;
  rule.space_id = "default-space";
  rule.host = "a.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({rule}, {}));
  ASSERT_EQ(1u, source->UrlRules()->Rules().size());
  EXPECT_FALSE(source->UrlRules()->Rules()[0].sync_id.empty());
}

// DIFFERENCE 7 (data_core_contract_unittest.cc): an
// edit of an id the store has not got is inserted under that id
// (phi_local_store.cc ApplyUrlRuleEdits, draft_id).
TEST_F(CoreSpaceSourceTest, AnEditOfAGoneRuleComesBackUnderItsId_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  UrlRuleEdit rule;
  rule.id = "gone-rule";
  rule.space_id = "default-space";
  rule.host = "a.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({rule}, {}));
  ASSERT_EQ(1u, source->UrlRules()->Rules().size());
  EXPECT_EQ("gone-rule", source->UrlRules()->Rules()[0].id);
}

// DIFFERENCE 8 (data_core_contract_unittest.cc): the
// client core's store takes any target (phi_local_store.cc
// ApplyUrlRuleEdits); the callers check theirs first (settings_window.cc
// SaveUrlRules, agent_url_rules.cc IsValidRuleTarget).
TEST_F(CoreSpaceSourceTest, ARuleToAnUnknownSpaceIsKept_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  UrlRuleEdit rule;
  rule.space_id = "no-such-space";
  rule.host = "a.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({rule}, {}));
  ASSERT_EQ(1u, source->UrlRules()->Rules().size());
  EXPECT_EQ("no-such-space", source->UrlRules()->Rules()[0].space_id);
}

// DIFFERENCE 9 (data_core_contract_unittest.cc): the client core's store
// answers false for the icon the Pin has (phi_local_store.cc UpdatePinIcon);
// the one caller ignores the answer (pinned_actions.cc ChangeIcon).
TEST_F(CoreSpaceSourceTest, ThePinsOwnIconAgainIsFalse_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  const std::string guid =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_TRUE(pins->UpdatePinIcon(guid, "phi:star"));
  EXPECT_FALSE(pins->UpdatePinIcon(guid, "phi:star"));
  EXPECT_EQ("phi:star", pins->Pins("Default", "default-space")[0].icon);
}

// DIFFERENCE 10 (data_core_contract_unittest.cc, as DIFFERENCE 4 for
// bookmarks): the client core's store keeps a
// pin's url that is not in its stored form (Linux differs).
TEST_F(CoreSpaceSourceTest, APinUrlNotInItsStoredFormIsKept_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  EXPECT_NE("", source->Pins()->CreatePin("Default", "default-space",
                                          "https://a b/", "A"));
  EXPECT_EQ(1u, source->Pins()->Pins("Default", "default-space").size());
}

// DIFFERENCE 11 (data_core_contract_unittest.cc): the client core's store keeps
// a favicon over 256x256 (any Valid bitmap, core_space_source.cc SetFavicon).
TEST_F(CoreSpaceSourceTest, AFaviconOver256SquareIsKept_Core) {
  FaviconBitmap bitmap;
  bitmap.width = 257;
  bitmap.height = 256;
  bitmap.bgra.assign(size_t{257} * 256 * 4, 3);
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  const std::string guid =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  EXPECT_TRUE(pins->SetFavicon(guid, bitmap));
  FaviconBitmap read;
  ASSERT_TRUE(pins->Favicon(guid, &read));
  EXPECT_EQ(257, read.width);
}

// The store's own place; the contract test of the first start
// (AnEmptyStoreGetsTheDefaultSpace) does not name it.
TEST_F(CoreSpaceSourceTest, TheStoreLivesInTheAccountsLocalDb) {
  ASSERT_EQ(OpenCoreSpaceSource(UserDataDir())->LoadSpaces().size(), 1u);
  EXPECT_TRUE(
      fs::exists(root_ / "Phi" / "users" / "default-account-id" / "localDB"));
}

// DIFFERENCE 3 (data_core_source_unittest.cc): the client core's store is
// read when it opens, so its records are usable from the first call on
// (Linux differs: Mac has no data core source yet).
TEST_F(CoreSpaceSourceTest, TheRecordsAreUsableFromTheStart_Core) {
  auto source = OpenCoreSpaceSource(UserDataDir());
  EXPECT_TRUE(source->Pins()->Usable());
  EXPECT_TRUE(source->Bookmarks()->Usable());
  EXPECT_TRUE(source->UrlRules()->Usable());
}

TEST_F(CoreSpaceSourceTest, AStoreOfANewerVersionReportsIt) {
  const fs::path dir =
      root_ / "Phi" / "users" / "default-account-id" / "localDB";
  fs::create_directories(dir);
  {
    std::ofstream out(dir / "LocalStoreCompatibility.json");
    out << "{\"activeStoreFormatVersion\" : 99}";
  }
  auto source = OpenCoreSpaceSource(UserDataDir());
  EXPECT_EQ(source->OpenFailure(), StoreOpenFailure::kNewerApp);
  ASSERT_EQ(source->LoadSpaces().size(), 1u);  // The built-in Space.
  EXPECT_EQ(source->LoadSpaces()[0].id, "default-space");
  EXPECT_EQ(source->CreateSpace(NewSpace("N"), ""), "");
}

// Windows reorders after the create and ignores the result
// (phi_coordinator.cc:6176-6196): the Space stays last and the creation
// stands. Linux does the same, and says so in the log.
TEST_F(CoreSpaceSourceTest, AFailedReorderLeavesTheNewSpaceLastAndCreated) {
  Seed({{"s2", "Default"}});
  auto source = OpenCoreSpaceSource(UserDataDir());
  {
    // Rewriting a row with another sort order (what a reorder does) aborts;
    // a new row, or one rewritten as it is, is fine.
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open((root_ / "Phi" / "users" / "default-account-id" /
                            "localDB" / store::kStoreFilename)
                               .c_str(),
                           &db),
              SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(db,
                           "CREATE TRIGGER no_reorder BEFORE INSERT ON space "
                           "WHEN EXISTS (SELECT 1 FROM space WHERE spaceId = "
                           "NEW.spaceId AND sortOrder != NEW.sortOrder) BEGIN "
                           "SELECT RAISE(ABORT, 'x'); END;",
                           nullptr, nullptr, nullptr),
              SQLITE_OK);
    sqlite3_close(db);
  }
  testing::internal::CaptureStderr();
  const std::string id =
      source->CreateSpace(NewSpace("Fresh", "mint"), "default-space");
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(id.empty());
  EXPECT_NE(log.find("at the end"), std::string::npos) << log;
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(spaces.size(), 3u);
  EXPECT_EQ(spaces.back().id, id);
  EXPECT_EQ(spaces.back().theme, "mint");  // The theme is not tied to it.
}

// ---- Pinned tab scope ------------------------------------------------------

std::vector<std::string> UrlsOf(const std::vector<PinRecord>& records) {
  std::vector<std::string> urls;
  urls.reserve(records.size());
  for (const PinRecord& record : records) {
    urls.push_back(record.url);
  }
  return urls;
}

std::multiset<std::string> UrlSet(const std::vector<PinRecord>& records) {
  const std::vector<std::string> urls = UrlsOf(records);
  return std::multiset<std::string>(urls.begin(), urls.end());
}

// DIFFERENCE 12 (data_core_contract_unittest.cc): Mac
// testSpaceToProfileDeduplicatesUnchangedCopies (:587) and
// testCopiesSharingALineageCollapseWhenTheScopeWidens (:826): unchanged
// copies become one, a changed copy is kept beside it, after them.
TEST_F(CoreSpaceSourceTest, SpaceToProfileCombinesUnchangedCopiesOnly_Core) {
  Seed({{"s2", "Default"}});
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Default", "default-space", "https://b/", "B");
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  const std::vector<PinRecord> b = pins->Pins("Default", "s2");
  ASSERT_EQ(b.size(), 2u);
  ASSERT_TRUE(pins->UpdatePinUrl(b[0].guid, "https://a2/"));
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kProfile, "Default", "default-space"),
      PinScopeChange::kChanged);
  EXPECT_EQ(
      UrlsOf(pins->Pins("Default", "s2")),
      (std::vector<std::string>{"https://a/", "https://b/", "https://a2/"}));
}

// A write that fails is rolled back and the store reloaded from disk
// (phi_local_store.cc Flush): the scope and the records are as before.
TEST_F(CoreSpaceSourceTest, AFailedScopeWriteLeavesTheScopeAndTheRecords) {
  Seed({{"s2", "Default"}});
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  const std::string a =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_FALSE(a.empty());
  {
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open((root_ / "Phi" / "users" / "default-account-id" /
                            "localDB" / store::kStoreFilename)
                               .c_str(),
                           &db),
              SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(db,
                           "CREATE TRIGGER no_scope BEFORE INSERT ON "
                           "browser_data_settings BEGIN "
                           "SELECT RAISE(ABORT, 'x'); END;",
                           nullptr, nullptr, nullptr),
              SQLITE_OK);
    sqlite3_close(db);
  }
  EXPECT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kFailed);
  EXPECT_EQ(pins->Scope(), PinnedTabScope::kProfile);
  const std::vector<PinRecord> after = pins->Pins("Default", "s2");
  ASSERT_EQ(after.size(), 1u);
  EXPECT_EQ(after[0].guid, a);
  EXPECT_EQ(OpenCoreSpaceSource(UserDataDir())->Pins()->Scope(),
            PinnedTabScope::kProfile);
}

// Mac testAppToSpaceDirectChangeCopiesToEveryExistingSpace (:688).
TEST_F(CoreSpaceSourceTest, AppToSpaceCopiesTheSetIntoEverySpace) {
  Seed({{"s2", "Default"}, {"w1", "Work"}});
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Work", "w1", "https://w/", "W");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "Default", "default-space"),
            PinScopeChange::kChanged);
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  const std::multiset<std::string> all{"https://a/", "https://w/"};
  EXPECT_EQ(UrlSet(pins->Pins("Default", "default-space")), all);
  EXPECT_EQ(UrlSet(pins->Pins("Default", "s2")), all);
  EXPECT_EQ(UrlSet(pins->Pins("Work", "w1")), all);
}

// Mac testDormantProfilePinsParticipateInSpaceToAppMigration (:381): every
// Space's set and a profile's that has no Space end up in the one set.
TEST_F(CoreSpaceSourceTest, SpaceToAppMergesEverySpaceAndTheDormantSets) {
  Seed({{"s2", "Default"}, {"w1", "Work"}});
  auto source = OpenCoreSpaceSource(UserDataDir());
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Work", "w1", "https://w/", "W");
  pins->CreatePin("Spaceless", "none", "https://d/", "D");
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "Default", "default-space"),
            PinScopeChange::kChanged);
  EXPECT_EQ(
      UrlSet(pins->Pins("Work", "w1")),
      (std::multiset<std::string>{"https://a/", "https://w/", "https://d/"}));
}

// ---- Open pinned tabs through a change of scope ---------------------------

// ---- Bookmarks -------------------------------------------------------------

// A split bookmark is ONE row in the core's (and Mac's) shape: the second
// pane in secondary_url / secondary_title, the third and fourth as the JSON
// text [{"url","title"?}] (Mac splitExtraPanes; core phi_local_store.h:
// 115-127), the layout. The read-back is the shared
// ASplitBookmarkComesBackWithItsPanesAndLayout.
TEST_F(CoreSpaceSourceTest, ASplitBookmarkIsOneRowInTheSharedShape) {
  Seed({{"s2", "Default"}});
  std::string pair;
  std::string four;
  {
    auto source = OpenCoreSpaceSource(UserDataDir());
    BookmarkNode node;
    node.url = "https://a/";
    node.title = "A";
    node.panes = {{"https://b/", ""}};
    node.layout = "horizontal";
    pair = source->Bookmarks()->CreateSplitBookmark("Default", "s2", node,
                                                    nullptr);
    node.panes = {{"https://b/", "B"}, {"https://c/", ""}, {"https://d/", "D"}};
    node.layout = "vertical";
    four = source->Bookmarks()->CreateSplitBookmark("Default", "s2", node,
                                                    nullptr);
    ASSERT_FALSE(pair.empty());
    ASSERT_FALSE(four.empty());
  }
  {
    store::LocalStore store;
    ASSERT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    const store::Tab* row = store.FindTab(pair);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->url, "https://a/");
    EXPECT_EQ(row->secondary_url, std::optional<std::string>("https://b/"));
    EXPECT_EQ(row->secondary_title, std::nullopt);
    EXPECT_EQ(row->split_extra_panes, std::nullopt);
    EXPECT_EQ(row->layout, std::optional<std::string>("horizontal"));
    row = store.FindTab(four);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->secondary_title, std::optional<std::string>("B"));
    EXPECT_EQ(
        row->split_extra_panes,
        std::optional<std::string>(
            R"([{"url":"https://c/"},{"title":"D","url":"https://d/"}])"));
    EXPECT_EQ(row->layout, std::optional<std::string>("vertical"));
  }
}

// A row another client wrote (Mac's has url and title only; the core reads
// an entry without a url, or text that is no JSON list, as no extra pane).
TEST_F(CoreSpaceSourceTest, ExtraPanesThatCannotBeReadAreNone) {
  Seed({{"s2", "Default"}});
  {
    store::LocalStore store;
    ASSERT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    store::LocalStore::BookmarkCreate in;
    in.profile_id = "Default";
    in.space_id = "s2";
    in.url = "https://a/";
    in.secondary_url = "https://b/";
    in.split_extra_panes = R"([{"title":"no url"}])";
    ASSERT_FALSE(store.CreateBookmark(in).empty());
    in.split_extra_panes = "not json";
    ASSERT_FALSE(store.CreateBookmark(in).empty());
    in.secondary_url.reset();
    ASSERT_FALSE(store.CreateBookmark(in).empty());
  }
  auto source = OpenCoreSpaceSource(UserDataDir());
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", "s2");
  ASSERT_EQ(nodes.size(), 3u);
  EXPECT_EQ(nodes[0].panes, (std::vector<SplitPane>{{"https://b/", ""}}));
  EXPECT_EQ(nodes[1].panes, (std::vector<SplitPane>{{"https://b/", ""}}));
  EXPECT_TRUE(nodes[2].panes.empty());
  EXPECT_EQ(nodes[2].layout, "");
}

}  // namespace
}  // namespace phi_client
