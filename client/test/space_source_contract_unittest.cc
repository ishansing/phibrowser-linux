// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The SpaceSource contract every store meets (space_source_contract.h):
// the account defaults file, the restore record, a store that does not
// open, the Space writes, the bookmark writes, the rule writes and the pin
// writes, the favicons. The scope change of a store that opened
// stays with each store's own tests until the data core's write path for it
// exists.

#include "client/test/space_source_contract.h"

#include <sys/stat.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/pinned_rebind.h"
#include "client/pinned_tabs.h"
#include "client/session_restore/restore_record.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// --- The session restore record: Mac's slotsRestoreSnapshot
// (AccountUserDefaults.swift:343-353; written SpaceManager.swift:5301-5560,
// read :5650-5705) in the account's defaults file, under Mac's key names. ---

session_restore::RestoreRecord TwoWindows() {
  session_restore::RestoreEntry first;
  first.window_map = {{7, "s2"}, {8, "default-space"}};
  first.active_space = "s2";
  first.space_profiles = {{"s2", "Profile 1"}, {"default-space", "Default"}};
  first.landing = true;
  first.maximized = true;
  session_restore::RestoreEntry second;
  second.window_map = {{2147483647, "s3"}};
  second.active_space = "s3";
  second.space_profiles = {{"s3", "Default"}};
  second.fullscreen = true;
  return {first, second};
}

// |theme| is the Space |id|'s, kept where |source|'s store keeps it: in the
// account defaults file |defaults|, or else in the store and nowhere in
// the file.
void ExpectThemeKept(SpaceSource& source,
                     const base::DictValue& defaults,
                     const std::string& id,
                     const std::string& theme,
                     bool in_defaults) {
  const base::DictValue* themes = defaults.FindDict("spaceThemeIds");
  if (in_defaults) {
    ASSERT_NE(themes, nullptr);
    ASSERT_NE(themes->FindString(id), nullptr);
    EXPECT_EQ(*themes->FindString(id), theme);
  } else {
    EXPECT_TRUE(!themes || !themes->Find(id));
  }
  std::string listed;
  for (const SpaceInfo& info : source.LoadSpaces()) {
    if (info.id == id) {
      listed = info.theme;
    }
  }
  EXPECT_EQ(listed, theme);
}

TEST_P(SpaceSourceContractTest, AnEmptyStoreGetsTheDefaultSpace) {
  auto source = Open();
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].id, "default-space");
  EXPECT_EQ(spaces[0].name, "Default");
  EXPECT_EQ(spaces[0].color, "#3A6FF8");
  EXPECT_EQ(spaces[0].profile_id, "Default");  // Read from the store.
}

TEST_P(SpaceSourceContractTest, TheLastActiveSpaceSurvivesARestart) {
  {
    auto source = Open();
    EXPECT_EQ(source->LastActiveSpace(), "");
    source->SaveLastActiveSpace("s \"2\"");
  }
  auto again = Open();
  EXPECT_EQ(again->LastActiveSpace(), "s \"2\"");
  EXPECT_TRUE(fs::exists(DefaultsFile()));
}

// A Space's theme is the account defaults file's (spaceThemeIds, Mac
// AccountUserDefaults.swift:328) on the client core's store.
TEST_P(DefaultsThemeContractTest, ASpacesThemeIsTheDefaultsFiles) {
  fs::create_directories(DefaultsFile().parent_path());
  std::ofstream(DefaultsFile())
      << R"({"spaceThemeIds":{"default-space":"coral"}})";
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].id, "default-space");
  EXPECT_EQ(spaces[0].theme, "coral");
}

// Mac AccountUserDefaults.swift:391-399 lastKnownSidebarWidth; Windows
// phi_account_storage.h:115.
TEST_P(SpaceSourceContractTest,
       TheSidebarWidthSurvivesARestartAndIsPerAccount) {
  {
    auto source = Open("acct-a");
    EXPECT_EQ(source->LastSidebarWidth(), 0);
    source->SaveSidebarWidth(321);
    EXPECT_EQ(source->LastSidebarWidth(), 321);
  }
  EXPECT_EQ(Open("acct-a")->LastSidebarWidth(), 321);
  EXPECT_EQ(Open("acct-b")->LastSidebarWidth(), 0);
  EXPECT_EQ(Open()->LastSidebarWidth(), 0);
}

TEST_P(SpaceSourceContractTest, ZeroOrANegativeSidebarWidthIsNeverWritten) {
  auto source = Open();
  source->SaveSidebarWidth(250);
  source->SaveSidebarWidth(0);
  source->SaveSidebarWidth(-3);
  EXPECT_EQ(source->LastSidebarWidth(), 250);
  // A restart: the account is closed first (the data core holds one mount
  // of an account at a time, LOCK_BUSY).
  source.reset();
  EXPECT_EQ(Open()->LastSidebarWidth(), 250);
}

TEST_P(SpaceSourceContractTest,
       TheSidebarWidthIsStoredUnderMacsKeyBesideTheRest) {
  {
    auto source = Open();
    source->SaveLastActiveSpace("s2");
    source->SaveSidebarWidth(300);
  }
  std::ifstream in(DefaultsFile());
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  ASSERT_TRUE(parsed.has_value());
  const base::DictValue dict =
      parsed.has_value() ? std::move(*parsed) : base::DictValue();
  EXPECT_EQ(dict.FindDouble("lastKnownSidebarWidth").value_or(0), 300);
  const std::string* active = dict.FindString("activeSpaceId");
  ASSERT_TRUE(active);
  EXPECT_EQ(*active, "s2");
}

TEST_P(SpaceSourceContractTest,
       AStoreThatCannotOpenGivesTheBuiltInDefaultSpace) {
  auto source = OpenUnopenable();
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].id, "default-space");
  EXPECT_EQ(spaces[0].profile_id, "Default");
  source->SaveLastActiveSpace("x");  // Nothing to write to; must not crash.
  EXPECT_EQ(source->LastActiveSpace(), "");
}

// The store-open notices name the two cases; Mac tells them apart in
// LocalStore.swift:136-152.
TEST_P(SpaceSourceContractTest, AStoreThatOpenedReportsNoFailure) {
  EXPECT_EQ(Open()->OpenFailure(), StoreOpenFailure::kNone);
}

TEST_P(SpaceSourceContractTest, AStoreThatCannotBeOpenedReportsAnotherFailure) {
  EXPECT_EQ(OpenUnopenable()->OpenFailure(), GetParam()->UnopenableFailure());
}

TEST_P(SpaceSourceContractTest, ADefaultsWriteLeavesNoTemporaryFileBehind) {
  auto source = Open();
  source->SaveLastActiveSpace("a");
  source->SaveLastActiveSpace("b");
  std::vector<std::string> names;
  for (const auto& entry :
       fs::directory_iterator(DefaultsFile().parent_path())) {
    names.push_back(entry.path().filename().string());
  }
  EXPECT_EQ(names, std::vector<std::string>{"account_defaults.json"});
}

TEST_P(SpaceSourceContractTest,
       AFailedDefaultsWriteLeavesNoLastSpaceInTheSession) {
  ReadOnlyDefaults guard(DefaultsFile().parent_path());
  if (!guard.Effective()) {
    GTEST_SKIP() << "the directory stays writable (root?)";
  }
  auto source = Open();
  testing::internal::CaptureStderr();
  source->SaveLastActiveSpace("s2");
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(source->LastActiveSpace(), "");
  // Control: the same call works once the directory can be written, so the
  // empty answer above is the rollback, not a call that does nothing.
  guard.Restore();
  source->SaveLastActiveSpace("s2");
  EXPECT_EQ(source->LastActiveSpace(), "s2");
}

TEST_P(SpaceSourceContractTest, TheRestoreRecordSurvivesARestart) {
  {
    auto source = Open();
    EXPECT_TRUE(source->LoadRestoreRecord().empty());
    EXPECT_TRUE(source->SaveRestoreRecord(TwoWindows()));
    EXPECT_EQ(source->LoadRestoreRecord(), TwoWindows());
  }
  EXPECT_EQ(Open()->LoadRestoreRecord(), TwoWindows());
  EXPECT_TRUE(Open("other")->LoadRestoreRecord().empty());
}

TEST_P(SpaceSourceContractTest, TheRestoreRecordIsStoredInMacsShape) {
  {
    auto source = Open();
    source->SaveLastActiveSpace("s2");
    ASSERT_TRUE(source->SaveRestoreRecord(TwoWindows()));
  }
  const base::DictValue dict = ReadDict(DefaultsFile());
  const std::string* active = dict.FindString("activeSpaceId");
  ASSERT_TRUE(active);  // The rest of the file stays.
  EXPECT_EQ(*active, "s2");
  const base::ListValue* list = dict.FindList("slotsRestoreSnapshot");
  ASSERT_TRUE(list);
  ASSERT_EQ(list->size(), 2u);
  const base::DictValue* first = (*list)[0].GetIfDict();
  ASSERT_TRUE(first);
  // Plist keys are strings (SpaceManager.swift:5727-5729).
  const base::DictValue* map = first->FindDict("windowMap");
  ASSERT_TRUE(map);
  ASSERT_TRUE(map->FindString("7"));
  EXPECT_EQ(*map->FindString("7"), "s2");
  EXPECT_EQ(*first->FindString("activeSpaceId"), "s2");
  ASSERT_TRUE(first->FindDict("spaceProfileIds"));
  EXPECT_EQ(*first->FindDict("spaceProfileIds")->FindString("s2"), "Profile 1");
  EXPECT_EQ(first->FindBool("isLandingEntry"), true);
  // Written only when true (SpaceManager.swift:5363-5365, 5450).
  const base::DictValue* second = (*list)[1].GetIfDict();
  ASSERT_TRUE(second);
  EXPECT_FALSE(second->Find("isLandingEntry"));
  EXPECT_FALSE(second->Find("isParkedOnlyEntry"));
}

// Mac's key for the window's own fullscreen (SpaceManager.swift:
// 5213-5215, written only when true, read :5678) and Linux's own key for
// maximized (a Linux choice).
TEST_P(SpaceSourceContractTest, TheWindowStateIsStoredUnderItsKeysWhenTrue) {
  {
    auto source = Open();
    ASSERT_TRUE(source->SaveRestoreRecord(TwoWindows()));
  }
  const base::DictValue dict = ReadDict(DefaultsFile());
  const base::ListValue* list = dict.FindList("slotsRestoreSnapshot");
  ASSERT_TRUE(list);
  ASSERT_EQ(list->size(), 2u);
  const base::DictValue* first = (*list)[0].GetIfDict();
  const base::DictValue* second = (*list)[1].GetIfDict();
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  EXPECT_EQ(first->FindBool("isMaximized"), true);
  EXPECT_FALSE(first->Find("isFullScreen"));
  EXPECT_EQ(second->FindBool("isFullScreen"), true);
  EXPECT_FALSE(second->Find("isMaximized"));
}

// A record of an older library has neither key: neither state. Keys the
// reader does not know are ignored and the rest of the entry is read; a
// marker that is not a boolean reads as false (Mac `as? Bool`, :5678).
TEST_P(SpaceSourceContractTest, ARecordWithoutTheStateKeysReadsAsNeither) {
  const fs::path dir = DefaultsFile().parent_path();
  fs::create_directories(dir);
  {
    std::ofstream out(dir / "account_defaults.json");
    out << R"({"slotsRestoreSnapshot":[)"
        << R"({"windowMap":{"7":"a"},"activeSpaceId":"a"},)"
        << R"({"windowMap":{"8":"b"},"isFullScreen":"yes",)"
        << R"("isMaximized":1,"frame":"{{1,2},{3,4}}","sidebarWidth":240.0},)"
        << R"({"windowMap":{"9":"c"},"isFullScreen":true,)"
        << R"("isMaximized":true,"someFutureKey":[1,2]})"
        << "]}";
  }
  const session_restore::RestoreRecord record = Open()->LoadRestoreRecord();
  ASSERT_EQ(record.size(), 3u);
  EXPECT_FALSE(record[0].maximized);
  EXPECT_FALSE(record[0].fullscreen);
  EXPECT_FALSE(record[1].maximized);
  EXPECT_FALSE(record[1].fullscreen);
  EXPECT_EQ(record[1].window_map.count(8), 1u);
  EXPECT_TRUE(record[2].maximized);
  EXPECT_TRUE(record[2].fullscreen);
  EXPECT_EQ(record[2].window_map.count(9), 1u);
}

