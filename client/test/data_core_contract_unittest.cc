// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The SpaceSource contract (space_source_contract.h) on the data core's
// source: the shared tests run on a real mount of the core linked into the
// tests, opened the way the client opens an account by default
// (OpenCoreSpaceSource without PHI_LINUX_DATA_CORE), with three native
// profiles, "Default", "Work" and "Profile 1". Its first rows are made
// and its six families read before Open returns (the start-up wait).

#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ratio>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "client/bookmark_store.h"
#include "client/edited_url.h"
#include "client/linux_shell_controller.h"
#include "client/pin_store.h"
#include "client/pinned_rebind.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core/profile_record.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "client/stored_url.h"
#include "client/tab_backend.h"
#include "client/test/data_core_switch.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/space_source_contract.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/mount.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// The built-in default Space of core_space_source.cc (the client core's
// store::kDefaultSpace* constants), which the core's first rows repeat
// (DC crates/phi-core/src/commands.rs:104-109).
SpaceInfo BuiltIn() {
  SpaceInfo info;
  info.id = "default-space";
  info.name = "Default";
  info.color = "#3A6FF8";
  info.icon = "phi:phi-icon-view-grid-add";
  info.profile_id = "Default";
  return info;
}

// The profiles the shared tests name (NewSpace's "Work", the re-bind's
// "Profile 1").
constexpr char kThreeProfiles[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Work","name":"Work","loaded":true},)"
    R"({"id":"Profile 1","name":"Person 2","loaded":true}])";

// The shell bound to the source, showing none of the test's Spaces: what
// the controller answers when it has taken every window off a Space before
// deleting it. Without a bound shell the core's
// hide_space is answered UNKNOWN and a deletion stays open.
class NoWindows final : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& /*change*/) override {}
  SpaceHold Holds(const std::string& /*space_id*/) const override {
    return SpaceHold::kNone;
  }
};

class DataCoreImplementation final : public SpaceSourceImplementation {
 public:
  // |api| null: the core linked into the tests (RealCoreApi).
  explicit DataCoreImplementation(phi_datacore::runtime::CoreApi* api = nullptr)
      : api_(api) {}

  std::unique_ptr<SpaceSource> Open(
      const std::string& user_data_dir,
      const std::string& account_id) const override {
    DataCoreHost host;
    // The profiles the shared tests name (NewSpace's "Work", the re-bind's
    // "Profile 1"): the core takes a Space only into a profile it lists as
    // available (phi_host.proto CreateSpace, RebindSpace).
    // A test may change the list during the run.
    // As the framework, every listed profile has its directory in the user
    // data directory: the record of their incarnations reads its identity.
    host.user_data_dir = fs::absolute(user_data_dir).string();
    host.list_profiles_json = [this, user_data_dir] {
      namespace host_v1 = phi_datacore::host_v1;
      const std::string& json =
          observes_asked_ && observes_asked_() >= from_observe_
              ? from_observe_json_
              : profiles_json_;
      const host_v1::NativeProfileList list = data_core::ProfileAnswer(json);
      if (const host_v1::NativeProfiles* observed =
              std::get_if<host_v1::NativeProfileList::kObserved>(&list.kind)) {
        for (const host_v1::NativeProfile& profile : observed->profiles) {
          std::error_code error;
          fs::create_directories(fs::path(user_data_dir) / profile.id, error);
        }
      }
      return json;
    };
    if (deletes_) {
      host.delete_native_profile = [this](const std::string& id) {
        deleted_.push_back(id);
        if (after_delete_) {
          profiles_json_ = *after_delete_;
        }
      };
    }
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      std::lock_guard<std::mutex> lock(mutex_);
      return shell_.PostTaskFromAnyThread(task, context);
    };
    host.backend = "staging";
    host.open_for_testing = [this](const DataCoreAccount& account,
                                   const DataCoreHost& with) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        directories_.push_back(account.account_dir + "/dataCore");
      }
      return data_core::OpenDataCoreSpaceSourceOn(
          api_ ? *api_ : phi_datacore::runtime::RealCoreApi(), registry_,
          account, with, BuiltIn());
    };
    std::unique_ptr<SpaceSource> source;
    {
      // The default: no switch.
      const DataCoreSwitch unset(nullptr);
      source = OpenCoreSpaceSource(user_data_dir, account_id, &host);
    }
    source->SetObserver(&no_windows_);
    return source;
  }
  std::unique_ptr<SpaceSource> OpenUnopenable(
      const std::string& user_data_dir) const override {
    // "Phi" is a file: no account directory can be made under it.
    std::ofstream file(fs::path(user_data_dir) / "Phi");
    return Open(user_data_dir, std::string());
  }
  StoreOpenFailure UnopenableFailure() const override {
    // No account directory is Mac's `refused`.
    return StoreOpenFailure::kAccountDataRefused;
  }
  fs::path AccountDir(const fs::path& root,
                      const std::string& account_id) const override {
    return root / "Phi" / "users" /
           port::AccountDirName(account_id.empty()
                                    ? std::string(port::kGuestAccountId)
                                    : account_id);
  }
  bool ThemesInDefaultsFile() const override { return false; }
  std::string Name() const override { return "DataCore"; }
  // The framework's list from now on (UI thread: the test's).
  void SetProfiles(std::string json) const { profiles_json_ = std::move(json); }
  // The framework's list once delete_native_profile was called (none: the
  // framework does not take the deletion); |deletes| false: no such host
  // function. For the sources opened after.
  void SetDeletion(bool deletes, std::optional<std::string> after) const {
    deletes_ = deletes;
    after_delete_ = std::move(after);
  }
  const std::vector<std::string>& deleted() const { return deleted_; }
  // From the |n|-th observe_profile the core asked on
  // (|asked| counts them; on the UI thread, where the answer is made), the
  // framework's list is |json|. A null |asked| ends it.
  void SetProfilesFromObserve(std::function<size_t()> asked,
                              size_t n,
                              std::string json) const {
    observes_asked_ = std::move(asked);
    from_observe_ = n;
    from_observe_json_ = std::move(json);
  }
  void Settle() const override {
    std::vector<std::string> directories;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      directories.swap(directories_);
    }
    for (const std::string& directory : directories) {
      registry_.WaitForClosed(directory);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    shell_.RunAnyThreadTasks();
  }

 private:
  phi_datacore::runtime::CoreApi* const api_;
  mutable NoWindows no_windows_;
  mutable std::mutex mutex_;
  mutable FakeShellHost shell_;
  mutable data_core::MountRegistry registry_;
  mutable std::vector<std::string> directories_;
  mutable std::string profiles_json_ = kThreeProfiles;
  mutable bool deletes_ = true;
  mutable std::optional<std::string> after_delete_;
  mutable std::vector<std::string> deleted_;
  mutable std::function<size_t()> observes_asked_;
  mutable size_t from_observe_ = 0;
  mutable std::string from_observe_json_;
};

const DataCoreImplementation kDataCore;

INSTANTIATE_TEST_SUITE_P(DataCore,
                         SpaceSourceContractTest,
                         testing::Values(&kDataCore),
                         SpaceSourceName);

// The differences from the client core's store are pairs
// (<Case>_Core in core_space_source_unittest.cc), never a loosened shared
// expectation.

class DataCoreDifferenceTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_data_core_difference_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    kDataCore.Settle();
    fs::remove_all(root_);
  }
  fs::path root_;
};

// DIFFERENCE 1: the core names the Space with the default role from the
// first rows on (SpacesSnapshot.default_space); the client core's source
// says "" until the role was handed over.
TEST_F(DataCoreDifferenceTest, TheDefaultSpaceIsNamedFromTheStart_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  EXPECT_EQ("default-space", source->DefaultSpace());
}

// DIFFERENCE 4 (the url goes as user_text, as Mac sends it): the core refuses a
// text its user_text rule cannot make a URL of (DC
// crates/phi-core/src/bookmark_creation.rs UrlInput::resolve, url_input.rs
// legacy_mac_input :8-17: "1a:b" has a bad scheme, and "https://1a:b" a port
// that is not digits, parse :202-215, :260-264); the client core's store keeps
// any text that is not empty. Refused with one line, nothing listed
// (Linux-differs).
TEST_F(DataCoreDifferenceTest, AUrlTheCoreCannotReadIsRefused_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  testing::internal::CaptureStderr();
  EXPECT_EQ("", source->Bookmarks()->CreateBookmark("Default", "default-space",
                                                    "", "1a:b", "A", nullptr));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreateBookmark was not written "
                     "(rejected "))
      << log;
  EXPECT_TRUE(source->Bookmarks()->Nodes("Default", "default-space").empty());
}

// DIFFERENCE 5: a folder's url is the core's
// placeholder (DC crates/phi-core/src/bookmark_creation.rs FOLDER_URL),
// which nothing in phi_host.proto lets a host write: a url edit of a folder
// is refused before the core, with no line; the folder is as it was. The
// client core's store writes it (Linux-differs: no caller does it).
TEST_F(DataCoreDifferenceTest, AFoldersUrlIsNotWritten_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  BookmarkStore* marks = source->Bookmarks();
  const std::string folder =
      marks->CreateFolder("Default", "default-space", "", "F");
  ASSERT_FALSE(folder.empty());
  testing::internal::CaptureStderr();
  EXPECT_FALSE(marks->UpdateUrl(folder, "https://x/"));
  EXPECT_FALSE(marks->Update(folder, "G", "https://y/"));
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
  const std::vector<BookmarkNode> nodes =
      marks->Nodes("Default", "default-space");
  ASSERT_EQ(1u, nodes.size());
  EXPECT_EQ((BookmarkNode{folder, "", "F", "", true}), nodes[0]);
}

// DIFFERENCE 6: a rule row of the core has no sync id (phi_host.proto
// RuleRow); the client core's store keeps one. The routing table uses it
// only to break ties (url_routing_table.cc) (Linux-differs).
TEST_F(DataCoreDifferenceTest, ARuleHasNoSyncId_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  UrlRuleEdit rule;
  rule.space_id = "default-space";
  rule.host = "a.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({rule}, {}));
  ASSERT_EQ(1u, source->UrlRules()->Rules().size());
  EXPECT_EQ("", source->UrlRules()->Rules()[0].sync_id);
}

// DIFFERENCE 7: the core takes no rule id from the
// host (phi_host.proto RuleCreate; DC crates/phi-core/src/ids.rs
// generate_rule_ids): an edit of an id it has not got is written as a new
// rule under the core's id. What the user sees is Mac's, the edited rule
// is saved (SpaceURLRulesEditor.swift:424-439); only the id differs
// (Linux-differs).
TEST_F(DataCoreDifferenceTest, AnEditOfAGoneRuleComesBackUnderANewId_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  UrlRuleEdit rule;
  rule.id = "gone-rule";
  rule.space_id = "default-space";
  rule.host = "a.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({rule}, {}));
  const std::vector<UrlRule> rules = source->UrlRules()->Rules();
  ASSERT_EQ(1u, rules.size());
  EXPECT_NE("gone-rule", rules[0].id);
  EXPECT_FALSE(rules[0].id.empty());
  EXPECT_EQ("a.localhost", rules[0].host);
}

// DIFFERENCE 8: a target Space the core has not got
// is refused for the whole batch (UNAVAILABLE_OWNER, DC
// crates/phi-store/src/data_rules.rs writable), with one line, nothing
// changed; the client core's store keeps it (Linux-differs: the callers
// check their targets first).
TEST_F(DataCoreDifferenceTest,
       ARuleToAnUnknownSpaceIsRefusedAndNothingChanges_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  UrlRuleEdit kept;
  kept.space_id = "default-space";
  kept.host = "kept.localhost";
  ASSERT_TRUE(source->UrlRules()->ApplyEdits({kept}, {}));
  const std::vector<UrlRule> before = source->UrlRules()->Rules();
  UrlRuleEdit rule;
  rule.space_id = "no-such-space";
  rule.host = "a.localhost";
  testing::internal::CaptureStderr();
  EXPECT_FALSE(source->UrlRules()->ApplyEdits({rule}, {before[0].id}));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: ApplyEdits was not written "
                     "(rejected 10)\n"))
      << log;
  EXPECT_EQ(before, source->UrlRules()->Rules());
}

// DIFFERENCE 9: the icon the Pin has is the core's
// UNCHANGED (phi_host.proto PinIconSet: "the same icon again changes
// nothing"), true; the client core's store answers false.
TEST_F(DataCoreDifferenceTest, ThePinsOwnIconAgainIsTrue_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  PinStore* pins = source->Pins();
  const std::string guid =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  ASSERT_TRUE(pins->UpdatePinIcon(guid, "phi:star"));
  testing::internal::CaptureStderr();
  EXPECT_TRUE(pins->UpdatePinIcon(guid, "phi:star"));
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
  EXPECT_EQ("phi:star", pins->Pins("Default", "default-space")[0].icon);
}

// DIFFERENCE 10 (user_text, as Mac DataCorePins.swift:138-140): the core
// refuses a pin's url its user_text rule cannot make a URL of (DC
// crates/phi-store/src/data_pins.rs INVALID_URL), as for bookmarks (DIFFERENCE
// 4). Refused with one line, nothing listed.
TEST_F(DataCoreDifferenceTest, APinUrlTheCoreCannotReadIsRefused_DataCore) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  testing::internal::CaptureStderr();
  EXPECT_EQ("",
            source->Pins()->CreatePin("Default", "default-space", "1a:b", "A"));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreatePin was not written "
                     "(rejected 11)\n"))
      << log;
  EXPECT_TRUE(source->Pins()->Pins("Default", "default-space").empty());
}

// DIFFERENCE 11: the core takes at most 262144 bytes
// of one image (phi_host.proto RowImageWrite: "At most 262144 bytes"), so a
// favicon over 256x256 is not stored: refused before the submit, without a
// line (SaveFavicons tries again at every send); the client core's store
// keeps it.
TEST_F(DataCoreDifferenceTest, AFaviconOver256SquareIsNotStored_DataCore) {
  FaviconBitmap bitmap;
  bitmap.width = 257;
  bitmap.height = 256;
  bitmap.bgra.assign(size_t{257} * 256 * 4, 3);
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  PinStore* pins = source->Pins();
  const std::string guid =
      pins->CreatePin("Default", "default-space", "https://a/", "A");
  testing::internal::CaptureStderr();
  EXPECT_FALSE(pins->SetFavicon(guid, bitmap));
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
  FaviconBitmap read;
  EXPECT_FALSE(pins->Favicon(guid, &read));
}

// The account defaults file may name a Space the core has not got (an id
// the old store gave). The source answers the id as
// it is; the controller's start does not use a Space its list lacks and
// shows the default Space (StartupSpace; Mac replaces a persisted
// activeSpaceId the list lacks, SpaceManager.swift:1151-1154, 9152-9156).
// Not a difference: the data core source's own tests on the real core.
using DataCoreSourceTest = DataCoreDifferenceTest;

