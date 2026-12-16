// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The synced settings' mirror on the real data core: an account's store opened
// the way the client opens it (OpenCoreSpaceSource, the data core by default),
// a fake preference file, and the mirror between them. The UI thread is the
// test's; the mount's drains run when the test runs the fake shell host's
// posted tasks. The contract: Mac's mirror (phibrowser-mac 84ad0715,
// Sources/DataCore/DataCoreSyncedSettings.swift) and phi_host.proto
// EditSetting / SettingsSnapshot.

#include <unistd.h>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "client/access_controller.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core_host.h"
#include "client/synced_settings.h"
#include "client/test/data_core_switch.h"
#include "client/test/fake_access.h"
#include "client/test/fake_shell_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;

// The test's own bound on its pumping (a broken test ends).
constexpr int kMaxRounds = 200;

SpaceInfo BuiltIn() {
  SpaceInfo info;
  info.id = "default-space";
  info.name = "Default";
  info.color = "#3A6FF8";
  info.icon = "phi:phi-icon-view-grid-add";
  info.profile_id = "Default";
  return info;
}

// The real core, with the keys of every EditSetting the client submitted.
class EditRecordingApi final : public runtime::CoreApi {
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
    const std::optional<host_v1::Submission> decoded =
        host_v1::Decode<host_v1::Submission>(submission);
    const auto* execute =
        decoded ? std::get_if<host_v1::Submission::kExecute>(&decoded->work)
                : nullptr;
    if (execute && execute->command) {
      if (const auto* edit = std::get_if<host_v1::Command::kEditSetting>(
              &execute->command->kind)) {
        std::lock_guard<std::mutex> lock(mutex_);
        edited_.insert(static_cast<int>(edit->key));
      }
    }
    return real_.Submit(handle, submission, ticket);
  }
  runtime::CoreStatus CompleteEffect(uint64_t handle,
                                     std::string_view completion) override {
    return real_.CompleteEffect(handle, completion);
  }
  runtime::CoreStatus Poll(uint64_t handle,
                           uint32_t wait_ms,
                           std::string* out) override {
    return real_.Poll(handle, wait_ms, out);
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

  std::set<int> edited() {
    std::lock_guard<std::mutex> lock(mutex_);
    return edited_;
  }

 private:
  runtime::CoreApi& real_ = runtime::RealCoreApi();
  std::mutex mutex_;
  std::set<int> edited_;
};

class DataCoreSettingsTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_data_core_settings_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "Default");
  }
  void TearDown() override {
    mirror_.reset();
    source_.reset();
    Settle();
    fs::remove_all(root_);
  }

  // Opens |account_id| ("" the guest) with the file's values as the first
  // rows' capture, and the mirror following its settings.
  void Open(const std::string& account_id) {
    DataCoreHost host;
    host.user_data_dir = fs::absolute(root_).string();
    host.list_profiles_json = [] {
      return std::string(
          R"([{"id":"Default","name":"Person 1","loaded":true}])");
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      std::lock_guard<std::mutex> lock(shell_mutex_);
      return shell_.PostTaskFromAnyThread(task, context);
    };
    host.backend = "staging";
    host.settings.open_new_tab_page_on_cmd_t = std::get<bool>(
        ReadSyncedSetting(prefs_, SyncedSetting::kOpenNewTabPageOnCmdT));
    host.settings.layout_mode = std::get<std::string>(
        ReadSyncedSetting(prefs_, SyncedSetting::kLayoutMode));
    host.settings.appearance = std::get<int64_t>(
        ReadSyncedSetting(prefs_, SyncedSetting::kAppearance));
    host.settings.auto_picture_in_picture_mode = std::get<std::string>(
        ReadSyncedSetting(prefs_, SyncedSetting::kAutoPictureInPictureMode));
    host.open_for_testing = [this](const DataCoreAccount& account,
                                   const DataCoreHost& with) {
      directories_.push_back(account.account_dir + "/dataCore");
      return data_core::OpenDataCoreSpaceSourceOn(api_, registry_, account,
                                                  with, BuiltIn());
    };
    {
      const DataCoreSwitch unset(nullptr);
      source_ = OpenCoreSpaceSource(root_.string(), account_id, &host);
    }
    mirror_ = std::make_unique<SyncedSettingsMirror>(
        prefs_, [this] { ++applied_; },
        [this](std::function<void()> task) {
          posted_.push_back(std::move(task));
          return true;
        });
    mirror_->Follow(source_->Settings());
  }
  // Closes the account's store and waits until its mount is gone.
  void Close() {
    mirror_.reset();
    source_.reset();
    Settle();
  }
  void Settle() {
    for (const std::string& directory : directories_) {
      registry_.WaitForClosed(directory);
    }
    directories_.clear();
    RunShellTasks();
  }
  void RunShellTasks() {
    std::lock_guard<std::mutex> lock(shell_mutex_);
    shell_.RunAnyThreadTasks();
  }
  // Runs the mirror's posted tasks and the mount's drains until |done|.
  template <class Done>
  bool RunUntil(Done done) {
    for (int i = 0; i < kMaxRounds && !done(); ++i) {
      while (!posted_.empty()) {
        std::function<void()> task = std::move(posted_.front());
        posted_.pop_front();
        task();
      }
      RunShellTasks();
    }
    return done();
  }
  std::optional<SyncedValue> CoreValue(SyncedSetting key) {
    SyncedSettingsStore* store = source_ ? source_->Settings() : nullptr;
    const std::optional<SyncedRegisters> registers =
        store ? store->Registers() : std::nullopt;
    if (!registers || registers->count(key) == 0) {
      return std::nullopt;
    }
    return registers->at(key);
  }

  fs::path root_;
  FakePreferences prefs_;
  int applied_ = 0;
  std::deque<std::function<void()>> posted_;
  EditRecordingApi api_;
  data_core::MountRegistry registry_;
  std::mutex shell_mutex_;
  FakeShellHost shell_;
  std::vector<std::string> directories_;
  std::unique_ptr<SpaceSource> source_;
  std::unique_ptr<SyncedSettingsMirror> mirror_;
};

// A local write reaches the store's SETTINGS family (MAC send).
TEST_F(DataCoreSettingsTest, ALocalWriteReachesTheStore) {
  Open("account-r1");
  ASSERT_NE(source_->Settings(), nullptr);
  EXPECT_EQ(CoreValue(SyncedSetting::kAppearance), SyncedValue(int64_t{0}));
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  mirror_->RequestSend();
  EXPECT_TRUE(RunUntil([this] {
    return CoreValue(SyncedSetting::kAppearance) == SyncedValue(int64_t{2});
  }));
  EXPECT_EQ(applied_, 0);
}

// A change of the store the mirror did not make (standing in for
// another device) is written into the file and told once (MAC deliver).
TEST_F(DataCoreSettingsTest, AChangeOfTheStoreReachesTheFile) {
  Open("account-r2");
  ASSERT_NE(source_->Settings(), nullptr);
  RunUntil([] { return false; });
  EXPECT_EQ(source_->Settings()->Edit(SyncedSetting::kNewTabsAtTop,
                                      SyncedValue(true)),
            SyncedEditAnswer::kTaken);
  EXPECT_TRUE(RunUntil([this] { return prefs_.Setting(kNewTabsAtTop); }));
  EXPECT_EQ(applied_, 1);
}

// The four ordinary keys Linux lacks: never sent, never written into the
// file.
TEST_F(DataCoreSettingsTest, TheKeysLinuxLacksAreLeftAlone) {
  Open("account-r3");
  ASSERT_NE(source_->Settings(), nullptr);
  prefs_.SetSetting(kOpenNewTabPageOnCmdT, false);
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  prefs_.SetSetting(kSuppressCloseIncognitoSpaceWarning, true);
  prefs_.SetStringSetting(kLayoutMode, "performance");
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  prefs_.SetSetting(kNewTabsAtTop, true);
  prefs_.SetStringSetting(kAutoPictureInPictureMode, "off");
  mirror_->RequestSend();
  EXPECT_TRUE(RunUntil([this] {
    return CoreValue(SyncedSetting::kNewTabsAtTop) == SyncedValue(true) &&
           CoreValue(SyncedSetting::kAlwaysShowUrlPath) == SyncedValue(true);
  }));
  const std::set<int> seven = {1, 2, 5, 6, 7, 10, 13};
  EXPECT_EQ(api_.edited(), seven);
  for (const char* name :
       {"alwaysShowBookmarkBar", "showBookmarkBarOnNewTabPage",
        "PhiCurrentThemeId", "PhiSelectionTintEnabled"}) {
    EXPECT_EQ(prefs_.settings.count(name), 0u) << name;
    EXPECT_EQ(prefs_.strings.count(name), 0u) << name;
  }
}