// The windowed rectangle, under Linux's own key (Mac's `frame` is an
// AppKit string with a bottom-left origin and cannot say "no position").
TEST_P(SpaceSourceContractTest,
       TheWindowRectIsStoredWithThePositionOnlyWhenKnown) {
  session_restore::RestoreRecord record = TwoWindows();
  record[0].rect = session_restore::WindowRect{900, 600, true, 40, 50};
  record[1].rect = session_restore::WindowRect{800, 500, false, 0, 0};
  {
    auto source = Open();
    ASSERT_TRUE(source->SaveRestoreRecord(record));
  }
  const base::DictValue dict = ReadDict(DefaultsFile());
  const base::ListValue* list = dict.FindList("slotsRestoreSnapshot");
  ASSERT_TRUE(list);
  ASSERT_EQ(list->size(), 2u);
  const base::DictValue* first = (*list)[0].GetIfDict()->FindDict("windowRect");
  const base::DictValue* second =
      (*list)[1].GetIfDict()->FindDict("windowRect");
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  EXPECT_EQ(first->FindInt("width"), 900);
  EXPECT_EQ(first->FindInt("height"), 600);
  EXPECT_EQ(first->FindInt("x"), 40);
  EXPECT_EQ(first->FindInt("y"), 50);
  EXPECT_EQ(second->FindInt("width"), 800);
  EXPECT_FALSE(second->Find("x"));
  EXPECT_FALSE(second->Find("y"));
  // The next library reads back what was written, whole.
  const session_restore::RestoreRecord back = Open()->LoadRestoreRecord();
  ASSERT_EQ(back.size(), 2u);
  EXPECT_EQ(back[0].rect, record[0].rect);
  EXPECT_EQ(back[1].rect, record[1].rect);
}

TEST_P(SpaceSourceContractTest, AnEntryWithoutARectWritesNoKey) {
  {
    auto source = Open();
    ASSERT_TRUE(source->SaveRestoreRecord(TwoWindows()));
  }
  const base::DictValue dict = ReadDict(DefaultsFile());
  const base::ListValue* list = dict.FindList("slotsRestoreSnapshot");
  ASSERT_TRUE(list);
  EXPECT_FALSE((*list)[0].GetIfDict()->Find("windowRect"));
}

// A record of an older library has no key; one with a damaged key, or Mac's
// own `frame`, reads as no rectangle, and the rest of the entry is read.
TEST_P(SpaceSourceContractTest, ARectThatCannotBeReadReadsAsNone) {
  const fs::path dir = DefaultsFile().parent_path();
  fs::create_directories(dir);
  {
    std::ofstream out(dir / "account_defaults.json");
    out << R"({"slotsRestoreSnapshot":[)"
        << R"({"windowMap":{"1":"a"}},)"
        << R"({"windowMap":{"2":"a"},"frame":"{{1,2},{3,4}}"},)"
        << R"({"windowMap":{"3":"a"},"windowRect":"big"},)"
        << R"({"windowMap":{"4":"a"},"windowRect":{"width":0,"height":9}},)"
        << R"({"windowMap":{"5":"a"},"windowRect":{"width":700,"x":3}},)"
        << R"({"windowMap":{"6":"a"},"windowRect":{"width":700,)"
        << R"("height":500,"x":3}},)"
        << R"({"windowMap":{"7":"a"},"windowRect":{"width":700,)"
        << R"("height":500,"x":-30,"y":-4}})"
        << "]}";
  }
  const session_restore::RestoreRecord record = Open()->LoadRestoreRecord();
  ASSERT_EQ(record.size(), 7u);
  for (size_t i = 0; i < 5; ++i) {
    EXPECT_FALSE(record[i].rect.has_value()) << i;
  }
  // One coordinate alone is no position: the size stays.
  ASSERT_TRUE(record[5].rect.has_value());
  EXPECT_EQ(record[5].rect,
            (session_restore::WindowRect{700, 500, false, 0, 0}));
  // A window may sit partly off the screen: negative coordinates are real.
  EXPECT_EQ(record[6].rect,
            (session_restore::WindowRect{700, 500, true, -30, -4}));
}

// SlotSnapshotGhostPreservationTests.swift:115-159 and
// SlotSnapshotEntryPlanTests.swift:592-610: damage reads as "no window", a
// key that is no positive 32-bit id drops its pair, an unreadable marker
// reads as on screen, an entry left with no window is dropped
// (SpaceManager.swift:5672-5673).
TEST_P(SpaceSourceContractTest, ADamagedRestoreRecordReadsWhatIsReadable) {
  const fs::path dir = DefaultsFile().parent_path();
  fs::create_directories(dir);
  {
    std::ofstream out(dir / "account_defaults.json");
    out << R"({"slotsRestoreSnapshot":[)"
        << R"({"windowMap":{"7":"a","not-an-id":"b","0":"z","-1":"y",)"
        << R"("2147483648":"x"},"activeSpaceId":"a",)"
        << R"("isParkedOnlyEntry":"yes","isLandingEntry":1},)"
        << R"({"windowMap":{"9":12}},)"
        << R"("not-an-entry",)"
        << R"({"windowMap":"not-a-map"},)"
        << R"({"windowMap":{"5":"b"},"isParkedOnlyEntry":true,)"
        << R"("spaceProfileIds":{"b":3,"c":"P"}})"
        << "]}";
  }
  session_restore::RestoreEntry first;
  first.window_map = {{7, "a"}};
  first.active_space = "a";
  session_restore::RestoreEntry closed;
  closed.window_map = {{5, "b"}};
  closed.parked_only = true;
  closed.space_profiles = {{"c", "P"}};
  EXPECT_EQ(Open()->LoadRestoreRecord(),
            (session_restore::RestoreRecord{first, closed}));
}

TEST_P(SpaceSourceContractTest, ARestoreRecordOfTheWrongTypeReadsAsNone) {
  const fs::path dir = DefaultsFile().parent_path();
  fs::create_directories(dir);
  {
    std::ofstream out(dir / "account_defaults.json");
    out << R"({"slotsRestoreSnapshot":{"windowMap":{"7":"a"}}})";
  }
  EXPECT_TRUE(Open()->LoadRestoreRecord().empty());
}

// A write the disk refused is no write (Mac: it stays pending with the
// caller): false, and the session keeps the record it had.
TEST_P(SpaceSourceContractTest, AFailedRestoreRecordWriteIsReportedAndNotKept) {
  ReadOnlyDefaults guard(DefaultsFile().parent_path());
  if (!guard.Effective()) {
    GTEST_SKIP() << "the directory stays writable (root?)";
  }
  auto source = Open();
  testing::internal::CaptureStderr();
  EXPECT_FALSE(source->SaveRestoreRecord(TwoWindows()));
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(source->LoadRestoreRecord().empty());
  guard.Restore();
  EXPECT_TRUE(source->SaveRestoreRecord(TwoWindows()));
}

TEST_P(SpaceSourceContractTest, AStoreThatCannotOpenRefusesToCreate) {
  auto source = OpenUnopenable();
  EXPECT_EQ(source->CreateSpace(NewSpace("N"), "default-space"), "");
  ASSERT_EQ(source->LoadSpaces().size(), 1u);  // Still the built-in one.
  EXPECT_EQ(source->LoadSpaces()[0].id, "default-space");
}

TEST_P(SpaceSourceContractTest, AStoreThatDidNotOpenRefusesTheWrites) {
  auto source = OpenUnopenable();
  ASSERT_NE(source->OpenFailure(), StoreOpenFailure::kNone);
  EXPECT_FALSE(source->UpdateSpace("default-space", "x", std::nullopt));
  EXPECT_FALSE(source->SetSpaceTheme("default-space", "coral"));
  EXPECT_FALSE(source->DeleteSpace("default-space", ""));
}

TEST_P(SpaceSourceContractTest, PinsOfAStoreThatDidNotOpenRefuseEverything) {
  // A store that cannot open: the built-in source has no usable pins.
  auto source = OpenUnopenable();
  PinStore* pins = source->Pins();
  ASSERT_NE(pins, nullptr);
  EXPECT_TRUE(pins->Pins("Default", "S").empty());
  EXPECT_EQ(pins->CreatePin("Default", "S", "https://a/", "A"), "");
  EXPECT_FALSE(pins->UpdatePinUrl("g", "https://b/"));
}

TEST_P(SpaceSourceContractTest, AStoreThatDidNotOpenCannotChangeTheScope) {
  auto source = OpenUnopenable();
  PinStore* pins = source->Pins();
  EXPECT_EQ(pins->Scope(), PinnedTabScope::kProfile);
  EXPECT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "", ""),
            PinScopeChange::kUnavailable);
  EXPECT_FALSE(pins->SaveProfileNames({{"Default", "Person 1"}}));
}

TEST_P(SpaceSourceContractTest, AStoreThatDidNotOpenResolvesNothing) {
  auto source = OpenUnopenable();
  EXPECT_EQ(source->Pins()->ResolvePin("g", "Default", "s"), "");
  EXPECT_TRUE(source->Pins()->Variants("Default", "s").empty());
}

TEST_P(SpaceSourceContractTest, TheExpandedStatesAreKeptInTheDefaultsFile) {
  {
    auto source = Open();
    BookmarkStore* marks = source->Bookmarks();
    EXPECT_FALSE(marks->RootCollapsed("s1"));
    EXPECT_TRUE(marks->ExpandedFolders().empty());
    EXPECT_TRUE(marks->SetRootCollapsed("s1", true));
    EXPECT_TRUE(marks->SetRootCollapsed("s2", true));
    EXPECT_TRUE(marks->SetRootCollapsed("s1", false));
    EXPECT_TRUE(marks->SetFolderExpanded("f1", true));
    EXPECT_TRUE(marks->SetFolderExpanded("f2", true));
    EXPECT_TRUE(marks->SetFolderExpanded("f1", true));  // Twice: once.
    EXPECT_TRUE(marks->SetFolderExpanded("f2", false));
  }
  std::ifstream in(DefaultsFile());
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict.has_value()) << text;
  const base::DictValue parsed =
      dict.has_value() ? std::move(*dict) : base::DictValue();
  const base::ListValue* collapsed =
      parsed.FindList("SidebarCollapsedBookmarkRootSpaceIds");
  ASSERT_NE(collapsed, nullptr);
  ASSERT_EQ(collapsed->size(), 1u);
  EXPECT_EQ((*collapsed)[0].GetString(), "s2");
  const base::ListValue* expanded =
      parsed.FindList("SidebarExpandedBookmarkFolderIds");
  ASSERT_NE(expanded, nullptr);
  ASSERT_EQ(expanded->size(), 1u);
  EXPECT_EQ((*expanded)[0].GetString(), "f1");
  // And a new session reads them back.
  auto source = Open();
  EXPECT_TRUE(source->Bookmarks()->RootCollapsed("s2"));
  EXPECT_FALSE(source->Bookmarks()->RootCollapsed("s1"));
  EXPECT_EQ(source->Bookmarks()->ExpandedFolders(),
            (std::set<std::string>{"f1"}));
}

// The split bookmarks' bindings are a map of strings
// under Mac's key (BrowserState+Bookmark.swift:519-539); an empty map takes
// the key out; the other defaults stay.
TEST_P(SpaceSourceContractTest,
       TheSplitBookmarkBindingsAreAMapInTheDefaultsFile) {
  fs::create_directories(DefaultsFile().parent_path());
  std::ofstream(DefaultsFile()) << R"({"activeSpaceId":"s9"})";
  {
    auto source = Open();
    BookmarkStore* marks = source->Bookmarks();
    EXPECT_TRUE(marks->SplitBookmarkBindings().empty());
    EXPECT_TRUE(marks->SetSplitBookmarkBindings({{"S1", "g1"}, {"S2", "g2"}}));
    EXPECT_EQ(marks->SplitBookmarkBindings(),
              (std::map<std::string, std::string>{{"S1", "g1"}, {"S2", "g2"}}));
  }
  {
    std::ifstream in(DefaultsFile());
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    EXPECT_NE(text.find(R"("splitBookmarkBindingsBySplitId")"),
              std::string::npos)
        << text;
    EXPECT_NE(text.find("s9"), std::string::npos) << text;
  }
  {
    auto source = Open();
    EXPECT_EQ(source->Bookmarks()->SplitBookmarkBindings(),
              (std::map<std::string, std::string>{{"S1", "g1"}, {"S2", "g2"}}));
    EXPECT_TRUE(source->Bookmarks()->SetSplitBookmarkBindings({}));
  }
  std::ifstream in(DefaultsFile());
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  EXPECT_EQ(text.find("splitBookmarkBindingsBySplitId"), std::string::npos)
      << text;
}