TEST_F(DataCoreSourceTest, ALastActiveSpaceTheCoreHasNotGotIsNotShown) {
  const fs::path file =
      kDataCore.AccountDir(root_, "") / "defaults" / "account_defaults.json";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << R"({"activeSpaceId":"old-store-space"})";
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  EXPECT_EQ("old-store-space", source->LastActiveSpace());
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(1u, spaces.size());
  EXPECT_EQ("default-space", spaces[0].id);

  FakeShellHost host;
  FakeInstanceHost instances;
  {
    LinuxShellController controller(&host, &NoResource, 10, 5);
    controller.SetSpaces(source.get(), &instances);
    controller.OnProfileLoaded();
    FrameworkDriver framework(&controller, &host);
    framework.ChromiumBrowser(100, "Default");
    ASSERT_EQ(1u, instances.bound.size());
    EXPECT_EQ("default-space", instances.bound[0].second);
    host.RunTasks();
  }
  // The owner's rule (client_delegate.cc): the source tells no controller
  // that is gone.
  source->SetObserver(nullptr);
}

// The first start of a build with the
// data core over an account directory the old store (0.1.x) wrote. Nothing
// is migrated: the account opens as the core's one default Space, and the
// old store's two files are neither read nor changed nor joined by others
// in localDB/ (a downgrade reopens them as they were). The files' bytes are
// any bytes: the data core does not look at them.
TEST_F(DataCoreSourceTest, AnOldStoresFilesAreLeftAsTheyWere) {
  const fs::path local = kDataCore.AccountDir(root_, "") / "localDB";
  fs::create_directories(local);
  const std::map<std::string, std::string> written = {
      {"LocalStore.sqlite", std::string("SQLite format 3\0old rows", 24)},
      {"LocalStoreCompatibility.json", R"({"schemaVersion":3})"},
  };
  for (const auto& [name, bytes] : written) {
    std::ofstream(local / name, std::ios::binary) << bytes;
  }
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    const std::vector<SpaceInfo> spaces = source->LoadSpaces();
    ASSERT_EQ(1u, spaces.size());
    EXPECT_EQ("default-space", spaces[0].id);
  }
  kDataCore.Settle();
  std::map<std::string, std::string> found;
  for (const fs::directory_entry& entry : fs::directory_iterator(local)) {
    std::ifstream file(entry.path(), std::ios::binary);
    found[entry.path().filename().string()] =
        std::string(std::istreambuf_iterator<char>(file), {});
  }
  EXPECT_EQ(written, found);
}

// DIFFERENCE 12 (core_space_source_unittest.cc
// SpaceToProfileCombinesUnchangedCopiesOnly_Core): the core merges the
// same copies (the unchanged ones become one, the changed one is kept), but
// "the merged Pin keeps one copy's place" (phi_host.proto
// OwnerPinIdChanges, ABI 1.38): the changed copy of the named Space comes
// first. The preferred Space is the default one, which is not sent.
TEST_F(DataCoreDifferenceTest,
       SpaceToProfileCombinesUnchangedCopiesOnly_DataCore) {
  auto source = kDataCore.Open(root_.string(), "");
  SpaceInfo named = NewSpace("s2");
  named.profile_id = "Default";
  const std::string s2 = source->CreateSpace(named, "");
  ASSERT_FALSE(s2.empty());
  PinStore* pins = source->Pins();
  pins->CreatePin("Default", "default-space", "https://a/", "A");
  pins->CreatePin("Default", "default-space", "https://b/", "B");
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kSpace, "Default", "default-space"),
      PinScopeChange::kChanged);
  const std::vector<PinRecord> b = pins->Pins("Default", s2);
  ASSERT_EQ(b.size(), 2u);
  ASSERT_TRUE(pins->UpdatePinUrl(b[0].guid, "https://a2/"));
  ASSERT_EQ(
      pins->ChangeScope(PinnedTabScope::kProfile, "Default", "default-space"),
      PinScopeChange::kChanged);
  std::vector<std::string> urls;
  for (const PinRecord& record : pins->Pins("Default", s2)) {
    urls.push_back(record.url);
  }
  EXPECT_EQ(
      (std::vector<std::string>{"https://a2/", "https://b/", "https://a/"}),
      urls);
}

// DIFFERENCE 13: a Space's theme is the core's
// (SpaceRow.appearance.theme, written with SetSpaceTheme and the colour it
// resolves to; Mac SpaceManager.swift:7377-7396), not the defaults file's.
TEST_F(DataCoreDifferenceTest, ASpacesThemeIsTheCores_DataCore) {
  const fs::path file =
      kDataCore.AccountDir(root_, "") / "defaults" / "account_defaults.json";
  std::string s2;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    SpaceInfo plain = NewSpace("s2", "");
    plain.profile_id = "Default";
    s2 = source->CreateSpace(plain, "");
    ASSERT_FALSE(s2.empty());
    EXPECT_TRUE(source->SetSpaceTheme(s2, "coral"));
    EXPECT_EQ("coral", source->LoadSpaces().back().theme);
    EXPECT_EQ("#FF6666", source->LoadSpaces().back().color);
    // Chosen again: the core answers Unchanged, which is taken.
    EXPECT_TRUE(source->SetSpaceTheme(s2, "coral"));
    EXPECT_EQ(std::string::npos, ReadFile(file).find("coral"));
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  EXPECT_EQ("coral", source->LoadSpaces().back().theme);
  EXPECT_EQ("#FF6666", source->LoadSpaces().back().color);
}

// The themes the defaults file of an earlier build holds go into the core
// once, at the next open; an entry written after that is
// not read.
TEST_F(DataCoreDifferenceTest, ADefaultsThemeIsCarriedIntoTheCore_DataCore) {
  const fs::path file =
      kDataCore.AccountDir(root_, "") / "defaults" / "account_defaults.json";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << R"({"spaceThemeIds":{"default-space":"coral"}})";
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    EXPECT_EQ("coral", source->LoadSpaces()[0].theme);
    EXPECT_EQ("#FF6666", source->LoadSpaces()[0].color);
    EXPECT_EQ(true, ReadDict(file).FindBool("linuxSpaceThemesInCore"));
    EXPECT_TRUE(source->SetSpaceTheme("default-space", "iris"));
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  EXPECT_EQ("iris", source->LoadSpaces()[0].theme);
}

// --- Space writes on the real core (the round trip through a reopen is
// the shared ACreatedSpaceSitsAfterTheAnchorAndSurvivesARestart). ---

namespace runtime = phi_datacore::runtime;

// The real core, with every submission's bytes kept (the pump thread polls
// meanwhile: the record has its own lock).
class RecordingCoreApi final : public runtime::CoreApi {
 public:
  runtime::CoreStatus Info(std::string* out) override {
    return real_.Info(out);
  }
  runtime::CoreStatus PlannedIds(std::string_view submission,
                                 std::string* out) override {
    return real_.PlannedIds(submission, out);
  }
  runtime::CoreStatus Open(std::string_view request,
                           uint64_t* handle) override {
    return real_.Open(request, handle);
  }
  runtime::CoreStatus Submit(uint64_t handle,
                             std::string_view submission,
                             uint64_t* ticket) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      submissions_.emplace_back(submission);
    }
    const std::optional<phi_datacore::host_v1::Submission> decoded =
        phi_datacore::host_v1::Decode<phi_datacore::host_v1::Submission>(
            submission);
    if (scope_before_pin_command_ && decoded &&
        decoded->work.index() == phi_datacore::host_v1::Submission::kExecute) {
      const auto& execute =
          std::get<phi_datacore::host_v1::Submission::kExecute>(decoded->work);
      if (execute.command && execute.command->kind.index() ==
                                 phi_datacore::host_v1::Command::kCreatePins) {
        SubmitScopeChange(handle, execute.store);
        scope_before_pin_command_ = false;
      }
    }
    if (pins_before_deletion_ && decoded &&
        decoded->work.index() ==
            phi_datacore::host_v1::Submission::kDeleteLocalProfile) {
      SubmitPins(
          handle, *pins_before_deletion_,
          std::get<phi_datacore::host_v1::Submission::kDeleteLocalProfile>(
              decoded->work)
              .store);
      pins_before_deletion_.reset();
    }
    return real_.Submit(handle, submission, ticket);
  }

  // Right before the client's next DeleteLocalProfile
  // the test submits a CreatePins of one Profile-scope pin owned by
  // |profile| on the same mount (the core takes submissions in order, so
  // the pin is there when the deletion runs). Its answer is not the
  // client's: PinsAnswer() reads it from the polled events.
  void CreatePinBeforeTheDeletion(const std::string& profile) {
    pins_before_deletion_ = profile;
  }
  // The injected CreatePins' answer as a word: "created", "rejected <code>",
  // "failed", "none" (not seen).
  std::string PinsAnswer() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const phi_datacore::host_v1::Event& event : events_) {
      const auto* completed =
          std::get_if<phi_datacore::host_v1::Event::kCompleted>(&event.kind);
      if (!completed || !pins_ticket_ || completed->ticket != *pins_ticket_) {
        continue;
      }
      const auto* outcome =
          std::get_if<phi_datacore::host_v1::Completed::kOutcome>(
              &completed->result);
      if (!outcome) {
        return "failed";
      }
      if (const auto* rejection =
              std::get_if<phi_datacore::host_v1::Outcome::kRejected>(
                  &outcome->kind)) {
        return "rejected " + std::to_string(static_cast<int>(rejection->code));
      }
      return outcome->kind.index() == phi_datacore::host_v1::Outcome::kCreated
                 ? "created"
                 : "outcome " + std::to_string(outcome->kind.index());
    }
    return "none";
  }
  // Right before the client's next CreatePins the
  // test submits a ChangePinScope from the scope of the last PINS snapshot
  // to App under its generation on the same mount, so that the client's
  // command meets a pending scope choice (unless the core applied it
  // first). Its answer: ScopeAnswer().
  void ChangeScopeBeforeTheNextPinCommand() {
    scope_before_pin_command_ = true;
  }
  // The injected ChangePinScope's answer as a word: "requested",
  // "unchanged", "rejected <code>", "failed", "none" (not seen).
  std::string ScopeAnswer() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const phi_datacore::host_v1::Event& event : events_) {
      const auto* completed =
          std::get_if<phi_datacore::host_v1::Event::kCompleted>(&event.kind);
      if (!completed || !scope_ticket_ || completed->ticket != *scope_ticket_) {
        continue;
      }
      const auto* outcome =
          std::get_if<phi_datacore::host_v1::Completed::kOutcome>(
              &completed->result);
      if (!outcome) {
        return "failed";
      }
      if (const auto* rejection =
              std::get_if<phi_datacore::host_v1::Outcome::kRejected>(
                  &outcome->kind)) {
        return "rejected " + std::to_string(static_cast<int>(rejection->code));
      }
      if (outcome->kind.index() ==
          phi_datacore::host_v1::Outcome::kPinScopeRequested) {
        return "requested";
      }
      return outcome->kind.index() == phi_datacore::host_v1::Outcome::kUnchanged
                 ? "unchanged"
                 : "outcome " + std::to_string(outcome->kind.index());
    }
    return "none";
  }
  // The commands of kind |index| (host_v1::Command) submitted
  // so far, and the events of kind |index| (host_v1::Event) polled.
  size_t CommandsOf(size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const std::string& bytes : submissions_) {
      const std::optional<phi_datacore::host_v1::Submission> decoded =
          phi_datacore::host_v1::Decode<phi_datacore::host_v1::Submission>(
              bytes);
      const auto* execute =
          decoded ? std::get_if<phi_datacore::host_v1::Submission::kExecute>(
                        &decoded->work)
                  : nullptr;
      count += execute && execute->command &&
               execute->command->kind.index() == index;
    }
    return count;
  }
  size_t EventsOf(size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const phi_datacore::host_v1::Event& event : events_) {
      count += event.kind.index() == index;
    }
    return count;
  }
  // The PINS snapshots the core answered, as "<scope> <generation>
  // <pending: 0 or 1>", in order.
  std::vector<std::string> PinScopes() {
    std::lock_guard<std::mutex> lock(mutex_);
    return pin_scopes_;
  }
  runtime::CoreStatus CompleteEffect(uint64_t handle,
                                     std::string_view completion) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const std::optional<phi_datacore::host_v1::EffectCompletion> decoded =
          phi_datacore::host_v1::Decode<
              phi_datacore::host_v1::EffectCompletion>(completion);
      if (decoded) {
        answers_.push_back(*decoded);
      }
    }
    return real_.CompleteEffect(handle, completion);
  }
  runtime::CoreStatus Poll(uint64_t handle,
                           uint32_t wait_ms,
                           std::string* out) override {
    const runtime::CoreStatus status = real_.Poll(handle, wait_ms, out);
    if (status == runtime::CoreStatus::kOk) {
      Keep(*out);
    }
    return status;
  }
  runtime::CoreStatus Cancel(uint64_t handle,
                             uint64_t ticket,
                             bool* cancelled) override {
    return real_.Cancel(handle, ticket, cancelled);
  }
  runtime::CoreStatus CancelMount(uint64_t handle) override {
    return real_.CancelMount(handle);
  }
  runtime::CoreStatus BeginClose(uint64_t handle,
                                 uint32_t deadline_ms) override {
    return real_.BeginClose(handle, deadline_ms);
  }
  runtime::CoreStatus JoinClose(uint64_t handle,
                                uint32_t wait_ms,
                                std::string* out) override {
    return real_.JoinClose(handle, wait_ms, out);
  }

  // How many effects of the kind |index| (host_v1::Effect)
  // were polled so far.
  size_t EffectsOf(size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const phi_datacore::host_v1::Event& event : events_) {
      const auto* effect =
          std::get_if<phi_datacore::host_v1::Event::kEffect>(&event.kind);
      count += effect && effect->kind.index() == index;
    }
    return count;
  }
  // The rows of the last PROFILES snapshot as "<id> <0|1>"
  // (available), and the Profile owners of the last PINS snapshot's rows.
  std::vector<std::string> LastProfiles() {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiles_;
  }
  std::vector<std::string> LastPinProfiles() {
    std::lock_guard<std::mutex> lock(mutex_);
    return pin_profiles_;
  }

  // The rows of the last BOOKMARKS snapshot the core answered (the view's
  // image flags are not part of BookmarkNode).
  std::vector<phi_datacore::host_v1::BookmarkRow> LastBookmarks() {
    std::lock_guard<std::mutex> lock(mutex_);
    return bookmarks_;
  }

  // The effects the core asked and the answers given, in order, as words
  // ("observe_profile", "-> present", ...).
  std::vector<std::string> EffectTrace() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> trace;
    for (const phi_datacore::host_v1::Event& event : events_) {
      const auto* effect =
          std::get_if<phi_datacore::host_v1::Event::kEffect>(&event.kind);
      if (!effect) {
        continue;
      }
      switch (effect->kind.index()) {
        case phi_datacore::host_v1::Effect::kObserveProfiles:
          trace.push_back("observe_profiles");
          break;
        case phi_datacore::host_v1::Effect::kObserveProfile:
          trace.push_back("observe_profile");
          break;
        case phi_datacore::host_v1::Effect::kDeleteProfile:
          trace.push_back(
              std::get<phi_datacore::host_v1::Effect::kDeleteProfile>(
                  effect->kind)
                      .lookup
                  ? "delete_profile(lookup)"
                  : "delete_profile");
          break;
        default:
          trace.push_back("effect " + std::to_string(effect->kind.index()));
          break;
      }
    }
    return trace;
  }
  // The stages ListProfileDeletions answered, as "<profile> <stage>".
  std::vector<std::string> OpenDeletions() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> listed;
    for (const phi_datacore::host_v1::Event& event : events_) {
      const auto* completed =
          std::get_if<phi_datacore::host_v1::Event::kCompleted>(&event.kind);
      const auto* deletions =
          completed ? std::get_if<
                          phi_datacore::host_v1::Completed::kProfileDeletions>(
                          &completed->result)
                    : nullptr;
      if (!deletions) {
        continue;
      }
      for (const auto& open : deletions->deletions) {
        listed.push_back(open.profile + " " +
                         std::to_string(static_cast<unsigned>(open.stage)));
      }
    }
    return listed;
  }

  // How many submissions of the kind |index| (Submission's variant index)
  // were made so far.
  size_t SubmissionsOf(size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const std::string& bytes : submissions_) {
      const std::optional<phi_datacore::host_v1::Submission> submission =
          phi_datacore::host_v1::Decode<phi_datacore::host_v1::Submission>(
              bytes);
      if (submission && submission->work.index() == index) {
        ++count;
      }
    }
    return count;
  }

  // The execute submissions so far, decoded.
  std::vector<phi_datacore::host_v1::Submission> Executes() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<phi_datacore::host_v1::Submission> executes;
    for (const std::string& bytes : submissions_) {
      std::optional<phi_datacore::host_v1::Submission> submission =
          phi_datacore::host_v1::Decode<phi_datacore::host_v1::Submission>(
              bytes);
      if (submission && submission->work.index() ==
                            phi_datacore::host_v1::Submission::kExecute) {
        executes.push_back(std::move(*submission));
      }
    }
    return executes;
  }

 private:
  // Keeps every polled event (EffectTrace, OpenDeletions, PinsAnswer) and
  // the rows of a BOOKMARKS snapshot among them.
  void Keep(const std::string& bytes) {
    namespace host_v1 = phi_datacore::host_v1;
    const std::optional<host_v1::Event> event =
        host_v1::Decode<host_v1::Event>(bytes);
    if (event) {
      std::lock_guard<std::mutex> lock(mutex_);
      events_.push_back(*event);
    }
    const host_v1::Completed* completed =
        event ? std::get_if<host_v1::Event::kCompleted>(&event->kind) : nullptr;
    const host_v1::Snapshot* snapshot =
        completed
            ? std::get_if<host_v1::Completed::kSnapshot>(&completed->result)
            : nullptr;
    const host_v1::BookmarksSnapshot* rows =
        snapshot
            ? std::get_if<host_v1::Snapshot::kBookmarks>(&snapshot->content)
            : nullptr;
    if (rows) {
      std::lock_guard<std::mutex> lock(mutex_);
      bookmarks_ = rows->bookmarks;
    }
    const host_v1::ProfilesSnapshot* profiles =
        snapshot ? std::get_if<host_v1::Snapshot::kProfiles>(&snapshot->content)
                 : nullptr;
    if (profiles) {
      std::lock_guard<std::mutex> lock(mutex_);
      profiles_.clear();
      for (const host_v1::ProfileRow& row : profiles->profiles) {
        profiles_.push_back(row.id + (row.available ? " 1" : " 0"));
      }
    }
    const host_v1::PinsSnapshot* pins =
        snapshot ? std::get_if<host_v1::Snapshot::kPins>(&snapshot->content)
                 : nullptr;
    if (pins) {
      std::lock_guard<std::mutex> lock(mutex_);
      pin_profiles_.clear();
      for (const host_v1::PinRow& row : pins->pins) {
        const std::string* profile =
            row.owner
                ? std::get_if<host_v1::PinOwner::kProfile>(&row.owner->kind)
                : nullptr;
        if (profile) {
          pin_profiles_.push_back(*profile);
        }
      }
      pin_scope_ = pins->scope;
      pin_generation_ = pins->scope_generation;
      pin_scopes_.push_back(std::to_string(static_cast<int>(pins->scope)) +
                            " " + std::to_string(pins->scope_generation) + " " +
                            (pins->pending ? "1" : "0"));
    }
  }

  void SubmitScopeChange(uint64_t handle, const std::string& store) {
    namespace h = phi_datacore::host_v1;
    h::Submission submission;
    h::ExecuteCommand& execute =
        submission.work.emplace<h::Submission::kExecute>();
    data_core::RandomOperation(&execute.operation);
    execute.store = store;
    h::Command command;
    h::ChangePinScope& change =
        command.kind.emplace<h::Command::kChangePinScope>();
    {
      std::lock_guard<std::mutex> lock(mutex_);
      change.source = pin_scope_;
      change.generation = pin_generation_;
    }
    change.target = h::PinScope::kApp;
    execute.command = std::move(command);
    uint64_t ticket = 0;
    if (real_.Submit(handle, h::Encode(submission), &ticket) ==
        runtime::CoreStatus::kOk) {
      std::lock_guard<std::mutex> lock(mutex_);
      scope_ticket_ = ticket;
    }
  }

  void SubmitPins(uint64_t handle,
                  const std::string& profile,
                  const std::string& store) {
    namespace h = phi_datacore::host_v1;
    h::Submission submission;
    h::ExecuteCommand& execute =
        submission.work.emplace<h::Submission::kExecute>();
    data_core::RandomOperation(&execute.operation);
    execute.store = store;
    h::Command command;
    h::CreatePins& pins = command.kind.emplace<h::Command::kCreatePins>();
    pins.owner.emplace().kind.emplace<h::PinOwner::kProfile>(profile);
    pins.scope_generation = scope_generation_;
    h::NewPin& pin = pins.entries.emplace_back();
    pin.title = "Work pin";
    pin.url.emplace().kind.emplace<h::UrlInput::kUserText>(
        "http://127.0.0.1:9/work");
    execute.command = std::move(command);
    uint64_t ticket = 0;
    if (real_.Submit(handle, h::Encode(submission), &ticket) ==
        runtime::CoreStatus::kOk) {
      std::lock_guard<std::mutex> lock(mutex_);
      pins_ticket_ = ticket;
    }
  }

 public:
  // The pin scope generation the injected CreatePins names.
  void SetScopeGeneration(int64_t scope_generation) {
    scope_generation_ = scope_generation;
  }

 private:
  bool scope_before_pin_command_ = false;
  std::optional<uint64_t> scope_ticket_;
  phi_datacore::host_v1::PinScope pin_scope_ =
      phi_datacore::host_v1::PinScope::kUnspecified;
  int64_t pin_generation_ = 0;
  std::vector<std::string> pin_scopes_;
  std::optional<std::string> pins_before_deletion_;
  std::optional<uint64_t> pins_ticket_;
  int64_t scope_generation_ = 0;
  runtime::CoreApi& real_ = runtime::RealCoreApi();
  std::mutex mutex_;
  std::vector<std::string> submissions_;
  std::vector<phi_datacore::host_v1::BookmarkRow> bookmarks_;
  std::vector<std::string> profiles_;
  std::vector<std::string> pin_profiles_;
  std::vector<phi_datacore::host_v1::EffectCompletion> answers_;
  std::vector<phi_datacore::host_v1::Event> events_;
};

