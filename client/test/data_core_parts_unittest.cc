// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pure parts of the data core's mount in the client: the run-time
// switch in OpenCoreSpaceSource, the account's identity and directory, the
// answer to observe_profiles and the first rows of an empty account. The
// expectations come from the data core's schema (DC include/phi_host.proto) and
// Mac's defaults (phibrowser-mac Sources/Preferences/PhiPreferences.swift,
// Sources/Sync/Phi/SyncableSettings.swift), as cited at each test.

#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "client/auth_wiring.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/mount_request.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core_host.h"
#include "client/test/data_core_switch.h"
#include "datacore/codec/host_v1.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
namespace host_v1 = phi_datacore::host_v1;
using data_core::FirstRows;
using data_core::MakeControlDirectory;
using data_core::MountRequest;
using data_core::ProfileAnswer;
using host_v1::EditSetting;
using host_v1::NativeProfile;
using host_v1::NativeProfileList;
using host_v1::SettingKey;

// A source that only says it is the one the injected opener made.
class MarkerSource final : public SpaceSource {
 public:
  std::vector<SpaceInfo> LoadSpaces() override {
    SpaceInfo marker;
    marker.id = "marker";
    return {marker};
  }
  std::string LastActiveSpace() override { return ""; }
  void SaveLastActiveSpace(const std::string&) override {}
  std::string CreateSpace(const SpaceInfo&, const std::string&) override {
    return "";
  }
  bool UpdateSpace(const std::string&,
                   const std::optional<std::string>&,
                   const std::optional<std::string>&) override {
    return false;
  }
  bool SetSpaceTheme(const std::string&, const std::string&) override {
    return false;
  }
  bool DeleteSpace(const std::string&, const std::string&) override {
    return false;
  }
  bool ChangeSpaceProfile(const std::string&, const std::string&) override {
    return false;
  }
  std::string DefaultSpace() override { return ""; }
};

class DataCorePartsTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_data_core_parts_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string UserDataDir() const { return root_.string(); }

  // A host whose opener records the accounts it was asked for.
  DataCoreHost RecordingHost() {
    DataCoreHost host;
    host.open_for_testing = [this](const DataCoreAccount& account,
                                   const DataCoreHost&) {
      opened_.push_back(account);
      return std::make_unique<MarkerSource>();
    };
    return host;
  }

  // The names of the files (not directories) anywhere under |dir|.
  static std::set<std::string> FilesUnder(const fs::path& dir) {
    std::set<std::string> files;
    std::error_code error;
    for (const fs::directory_entry& entry :
         fs::recursive_directory_iterator(dir, error)) {
      if (entry.is_regular_file()) {
        files.insert(fs::relative(entry.path(), dir).string());
      }
    }
    return files;
  }

  fs::path root_;
  std::vector<DataCoreAccount> opened_;
};

// --- The start-up line's version ---

TEST_F(DataCorePartsTest, TheVersionLineReadsTheLockedVersionThroughTheKernel) {
  uint32_t major = 0;
  uint32_t minor = 0;
  ASSERT_TRUE(DataCoreAbiVersion(&major, &minor));
  EXPECT_EQ(static_cast<uint32_t>(PHI_DATACORE_ABI_MAJOR), major);
  EXPECT_EQ(static_cast<uint32_t>(PHI_DATACORE_ABI_MINOR), minor);
}

// --- The switch ---

// The data core is the default: only exactly "0" opens the old store.
TEST_F(DataCorePartsTest, OnlyExactlyZeroTurnsTheDataCoreOff) {
  EXPECT_FALSE(PhiDataCoreEnabled("0"));
  for (const char* on : {"", "1", "true", "00", " 0", "0 ", "no", "false"}) {
    EXPECT_TRUE(PhiDataCoreEnabled(on)) << on;
  }
  EXPECT_TRUE(PhiDataCoreEnabled(nullptr));
}