TEST_P(SpaceSourceContractTest,
       SplitBookmarkBindingsThatAreNotAllStringsReadEmpty) {
  fs::create_directories(DefaultsFile().parent_path());
  std::ofstream(DefaultsFile())
      << R"({"splitBookmarkBindingsBySplitId":{"S1":"g1","S2":3}})";
  auto source = Open();
  EXPECT_TRUE(source->Bookmarks()->SplitBookmarkBindings().empty());
}

TEST_P(SpaceSourceContractTest, TheExpandedStatesLeaveTheOtherDefaultsAlone) {
  fs::create_directories(DefaultsFile().parent_path());
  std::ofstream(DefaultsFile())
      << R"({"activeSpaceId":"s9","spaceThemeIds":{"a":"iris"}})";
  auto source = Open();
  EXPECT_TRUE(source->Bookmarks()->SetFolderExpanded("f1", true));
  EXPECT_EQ(source->LastActiveSpace(), "s9");
  std::ifstream in(DefaultsFile());
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  EXPECT_NE(text.find("spaceThemeIds"), std::string::npos) << text;
  EXPECT_NE(text.find("iris"), std::string::npos) << text;
}

TEST_P(SpaceSourceContractTest, AMalformedStateListReadsAsNothing) {
  fs::create_directories(DefaultsFile().parent_path());
  std::ofstream(DefaultsFile())
      << R"({"SidebarCollapsedBookmarkRootSpaceIds":"x",)"
         R"("SidebarExpandedBookmarkFolderIds":[1,"f1",null]})";
  auto source = Open();
  EXPECT_FALSE(source->Bookmarks()->RootCollapsed("x"));
  EXPECT_EQ(source->Bookmarks()->ExpandedFolders(),
            (std::set<std::string>{"f1"}));
}

TEST_P(SpaceSourceContractTest, AFailedStateWriteLeavesNothingInTheSession) {
  ReadOnlyDefaults guard(DefaultsFile().parent_path());
  if (!guard.Effective()) {
    GTEST_SKIP() << "the directory stays writable (root?)";
  }
  auto source = Open();
  testing::internal::CaptureStderr();
  EXPECT_FALSE(source->Bookmarks()->SetFolderExpanded("f1", true));
  EXPECT_FALSE(source->Bookmarks()->SetRootCollapsed("s1", true));
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(source->Bookmarks()->ExpandedFolders().empty());
  EXPECT_FALSE(source->Bookmarks()->RootCollapsed("s1"));
  guard.Restore();
  EXPECT_TRUE(source->Bookmarks()->SetFolderExpanded("f1", true));
  EXPECT_EQ(source->Bookmarks()->ExpandedFolders().count("f1"), 1u);
}

TEST_P(SpaceSourceContractTest,
       BookmarksOfAStoreThatDidNotOpenRefuseEverything) {
  auto source = OpenUnopenable();
  BookmarkStore* marks = source->Bookmarks();
  ASSERT_NE(marks, nullptr);
  EXPECT_TRUE(marks->Nodes("Default", "S").empty());
  EXPECT_EQ(
      marks->CreateBookmark("Default", "S", "", "https://a/", "A", nullptr),
      "");
  EXPECT_EQ(marks->CreateFolder("Default", "S", "", "F"), "");
  EXPECT_FALSE(marks->Delete("g"));
  EXPECT_FALSE(marks->SetFolderExpanded("f", true));
}

// --- The Space writes (the client core's store's tests, moved here so that
// both stores meet them). Seeded through CreateSpace: the ids are those each
// store answers. ---

// A Space as a test seeds it: "Name <tag>", "#112233", "icon-<tag>", no
// theme, of |profile|; its id.
std::string SeedSpace(SpaceSource& source,
                      const std::string& tag,
                      const std::string& profile,
                      const std::string& after = "") {
  SpaceInfo info;
  info.name = "Name " + tag;
  info.color = "#112233";
  info.icon = "icon-" + tag;
  info.profile_id = profile;
  const std::string id = source.CreateSpace(info, after);
  EXPECT_FALSE(id.empty()) << tag;
  return id;
}

std::vector<std::string> IdsOf(const std::vector<SpaceInfo>& spaces) {
  std::vector<std::string> ids;
  ids.reserve(spaces.size());
  for (const SpaceInfo& info : spaces) {
    ids.push_back(info.id);
  }
  return ids;
}

// A signed-in account's data is its own, under users/<AccountDirName(sub)>
// (Mac Account.swift:82-87, Windows phi_account_storage.cc:78-82).
TEST_P(SpaceSourceContractTest, AnAccountsStoreIsSeparateFromTheGuests) {
  {
    auto account = Open("auth0|abc");
    SeedSpace(*account, "mine", "Default");
    EXPECT_EQ(2u, account->LoadSpaces().size());
  }
  EXPECT_EQ(1u, Open()->LoadSpaces().size());
  EXPECT_EQ(2u, Open("auth0|abc")->LoadSpaces().size());
  EXPECT_EQ(1u, Open("auth0|xyz")->LoadSpaces().size());
  // The directory name follows the core's rule, not the raw id.
  EXPECT_TRUE(fs::is_directory(GetParam()->AccountDir(root_, "auth0|abc")));
}

TEST_P(SpaceSourceContractTest, TheGuestAccountIdOpensTheGuestStore) {
  SeedSpace(*Open(), "mine", "Default");
  EXPECT_EQ(2u, Open(port::kGuestAccountId)->LoadSpaces().size());
}

TEST_P(SpaceSourceContractTest, SeededSpacesComeBackInOrderWithTheirProfiles) {
  std::string s2;
  std::string s3;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Work");
    s3 = SeedSpace(*source, "s3", "Default");
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 3u);
  EXPECT_EQ(spaces[0].id, "default-space");
  EXPECT_EQ(spaces[1].id, s2);
  EXPECT_EQ(spaces[1].profile_id, "Work");
  EXPECT_EQ(spaces[1].name, "Name s2");
  EXPECT_EQ(spaces[1].icon, "icon-s2");
  EXPECT_EQ(spaces[2].id, s3);
}

TEST_P(SpaceSourceContractTest,
       ACreatedSpaceSitsAfterTheAnchorAndSurvivesARestart) {
  std::string s2;
  std::string s3;
  std::string id;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    s3 = SeedSpace(*source, "s3", "Default");
    id = source->CreateSpace(NewSpace("Fresh"), "default-space");
    ASSERT_FALSE(id.empty());
    EXPECT_EQ((std::vector<std::string>{"default-space", id, s2, s3}),
              IdsOf(source->LoadSpaces()));
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 4u);
  EXPECT_EQ(spaces[0].id, "default-space");
  EXPECT_EQ(spaces[1].id, id);  // The order is on disk.
  EXPECT_EQ(spaces[1].name, "Fresh");
  EXPECT_EQ(spaces[1].icon, "phi:phi-icon-mail");
  EXPECT_EQ(spaces[1].color, "#8AE25A");
  EXPECT_EQ(spaces[1].profile_id, "Work");  // The given one, no default.
  EXPECT_EQ(spaces[1].theme, "mint");
  EXPECT_EQ(spaces[0].theme, "");  // Not pinned: nothing invented.
  EXPECT_EQ(spaces[2].id, s2);
  EXPECT_EQ(spaces[3].id, s3);
}

TEST_P(SpaceSourceContractTest, AnAnchorThatIsNotThereAppendsToTheEnd) {
  auto source = Open();
  SeedSpace(*source, "s2", "Default");
  const std::string id = source->CreateSpace(NewSpace("Last"), "gone");
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(source->LoadSpaces().back().id, id);
}

TEST_P(DefaultsThemeContractTest, TheThemeIsKeptTheWayMacAndWindowsKeepIt) {
  auto source = Open();
  const std::string id = source->CreateSpace(NewSpace("T", "coral"), "");
  ASSERT_FALSE(id.empty());
  source->SaveLastActiveSpace(id);
  // Key spaceThemeIds, {spaceId: themeId} (AccountUserDefaults.swift:328,
  // phi_account_storage.h:107), next to the active Space. Compared as
  // values, not as text.
  const base::DictValue now = ReadDict(DefaultsFile());
  ASSERT_NE(now.FindDict("spaceThemeIds"), nullptr);
  EXPECT_EQ(now.FindDict("spaceThemeIds")->size(), 1u);
  EXPECT_EQ(*now.FindDict("spaceThemeIds")->FindString(id), "coral");
  EXPECT_EQ(*now.FindString("activeSpaceId"), id);
}

TEST_P(SpaceSourceContractTest, ThemesPinnedBeforeAreKeptWhenAnotherIsAdded) {
  std::string a;
  std::string b;
  {
    auto source = Open();
    a = source->CreateSpace(NewSpace("A", "iris"), "");
    b = source->CreateSpace(NewSpace("B", "amber"), a);
  }
  std::map<std::string, std::string> themes;
  for (const SpaceInfo& info : Open()->LoadSpaces()) {
    themes[info.id] = info.theme;
  }
  EXPECT_EQ(themes[a], "iris");
  EXPECT_EQ(themes[b], "amber");
}

TEST_P(DefaultsThemeContractTest, ADefaultsFileWithSpaceThemeIdsIsRead) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
  }
  // Written after the create: the id is the store's.
  std::ofstream(DefaultsFile())
      << R"({"activeSpaceId":")" << s2 << R"(","spaceThemeIds":{")" << s2
      << R"(":"mist"}})";
  auto source = Open();
  EXPECT_EQ(source->LastActiveSpace(), s2);
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(spaces.size(), 2u);
  EXPECT_EQ(spaces[1].theme, "mist");
}

// Windows writes numbers, booleans and dictionaries into the same file
// (a Linux choice): they must neither block the theme nor be lost.
TEST_P(SpaceSourceContractTest, MembersOfAnyTypeDoNotBlockTheTheme) {
  {
    Open();
  }
  fs::create_directories(DefaultsFile().parent_path());
  {
    std::ofstream out(DefaultsFile());
    out << R"({"sidebarWidth":300,"on":true,"none":null,"list":[1,"a",{"k":2}],)"
           R"("nested":{"a":1.5},"spaceThemeIds":{"old":"iris"}})";
  }
  auto source = Open();
  testing::internal::CaptureStderr();
  const std::string id = source->CreateSpace(NewSpace("U", "coral"), "");
  source->SaveLastActiveSpace(id);
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "");
  ASSERT_FALSE(id.empty());
  const base::DictValue now = ReadDict(DefaultsFile());
  // What it does not understand is kept by meaning ...
  EXPECT_EQ(now.FindInt("sidebarWidth"), 300);
  EXPECT_EQ(now.FindBool("on"), true);
  ASSERT_NE(now.Find("none"), nullptr);
  EXPECT_TRUE(now.Find("none")->is_none());
  ASSERT_NE(now.FindList("list"), nullptr);
  EXPECT_EQ(now.FindList("list")->size(), 3u);
  ASSERT_NE(now.FindDict("nested"), nullptr);
  EXPECT_EQ(now.FindDict("nested")->FindDouble("a"), 1.5);
  // ... and what it owns is written next to it.
  ASSERT_NE(now.FindDict("spaceThemeIds"), nullptr);
  EXPECT_EQ(*now.FindDict("spaceThemeIds")->FindString("old"), "iris");
  ExpectThemeKept(*source, now, id, "coral",
                  GetParam()->ThemesInDefaultsFile());
  EXPECT_EQ(*now.FindString("activeSpaceId"), id);
}