// phi_core.h PlannedIds: "a host can name the new objects before the answer
// arrives"; for CreateSpace "a function of the submission's store and
// operation alone". The id the create answered is the one PlanIds names
// for the same submission (the promise an optimistic write would rest on;
// the client takes the id from the answer).
TEST_F(DataCoreSourceTest, ACreatedSpacesIdIsTheOnePlanIdsNames) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  std::string id;
  {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    id = source->CreateSpace(NewSpace("Fresh"), "default-space");
  }
  implementation.Settle();
  ASSERT_FALSE(id.empty());
  std::vector<phi_datacore::host_v1::Submission> executes =
      recording.Executes();
  // InitializeAccount, the create, then the new Space's theme.
  ASSERT_EQ(3u, executes.size());
  const runtime::PlanResult planned = runtime::PlanIds(recording, executes[1]);
  ASSERT_EQ(runtime::CoreStatus::kOk, planned.status);
  ASSERT_TRUE(planned.ids.has_value());
  const phi_datacore::host_v1::PlannedIds ids =
      planned.ids.value_or(phi_datacore::host_v1::PlannedIds());
  const auto* space =
      std::get_if<phi_datacore::host_v1::PlannedIds::kSpaceCreated>(&ids.kind);
  ASSERT_NE(nullptr, space);
  EXPECT_EQ(id, space->id);
}

// The core takes a Space only into a profile its PROFILES lists as
// available (UNAVAILABLE_OWNER, DC crates/phi-store/src/
// data_space_create.rs plan); a profile the framework made after the mount
// is such a one until the core has been told of it. Refused with one line,
// nothing listed.
TEST_F(DataCoreSourceTest, ACreateIntoAProfileTheCoreHasNotGotIsRefused) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  SpaceInfo space = NewSpace("Elsewhere");
  space.profile_id = "Profile 9";
  testing::internal::CaptureStderr();
  EXPECT_EQ("", source->CreateSpace(space, ""));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreateSpace was not written "
                     "(rejected 10)\n"))
      << log;
  ASSERT_EQ(1u, source->LoadSpaces().size());
  EXPECT_EQ("default-space", source->LoadSpaces()[0].id);
}

// The wait of each kind of write on the real core, measured (median and
// worst of 20 each, the UI thread's whole call: the core's answer and the
// re-read). The numbers go to the test's output; nothing is asserted about
// them.
TEST_F(DataCoreSourceTest, TheWriteTimesAreMeasured) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  constexpr int kWrites = 20;
  std::vector<double> creates;
  std::vector<double> renames;
  std::vector<double> rebinds;
  const auto timed = [](std::vector<double>* into,
                        const std::function<bool()>& call) {
    const auto start = std::chrono::steady_clock::now();
    const bool done = call();
    into->push_back(std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count());
    return done;
  };
  std::vector<std::string> ids;
  for (int i = 0; i < kWrites; ++i) {
    SpaceInfo space = NewSpace("M" + std::to_string(i), "");
    space.profile_id = "Default";
    std::string id;
    ASSERT_TRUE(timed(&creates, [&] {
      id = source->CreateSpace(space, "");
      return !id.empty();
    }));
    ids.push_back(id);
  }
  for (const std::string& id : ids) {
    ASSERT_TRUE(timed(&renames, [&] {
      return source->UpdateSpace(id, "Renamed " + id, std::nullopt);
    }));
  }
  for (const std::string& id : ids) {
    ASSERT_TRUE(timed(&rebinds,
                      [&] { return source->ChangeSpaceProfile(id, "Work"); }));
  }
  const auto report = [](const char* kind, std::vector<double> times) {
    std::sort(times.begin(), times.end());
    std::printf(
        "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
        "(%zu writes)\n",
        kind, (times[times.size() / 2 - 1] + times[times.size() / 2]) / 2,
        times.back(), times.size());
  };
  report("CreateSpace", creates);
  report("UpdateSpace", renames);
  report("ChangeSpaceProfile", rebinds);
  EXPECT_EQ(static_cast<size_t>(kWrites + 1), source->LoadSpaces().size());
}

// --- Bookmark writes on the real core (the pre-order read-back through a
// reopen is the shared ATreeIsKeptPerSpaceInOrderParentsFirst). ---

const phi_datacore::host_v1::BookmarkRow* RowOf(
    const std::vector<phi_datacore::host_v1::BookmarkRow>& rows,
    const std::string& id) {
  for (const phi_datacore::host_v1::BookmarkRow& row : rows) {
    if (row.id == id) {
      return &row;
    }
  }
  return nullptr;
}

// A valid favicon is the row's primary image; an invalid one is left out
// and the bookmark is still made (the old store's
// ABookmarksFaviconIsKeptAndReadThroughThePinStore, now a contract test
// since the read through the pin store).
TEST_F(DataCoreSourceTest, AValidFaviconIsTheRowsImage) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  std::string with;
  std::string without;
  {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    FaviconBitmap bitmap;
    bitmap.width = 2;
    bitmap.height = 2;
    bitmap.bgra.assign(16, 5);
    with = source->Bookmarks()->CreateBookmark("Default", "default-space", "",
                                               "https://a/", "A", &bitmap);
    FaviconBitmap bad = bitmap;
    bad.bgra.resize(3);
    without = source->Bookmarks()->CreateBookmark("Default", "default-space",
                                                  "", "https://b/", "B", &bad);
    EXPECT_EQ(2u,
              source->Bookmarks()->Nodes("Default", "default-space").size());
  }
  // The mount closes on its own thread, which uses |recording|.
  implementation.Settle();
  ASSERT_FALSE(with.empty());
  ASSERT_FALSE(without.empty());
  const std::vector<phi_datacore::host_v1::BookmarkRow> rows =
      recording.LastBookmarks();
  ASSERT_NE(nullptr, RowOf(rows, with));
  ASSERT_NE(nullptr, RowOf(rows, without));
  EXPECT_TRUE(RowOf(rows, with)->image_primary);
  EXPECT_FALSE(RowOf(rows, without)->image_primary);
}

// The URLs a tab can have (GURL keeps these bytes raw: url/
// url_canon_pathurl.cc:29-45 a path URL, url_canon_internal.h CHAR_QUERY a
// query, url_canon_etc.cc:273-300 a fragment, url_canon_path.cc:65-66 an
// http path) and ordinary ones.
constexpr const char* kTabUrls[] = {
    "https://example.com/",
    "http://127.0.0.1:8123/page?name=B",
    "chrome://newtab/",
    "about:blank",
    "file:///tmp/a%20b.html",
    "https://u:p@host:8080/p;x?a=b&c=d#f",
    "data:text/html,<b>x</b>",
    "data:text/html,<h1>phi</h1>",
    "data:text/html,%3Cb%3Ex%3C/b%3E",
    "data:text/html,<p>%41</p>",
    "data:,a:b<",
    "https://example.com/#a%20b",
    "https://example.com/%C3%A9t%C3%A9",
    "https://shop.example/list?filter[color]=red",
    "https://x.test/p#a|b",
    "https://x.test/?q=100%",
    "https://x.test/a[1]",
    "https://x.test/a?b^`{}\\#c[]",
    "http://[::1]:8080/x",
};