TEST_F(DataCorePartsTest, WithTheSwitchOffTheOldStoreOpensAsBefore) {
  const DataCoreSwitch off("0");
  const DataCoreHost host = RecordingHost();
  std::unique_ptr<SpaceSource> source =
      OpenCoreSpaceSource(UserDataDir(), "", &host);
  EXPECT_TRUE(opened_.empty());
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  // The old store's own files, exactly as without a host.
  std::unique_ptr<SpaceSource> plain =
      OpenCoreSpaceSource(UserDataDir() + "-plain", "");
  const std::set<std::string> files = FilesUnder(root_);
  EXPECT_FALSE(files.empty());
  EXPECT_EQ(FilesUnder(UserDataDir() + "-plain"), files);
  fs::remove_all(UserDataDir() + "-plain");
}

TEST_F(DataCorePartsTest, WithoutTheSwitchTheDataCoreOpenerIsAsked) {
  const DataCoreSwitch unset(nullptr);
  const DataCoreHost host = RecordingHost();
  std::unique_ptr<SpaceSource> source =
      OpenCoreSpaceSource(UserDataDir(), "", &host);
  ASSERT_EQ(1u, opened_.size());
  ASSERT_NE(nullptr, source);
  EXPECT_EQ("marker", source->LoadSpaces()[0].id);
}

TEST_F(DataCorePartsTest, AnyOtherValueThanZeroOpensTheDataCore) {
  for (const char* value : {"", "true"}) {
    const DataCoreSwitch other(value);
    const DataCoreHost host = RecordingHost();
    std::unique_ptr<SpaceSource> source =
        OpenCoreSpaceSource(UserDataDir(), "", &host);
  }
  EXPECT_EQ(2u, opened_.size());
}

TEST_F(DataCorePartsTest, WithoutAHostTheSwitchChangesNothing) {
  // Callers that give no host keep the old store (the old store's own unit
  // tests, core_space_source_unittest.cc).
  const DataCoreSwitch unset(nullptr);
  std::unique_ptr<SpaceSource> source = OpenCoreSpaceSource(UserDataDir(), "");
  ASSERT_NE(nullptr, source);
  EXPECT_FALSE(FilesUnder(root_).empty());
}

TEST_F(DataCorePartsTest, WithTheSwitchOnTheDataCoreOpenerIsAsked) {
  const DataCoreSwitch on("1");
  const DataCoreHost host = RecordingHost();
  std::unique_ptr<SpaceSource> source =
      OpenCoreSpaceSource(UserDataDir(), "sub-1", &host);
  ASSERT_EQ(1u, opened_.size());
  ASSERT_NE(nullptr, source);
  EXPECT_EQ("marker", source->LoadSpaces()[0].id);
  // The account directory is made as for the old store (the tab archive
  // opens in its localDB/), but no old store file is written.
  const fs::path account = root_ / "Phi" / "users" / "sub-1";
  EXPECT_EQ(account.string(), opened_[0].account_dir);
  EXPECT_TRUE(fs::is_directory(account / "localDB"));
  EXPECT_TRUE(fs::is_directory(account / "defaults"));
  EXPECT_EQ(std::set<std::string>(), FilesUnder(root_));
}

// --- The identity and the directory ---

TEST_F(DataCorePartsTest, ASignedInAccountIsItsRawId) {
  const DataCoreSwitch on("1");
  const DataCoreHost host = RecordingHost();
  OpenCoreSpaceSource(UserDataDir(), "auth0|a/b", &host);
  ASSERT_EQ(1u, opened_.size());
  // The raw id is the storage id; the directory has the sanitised name
  // (phi_store_files.h AccountDirName: '|' and '/' become '_').
  EXPECT_EQ("auth0|a/b", opened_[0].storage_id);
  EXPECT_FALSE(opened_[0].guest);
  EXPECT_EQ((root_ / "Phi" / "users" / "auth0_a_b").string(),
            opened_[0].account_dir);
  // Linux's bookmark root title (phi_local_store.h kBookmarkRootTitle);
  // Mac's is the same text (LocalStore+Bookmark.swift:1822).
  EXPECT_EQ("Bookmarks", opened_[0].root_title);
}