// A restart: the first delivery of a store equal to the file writes
// nothing.
TEST_F(DataCoreSettingsTest, ARestartWithTheSameValuesWritesNothing) {
  Open("account-r4");
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  mirror_->RequestSend();
  ASSERT_TRUE(RunUntil([this] {
    return CoreValue(SyncedSetting::kAlwaysShowUrlPath) == SyncedValue(true);
  }));
  Close();
  prefs_.log.clear();
  applied_ = 0;
  Open("account-r4");
  RunUntil([] { return false; });
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_EQ(applied_, 0);
}

// The store's value stands at a mount; a file
// changed while the store was closed takes the store's value.
TEST_F(DataCoreSettingsTest, AtAMountTheStoresValueStands) {
  Open("account-r4b");
  Close();
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  Open("account-r4b");
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 0);
  EXPECT_EQ(applied_, 1);
}

// A new store's first rows carry the file's picture-in-picture mode, so a
// switch turned off stays off at the first delivery (Mac
// DataCoreSettings.capture).
TEST_F(DataCoreSettingsTest, ANewStoreTakesTheFilesPictureInPicture) {
  prefs_.SetStringSetting(kAutoPictureInPictureMode, "off");
  Open("account-r6");
  ASSERT_NE(source_->Settings(), nullptr);
  ASSERT_TRUE(RunUntil([this] {
    return CoreValue(SyncedSetting::kAutoPictureInPictureMode).has_value();
  }));
  EXPECT_EQ(CoreValue(SyncedSetting::kAutoPictureInPictureMode),
            SyncedValue(std::string("off")));
  EXPECT_EQ(prefs_.StringSetting(kAutoPictureInPictureMode), "off");
}

// The core keeps "parked" and the file takes it as it is.
TEST_F(DataCoreSettingsTest, ParkedInTheStoreReachesTheFile) {
  Open("account-r7");
  ASSERT_NE(source_->Settings(), nullptr);
  RunUntil([] { return false; });
  EXPECT_EQ(source_->Settings()->Edit(SyncedSetting::kAutoPictureInPictureMode,
                                      SyncedValue(std::string("parked"))),
            SyncedEditAnswer::kTaken);
  EXPECT_TRUE(RunUntil([this] {
    return prefs_.StringSetting(kAutoPictureInPictureMode) == "parked";
  }));
}

// The guest's store behaves as an account's.
TEST_F(DataCoreSettingsTest, TheGuestsStoreIsFollowedToo) {
  Open(std::string());
  ASSERT_NE(source_->Settings(), nullptr);
  prefs_.SetSetting(kSuppressCloseIncognitoSpaceWarning, true);
  mirror_->RequestSend();
  EXPECT_TRUE(RunUntil([this] {
    return CoreValue(SyncedSetting::kSuppressCloseIncognitoSpaceWarning) ==
           SyncedValue(true);
  }));
}

// The old store (PHI_LINUX_DATA_CORE=0) keeps no settings: the mirror
// follows nothing and the file stays device-wide.
TEST_F(DataCoreSettingsTest, TheOldStoreHasNoSettings) {
  std::unique_ptr<SpaceSource> old;
  {
    const DataCoreSwitch off("0");
    old = OpenCoreSpaceSource(root_.string(), "account-old", nullptr);
  }
  ASSERT_NE(old, nullptr);
  EXPECT_EQ(old->Settings(), nullptr);
}

}  // namespace
}  // namespace phi_client