// Mac DataCoreBookmarks.swift:203-207, :245-258: a bookmark's URL goes
// as user_text and the core normalizes it): every tab URL is written, and
// what comes back is the client's copy of the core's rule (StoredUrlForm),
// which pins that copy to the core.
TEST_F(DataCoreSourceTest, ATabsUrlIsWrittenAndReadBackInTheStoredForm) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  for (const char* url : kTabUrls) {
    testing::internal::CaptureStderr();
    const std::string id = source->Bookmarks()->CreateBookmark(
        "Default", "default-space", "", url, "U", nullptr);
    const std::string log = testing::internal::GetCapturedStderr();
    ASSERT_FALSE(id.empty()) << url << "\n" << log;
    std::string stored;
    for (const BookmarkNode& node :
         source->Bookmarks()->Nodes("Default", "default-space")) {
      if (node.guid == id) {
        stored = node.url;
      }
    }
    EXPECT_EQ(StoredUrlForm(url), stored) << url;
  }
}

// The second pane and a URL edit go the same way (DataCoreBookmarks.swift
// :226-233, :303-322).
TEST_F(DataCoreSourceTest, ASplitPaneAndAUrlEditAreReadBackInTheStoredForm) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  BookmarkNode node;
  node.url = "https://a/";
  node.title = "A";
  node.panes = {{"data:text/html,<i>b</i>", "B"}, {"https://c/?f[a]=1", "C"}};
  const std::string id = source->Bookmarks()->CreateSplitBookmark(
      "Default", "default-space", node, nullptr);
  ASSERT_FALSE(id.empty());
  ASSERT_TRUE(source->Bookmarks()->UpdateUrl(id, "data:text/html,<u>a</u>"));
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", "default-space");
  ASSERT_EQ(1u, nodes.size());
  EXPECT_EQ("data:text/html,%3Cu%3Ea%3C/u%3E", nodes[0].url);
  ASSERT_EQ(2u, nodes[0].panes.size());
  EXPECT_EQ("data:text/html,%3Ci%3Eb%3C/i%3E", nodes[0].panes[0].url);
  EXPECT_EQ("https://c/?f%5Ba%5D=1", nodes[0].panes[1].url);
  ASSERT_TRUE(source->Bookmarks()->Update(id, "T", "https://x.test/p#a|b"));
  EXPECT_EQ("https://x.test/p#a%7Cb",
            source->Bookmarks()->Nodes("Default", "default-space")[0].url);
}

// Pins (Mac DataCorePins.swift:138-140, :150, :183): a create and a URL edit
// of a tab URL are written and read back in the stored form.
TEST_F(DataCoreSourceTest, APinsUrlIsWrittenAndReadBackInTheStoredForm) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  PinStore* pins = source->Pins();
  const std::string id = pins->CreatePin("Default", "default-space",
                                         "data:text/html,<h1>phi</h1>", "P");
  ASSERT_FALSE(id.empty());
  EXPECT_EQ("data:text/html,%3Ch1%3Ephi%3C/h1%3E",
            pins->Pins("Default", "default-space")[0].url);
  ASSERT_TRUE(pins->UpdatePinUrl(id, "https://shop.example/l?f[c]=r"));
  EXPECT_EQ("https://shop.example/l?f%5Bc%5D=r",
            pins->Pins("Default", "default-space")[0].url);
  ASSERT_TRUE(pins->UpdatePin(id, "https://x.test/a[1]", "Q"));
  EXPECT_EQ("https://x.test/a%5B1%5D",
            pins->Pins("Default", "default-space")[0].url);
}

// Texts that are not a tab's URL, recorded in the test's output (an
// observation, not an expectation): what the core's user_text
// path (url_input.rs legacy_mac_input :8-17) makes of them.
TEST_F(DataCoreSourceTest, WhatTheCoreMakesOfTextsThatAreNotATabsUrl) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  for (const char* url :
       {"https://example.com/#a b", "https://example.com/\xC3\xA9t\xC3\xA9",
        "example.com", "https://a b/", "a b", "1a:b", "http://a%zz@h/",
        "foo<bar>", "https://foo<bar>"}) {
    testing::internal::CaptureStderr();
    const std::string id = source->Bookmarks()->CreateBookmark(
        "Default", "default-space", "", url, "U", nullptr);
    testing::internal::GetCapturedStderr();
    std::string stored = "refused";
    for (const BookmarkNode& node :
         source->Bookmarks()->Nodes("Default", "default-space")) {
      if (!id.empty() && node.guid == id) {
        stored = "stored as " + node.url;
      }
    }
    std::printf("[ OBSERVE  ] data core user_text %s: %s\n", url,
                stored.c_str());
  }
}

// What the editor's Save stores (NormalizeEditedUrl, then the
// core's user_text) is what the core's user_text makes of the typed text
// itself, which is Mac's rule (Mac data-core branch BookmarkModel.swift
// submits the editor's text; DC url_input.rs legacy_mac_input).
TEST_F(DataCoreSourceTest, AnEditedAddressIsStoredAsMacStoresIt) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  BookmarkStore* bookmarks = source->Bookmarks();
  const auto create = [bookmarks] {
    return bookmarks->CreateBookmark("Default", "default-space", "",
                                     "https://plain.test/", "P", nullptr);
  };
  const std::string linux_id = create();
  const std::string mac_id = create();
  ASSERT_FALSE(linux_id.empty());
  ASSERT_FALSE(mac_id.empty());
  const auto stored = [bookmarks](const std::string& id,
                                  const std::string& url) -> std::string {
    testing::internal::CaptureStderr();
    const bool taken = bookmarks->Update(id, "T", url);
    testing::internal::GetCapturedStderr();
    if (taken) {
      for (const BookmarkNode& node :
           bookmarks->Nodes("Default", "default-space")) {
        if (node.guid == id) {
          return node.url;
        }
      }
    }
    return "refused";
  };
  const auto on_linux = [&](const char* typed) -> std::string {
    const std::optional<std::string> url = NormalizeEditedUrl(typed);
    return url ? stored(linux_id, *url) : "refused";
  };

  for (const char* typed : {"foo<bar>",
                            "foo%zz",
                            "user@foo<bar>/x",
                            "127.0.0.1:abc",
                            "1a:foo",
                            "\xC3\xA9:foo",
                            "[::1]x",
                            "[::1",
                            "[<]",
                            ":https://a.test/:",
                            "\xC2\x85https://a.test/\xC2\x85",
                            ("\xE2\x80\x8B"
                             "a.test\xE3\x80\x80"),
                            "example.test",
                            "localhost",
                            "localhost:8080",
                            "foo:bar",
                            "127.0.0.1:8080/x",
                            "127.0.0.1:",
                            "[::1]:8080/x",
                            "[fe80::1%en0]",
                            "example.test.",
                            ("b\xC3\xBC"
                             "cher.example"),
                            "a%41.example",
                            "user@example.test",
                            "a<b@example.test",
                            "example.test?q=<a>",
                            "//example.test/a",
                            "two words",
                            "http://127.0.0.1:8080/a?b=c#d"}) {
    EXPECT_EQ(stored(mac_id, typed), on_linux(typed)) << "typed: " << typed;
  }

  // Choice: known differences, to be flipped on purpose: blanks and
  // control characters inside, which Linux refuses, and a host beyond ASCII
  // that IDNA refuses, which the client, having no IDNA, leaves to the core.
  for (const char* typed :
       {"example.test/a b", "https://a b/", "data:text/plain,hi there",
        "http://a\tb/", "ab--\xC3\xBC.example"}) {
    EXPECT_NE(stored(mac_id, typed), on_linux(typed)) << "typed: " << typed;
  }
}

// A split bookmark of four panes (bookmark_actions.cc kMaxSplitPanes) with
// its layout, and the layout written alone afterwards, read back across a
// reopen.
TEST_F(DataCoreSourceTest, AFourPaneSplitAndItsLayoutComeBack) {
  std::string id;
  BookmarkNode node;
  node.url = "https://a/";
  node.title = "A";
  node.panes = {{"https://b/", "B"}, {"https://c/", ""}, {"https://d/", "D"}};
  node.layout = "horizontal";
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    id = source->Bookmarks()->CreateSplitBookmark("Default", "default-space",
                                                  node, nullptr);
    ASSERT_FALSE(id.empty());
    const std::vector<BookmarkNode> nodes =
        source->Bookmarks()->Nodes("Default", "default-space");
    ASSERT_EQ(1u, nodes.size());
    EXPECT_EQ("horizontal", nodes[0].layout);
    EXPECT_TRUE(source->Bookmarks()->SetSplitLayout(id, "vertical"));
  }
  kDataCore.Settle();
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", "default-space");
  ASSERT_EQ(1u, nodes.size());
  EXPECT_EQ(id, nodes[0].guid);
  EXPECT_EQ("https://a/", nodes[0].url);
  EXPECT_EQ("A", nodes[0].title);
  EXPECT_EQ(node.panes, nodes[0].panes);
  EXPECT_EQ("vertical", nodes[0].layout);
}

// phi_host.proto RowSeenOutcome: the same mark again changes nothing
// (UNCHANGED, "Nothing was written") and is still true, as the old store's
// second stamp is. The client's clock gives the second mark the same or a
// later time: MARKED or UNCHANGED, both true.
TEST_F(DataCoreSourceTest, ASecondSeenMarkIsTrue) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  const std::string id = source->Bookmarks()->CreateBookmark(
      "Default", "default-space", "", "https://a/", "A", nullptr);
  ASSERT_FALSE(id.empty());
  testing::internal::CaptureStderr();
  EXPECT_TRUE(source->Bookmarks()->SetLastSeen(id));
  EXPECT_TRUE(source->Bookmarks()->SetLastSeen(id));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("was not written")) << log;
}

// A click on a bookmark pays the seen mark's wait; the create's
// wait too. Median and worst of 20 each, the UI thread's whole call; the
// numbers go to the test's output, nothing is asserted about them.
TEST_F(DataCoreSourceTest, TheBookmarkWriteTimesAreMeasured) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  constexpr int kWrites = 20;
  std::vector<double> creates;
  std::vector<double> marks;
  const auto timed = [](std::vector<double>* into,
                        const std::function<bool()>& call) {
    const auto start = std::chrono::steady_clock::now();
    const bool done = call();
    into->push_back(std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count());
    return done;
  };
  std::vector<std::string> ids;
  for (int i = 0; i < kWrites; ++i) {
    std::string id;
    ASSERT_TRUE(timed(&creates, [&] {
      id = source->Bookmarks()->CreateBookmark(
          "Default", "default-space", "",
          "http://127.0.0.1:8123/page?name=" + std::to_string(i), "M", nullptr);
      return !id.empty();
    }));
    ids.push_back(id);
  }
  for (const std::string& id : ids) {
    ASSERT_TRUE(
        timed(&marks, [&] { return source->Bookmarks()->SetLastSeen(id); }));
  }
  const auto report = [](const char* kind, std::vector<double> times) {
    std::sort(times.begin(), times.end());
    std::printf(
        "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
        "(%zu writes)\n",
        kind, (times[times.size() / 2 - 1] + times[times.size() / 2]) / 2,
        times.back(), times.size());
  };
  report("CreateBookmark", creates);
  report("SetLastSeen", marks);
  EXPECT_EQ(static_cast<size_t>(kWrites),
            source->Bookmarks()->Nodes("Default", "default-space").size());
}

// --- The core follows the framework's profiles: a profile made during the
// run can own a Space at once; a profile gone is no
// longer available (phi_host.proto FollowNativeProfiles: "a row whose
// native Profile is not listed is marked absent"). ---

constexpr char kFourProfiles[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Work","name":"Work","loaded":true},)"
    R"({"id":"Profile 1","name":"Person 2","loaded":true},)"
    R"({"id":"Profile 9","name":"Late","loaded":false}])";

TEST_F(DataCoreSourceTest, AProfileMadeDuringTheRunCanOwnASpaceAtOnce) {
  const DataCoreImplementation implementation;
  // In a lambda: a failed ASSERT still reaches the Settle below (the pump
  // thread must not outlive the registry).
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    implementation.SetProfiles(kFourProfiles);
    SpaceInfo space = NewSpace("Late");
    space.profile_id = "Profile 9";
    testing::internal::CaptureStderr();
    source->FollowNativeProfiles();
    const std::string id = source->CreateSpace(space, "");
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_FALSE(id.empty()) << log;
    EXPECT_EQ(std::string::npos, log.find("not followed")) << log;
    EXPECT_EQ(std::string::npos, log.find("not written")) << log;
    ASSERT_EQ(2u, source->LoadSpaces().size());
    EXPECT_EQ("Profile 9", source->LoadSpaces()[1].profile_id);

    // Gone natively: the row is marked absent and takes no Space.
    implementation.SetProfiles(kThreeProfiles);
    source->FollowNativeProfiles();
    testing::internal::CaptureStderr();
    EXPECT_EQ("", source->CreateSpace(space, ""));
    EXPECT_NE(std::string::npos,
              testing::internal::GetCapturedStderr().find(
                  "CreateSpace was not written (rejected 10)"));
  }();
  implementation.Settle();
}

// --- The user's deletion of a profile on the real core. No Space of it
// exists, `spaces` is empty. ---

std::string Joined(const std::vector<std::string>& words) {
  std::string text;
  for (const std::string& word : words) {
    text += (text.empty() ? "" : ", ") + word;
  }
  return text;
}

// --- The pin writes on the real core ---

// Two profiles' Pins, reopened: each profile's in the order written, the
// same in every Space of the profile (Profile scope).
TEST_F(DataCoreSourceTest, TwoProfilesPinsComeBackInOrder) {
  std::string a;
  std::string b;
  std::string c;
  std::string w;
  std::string space;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    PinStore* pins = source->Pins();
    a = pins->CreatePin("Default", "default-space", "http://127.0.0.1/a", "A");
    w = pins->CreatePin("Work", "", "http://127.0.0.1/w", "W");
    b = pins->CreatePin("Default", "default-space", "http://127.0.0.1/b", "B");
    c = pins->CreatePin("Default", "default-space", "http://127.0.0.1/c", "C");
    ASSERT_FALSE(a.empty() || b.empty() || c.empty() || w.empty());
    // A named Space of "Default" shares its profile's Pins (Profile scope).
    SpaceInfo named = NewSpace("Named");
    named.profile_id = "Default";
    space = source->CreateSpace(named, "");
    ASSERT_FALSE(space.empty());
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  PinStore* pins = source->Pins();
  std::vector<PinRecord> list = pins->Pins("Default", "default-space");
  ASSERT_EQ(3u, list.size());
  EXPECT_EQ(a, list[0].guid);
  EXPECT_EQ(b, list[1].guid);
  EXPECT_EQ(c, list[2].guid);
  EXPECT_EQ(list, pins->Pins("Default", space));
  list = pins->Pins("Work", "default-space");
  ASSERT_EQ(1u, list.size());
  EXPECT_EQ(w, list[0].guid);
  EXPECT_EQ("http://127.0.0.1/w", list[0].url);
}