TEST_F(DataCorePartsTest, TheGuestIdsAgree) {
  const DataCoreSwitch on("1");
  const DataCoreHost host = RecordingHost();
  OpenCoreSpaceSource(UserDataDir(), "", &host);
  OpenCoreSpaceSource(UserDataDir(), "default-account-id", &host);
  ASSERT_EQ(2u, opened_.size());
  for (const DataCoreAccount& account : opened_) {
    EXPECT_EQ("default-account-id", account.storage_id);
    EXPECT_TRUE(account.guest);
    EXPECT_EQ((root_ / "Phi" / "users" / "default-account-id").string(),
              account.account_dir);
  }
}

TEST_F(DataCorePartsTest, TheAccountDirectoryIsAbsolute) {
  const DataCoreSwitch on("1");
  const DataCoreHost host = RecordingHost();
  const fs::path here = fs::current_path();
  fs::current_path(root_);
  OpenCoreSpaceSource("relative", "", &host);
  fs::current_path(here);
  ASSERT_EQ(1u, opened_.size());
  EXPECT_TRUE(fs::path(opened_[0].account_dir).is_absolute());
  EXPECT_EQ(
      (root_ / "relative" / "Phi" / "users" / "default-account-id").string(),
      opened_[0].account_dir);
}

TEST_F(DataCorePartsTest, ADirectoryThatCannotBeMadeFallsBack) {
  const DataCoreSwitch on("1");
  const DataCoreHost host = RecordingHost();
  // A file where the Phi directory would go.
  {
    std::FILE* f = std::fopen((root_ / "Phi").c_str(), "w");
    std::fclose(f);
  }
  std::unique_ptr<SpaceSource> source =
      OpenCoreSpaceSource(UserDataDir(), "", &host);
  EXPECT_TRUE(opened_.empty());
  ASSERT_NE(nullptr, source);
  // No account directory is Mac's `refused`.
  EXPECT_EQ(StoreOpenFailure::kAccountDataRefused, source->OpenFailure());
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(1u, spaces.size());
  EXPECT_EQ("Default", spaces[0].name);
}

TEST_F(DataCorePartsTest, TheRequestOfASignedInAccount) {
  DataCoreAccount account;
  account.storage_id = "sub-1";
  account.account_dir = "/data/Phi/users/sub-1";
  const host_v1::OpenRequest request = MountRequest(account, "staging");
  EXPECT_EQ("staging", request.backend_identity);
  EXPECT_EQ("sub-1", request.account_storage_id);
  EXPECT_EQ("/data/Phi/users/sub-1/dataCore", request.control_directory);
  EXPECT_EQ("data.sqlite", request.data_file);
  // Every account starts empty; no migration, no sync request.
  EXPECT_TRUE(request.no_legacy_source);
  EXPECT_FALSE(request.migration);
  EXPECT_FALSE(request.start_over_requests);
}

TEST_F(DataCorePartsTest, TheGuestsBackendIsItsOwn) {
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = "/data/Phi/users/default-account-id";
  // Guest, whatever the build's tenant.
  const host_v1::OpenRequest request = MountRequest(account, "production");
  EXPECT_EQ("guest", request.backend_identity);
  EXPECT_EQ("default-account-id", request.account_storage_id);
}

TEST_F(DataCorePartsTest, TheCanaryLibrarySyncsAgainstStaging) {
  // The unit tests build the Canary channel (build-client.py): staging, as
  // ChannelAuthConfig, by Mac's rule (DataCoreImportCheckLiveInputs.swift:
  // 51-56).
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  EXPECT_STREQ("production", SyncBackendName());
#else
  EXPECT_STREQ("staging", SyncBackendName());
#endif
}