TEST_P(DefaultsThemeContractTest,
       AMapOfTheWrongTypeIsReplacedByTheOneThisClassOwns) {
  {
    Open();
  }
  fs::create_directories(DefaultsFile().parent_path());
  {
    std::ofstream out(DefaultsFile());
    out << R"({"spaceThemeIds":5,"sidebarWidth":300})";
  }
  auto source = Open();
  const std::string id = source->CreateSpace(NewSpace("U", "coral"), "");
  ASSERT_FALSE(id.empty());
  // The wrong-typed member is the file's own business: replaced by the map
  // this class owns (Mac reads `as? [String: String]` and falls back to
  // empty), the rest stays.
  const base::DictValue now = ReadDict(DefaultsFile());
  EXPECT_EQ(now.FindInt("sidebarWidth"), 300);
  ASSERT_NE(now.FindDict("spaceThemeIds"), nullptr);
  EXPECT_EQ(*now.FindDict("spaceThemeIds")->FindString(id), "coral");
}

// A defaults file that is not a JSON object is
// renamed aside and read as empty, and saving works, as Windows does
// (phi_file_io.cc:123-137 PhiQuarantineFile, :154-159 PhiReadJsonFile).
TEST_P(SpaceSourceContractTest,
       ADefaultsFileThatIsNotAnObjectIsSetAsideAndSavingWorks) {
  for (const char* text : {"[1,2]", "{\"a\":", "", "nonsense"}) {
    GetParam()->Settle();
    fs::remove_all(root_ / "Phi");
    {
      Open();
    }
    const fs::path file = DefaultsFile();
    fs::create_directories(file.parent_path());
    {
      std::ofstream out(file);
      out << text;
    }
    auto source = Open();
    EXPECT_EQ(source->LastActiveSpace(), "") << text;  // Read as empty.
    // The damaged file is aside under the name Windows gives it, as it was.
    std::vector<fs::path> aside;
    for (const auto& entry : fs::directory_iterator(file.parent_path())) {
      const std::string name = entry.path().filename().string();
      if (name.rfind("account_defaults.json.corrupt-", 0) == 0) {
        aside.push_back(entry.path());
      }
    }
    ASSERT_EQ(aside.size(), 1u) << text;
    const std::string stamp = aside[0].filename().string().substr(
        std::string("account_defaults.json.corrupt-").size());
    EXPECT_FALSE(stamp.empty()) << text;
    EXPECT_EQ(stamp.find_first_not_of("0123456789"), std::string::npos) << text;
    EXPECT_EQ(ReadFile(aside[0]), text);
    // Saving works.
    testing::internal::CaptureStderr();
    const std::string id = source->CreateSpace(NewSpace("U", "coral"), "");
    source->SaveLastActiveSpace(id);
    testing::internal::GetCapturedStderr();
    ASSERT_FALSE(id.empty()) << text;
    const base::DictValue now = ReadDict(file);
    EXPECT_EQ(*now.FindString("activeSpaceId"), id) << text;
    ExpectThemeKept(*source, now, id, "coral",
                    GetParam()->ThemesInDefaultsFile());
    source.reset();
    EXPECT_EQ(Open()->LastActiveSpace(), id);
  }
}

// A file that exists but cannot be read is not the same: nothing is known
// about it, so it is left alone and saving is off (Windows kUnreadable,
// phi_account_storage.cc:114-120).
TEST_P(SpaceSourceContractTest, ADefaultsFileThatCannotBeReadIsNotWrittenOver) {
  {
    Open();
  }
  const fs::path file = DefaultsFile();
  fs::create_directories(file.parent_path());
  {
    std::ofstream out(file);
    out << "{\"activeSpaceId\":\"x\"}";
  }
  ::chmod(file.c_str(), 0000);
  auto source = Open();
  testing::internal::CaptureStderr();
  const std::string id = source->CreateSpace(NewSpace("U"), "");
  source->SaveLastActiveSpace(id);
  testing::internal::GetCapturedStderr();
  ::chmod(file.c_str(), 0644);
  EXPECT_FALSE(id.empty());
  EXPECT_EQ(ReadFile(file), "{\"activeSpaceId\":\"x\"}");
  for (const auto& entry : fs::directory_iterator(file.parent_path())) {
    EXPECT_EQ(entry.path().filename().string(), "account_defaults.json");
  }
}

// Windows logs a failed defaults write and keeps the pin in memory
// (phi_account_storage.cc:237-243), so the session shows a theme a restart
// loses. Here the session matches the disk.
TEST_P(DefaultsThemeContractTest,
       AFailedDefaultsWriteLeavesNoThemeInTheSession) {
  ReadOnlyDefaults guard(DefaultsFile().parent_path());
  if (!guard.Effective()) {
    GTEST_SKIP() << "the directory stays writable (root?)";
  }
  auto source = Open();
  testing::internal::CaptureStderr();
  const std::string id = source->CreateSpace(NewSpace("T", "coral"), "");
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(id.empty());  // The Space is in the store.
  EXPECT_NE(log.find("write failed"), std::string::npos) << log;
  for (const SpaceInfo& info : source->LoadSpaces()) {
    EXPECT_EQ(info.theme, "") << info.id;  // As after a restart.
  }
}

// The writes behind the Space menus.

TEST_P(SpaceSourceContractTest,
       RenamingAndChangingTheIconAreKeptAndAreIndependent) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    EXPECT_TRUE(source->UpdateSpace(s2, "Renamed", std::nullopt));
    EXPECT_TRUE(source->UpdateSpace(s2, std::nullopt, "phi:phi-icon-mail"));
    EXPECT_FALSE(source->UpdateSpace("nope", "x", std::nullopt));
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 2u);
  EXPECT_EQ(spaces[1].name, "Renamed");
  EXPECT_EQ(spaces[1].icon, "phi:phi-icon-mail");
  EXPECT_EQ(spaces[1].color, "#112233");  // Untouched.
}

TEST_P(SpaceSourceContractTest, AThemeIsKeptForTheSpaceAcrossARestart) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    EXPECT_TRUE(source->SetSpaceTheme(s2, "coral"));
    EXPECT_FALSE(source->SetSpaceTheme("nope", "coral"));  // No such Space.
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 2u);
  EXPECT_EQ(spaces[1].theme, "coral");
  EXPECT_EQ(spaces[0].theme, "");
}

// Change Profile (Mac LocalStore+Space.swift:204-260), the
// Space's part: it moves to the profile, across a reopen; the default Space,
// the same profile, an empty one and an unknown Space are refused. Its
// bookmarks: AReboundSpacesBookmarksGoWithIt; its pins:
// ChangingTheProfileLeavesTheProfilesPins.
TEST_P(SpaceSourceContractTest, ChangingTheProfileMovesTheSpace) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    ASSERT_FALSE(s2.empty());
    EXPECT_FALSE(source->ChangeSpaceProfile("default-space", "Profile 1"));
    EXPECT_FALSE(source->ChangeSpaceProfile(s2, "Default"));
    EXPECT_FALSE(source->ChangeSpaceProfile(s2, ""));
    EXPECT_FALSE(source->ChangeSpaceProfile("nope", "Profile 1"));
    EXPECT_TRUE(source->ChangeSpaceProfile(s2, "Profile 1"));
    ASSERT_EQ(source->LoadSpaces().size(), 2u);
    EXPECT_EQ(source->LoadSpaces()[1].profile_id, "Profile 1");
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 2u);
  EXPECT_EQ(spaces[1].profile_id, "Profile 1");
}

// --- The pin writes (the client core's store's tests, moved here so that both
// stores meet them). The scope is each store's first one, Profile. ---

// A store that cannot open, in |dir| (a test's own directory keeps its
// store, which OpenUnopenable could not spoil).
std::unique_ptr<SpaceSource> UnopenableIn(
    const SpaceSourceImplementation& implementation,
    const fs::path& dir) {
  fs::create_directories(dir);
  return implementation.OpenUnopenable(dir.string());
}

// Change Profile (Mac LocalStore+Space.swift:204-260),
// the pins' part: pins kept per profile stay with theirs (the core's
// RebindSpace names PINS, DC crates/phi-store/src/data_read.rs).
TEST_P(SpaceSourceContractTest, ChangingTheProfileLeavesTheProfilesPins) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    ASSERT_FALSE(s2.empty());
    ASSERT_FALSE(
        source->Pins()->CreatePin("Default", s2, "https://p/", "P").empty());
    EXPECT_TRUE(source->ChangeSpaceProfile(s2, "Profile 1"));
  }
  auto again = Open();
  EXPECT_TRUE(again->Pins()->Pins("Profile 1", s2).empty());
  EXPECT_EQ(again->Pins()->Pins("Default", s2).size(), 1u);
}

TEST_P(SpaceSourceContractTest, PinsAreKeptPerProfileAndShareAcrossItsSpaces) {
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    ASSERT_NE(pins, nullptr);
    EXPECT_TRUE(pins->Pins("Default", "SPACE-A").empty());
    const std::string a =
        pins->CreatePin("Default", "SPACE-A", "https://a/", "A");
    const std::string a2 =
        pins->CreatePin("Default", "SPACE-A", "https://a/", "A again");
    ASSERT_FALSE(a.empty());
    ASSERT_FALSE(a2.empty());
    EXPECT_NE(a, a2);  // The same URL twice is two records.
    // Another Space of the profile and another profile (the store's scope).
    EXPECT_EQ(pins->Pins("Default", "SPACE-B").size(), 2u);
    EXPECT_TRUE(pins->Pins("Profile 2", "SPACE-C").empty());
    const std::vector<PinRecord> list = pins->Pins("Default", "SPACE-A");
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(list[0].guid, a);  // Appended in order.
    EXPECT_EQ(list[0].url, "https://a/");
    EXPECT_EQ(list[1].title, "A again");
    EXPECT_TRUE(pins->UpdatePinUrl(a, "https://a/next"));
    EXPECT_TRUE(pins->UpdatePinIcon(a2, "phi:star"));
    EXPECT_TRUE(pins->SetLastSeen(a));
  }
  // Reopened: records, URL and icon persist (this is the store, not session
  // restore).
  auto source = Open();
  const std::vector<PinRecord> list =
      source->Pins()->Pins("Default", "SPACE-A");
  ASSERT_EQ(list.size(), 2u);
  EXPECT_EQ(list[0].url, "https://a/next");
  EXPECT_EQ(list[0].icon, "");
  EXPECT_EQ(list[1].icon, "phi:star");
  EXPECT_TRUE(source->Pins()->UpdatePinIcon(list[1].guid, "default"));
  EXPECT_EQ(source->Pins()->Pins("Default", "SPACE-A")[1].icon, "");
  EXPECT_TRUE(source->Pins()->RemovePin(list[0].guid, "Default", "SPACE-A"));
  EXPECT_EQ(source->Pins()->Pins("Default", "SPACE-A").size(), 1u);
  EXPECT_FALSE(source->Pins()->RemovePin("nope", "Default", "SPACE-A"));
}

// The editor's Save writes the title and the address in
// one write (Mac updatePinnedTab, LocalStore+PinnedTabScope.swift:361-389).
TEST_P(SpaceSourceContractTest, UpdatePinWritesTheTitleAndTheUrl) {
  std::string guid;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    guid = pins->CreatePin("Default", "SPACE-A", "https://a/", "A");
    EXPECT_TRUE(pins->UpdatePin(guid, "https://b/", "Mail"));
    EXPECT_FALSE(pins->UpdatePin("nope", "https://b/", "Mail"));
    EXPECT_FALSE(pins->UpdatePin(guid, "", "Empty URL"));
  }
  {
    auto source = Open();
    const std::vector<PinRecord> list =
        source->Pins()->Pins("Default", "SPACE-A");
    ASSERT_EQ(list.size(), 1u);
    EXPECT_EQ(list[0].url, "https://b/");
    EXPECT_EQ(list[0].title, "Mail");
  }
  EXPECT_FALSE(UnopenableIn(*GetParam(), root_ / "unopenable")
                   ->Pins()
                   ->UpdatePin(guid, "https://c/", "C"));
}