// Pin Split on the real core: one CreatePins for a pair, a split of three
// and one of four (the pair in the partner form, the wider ones in the panes
// form, DC phi_host.proto NewPin); each reads back after a reopen as one
// unit in pane order with its layout, after the Pins before it. A whole
// delete takes every member in one command; a single Pin's RemovePin still
// takes one.
TEST_F(DataCoreSourceTest, UnitsOfTwoThreeAndFourComeBackWhole) {
  std::string solo;
  std::vector<std::string> pair;
  std::vector<std::string> three;
  std::vector<std::string> four;
  const auto panes = [](const char* prefix, int count) {
    std::vector<PinStore::PinPane> list;
    for (int i = 0; i < count; ++i) {
      const std::string name = prefix + std::to_string(i);
      list.push_back({"http://127.0.0.1/" + name, name});
    }
    return list;
  };
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    PinStore* pins = source->Pins();
    solo =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/s", "S");
    pair = pins->CreatePinUnit("Default", "default-space", panes("p", 2),
                               "horizontal", std::nullopt);
    three = pins->CreatePinUnit("Default", "default-space", panes("t", 3),
                                "horizontal", std::nullopt);
    four = pins->CreatePinUnit("Default", "default-space", panes("f", 4),
                               "vertical", std::nullopt);
    ASSERT_EQ(2u, pair.size());
    ASSERT_EQ(3u, three.size());
    ASSERT_EQ(4u, four.size());
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  PinStore* pins = source->Pins();
  std::vector<PinRecord> list = pins->Pins("Default", "default-space");
  ASSERT_EQ(10u, list.size());
  EXPECT_EQ(solo, list[0].guid);
  EXPECT_TRUE(list[0].unit.empty());
  size_t at = 1;
  for (const auto& [unit, layout] :
       std::vector<std::pair<std::vector<std::string>, std::string>>{
           {pair, "horizontal"}, {three, "horizontal"}, {four, "vertical"}}) {
    for (size_t i = 0; i < unit.size(); ++i, ++at) {
      EXPECT_EQ(unit[i], list[at].guid);
      EXPECT_EQ(unit, list[at].unit);
      EXPECT_EQ(layout, list[at].layout);
    }
  }
  EXPECT_EQ("http://127.0.0.1/t2", list[5].url);

  EXPECT_TRUE(pins->RemovePinUnit(three[1], "Default", "default-space"));
  EXPECT_TRUE(pins->RemovePinUnit(pair[0], "Default", "default-space"));
  list = pins->Pins("Default", "default-space");
  ASSERT_EQ(5u, list.size());
  EXPECT_EQ(solo, list[0].guid);
  EXPECT_EQ(four, list[1].unit);
  EXPECT_TRUE(pins->RemovePin(solo, "Default", "default-space"));
  EXPECT_EQ(4u, pins->Pins("Default", "default-space").size());
}

// Convert on a pinned split of three and of four on the real core (Mac
// updatePinnedSplitLayout, BrowserState+Split.swift:1353-1360, sends
// SetPinSplit for the unit as it stands with the new layout,
// DataCorePinStore.swift:448-458): every member reads back with the new
// layout after a reopen, the members and their order unchanged; a single
// Pin is refused and keeps no layout.
TEST_F(DataCoreSourceTest, AUnitOfThreeOrFourTakesANewLayoutWhole) {
  std::string solo;
  std::vector<std::string> three;
  std::vector<std::string> four;
  const auto panes = [](const char* prefix, int count) {
    std::vector<PinStore::PinPane> list;
    for (int i = 0; i < count; ++i) {
      const std::string name = prefix + std::to_string(i);
      list.push_back({"http://127.0.0.1/" + name, name});
    }
    return list;
  };
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    PinStore* pins = source->Pins();
    solo =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/s", "S");
    three = pins->CreatePinUnit("Default", "default-space", panes("t", 3),
                                "vertical", std::nullopt);
    four = pins->CreatePinUnit("Default", "default-space", panes("f", 4),
                               "horizontal", std::nullopt);
    ASSERT_EQ(3u, three.size());
    ASSERT_EQ(4u, four.size());
    EXPECT_TRUE(pins->SetPinUnitLayout(three[2], "horizontal"));
    EXPECT_TRUE(pins->SetPinUnitLayout(four[0], "vertical"));
    EXPECT_FALSE(pins->SetPinUnitLayout(solo, "horizontal"));
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  const std::vector<PinRecord> list =
      source->Pins()->Pins("Default", "default-space");
  ASSERT_EQ(8u, list.size());
  EXPECT_EQ(solo, list[0].guid);
  EXPECT_TRUE(list[0].unit.empty());
  EXPECT_EQ("", list[0].layout);
  size_t at = 1;
  for (const auto& [unit, layout] :
       std::vector<std::pair<std::vector<std::string>, std::string>>{
           {three, "horizontal"}, {four, "vertical"}}) {
    for (size_t i = 0; i < unit.size(); ++i, ++at) {
      EXPECT_EQ(unit[i], list[at].guid);
      EXPECT_EQ(unit, list[at].unit);
      EXPECT_EQ(layout, list[at].layout);
    }
  }
}

// A unit that takes the place of one just freed (Mac
// demotePinnedSplitLeavingPlaceholder, BrowserState+Split.swift:1755-1759,
// sent as CreatePins.index, DataCorePins.swift:167-174): a unit of three
// created at the first, a middle and the last row index sits there, whole,
// after a reopen.
TEST_F(DataCoreSourceTest, AUnitOfThreeCreatedAtAPlaceSitsThere) {
  for (const size_t index : {0u, 2u, 3u}) {
    SCOPED_TRACE(index);
    const std::filesystem::path root = root_ / ("at-" + std::to_string(index));
    std::filesystem::create_directories(root);
    std::vector<std::string> singles;
    std::vector<std::string> three;
    {
      std::unique_ptr<SpaceSource> source = kDataCore.Open(root.string(), "");
      ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
      PinStore* pins = source->Pins();
      for (const char* name : {"a", "b", "c"}) {
        singles.push_back(
            pins->CreatePin("Default", "default-space",
                            std::string("http://127.0.0.1/") + name, name));
      }
      three = pins->CreatePinUnit("Default", "default-space",
                                  {{"http://127.0.0.1/t0", "T0"},
                                   {"http://127.0.0.1/t1", "T1"},
                                   {"http://127.0.0.1/t2", "T2"}},
                                  "horizontal", index);
      ASSERT_EQ(3u, three.size());
    }
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root.string(), "");
    const std::vector<PinRecord> list =
        source->Pins()->Pins("Default", "default-space");
    std::vector<std::string> expected = singles;
    expected.insert(expected.begin() + static_cast<std::ptrdiff_t>(index),
                    three.begin(), three.end());
    std::vector<std::string> guids;
    guids.reserve(list.size());
    for (const PinRecord& record : list) {
      guids.push_back(record.guid);
    }
    EXPECT_EQ(expected, guids);
    ASSERT_EQ(6u, list.size());
    for (size_t i = 0; i < 3; ++i) {
      EXPECT_EQ(three, list[index + i].unit);
      EXPECT_EQ("horizontal", list[index + i].layout);
    }
    EXPECT_EQ("T1", list[index + 1].title);
  }
}

std::vector<std::string> GuidsOf(const std::vector<PinRecord>& list) {
  std::vector<std::string> guids;
  guids.reserve(list.size());
  for (const PinRecord& record : list) {
    guids.push_back(record.guid);
  }
  return guids;
}

// A unit placed after a pair and before a single pin: the index counts
// rows, so the unit reads back between the two, as one unit.
TEST_F(DataCoreSourceTest, AUnitAfterAPairSitsBeforeTheNextPin) {
  std::vector<std::string> pair;
  std::string single;
  std::vector<std::string> three;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    PinStore* pins = source->Pins();
    pair = pins->CreatePinUnit(
        "Default", "default-space",
        {{"http://127.0.0.1/p0", "P0"}, {"http://127.0.0.1/p1", "P1"}},
        "horizontal", std::nullopt);
    ASSERT_EQ(2u, pair.size());
    single =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/c", "C");
    three = pins->CreatePinUnit("Default", "default-space",
                                {{"http://127.0.0.1/t0", "T0"},
                                 {"http://127.0.0.1/t1", "T1"},
                                 {"http://127.0.0.1/t2", "T2"}},
                                "vertical", 2u);
    ASSERT_EQ(3u, three.size());
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  const std::vector<PinRecord> list =
      source->Pins()->Pins("Default", "default-space");
  const std::vector<std::string> expected = {pair[0],  pair[1],  three[0],
                                             three[1], three[2], single};
  EXPECT_EQ(expected, GuidsOf(list));
  ASSERT_EQ(6u, list.size());
  EXPECT_EQ(pair, list[0].unit);
  for (size_t i = 2; i < 5; ++i) {
    EXPECT_EQ(three, list[i].unit);
  }
  EXPECT_TRUE(list[5].unit.empty());
}

// A pinned split is replaced by creating its copy first, then removing it:
// the core takes a second unit with the same addresses at the first one's
// row while the first is still there, and after the removal the copy has
// the old row.
TEST_F(DataCoreSourceTest, ACopyOfAUnitIsCreatedBeforeTheUnitIsRemoved) {
  std::string before;
  std::string after;
  std::vector<std::string> old_unit;
  std::vector<std::string> copy;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    PinStore* pins = source->Pins();
    before =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/a", "A");
    const std::vector<PinStore::PinPane> panes = {
        {"http://127.0.0.1/p0", "P0"}, {"http://127.0.0.1/p1", "P1"}};
    old_unit = pins->CreatePinUnit("Default", "default-space", panes,
                                   "horizontal", std::nullopt);
    ASSERT_EQ(2u, old_unit.size());
    after =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/c", "C");
    copy =
        pins->CreatePinUnit("Default", "default-space", panes, "vertical", 1u);
    ASSERT_EQ(2u, copy.size());
    const std::vector<std::string> both = {before,      copy[0],     copy[1],
                                           old_unit[0], old_unit[1], after};
    EXPECT_EQ(both, GuidsOf(pins->Pins("Default", "default-space")));
    EXPECT_TRUE(pins->RemovePinUnit(old_unit[0], "Default", "default-space"));
  }
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  const std::vector<PinRecord> list =
      source->Pins()->Pins("Default", "default-space");
  const std::vector<std::string> expected = {before, copy[0], copy[1], after};
  EXPECT_EQ(expected, GuidsOf(list));
  ASSERT_EQ(4u, list.size());
  EXPECT_EQ(copy, list[1].unit);
  EXPECT_EQ("vertical", list[1].layout);
  EXPECT_EQ("http://127.0.0.1/p1", list[2].url);
}

// The answer of a pin command while a
// scope choice is pending. A ChangePinScope to App is submitted right
// before the client's CreatePins; the core's follower may apply it before
// the command runs. Recorded, not asserted: the client's answer, its line,
// the scope it shows after, and the PINS snapshots read.
TEST_F(DataCoreSourceTest, APinCommandUnderAPendingScopeChoiceIsRecorded) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    recording.ChangeScopeBeforeTheNextPinCommand();
    testing::internal::CaptureStderr();
    const std::string id = source->Pins()->CreatePin("Default", "default-space",
                                                     "http://127.0.0.1/p", "P");
    const std::string log = testing::internal::GetCapturedStderr();
    std::printf("[ RECORD   ] injected ChangePinScope: %s\n",
                recording.ScopeAnswer().c_str());
    std::string lines;
    for (size_t at = log.find("CreatePin"); at != std::string::npos;
         at = log.find("CreatePin", at + 1)) {
      lines += log.substr(at, log.find('\n', at) - at) + "; ";
    }
    std::printf("[ RECORD   ] the client's CreatePin: %s, lines: %s\n",
                id.empty() ? "refused" : "created", lines.c_str());
    std::printf("[ RECORD   ] scope after: %d; PINS snapshots: %s\n",
                static_cast<int>(source->Pins()->Scope()),
                Joined(recording.PinScopes()).c_str());
    EXPECT_NE("none", recording.ScopeAnswer());
    // Either way, one line at most and no hang.
    EXPECT_EQ(log.find(" was not written "), log.rfind(" was not written "))
        << log;
  }();
  implementation.Settle();
}

// A 16x16 and a 256x256 favicon are kept and read back after a reopen, for
// a Pin and for a bookmark (through the pin store); a 257x256 one is
// refused before the submit (the core takes at most 262144 bytes,
// phi_host.proto RowImageWrite).
TEST_F(DataCoreSourceTest, FaviconsUpTo256SquareComeBackAfterAReopen) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  const auto solid = [](int side_w, int side_h, uint8_t value) {
    FaviconBitmap bitmap;
    bitmap.width = side_w;
    bitmap.height = side_h;
    bitmap.bgra.assign(static_cast<size_t>(side_w) * side_h * 4, value);
    return bitmap;
  };
  const FaviconBitmap small = solid(16, 16, 3);
  const FaviconBitmap large = solid(256, 256, 4);
  std::string pin_small;
  std::string pin_large;
  std::string mark_small;
  std::string mark_large;
  {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    PinStore* pins = source->Pins();
    pin_small = pins->CreatePin("Default", "default-space",
                                "http://127.0.0.1:8123/ps", "PS");
    pin_large = pins->CreatePin("Default", "default-space",
                                "http://127.0.0.1:8123/pl", "PL");
    mark_small = source->Bookmarks()->CreateBookmark(
        "Default", "default-space", "", "http://127.0.0.1:8123/bs", "BS",
        nullptr);
    mark_large = source->Bookmarks()->CreateBookmark(
        "Default", "default-space", "", "http://127.0.0.1:8123/bl", "BL",
        nullptr);
    ASSERT_FALSE(pin_small.empty());
    ASSERT_FALSE(pin_large.empty());
    ASSERT_FALSE(mark_small.empty());
    ASSERT_FALSE(mark_large.empty());
    EXPECT_TRUE(pins->SetFavicon(pin_small, small));
    EXPECT_TRUE(pins->SetFavicon(pin_large, large));
    EXPECT_TRUE(pins->SetFavicon(mark_small, small));
    EXPECT_TRUE(pins->SetFavicon(mark_large, large));
    const size_t writes = recording.SubmissionsOf(
        phi_datacore::host_v1::Submission::kSetRowImages);
    EXPECT_EQ(4u, writes);
    EXPECT_FALSE(pins->SetFavicon(pin_small, solid(257, 256, 5)));
    EXPECT_EQ(writes, recording.SubmissionsOf(
                          phi_datacore::host_v1::Submission::kSetRowImages));
  }
  {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    PinStore* pins = source->Pins();
    for (const auto& [id, expected] :
         std::vector<std::pair<std::string, FaviconBitmap>>{
             {pin_small, small},
             {pin_large, large},
             {mark_small, small},
             {mark_large, large}}) {
      SCOPED_TRACE(id);
      FaviconBitmap read;
      ASSERT_TRUE(pins->Favicon(id, &read));
      EXPECT_EQ(expected.width, read.width);
      EXPECT_EQ(expected.height, read.height);
      EXPECT_EQ(expected.bgra, read.bgra);
    }
    EXPECT_EQ(4u, recording.SubmissionsOf(
                      phi_datacore::host_v1::Submission::kReadRowImages));
  }
  implementation.Settle();
}