TEST_F(DataCorePartsTest, TheControlDirectoryIsMadePrivate) {
  const std::string directory = (root_ / "dataCore").string();
  ASSERT_TRUE(MakeControlDirectory(directory));
  struct stat info = {};
  ASSERT_EQ(0, stat(directory.c_str(), &info));
  EXPECT_TRUE(S_ISDIR(info.st_mode));
  EXPECT_EQ(0700u, info.st_mode & 0777);
  // There already: fine.
  EXPECT_TRUE(MakeControlDirectory(directory));
  // No parent, or a file in the way: refused.
  EXPECT_FALSE(MakeControlDirectory((root_ / "no" / "dataCore").string()));
  {
    std::FILE* f = std::fopen((root_ / "file").c_str(), "w");
    std::fclose(f);
  }
  EXPECT_FALSE(MakeControlDirectory((root_ / "file").string()));
}

// --- The answer to observe_profiles ---

std::vector<NativeProfile> ObservedOf(const NativeProfileList& answer) {
  const host_v1::NativeProfiles* observed =
      std::get_if<NativeProfileList::kObserved>(&answer.kind);
  return observed ? observed->profiles
                  : std::vector<NativeProfile>{{"?", "", false}};
}

TEST_F(DataCorePartsTest, TheFrameworksListIsAnsweredInItsOrder) {
  const NativeProfileList answer =
      ProfileAnswer(R"([{"id":"Profile 2","name":"Work","loaded":false},)"
                    R"({"name":"no id"},)"
                    R"({"id":"Default","name":"Person 1","loaded":true},)"
                    R"({"id":"Profile 3","name":""}])");
  EXPECT_EQ((std::vector<NativeProfile>{{"Profile 2", "Work", false},
                                        {"Default", "Person 1", false},
                                        {"Profile 3", "", false}}),
            ObservedOf(answer));
}

TEST_F(DataCorePartsTest, NoReadableListIsUnavailableNeverEmpty) {
  for (const char* json : {"", "[]", "not json", "{}", R"([{"name":"x"}])",
                           R"([{"id":""}])", "[1,2]"}) {
    EXPECT_EQ(NativeProfileList::kUnavailable, ProfileAnswer(json).kind.index())
        << json;
  }
}

// --- The first rows ---

// The preferences of |init| by key.
std::map<SettingKey, EditSetting> ByKey(
    const host_v1::InitializeAccount& init) {
  std::map<SettingKey, EditSetting> keys;
  for (const EditSetting& setting : init.preferences) {
    EXPECT_TRUE(keys.emplace(setting.key, setting).second)
        << "twice: " << static_cast<int>(setting.key);
  }
  return keys;
}

bool BooleanOf(const std::map<SettingKey, EditSetting>& keys, SettingKey key) {
  const auto it = keys.find(key);
  const bool* value =
      it == keys.end() ? nullptr
                       : std::get_if<EditSetting::kBoolean>(&it->second.value);
  EXPECT_NE(nullptr, value) << static_cast<int>(key);
  return value && *value;
}

std::string TextOf(const std::map<SettingKey, EditSetting>& keys,
                   SettingKey key) {
  const auto it = keys.find(key);
  const std::string* value =
      it == keys.end() ? nullptr
                       : std::get_if<EditSetting::kText>(&it->second.value);
  EXPECT_NE(nullptr, value) << static_cast<int>(key);
  return value ? *value : "";
}

int64_t IntegerOf(const std::map<SettingKey, EditSetting>& keys,
                  SettingKey key) {
  const auto it = keys.find(key);
  const int64_t* value =
      it == keys.end() ? nullptr
                       : std::get_if<EditSetting::kInteger>(&it->second.value);
  EXPECT_NE(nullptr, value) << static_cast<int>(key);
  return value ? *value : -1;
}