// Pin Split of two writes two records as one unit with the split's layout,
// appended (Mac pinSplit, BrowserState+Split.swift:1252-1258); Pins lists
// them together, the first pane first, and keeps it across a reopen.
// Removing one keeps the other alone (the core's RemovePin; the data core's
// DeletePin with only_this_pane); removing the unit takes both.
TEST_P(SpaceSourceContractTest, APinnedSplitIsOneUnitOfRecords) {
  std::string c;
  std::vector<std::string> ab;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    c = pins->CreatePin("Default", "SPACE-A", "https://c/", "C");
    ab = pins->CreatePinUnit("Default", "SPACE-A",
                             {{"https://a/", "A"}, {"https://b/", "B"}},
                             "horizontal", std::nullopt);
    ASSERT_EQ(ab.size(), 2u);
  }
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    std::vector<PinRecord> list = pins->Pins("Default", "SPACE-A");
    ASSERT_EQ(list.size(), 3u);
    EXPECT_EQ(list[0].guid, c);
    EXPECT_TRUE(list[0].unit.empty());
    EXPECT_EQ(list[1].guid, ab[0]);
    EXPECT_EQ(list[1].url, "https://a/");
    EXPECT_EQ(list[1].unit, ab);
    EXPECT_EQ(list[1].layout, "horizontal");
    EXPECT_EQ(list[2].guid, ab[1]);
    EXPECT_EQ(list[2].unit, ab);
    EXPECT_EQ(list[2].layout, "horizontal");
    EXPECT_TRUE(pins->RemovePin(ab[0], "Default", "SPACE-A"));
    list = pins->Pins("Default", "SPACE-A");
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(list[1].guid, ab[1]);
    EXPECT_TRUE(list[1].unit.empty());
    EXPECT_EQ(list[1].layout, "");
    const std::vector<std::string> de = pins->CreatePinUnit(
        "Default", "SPACE-A", {{"https://d/", "D"}, {"https://e/", "E"}},
        "vertical", std::nullopt);
    ASSERT_EQ(de.size(), 2u);
    EXPECT_TRUE(pins->RemovePinUnit(de[1], "Default", "SPACE-A"));
    list = pins->Pins("Default", "SPACE-A");
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(list[0].guid, c);
    EXPECT_EQ(list[1].guid, ab[1]);
  }
  EXPECT_TRUE(UnopenableIn(*GetParam(), root_ / "unopenable")
                  ->Pins()
                  ->CreatePinUnit("Default", "SPACE-A",
                                  {{"https://a/", "A"}, {"https://b/", "B"}},
                                  "vertical", std::nullopt)
                  .empty());
}

// Convert on a pinned split (Mac updatePinnedSplitLayout,
// BrowserState+Split.swift:1353-1360; the data core's SetPinSplit of the
// unit as it stands, DataCorePinStore.swift:448-458): both records of the
// pair take the new layout in one call, members and order kept, across a
// reopen. A record in no unit is refused and keeps what it had.
TEST_P(SpaceSourceContractTest, APinnedSplitTakesANewLayoutWhole) {
  std::string c;
  std::vector<std::string> ab;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    c = pins->CreatePin("Default", "SPACE-A", "https://c/", "C");
    ab = pins->CreatePinUnit("Default", "SPACE-A",
                             {{"https://a/", "A"}, {"https://b/", "B"}},
                             "vertical", std::nullopt);
    ASSERT_EQ(ab.size(), 2u);
    EXPECT_TRUE(pins->SetPinUnitLayout(ab[1], "horizontal"));
    EXPECT_FALSE(pins->SetPinUnitLayout(c, "horizontal"));
    EXPECT_FALSE(pins->SetPinUnitLayout("no-such-pin", "horizontal"));
  }
  auto source = Open();
  const std::vector<PinRecord> list =
      source->Pins()->Pins("Default", "SPACE-A");
  ASSERT_EQ(list.size(), 3u);
  EXPECT_EQ(list[0].guid, c);
  EXPECT_TRUE(list[0].unit.empty());
  EXPECT_EQ(list[0].layout, "");
  for (size_t i = 0; i < 2; ++i) {
    EXPECT_EQ(list[1 + i].guid, ab[i]);
    EXPECT_EQ(list[1 + i].unit, ab);
    EXPECT_EQ(list[1 + i].layout, "horizontal");
  }
}

// A pinned split that takes the place of one just freed (Mac
// demotePinnedSplitLeavingPlaceholder, BrowserState+Split.swift:1755-1759,
// the place as the core's CreatePins.index, PinStore.swift:163-176): the
// pair's records go in at the row index given, before the record that was
// there; no index appends.
TEST_P(SpaceSourceContractTest, APinnedPairCreatedAtAPlaceSitsThere) {
  for (const size_t index : {0u, 1u, 3u}) {
    SCOPED_TRACE(index);
    const std::filesystem::path root = root_ / ("at-" + std::to_string(index));
    std::filesystem::create_directories(root);
    std::vector<std::string> singles;
    std::vector<std::string> pair;
    {
      auto source = GetParam()->Open(root.string(), "");
      PinStore* pins = source->Pins();
      for (const char* name : {"c", "d", "e"}) {
        singles.push_back(pins->CreatePin(
            "Default", "SPACE-A", std::string("https://") + name + "/", name));
      }
      pair = pins->CreatePinUnit("Default", "SPACE-A",
                                 {{"https://a/", "A"}, {"https://b/", "B"}},
                                 "horizontal", index);
      ASSERT_EQ(pair.size(), 2u);
    }
    auto source = GetParam()->Open(root.string(), "");
    std::vector<std::string> expected = singles;
    expected.insert(expected.begin() + static_cast<std::ptrdiff_t>(index),
                    pair.begin(), pair.end());
    const std::vector<PinRecord> list =
        source->Pins()->Pins("Default", "SPACE-A");
    std::vector<std::string> guids;
    guids.reserve(list.size());
    for (const PinRecord& record : list) {
      guids.push_back(record.guid);
    }
    EXPECT_EQ(guids, expected);
    ASSERT_EQ(list.size(), 5u);
    EXPECT_EQ(list[index].unit, pair);
    EXPECT_EQ(list[index + 1].layout, "horizontal");
    EXPECT_EQ(list[index + 1].url, "https://b/");
  }
}

std::vector<std::string> TitlesOf(const std::vector<PinRecord>& records) {
  std::vector<std::string> titles;
  titles.reserve(records.size());
  for (const PinRecord& record : records) {
    titles.push_back(record.title);
  }
  return titles;
}

// A drag in the pinned grid (Mac movePinnedTab, BrowserState.swift:
// 8628-8654): the record goes before the one named, "" for the end; a move to
// where it is succeeds; the order survives a reopen.
TEST_P(SpaceSourceContractTest, APinnedRecordMovesBeforeAnother) {
  using Titles = std::vector<std::string>;
  std::vector<std::string> abc;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    const auto move = [&](const std::string& guid, const std::string& before) {
      return pins->MovePinUnit(guid, before, "Default", "SPACE-A");
    };
    const auto titles = [&] {
      return TitlesOf(pins->Pins("Default", "SPACE-A"));
    };
    for (const char* name : {"a", "b", "c"}) {
      abc.push_back(pins->CreatePin(
          "Default", "SPACE-A", std::string("https://") + name + "/", name));
    }
    EXPECT_TRUE(move(abc[0], abc[2]));
    EXPECT_EQ(titles(), (Titles{"b", "a", "c"}));
    EXPECT_TRUE(move(abc[0], abc[2]));
    EXPECT_EQ(titles(), (Titles{"b", "a", "c"}));
    EXPECT_TRUE(move(abc[2], abc[1]));
    EXPECT_EQ(titles(), (Titles{"c", "b", "a"}));
    EXPECT_TRUE(move(abc[2], ""));
    EXPECT_EQ(titles(), (Titles{"b", "a", "c"}));
    EXPECT_FALSE(move("no-such-pin", ""));
    EXPECT_FALSE(move("no-such-pin", abc[1]));
    EXPECT_FALSE(move(abc[0], "no-such-pin"));
    EXPECT_FALSE(move(abc[0], abc[0]));
    EXPECT_EQ(titles(), (Titles{"b", "a", "c"}));
    EXPECT_TRUE(move(abc[1], ""));
  }
  EXPECT_EQ(TitlesOf(Open()->Pins()->Pins("Default", "SPACE-A")),
            (Titles{"a", "c", "b"}));
  EXPECT_FALSE(UnopenableIn(*GetParam(), root_ / "unopenable")
                   ->Pins()
                   ->MovePinUnit(abc[0], "", "Default", "SPACE-A"));
}

// Mac movePinnedSplit (BrowserState.swift:8659-8684): a pinned split moves
// whole, whichever pane names it, its panes in their order, and nothing
// lands between them.
TEST_P(SpaceSourceContractTest, APinnedSplitMovesWholeAndStaysWhole) {
  using Titles = std::vector<std::string>;
  std::vector<std::string> pair;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    const auto move = [&](const std::string& guid, const std::string& before) {
      return pins->MovePinUnit(guid, before, "Default", "SPACE-A");
    };
    const auto titles = [&] {
      return TitlesOf(pins->Pins("Default", "SPACE-A"));
    };
    const std::string c =
        pins->CreatePin("Default", "SPACE-A", "https://c/", "c");
    pair = pins->CreatePinUnit("Default", "SPACE-A",
                               {{"https://l/", "l"}, {"https://r/", "r"}},
                               "horizontal", std::nullopt);
    ASSERT_EQ(pair.size(), 2u);
    const std::string d =
        pins->CreatePin("Default", "SPACE-A", "https://d/", "d");
    ASSERT_EQ(titles(), (Titles{"c", "l", "r", "d"}));
    EXPECT_TRUE(move(d, pair[1]));
    EXPECT_EQ(titles(), (Titles{"c", "d", "l", "r"}));
    EXPECT_TRUE(move(pair[1], c));
    EXPECT_EQ(titles(), (Titles{"l", "r", "c", "d"}));
    EXPECT_FALSE(move(pair[0], pair[1]));
    EXPECT_TRUE(move(pair[0], d));
    EXPECT_EQ(titles(), (Titles{"c", "l", "r", "d"}));
    EXPECT_TRUE(move(c, ""));
    EXPECT_EQ(titles(), (Titles{"l", "r", "d", "c"}));
    EXPECT_TRUE(move(pair[0], ""));
  }
  const std::vector<PinRecord> list =
      Open()->Pins()->Pins("Default", "SPACE-A");
  EXPECT_EQ(TitlesOf(list), (Titles{"d", "c", "l", "r"}));
  ASSERT_EQ(list.size(), 4u);
  EXPECT_EQ(list[2].unit, pair);
  EXPECT_EQ(list[3].layout, "horizontal");
}

std::vector<std::string> UrlsOf(const std::vector<PinRecord>& records) {
  std::vector<std::string> urls;
  urls.reserve(records.size());
  for (const PinRecord& record : records) {
    urls.push_back(record.url);
  }
  return urls;
}

// --- The scope change (the client core's store's tests, moved here so that
// both stores meet them; a profile the data core's tests do not list is
// "Profile 1"). ---

// The core's default is Profile (Mac LocalStore+PinnedTabScope.swift:104-106);
// a change is kept across a reopen.
TEST_P(SpaceSourceContractTest,
       TheScopeIsProfileUntilChangedAndSurvivesAReopen) {
  {
    auto source = Open();
    SeedSpace(*source, "s2", "Default");
    PinStore* pins = source->Pins();
    EXPECT_EQ(pins->Scope(), PinnedTabScope::kProfile);
    EXPECT_EQ(
        pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
        PinScopeChange::kChanged);
    EXPECT_EQ(pins->Scope(), PinnedTabScope::kSpace);
  }
  EXPECT_EQ(Open()->Pins()->Scope(), PinnedTabScope::kSpace);
}

// The core answers false both for the scope it has and for a failed write
// (phi_local_store.h ChangePinScope); the store tells them apart.
TEST_P(SpaceSourceContractTest, ChangingToTheScopeItHasWritesNothing) {
  auto source = Open();
  PinStore* pins = source->Pins();
  const std::string a =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  EXPECT_EQ(pins->ChangeScope(PinnedTabScope::kProfile, "Default", ""),
            PinScopeChange::kUnchanged);
  const std::vector<PinRecord> after = pins->Pins("Default", "default-space");
  ASSERT_EQ(after.size(), 1u);
  EXPECT_EQ(after[0].guid, a);  // Not migrated: a migration makes new guids.
}