// SetFavicon waits for the core's answer and the
// re-read; a Favicon miss is a synchronous ReadRowImages. Median and worst
// of 20 writes of 16x16 and of 256x256, of 20 cold reads, and the cold
// total for 200 Pins with a 16x16 image (a fresh source, every row read
// once) go to the test's output.
TEST_F(DataCoreSourceTest, TheFaviconTimesAreMeasured) {
  constexpr int kRows = 200;
  constexpr int kTimed = 20;
  std::map<std::string, std::vector<double>> times;
  const auto timed = [&times](const char* kind,
                              const std::function<bool()>& call) {
    const auto start = std::chrono::steady_clock::now();
    const bool done = call();
    times[kind].push_back(std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - start)
                              .count());
    return done;
  };
  FaviconBitmap small;
  small.width = 16;
  small.height = 16;
  small.bgra.assign(size_t{16} * 16 * 4, 6);
  FaviconBitmap large;
  large.width = 256;
  large.height = 256;
  large.bgra.assign(size_t{256} * 256 * 4, 7);
  std::vector<std::string> ids;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    PinStore* pins = source->Pins();
    for (int i = 0; i < kRows; ++i) {
      const std::string id = pins->CreatePin(
          "Default", "default-space",
          "http://127.0.0.1:8123/icon?n=" + std::to_string(i), "I");
      ASSERT_FALSE(id.empty());
      ids.push_back(id);
    }
    for (int i = 0; i < kTimed; ++i) {
      ASSERT_TRUE(timed("SetFavicon 256x256", [&] {
        return pins->SetFavicon(ids[static_cast<size_t>(i)], large);
      }));
    }
    for (int i = 0; i < kRows; ++i) {
      const char* kind = i < kTimed ? "SetFavicon 16x16" : "SetFavicon rest";
      ASSERT_TRUE(timed(kind, [&] {
        return pins->SetFavicon(ids[static_cast<size_t>(i)], small);
      }));
    }
  }
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    PinStore* pins = source->Pins();
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kRows; ++i) {
      FaviconBitmap read;
      ASSERT_TRUE(timed(i < kTimed ? "Favicon cold" : "Favicon cold rest", [&] {
        return pins->Favicon(ids[static_cast<size_t>(i)], &read);
      }));
    }
    const double total = std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    for (int i = 0; i < kTimed; ++i) {
      FaviconBitmap read;
      ASSERT_TRUE(timed("Favicon cached", [&] {
        return pins->Favicon(ids[static_cast<size_t>(i)], &read);
      }));
    }
    std::printf(
        "[ MEASURE  ] data core Favicon cold total: %.2f ms for %d rows\n",
        total, kRows);
  }
  times.erase("SetFavicon rest");
  times.erase("Favicon cold rest");
  for (auto& [kind, list] : times) {
    std::sort(list.begin(), list.end());
    std::printf(
        "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
        "(%zu calls)\n",
        kind.c_str(), (list[list.size() / 2 - 1] + list[list.size() / 2]) / 2,
        list.back(), list.size());
  }
}

// Each pin write waits for the core's answer and the re-read; the times of
// 20 or more of each (median, worst) go to the test's output.
TEST_F(DataCoreSourceTest, ThePinWriteTimesAreMeasured) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  PinStore* pins = source->Pins();
  constexpr int kWrites = 20;
  std::map<std::string, std::vector<double>> times;
  const auto timed = [&times](const char* kind,
                              const std::function<bool()>& call) {
    const auto start = std::chrono::steady_clock::now();
    const bool done = call();
    times[kind].push_back(std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - start)
                              .count());
    return done;
  };
  std::vector<std::string> ids;
  for (int i = 0; i < 2 * kWrites; ++i) {
    std::string id;
    ASSERT_TRUE(timed("CreatePin", [&] {
      id = pins->CreatePin("Default", "default-space",
                           "http://127.0.0.1:8123/pin?n=" + std::to_string(i),
                           "P");
      return !id.empty();
    }));
    ids.push_back(id);
  }
  for (int i = 0; i < kWrites; ++i) {
    const std::string& id = ids[static_cast<size_t>(i)];
    const std::string n = std::to_string(i);
    ASSERT_TRUE(timed("SetLastSeen", [&] { return pins->SetLastSeen(id); }));
    ASSERT_TRUE(timed("UpdatePinUrl", [&] {
      return pins->UpdatePinUrl(id, "http://127.0.0.1:8123/url?n=" + n);
    }));
    ASSERT_TRUE(timed("UpdatePin", [&] {
      return pins->UpdatePin(id, "http://127.0.0.1:8123/edit?n=" + n, "E" + n);
    }));
    ASSERT_TRUE(timed("UpdatePinIcon",
                      [&] { return pins->UpdatePinIcon(id, "phi:star"); }));
    ASSERT_TRUE(timed("CreatePinUnit", [&] {
      return pins->CreatePinUnit("Default", "default-space",
                                 {{"http://127.0.0.1:8123/l?n=" + n, "L"},
                                  {"http://127.0.0.1:8123/r?n=" + n, "R"}},
                                 "vertical", std::nullopt)
                 .size() == 2;
    }));
  }
  for (int i = 0; i < kWrites; ++i) {
    const std::string& id = ids[static_cast<size_t>(i)];
    ASSERT_TRUE(timed("RemovePin", [&] {
      return pins->RemovePin(id, "Default", "default-space");
    }));
  }
  for (auto& [kind, list] : times) {
    std::sort(list.begin(), list.end());
    std::printf(
        "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
        "(%zu writes)\n",
        kind.c_str(), (list[list.size() / 2 - 1] + list[list.size() / 2]) / 2,
        list.back(), list.size());
  }
  // The Pins left and the two of each unit created.
  EXPECT_EQ(static_cast<size_t>(3 * kWrites),
            pins->Pins("Default", "default-space").size());
}

// Profile -> Space -> App -> Profile on the real core with the preferred
// owner: each change is one call, the
// copies are where the scope says, an old id resolves to its copy.
// Recorded: which end of step 2 happened (the host's ApplyPinScope or the
// core's follower first, PinScopeApplied), and the times of 20 changes.
TEST_F(DataCoreSourceTest, AScopeRoundTripOnTheRealCore) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    SpaceInfo named = NewSpace("Named");
    named.profile_id = "Default";
    const std::string space = source->CreateSpace(named, "");
    ASSERT_FALSE(space.empty());
    PinStore* pins = source->Pins();
    const std::string a =
        pins->CreatePin("Default", "default-space", "http://127.0.0.1/a", "A");
    const std::string w =
        pins->CreatePin("Work", "default-space", "http://127.0.0.1/w", "W");
    ASSERT_FALSE(a.empty() || w.empty());

    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kSpace, "Default", space));
    EXPECT_EQ(PinnedTabScope::kSpace, pins->Scope());
    std::vector<PinRecord> named_pins = pins->Pins("Default", space);
    ASSERT_EQ(1u, named_pins.size());
    EXPECT_EQ("http://127.0.0.1/a", named_pins[0].url);
    EXPECT_EQ(named_pins[0].guid, pins->ResolvePin(a, "Default", space));
    ASSERT_EQ(1u, pins->Pins("Default", "default-space").size());
    EXPECT_NE(named_pins[0].guid,
              pins->Pins("Default", "default-space")[0].guid);
    // A new Pin under Space scope is its Space's only.
    ASSERT_FALSE(
        pins->CreatePin("Default", space, "http://127.0.0.1/n", "N").empty());
    EXPECT_EQ(1u, pins->Pins("Default", "default-space").size());

    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kApp, "Work", ""));
    EXPECT_EQ(PinnedTabScope::kApp, pins->Scope());
    std::vector<std::string> urls;
    for (const PinRecord& record : pins->Pins("Profile 1", "x")) {
      urls.push_back(record.url);
    }
    std::printf("[ RECORD   ] Space -> App (preferred Work) lists: %s\n",
                Joined(urls).c_str());

    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kProfile, "Default",
                                "default-space"));
    EXPECT_EQ(PinnedTabScope::kProfile, pins->Scope());
    EXPECT_FALSE(pins->Pins("Default", "default-space").empty());
    std::printf(
        "[ RECORD   ] 3 changes: %zu ApplyPinScope sent, %zu PinScopeApplied "
        "announced\n",
        recording.CommandsOf(phi_datacore::host_v1::Command::kApplyPinScope),
        recording.EventsOf(phi_datacore::host_v1::Event::kPinScopeApplied));

    constexpr int kChanges = 20;
    std::vector<double> times;
    for (int i = 0; i < kChanges; ++i) {
      const auto start = std::chrono::steady_clock::now();
      ASSERT_EQ(PinScopeChange::kChanged,
                pins->ChangeScope(i % 2 == 0 ? PinnedTabScope::kApp
                                             : PinnedTabScope::kProfile,
                                  "Default", "default-space"));
      times.push_back(std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - start)
                          .count());
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "[ MEASURE  ] data core ChangeScope: median %.2f ms, worst %.2f ms "
        "(%d changes, 3 pins)\n",
        (times[kChanges / 2 - 1] + times[kChanges / 2]) / 2, times.back(),
        kChanges);
  }();
  implementation.Settle();
}

TEST_F(DataCoreSourceTest, ADeletedProfileLeavesTheCoreAndTheFramework) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(true, kThreeProfiles);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    ASSERT_TRUE(source->Pins()->SaveProfileNames({{"Profile 9", "Late"}}));
    const size_t before = recording.EffectTrace().size();
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kDeleted, source->DeleteProfile("Profile 9"));
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_EQ(std::string::npos, log.find("not written")) << log;
    EXPECT_EQ(std::vector<std::string>{"Profile 9"}, implementation.deleted());
    EXPECT_FALSE(source->Pins()->SaveProfileNames({{"Profile 9", "Late"}}));
    // What the real core asked during the deletion.
    const std::vector<std::string> trace = recording.EffectTrace();
    std::printf("[ RECORD   ] the deletion's effects: %s\n",
                Joined(std::vector<std::string>(
                           trace.begin() + static_cast<std::ptrdiff_t>(before),
                           trace.end()))
                    .c_str());
  }();
  implementation.Settle();
}

// A profile with Profile-scope pins, deleted with
// spaces = [] and DELETED answered, leaves PINS without its pins; with
// NOT_DELETED answered the profile is listed and available, the pins stay.
void PinsOfADeletion(bool framework_deletes) {
  const std::filesystem::path root =
      std::filesystem::path(testing::TempDir()) /
      ("d11-pins-" + std::to_string(framework_deletes));
  std::filesystem::remove_all(root);
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(
      true, framework_deletes ? std::optional<std::string>(kThreeProfiles)
                              : std::nullopt);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    ASSERT_TRUE(source->Pins()->SaveProfileNames({{"Profile 9", "Work"}}));
    recording.CreatePinBeforeTheDeletion("Profile 9");
    source->DeleteProfile("Profile 9");
    std::printf("[ RECORD   ] the injected CreatePins: %s\n",
                recording.PinsAnswer().c_str());
    ASSERT_EQ("created", recording.PinsAnswer());
    const std::vector<PinRecord> pins = source->Pins()->Pins("Profile 9", "");
    if (framework_deletes) {
      EXPECT_TRUE(pins.empty()) << pins.size();
      EXPECT_FALSE(source->Pins()->SaveProfileNames({{"Profile 9", "Work"}}));
    } else {
      EXPECT_EQ(1u, pins.size());
      EXPECT_TRUE(source->Pins()->SaveProfileNames({{"Profile 9", "Work"}}));
    }
  }();
  implementation.Settle();
  std::filesystem::remove_all(root);
}

TEST_F(DataCoreSourceTest, ADeletedProfileTakesItsPinsAlong) {
  PinsOfADeletion(true);
}

TEST_F(DataCoreSourceTest, AProfileTheFrameworkKeptKeepsItsPins) {
  PinsOfADeletion(false);
}

// "NOT_DELETED: The host declined an effect ... The Profile stays".
TEST_F(DataCoreSourceTest, ADeletionTheFrameworkDidNotTakeLeavesTheProfile) {
  const DataCoreImplementation implementation;
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(true, std::nullopt);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Profile 9"));
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_NE(std::string::npos,
              log.find("DeleteProfile was not written (outcome 3)"))
        << log;
    // The row is available again: a Space can be made in it.
    SpaceInfo space = NewSpace("Late");
    space.profile_id = "Profile 9";
    EXPECT_FALSE(source->CreateSpace(space, "").empty());
  }();
  implementation.Settle();
}

TEST_F(DataCoreSourceTest, AProfileWithALiveSpaceIsRefusedAndKept) {
  const DataCoreImplementation implementation;
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(true, kThreeProfiles);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    SpaceInfo space = NewSpace("Late");
    space.profile_id = "Profile 9";
    ASSERT_FALSE(source->CreateSpace(space, "").empty());
    EXPECT_EQ(ProfileDeletion::kInUse, source->DeleteProfile("Profile 9"));
    EXPECT_TRUE(implementation.deleted().empty());
    EXPECT_EQ(2u, source->LoadSpaces().size());
  }();
  implementation.Settle();
}

TEST_F(DataCoreSourceTest, TheDefaultProfileIsRefusedByTheCore) {
  const DataCoreImplementation implementation;
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Default"));
    const std::string log = testing::internal::GetCapturedStderr();
    std::printf("[ RECORD   ] Default's deletion: %s", log.c_str());
    EXPECT_NE(std::string::npos, log.find("DeleteProfile was not written"))
        << log;
    EXPECT_TRUE(implementation.deleted().empty());
  }();
  implementation.Settle();
}

// A deletion left open (delete_profile answered UNKNOWN:
// the host function is missing; the core keeps it DISPATCHED) is found
// again after a reopen by ListProfileDeletions at the user's next deletion
// and goes on under its operation. The core then asks only a lookup ("One
// deletion deletes once at most"): the native profile was not deleted, so
// NOT_DELETED; "a new operation starts the Profile's deletion again" at the
// deletion after.
TEST_F(DataCoreSourceTest, AnOpenDeletionGoesOnAfterAReopen) {
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(false, std::nullopt);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Profile 9"));
    std::printf("[ RECORD   ] without an answer: %s",
                testing::internal::GetCapturedStderr().c_str());
  }();
  implementation.Settle();
  implementation.SetDeletion(true, kThreeProfiles);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Profile 9"));
    EXPECT_NE(std::string::npos,
              testing::internal::GetCapturedStderr().find(
                  "DeleteProfile was not written (outcome 3)"));
    EXPECT_TRUE(implementation.deleted().empty());
    EXPECT_EQ(1u, recording.OpenDeletions().size());
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kDeleted, source->DeleteProfile("Profile 9"));
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_EQ(std::string::npos, log.find("not written")) << log;
    EXPECT_EQ(std::vector<std::string>{"Profile 9"}, implementation.deleted());
  }();
  implementation.Settle();
  std::printf("[ RECORD   ] open deletions listed: %s; effects: %s\n",
              Joined(recording.OpenDeletions()).c_str(),
              Joined(recording.EffectTrace()).c_str());
}