TEST_F(DataCorePartsTest, TheFirstRowsListTheProfilesTheOwnerAndTheRoot) {
  const std::vector<NativeProfile> profiles = {{"Default", "Person 1", false},
                                               {"Profile 1", "Work", false}};
  const host_v1::InitializeAccount init =
      FirstRows(profiles, "Bookmarks", DataCoreSettings());
  EXPECT_EQ(profiles, init.profiles);
  EXPECT_EQ("Default", init.owner);
  EXPECT_EQ("Bookmarks", init.root_title);
}

TEST_F(DataCorePartsTest, ElevenSettingsEachOnceButPinScopeAndDefaultRole) {
  const std::map<SettingKey, EditSetting> keys =
      ByKey(FirstRows({{"Default", "", false}}, "Bookmarks", {}));
  EXPECT_EQ(11u, keys.size());
  EXPECT_EQ(0u, keys.count(SettingKey::kPinScope));
  EXPECT_EQ(0u, keys.count(SettingKey::kDefaultSpaceRole));
  EXPECT_EQ(0u, keys.count(SettingKey::kUnspecified));
}

TEST_F(DataCorePartsTest, LinuxsStoredValuesAreSent) {
  DataCoreSettings settings;
  settings.open_new_tab_page_on_cmd_t = false;
  settings.always_show_url_path = true;
  settings.suppress_close_incognito_space_warning = true;
  settings.layout_mode = "balanced";
  settings.appearance = 2;
  settings.new_tabs_at_top = true;
  settings.auto_picture_in_picture_mode = "off";
  const std::map<SettingKey, EditSetting> keys =
      ByKey(FirstRows({{"Default", "", false}}, "Bookmarks", settings));
  EXPECT_FALSE(BooleanOf(keys, SettingKey::kOpenNewTabPageOnCmdT));
  EXPECT_TRUE(BooleanOf(keys, SettingKey::kAlwaysShowUrlPath));
  EXPECT_TRUE(BooleanOf(keys, SettingKey::kSuppressCloseIncognitoSpaceWarning));
  EXPECT_EQ("balanced", TextOf(keys, SettingKey::kLayoutMode));
  EXPECT_EQ(2, IntegerOf(keys, SettingKey::kAppearance));
  EXPECT_TRUE(BooleanOf(keys, SettingKey::kNewTabsAtTop));
  EXPECT_EQ("off", TextOf(keys, SettingKey::kAutoPictureInPictureMode));

  // And the other values of the same keys, so that no value is fixed.
  const std::map<SettingKey, EditSetting> defaults =
      ByKey(FirstRows({{"Default", "", false}}, "Bookmarks", {}));
  EXPECT_TRUE(BooleanOf(defaults, SettingKey::kOpenNewTabPageOnCmdT));
  EXPECT_FALSE(BooleanOf(defaults, SettingKey::kAlwaysShowUrlPath));
  EXPECT_FALSE(
      BooleanOf(defaults, SettingKey::kSuppressCloseIncognitoSpaceWarning));
  EXPECT_EQ("performance", TextOf(defaults, SettingKey::kLayoutMode));
  EXPECT_EQ(0, IntegerOf(defaults, SettingKey::kAppearance));
  EXPECT_FALSE(BooleanOf(defaults, SettingKey::kNewTabsAtTop));
  EXPECT_EQ("normal", TextOf(defaults, SettingKey::kAutoPictureInPictureMode));
}

TEST_F(DataCorePartsTest, MacsDefaultsWhereLinuxHasNoValue) {
  const std::map<SettingKey, EditSetting> keys =
      ByKey(FirstRows({{"Default", "", false}}, "Bookmarks", {}));
  // PhiPreferences.swift:200, :202, :972, :975.
  EXPECT_FALSE(BooleanOf(keys, SettingKey::kAlwaysShowBookmarkBar));
  EXPECT_TRUE(BooleanOf(keys, SettingKey::kShowBookmarkBarOnNewTabPage));
  EXPECT_EQ("default", TextOf(keys, SettingKey::kTheme));
  EXPECT_TRUE(BooleanOf(keys, SettingKey::kSelectionTint));
}

}  // namespace
}  // namespace phi_client