// A guid alone finds a record of the current
// scope with its owner (Mac isPinnedTabInActiveScope,
// LocalStore+PinnedTabScope.swift:282-292); a backup a change of scope left
// is not one, its copy is, and RemovePin with that owner deletes it.
TEST_P(SpaceSourceContractTest, ActivePinFindsOnlyRecordsOfTheCurrentScope) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  PinStore* pins = source->Pins();
  const std::string a = pins->CreatePin("Default", s2, "https://a/", "A");
  ASSERT_TRUE(pins->ActivePin(a).has_value());
  ActivePinRecord found = pins->ActivePin(a).value_or(ActivePinRecord{});
  EXPECT_EQ(found.profile_id, "Default");
  EXPECT_EQ(found.space_id, "");  // Profile scope keeps no Space.
  EXPECT_EQ(found.record.url, "https://a/");
  EXPECT_FALSE(pins->ActivePin("nope"));

  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  EXPECT_FALSE(pins->ActivePin(a));  // The backup.
  const std::vector<PinRecord> copies = pins->Pins("Default", s2);
  ASSERT_EQ(copies.size(), 1u);
  ASSERT_TRUE(pins->ActivePin(copies[0].guid).has_value());
  found = pins->ActivePin(copies[0].guid).value_or(ActivePinRecord{});
  EXPECT_EQ(found.space_id, s2);
  EXPECT_TRUE(
      pins->RemovePin(copies[0].guid, found.profile_id, found.space_id));
  EXPECT_TRUE(pins->Pins("Default", s2).empty());
  EXPECT_FALSE(
      UnopenableIn(*GetParam(), root_ / "unopenable")->Pins()->ActivePin(a));
}

// Mac testProfileToSpaceCopiesRowsWithIndependentGuidsAndRemappedSplitPartners
// (PinnedTabScopeTests.swift:150): each Space gets its profile's set, as
// copies that change independently.
TEST_P(SpaceSourceContractTest,
       ProfileToSpaceCopiesTheProfilesSetIntoEachSpace) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  const std::string w1 = SeedSpace(*source, "w1", "Work");
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Default", "default-space", "https://b/", "B");
  pins->CreatePin("Work", w1, "https://w/", "W");
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  const std::vector<PinRecord> a = pins->Pins("Default", "default-space");
  const std::vector<PinRecord> b = pins->Pins("Default", s2);
  EXPECT_EQ(UrlsOf(a), (std::vector<std::string>{"https://a/", "https://b/"}));
  EXPECT_EQ(UrlsOf(b), (std::vector<std::string>{"https://a/", "https://b/"}));
  EXPECT_EQ(UrlsOf(pins->Pins("Work", w1)),
            (std::vector<std::string>{"https://w/"}));
  ASSERT_EQ(a.size(), 2u);
  ASSERT_EQ(b.size(), 2u);
  EXPECT_NE(a[0].guid, b[0].guid);
  ASSERT_TRUE(pins->UpdatePinUrl(a[0].guid, "https://changed/"));
  EXPECT_EQ(pins->Pins("Default", "default-space")[0].url, "https://changed/");
  EXPECT_EQ(pins->Pins("Default", s2)[0].url, "https://a/");
  // A new pin in one Space is that Space's only (Mac
  // testSpaceScopeNewWriteOnlyChangesItsSpaceCollection, :712).
  pins->CreatePin("Default", s2, "https://n/", "N");
  EXPECT_EQ(pins->Pins("Default", "default-space").size(), 2u);
  EXPECT_EQ(pins->Pins("Default", s2).size(), 3u);
}

// Mac testProfileToAppMergesProfilesAndAppToProfileCopiesMergedCollection
// (:642); the preferred owner's collection comes first (PTS:678-721).
TEST_P(SpaceSourceContractTest, ProfileToAppMergesAndAppToProfileCopiesTheSet) {
  auto source = Open();
  const std::string w1 = SeedSpace(*source, "w1", "Work");
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Work", w1, "https://w/", "W");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "Work", w1),
            PinScopeChange::kChanged);
  const std::vector<std::string> merged{"https://w/", "https://a/"};
  EXPECT_EQ(UrlsOf(pins->Pins("Default", "default-space")), merged);
  EXPECT_EQ(UrlsOf(pins->Pins("Work", w1)), merged);
  EXPECT_EQ(UrlsOf(pins->Pins("Elsewhere", "x")), merged);
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kProfile, "Work", w1),
            PinScopeChange::kChanged);
  EXPECT_EQ(UrlsOf(pins->Pins("Default", "default-space")), merged);
  EXPECT_EQ(UrlsOf(pins->Pins("Work", w1)), merged);
}

// The other order: the preferred owner decides which set comes first.
TEST_P(SpaceSourceContractTest,
       ThePreferredProfilesPinsComeFirstWhenSetsMerge) {
  auto source = Open();
  const std::string w1 = SeedSpace(*source, "w1", "Work");
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Work", w1, "https://w/", "W");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "Default", "default-space"),
            PinScopeChange::kChanged);
  EXPECT_EQ(UrlsOf(pins->Pins("Work", w1)),
            (std::vector<std::string>{"https://a/", "https://w/"}));
}

// Mac ProfileManager.swift:144-155: the store knows every profile, so App
// to Profile gives one that has no Space and no pin its set too.
TEST_P(SpaceSourceContractTest, AppToProfileGivesEverySavedProfileTheSet) {
  auto source = Open();
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kApp, "Default", "default-space"),
            PinScopeChange::kChanged);
  ASSERT_TRUE(pins->SaveProfileNames(
      {{"Default", "Person 1"}, {"Profile 1", "Profile 1"}}));
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kProfile, "Default", "default-space"),
      PinScopeChange::kChanged);
  EXPECT_EQ(UrlsOf(pins->Pins("Profile 1", "any")),
            (std::vector<std::string>{"https://a/"}));
}

// Mac testProfilePinsWithoutDestinationSpaceSurviveScopeRoundTrip (:275).
TEST_P(SpaceSourceContractTest, ASpacelessProfilesPinsSurviveARoundTrip) {
  auto source = Open();
  PinStore* pins = source->Pins();
  pins->CreatePin("Work", "gone", "https://w/", "W");
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  EXPECT_TRUE(pins->Pins("Work", "gone").empty());
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kProfile, "Default", "default-space"),
      PinScopeChange::kChanged);
  EXPECT_EQ(UrlsOf(pins->Pins("Work", "gone")),
            (std::vector<std::string>{"https://w/"}));
}

// A change of scope rebuilds the records with new guids (PTS:562-645): an
// old guid resolves to its pin's copy in the owner that asks, a current one
// to itself, an unknown one to nothing (Mac activePinnedTab(resolving:),
// PTS:306-356; testQueuedPinnedMutationsResolveMigrationBackupGuids...).
TEST_P(SpaceSourceContractTest, AnOldGuidResolvesToItsCopyAfterAChange) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  PinStore* pins = source->Pins();
  const std::string old =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  EXPECT_EQ(pins->ResolvePin(old, "Default", s2), old);
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  const std::vector<PinRecord> copies = pins->Pins("Default", s2);
  const std::vector<PinRecord> home = pins->Pins("Default", "default-space");
  ASSERT_EQ(copies.size(), 1u);
  ASSERT_EQ(home.size(), 1u);
  EXPECT_EQ(pins->ResolvePin(old, "Default", s2), copies[0].guid);
  EXPECT_EQ(pins->ResolvePin(old, "Default", "default-space"), home[0].guid);
  EXPECT_EQ(pins->ResolvePin(copies[0].guid, "Default", s2), copies[0].guid);
  // Another owner's active record is never redirected (PTS:330-333).
  EXPECT_EQ(pins->ResolvePin(home[0].guid, "Default", s2), "");
  EXPECT_EQ(pins->ResolvePin("nope", "Default", s2), "");
}

// After X -> Y -> X the guid from before the
// first change names a row the second change deleted (the target scope's old
// rows go, phi_local_store.cc MigratePins): it resolves to nothing, which is
// why the open tabs are rebound at the change and not by resolving later.
TEST_P(SpaceSourceContractTest, AGuidFromTwoChangesAgoResolvesToNothing) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  PinStore* pins = source->Pins();
  const std::string old =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  ASSERT_NE(pins->ResolvePin(old, "Default", s2), "");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kProfile, "Default", s2),
            PinScopeChange::kChanged);
  EXPECT_EQ(pins->ResolvePin(old, "Default", s2), "");
}

// The variants are the records of Pins, in its order, with the lineage the
// copies of one pin share and the core's signature fields: the records
// before a change pair with their copies after it.
TEST_P(SpaceSourceContractTest, TheVariantsPairACollectionWithItsCopies) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Default", "default-space", "https://b/", "B");
  const std::vector<PinVariant> before = pins->Variants("Default", s2);
  ASSERT_EQ(before.size(), 2u);
  EXPECT_EQ(before[0].guid, pins->Pins("Default", s2)[0].guid);
  EXPECT_EQ(before[0].url, "https://a/");
  EXPECT_EQ(before[0].title, "A");
  EXPECT_EQ(before[0].lineage, before[0].guid);  // A first pin's own.
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  const std::vector<PinVariant> after = pins->Variants("Default", s2);
  ASSERT_EQ(after.size(), 2u);
  EXPECT_EQ(after[1].guid, pins->Pins("Default", s2)[1].guid);
  EXPECT_EQ(after[0].lineage, before[0].lineage);
  EXPECT_EQ(after[1].lineage, before[1].lineage);
  EXPECT_EQ(
      PairAcrossScopeChange(before, after),
      (std::map<std::string, std::string>{{before[0].guid, after[0].guid},
                                          {before[1].guid, after[1].guid}}));
}

// Two variants of one pin (copies changed apart, kept apart by the merge,
// PTS:750-805) pair each with its own copy after the next change.
TEST_P(SpaceSourceContractTest, TwoVariantsOfOnePinPairWithTheirOwnCopies) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  ASSERT_TRUE(
      pins->UpdatePinUrl(pins->Pins("Default", s2)[0].guid, "https://a2/"));
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kProfile, "Default", s2),
            PinScopeChange::kChanged);
  const std::vector<PinVariant> before = pins->Variants("Default", s2);
  ASSERT_EQ(before.size(), 2u);
  ASSERT_EQ(before[0].lineage, before[1].lineage);
  ASSERT_EQ(pins->ChangeScope(PinnedTabScope::kSpace, "Default", s2),
            PinScopeChange::kChanged);
  const std::vector<PinVariant> after = pins->Variants("Default", s2);
  ASSERT_EQ(after.size(), 2u);
  const std::map<std::string, std::string> pairs =
      PairAcrossScopeChange(before, after);
  ASSERT_EQ(pairs.size(), 2u);
  for (const PinVariant& old : before) {
    for (const PinVariant& now : after) {
      if (now.guid == pairs.at(old.guid)) {
        EXPECT_EQ(now.url, old.url);
      }
    }
  }
}

// --- The favicons of pins and bookmarks (the client core's store's tests,
// moved here so that both stores meet them). ---

// pin_store.h Favicon / SetFavicon: a valid bitmap is kept and read back
// after a reopen; a malformed one is refused; no row reads nothing (the
// old store, core_space_source.cc Favicon / SetFavicon).
TEST_P(SpaceSourceContractTest, APinsFaviconIsKeptAndSurvivesAReopen) {
  FaviconBitmap bitmap;
  bitmap.width = 2;
  bitmap.height = 2;
  bitmap.bgra.assign(16, 7);
  std::string guid;
  {
    auto source = Open();
    PinStore* pins = source->Pins();
    guid = pins->CreatePin("Default", "SPACE-A", "https://a/", "A");
    FaviconBitmap none;
    EXPECT_FALSE(pins->Favicon(guid, &none));
    EXPECT_TRUE(pins->SetFavicon(guid, bitmap));
    FaviconBitmap bad = bitmap;
    bad.bgra.resize(15);
    EXPECT_FALSE(pins->SetFavicon(guid, bad));
  }
  {
    auto source = Open();
    FaviconBitmap read;
    ASSERT_TRUE(source->Pins()->Favicon(guid, &read));
    EXPECT_EQ(read.width, 2);
    EXPECT_EQ(read.bgra, bitmap.bgra);
    EXPECT_FALSE(source->Pins()->Favicon("nope", &read));
  }
  EXPECT_FALSE(UnopenableIn(*GetParam(), root_ / "unopenable")
                   ->Pins()
                   ->SetFavicon(guid, bitmap));
}