// Mac 84ad0715 DataCoreProfiles.swift:257-266: a deletion the user started is
// prepared, and the native profile goes before the core's check (here: the
// check is not answered in the first run, and the profile is gone at the next).
// The core observes it again when the deletion goes on (DC
// local_profile_deletion.rs resume_profile, profile_checked): absent with the
// incarnation the deletion names finishes it (data_profile_absence.rs
// finish_profile_deletion_absence), the profile's row and pin leave the
// core, and another profile's Space, pin and bookmark stay. |made_again|:
// the basename named another physical profile in between (the record
// minted a new incarnation for it), so the proof is not the deletion's and
// the data stays. A Space of the deleted profile is not part of it: the
// client deletes no profile a Space uses.
void APreparedDeletionWhoseProfileWent(const fs::path& root, bool made_again) {
  namespace host_v1 = phi_datacore::host_v1;
  RecordingCoreApi recording;
  const DataCoreImplementation implementation(&recording);
  implementation.SetProfiles(kFourProfiles);
  implementation.SetDeletion(true, kThreeProfiles);
  // The first observe_profile is the deletion's start, the second its
  // review, the third the check of the prepared deletion: an unreadable
  // list from there on leaves it prepared.
  implementation.SetProfilesFromObserve(
      [&recording] {
        return recording.EffectsOf(host_v1::Effect::kObserveProfile);
      },
      3, "");
  std::string kept_space;
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    ASSERT_TRUE(source->Pins()->SaveProfileNames({{"Profile 9", "Late"}}));
    ASSERT_FALSE(source->Pins()
                     ->CreatePin("Profile 9", "default-space",
                                 "http://127.0.0.1/late", "Late")
                     .empty());
    SpaceInfo space = NewSpace("Kept");
    space.profile_id = "Default";
    kept_space = source->CreateSpace(space, "");
    ASSERT_FALSE(kept_space.empty());
    ASSERT_FALSE(source->Pins()
                     ->CreatePin("Default", "default-space",
                                 "http://127.0.0.1/kept", "Kept")
                     .empty());
    ASSERT_FALSE(source->Bookmarks()
                     ->CreateBookmark("Default", "default-space", "",
                                      "http://127.0.0.1/mark", "Mark", nullptr)
                     .empty());
    testing::internal::CaptureStderr();
    EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Profile 9"));
    std::printf("[ RECORD   ] the first run: %s",
                testing::internal::GetCapturedStderr().c_str());
    EXPECT_TRUE(implementation.deleted().empty());
    EXPECT_EQ(3u, recording.EffectsOf(host_v1::Effect::kObserveProfile));
  }();
  implementation.Settle();
  if (made_again) {
    // The framework made "Profile 9" again and the record saw it.
    fs::remove_all(root / "Profile 9");
    fs::create_directories(root / "Profile 9");
    data_core::ProfileRecord::Options options;
    options.path =
        (root / "Phi" / data_core::ProfileRecord::kFileName).string();
    options.profiles_dir = root.string();
    data_core::ProfileRecord record(options);
    const std::optional<std::string> before = record.Latest("Profile 9");
    ASSERT_TRUE(before.has_value());
    const std::optional<std::string> now = record.Incarnation("Profile 9");
    ASSERT_TRUE(now.has_value());
    ASSERT_NE(before, now);
  }
  // The native profile is gone at the next start.
  implementation.SetProfilesFromObserve(nullptr, 0, "");
  implementation.SetProfiles(kThreeProfiles);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    testing::internal::CaptureStderr();
    const ProfileDeletion result = source->DeleteProfile("Profile 9");
    std::printf("[ RECORD   ] the deletion goes on: %s",
                testing::internal::GetCapturedStderr().c_str());
    EXPECT_TRUE(implementation.deleted().empty());
    const std::vector<std::string> profiles = recording.LastProfiles();
    const std::vector<std::string> pin_profiles = recording.LastPinProfiles();
    const bool row = std::find(profiles.begin(), profiles.end(),
                               "Profile 9 0") != profiles.end();
    const bool pin = std::find(pin_profiles.begin(), pin_profiles.end(),
                               "Profile 9") != pin_profiles.end();
    std::printf("[ RECORD   ] profiles: %s; pins of: %s\n",
                Joined(profiles).c_str(), Joined(pin_profiles).c_str());
    if (made_again) {
      EXPECT_EQ(ProfileDeletion::kFailed, result);
      EXPECT_TRUE(row);
      EXPECT_TRUE(pin);
    } else {
      EXPECT_EQ(ProfileDeletion::kDeleted, result);
      EXPECT_FALSE(row);
      EXPECT_FALSE(pin);
      for (const std::string& profile : profiles) {
        EXPECT_NE(0u, profile.rfind("Profile 9 ", 0)) << profile;
      }
    }
    // Another profile's data is untouched.
    std::vector<std::string> spaces;
    for (const SpaceInfo& info : source->LoadSpaces()) {
      spaces.push_back(info.id);
    }
    EXPECT_EQ((std::vector<std::string>{"default-space", kept_space}), spaces);
    EXPECT_EQ(1u, source->Pins()->Pins("Default", "default-space").size());
    EXPECT_EQ(1u,
              source->Bookmarks()->Nodes("Default", "default-space").size());
  }();
  implementation.Settle();
}

TEST_F(DataCoreSourceTest, APreparedDeletionFinishesWhenTheProfileWent) {
  APreparedDeletionWhoseProfileWent(root_, false);
}

TEST_F(DataCoreSourceTest, APreparedDeletionOfAProfileMadeAgainKeepsTheData) {
  APreparedDeletionWhoseProfileWent(root_, true);
}

// The follow and the deletion wait on the UI thread for good;
// their times on the real core, measured (median and worst of 20 each).
TEST_F(DataCoreSourceTest, TheProfileWriteTimesAreMeasured) {
  constexpr int kTimes = 20;
  std::string many = R"([{"id":"Default","name":"Person 1","loaded":true})";
  for (int i = 0; i < kTimes; ++i) {
    many += R"(,{"id":"P)" + std::to_string(i) + R"(","name":"N","loaded":0})";
  }
  const std::string all = many + "]";
  const DataCoreImplementation implementation;
  implementation.SetProfiles(all);
  [&] {
    std::unique_ptr<SpaceSource> source =
        implementation.Open(root_.string(), "");
    std::vector<double> follows;
    std::vector<double> deletions;
    const auto timed = [](std::vector<double>* into,
                          const std::function<void()>& call) {
      const auto start = std::chrono::steady_clock::now();
      call();
      into->push_back(std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - start)
                          .count());
    };
    const std::string late =
        many + R"(,{"id":"Late","name":"L","loaded":false}])";
    for (int i = 0; i < kTimes; ++i) {
      implementation.SetProfiles(i % 2 == 0 ? late : all);
      timed(&follows, [&] { source->FollowNativeProfiles(); });
    }
    implementation.SetProfiles(all);
    source->FollowNativeProfiles();
    std::string left = all;
    for (int i = 0; i < kTimes; ++i) {
      const std::string id = "P" + std::to_string(i);
      // The framework's list without |id| once it was asked to delete it.
      const std::string entry =
          R"(,{"id":")" + id + R"(","name":"N","loaded":0})";
      left.erase(left.find(entry), entry.size());
      implementation.SetDeletion(true, left);
      ProfileDeletion result = ProfileDeletion::kNotHandled;
      timed(&deletions, [&] { result = source->DeleteProfile(id); });
      ASSERT_EQ(ProfileDeletion::kDeleted, result) << id;
      implementation.SetProfiles(left);
    }
    const auto report = [](const char* kind, std::vector<double> times) {
      std::sort(times.begin(), times.end());
      std::printf(
          "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
          "(%zu calls)\n",
          kind, (times[times.size() / 2 - 1] + times[times.size() / 2]) / 2,
          times.back(), times.size());
    };
    report("FollowNativeProfiles", follows);
    report("DeleteProfile", deletions);
  }();
  implementation.Settle();
}

// --- DeleteSpace on the real core ---

// The shell as a test sets it: what it answers when the core's hide_space
// asks whether it still holds a Space, and what SPACES listed then.
class SettableShell final : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& /*change*/) override {}
  SpaceHold Holds(const std::string& space_id) const override {
    asked.push_back(space_id);
    return hold;
  }
  SpaceHold hold = SpaceHold::kNone;
  mutable std::vector<std::string> asked;
};

std::string SeedOne(SpaceSource& source, const std::string& name) {
  SpaceInfo space = NewSpace(name, "");
  space.profile_id = "Default";
  return source.CreateSpace(space, "");
}

// NOT_HIDDEN: "The windows stay. Nothing is deleted, and the operation is
// finished" (phi_host.proto SpaceHidden); a later deletion, with a new
// operation, deletes it.
TEST_F(DataCoreSourceTest, ASpaceTheShellHoldsIsNotDeletedUntilItLetsGo) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  SettableShell shell;
  source->SetObserver(&shell);
  const std::string id = SeedOne(*source, "Held");
  ASSERT_FALSE(id.empty());
  shell.hold = SpaceHold::kHeld;
  testing::internal::CaptureStderr();
  EXPECT_FALSE(source->DeleteSpace(id, ""));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (NOT_DELETED)\n"))
      << log;
  EXPECT_EQ((std::vector<std::string>{id}), shell.asked);
  ASSERT_EQ(2u, source->LoadSpaces().size());
  EXPECT_TRUE(source->UpdateSpace(id, "Still here", std::nullopt));
  shell.hold = SpaceHold::kNone;
  EXPECT_TRUE(source->DeleteSpace(id, ""));
  ASSERT_EQ(1u, source->LoadSpaces().size());
  source->SetObserver(nullptr);
}

// UNKNOWN: the deletion stays open and fences the Space (DC
// data_local_space_deletion.rs writable): it is still listed, a rename is
// refused; the same operation, sent again after a restart,
// is looked up (hide_space with lookup) and deletes it.
TEST_F(DataCoreSourceTest, AnOpenDeletionFencesTheSpaceUntilItIsResolved) {
  std::string id;
  {
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
    SettableShell shell;
    source->SetObserver(&shell);
    id = SeedOne(*source, "Open");
    ASSERT_FALSE(id.empty());
    shell.hold = SpaceHold::kUnknown;
    testing::internal::CaptureStderr();
    EXPECT_FALSE(source->DeleteSpace(id, ""));
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_NE(std::string::npos,
              log.find("DeleteSpace was not written (UNKNOWN)\n"))
        << log;
    // What SPACES lists while the deletion is open (the proto does not
    // say).
    std::printf("[ OBSERVE  ] SPACES during an open deletion: %zu Spaces\n",
                source->LoadSpaces().size());
    ASSERT_EQ(2u, source->LoadSpaces().size());
    EXPECT_FALSE(source->UpdateSpace(id, "Renamed", std::nullopt));
    source->SetObserver(nullptr);
  }
  kDataCore.Settle();
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  SettableShell shell;
  source->SetObserver(&shell);
  ASSERT_EQ(2u, source->LoadSpaces().size());
  EXPECT_TRUE(source->DeleteSpace(id, ""));
  EXPECT_EQ((std::vector<std::string>{id}), shell.asked);
  ASSERT_EQ(1u, source->LoadSpaces().size());
  source->SetObserver(nullptr);
}

// The wait of a deletion on the real core, both
// effects included (median and worst of 20; nothing asserted on them).
TEST_F(DataCoreSourceTest, TheDeleteTimesAreMeasured) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  constexpr int kDeletes = 20;
  std::vector<std::string> ids;
  for (int i = 0; i < kDeletes; ++i) {
    ids.push_back(SeedOne(*source, "D" + std::to_string(i)));
    ASSERT_FALSE(ids.back().empty());
  }
  std::vector<double> times;
  for (const std::string& id : ids) {
    const auto start = std::chrono::steady_clock::now();
    ASSERT_TRUE(source->DeleteSpace(id, ""));
    times.push_back(std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count());
  }
  std::sort(times.begin(), times.end());
  std::printf(
      "[ MEASURE  ] data core DeleteSpace: median %.2f ms, worst %.2f ms "
      "(%zu deletions)\n",
      (times[times.size() / 2 - 1] + times[times.size() / 2]) / 2, times.back(),
      times.size());
  EXPECT_EQ(1u, source->LoadSpaces().size());
}

// A Space deleted on this device is kept hidden for a while
// (data_local_space_deletion.rs UPDATE spaces SET visibility=1) without any
// Pin row, so it holds no change of scope back (data_pin_scope.rs
// HIDDEN_SPACE_WITH_PINS): the scope changes both ways and the pins of the
// other Spaces go with it. Before the deletion the Space held its own copy of
// the pin, and its backup row after the change to Profile.
TEST_F(DataCoreSourceTest, AScopeChangeAfterADeletedSpaceGoesThrough) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  const std::string deleted = SeedOne(*source, "Deleted");
  ASSERT_FALSE(deleted.empty());
  PinStore* pins = source->Pins();
  ASSERT_EQ(PinnedTabScope::kProfile, pins->Scope());
  ASSERT_FALSE(
      pins->CreatePin("Default", "default-space", "https://a/", "A").empty());
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kSpace, "Default", ""));
  ASSERT_EQ(1u, pins->Pins("Default", deleted).size());
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", ""));
  ASSERT_TRUE(source->DeleteSpace(deleted, ""));

  for (const PinnedTabScope scope :
       {PinnedTabScope::kApp, PinnedTabScope::kSpace}) {
    EXPECT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(scope, "Default", ""));
    EXPECT_EQ(scope, pins->Scope());
    const std::vector<PinRecord> kept = pins->Pins("Default", "default-space");
    ASSERT_EQ(1u, kept.size());
    EXPECT_EQ("https://a/", kept[0].url);
  }
}

// --- Rule writes on the real core ---

// What Save compares a touched row with is the client core's
// normal form (url_rule_editing.h NormalizedRuleValue, used by
// ComputeUrlRuleEditSet and the agent's StoredHost); the core normalises
// with its own code (DC crates/phi-core/src/normalize.rs). Each pair is
// written alone and read back; any difference fails (never a loosened
// expectation). The table goes to the output.
TEST_F(DataCoreSourceTest, TheCoreStoresARuleInTheClientsNormalForm) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  UrlRuleStore* rules = source->UrlRules();
  const std::vector<EncodedRuleValue> cases = {
      {" GitHub.com. ", std::nullopt},
      {"*.Example.COM", std::nullopt},
      {"*Foo*", std::nullopt},
      // An E with acute accent and two Greek capitals: Unicode upper case.
      {"\xc3\x89"
       "COLE.fr",
       std::nullopt},
      {"\xce\x91\xce\x92.gr", std::nullopt},
      {"xn--bcher-kva.de", std::nullopt},
      {"localhost", std::optional<std::string>("docs/")},
      {"localhost", std::optional<std::string>("/a%20b")},
      {"localhost", std::optional<std::string>("/a b")},
      {"localhost", std::optional<std::string>("/")},
      {"localhost", std::optional<std::string>(" /x/ ")},
  };
  for (const EncodedRuleValue& given : cases) {
    SCOPED_TRACE(given.host + " " + given.path_prefix.value_or("(none)"));
    UrlRuleEdit edit;
    edit.space_id = "default-space";
    edit.host = given.host;
    edit.path_prefix = given.path_prefix;
    std::vector<std::string> old;
    for (const UrlRule& rule : rules->Rules()) {
      old.push_back(rule.id);
    }
    ASSERT_TRUE(rules->ApplyEdits({edit}, old));
    const std::vector<UrlRule> read = rules->Rules();
    ASSERT_EQ(1u, read.size());
    const EncodedRuleValue stored{read[0].host, read[0].path_prefix};
    const EncodedRuleValue client = NormalizedRuleValue(given);
    std::printf(
        "[ OBSERVE  ] rule [%s] [%s] -> core [%s] [%s], client [%s] "
        "[%s]\n",
        given.host.c_str(), given.path_prefix.value_or("-").c_str(),
        stored.host.c_str(), stored.path_prefix.value_or("-").c_str(),
        client.host.c_str(), client.path_prefix.value_or("-").c_str());
    EXPECT_EQ(client, stored);
  }
}

// An editor Save and an agent verb pay the write's wait. Median and
// worst of 20 creates and 20 edits, the UI thread's whole call; the
// numbers go to the test's output, nothing is asserted about them.
TEST_F(DataCoreSourceTest, TheRuleWriteTimesAreMeasured) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  UrlRuleStore* rules = source->UrlRules();
  constexpr int kWrites = 20;
  std::vector<double> creates;
  std::vector<double> edits;
  const auto timed = [](std::vector<double>* into,
                        const std::function<bool()>& call) {
    const auto start = std::chrono::steady_clock::now();
    const bool done = call();
    into->push_back(std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count());
    return done;
  };
  for (int i = 0; i < kWrites; ++i) {
    UrlRuleEdit edit;
    edit.space_id = "default-space";
    edit.host = "h" + std::to_string(i) + ".localhost";
    ASSERT_TRUE(timed(&creates, [&] { return rules->ApplyEdits({edit}, {}); }));
  }
  const std::vector<UrlRule> made = rules->Rules();
  ASSERT_EQ(static_cast<size_t>(kWrites), made.size());
  for (const UrlRule& rule : made) {
    UrlRuleEdit edit;
    edit.id = rule.id;
    edit.space_id = rule.space_id;
    edit.host = "e-" + rule.host;
    ASSERT_TRUE(timed(&edits, [&] { return rules->ApplyEdits({edit}, {}); }));
  }
  const auto report = [](const char* kind, std::vector<double> times) {
    std::sort(times.begin(), times.end());
    std::printf(
        "[ MEASURE  ] data core %s: median %.2f ms, worst %.2f ms "
        "(%zu writes)\n",
        kind, (times[times.size() / 2 - 1] + times[times.size() / 2]) / 2,
        times.back(), times.size());
  };
  report("ApplyEdits create", creates);
  report("ApplyEdits edit", edits);
  EXPECT_EQ(static_cast<size_t>(kWrites), rules->Rules().size());
}

// --- A change of scope with units of three and four (Mac
// handlePinnedTabsChanged, BrowserState.swift:1097-1142) ---

std::vector<PinStore::PinPane> PanesOf(const char* prefix, int count) {
  std::vector<PinStore::PinPane> list;
  for (int i = 0; i < count; ++i) {
    const std::string name = prefix + std::to_string(i);
    list.push_back({"http://127.0.0.1/" + name, name});
  }
  return list;
}

// What one Space instance saw before a change: its records and their
// variants.
struct SeenBefore {
  std::string profile;
  std::string space;
  std::vector<PinRecord> records;
  std::vector<PinVariant> variants;
};

SeenBefore See(PinStore* pins,
               const std::string& profile,
               const std::string& space) {
  return {profile, space, pins->Pins(profile, space),
          pins->Variants(profile, space)};
}

// The old guid -> new guid a change gives what |seen| saw, as the
// controller works it out (linux_shell_pin_scope.cc).
std::map<std::string, std::string> PairsAfter(PinStore* pins,
                                              const SeenBefore& seen) {
  return PairAfterScopeChange(seen.variants,
                              pins->Variants(seen.profile, seen.space),
                              pins->ScopeIdChanges(seen.profile, seen.space));
}

// Every record |seen| saw has a copy, every unit's members pair with the
// members of ONE unit, in pane order, with the same layout, and a pin alone
// with a pin alone.
void ExpectEachPairsWithItsOwn(PinStore* pins, const SeenBefore& seen) {
  SCOPED_TRACE(seen.space);
  const std::map<std::string, std::string> pairs = PairsAfter(pins, seen);
  const std::vector<PinRecord> after = pins->Pins(seen.profile, seen.space);
  const auto listed = [&after](const std::string& guid) -> const PinRecord* {
    for (const PinRecord& record : after) {
      if (record.guid == guid) {
        return &record;
      }
    }
    return nullptr;
  };
  for (const PinRecord& record : seen.records) {
    const auto pair = pairs.find(record.guid);
    ASSERT_NE(pair, pairs.end()) << record.url;
    const PinRecord* copy = listed(pair->second);
    ASSERT_NE(nullptr, copy) << record.url;
    EXPECT_EQ(record.url, copy->url);
    std::vector<std::string> members;
    for (const std::string& member : record.unit) {
      const auto paired = pairs.find(member);
      members.push_back(paired == pairs.end() ? "-" : paired->second);
    }
    EXPECT_EQ(members, copy->unit) << record.url;
    EXPECT_EQ(record.layout, copy->layout) << record.url;
  }
}

// A unit of three and one of four, and a pin alone, through every change
// the settings offer and back: in each Space each record pairs with its
// copy, each unit stays one unit with its layout.
TEST_F(DataCoreSourceTest, UnitsOfThreeAndFourPairWithTheirCopiesBothWays) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  SpaceInfo named = NewSpace("Named");
  named.profile_id = "Default";
  const std::string space = source->CreateSpace(named, "");
  ASSERT_FALSE(space.empty());
  PinStore* pins = source->Pins();
  ASSERT_FALSE(
      pins->CreatePin("Default", "default-space", "http://127.0.0.1/s", "S")
          .empty());
  ASSERT_EQ(3u, pins->CreatePinUnit("Default", "default-space", PanesOf("t", 3),
                                    "horizontal", std::nullopt)
                    .size());
  ASSERT_EQ(4u, pins->CreatePinUnit("Default", "default-space", PanesOf("f", 4),
                                    "vertical", std::nullopt)
                    .size());
  for (const PinnedTabScope scope :
       {PinnedTabScope::kSpace, PinnedTabScope::kProfile, PinnedTabScope::kApp,
        PinnedTabScope::kProfile, PinnedTabScope::kSpace, PinnedTabScope::kApp,
        PinnedTabScope::kSpace}) {
    SCOPED_TRACE(static_cast<int>(scope));
    const SeenBefore home = See(pins, "Default", "default-space");
    const SeenBefore other = See(pins, "Default", space);
    ASSERT_EQ(8u, home.records.size());
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(scope, "Default", "default-space"));
    ExpectEachPairsWithItsOwn(pins, home);
    ExpectEachPairsWithItsOwn(pins, other);
  }
  // After the last change (to Space) each Space still has the pin alone,
  // ONE unit of three and ONE of four, with their layouts.
  for (const std::string& in : {std::string("default-space"), space}) {
    SCOPED_TRACE(in);
    const std::vector<PinRecord> last = pins->Pins("Default", in);
    ASSERT_EQ(8u, last.size());
    EXPECT_TRUE(last[0].unit.empty());
    EXPECT_EQ(
        std::vector<std::string>({last[1].guid, last[2].guid, last[3].guid}),
        last[1].unit);
    EXPECT_EQ("horizontal", last[1].layout);
    EXPECT_EQ(std::vector<std::string>(
                  {last[4].guid, last[5].guid, last[6].guid, last[7].guid}),
              last[4].unit);
    EXPECT_EQ("vertical", last[4].layout);
  }
}

// A member of a unit and a pin alone of ONE lineage and one page: a unit of
// three narrowed into two Spaces, and in one of them its copy closed pane by
// pane down to its first pin alone. A widening keeps the unit and the pin
// apart (their units differ); their variants are equal for Linux (a member
// of three carries no partner), so only the core's map tells them apart.
TEST_F(DataCoreSourceTest, AUnitMemberAndAPinAloneOfOneLineageKeepTheirOwn) {
  for (const bool named_preferred : {false, true}) {
    SCOPED_TRACE(named_preferred);
    const fs::path root = root_ / (named_preferred ? "named" : "home");
    fs::create_directories(root);
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    SpaceInfo named = NewSpace("Named");
    named.profile_id = "Default";
    const std::string space = source->CreateSpace(named, "");
    PinStore* pins = source->Pins();
    ASSERT_EQ(3u, pins->CreatePinUnit("Default", "default-space",
                                      PanesOf("t", 3), "vertical", std::nullopt)
                      .size());
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kSpace, "Default", space));
    const std::vector<PinRecord> in_named = pins->Pins("Default", space);
    ASSERT_EQ(3u, in_named.size());
    ASSERT_TRUE(pins->RemovePin(in_named[2].guid, "Default", space));
    ASSERT_TRUE(pins->RemovePin(in_named[1].guid, "Default", space));
    const SeenBefore home = See(pins, "Default", "default-space");
    const SeenBefore other = See(pins, "Default", space);
    ASSERT_EQ(1u, other.records.size());
    ASSERT_TRUE(other.records[0].unit.empty());
    ASSERT_EQ(home.variants[0].lineage, other.variants[0].lineage);
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kProfile, "Default",
                                named_preferred ? space : "default-space"));
    ASSERT_EQ(4u, pins->Pins("Default", space).size());
    ExpectEachPairsWithItsOwn(pins, home);
    ExpectEachPairsWithItsOwn(pins, other);
    source.reset();
    kDataCore.Settle();
  }
}

// Under Space scope a unit of three in the default Space and, in another,
// a pin alone of the unit's first page: a widening keeps them apart
// (phi_host.proto OwnerPinIdChanges), and each pairs with its own.
TEST_F(DataCoreSourceTest, AUnitAndAPinAloneOfOnePageKeepTheirOwnCopies) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  SpaceInfo named = NewSpace("Named");
  named.profile_id = "Default";
  const std::string space = source->CreateSpace(named, "");
  PinStore* pins = source->Pins();
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kSpace, "Default", space));
  ASSERT_EQ(3u, pins->CreatePinUnit("Default", "default-space", PanesOf("t", 3),
                                    "vertical", std::nullopt)
                    .size());
  ASSERT_FALSE(
      pins->CreatePin("Default", space, "http://127.0.0.1/t0", "t0").empty());
  const SeenBefore home = See(pins, "Default", "default-space");
  const SeenBefore other = See(pins, "Default", space);
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", space));
  EXPECT_EQ(4u, pins->Pins("Default", space).size());
  ExpectEachPairsWithItsOwn(pins, home);
  ExpectEachPairsWithItsOwn(pins, other);
}

// Two Spaces' units equal in members and layout merge in a widening
// ("several old IDs map to one new ID"): both old sets pair with the one
// copy.
TEST_F(DataCoreSourceTest, TwoEqualUnitsMergeAndBothPairWithTheOneCopy) {
  std::unique_ptr<SpaceSource> source = kDataCore.Open(root_.string(), "");
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  SpaceInfo named = NewSpace("Named");
  named.profile_id = "Default";
  const std::string space = source->CreateSpace(named, "");
  PinStore* pins = source->Pins();
  ASSERT_EQ(4u, pins->CreatePinUnit("Default", "default-space", PanesOf("f", 4),
                                    "vertical", std::nullopt)
                    .size());
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kSpace, "Default", space));
  const SeenBefore home = See(pins, "Default", "default-space");
  const SeenBefore other = See(pins, "Default", space);
  ASSERT_EQ(4u, other.records.size());
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", space));
  ASSERT_EQ(4u, pins->Pins("Default", space).size());
  ExpectEachPairsWithItsOwn(pins, home);
  ExpectEachPairsWithItsOwn(pins, other);
  EXPECT_EQ(PairsAfter(pins, home).at(home.records[0].guid),
            PairsAfter(pins, other).at(other.records[0].guid));
}

// The copies of one unit of four kept apart: in one Space a pane was
// closed (a unit of three is left), so a widening keeps the four and the
// three apart. The first three members of both are copies of the same pins
// with the same pages: each Space's records still pair with their own
// unit.
TEST_F(DataCoreSourceTest, AUnitOfFourAndItsCopyOfThreeKeepTheirOwnCopies) {
  for (const bool named_preferred : {false, true}) {
    SCOPED_TRACE(named_preferred);
    const fs::path root = root_ / (named_preferred ? "named" : "home");
    fs::create_directories(root);
    std::unique_ptr<SpaceSource> source = kDataCore.Open(root.string(), "");
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    SpaceInfo named = NewSpace("Named");
    named.profile_id = "Default";
    const std::string space = source->CreateSpace(named, "");
    PinStore* pins = source->Pins();
    ASSERT_EQ(4u, pins->CreatePinUnit("Default", "default-space",
                                      PanesOf("f", 4), "vertical", std::nullopt)
                      .size());
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kSpace, "Default", space));
    const std::vector<PinRecord> in_named = pins->Pins("Default", space);
    ASSERT_EQ(4u, in_named.size());
    ASSERT_TRUE(pins->RemovePin(in_named[3].guid, "Default", space));
    const SeenBefore home = See(pins, "Default", "default-space");
    const SeenBefore other = See(pins, "Default", space);
    ASSERT_EQ(3u, other.records.size());
    ASSERT_EQ(3u, other.records[0].unit.size());
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kProfile, "Default",
                                named_preferred ? space : "default-space"));
    ASSERT_EQ(7u, pins->Pins("Default", space).size());
    ExpectEachPairsWithItsOwn(pins, home);
    ExpectEachPairsWithItsOwn(pins, other);
    source.reset();
    kDataCore.Settle();
  }
}

}  // namespace
}  // namespace phi_client