// A bookmark's favicon, kept with the bookmark, is read through the
// pin store; a malformed one is not kept and the bookmark still is.
TEST_P(SpaceSourceContractTest,
       ABookmarksFaviconIsKeptAndReadThroughThePinStore) {
  FaviconBitmap bitmap;
  bitmap.width = 2;
  bitmap.height = 2;
  bitmap.bgra.assign(16, 5);
  std::string guid;
  {
    auto source = Open();
    guid = source->Bookmarks()->CreateBookmark("Default", "default-space", "",
                                               "https://a/", "A", &bitmap);
    ASSERT_FALSE(guid.empty());
    FaviconBitmap bad = bitmap;
    bad.bgra.resize(3);
    EXPECT_FALSE(source->Bookmarks()
                     ->CreateBookmark("Default", "default-space", "",
                                      "https://b/", "B", &bad)
                     .empty());
  }
  auto source = Open();
  FaviconBitmap read;
  ASSERT_TRUE(source->Pins()->Favicon(guid, &read));  // Shared with pins.
  EXPECT_EQ(read.bgra, bitmap.bgra);
}

// --- The bookmark writes (the client core's store's tests, moved here so that
// both stores meet them). A second Space is seeded through CreateSpace. ---

std::vector<std::string> TitlesOf(const std::vector<BookmarkNode>& nodes) {
  std::vector<std::string> titles;
  titles.reserve(nodes.size());
  for (const BookmarkNode& node : nodes) {
    titles.push_back(node.title);
  }
  return titles;
}

TEST_P(SpaceSourceContractTest, ASpaceWithoutBookmarksHasAnEmptyTree) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  BookmarkStore* marks = source->Bookmarks();
  ASSERT_NE(marks, nullptr);
  EXPECT_TRUE(marks->Nodes("Default", s2).empty());
  EXPECT_TRUE(marks->Nodes("Default", "default-space").empty());
}

// bookmark_store.h Nodes: parents before their children, siblings in
// order; each (profile, Space) has its own tree; across a reopen.
TEST_P(SpaceSourceContractTest, ATreeIsKeptPerSpaceInOrderParentsFirst) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    BookmarkStore* marks = source->Bookmarks();
    ASSERT_FALSE(
        marks->CreateBookmark("Default", s2, "", "https://a/", "A", nullptr)
            .empty());
    const std::string folder = marks->CreateFolder("Default", s2, "", "Folder");
    ASSERT_FALSE(folder.empty());
    ASSERT_FALSE(
        marks->CreateBookmark("Default", s2, folder, "https://b/", "B", nullptr)
            .empty());
    const std::string inner = marks->CreateFolder("Default", s2, folder, "In");
    ASSERT_FALSE(inner.empty());
    ASSERT_FALSE(
        marks->CreateBookmark("Default", s2, inner, "https://c/", "C", nullptr)
            .empty());
    ASSERT_FALSE(
        marks->CreateBookmark("Default", s2, "", "https://d/", "D", nullptr)
            .empty());
    // Another Space has its own tree, the default one (SpaceRef
    // default_space) nested too.
    const std::string home =
        marks->CreateFolder("Default", "default-space", "", "Home");
    ASSERT_FALSE(home.empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", "default-space", home,
                                      "https://y/", "Y", nullptr)
                     .empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", "default-space", "",
                                      "https://z/", "Z", nullptr)
                     .empty());
  }
  auto source = Open();
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", s2);
  ASSERT_EQ(TitlesOf(nodes),
            (std::vector<std::string>{"A", "Folder", "B", "In", "C", "D"}));
  EXPECT_EQ(nodes[0].parent, "");
  EXPECT_FALSE(nodes[0].folder);
  EXPECT_EQ(nodes[0].url, "https://a/");
  EXPECT_TRUE(nodes[1].folder);
  EXPECT_EQ(nodes[1].url, "");
  EXPECT_EQ(nodes[2].parent, nodes[1].guid);
  EXPECT_EQ(nodes[2].url, "https://b/");
  EXPECT_TRUE(nodes[3].folder);
  EXPECT_EQ(nodes[3].parent, nodes[1].guid);
  EXPECT_EQ(nodes[4].parent, nodes[3].guid);
  EXPECT_EQ(nodes[5].parent, "");
  const std::vector<BookmarkNode> home =
      source->Bookmarks()->Nodes("Default", "default-space");
  ASSERT_EQ(TitlesOf(home), (std::vector<std::string>{"Home", "Y", "Z"}));
  EXPECT_TRUE(home[0].folder);
  EXPECT_EQ(home[1].parent, home[0].guid);
  EXPECT_EQ(home[2].parent, "");
}

// A split bookmark (bookmark_store.h CreateSplitBookmark): its panes after
// the first and its layout come back across a reopen.
TEST_P(SpaceSourceContractTest, ASplitBookmarkComesBackWithItsPanesAndLayout) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    BookmarkNode node;
    node.url = "https://a/";
    node.title = "A";
    node.panes = {{"https://b/", ""}};
    node.layout = "horizontal";
    ASSERT_FALSE(source->Bookmarks()
                     ->CreateSplitBookmark("Default", s2, node, nullptr)
                     .empty());
    node.panes = {{"https://b/", "B"}, {"https://c/", ""}, {"https://d/", "D"}};
    node.layout = "vertical";
    ASSERT_FALSE(source->Bookmarks()
                     ->CreateSplitBookmark("Default", s2, node, nullptr)
                     .empty());
  }
  auto source = Open();
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", s2);
  ASSERT_EQ(nodes.size(), 2u);
  EXPECT_EQ(nodes[0].url, "https://a/");
  EXPECT_EQ(nodes[0].panes, (std::vector<SplitPane>{{"https://b/", ""}}));
  EXPECT_EQ(nodes[0].layout, "horizontal");
  EXPECT_EQ(nodes[1].panes,
            (std::vector<SplitPane>{
                {"https://b/", "B"}, {"https://c/", ""}, {"https://d/", "D"}}));
  EXPECT_EQ(nodes[1].layout, "vertical");
  EXPECT_EQ(nodes[1].title, "A");
}

TEST_P(SpaceSourceContractTest, DeletingAFolderTakesItsContentsAndNothingElse) {
  auto source = Open();
  BookmarkStore* marks = source->Bookmarks();
  const std::string folder =
      marks->CreateFolder("Default", "default-space", "", "F");
  ASSERT_FALSE(folder.empty());
  ASSERT_FALSE(marks
                   ->CreateBookmark("Default", "default-space", folder,
                                    "https://a/", "A", nullptr)
                   .empty());
  const std::string keep = marks->CreateBookmark("Default", "default-space", "",
                                                 "https://k/", "K", nullptr);
  ASSERT_FALSE(keep.empty());
  EXPECT_TRUE(marks->Delete(folder));
  const std::vector<BookmarkNode> nodes =
      marks->Nodes("Default", "default-space");
  ASSERT_EQ(nodes.size(), 1u);
  EXPECT_EQ(nodes[0].guid, keep);
  EXPECT_FALSE(marks->Delete(folder));
}

// The editor's Save writes the name and the address in
// one write (Mac LocalStore+Bookmark.swift:1296-1326); a blank name leaves
// the old one (:1305-1308).
TEST_P(SpaceSourceContractTest, UpdateWritesTheNameAndTheAddressTogether) {
  auto source = Open();
  BookmarkStore* marks = source->Bookmarks();
  const std::string guid = marks->CreateBookmark("Default", "default-space", "",
                                                 "https://a/", "A", nullptr);
  ASSERT_FALSE(guid.empty());
  EXPECT_TRUE(marks->Update(guid, "Mail", "https://m/"));
  ASSERT_EQ(marks->Nodes("Default", "default-space").size(), 1u);
  BookmarkNode node = marks->Nodes("Default", "default-space")[0];
  EXPECT_EQ(node.title, "Mail");
  EXPECT_EQ(node.url, "https://m/");
  EXPECT_TRUE(marks->Update(guid, "", "https://n/"));
  node = marks->Nodes("Default", "default-space")[0];
  EXPECT_EQ(node.title, "Mail");
  EXPECT_EQ(node.url, "https://n/");
  EXPECT_FALSE(marks->Update(guid, "X", ""));
  EXPECT_EQ(marks->Nodes("Default", "default-space")[0].title, "Mail");
  EXPECT_FALSE(marks->Update("nope", "X", "https://x/"));
}

// A split bookmark's layout is written alone (Mac
// updateSplitLayout, BrowserState+Bookmark.swift:296-302); a bookmark with no
// second pane has none to write.
TEST_P(SpaceSourceContractTest, ASplitBookmarksLayoutIsWrittenAndAPageHasNone) {
  auto source = Open();
  BookmarkStore* marks = source->Bookmarks();
  BookmarkNode split;
  split.url = "https://a/";
  split.title = "A";
  split.panes = {{"https://b/", "B"}};
  split.layout = "vertical";
  const std::string guid =
      marks->CreateSplitBookmark("Default", "default-space", split, nullptr);
  ASSERT_FALSE(guid.empty());
  EXPECT_TRUE(marks->SetSplitLayout(guid, "horizontal"));
  ASSERT_EQ(marks->Nodes("Default", "default-space").size(), 1u);
  BookmarkNode node = marks->Nodes("Default", "default-space")[0];
  EXPECT_EQ(node.layout, "horizontal");
  EXPECT_EQ(node.panes, split.panes);
  EXPECT_EQ(node.title, "A");
  EXPECT_TRUE(marks->SetSplitLayout(guid, "vertical"));
  EXPECT_EQ(marks->Nodes("Default", "default-space")[0].layout, "vertical");
  const std::string page = marks->CreateBookmark("Default", "default-space", "",
                                                 "https://p/", "P", nullptr);
  EXPECT_FALSE(marks->SetSplitLayout(page, "horizontal"));
  EXPECT_FALSE(marks->SetSplitLayout("nope", "horizontal"));
}

TEST_P(SpaceSourceContractTest,
       RenameAndUrlAreWrittenAndAnEmptyTitleIsNotAName) {
  auto source = Open();
  BookmarkStore* marks = source->Bookmarks();
  const std::string guid = marks->CreateBookmark("Default", "default-space", "",
                                                 "https://a/", "A", nullptr);
  ASSERT_FALSE(guid.empty());
  EXPECT_TRUE(marks->Rename(guid, "Renamed"));
  EXPECT_TRUE(marks->UpdateUrl(guid, "https://a/next"));
  EXPECT_TRUE(marks->SetLastSeen(guid));
  const std::vector<BookmarkNode> nodes =
      marks->Nodes("Default", "default-space");
  ASSERT_EQ(nodes.size(), 1u);
  EXPECT_EQ(nodes[0].title, "Renamed");
  EXPECT_EQ(nodes[0].url, "https://a/next");
  EXPECT_FALSE(marks->Rename(guid, ""));
  EXPECT_EQ(marks->Nodes("Default", "default-space")[0].title, "Renamed");
  EXPECT_FALSE(marks->Rename("nope", "x"));
  EXPECT_FALSE(marks->UpdateUrl("nope", "https://x/"));
}

// The editor's folder change (Mac BookmarkModel+Sidebar.swift:516-528,
// newIndex Int.max): to the end of the folder; "" is the Space's top level.
TEST_P(SpaceSourceContractTest,
       MoveTakesABookmarkToTheEndOfAFolderOrTheTopLevel) {
  auto source = Open();
  BookmarkStore* marks = source->Bookmarks();
  const std::string sp = "default-space";
  const std::string one = marks->CreateFolder("Default", sp, "", "One");
  const std::string two = marks->CreateFolder("Default", sp, "", "Two");
  const std::string a =
      marks->CreateBookmark("Default", sp, one, "https://a/", "A", nullptr);
  marks->CreateBookmark("Default", sp, two, "https://b/", "B", nullptr);
  marks->CreateBookmark("Default", sp, "", "https://t/", "T", nullptr);
  EXPECT_TRUE(marks->Move("Default", a, two));
  std::vector<BookmarkNode> nodes = marks->Nodes("Default", sp);
  ASSERT_EQ(TitlesOf(nodes),
            (std::vector<std::string>{"One", "Two", "B", "A", "T"}));
  EXPECT_EQ(nodes[3].parent, two);
  EXPECT_TRUE(marks->Move("Default", a, ""));
  nodes = marks->Nodes("Default", sp);
  ASSERT_EQ(TitlesOf(nodes),
            (std::vector<std::string>{"One", "Two", "B", "T", "A"}));
  EXPECT_EQ(nodes[4].parent, "");
  EXPECT_FALSE(marks->Move("Default", "nope", two));
}

// Change Profile, the bookmarks' part: a re-bound
// Space's tree goes with it, across a reopen (the old store's
// ChangeSpaceProfile; DC crates/phi-store/src/data_space_binding.rs retag).
TEST_P(SpaceSourceContractTest, AReboundSpacesBookmarksGoWithIt) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    BookmarkStore* marks = source->Bookmarks();
    const std::string folder = marks->CreateFolder("Default", s2, "", "F");
    ASSERT_FALSE(folder.empty());
    ASSERT_FALSE(
        marks->CreateBookmark("Default", s2, folder, "https://b/", "B", nullptr)
            .empty());
    EXPECT_TRUE(source->ChangeSpaceProfile(s2, "Profile 1"));
    EXPECT_EQ(source->Bookmarks()->Nodes("Profile 1", s2).size(), 2u);
  }
  auto again = Open();
  const std::vector<BookmarkNode> tree =
      again->Bookmarks()->Nodes("Profile 1", s2);
  ASSERT_EQ(tree.size(), 2u);
  EXPECT_TRUE(tree[0].folder);
  EXPECT_EQ(tree[1].url, "https://b/");
  EXPECT_EQ(tree[1].parent, tree[0].guid);
  EXPECT_TRUE(again->Bookmarks()->Nodes("Default", s2).empty());
}

// Deleting a Space (Mac deleteSpaceCascade; the data core's DeleteSpace).
// Moved from core_space_source_unittest.cc; on the
// data core the shell is bound and shows none of these Spaces (the
// instantiation's observer), so the core's hide_space is answered HIDDEN.

// The built-in default Space is a Space like the others: once deleted it is
// not made again at the next start.
TEST_P(SpaceSourceContractTest, ADeletedDefaultSpaceDoesNotComeBack) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    ASSERT_FALSE(s2.empty());
    EXPECT_TRUE(source->DeleteSpace("default-space", s2));
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].id, s2);
}

TEST_P(SpaceSourceContractTest, DeletingASpaceRemovesItsRowsAndItsThemeRecord) {
  std::string s2;
  std::string s3;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    s3 = SeedSpace(*source, "s3", "Default");
    ASSERT_TRUE(source->SetSpaceTheme(s2, "coral"));
    ASSERT_TRUE(source->SetSpaceTheme(s3, "iris"));
    EXPECT_TRUE(source->DeleteSpace(s2, ""));
    EXPECT_FALSE(source->DeleteSpace(s2, ""));  // Already gone.
  }
  const std::vector<SpaceInfo> spaces = Open()->LoadSpaces();
  ASSERT_EQ(spaces.size(), 2u);
  EXPECT_EQ(spaces[1].id, s3);
  EXPECT_EQ(spaces[1].theme, "iris");
  EXPECT_EQ(ReadFile(DefaultsFile()).find("coral"), std::string::npos);
}

// Mac SpaceManager.swift:6827-6846: deleting the default Space hands the
// role to the first remaining user Space (the controller names it; the data
// core hands it over itself, DC data_default_space.rs deletion_handoff).
TEST_P(SpaceSourceContractTest, TheDefaultRoleMovesWithTheDeletion) {
  std::string s2;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    ASSERT_FALSE(s2.empty());
    EXPECT_TRUE(source->DeleteSpace("default-space", s2));
    EXPECT_EQ(source->DefaultSpace(), s2);
  }
  auto again = Open();
  EXPECT_EQ(again->DefaultSpace(), s2);
  ASSERT_EQ(again->LoadSpaces().size(), 1u);
}

TEST_P(SpaceSourceContractTest, ADeletedSpaceIsNoLongerTheRecordedActiveSpace) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  ASSERT_FALSE(s2.empty());
  source->SaveLastActiveSpace(s2);
  ASSERT_EQ(source->LastActiveSpace(), s2);
  ASSERT_TRUE(source->DeleteSpace(s2, ""));
  EXPECT_EQ(source->LastActiveSpace(), "");
  EXPECT_EQ(ReadFile(DefaultsFile()).find("\"" + s2 + "\""), std::string::npos);
}

// --- The Space URL rules (moved here from the client core's store's tests
// so that both stores meet them).
// What is written is read back in the store's form, a deleted rule is
// gone, and so are the rules of a deleted Space (Mac
// LocalStore+Space.swift:431-480; core DeleteSpaceCascade; phi_host.proto
// DeleteSpace). The read order is the target's id, then the place in it
// (rules_source.h; LocalStore::UrlRules). ---

UrlRuleEdit RuleTo(const std::string& space_id, const std::string& host) {
  UrlRuleEdit edit;
  edit.space_id = space_id;
  edit.host = host;
  return edit;
}

// The hosts of |target|'s rules, in their order.
std::vector<std::string> HostsIn(const std::vector<UrlRule>& rules,
                                 const std::string& target) {
  std::vector<std::string> hosts;
  for (const UrlRule& rule : rules) {
    if (rule.space_id == target) {
      hosts.push_back(rule.host);
    }
  }
  return hosts;
}

TEST_P(SpaceSourceContractTest, UrlRulesRoundTripThroughTheStore) {
  std::string s2;
  std::vector<UrlRule> read;
  {
    auto source = Open();
    s2 = SeedSpace(*source, "s2", "Default");
    UrlRuleStore* rules = source->UrlRules();
    ASSERT_NE(nullptr, rules);
    ASSERT_TRUE(rules->Usable());
    EXPECT_TRUE(rules->Rules().empty());

    UrlRuleEdit github = RuleTo(s2, " GitHub.com. ");  // Trimmed, lowercased.
    UrlRuleEdit docs = RuleTo("default-space", "*.example.com");
    docs.path_prefix = "docs/";  // A leading '/', no trailing one.
    docs.ask = true;
    const UrlRuleEdit hidden = RuleTo("space.incognito", "private.localhost");
    ASSERT_TRUE(rules->ApplyEdits({github, docs, hidden}, {}));

    read = rules->Rules();
    ASSERT_EQ(3u, read.size());
    // The targets in the order of their ids.
    std::vector<std::string> targets = {s2, "default-space", "space.incognito"};
    std::sort(targets.begin(), targets.end());
    for (size_t i = 0; i < read.size(); ++i) {
      EXPECT_EQ(targets[i], read[i].space_id);
      EXPECT_FALSE(read[i].id.empty());
      EXPECT_EQ(0, read[i].sort_order);
      if (read[i].space_id == s2) {
        EXPECT_EQ("github.com", read[i].host);
        EXPECT_EQ(std::nullopt, read[i].path_prefix);
        EXPECT_FALSE(read[i].ask);
      } else if (read[i].space_id == "default-space") {
        EXPECT_EQ("*.example.com", read[i].host);
        EXPECT_EQ(std::optional<std::string>("/docs"), read[i].path_prefix);
        EXPECT_TRUE(read[i].ask);
      } else {
        EXPECT_EQ("private.localhost", read[i].host);
      }
    }
  }
  GetParam()->Settle();
  // Reopened: still there.
  auto source = Open();
  UrlRuleStore* rules = source->UrlRules();
  EXPECT_EQ(read, rules->Rules());

  // A rule rewritten by id keeps its id and goes to its new target; a
  // delete in the same call.
  const auto in = [&read](const std::string& target) {
    return *std::find_if(read.begin(), read.end(), [&](const UrlRule& rule) {
      return rule.space_id == target;
    });
  };
  UrlRuleEdit moved = RuleTo("default-space", "github.com");
  moved.id = in(s2).id;
  ASSERT_TRUE(rules->ApplyEdits({moved}, {in("default-space").id}));
  const std::vector<UrlRule> after = rules->Rules();
  ASSERT_EQ(2u, after.size());
  EXPECT_EQ((std::vector<std::string>{"github.com"}),
            HostsIn(after, "default-space"));
  const auto kept = std::find_if(
      after.begin(), after.end(),
      [](const UrlRule& rule) { return rule.space_id == "default-space"; });
  EXPECT_EQ(moved.id, kept->id);
  EXPECT_EQ((std::vector<std::string>{"private.localhost"}),
            HostsIn(after, "space.incognito"));
}

// A rule moved with a place given goes there in its new Space's
// rules (an agent's move goes last, Mac urlRuleUpdateEdits,
// AgentSpaceRouter+Management.swift:664-670); without one it keeps its old
// sort order, which here would put it before the last rule.
TEST_P(SpaceSourceContractTest, AMovedUrlRuleGoesWhereItsPlaceSays) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  UrlRuleStore* rules = source->UrlRules();
  // One write each: rules added in one write are ordered by id.
  ASSERT_TRUE(rules->ApplyEdits({RuleTo(s2, "a.localhost")}, {}));
  ASSERT_TRUE(rules->ApplyEdits({RuleTo("default-space", "b.localhost")}, {}));
  ASSERT_TRUE(rules->ApplyEdits({RuleTo("default-space", "c.localhost")}, {}));
  std::vector<UrlRule> read = rules->Rules();
  ASSERT_EQ((std::vector<std::string>{"b.localhost", "c.localhost"}),
            HostsIn(read, "default-space"));
  const auto a = std::find_if(read.begin(), read.end(), [&](const UrlRule& r) {
    return r.space_id == s2;
  });
  ASSERT_NE(read.end(), a);

  UrlRuleEdit moved = RuleTo("default-space", "a.localhost");
  moved.id = a->id;
  moved.sort_order = 2;
  ASSERT_TRUE(rules->ApplyEdits({moved}, {}));
  read = rules->Rules();
  ASSERT_EQ(3u, read.size());
  EXPECT_EQ(
      (std::vector<std::string>{"b.localhost", "c.localhost", "a.localhost"}),
      HostsIn(read, "default-space"));
  // The store's order within the target, with the place as its number.
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(i, read[i].sort_order);
  }
  EXPECT_EQ(moved.id, read[2].id);
}

TEST_P(SpaceSourceContractTest, DeletingASpaceDeletesItsUrlRules) {
  auto source = Open();
  const std::string s2 = SeedSpace(*source, "s2", "Default");
  ASSERT_TRUE(source->UrlRules()->ApplyEdits(
      {RuleTo(s2, "localhost"), RuleTo("default-space", "kept.localhost")},
      {}));
  ASSERT_EQ(2u, source->UrlRules()->Rules().size());
  ASSERT_TRUE(source->DeleteSpace(s2, ""));
  const std::vector<UrlRule> read = source->UrlRules()->Rules();
  ASSERT_EQ(1u, read.size());
  EXPECT_EQ("kept.localhost", read[0].host);
}

// url_rule_store.h ApplyEdits: one all-or-nothing write; a create, an edit
// and a delete in one call land together.
TEST_P(SpaceSourceContractTest, ACreateAnEditAndADeleteLandInOneWrite) {
  auto source = Open();
  UrlRuleStore* rules = source->UrlRules();
  ASSERT_TRUE(rules->ApplyEdits({RuleTo("default-space", "a.localhost"),
                                 RuleTo("default-space", "b.localhost")},
                                {}));
  std::vector<UrlRule> read = rules->Rules();
  ASSERT_EQ(2u, read.size());
  const auto id_of = [&read](const std::string& host) {
    return std::find_if(read.begin(), read.end(),
                        [&](const UrlRule& rule) { return rule.host == host; })
        ->id;
  };
  UrlRuleEdit edit = RuleTo("default-space", "edited.localhost");
  edit.id = id_of("a.localhost");
  ASSERT_TRUE(rules->ApplyEdits({RuleTo("default-space", "c.localhost"), edit},
                                {id_of("b.localhost")}));
  read = rules->Rules();
  std::vector<std::string> hosts = HostsIn(read, "default-space");
  std::sort(hosts.begin(), hosts.end());
  EXPECT_EQ((std::vector<std::string>{"c.localhost", "edited.localhost"}),
            hosts);
  EXPECT_EQ(edit.id, id_of("edited.localhost"));
}

}  // namespace
}  // namespace phi_client
