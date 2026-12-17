// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The access state wired into the delegate: the saved choices, the switch,
// the data account and the sequences, with real files in a temporary
// directory and fakes for the framework, the shell host and the sign-in.

#include <sys/stat.h>
#include <unistd.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include "client/auth_json.h"
#include "client/secret_store.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/access_state.h"
#include "client/account_avatar.h"
#include "client/agent_access_host.h"
#include "client/agent_channel.h"
#include "client/agent_page_theme.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/auth_codec.h"
#include "client/auth_session.h"
#include "client/auth_wiring.h"
#include "client/auto_archive.h"
#include "client/client_delegate.h"
#include "client/default_browser.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/fresh_sign_in_opener.h"
#include "client/http_client.h"
#include "client/layout_mode.h"
#include "client/link_opener.h"
#include "client/linux_shell_controller.h"
#include "client/onboarding_window.h"
#include "client/peek.h"
#include "client/phi_local_store.h"
#include "client/phi_version.h"
#include "client/settings_window.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core_host.h"
#include "client/store/global_preferences_file.h"
#include "client/store/tab_archive_store.h"
#include "client/store/telemetry_uploader.h"
#include "client/synced_settings.h"
#include "client/tab_state.h"
#include "client/telemetry_launch_events.h"
#include "client/test/data_core_switch.h"
#include "client/test/data_core_test_dir.h"
#include "client/test/fake_auth.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_content_blocking_backend.h"
#include "client/test/fake_downloads_source.h"
#include "client/test/fake_history_backend.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"
#include "third_party/sqlite/sqlite3.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
using phi_framework::ShellId;

phi_framework::PhiFramework* FakeFramework() {
  static int storage = 0;
  return reinterpret_cast<phi_framework::PhiFramework*>(&storage);
}

class FakePort : public FrameworkPort {
 public:
  void SetPeekPreferences(bool enabled, bool auto_enabled) override {
    log.push_back(std::string("peek=") + (enabled ? "1" : "0") + "," +
                  (auto_enabled ? "1" : "0"));
  }
  void SetAutoPeekSameSiteLinks(bool enabled) override {
    log.push_back(enabled ? "peek-same-site=1" : "peek-same-site=0");
  }
  void MarkSignOutSessionDiscard() override { log.push_back("mark-discard"); }
  void ConsumeSignOutSessionDiscard() override {
    log.push_back("consume-discard");
  }
  void SetMetricsReportingEnabled(bool enabled) override {
    log.push_back(enabled ? "metrics=1" : "metrics=0");
  }
  void CloseBrowserWindow(int64_t window_id) override {
    log.push_back("close-browser:" + std::to_string(window_id));
  }
  void SetNewTabOpensOmnibox(bool enabled) override {
    log.push_back(enabled ? "new-tab-omnibox=1" : "new-tab-omnibox=0");
  }
  void SetAppearance(int appearance) override {
    log.push_back("appearance=" + std::to_string(appearance));
  }
  void SetRestoreOnStartup(const std::string& profile, bool restore) override {
    log.push_back("restore-on-startup:" + profile + "=" +
                  (restore ? "1" : "0"));
  }
  bool FetchFeedbackSystemLogs(int64_t window_id, int request_id) override {
    log.push_back("feedback-logs:" + std::to_string(window_id) + ":" +
                  std::to_string(request_id));
    return fetch_feedback_logs;
  }
  bool fetch_feedback_logs = true;
  // A profile other than Default answers from `other`, once it is loaded:
  // until then the framework gives nothing and takes nothing
  // (phi_framework_api.h:973-989).
  struct OtherProfile {
    bool loaded = true;
    std::string engine = "google.com";
    std::string download_dir = "/home/u/Work";
  };
  std::map<std::string, OtherProfile> other;
  std::string ListSearchEnginesJson(const std::string& profile) override {
    log.push_back("engines:" + profile);
    if (profile == "Default") {
      return engines_json;
    }
    const OtherProfile& of = other[profile];
    if (!of.loaded) {
      return "[]";
    }
    const std::string google = of.engine == "google.com" ? "true" : "false";
    const std::string bing = of.engine == "bing.com" ? "true" : "false";
    return R"([{"keyword":"google.com","name":"Google","default":)" + google +
           R"(},{"keyword":"bing.com","name":"Bing","default":)" + bing + "}]";
  }
  bool SetDefaultSearchEngine(const std::string& profile,
                              const std::string& keyword) override {
    log.push_back("set-engine:" + profile + ":" + keyword);
    if (profile != "Default" && other[profile].loaded) {
      other[profile].engine = keyword;
      return true;
    }
    return set_engine_succeeds;
  }
  std::string DownloadDirectory(const std::string& profile) override {
    log.push_back("download-dir:" + profile);
    if (profile == "Default") {
      return download_dir;
    }
    return other[profile].loaded ? other[profile].download_dir : "";
  }
  bool SetDownloadDirectory(const std::string& profile,
                            const std::string& dir) override {
    log.push_back("set-download-dir:" + profile + ":" + dir);
    if (profile != "Default") {
      if (!other[profile].loaded) {
        return false;
      }
      other[profile].download_dir = dir;
      return true;
    }
    if (set_download_succeeds) {
      download_dir = dir;
    }
    return set_download_succeeds;
  }
  std::string download_dir = "/home/u/Downloads";
  bool set_download_succeeds = true;
  std::string engines_json =
      R"([{"keyword":"google.com","name":"Google","default":true}])";
  bool set_engine_succeeds = true;
  std::string ListProfilesJson() override {
    log.push_back("list-profiles");
    return profiles_json;
  }
  std::string profiles_json =
      R"([{"id":"Default","name":"Person 1","loaded":true}])";
  void CreateProfile(const std::string& name) override {
    log.push_back("create-profile:" + name);
  }
  void RenameProfile(const std::string& id, const std::string& name) override {
    log.push_back("rename-profile:" + id + ":" + name);
    if (!profiles_after_rename.empty()) {
      profiles_json = profiles_after_rename;  // The framework took the name.
    }
  }
  // What ListProfilesJson answers once RenameProfile has been called; empty:
  // the framework refuses and the list stays.
  std::string profiles_after_rename;
  void DeleteProfile(const std::string& id) override {
    log.push_back("delete-profile:" + id);
    if (!profiles_after_delete.empty()) {
      profiles_json = profiles_after_delete;  // The deletion took.
    }
  }
  // What ListProfilesJson answers once DeleteProfile has been called; empty:
  // the profile is still listed.
  std::string profiles_after_delete;
  uint64_t RequestIncognitoSpaceBrowser() override {
    log.push_back("request-incognito");
    return incognito_token;
  }
  uint64_t incognito_token = 41;
  std::vector<std::string> log;
};

class FakePresenter : public OnboardingPresenter {
 public:
  void Show(OnboardingPage page) override {
    shown.push_back(static_cast<int>(page));
    open = true;
  }
  void Close() override {
    ++closes;
    open = false;
  }
  void Raise() override { ++raises; }
  int raises = 0;
  std::vector<int> shown;
  int closes = 0;
  bool open = false;
};

class DelegateAccessTest : public testing::Test {
 protected:
  DelegateAccessTest() : shell_(&host_, &NoResource, 10, 11) {
    framework_.AnnounceThrough(&delegate_);
  }
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_delegate_access_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
    delegate_.EnableSpaces();
    delegate_.SetShell(&shell_);
    // The fake framework cannot answer the downloads reads a presented
    // window makes.
    shell_.SetDownloadsSource(&downloads_);
    delegate_.SetFrameworkPortForTest(&port_);
    delegate_.SetInstanceHostForTest(&instances_);
    delegate_.SetContentBlockingBackendForTest(&content_blocking_);
  }
  void TearDown() override {
    host_.RunTasks();
    // The delegate still holds its account's mount here: the wait closes it
    // too, and its later Release() reaches the core no more
    // (datacore/runtime/mount.h, BeginClose).
    RemoveDirOnceDataCoreMountsEnded(root_);
  }

  // The framework is ready and the first profile loads.
  void Start(const std::vector<std::string>& args = {"chrome"},
             bool presenter = true) {
    delegate_.EnableAccess(args);
    if (presenter) {
      delegate_.SetOnboardingPresenter(&presenter_);
    }
    delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate_.OnProfileLoaded("Default");
  }
  void SaveGuestChoice() {
    OpenGlobalPreferences(root_.string())->SetGuestModeEnabled(true);
  }
  // A saved session of `sub` whose onboarding is `phase`, as a restart finds
  // it: in the secret store and in the preferences.
  void SaveSession(const std::string& sub, int phase) {
    StoredSession session;
    session.refresh_token = "RT";
    session.user.sub = sub;
    secrets_.values["PhiAuth"] = EncodeStoredSession(session);
    OpenGlobalPreferences(root_.string())->SetLoginPhase(sub, phase);
  }
  std::string AccountDir(const std::string& dir_name) const {
    return (root_ / "Phi" / "users" / dir_name).string();
  }

  fs::path root_;
  FakeShellHost host_;
  FakeInstanceHost instances_;
  FakeContentBlockingBackend content_blocking_;
  LinuxShellController shell_;
  ClientDelegate delegate_;
  FrameworkDriver framework_{&shell_, &host_};
  FakePort port_;
  FakeDownloadsSource downloads_;  // No downloads.
  FakePresenter presenter_;
  FakeHttp http_;
  FakeSecrets secrets_;
};

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, FirstRunWithAPresenterOpensNoPhiWindow) {
  Start();
  EXPECT_EQ(0, host_.create_calls);
  EXPECT_EQ(std::vector<int>{static_cast<int>(OnboardingPage::kLogin)},
            presenter_.shown);
  EXPECT_FALSE(delegate_.access()->CanUseBrowser());
  // The guest account's store is open all the same (the data account is
  // chosen before any window).
  EXPECT_TRUE(fs::is_directory(AccountDir(kGuestDataAccountId)));
}
#endif  // !defined(PHI_OSS_BUILD)

#if defined(PHI_OSS_BUILD)
// A build without sign-in (Mac AppController.swift:1565-1567,
// PhiChromiumCoordinator.swift:2651-2653) opens a Phi window as a guest at
// the first run, shows no onboarding, writes no guest choice, and turns
// Chromium's metrics reporting off (Mac AppController.swift:156-162).
TEST_F(DelegateAccessTest, WithoutSignInAFirstRunOpensAPhiWindowAsAGuest) {
  Start();
  EXPECT_TRUE(presenter_.shown.empty());
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(delegate_.access()->CanUseBrowser());
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(fs::is_directory(AccountDir(kGuestDataAccountId)));
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
  EXPECT_EQ(1, std::count(port_.log.begin(), port_.log.end(), "metrics=0"));
  EXPECT_EQ(0, std::count(port_.log.begin(), port_.log.end(), "metrics=1"));
}

// What another build saved in the same user data directory is left as it
// is: a finished account's session is not used (its store is not opened)
// and not removed, and its phase and the guest choice are not written.
TEST_F(DelegateAccessTest, WithoutSignInASavedAccountIsLeftAlone) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  Start({"chrome", "--skip-onboarding"});
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(presenter_.shown.empty());
  EXPECT_FALSE(
      fs::exists(AccountDir(std::string(port::AccountDirName("auth0|abc")))));
  EXPECT_TRUE(fs::is_directory(AccountDir(kGuestDataAccountId)));
  EXPECT_EQ(1u, secrets_.values.count("PhiAuth"));
  const auto preferences = OpenGlobalPreferences(root_.string());
  EXPECT_EQ(kLoginPhaseDone, preferences->LoginPhase("auth0|abc"));
  EXPECT_FALSE(preferences->GuestModeEnabled());
}
#endif  // defined(PHI_OSS_BUILD)

// Explicit and automatic Peek are on and same-site Peek is off, Mac's
// defaults (phibrowser-mac PhiPreferences.swift:243-248: peekViewEnabled
// true, autoPeekViewEnabled true, autoPeekSameSiteLinksEnabled false).
TEST_F(DelegateAccessTest, PeekAndAutomaticPeekAreOnAndSameSitePeekOff) {
  Start();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,0"), 0);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=0"),
            1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=1"),
            0);
}

// Without the access state there are no stored settings: Mac's defaults
// are pushed, explicit and automatic Peek on (PhiPreferences.swift:243-246);
// same-site Peek keeps the framework's default, off (phi_framework_api.h:
// 2082-2090), so it is not pushed.
TEST_F(DelegateAccessTest, WithoutTheAccessStateBothPeekSwitchesArePushedOn) {
  delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,0"), 0);
  EXPECT_EQ(std::count_if(port_.log.begin(), port_.log.end(),
                          [](const std::string& entry) {
                            return entry.starts_with("peek-same-site");
                          }),
            0);
}

// The agent control channel starts when the framework is ready,
// on the user data directory, whatever the access state; the master switch
// is the two preferences keys together, pushed at start.
TEST_F(DelegateAccessTest, TheAgentChannelStartsAtFrameworkReady) {
  AgentChannel channel;
  delegate_.SetAgentChannel(&channel);
  Start();
  EXPECT_FALSE(channel.paths().socket.empty());
  EXPECT_TRUE(fs::exists(root_ / "CDPAgentSocket"));
  EXPECT_FALSE(channel.switch_on());
  channel.Stop();
  EXPECT_FALSE(fs::exists(root_ / "CDPAgentSocket"));
}

TEST_F(DelegateAccessTest, TheAgentSwitchNeedsBothKeys) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kCDPAgentAccessEnabled, true);
  {
    AgentChannel channel;
    ClientDelegate delegate;
    delegate.EnableSpaces();
    delegate.SetShell(&shell_);
    delegate.SetFrameworkPortForTest(&port_);
    delegate.SetInstanceHostForTest(&instances_);
    delegate.SetAgentChannel(&channel);
    delegate.EnableAccess({"chrome"});
    delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
    EXPECT_FALSE(channel.switch_on());
  }
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kDeveloperModeEnabled, true);
  AgentChannel channel;
  delegate_.SetAgentChannel(&channel);
  Start();
  EXPECT_TRUE(channel.switch_on());
}

TEST_F(DelegateAccessTest, WithoutAPresenterTheWindowOpensAsBefore) {
  Start({"chrome"}, /*presenter=*/false);
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(presenter_.shown.empty());
  // Nothing was written: the first run leaves no preferences file behind.
  EXPECT_FALSE(fs::exists(root_ / "Phi" / "PhiPreferences.json"));
}

#if defined(PHI_CLIENT_RELEASE_CHANNEL)
TEST_F(DelegateAccessTest, ReleaseHasNoSkipSwitch) {
  Start({"chrome", "--skip-onboarding"});
  EXPECT_EQ(Access::kLoginRequired, delegate_.access()->access());
  EXPECT_FALSE(presenter_.shown.empty());
}
#else
TEST_F(DelegateAccessTest, TheSkipSwitchOpensStraightIntoAPhiWindow) {
  Start({"chrome", "--skip-onboarding"});
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(presenter_.shown.empty());
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
}
#endif

// Session restore: the device's mark reaches the shell
// controller, and its first record write that lands sets it in the file.
TEST_F(DelegateAccessTest, TheRestoreMarkIsReadFromAndWrittenToTheFile) {
  SaveGuestChoice();
  Start();
  ASSERT_EQ(1, host_.create_calls);
  EXPECT_EQ(shell_.ColdStartPlan(), std::vector<int64_t>{});  // No mark.
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kRestoreRecordWritten));
  framework_.SessionRestoredBrowser(100, 0);
  EXPECT_TRUE(
      OpenGlobalPreferences(root_.string())->Setting(kRestoreRecordWritten));
}

TEST_F(DelegateAccessTest, WithTheMarkInTheFileAStartWithoutARecordIsNotArmed) {
  SaveGuestChoice();
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kRestoreRecordWritten, true);
  Start();
  ASSERT_EQ(1, host_.create_calls);
  EXPECT_EQ(shell_.ColdStartPlan(), std::nullopt);
}

// The settings window's Account page shows a guest as a guest, and a
// guest has nothing to sign out of (AccessController::SignOut).
TEST_F(DelegateAccessTest, TheSettingsWindowShowsAGuestAndCannotSignItOut) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  SaveGuestChoice();
  Start();
  settings.Open();
  shell_.OnShellPageReady(settings.shell());
  EXPECT_TRUE(JsonEq(R"("guest")", Member(host_.posts.back().json, "account")));
  shell_.OnShellPageMessage(settings.shell(),
                            R"({"v":1,"type":"set_sign_out"})");
  host_.RunTasks();
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  shell_.SetSettings(nullptr);
}

// The settings page's engines and new-tab choice reach the
// framework (ListSearchEnginesJson / SetDefaultSearchEngine for the profile
// of the window used last; SetNewTabOpensOmnibox) and the preferences file.
TEST_F(DelegateAccessTest, TheSettingsWindowsGeneralPaneReachesTheFramework) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  SaveGuestChoice();
  Start();
  settings.Open();
  shell_.OnShellPageReady(settings.shell());
  EXPECT_TRUE(JsonEq(R"([{"keyword":"google.com","name":"Google"}])",
                     Member(host_.posts.back().json, "engines")));
  EXPECT_TRUE(
      JsonEq(R"("google.com")", Member(host_.posts.back().json, "engine")));
  port_.log.clear();
  shell_.OnShellPageMessage(
      settings.shell(), R"({"v":1,"type":"set_engine","profile_id":"Default",)"
                        R"("text":"google.com"})");
  shell_.OnShellPageMessage(settings.shell(),
                            R"({"v":1,"type":"set_new_tab","text":"omnibox"})");
  host_.RunTasks();
  EXPECT_NE(std::find(port_.log.begin(), port_.log.end(),
                      "set-engine:Default:google.com"),
            port_.log.end());
  EXPECT_NE(std::find(port_.log.begin(), port_.log.end(), "new-tab-omnibox=1"),
            port_.log.end());
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kOpenNewTabPageOnCmdT));
  EXPECT_TRUE(
      JsonEq(R"("omnibox")", Member(host_.posts.back().json, "new_tab")));
  shell_.SetSettings(nullptr);
}

// The download folder is read and written through the
// shared interface for the profile of the window used last, and the dialog
// answer arrives by the shell's delegate call.
TEST_F(DelegateAccessTest, TheDownloadLocationReachesTheFramework) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  SaveGuestChoice();
  Start();
  settings.Open();
  shell_.OnShellPageReady(settings.shell());
  EXPECT_TRUE(JsonEq(R"("/home/u/Downloads")",
                     Member(host_.posts.back().json, "download_dir")));
  EXPECT_NE(
      std::find(port_.log.begin(), port_.log.end(), "download-dir:Default"),
      port_.log.end());
  shell_.OnShellPageMessage(
      settings.shell(),
      R"({"v":1,"type":"set_folder","profile_id":"Default"})");
  host_.RunTasks();
  ASSERT_EQ(host_.folder_asks.size(), 1u);
  EXPECT_EQ(host_.folder_asks[0].start_folder, "/home/u/Downloads");
  port_.log.clear();
  shell_.OnFolderChosen(settings.shell(), "/tmp/new");
  EXPECT_NE(std::find(port_.log.begin(), port_.log.end(),
                      "set-download-dir:Default:/tmp/new"),
            port_.log.end());
  EXPECT_TRUE(
      JsonEq(R"("/tmp/new")", Member(host_.posts.back().json, "download_dir")));
  shell_.SetSettings(nullptr);
}

// The one list of profiles, read from ListProfilesJson
// when a profile loads or is created, reaches the open settings window with
// the number of Spaces bound to each profile.
class ProfilesPaneTest : public DelegateAccessTest {
 protected:
  void SetUp() override {
    DelegateAccessTest::SetUp();
    delegate_.SetSettingsWindow(&settings_);
    shell_.SetSettings(&settings_);
    SaveGuestChoice();
    // The native profiles' directories, as a browser's user data directory
    // has them: the data core's deletion settles a profile by its
    // directory (ProfileRecord).
    fs::create_directories(root_ / "Default");
    fs::create_directories(root_ / "Profile 1");
  }
  void TearDown() override {
    shell_.SetSettings(nullptr);
    DelegateAccessTest::TearDown();
  }
  void OpenSettings() {
    settings_.Open();
    shell_.OnShellPageReady(settings_.shell());
  }
  // The last state the settings window was sent.
  std::string Last() const {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == settings_.shell()) {
        return host_.posts[i].json;
      }
    }
    return "";
  }
  // A message of the settings page.
  void Send(const std::string& json) {
    shell_.OnShellPageMessage(settings_.shell(), json.c_str());
    host_.RunTasks();
  }
  SettingsWindow settings_{&host_};
};

TEST_F(ProfilesPaneTest, TheStateListsTheFrameworksProfileWithItsSpaceCount) {
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":1}])",
                     Member(Last(), "profiles")))
      << Last();
}

// The settings window and the content blocking model, joined: what the page
// asks reaches the framework, and what the framework says reaches the page.
class ContentBlockingPaneTest : public ProfilesPaneTest {
 protected:
  using Calls = std::vector<FakeContentBlockingBackend::Call>;

  static std::string Ask(const std::string& type, const std::string& text) {
    return R"({"v":1,"type":"set_content_blocking_)" + type +
           R"(","profile_id":"Default","text":")" + text + "\"}";
  }
  // The framework's answer to the last request made of it.
  void Answer(const char* payload, bool success = true) {
    delegate_.OnContentBlockingReply(content_blocking_.next_id - 1, success,
                                     payload);
  }
  // The window open, with the list "easylist" known and not on disk.
  void OpenWithAList() {
    Start();
    OpenSettings();
    Answer(kMissing);
    content_blocking_.calls.clear();
  }
  // Member `key` of the one list of the last state.
  std::string ListMember(std::string_view key) const {
    return Member(Item(Member(Last(), "content_blocking"), "lists", "easylist"),
                  key);
  }

  static constexpr char kAddTyped[] =
      R"({"v":1,"type":"set_content_blocking_add","profile_id":"Default",)"
      R"("request":"r1","text":"Typed","rules":"||a^\n! b"})";
  static constexpr char kOneCustom[] =
      R"({"lists":[{"id":"custom-7","category":"custom",)"
      R"("name":"Typed","custom":true,"checked":true}]})";
  static constexpr char kMissing[] =
      R"({"status":"disabled","lists":[{"id":"easylist","category":"ads",)"
      R"("lastError":"http 500"}]})";
};

TEST_F(ContentBlockingPaneTest, TheStateFollowsWhatTheFrameworkSays) {
  Start();
  EXPECT_EQ(content_blocking_.calls, Calls());
  OpenSettings();
  EXPECT_EQ(content_blocking_.calls, (Calls{{"read", "Default"}}));
  EXPECT_EQ(Member(Last(), "content_blocking"), "(absent)") << Last();
  Answer(R"({"blockAds":true,"blockCookieBanners":true,"blockTrackers":true,)"
         R"("status":"no_lists","statusDetail":"why","generationId":3,)"
         R"("lists":[{"id":"custom-1","category":"custom","name":"Mine",)"
         R"("custom":true,"checked":true,"available":true,"downloading":true,)"
         R"("lastError":"late","sourceUrl":"http://127.0.0.1/l.txt",)"
         R"("homepage":"https://lists.example","license":"GPL",)"
         R"("downloadedBytes":5,"totalBytes":52428800,)"
         R"("fetchedAt":1765871999123}]})");
  EXPECT_TRUE(JsonEq(R"({"block_ads":true,"block_cookie_banners":true,)"
                     R"("block_trackers":true,"status":"no_lists",)"
                     R"("status_detail":"why","lists":[{"id":"custom-1",)"
                     R"("category":"custom","name":"Mine","custom":true,)"
                     R"("checked":true,"available":true,"downloading":true,)"
                     R"("last_error":"late",)"
                     R"("source_url":"http://127.0.0.1/l.txt",)"
                     R"("homepage":"https://lists.example","license":"GPL",)"
                     R"("downloaded_bytes":5,"total_bytes":52428800,)"
                     R"("fetched_at":1765871999123}]})",
                     Member(Last(), "content_blocking")))
      << Last();
  for (const char* status : {"active", "building", "degraded", "disabled"}) {
    delegate_.OnContentBlockingChanged("Default");
    Answer((std::string(R"({"status":")") + status + "\"}").c_str());
    EXPECT_TRUE(JsonEq(std::string("\"") + status + "\"",
                       Member(Member(Last(), "content_blocking"), "status")))
        << Last();
  }
}

TEST_F(ContentBlockingPaneTest, WhatThePageAsksReachesTheFramework) {
  OpenWithAList();
  Send(R"({"v":1,"type":"set_profile_show","profile_id":"Default"})");
  Answer(kMissing);
  Send(Ask("on", "ads"));
  Send(Ask("off", "cookie_banners"));
  Send(Ask("on", "trackers"));
  Send(Ask("list_on", "easylist"));
  Send(Ask("list_off", "easylist"));
  Send(Ask("download", "easylist"));
  EXPECT_EQ(content_blocking_.calls,
            (Calls{{"read", "Default"},
                   {"category", "Default", "ads", "on"},
                   {"category", "Default", "cookie banners", "off"},
                   {"category", "Default", "trackers", "on"},
                   {"list", "Default", "easylist", "on"},
                   {"list", "Default", "easylist", "off"},
                   {"download", "Default", R"(["easylist"])"}}));
  Answer("");  // The download ends with it.
  Answer(kMissing);
}

// The whole way of an added custom list: to the framework as the page sent
// it, and its answer under the page's token to the page.
TEST_F(ContentBlockingPaneTest, AnAddedListIsAnsweredUnderThePagesToken) {
  OpenWithAList();
  Send(kAddTyped);
  ASSERT_EQ(content_blocking_.calls,
            (Calls{{"add", "Default", "Typed", "", "||a^\n! b"}}));
  EXPECT_EQ(Member(Last(), "content_blocking_add"), "(absent)") << Last();
  Answer("custom-7");  // The new list's id is not the page's affair.
  EXPECT_TRUE(JsonEq(R"({"request":"r1","ok":true,"error":""})",
                     Member(Last(), "content_blocking_add")))
      << Last();
  // The state read after the answer brings the list, the answer still in it.
  EXPECT_EQ(content_blocking_.calls.back(),
            (FakeContentBlockingBackend::Call{"read", "Default"}));
  Answer(kOneCustom);
  EXPECT_TRUE(JsonEq(
      R"("Typed")",
      Member(Item(Member(Last(), "content_blocking"), "lists", "custom-7"),
             "name")))
      << Last();
  EXPECT_TRUE(JsonEq(R"({"request":"r1","ok":true,"error":""})",
                     Member(Last(), "content_blocking_add")))
      << Last();
  content_blocking_.calls.clear();
  Send(Ask("remove", "custom-7"));
  EXPECT_EQ(content_blocking_.calls,
            (Calls{{"remove", "Default", "custom-7"}}));
}

// The page hides the row it removed until the next state: a refusal, which
// changes nothing, must bring one too (Mac puts the row back,
// ContentBlockingSettings.swift:389-403).
TEST_F(ContentBlockingPaneTest, ARefusedRemoveSendsTheListAgain) {
  Start();
  OpenSettings();
  Answer(kOneCustom);
  host_.RunTasks();  // The card's two later reads send the state as well.
  size_t before = host_.posts.size();
  Send(Ask("remove", "custom-7"));
  EXPECT_EQ(host_.posts.size(), before) << "not answered yet";
  Answer("unknown list", /*success=*/false);
  EXPECT_EQ(host_.posts.size(), before + 1);
  EXPECT_TRUE(JsonEq(
      R"("Typed")",
      Member(Item(Member(Last(), "content_blocking"), "lists", "custom-7"),
             "name")))
      << Last();
  Answer(kOneCustom);
  // One that was not even started.
  content_blocking_.refuse = true;
  before = host_.posts.size();
  Send(Ask("remove", "custom-7"));
  host_.RunTasks();
  EXPECT_EQ(host_.posts.size(), before + 1);
}

// A pressed switch or tick holds until the next state: a refused write, which
// changes nothing, must bring one (Mac puts it back,
// ContentBlockingSettings.swift:321-326 and :341-345).
TEST_F(ContentBlockingPaneTest, ARefusedSwitchOrTickSendsTheStateAgain) {
  OpenWithAList();
  host_.RunTasks();  // The card's two later reads send the state as well.
  for (const std::string& pressed :
       {Ask("on", "ads"), Ask("list_on", "easylist")}) {
    SCOPED_TRACE(pressed);
    content_blocking_.refuse = false;
    size_t before = host_.posts.size();
    Send(pressed);
    EXPECT_EQ(host_.posts.size(), before) << "not answered yet";
    Answer("no such profile", /*success=*/false);
    EXPECT_EQ(host_.posts.size(), before + 1);
    Answer(kMissing);  // The read after it: an equal state, not sent.
    EXPECT_EQ(host_.posts.size(), before + 1);
    // One that was not even started.
    content_blocking_.refuse = true;
    before = host_.posts.size();
    Send(pressed);
    host_.RunTasks();
    EXPECT_EQ(host_.posts.size(), before + 1);
  }
}

TEST_F(ContentBlockingPaneTest, AnAcceptedSwitchOrTickSendsNothingByItself) {
  OpenWithAList();
  host_.RunTasks();  // The card's two later reads send the state as well.
  for (const std::string& pressed :
       {Ask("on", "ads"), Ask("list_on", "easylist")}) {
    SCOPED_TRACE(pressed);
    const size_t before = host_.posts.size();
    Send(pressed);
    Answer("");
    Answer(kMissing);
    EXPECT_EQ(host_.posts.size(), before);
  }
}

TEST_F(ContentBlockingPaneTest, ARefusalWhileNoWindowIsOpenIsForNobody) {
  OpenWithAList();
  Send(Ask("on", "ads"));
  settings_.Close();
  const size_t before = host_.posts.size();
  Answer("no such profile", /*success=*/false);
  EXPECT_EQ(host_.posts.size(), before);
}

TEST_F(ContentBlockingPaneTest, AnAddThatFailedSaysWhyInTheFrameworksWords) {
  OpenWithAList();
  Send(R"({"v":1,"type":"set_content_blocking_add","profile_id":"Default",)"
       R"("request":"r2","text":"By address","url":"http://127.0.0.1/l"})");
  ASSERT_EQ(
      content_blocking_.calls,
      (Calls{{"add", "Default", "By address", "http://127.0.0.1/l", ""}}));
  Answer("the URL must start with http(s)", /*success=*/false);
  EXPECT_TRUE(JsonEq(R"({"request":"r2","ok":false,)"
                     R"x("error":"the URL must start with http(s)"})x",
                     Member(Last(), "content_blocking_add")))
      << Last();
  // One the framework did not start is answered too.
  content_blocking_.refuse = true;
  Send(kAddTyped);
  host_.RunTasks();
  EXPECT_TRUE(JsonEq(R"({"request":"r1","ok":false,"error":"unavailable"})",
                     Member(Last(), "content_blocking_add")))
      << Last();
}

TEST_F(ContentBlockingPaneTest, AnAddAnsweredWhileNoWindowIsOpenIsForNobody) {
  OpenWithAList();
  Send(kAddTyped);
  settings_.Close();
  const size_t before = host_.posts.size();
  Answer("custom-7");
  EXPECT_EQ(host_.posts.size(), before);
  OpenSettings();
  EXPECT_EQ(Member(Last(), "content_blocking_add"), "(absent)") << Last();
}

// The controller with the model outlives the delegate, and tells of an add
// that was not started from a task: by then nobody is there to hear it.
TEST_F(ContentBlockingPaneTest, AnAddAnsweredAfterTheDelegateWentIsDropped) {
  SaveGuestChoice();
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 11);
  shell.SetDownloadsSource(&downloads_);
  SettingsWindow settings(&host);
  FakeContentBlockingBackend backend;
  size_t posts = 0;
  {
    ClientDelegate delegate;
    delegate.EnableSpaces();
    delegate.SetShell(&shell);
    delegate.SetFrameworkPortForTest(&port_);
    delegate.SetInstanceHostForTest(&instances_);
    delegate.SetContentBlockingBackendForTest(&backend);
    delegate.SetSettingsWindow(&settings);
    shell.SetSettings(&settings);
    delegate.EnableAccess({"chrome"});
    delegate.SetOnboardingPresenter(&presenter_);
    delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate.OnProfileLoaded("Default");
    settings.Open();
    shell.OnShellPageReady(settings.shell());
    backend.refuse = true;
    shell.OnShellPageMessage(settings.shell(), kAddTyped);
    host.RunTasks();  // The add is refused; its answer waits for a task.
    ASSERT_EQ(backend.calls.back()[0], "add");
    posts = host.posts.size();
  }
  host.RunTasks();
  EXPECT_EQ(host.posts.size(), posts);
  shell.SetSettings(nullptr);
}

// The same for a switch and a tick the framework did not start.
TEST_F(ContentBlockingPaneTest, ARefusalAfterTheDelegateWentIsDropped) {
  SaveGuestChoice();
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 11);
  shell.SetDownloadsSource(&downloads_);
  SettingsWindow settings(&host);
  FakeContentBlockingBackend backend;
  size_t posts = 0;
  {
    ClientDelegate delegate;
    delegate.EnableSpaces();
    delegate.SetShell(&shell);
    delegate.SetFrameworkPortForTest(&port_);
    delegate.SetInstanceHostForTest(&instances_);
    delegate.SetContentBlockingBackendForTest(&backend);
    delegate.SetSettingsWindow(&settings);
    shell.SetSettings(&settings);
    delegate.EnableAccess({"chrome"});
    delegate.SetOnboardingPresenter(&presenter_);
    delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate.OnProfileLoaded("Default");
    settings.Open();
    shell.OnShellPageReady(settings.shell());
    // A tick is only taken for a list the page was told of.
    delegate.OnContentBlockingReply(backend.next_id - 1, true, kMissing);
    backend.refuse = true;
    shell.OnShellPageMessage(settings.shell(), Ask("on", "ads").c_str());
    shell.OnShellPageMessage(settings.shell(),
                             Ask("list_on", "easylist").c_str());
    host.RunTasks();  // Both are refused; their answers wait for a task.
    ASSERT_EQ(backend.calls.back()[0], "list");
    posts = host.posts.size();
  }
  host.RunTasks();
  EXPECT_EQ(host.posts.size(), posts);
  shell.SetSettings(nullptr);
}

// Done's wait: the page is told that the download began and, though the
// framework skipped it and its state is as before, that it ended.
TEST_F(ContentBlockingPaneTest, ADownloadThatIsSkippedBeginsAndEndsOnThePage) {
  OpenWithAList();
  Send(Ask("download", "easylist"));
  EXPECT_TRUE(JsonEq("true", ListMember("downloading"))) << Last();
  EXPECT_TRUE(JsonEq(R"("")", ListMember("last_error"))) << Last();
  Answer("");
  settings_.Refresh();  // A state sent for another reason ends no wait.
  EXPECT_TRUE(JsonEq("true", ListMember("downloading"))) << Last();
  Answer(kMissing);
  EXPECT_TRUE(JsonEq("false", ListMember("downloading"))) << Last();
  EXPECT_TRUE(JsonEq(R"("http 500")", ListMember("last_error"))) << Last();
}

// The window goes while a download runs: its end reaches no page, and the
// next window shows what the framework says then.
TEST_F(ContentBlockingPaneTest, AWindowClosedDuringADownloadWaitsForNothing) {
  OpenWithAList();
  Send(Ask("download", "easylist"));
  settings_.Close();
  const size_t before = host_.posts.size();
  Answer("");
  Answer(kMissing);
  EXPECT_EQ(host_.posts.size(), before);
  OpenSettings();
  EXPECT_TRUE(JsonEq("false", ListMember("downloading"))) << Last();
  EXPECT_TRUE(JsonEq(R"("http 500")", ListMember("last_error"))) << Last();
}

// A controller taken away tells the settings window nothing any more; one
// given back does, once per change.
TEST_F(ContentBlockingPaneTest, OnlyTheDelegatesControllerIsFollowed) {
  OpenWithAList();
  const auto posts = [this] { return host_.posts.size(); };
  delegate_.SetShell(nullptr);
  size_t before = posts();
  shell_.content_blocking()->Refresh("Default");
  shell_.OnContentBlockingReply(content_blocking_.next_id - 1, true, "{}");
  EXPECT_EQ(posts(), before);
  delegate_.SetShell(&shell_);
  shell_.content_blocking()->Refresh("Default");
  before = posts();
  Answer(kMissing);
  EXPECT_EQ(posts(), before + 1);
}

TEST_F(ProfilesPaneTest, AProfileCreatedLaterAppearsInTheOpenWindow) {
  Start();
  OpenSettings();
  port_.profiles_json = R"([{"id":"Default","name":"Person 1","loaded":true},)"
                        R"({"id":"Profile 1","name":"Work","loaded":false}])";
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 1","name":"Work","default":false,)"
                     R"("spaces":0})",
                     Item(Last(), "profiles", "Profile 1")))
      << Last();
}

TEST_F(ProfilesPaneTest, AFailedCreationLeavesTheListAsItWas) {
  Start();
  OpenSettings();
  port_.log.clear();
  delegate_.OnProfileCreated("");
  // The framework is asked again (the list may have changed anyway) and the
  // answer is the same list. The data core asks once more itself when it
  // follows the list (FollowNativeProfiles).
  const bool data_core = PhiDataCoreEnabled(std::getenv(kPhiDataCoreSwitch));
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "list-profiles"),
            data_core ? 2 : 1);
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":1}])",
                     Member(Last(), "profiles")));
}

// The page's create request. Mac ProfileManager.swift:
// 217-247: the list is read again, the name checked again, the framework
// asked; the answer selects the new row.
constexpr char kWithWork[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 1","name":"Work","loaded":false}])";

TEST_F(ProfilesPaneTest, ACreateRequestAsksTheFrameworkWithTheTrimmedName) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_profile_create","text":"  Work \n"})");
  EXPECT_EQ(
      std::count(port_.log.begin(), port_.log.end(), "create-profile:Work"), 1);
}

TEST_F(ProfilesPaneTest, AnEmptyOrDuplicateNameIsNotAskedOfTheFramework) {
  Start();
  OpenSettings();
  for (const char* name : {"", "   ", "person 1", " PERSON 1 "}) {
    Send(std::string(R"({"v":1,"type":"set_profile_create","text":")") + name +
         R"("})");
  }
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("create-profile:", 0), 0u) << entry;
  }
}

// The page's check is a courtesy; the client reads the list
// again when the request arrives (it may have changed under an open dialog).
TEST_F(ProfilesPaneTest, ARequestIsCheckedAgainstTheListAsItIsNow) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;  // Made elsewhere, no callback yet.
  Send(R"({"v":1,"type":"set_profile_create","text":"work"})");
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("create-profile:", 0), 0u) << entry;
  }
}

TEST_F(ProfilesPaneTest, ASecondRequestBeforeTheAnswerCreatesNothingMore) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  Send(R"({"v":1,"type":"set_profile_create","text":"Home"})");
  EXPECT_EQ(std::count_if(port_.log.begin(), port_.log.end(),
                          [](const std::string& entry) {
                            return entry.rfind("create-profile:", 0) == 0;
                          }),
            1);
  // The answer frees the next one.
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  Send(R"({"v":1,"type":"set_profile_create","text":"Home"})");
  EXPECT_EQ(
      std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"), 1);
}

TEST_F(ProfilesPaneTest,
       TheAnswerPutsTheNewProfileInTheListAndNamesItToSelect) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 1","name":"Work","default":false,)"
                     R"("spaces":0})",
                     Item(Last(), "profiles", "Profile 1")))
      << Last();
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created"))) << Last();
  // Only that one state names it.
  delegate_.OnProfileLoaded("Profile 1");
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
}

// Mac shows nothing when the framework answers with no id: the list and the
// selection stay (ProfilesSettingsView.swift:301-305, `if let newId`).
TEST_F(ProfilesPaneTest, AFailedAnswerSelectsNothingAndFreesTheNextRequest) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  delegate_.OnProfileCreated("");
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":1}])",
                     Member(Last(), "profiles")));
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  EXPECT_EQ(
      std::count(port_.log.begin(), port_.log.end(), "create-profile:Work"), 2);
}

// A profile the client did not ask for (another caller of the framework)
// joins the list but is not selected for the user.
TEST_F(ProfilesPaneTest, AProfileNobodyAskedForIsListedButNotSelected) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_EQ(Member(Item(Last(), "profiles", "Profile 1"), "name"), R"("Work")");
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
}

// The page's rename request. Mac ProfilesSettingsView.swift:
// 336-352 and ProfileManager.swift:176-189: the name is checked against the
// list as it is now (the profile's own name excepted), an unchanged name calls
// nothing, the list is read again to see whether the name took.
constexpr char kWithWorkRenamed[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 1","name":"Projects","loaded":false}])";
constexpr char kRename[] =
    R"({"v":1,"type":"set_profile_rename","profile_id":"Profile 1",)"
    R"("text":"  Projects \n"})";

TEST_F(ProfilesPaneTest, ARenameAsksTheFrameworkWithTheIdAndTheTrimmedName) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_rename = kWithWorkRenamed;
  Send(kRename);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "rename-profile:Profile 1:Projects"),
            1);
}

TEST_F(ProfilesPaneTest, ARenameThatTookShowsTheNewNameAndNoFailure) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_rename = kWithWorkRenamed;
  Send(kRename);
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 1","name":"Projects","default":false,)"
                     R"("spaces":0})",
                     Item(Last(), "profiles", "Profile 1")))
      << Last();
  EXPECT_EQ(Member(Last(), "rename_failed"), "(absent)") << Last();
}

TEST_F(ProfilesPaneTest, ARenameTheFrameworkDidNotTakeIsToldToThePageOnce) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;  // profiles_after_rename stays empty.
  Send(kRename);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "rename-profile:Profile 1:Projects"),
            1);
  EXPECT_EQ(Member(Item(Last(), "profiles", "Profile 1"), "name"), R"("Work")")
      << Last();
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "rename_failed"))) << Last();
  // Only that one state says so.
  delegate_.OnProfileLoaded("Profile 1");
  EXPECT_EQ(Member(Last(), "rename_failed"), "(absent)") << Last();
}

TEST_F(ProfilesPaneTest, ARenameToAnEmptyOrAnotherProfilesNameCallsNothing) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  for (const char* name : {"", "  ", "person 1", " PERSON 1 "}) {
    Send(std::string(R"({"v":1,"type":"set_profile_rename",)"
                     R"("profile_id":"Profile 1","text":")") +
         name + R"("})");
  }
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("rename-profile:", 0), 0u) << entry;
  }
  EXPECT_EQ(Member(Last(), "rename_failed"), "(absent)") << Last();
}

// The row's own name is no duplicate of itself (a change of case is a rename);
// the same name, as typed, closes the field and calls nothing (Mac :345-346).
TEST_F(ProfilesPaneTest, ARenameKeepsItsOwnNameAllowedButCallsNothingIfSame) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  Send(R"({"v":1,"type":"set_profile_rename","profile_id":"Profile 1",)"
       R"("text":"Work"})");
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("rename-profile:", 0), 0u) << entry;
  }
  Send(R"({"v":1,"type":"set_profile_rename","profile_id":"Profile 1",)"
       R"("text":"WORK"})");
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "rename-profile:Profile 1:WORK"),
            1);
}

// The page's check is a courtesy; the list is read again when
// the request arrives.
TEST_F(ProfilesPaneTest, ARenameIsCheckedAgainstTheListAsItIsNow) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  Send(R"({"v":1,"type":"set_profile_rename","profile_id":"Profile 1",)"
       R"("text":"Person 2"})");
  port_.log.clear();
  // Another profile took "Projects" without a callback yet.
  port_.profiles_json = R"([{"id":"Default","name":"Projects","loaded":true},)"
                        R"({"id":"Profile 1","name":"Work","loaded":false}])";
  Send(kRename);
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("rename-profile:", 0), 0u) << entry;
  }
}

// An agent's profiles.create and .rename go
// through the same paths as the page's, so the Profiles pane and every
// other list follow. One creation at a time
// is asked of the framework: OnProfileCreated names no request
// (phi_framework_api.h:493-496), and no timer ends one that is lost.
class AgentProfilesPaneTest : public ProfilesPaneTest {
 protected:
  void TearDown() override {
    channel_.Stop();
    ProfilesPaneTest::TearDown();
  }
  // The agent tasks get the account's settings only with a channel.
  void Begin() {
    delegate_.SetAgentChannel(&channel_);
    Start();
    OpenSettings();
  }
  void SwitchOn() {
    Send(R"({"v":1,"type":"set_user_space_operations","text":"on"})");
  }
  // Runs the verb as the agent channel does; its answers land in answers_.
  void Run(const std::string& verb, const std::string& payload) {
    AgentPrincipal principal;
    shell_.agent_tasks()->RunAgentVerb(
        principal, "agentSpace.profiles." + verb, payload,
        [this](const AgentVerbResult& result) { answers_.push_back(result); });
  }
  int Creates() const {
    return static_cast<int>(std::count_if(
        port_.log.begin(), port_.log.end(), [](const std::string& entry) {
          return entry.rfind("create-profile:", 0) == 0;
        }));
  }
  AgentChannel channel_;
  std::vector<AgentVerbResult> answers_;
};

constexpr char kWithHome[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 2","name":"Home","loaded":false}])";

TEST_F(AgentProfilesPaneTest, TheSwitchOffRefusesBothVerbs) {
  Begin();
  Run("create", R"({"displayName":"Home"})");
  Run("rename", R"({"profileId":"Default","displayName":"Me"})");
  ASSERT_EQ(2u, answers_.size());
  for (const AgentVerbResult& answer : answers_) {
    EXPECT_FALSE(answer.ok);
    EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, answer.code);
  }
  EXPECT_EQ(0, Creates());
}

// Mac ProfileManager.swift:268-287: the answer comes after the list has the
// profile; the Profiles pane shows it, not selected (the user did not ask).
TEST_F(AgentProfilesPaneTest, ACreateAnswersOnceTheProfileIsListed) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":" Home "})");
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"));
  EXPECT_TRUE(answers_.empty());
  port_.profiles_json = kWithHome;
  delegate_.OnProfileCreated("Profile 2");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_EQ(R"({"agentOnly":false,"profileId":"Profile 2"})",
            answers_[0].fields_json);
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 2","name":"Home","default":false,)"
                     R"("spaces":0})",
                     Item(Last(), "profiles", "Profile 2")))
      << Last();
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
}

TEST_F(AgentProfilesPaneTest, AFailedCreateIsAnswered) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":"Home"})");
  delegate_.OnProfileCreated("");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_FALSE(answers_[0].ok);
  EXPECT_EQ("invalid_or_duplicate_name", answers_[0].reason);
}

// The page's creation in flight: the agent's waits for its answer, which
// stays the page's (it selects its row); then the agent's is asked.
TEST_F(AgentProfilesPaneTest, AnAgentCreateWaitsForThePagesCreate) {
  Begin();
  SwitchOn();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  Run("create", R"({"displayName":"Home"})");
  EXPECT_EQ(1, Creates());
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created"))) << Last();
  EXPECT_TRUE(answers_.empty());
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"));
  delegate_.OnProfileCreated("Profile 2");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_NE(answers_[0].fields_json.find("Profile 2"), std::string::npos);
}

// The other way round: the user's own creation is not lost behind an
// agent's (Mac creates both, ProfileManager.swift:236-240); it is asked
// once the agent's answer came, before any other agent creation.
TEST_F(AgentProfilesPaneTest, ThePagesCreateWaitsForAnAgentsCreate) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":"Home"})");
  Run("create", R"({"displayName":"Play"})");
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  EXPECT_EQ(1, Creates());
  delegate_.OnProfileCreated("Profile 2");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Work"));
  EXPECT_EQ(2, Creates());
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created"))) << Last();
  EXPECT_EQ(1u, answers_.size());
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Play"));
}

TEST_F(AgentProfilesPaneTest, AgentCreatesAreAskedOneAtATime) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":"Home"})");
  Run("create", R"({"displayName":"Play"})");
  EXPECT_EQ(1, Creates());
  delegate_.OnProfileCreated("Profile 2");
  EXPECT_EQ(2, Creates());
  delegate_.OnProfileCreated("Profile 3");
  ASSERT_EQ(2u, answers_.size());
  EXPECT_NE(answers_[0].fields_json.find("Profile 2"), std::string::npos);
  EXPECT_NE(answers_[1].fields_json.find("Profile 3"), std::string::npos);
}

// A waiting create is checked again when its turn comes (Mac checks the
// list as it is when createProfile runs, ProfileManager.swift:255-263).
TEST_F(AgentProfilesPaneTest, AWaitingCreateWhoseNameWasTakenMakesNothing) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":"Work"})");
  Run("create", R"({"displayName":"work"})");
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_EQ(1, Creates());
  ASSERT_EQ(2u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_FALSE(answers_[1].ok);
  EXPECT_EQ("invalid_or_duplicate_name", answers_[1].reason);
}

// The data core's create_profile asks
// the framework through the same queue: one creation at a time, behind a
// page's or an agent's, the page's and the form's routing unchanged.
class CoreProfileCreateTest : public AgentProfilesPaneTest {
 protected:
  void SetUp() override {
    AgentProfilesPaneTest::SetUp();
    delegate_.SetDataCoreHostProbeForTest(
        [this](const DataCoreHost& host) { host_seen_ = host; });
  }
  // The data core asks for a profile named |name|; its answer lands in
  // core_answers_.
  void CoreCreates(const std::string& name) {
    ASSERT_TRUE(host_seen_.create_native_profile);
    host_seen_.create_native_profile(
        name, [this](const std::string& id) { core_answers_.push_back(id); });
  }
  DataCoreHost host_seen_;
  std::vector<std::string> core_answers_;
};

TEST_F(CoreProfileCreateTest, TheStoreIsGivenBothFunctions) {
  Begin();
  ASSERT_TRUE(host_seen_.create_native_profile);
  ASSERT_TRUE(host_seen_.is_current_account);
  // The store opened is the client's data account.
  EXPECT_TRUE(host_seen_.is_current_account());
}

TEST_F(CoreProfileCreateTest, ACoreCreateIsAnsweredWithTheNewProfile) {
  Begin();
  CoreCreates("Home");
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"));
  EXPECT_TRUE(core_answers_.empty());
  port_.profiles_json = kWithHome;
  delegate_.OnProfileCreated("Profile 2");
  EXPECT_EQ(std::vector<std::string>{"Profile 2"}, core_answers_);
  // The pane lists it, not selected: the user did not ask.
  EXPECT_NE(Item(Last(), "profiles", "Profile 2"), "(absent)") << Last();
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
}

TEST_F(CoreProfileCreateTest, AFailedFrameworkCreateAnswersNothingMade) {
  Begin();
  CoreCreates("Home");
  delegate_.OnProfileCreated("");
  EXPECT_EQ(std::vector<std::string>{""}, core_answers_);
}

TEST_F(CoreProfileCreateTest, ACoreCreateWaitsForThePagesCreate) {
  Begin();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  CoreCreates("Home");
  EXPECT_EQ(1, Creates());
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  // The page's answer stays the page's: it selects its row.
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created"))) << Last();
  EXPECT_TRUE(core_answers_.empty());
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"));
  delegate_.OnProfileCreated("Profile 2");
  EXPECT_EQ(std::vector<std::string>{"Profile 2"}, core_answers_);
}

TEST_F(CoreProfileCreateTest, ACoreCreateWaitsForAnAgentsCreate) {
  Begin();
  SwitchOn();
  Run("create", R"({"displayName":"Play"})");
  CoreCreates("Home");
  EXPECT_EQ(1, Creates());
  delegate_.OnProfileCreated("Profile 2");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(core_answers_.empty());
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Home"));
  delegate_.OnProfileCreated("Profile 3");
  EXPECT_EQ(std::vector<std::string>{"Profile 3"}, core_answers_);
  EXPECT_EQ(1u, answers_.size());
}

// The user's own creation is not lost behind the core's: it is asked once
// the core's answer came (as behind an agent's).
TEST_F(CoreProfileCreateTest, ThePagesCreateWaitsForACoreCreate) {
  Begin();
  CoreCreates("Home");
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  EXPECT_EQ(1, Creates());
  delegate_.OnProfileCreated("Profile 2");
  EXPECT_EQ(std::vector<std::string>{"Profile 2"}, core_answers_);
  EXPECT_EQ(
      1, std::count(port_.log.begin(), port_.log.end(), "create-profile:Work"));
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created"))) << Last();
  EXPECT_EQ(1u, core_answers_.size());
}

// Mac DataCoreProfiles.swift:319-324 with ProfileManager.swift:255-263: a
// name taken while the creation waited makes nothing.
TEST_F(CoreProfileCreateTest, AWaitingCoreCreateWhoseNameWasTakenMakesNothing) {
  Begin();
  Send(R"({"v":1,"type":"set_profile_create","text":"Work"})");
  CoreCreates("work");
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_EQ(1, Creates());
  EXPECT_EQ(std::vector<std::string>{""}, core_answers_);
}

// Rule 32: the user's first profile too; the pane follows.
TEST_F(AgentProfilesPaneTest, ARenameRenamesAndThePaneFollows) {
  Begin();
  SwitchOn();
  port_.profiles_json = kWithWork;
  port_.profiles_after_rename = kWithWorkRenamed;
  Run("rename", R"({"profileId":"Profile 1","displayName":" Projects "})");
  EXPECT_EQ(1, std::count(port_.log.begin(), port_.log.end(),
                          "rename-profile:Profile 1:Projects"));
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_EQ(Member(Item(Last(), "profiles", "Profile 1"), "name"),
            R"("Projects")")
      << Last();
  EXPECT_EQ(Member(Last(), "rename_failed"), "(absent)") << Last();
}

TEST_F(AgentProfilesPaneTest, ARenameThatDidNotTakeIsRefusedAndNotShown) {
  Begin();
  SwitchOn();
  port_.profiles_json = kWithWork;  // profiles_after_rename stays empty.
  Run("rename", R"({"profileId":"Profile 1","displayName":"Projects"})");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_FALSE(answers_[0].ok);
  EXPECT_EQ("invalid_or_duplicate_name", answers_[0].reason);
  // The page's own failure line is the user's, not the agent's.
  EXPECT_EQ(Member(Last(), "rename_failed"), "(absent)") << Last();
}

// Mac renames with the same name and answers ok (ProfileManager.swift:
// 556-575); nothing to call here.
TEST_F(AgentProfilesPaneTest, ARenameToTheSameNameIsOk) {
  Begin();
  SwitchOn();
  port_.profiles_json = kWithWork;
  Run("rename", R"({"profileId":"Profile 1","displayName":"Work"})");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("rename-profile:", 0), 0u) << entry;
  }
}

TEST_F(ProfilesPaneTest, ARenameOfAProfileThatIsGoneCallsNothingAndIsTold) {
  Start();
  OpenSettings();
  Send(kRename);  // "Profile 1" is not in the list.
  for (const std::string& entry : port_.log) {
    EXPECT_NE(entry.rfind("rename-profile:", 0), 0u) << entry;
  }
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "rename_failed"))) << Last();
}

// The page's delete request, sent once the user confirmed.
// Mac SyncedDeletionConfirmation.swift:79 (never Default), :110-121 (the
// Space check again after the confirmation), :122-132 (a failure is told);
// every guard is the client's, the framework's
// DeleteProfile refuses nothing and answers nothing.
constexpr char kOnlyDefault[] =
    R"([{"id":"Default","name":"Person 1","loaded":true}])";
constexpr char kDelete[] =
    R"({"v":1,"type":"set_profile_delete","profile_id":"Profile 1"})";

bool Called(const std::vector<std::string>& log, const std::string& prefix) {
  return std::any_of(log.begin(), log.end(), [&](const std::string& entry) {
    return entry.rfind(prefix, 0) == 0;
  });
}

TEST_F(ProfilesPaneTest, ADeleteAsksTheFrameworkAndTheStateDropsTheRow) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  Send(kDelete);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "delete-profile:Profile 1"),
            1);
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

TEST_F(ProfilesPaneTest, TheDefaultProfileIsNeverDeletedWhateverThePageSends) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  Send(R"({"v":1,"type":"set_profile_delete","profile_id":"Default"})");
  EXPECT_FALSE(Called(port_.log, "delete-profile:")) << "Default was deleted";
}

// The page greys "-" for a profile in use, but a Space may have been bound
// while the confirmation was up: the client counts the Spaces at that moment.
TEST_F(ProfilesPaneTest, AProfileASpaceUsesIsNotDeletedAndTheUserIsTold) {
  // Seeded through the old store: the test runs on it whatever the run's
  // switch says.
  const DataCoreSwitch old_store("0");
  {
    store::LocalStore store;
    ASSERT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    store.EnsureDefaultSpace(store::kDefaultProfileId);
    ASSERT_TRUE(store.CreateSpace("s2", "Profile 1", "Beta", "#FF8800",
                                  "phi:phi-icon-view-grid-add"));
  }
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  Send(kDelete);
  EXPECT_FALSE(Called(port_.log, "delete-profile:")) << "deleted in use";
  EXPECT_TRUE(JsonEq(R"("in_use")", Member(Last(), "delete_failed"))) << Last();
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 1","name":"Work","default":false,)"
                     R"("spaces":1})",
                     Item(Last(), "profiles", "Profile 1")))
      << Last();
}

// Without the Phi windows there is no Space list to count: the guard fails
// closed (a wrong guard deletes the user's data).
TEST_F(ProfilesPaneTest, WithoutTheSpaceListNothingIsDeleted) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  delegate_.SetShell(nullptr);
  Send(kDelete);
  delegate_.SetShell(&shell_);
  EXPECT_FALSE(Called(port_.log, "delete-profile:")) << "deleted blind";
}

TEST_F(ProfilesPaneTest, ADeletionThatDidNotTakeIsToldToThePageOnce) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;  // profiles_after_delete stays empty.
  Send(kDelete);
  EXPECT_TRUE(Called(port_.log, "delete-profile:Profile 1"));
  EXPECT_TRUE(JsonEq(R"("unknown")", Member(Last(), "delete_failed")))
      << Last();
  EXPECT_EQ(Member(Item(Last(), "profiles", "Profile 1"), "name"), R"("Work")")
      << Last();
  delegate_.OnProfileLoaded("Default");
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

// Gone already (deleted elsewhere): nothing to ask, the fresh list is sent
// (the framework itself treats a missing profile as deleted,
// phi_profile_manager.cc DeleteProfile).
TEST_F(ProfilesPaneTest, ADeleteOfAProfileThatIsGoneCallsNothingAndRefreshes) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  delegate_.OnProfileLoaded("Default");
  ASSERT_NE(Last().find("Profile 1"), std::string::npos);
  port_.profiles_json = kOnlyDefault;
  Send(kDelete);
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

// Once the framework's deletion took, the profile's
// pinned records without a Space and its profile row leave the store (Mac
// ProfileManager.swift:383-388, :427-439 -> LocalStore.swift:1418-1440).
// A store that is not open is skipped and a failure there is only logged
// (Mac :436-438): the deletion stays a success for the user.
// The old store's own profile-row path (the data core has its own):
// seeded and read through the old store, which every test here opens
// whatever the run's switch says.
class DeletedProfileRowsTest : public ProfilesPaneTest {
 protected:
  const DataCoreSwitch old_store_{"0"};
  // Before the start: Default's record in the default Space, and two of
  // Profile 1 (no Space uses it) under the Profile scope.
  void Seed() {
    store::LocalStore store;
    ASSERT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    store.EnsureDefaultSpace(store::kDefaultProfileId);
    for (const auto& [profile, title] :
         std::vector<std::pair<std::string, std::string>>{
             {"Default", "d1"}, {"Profile 1", "w1"}, {"Profile 1", "w2"}}) {
      store::LocalStore::PinCreate pin;
      pin.profile_id = profile;
      pin.space_id = store::kDefaultSpaceId;
      pin.url = "https://example.com/" + title;
      pin.title = title;
      ASSERT_FALSE(store.CreatePin(pin).empty());
    }
  }
  // "profile|title" of every pinned row without a Space, and the profile
  // rows, as the store has them on disk now.
  std::vector<std::string> Rows() {
    store::LocalStore store;
    EXPECT_EQ(port::OpenAccountStore(store, (root_ / "Phi").string(),
                                     port::kGuestAccountId),
              store::LocalStore::OpenResult::kOk);
    std::vector<std::string> out;
    for (const auto& [guid, tab] : store.tabs()) {
      if (tab.type == store::RowType::kPinnedTab && !tab.space_id) {
        out.push_back(tab.profile_id.value_or("-") + "|" + tab.title);
      }
    }
    for (const auto& [id, profile] : store.profiles()) {
      out.push_back("profile " + id);
    }
    std::sort(out.begin(), out.end());
    return out;
  }
  void Delete(bool takes) {
    Start();
    OpenSettings();
    port_.profiles_json = kWithWork;
    if (takes) {
      port_.profiles_after_delete = kOnlyDefault;
    }
    Send(kDelete);
  }
  const std::vector<std::string> all_rows_ = {"Default|d1", "Profile 1|w1",
                                              "Profile 1|w2", "profile Default",
                                              "profile Profile 1"};
};

TEST_F(DeletedProfileRowsTest, ADeletionThatTookRemovesTheProfilesRecords) {
  Seed();
  ASSERT_EQ(Rows(), all_rows_);
  Delete(/*takes=*/true);
  EXPECT_EQ(Rows(),
            (std::vector<std::string>{"Default|d1", "profile Default"}));
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

TEST_F(DeletedProfileRowsTest, ADeletionThatDidNotTakeLeavesThem) {
  Seed();
  Delete(/*takes=*/false);
  EXPECT_TRUE(JsonEq(R"("unknown")", Member(Last(), "delete_failed")));
  EXPECT_EQ(Rows(), all_rows_);
}

TEST_F(DeletedProfileRowsTest, TheDefaultProfilesRecordsStay) {
  Seed();
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  Send(R"({"v":1,"type":"set_profile_delete","profile_id":"Default"})");
  EXPECT_EQ(Rows(), all_rows_);
}

// The store refuses the write (a trigger aborts every row deletion): the
// failure is logged, nothing is removed, and the deletion is a success.
TEST_F(DeletedProfileRowsTest, AFailedWriteIsOnlyLogged) {
  Seed();
  sqlite3* db = nullptr;
  ASSERT_EQ(sqlite3_open((root_ / "Phi" / "users" / port::kGuestAccountId /
                          "localDB" / store::kStoreFilename)
                             .c_str(),
                         &db),
            SQLITE_OK);
  ASSERT_EQ(sqlite3_exec(db,
                         "CREATE TRIGGER no_delete BEFORE DELETE ON tab BEGIN "
                         "SELECT RAISE(ABORT, 'x'); END;",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  sqlite3_close(db);
  testing::internal::CaptureStderr();
  Delete(/*takes=*/true);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("the deleted profile's rows were not removed"),
            std::string::npos)
      << log;
  EXPECT_EQ(Rows(), all_rows_);
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

// A store that keeps profile rows follows the framework's
// list after every change the client makes or sees, before the shell and
// the settings window hear of it (the New Space form's create
// into a new profile then finds it in the store).
class StoreProfilesSource final : public FakeSpaceSource {
 public:
  explicit StoreProfilesSource(const LinuxShellController* shell)
      : shell_(shell) {
    SpaceInfo space;
    space.id = "default-space";
    space.profile_id = "Default";
    spaces = {space};
  }
  void FollowNativeProfiles() override {
    follows.push_back(shell_->ListsProfile("Profile 1") ? "shell knew"
                                                        : "before the shell");
  }
  ProfileDeletion DeleteProfile(const std::string& profile_id) override {
    deletions.push_back(profile_id);
    if (on_delete) {
      on_delete();
    }
    return deletion;
  }
  std::vector<std::string> follows;
  std::vector<std::string> deletions;
  ProfileDeletion deletion = ProfileDeletion::kNotHandled;
  // What the store's deletion does besides answering (the data core's
  // effect deletes the native profile).
  std::function<void()> on_delete;

 private:
  const LinuxShellController* const shell_;
};

class StoreProfilesTest : public ProfilesPaneTest {
 protected:
  void SetUp() override {
    ProfilesPaneTest::SetUp();
    delegate_.SetSpaceSourceOpenerForTest([this](const std::string&) {
      auto made = std::make_unique<StoreProfilesSource>(&shell_);
      source_ = made.get();
      return made;
    });
  }
  StoreProfilesSource* source_ = nullptr;
};

// The store's host as the
// opener gets it, sync configuration included; nothing is mounted (the
// opener is a fake).
class SyncConfigProbeTest : public DelegateAccessTest {
 protected:
  void SetUp() override {
    DelegateAccessTest::SetUp();
    delegate_.SetDataCoreHostProbeForTest(
        [this](const DataCoreHost& host) { syncs_.push_back(host.sync); });
    delegate_.SetSpaceSourceOpenerForTest([this](const std::string& account) {
      opened_.push_back(account);
      return std::make_unique<StoreProfilesSource>(&shell_);
    });
  }
  // The sync configuration the store of |account| was opened with (the
  // probe and the opener are called in the same order).
  const void* SyncOf(const std::string& account) const {
    EXPECT_EQ(syncs_.size(), opened_.size());
    for (size_t i = 0; i < opened_.size() && i < syncs_.size(); ++i) {
      if (opened_[i] == account) {
        return syncs_[i].get();
      }
    }
    ADD_FAILURE() << "no store of " << account << " was opened";
    return nullptr;
  }
  // Loopback placeholders: nothing listens there and nothing is mounted.
  static constexpr char kAuthOrigin[] =
      "--phi-auth-test-origin=http://127.0.0.1:7001";
  static constexpr char kSyncOrigin[] =
      "--phi-sync-test-origin=http://127.0.0.1:7002";

  std::vector<std::shared_ptr<const SyncHostConfig>> syncs_;
  std::vector<std::string> opened_;
};

#if !defined(PHI_CLIENT_RELEASE_CHANNEL) && !defined(PHI_OSS_BUILD)
// With both test origins a signed-in account's store syncs (Mac
// DataCoreMountOwner.swift:55-58).
TEST_F(SyncConfigProbeTest, AnAccountsStoreGetsASyncConfiguration) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start({"chrome", kAuthOrigin, kSyncOrigin});
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  // The configuration carries the delegate's inputs
  // (data_core_account_sync_unittest.cc, MakeAccountSyncConfig).
  EXPECT_NE(nullptr, SyncOf("auth0|abc"));
}
#endif

// Never the guest's store (Mac DataCoreMountOwner.swift:55-58).
TEST_F(SyncConfigProbeTest, TheGuestsStoreGetsNoSyncConfiguration) {
  SaveGuestChoice();
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  Start({"chrome", kAuthOrigin, kSyncOrigin});
  ASSERT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_EQ(nullptr, SyncOf(""));
}

// A test account without the sync test origin never
// syncs.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(SyncConfigProbeTest, OnlyTheAuthTestOriginGivesNoSyncConfiguration) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start({"chrome", kAuthOrigin});
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_EQ(nullptr, SyncOf("auth0|abc"));
}
#endif  // !defined(PHI_OSS_BUILD)

TEST_F(StoreProfilesTest, AProfileCreatedLaterIsFollowedBeforeTheShellHears) {
  Start();
  OpenSettings();
  ASSERT_NE(nullptr, source_);
  source_->follows.clear();
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_EQ(std::vector<std::string>{"before the shell"}, source_->follows);
  EXPECT_TRUE(shell_.ListsProfile("Profile 1"));
}

// After the delegate's own checks (Default, gone, a
// Space uses it: unchanged) the store is asked to delete the
// profile. One that did it (the data core deleted the native profile
// through its effect and removed the rows) leaves the framework call and
// ForgetProfile out; one that refused is the existing failure; one that
// does not handle it (the client core's store, a profile the data core
// does not list) is today's path.
TEST_F(StoreProfilesTest, AStoreThatDeletedTheProfileLeavesTheFrameworkOut) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  ASSERT_NE(nullptr, source_);
  source_->deletion = ProfileDeletion::kDeleted;
  source_->on_delete = [this] { port_.profiles_json = kOnlyDefault; };
  Send(kDelete);
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, source_->deletions);
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
  EXPECT_FALSE(Called(source_->pins.calls, "forget "));
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

TEST_F(StoreProfilesTest, AStoreThatFoundTheProfileInUseIsTheInUseFailure) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  source_->deletion = ProfileDeletion::kInUse;
  Send(kDelete);
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
  EXPECT_TRUE(JsonEq(R"("in_use")", Member(Last(), "delete_failed"))) << Last();
}

TEST_F(StoreProfilesTest, AStoreThatFailedIsTheUnknownFailure) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  source_->deletion = ProfileDeletion::kFailed;
  Send(kDelete);
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
  EXPECT_FALSE(Called(source_->pins.calls, "forget "));
  EXPECT_TRUE(JsonEq(R"("unknown")", Member(Last(), "delete_failed")))
      << Last();
  EXPECT_NE(Last().find("Profile 1"), std::string::npos) << Last();
}

TEST_F(StoreProfilesTest, AStoreThatDoesNotHandleItIsTodaysPath) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  Send(kDelete);
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, source_->deletions);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "delete-profile:Profile 1"),
            1);
  EXPECT_EQ(std::count(source_->pins.calls.begin(), source_->pins.calls.end(),
                       "forget Profile 1"),
            1);
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

// The delegate's own checks come first and are unchanged: the
// store is not asked for Default or for a profile a Space uses.
TEST_F(StoreProfilesTest, TheStoreIsNotAskedForAProfileASpaceUses) {
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  SpaceInfo work;
  work.id = "w";
  work.name = "Job";
  work.profile_id = "Profile 1";
  source_->spaces.push_back(work);
  source_->FireStoreChanged({true, false, false, false});
  host_.RunTasks();
  Send(kDelete);
  Send(R"({"v":1,"type":"set_profile_delete","profile_id":"Default"})");
  EXPECT_TRUE(source_->deletions.empty());
  EXPECT_TRUE(JsonEq(R"("in_use")", Member(Last(), "delete_failed"))) << Last();
}

// The account's store cannot be opened (its directory is a file): the
// deletion is a success all the same and nothing is written.
TEST_F(DeletedProfileRowsTest, AStoreThatIsNotOpenIsSkipped) {
  fs::create_directories(root_ / "Phi" / "users");
  std::ofstream(root_ / "Phi" / "users" / port::kGuestAccountId) << "x";
  Delete(/*takes=*/true);
  EXPECT_TRUE(Called(port_.log, "delete-profile:Profile 1"));
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

TEST_F(ProfilesPaneTest, AnUnreadableAnswerKeepsTheLastGoodList) {
  Start();
  OpenSettings();
  port_.profiles_json = "";
  delegate_.OnProfileLoaded("Default");
  EXPECT_EQ(Member(Item(Last(), "profiles", "Default"), "name"),
            R"("Person 1")")
      << Last();
}

TEST_F(ProfilesPaneTest, ASpaceMadeInAPhiWindowRaisesTheCountWithoutReopening) {
  Start();
  const ShellId phi = framework_.ChromiumBrowser(100);
  ASSERT_NE(phi, 0);
  OpenSettings();
  ASSERT_EQ(Member(Item(Last(), "profiles", "Default"), "spaces"), "1")
      << Last();
  ASSERT_EQ(Member(Item(Last(), "profiles", "Default"), "default"), "true")
      << Last();
  shell_.OnShellPageMessage(
      phi,
      R"({"v":1,"type":"space_create","name":"Two","icon":"phi:phi-icon-mail",)"
      R"("theme":"mint","color":"#8AE25A","profile":"Default"})");
  host_.RunTasks();
  EXPECT_EQ(Member(Item(Last(), "profiles", "Default"), "default"), "true");
  EXPECT_EQ(Member(Item(Last(), "profiles", "Default"), "spaces"), "2")
      << Last();
}

// The New Space form's "New Profile..." (Mac
// CreateSpacePanel.swift:416-423): the same dialog and name rule as the
// Profiles pane; the profile the framework makes becomes the choice of the
// form that asked, in that Phi window.
class FormProfileTest : public ProfilesPaneTest {
 protected:
  ShellId StartPhi() {
    Start();
    const ShellId phi = framework_.ChromiumBrowser(100);
    shell_.OnShellPageReady(phi);
    host_.RunTasks();
    return phi;
  }
  void FromForm(ShellId phi, const std::string& name) {
    shell_.OnShellPageMessage(
        phi,
        (R"({"v":1,"type":"space_profile_create","text":")" + name + R"("})")
            .c_str());
    host_.RunTasks();
  }
  size_t Creates() const {
    return static_cast<size_t>(std::count_if(
        port_.log.begin(), port_.log.end(), [](const std::string& entry) {
          return entry.rfind("create-profile:", 0) == 0;
        }));
  }
  size_t PostsTo(ShellId shell, const std::string& needle) const {
    size_t count = 0;
    for (const auto& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
};

TEST_F(FormProfileTest, TheFormsNewProfileIsMadeAndBecomesThatFormsChoice) {
  const ShellId phi = StartPhi();
  ASSERT_NE(phi, 0);
  OpenSettings();
  FromForm(phi, "  Work \\n");  // JSON: a trailing newline.
  EXPECT_EQ(
      std::count(port_.log.begin(), port_.log.end(), "create-profile:Work"), 1);
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  // The Phi window lists it and its form takes it.
  EXPECT_EQ(PostsTo(phi, MakeSpaceProfileMessage("Profile 1")), 1u);
  EXPECT_GT(PostsTo(phi, R"({"id":"Profile 1","name":"Work"})"), 0u);
  // The settings window lists it too, but selects nothing: it did not ask.
  EXPECT_EQ(Member(Item(Last(), "profiles", "Profile 1"), "name"), R"("Work")")
      << Last();
  EXPECT_EQ(Member(Last(), "created"), "(absent)") << Last();
}

TEST_F(FormProfileTest, TheNameRuleIsTheProfilesPanes) {
  const ShellId phi = StartPhi();
  for (const char* name : {"", "   ", "person 1", " PERSON 1 "}) {
    FromForm(phi, name);
  }
  EXPECT_EQ(Creates(), 0u);
}

// Mac: `if let newId { selectedProfileId = newId }`: a failure leaves the
// choice, and the next request is free.
TEST_F(FormProfileTest, AFailedCreationLeavesTheFormsChoice) {
  const ShellId phi = StartPhi();
  FromForm(phi, "Work");
  delegate_.OnProfileCreated("");
  EXPECT_EQ(PostsTo(phi, R"("type":"space_profile")"), 0u);
  FromForm(phi, "Work");
  EXPECT_EQ(Creates(), 2u);
}

// One request at a time, whichever window asked first; the answer goes to
// that one only.
TEST_F(FormProfileTest, ARequestWhileAnotherIsUnansweredIsDropped) {
  const ShellId phi = StartPhi();
  OpenSettings();
  Send(R"({"v":1,"type":"set_profile_create","text":"Home"})");
  FromForm(phi, "Work");
  EXPECT_EQ(Creates(), 1u);
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  EXPECT_EQ(PostsTo(phi, R"("type":"space_profile")"), 0u);
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(Last(), "created")));
}

// Guard (never red): the window that asked closed before the answer: the
// profile is listed, nobody is told to choose it.
TEST_F(FormProfileTest, AnAnswerForAClosedWindowSelectsNothing) {
  const ShellId phi = StartPhi();
  FromForm(phi, "Work");
  shell_.OnShellClosed(phi);
  host_.RunTasks();
  const size_t posts = host_.posts.size();
  port_.profiles_json = kWithWork;
  delegate_.OnProfileCreated("Profile 1");
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    EXPECT_EQ(host_.posts[i].json.find("space_profile"), std::string::npos);
  }
}

TEST_F(DelegateAccessTest, ASavedGuestChoiceOpensStraightIntoAPhiWindow) {
  SaveGuestChoice();
  Start();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(presenter_.shown.empty());
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
}

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, AFinishedSavedAccountOpensItsOwnStore) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start();
  EXPECT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_TRUE(fs::is_directory(
      AccountDir(std::string(port::AccountDirName("auth0|abc")))));
  // The saved session is validated once at start.
  ASSERT_EQ(1u, http_.requests.size());
  EXPECT_NE(std::string::npos,
            http_.requests[0].body.find("grant_type=refresh_token"));
}
#endif  // !defined(PHI_OSS_BUILD)

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, ContinueAsGuestOpensTheWindowAndClosesOnboarding) {
  Start();
  delegate_.access()->ContinueAsGuest(/*share_metrics=*/true);
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_EQ(1, presenter_.closes);
  EXPECT_FALSE(presenter_.open);
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
  // The framework heard the metrics choice after the discard was consumed.
  const auto at = [this](const std::string& entry) {
    return std::find(port_.log.begin(), port_.log.end(), entry) -
           port_.log.begin();
  };
  ASSERT_LT(at("metrics=1"), static_cast<long>(port_.log.size()));
  EXPECT_EQ(at("consume-discard") + 1, at("metrics=1"));
  // The window asks for a Browser in the default Space's profile.
  ASSERT_EQ(1u, instances_.requested_profiles.size());
}
#endif  // !defined(PHI_OSS_BUILD)

// A start behind the gate parks
// every saved window; entering, as a guest or by a sign-in, reads the
// entering account's record from its store and rebuilds what it claims, and
// retires the rest. Both ways end in AccessController::Grant.
class GateRestoreDelegateTest : public DelegateAccessTest {
 protected:
  // The device's mark, and a record of one window (7) on the default Space
  // in the store of the account `dir_name`.
  void SeedRecord(const std::string& dir_name) {
    OpenGlobalPreferences(root_.string())
        ->SetSetting(kRestoreRecordWritten, true);
    const fs::path dir = root_ / "Phi" / "users" / dir_name / "defaults";
    fs::create_directories(dir);
    std::ofstream out(dir / "account_defaults.json");
    out << R"({"slotsRestoreSnapshot":[{"activeSpaceId":"default-space",)"
           R"("isLandingEntry":true,"windowMap":{"7":"default-space"}}]})";
  }
  // The start behind the gate: the replay asks for the plan, parks 7 and an
  // unknown 50.
  void ParkedStart() {
    Start();
    ASSERT_EQ(0, host_.create_calls);
    ASSERT_EQ(shell_.ColdStartPlan(), std::vector<int64_t>{});
    shell_.OnColdStartParkedWindows(
        R"([{"profile":"Default","windowIds":[7,50]}])");
    host_.RunTasks();
    instances_.on_materialize = [this](int ghost) {
      framework_.SessionRestoredBrowser(1000 + ghost, ghost);
    };
  }
  void Settle() {
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }
  void ExpectClaimed() {
    EXPECT_EQ(instances_.materialized,
              (std::vector<std::pair<std::string, int>>{{"Default", 7}}));
    EXPECT_EQ(instances_.dropped,
              (std::vector<std::pair<std::string, int>>{{"Default", 50}}));
    EXPECT_TRUE(instances_.requested_profiles.empty());
    EXPECT_EQ(1, host_.create_calls);
  }
};

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(GateRestoreDelegateTest, EnteringAsAGuestBringsTheRecordsWindowBack) {
  SeedRecord("default-account-id");
  ParkedStart();
  delegate_.access()->ContinueAsGuest(/*share_metrics=*/false);
  Settle();
  ExpectClaimed();
}
#endif  // !defined(PHI_OSS_BUILD)

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(GateRestoreDelegateTest, EnteringByASignInBringsTheRecordsWindowBack) {
  SeedRecord(std::string(port::AccountDirName("auth0|xyz")));
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  ParkedStart();
  const std::string url = auth.BeginSignIn();
  ASSERT_FALSE(url.empty());
  const std::string state = Base64UrlEncode(std::string(16, 'x'));
  const std::string id_token = Base64UrlEncode("{}") + "." +
                               Base64UrlEncode(R"({"sub":"auth0|xyz"})") + ".s";
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"A","refresh_token":"R","id_token":")" +
                   id_token + R"("})"));
  auth.HandleCallbackUrl(
      "com.phibrowser.mac://auth.phibrowser.com/macos/com.phibrowser.Mac/"
      "callback?code=C&state=" +
      state);
  ASSERT_TRUE(auth.signed_in());
  delegate_.access()->OnSignedIn();
  delegate_.access()->SetOnboardingPhase(5);
  delegate_.access()->FinishOnboarding(false);
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  Settle();
  ExpectClaimed();
}
#endif  // !defined(PHI_OSS_BUILD)

// The replay half of a cold-start receipt reaches the controller with
// its ids (phi_framework_api.h OnColdStartReplayedWindows): the shown
// window 7 neither replayed nor parked is repaired with a new tab in the
// startup window; replayed, it is not.
TEST_F(GateRestoreDelegateTest, AReplayThatLostTheShownWindowIsRepaired) {
  SeedRecord("default-account-id");
  SaveGuestChoice();
  Start();
  ASSERT_EQ(shell_.ColdStartPlan(), std::vector<int64_t>{7});
  delegate_.OnColdStartParkedWindows("[]", "Default");
  delegate_.OnColdStartReplayedWindows("Default", nullptr, 0);
  Settle();
  EXPECT_EQ(instances_.requested_profiles, std::vector<std::string>{"Default"});
}

TEST_F(GateRestoreDelegateTest, AReplayThatRebuiltTheShownWindowIsNot) {
  SeedRecord("default-account-id");
  SaveGuestChoice();
  Start();
  ASSERT_EQ(shell_.ColdStartPlan(), std::vector<int64_t>{7});
  delegate_.OnColdStartParkedWindows("[]", "Default");
  const int32_t replayed[] = {7};
  delegate_.OnColdStartReplayedWindows("Default", replayed, 1);
  Settle();
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

// The framework is told the saved "New tab behavior" when it is
// ready (shared ABI SetNewTabOpensOmnibox, default off), and again when a
// guest's onboarding chooses Omnibox (Mac OnboardingWindowController.swift:
// 236-240).
TEST_F(DelegateAccessTest, TheFrameworkIsToldTheNewTabBehaviourAtStart) {
  Start();
  EXPECT_EQ(1, std::count(port_.log.begin(), port_.log.end(),
                          std::string("new-tab-omnibox=0")));
}

TEST_F(DelegateAccessTest, ASavedOmniboxBehaviourIsToldAtStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kOpenNewTabPageOnCmdT, false);
  Start();
  EXPECT_EQ(1, std::count(port_.log.begin(), port_.log.end(),
                          std::string("new-tab-omnibox=1")));
}

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, AGuestsOnboardingTellsTheFrameworkOmnibox) {
  Start();
  delegate_.access()->ContinueAsGuest(true);
  EXPECT_EQ("new-tab-omnibox=1",
            *std::find_if(port_.log.rbegin(), port_.log.rend(),
                          [](const std::string& e) {
                            return e.rfind("new-tab-omnibox", 0) == 0;
                          }));
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kOpenNewTabPageOnCmdT));
}
#endif  // !defined(PHI_OSS_BUILD)

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, SignOutClosesEveryWindowAndShowsOnboarding) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  // Three Phi windows are up.
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  framework_.ChromiumBrowser(102);
  ASSERT_EQ(3, host_.create_calls);

  delegate_.access()->SignOut();

  EXPECT_EQ(3u, host_.closes.size());
  EXPECT_FALSE(delegate_.access()->CanUseBrowser());
  EXPECT_FALSE(auth.signed_in());
  EXPECT_TRUE(secrets_.values.empty());  // The credentials are gone.
  EXPECT_EQ(static_cast<int>(OnboardingPage::kLogin), presenter_.shown.back());
  // The last call but the profile list the next account's data core asks
  // for when it mounts.
  const auto last =
      std::find_if(port_.log.rbegin(), port_.log.rend(),
                   [](const std::string& e) { return e != "list-profiles"; });
  ASSERT_NE(last, port_.log.rend());
  EXPECT_EQ("mark-discard", *last);
  // The next Browser, a late one, opens no window behind the gate.
  framework_.ChromiumBrowser(103);
  EXPECT_EQ(3, host_.create_calls);
}
#endif  // !defined(PHI_OSS_BUILD)

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, SignedOutAndInAgainAsAnotherAccountUsesItsStore) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start();
  ASSERT_EQ(1, host_.create_calls);
  delegate_.access()->SignOut();
  // The other account signs in (what the embedded login would deliver), and
  // finishes the three steps.
  const std::string url = auth.BeginSignIn();
  ASSERT_FALSE(url.empty());
  const std::string state = Base64UrlEncode(std::string(16, 'x'));
  const std::string id_token = Base64UrlEncode("{}") + "." +
                               Base64UrlEncode(R"({"sub":"auth0|xyz"})") + ".s";
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"A","refresh_token":"R","id_token":")" +
                   id_token + R"("})"));
  auth.HandleCallbackUrl(
      "com.phibrowser.mac://auth.phibrowser.com/macos/com.phibrowser.Mac/"
      "callback?code=C&state=" +
      state);
  ASSERT_TRUE(auth.signed_in());
  delegate_.access()->OnSignedIn();
  delegate_.access()->SetOnboardingPhase(5);
  delegate_.access()->FinishOnboarding(false);
  EXPECT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_TRUE(fs::is_directory(
      AccountDir(std::string(port::AccountDirName("auth0|xyz")))));
  EXPECT_EQ(2, host_.create_calls);  // The first run's, and the new one.
}
#endif  // !defined(PHI_OSS_BUILD)

// A sign-out releases the account's mount, which closes in
// the background and lets its store's files go only when
// its worker ends. The teardown's removal waits for that end, so nothing of
// a closing mount changes under it.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, RemovingATestDirWaitsForTheReleasedMountToEnd) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start();
  delegate_.access()->SignOut();  // The guest's mount replaces abc's.
  const fs::path released =
      fs::path(AccountDir(std::string(port::AccountDirName("auth0|abc")))) /
      "dataCore";
  ASSERT_TRUE(fs::is_directory(released));
  const fs::path scratch = root_ / "scratch";
  fs::create_directories(scratch);

  RemoveDirOnceDataCoreMountsEnded(scratch);

  EXPECT_FALSE(fs::exists(scratch));
  // A WAL database's last connection deletes its -wal when it closes.
  for (const fs::directory_entry& entry : fs::directory_iterator(released)) {
    EXPECT_FALSE(entry.path().filename().string().ends_with("-wal"))
        << entry.path();
  }
}
#endif  // !defined(PHI_OSS_BUILD)

// Windows QuitForUpdate / OnboardingClosed (phi_coordinator.cc:7286-7293,
// :5460-5475): behind the gate the onboarding window is the app, closing it
// quits, every Browser goes. Mac keeps the app alive
// (AppController.swift:435-440), the form follows Windows.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(DelegateAccessTest, ClosingOnboardingWithNoPhiWindowQuitsOnce) {
  Start();
  ASSERT_EQ(0, host_.create_calls);  // Behind the gate: no Phi window.
  // Chromium's startup Browser and a second one, each with a bare window.
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  delegate_.access()->OnOnboardingClosedByUser();
  // The framework's quit asks and closes every Browser (shell interface rule
  // 40); the client closes none by itself, which would skip
  // the pages' prompts.
  EXPECT_EQ(1, host_.quit_requests);
  EXPECT_EQ(port_.log.end(),
            std::find(port_.log.begin(), port_.log.end(), "close-browser:100"));
  EXPECT_EQ(port_.log.end(),
            std::find(port_.log.begin(), port_.log.end(), "close-browser:101"));
}
#endif  // !defined(PHI_OSS_BUILD)

TEST_F(DelegateAccessTest, QuitWithPhiWindowsStillClosesThemFirst) {
  SaveGuestChoice();
  Start();
  framework_.ChromiumBrowser(100);
  ASSERT_EQ(1, host_.create_calls);
  delegate_.access()->OnOnboardingClosedByUser();  // Granted: no quit at all.
  EXPECT_TRUE(host_.close_requests.empty());
}

// A preferences file that cannot be written does not lock the user out:
// guest access is granted for this run and the choice is simply not kept
// (Windows ScheduleSave only logs a failed save).
TEST_F(DelegateAccessTest, AGuestChoiceThatCannotBeSavedStillOpensTheWindow) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root ignores directory permissions";
  }
  fs::create_directories(root_ / "Phi");
  ASSERT_EQ(0, ::chmod((root_ / "Phi").c_str(), 0500));
  Start();
  delegate_.access()->ContinueAsGuest(true);
  ::chmod((root_ / "Phi").c_str(), 0700);
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_EQ(1, host_.create_calls);
}

TEST_F(DelegateAccessTest, TheFrameworkHandsTheAuthRedirectToTheSession) {
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  const std::string callback =
      "com.phibrowser.Mac://auth.phibrowser.com/macos/com.phibrowser.Mac/"
      "callback";
  bool taken = false;
  delegate_.OnAuthCallbackUrl(callback.c_str(), &taken);
  EXPECT_TRUE(taken);  // Ours (here: a logout return), so it is cancelled.
  taken = false;
  delegate_.OnAuthCallbackUrl("https://example.org/", &taken);
  EXPECT_FALSE(taken);  // Anything else is left to Chromium.
}

TEST_F(DelegateAccessTest, WithoutASessionTheAuthRedirectIsLeftToChromium) {
  bool taken = false;
  delegate_.OnAuthCallbackUrl("com.phibrowser.Mac://auth.phibrowser.com/x",
                              &taken);
  EXPECT_FALSE(taken);
}

// ---- The onboarding window's actions ---------------------------------------

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
AuthConfig OnboardingTestConfig() {
  AuthConfig config;
  config.domain = "auth.example.test";
  config.client_id = "CLIENT";
  config.audience = "https://api.example.test/";
  config.bundle_id = "com.example.App";
  return config;
}

std::string OnboardingIdToken(const std::string& sub,
                              const std::string& name,
                              const std::string& email) {
  return Base64UrlEncode(R"({"alg":"none"})") + "." +
         Base64UrlEncode(R"({"sub":")" + sub + R"(","name":")" + name +
                         R"(","email":")" + email + R"("})") +
         ".sig";
}

class DelegateOnboardingTest : public DelegateAccessTest {
 protected:
  DelegateOnboardingTest()
      : window_(&host_),
        auth_(OnboardingTestConfig(),
              &http_,
              &secrets_,
              TokenStorage::kNone,
              [](size_t n) { return std::string(n, 'x'); }) {}
  void SetUp() override {
    DelegateAccessTest::SetUp();
    delegate_.SetOnboardingPresenter(&window_);
    delegate_.SetOnboardingWindow(&window_);
    shell_.SetOnboarding(&window_);
    delegate_.SetAuthSession(&auth_);
  }
  // First run: the onboarding window is up and its page ready.
  void StartOnboarding() {
    delegate_.EnableAccess({"chrome"});
    delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate_.OnProfileLoaded("Default");
    shell_.OnShellPageReady(window_.shell());
  }
  static std::string GuestMessage(bool consent) {
    return std::string(R"({"v":1,"type":"onb_guest","share_metrics":true,)") +
           (consent ? R"("consent":true})" : R"("consent":false})");
  }
  void PageSends(const std::string& json) {
    shell_.OnShellPageMessage(window_.shell(), json.c_str());
  }
  std::string LastPage() const {
    return host_.posts.empty() ? "" : host_.posts.back().json;
  }
  bool PageShows(const std::string& page) const {
    return Member(LastPage(), "page") == "\"" + page + "\"";
  }
  // A snapshot of `window` whose only, active tab last committed `url`.
  void CommittedIn(int64_t window, const char* url) {
    phi_framework::TabSnapshotView tab;
    tab.url = url;
    tab.active = true;
    phi_framework::WindowSnapshotView view;
    view.window = phi_framework::WindowId{window};
    view.tabs = &tab;
    view.tab_count = 1;
    delegate_.OnWindowChanged(view,
                              phi_framework::WindowChangeReason::kNavigation);
  }

  OnboardingWindow window_;
  AuthSession auth_;
};

TEST_F(DelegateOnboardingTest, FirstRunShowsTheOnboardingWindowOnTheLoginPage) {
  StartOnboarding();
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_EQ(host_.kinds[window_.shell()], phi_framework::kShellKindOnboarding);
  EXPECT_TRUE(PageShows("login"));
}

TEST_F(DelegateOnboardingTest,
       SignInAsksForAnOffTheRecordBrowserAndShowsThePage) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_EQ(port_.log.back(), "request-incognito");
  EXPECT_TRUE(PageShows("signingIn"));
  EXPECT_TRUE(auth_.signing_in());
  // The Browser made for that token is the sign-in Browser: shown in the
  // onboarding window.
  const ShellId shell = framework_.RequestedBrowser(300, port_.incognito_token);
  EXPECT_EQ(shell, window_.shell());
  EXPECT_EQ(shell_.login_browser(), 300);
}

TEST_F(DelegateOnboardingTest, ARefusedBrowserEndsTheSignInAndShowsTheFailure) {
  port_.incognito_token = 0;
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_TRUE(PageShows("signingIn"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPage(), "sign_in_failed")));
  // "Go back and try again".
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_TRUE(PageShows("login"));
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPage(), "sign_in_failed")));
}

TEST_F(DelegateOnboardingTest, CancellingEndsTheSignInAndClosesItsBrowser) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_FALSE(auth_.signing_in());
  host_.RunTasks();  // The Browser is closed from a task.
  EXPECT_EQ(port_.log.back(), "close-browser:300");
  EXPECT_TRUE(PageShows("login"));
}

TEST_F(DelegateOnboardingTest,
       TheCallbackFinishesTheSignInAndShowsTheNicknamePage) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const std::string state = [&] {
    // The state is the second 'x' run of the deterministic random source.
    return Base64UrlEncode(std::string(16, 'x'));
  }();
  http_.Answer(FakeHttp::Ok(
      R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
      OnboardingIdToken("auth0|abc", "ann@example.org", "ann@example.org") +
      R"(","expires_in":86400})"));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       state)
          .c_str(),
      &taken);
  EXPECT_TRUE(taken);
  EXPECT_TRUE(auth_.signed_in());
  // The unfinished account resumes at the nickname page; a name that is an
  // email address gives its part before the @ (Mac
  // SetNameViewController.swift:14-36).
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(JsonEq(R"("ann")", Member(LastPage(), "prefilled_name")));
  EXPECT_EQ(1, host_.create_calls) << "still no Phi window";
}

TEST_F(DelegateOnboardingTest,
       AnAccountWithoutANameLeavesTheNicknameFieldEmpty) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const std::string state = [&] {
    // The state is the second 'x' run of the deterministic random source.
    return Base64UrlEncode(std::string(16, 'x'));
  }();
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
                   OnboardingIdToken("auth0|abc", "", "ann@example.org") +
                   R"(","expires_in":86400})"));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       state)
          .c_str(),
      &taken);
  EXPECT_TRUE(taken);
  EXPECT_TRUE(auth_.signed_in());
  // No name: the field stays empty, the email is not used (Mac
  // SetNameViewController.swift:14-36).
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(JsonEq(R"("")", Member(LastPage(), "prefilled_name")));
  EXPECT_EQ(1, host_.create_calls) << "still no Phi window";
}

// A taken callback hides the sign-in Browser before the framework
// loads a new tab page into it; the exchange still runs and the Browser
// closes when it ends.
TEST_F(DelegateOnboardingTest, TheCallbackHidesTheSignInBrowser) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  host_.RunTasks();
  CommittedIn(300, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presented_instance(window_.shell()), 300);
  http_.hold = true;  // The exchange is under way.
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  EXPECT_TRUE(taken);
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(window_.shell()), 0);
  EXPECT_TRUE(auth_.signing_in()) << "the exchange is still running";
  EXPECT_EQ(shell_.login_browser(), 300) << "it closes when the sign-in ends";
}

TEST_F(DelegateOnboardingTest, ARefusalAtTheCallbackHidesTheSignInBrowser) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  host_.RunTasks();
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?error=access_denied&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  EXPECT_TRUE(taken);
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(window_.shell()), 0);
  EXPECT_EQ(port_.log.back(), "close-browser:300");
}

// The framework calls OnAuthCallbackUrl from inside the navigation throttle
// of the sign-in Browser's own tab (phi_framework_api.h: "return fast, defer
// the work"). Closing that Browser there destroys the navigation under the
// throttle; the release build then crashed when the user declined. A refusal
// ends the sign-in at once, so its close must wait for a task.
TEST_F(DelegateOnboardingTest,
       ARefusalClosesTheSignInBrowserOnlyAfterTheCallbackReturned) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  host_.RunTasks();
  port_.log.clear();
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?error=access_denied&error_description=User%20did%20not%20authorize"
       "&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  EXPECT_TRUE(taken);
  EXPECT_EQ(std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
            port_.log.end())
      << "closed inside the framework's callback";
  // The failure shows at once (Mac LoginViewController.swift:411-425).
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_TRUE(PageShows("signingIn"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPage(), "sign_in_failed")));
  host_.RunTasks();
  EXPECT_NE(std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
            port_.log.end());
}

// The same when the code exchange ends before the callback returns (an HTTP
// client may answer at once), whether it fails or succeeds.
class DelegateOnboardingExchangeTest : public DelegateOnboardingTest {
 protected:
  void ExchangeEndsInsideTheCallback(const std::string& token_answer) {
    StartOnboarding();
    PageSends(R"({"v":1,"type":"onb_sign_in"})");
    framework_.RequestedBrowser(300, port_.incognito_token);
    host_.RunTasks();
    port_.log.clear();
    http_.Answer(FakeHttp::Ok(token_answer));
    bool taken = false;
    delegate_.OnAuthCallbackUrl(
        ("com.example.App://auth.example.test/macos/com.example.App/callback"
         "?code=C&state=" +
         Base64UrlEncode(std::string(16, 'x')))
            .c_str(),
        &taken);
    EXPECT_TRUE(taken);
    EXPECT_FALSE(auth_.signing_in());
    EXPECT_EQ(
        std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
        port_.log.end())
        << "closed inside the framework's callback";
    host_.RunTasks();
    EXPECT_NE(
        std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
        port_.log.end());
  }
};

TEST_F(DelegateOnboardingExchangeTest,
       AFailedExchangeInsideTheCallbackClosesTheBrowserAfterIt) {
  ExchangeEndsInsideTheCallback(R"({"error":"invalid_grant"})");
  EXPECT_FALSE(auth_.signed_in());
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPage(), "sign_in_failed")));
}

TEST_F(DelegateOnboardingExchangeTest,
       ASignInFinishedInsideTheCallbackClosesTheBrowserAfterIt) {
  ExchangeEndsInsideTheCallback(
      R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
      OnboardingIdToken("auth0|abc", "Ann", "ann@example.org") +
      R"(","expires_in":86400})");
  EXPECT_TRUE(auth_.signed_in());
  EXPECT_TRUE(PageShows("setName"));
}

// Another attempt's callback is taken too, so the framework puts a new tab
// page into its tab all the same: the sign-in Browser is hidden as well.
TEST_F(DelegateOnboardingTest, ACallbackOfAnotherAttemptHidesTheSignInBrowser) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  host_.RunTasks();
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      "com.example.App://auth.example.test/macos/com.example.App/callback"
      "?code=C&state=other",
      &taken);
  EXPECT_TRUE(taken);
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(window_.shell()), 0);
}

// The fresh sign-in of the
// signed-in account opens its identity page in a Phi window of its own and
// leaves the onboarding's sign-in alone: no access change, no onboarding
// page, no authorize_url of the Account (so no 90 s wait). The callback
// reaches the session's fresh exchange (Mac AuthManager.swift:1018-1066).
TEST_F(DelegateOnboardingTest, TheFreshSignInRunsInAWindowOfItsOwn) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const std::string callback =
      "com.example.App://auth.example.test/macos/com.example.App/callback"
      "?code=C&state=" +
      Base64UrlEncode(std::string(16, 'x'));
  const std::string tokens =
      R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
      OnboardingIdToken("auth0|abc", "Ann", "ann@example.org") +
      R"(","expires_in":86400})";
  http_.Answer(FakeHttp::Ok(tokens));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(callback.c_str(), &taken);
  ASSERT_TRUE(auth_.signed_in());
  host_.RunTasks();
  const Access access = delegate_.access()->access();
  const size_t posts = host_.posts.size();
  const size_t requests = port_.log.size();

  ASSERT_NE(delegate_.fresh_sign_in(), nullptr);
  std::vector<AuthSession::FreshLoginOutcome> outcomes;
  delegate_.fresh_sign_in()->Begin(
      [&outcomes](AuthSession::FreshLoginOutcome outcome) {
        outcomes.push_back(outcome);
      });
  ASSERT_EQ(port_.log.size(), requests + 1);
  EXPECT_EQ(port_.log.back(), "request-incognito");
  const ShellId shell = framework_.RequestedBrowser(400, port_.incognito_token);
  EXPECT_NE(shell, 0);
  EXPECT_NE(shell, window_.shell());
  EXPECT_EQ(shell_.sign_in_shell(), shell);
  EXPECT_EQ(shell_.login_browser(), 0) << "not the onboarding's sign-in";
  for (const FakeShellHost::Task& task : host_.tasks) {
    EXPECT_LT(task.delay_ms, 1000) << "no 90 s wait (D-11)";
  }
  host_.RunTasks();
  // Its page has placed the Browser below the drag strip.
  shell_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"sign_in_area","x":0,"y":28,"width":640,"height":772})");
  CommittedIn(400, "https://auth.example.test/authorize");
  EXPECT_EQ(host_.presented_instance(shell), 400);

  http_.Answer(FakeHttp::Ok(tokens));
  taken = false;
  delegate_.OnAuthCallbackUrl(callback.c_str(), &taken);
  EXPECT_TRUE(taken);
  EXPECT_EQ(outcomes, (std::vector<AuthSession::FreshLoginOutcome>{
                          AuthSession::FreshLoginOutcome::kSignedIn}));
  host_.RunTasks();
  EXPECT_EQ(shell_.sign_in_shell(), 0);
  EXPECT_EQ(host_.closes.back(), shell);
  EXPECT_EQ(delegate_.access()->access(), access);
  EXPECT_EQ(host_.posts.size(), posts) << "the onboarding page is not told";
  EXPECT_TRUE(auth_.signed_in());
}

// The sign-in Browser loads the authorize address unseen; it is
// presented in the onboarding window once its tab has committed a web page,
// never for the new tab page.
class DelegateLoginViewTest : public DelegateOnboardingTest {
 protected:
  // Sign in pressed, the Browser `window` came and was sent to the
  // authorize address.
  void SignInWith(int64_t window) {
    PageSends(R"({"v":1,"type":"onb_sign_in"})");
    framework_.RequestedBrowser(window, port_.incognito_token);
    host_.RunTasks();
  }
};

TEST_F(DelegateLoginViewTest, TheSignInPageIsShownOnlyOnceItHasCommitted) {
  StartOnboarding();
  SignInWith(300);
  EXPECT_EQ(host_.presented_instance(window_.shell()), 0);
  CommittedIn(300, "chrome://newtab/");
  EXPECT_EQ(host_.presented_instance(window_.shell()), 0)
      << "the new tab page is never shown";
  CommittedIn(300, "https://auth.example.test/authorize?client_id=x");
  EXPECT_EQ(host_.presented_instance(window_.shell()), 300);
}

// "Go back and try again": the next Browser is unseen as well.
TEST_F(DelegateLoginViewTest, ASecondAttemptIsUnseenUntilItsCommit) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  delegate_.OnBrowserWindowClosing(300);
  SignInWith(310);
  EXPECT_NE(host_.presented_instance(window_.shell()), 310);
  CommittedIn(310, "https://auth.example.test/authorize");
  EXPECT_EQ(host_.presented_instance(window_.shell()), 310);
}

// A waiting state that has
// shown for 90 s offers the way back, and the sign-in goes on (Mac
// LoginViewController.swift:40, :400-409, :589-597 at f616b194; the button
// :611-621). Linux differs: the 90 s count only while the waiting
// state is what the sign-in area shows. The fake host keeps posted tasks
// with their delay: the test runs the 90 s ones when it says the time has
// come, late or not at all.
class DelegateSignInWaitTest : public DelegateLoginViewTest {
 protected:
  static constexpr int32_t kNinetySeconds = 90 * 1000;
  // As DelegateLoginViewTest::SignInWith, but the tasks run are the ones due
  // now: a 90 s task waits for the test.
  void SignInWith(int64_t window) {
    PageSends(R"({"v":1,"type":"onb_sign_in"})");
    framework_.RequestedBrowser(window, port_.incognito_token);
    RunTasksDueNow();
  }
  void RunTasksDueNow() {
    std::vector<FakeShellHost::Task> due;
    for (auto it = host_.tasks.begin(); it != host_.tasks.end();) {
      if (it->delay_ms != kNinetySeconds) {
        due.push_back(*it);
        it = host_.tasks.erase(it);
      } else {
        ++it;
      }
    }
    for (const FakeShellHost::Task& task : due) {
      task.fn(task.context);
    }
  }
  // The 90 s tasks posted so far and not run, oldest first.
  size_t Timeouts() const {
    return static_cast<size_t>(std::count_if(
        host_.tasks.begin(), host_.tasks.end(),
        [](const auto& task) { return task.delay_ms == kNinetySeconds; }));
  }
  // Runs the `index`-th pending 90 s task (oldest first), as the framework
  // would when its time came, however late.
  void TimeoutFires(size_t index = 0) {
    for (auto it = host_.tasks.begin(); it != host_.tasks.end(); ++it) {
      if (it->delay_ms == kNinetySeconds && index-- == 0) {
        const auto task = *it;
        host_.tasks.erase(it);
        task.fn(task.context);
        return;
      }
    }
    ADD_FAILURE() << "no such 90 s task";
  }
  // Runs every pending 90 s task.
  void AllTimeoutsFire() {
    while (Timeouts() != 0) {
      TimeoutFires();
    }
  }
  bool TimedOut() const {
    return Member(LastPage(), "sign_in_timed_out") == "true";
  }
  bool EverTimedOut(size_t from = 0) const {
    for (size_t i = from; i < host_.posts.size(); ++i) {
      if (Member(host_.posts[i].json, "sign_in_timed_out") == "true") {
        return true;
      }
    }
    return false;
  }
  bool Failed() const { return Member(LastPage(), "sign_in_failed") == "true"; }
  void Callback(const std::string& query) {
    bool taken = false;
    delegate_.OnAuthCallbackUrl(
        ("com.example.App://auth.example.test/macos/com.example.App/callback?" +
         query)
            .c_str(),
        &taken);
    ASSERT_TRUE(taken);
  }
  static std::string GoodQuery() {
    return "code=C&state=" + Base64UrlEncode(std::string(16, 'x'));
  }
  void TokensAnswer() {
    http_.Answer(FakeHttp::Ok(
        R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
        OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
        R"(","expires_in":86400})"));
  }
  size_t Closes(int64_t window) const {
    return static_cast<size_t>(
        std::count(port_.log.begin(), port_.log.end(),
                   "close-browser:" + std::to_string(window)));
  }
};

// Mac :409 + :589-597: before the identity page arrives, 90 s of waiting
// show the hint and the button; the waiting state stays (signingIn, not
// failed), the sign-in and its Browser stay, and it can still succeed.
TEST_F(DelegateSignInWaitTest, NinetySecondsOfWaitingOfferTheWayBack) {
  StartOnboarding();
  SignInWith(300);
  EXPECT_FALSE(TimedOut());
  ASSERT_EQ(Timeouts(), 1u);
  TimeoutFires();
  EXPECT_TRUE(TimedOut());
  EXPECT_TRUE(PageShows("signingIn"));
  EXPECT_FALSE(Failed());
  EXPECT_TRUE(auth_.signing_in());
  EXPECT_EQ(Closes(300), 0u);
  // The identity page arrives after all, and the user signs in.
  CommittedIn(300, "https://auth.example.test/authorize");
  EXPECT_FALSE(TimedOut()) << "the hint goes as the page shows";
  TokensAnswer();
  Callback(GoodQuery());
  EXPECT_TRUE(auth_.signed_in());
  EXPECT_TRUE(PageShows("setName"));
}

// The way back after a timeout: ends the sign-in and shows the login page,
// as after a failure (Mac :611-621).
TEST_F(DelegateSignInWaitTest, TheButtonAfterATimeoutEndsTheSignIn) {
  StartOnboarding();
  SignInWith(300);
  TimeoutFires();
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_FALSE(auth_.signing_in());
  host_.RunTasks();  // The Browser is closed from a task.
  EXPECT_EQ(Closes(300), 1u);
  EXPECT_TRUE(PageShows("login"));
  EXPECT_FALSE(TimedOut());
  EXPECT_FALSE(Failed());
}

// The sign-in ends before 90 s; the timer's task later changes
// nothing (Mac :414-416).
TEST_F(DelegateSignInWaitTest, ASuccessBeforeNinetySecondsLeavesNoTimer) {
  StartOnboarding();
  SignInWith(300);
  TokensAnswer();
  Callback(GoodQuery());  // Straight back: the Browser never showed.
  ASSERT_TRUE(PageShows("setName"));
  const size_t posts = host_.posts.size();
  AllTimeoutsFire();
  EXPECT_EQ(host_.posts.size(), posts) << "nothing is told to the page";
  EXPECT_TRUE(PageShows("setName"));
}

TEST_F(DelegateSignInWaitTest, AFailureBeforeNinetySecondsLeavesNoTimer) {
  StartOnboarding();
  SignInWith(300);
  Callback("error=access_denied&state=" +
           Base64UrlEncode(std::string(16, 'x')));
  ASSERT_TRUE(Failed());
  const size_t posts = host_.posts.size();
  AllTimeoutsFire();
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_FALSE(EverTimedOut());
}

TEST_F(DelegateSignInWaitTest, ACancelBeforeNinetySecondsLeavesNoTimer) {
  StartOnboarding();
  SignInWith(300);
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  const size_t posts = host_.posts.size();
  AllTimeoutsFire();
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_TRUE(PageShows("login"));
}

// Mac's attempt id (:400-407): "Go back and try again" and a
// second attempt; the first attempt's task cannot show the hint for the
// second, which has its own 90 s.
TEST_F(DelegateSignInWaitTest, TheFirstAttemptsTimerCannotShowTheSecondsHint) {
  StartOnboarding();
  SignInWith(300);
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  delegate_.OnBrowserWindowClosing(300);
  SignInWith(310);
  ASSERT_EQ(Timeouts(), 2u);
  TimeoutFires(0);  // The first attempt's, however late.
  EXPECT_FALSE(EverTimedOut());
  TimeoutFires(0);  // The second attempt's own.
  EXPECT_TRUE(TimedOut());
}

// Linux differs: the identity page commits at 89.9 s: no
// hint over a visible page.
TEST_F(DelegateSignInWaitTest, TheIdentityPageBeforeTheTimeoutShowsNoHint) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.presented_instance(window_.shell()), 300);
  AllTimeoutsFire();  // The task was posted; its time comes.
  EXPECT_FALSE(EverTimedOut());
  EXPECT_EQ(Timeouts(), 0u) << "no timer while the user types";
}

// Waiting, the identity page (minutes of typing), the callback,
// waiting again: the second waiting phase has its own full 90 s.
TEST_F(DelegateSignInWaitTest, TheExchangeAfterTheCallbackHasItsOwnTimer) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  http_.hold = true;  // The token exchange will take its time.
  Callback(GoodQuery());
  ASSERT_TRUE(auth_.signing_in());
  ASSERT_EQ(Timeouts(), 2u) << "the first phase's, and a fresh one";
  TimeoutFires(0);  // The first phase's task, long due.
  EXPECT_FALSE(EverTimedOut());
  TimeoutFires(0);
  EXPECT_TRUE(TimedOut());
  EXPECT_TRUE(PageShows("signingIn"));
}

// A callback that comes before the identity page ever
// showed does not leave the waiting state, so it is not a new entry: the
// first 90 s go on.
TEST_F(DelegateSignInWaitTest, ACallbackBeforeThePageShowedKeepsTheCount) {
  StartOnboarding();
  SignInWith(300);
  http_.hold = true;
  Callback(GoodQuery());
  EXPECT_EQ(Timeouts(), 1u);
  TimeoutFires();
  EXPECT_TRUE(TimedOut());
}

// A failure while the hint shows: one hint, one button (the
// failure's), and the button works once.
TEST_F(DelegateSignInWaitTest, AFailureWhileTheHintShowsIsOneFailure) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  http_.hold = true;
  Callback(GoodQuery());
  TimeoutFires(1);
  ASSERT_TRUE(TimedOut());
  http_.Release(0, FakeHttp::Status(500, "{}"));  // The exchange fails.
  EXPECT_TRUE(Failed());
  EXPECT_FALSE(TimedOut()) << "the failure's state alone";
  EXPECT_TRUE(PageShows("signingIn"));
  delegate_.OnBrowserWindowClosing(300);  // The failure closed it.
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_TRUE(PageShows("login"));
  const size_t closes = Closes(300);
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_EQ(Closes(300), closes) << "nothing more to end";
  EXPECT_TRUE(PageShows("login"));
  EXPECT_FALSE(Failed());
}

// After the button, a callback or a token answer that arrives
// later changes nothing (CancelSignIn forgets the attempt in the session
// and clears the delegate's authorize address; OnAuthChanged needs both).
TEST_F(DelegateSignInWaitTest, ATokenAnswerAfterTheButtonChangesNothing) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  http_.hold = true;
  Callback(GoodQuery());
  TimeoutFires(1);
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  ASSERT_TRUE(PageShows("login"));
  const size_t posts = host_.posts.size();
  http_.Release(0,
                FakeHttp::Ok(R"({"access_token":"AT","refresh_token":"RT",)"
                             R"("id_token":")" +
                             OnboardingIdToken("auth0|abc", "Ann", "a@x.org") +
                             R"(","expires_in":86400})"));
  EXPECT_FALSE(auth_.signed_in());
  EXPECT_EQ(host_.posts.size(), posts);
  AllTimeoutsFire();
  EXPECT_EQ(host_.posts.size(), posts);
}

TEST_F(DelegateSignInWaitTest, ACallbackAfterTheButtonChangesNothing) {
  StartOnboarding();
  SignInWith(300);
  TimeoutFires();
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  const size_t posts = host_.posts.size();
  TokensAnswer();
  Callback(GoodQuery());
  EXPECT_FALSE(auth_.signed_in());
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_TRUE(PageShows("login"));
}

// The onboarding window closes while waiting (here a guest's
// login window, which the user may close): the task later shows
// nothing, and a window opened again starts without the hint.
TEST_F(DelegateSignInWaitTest, AClosedWindowsTimerShowsNothingLater) {
  SaveGuestChoice();
  delegate_.EnableAccess({"chrome"});
  delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate_.OnProfileLoaded("Default");
  shell_.RequestSignIn();
  shell_.OnShellPageReady(window_.shell());
  SignInWith(300);
  shell_.OnShellCloseRequested(window_.shell());
  ASSERT_EQ(window_.shell(), 0);
  AllTimeoutsFire();
  shell_.RequestSignIn();
  shell_.OnShellPageReady(window_.shell());
  EXPECT_FALSE(TimedOut());
  EXPECT_TRUE(PageShows("login"));
}

// After the hint: the window closes while the hint shows; a
// window opened again starts without it (the window keeps its view).
TEST_F(DelegateSignInWaitTest, AWindowClosedWithTheHintReopensWithout) {
  SaveGuestChoice();
  delegate_.EnableAccess({"chrome"});
  delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate_.OnProfileLoaded("Default");
  shell_.RequestSignIn();
  shell_.OnShellPageReady(window_.shell());
  SignInWith(300);
  TimeoutFires();
  ASSERT_TRUE(TimedOut());
  shell_.OnShellCloseRequested(window_.shell());
  ASSERT_EQ(window_.shell(), 0);
  shell_.RequestSignIn();
  shell_.OnShellPageReady(window_.shell());
  EXPECT_FALSE(TimedOut());
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_TRUE(PageShows("signingIn"));
  EXPECT_FALSE(TimedOut());
}

// The sign-in Browser goes while its page shows (it crashed): the
// waiting state shows again, so a fresh 90 s run.
TEST_F(DelegateSignInWaitTest, ASignInBrowserThatGoesStartsAFreshWait) {
  StartOnboarding();
  SignInWith(300);
  CommittedIn(300, "https://auth.example.test/authorize");
  AllTimeoutsFire();
  ASSERT_FALSE(EverTimedOut());
  delegate_.OnBrowserWindowClosing(300);
  ASSERT_EQ(Timeouts(), 1u);
  TimeoutFires();
  EXPECT_TRUE(TimedOut());
  EXPECT_TRUE(PageShows("signingIn"));
}

// The profile menu's "Sign in" for a guest is the same page and
// the same sign-in path (OnboardingActions::SignIn), so the same rule.
TEST_F(DelegateSignInWaitTest, AGuestsSignInHasTheSameNinetySeconds) {
  SaveGuestChoice();
  delegate_.EnableAccess({"chrome"});
  delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate_.OnProfileLoaded("Default");
  shell_.RequestSignIn();
  shell_.OnShellPageReady(window_.shell());
  SignInWith(300);
  TimeoutFires();
  EXPECT_TRUE(TimedOut());
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_TRUE(PageShows("login"));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
}

TEST_F(DelegateOnboardingTest, ABadNicknameStaysOnThePageAndIsNotSaved) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
                   OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
                   R"(","expires_in":86400})"));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  ASSERT_TRUE(PageShows("setName"));
  PageSends(R"({"v":1,"type":"onb_name","text":"   "})");
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(JsonEq(R"("failed")", Member(LastPage(), "name_status")));
  PageSends(R"({"v":1,"type":"onb_name","text":")" + std::string(101, 'a') +
            R"("})");
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_EQ(OpenGlobalPreferences(root_.string())->LoginPhase("auth0|abc"), 1)
      << "a refused name moves the phase on no further";
  PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
  EXPECT_TRUE(PageShows("layout"));
  EXPECT_EQ(OpenGlobalPreferences(root_.string())->LoginPhase("auth0|abc"), 3);
}

// The name step saves a changed name at the
// account service (Mac SetNameViewController.swift:144-212) over the
// account's HTTP client, the page saving meanwhile; a failure keeps the page,
// a success keeps the profile, renews the session and goes on.
class DelegateNicknameSaveTest : public DelegateOnboardingTest {
 protected:
  void SetUp() override {
    DelegateOnboardingTest::SetUp();
    name_http_.hold = true;
    delegate_.SetAvatarHttpForTest(&name_http_);
  }
  void SignInAsAnn() {
    StartOnboarding();
    PageSends(R"({"v":1,"type":"onb_sign_in"})");
    http_.Answer(FakeHttp::Ok(
        R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
        OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
        R"(","expires_in":86400})"));
    bool taken = false;
    delegate_.OnAuthCallbackUrl(
        ("com.example.App://auth.example.test/macos/com.example.App/callback"
         "?code=C&state=" +
         Base64UrlEncode(std::string(16, 'x')))
            .c_str(),
        &taken);
    ASSERT_TRUE(PageShows("setName"));
  }
  bool NameStatus(const std::string& status) const {
    return Member(LastPage(), "name_status") == "\"" + status + "\"";
  }
  int Phase() const {
    return OpenGlobalPreferences(root_.string())->LoginPhase("auth0|abc");
  }
  FakeHttp name_http_;
};

TEST_F(DelegateNicknameSaveTest, AChangedNameIsSavedOnceWhileThePageWaits) {
  SignInAsAnn();
  PageSends(R"({"v":1,"type":"onb_name","text":"Bea"})");
  ASSERT_EQ(1u, name_http_.requests.size());
  EXPECT_EQ("PUT", name_http_.requests[0].method);
  EXPECT_NE(std::string::npos,
            name_http_.requests[0].url.find("/api/auth/profile"));
  EXPECT_EQ(R"({"name":"Bea"})", name_http_.requests[0].body);
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(NameStatus("saving"));
  // A second press while it runs sends nothing.
  PageSends(R"({"v":1,"type":"onb_name","text":"Bea"})");
  EXPECT_EQ(1u, name_http_.requests.size());
  EXPECT_EQ(1, Phase());
}

TEST_F(DelegateNicknameSaveTest, AFailureKeepsThePageAndShowsIt) {
  SignInAsAnn();
  PageSends(R"({"v":1,"type":"onb_name","text":"Bea"})");
  name_http_.Release(0, FakeHttp::Status(500, "{}"));
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(NameStatus("failed"));
  EXPECT_EQ(1, Phase());
  // The press can be made again.
  PageSends(R"({"v":1,"type":"onb_name","text":"Bea"})");
  EXPECT_EQ(2u, name_http_.requests.size());
  EXPECT_TRUE(NameStatus("saving"));
}

TEST_F(DelegateNicknameSaveTest, ASuccessKeepsTheProfileRenewsAndGoesOn) {
  SignInAsAnn();
  PageSends(R"({"v":1,"type":"onb_name","text":"Bea"})");
  // The renewal's refresh: the tenant's new id token carries the new name.
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"AT2","id_token":")" +
                   OnboardingIdToken("auth0|abc", "Bea", "a@example.org") +
                   R"(","expires_in":86400})"));
  name_http_.Release(
      0, FakeHttp::Ok(R"({"code":0,"message":"ok","data":{"id":1,"auth0_id":)"
                      R"("auth0|abc","email":"a@example.org","name":"Bea",)"
                      R"("picture":"p","last_login":"l","created_at":"c"}})"));
  EXPECT_TRUE(PageShows("layout"));
  EXPECT_TRUE(NameStatus("idle"));
  EXPECT_EQ(3, Phase());
  EXPECT_EQ("Bea", auth_.user().name) << "the session was renewed";
  std::string avatar_url;
  const std::optional<std::string> kept =
      ReadFeedbackFile(FeedbackAccountDir(root_.string(), "auth0|abc") + "/" +
                       kAccountProfileFile);
  if (!kept.has_value()) {
    FAIL() << "no kept profile";
  }
  const std::optional<AccountProfile> profile =
      ParseKeptProfile(*kept, &avatar_url);
  if (!profile.has_value()) {
    FAIL() << "the kept profile does not parse";
  }
  EXPECT_EQ("Bea", profile->name);
}

// The layout page between the name and the last page (Mac
// OnboardingWindowController.swift:73-90, :337-348; phases
// LoginController.swift:87-95). Next stores the choice, writes phase 5 and
// shows the last page; Back stores no layout and writes the earlier page's
// phase.
class DelegateLayoutStepTest : public DelegateOnboardingTest {
 protected:
  void ReachLayout() {
    StartOnboarding();
    PageSends(R"({"v":1,"type":"onb_sign_in"})");
    http_.Answer(FakeHttp::Ok(
        R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
        OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
        R"(","expires_in":86400})"));
    bool taken = false;
    delegate_.OnAuthCallbackUrl(
        ("com.example.App://auth.example.test/macos/com.example.App/callback"
         "?code=C&state=" +
         Base64UrlEncode(std::string(16, 'x')))
            .c_str(),
        &taken);
    ASSERT_TRUE(PageShows("setName"));
    PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
    ASSERT_TRUE(PageShows("layout"));
  }
  int Phase() const {
    return OpenGlobalPreferences(root_.string())->LoginPhase("auth0|abc");
  }
  // The stored layout name, or "" when the file has no such key.
  std::string StoredLayout() const {
    std::ifstream in(root_ / "Phi" / "PhiPreferences.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
    const std::string* name = dict ? dict->FindString("layoutMode") : nullptr;
    return name ? *name : "";
  }
  bool IslandOffCall() const {
    for (const auto& call : host_.island_enabled) {
      if (!call.second) {
        return true;
      }
    }
    return false;
  }
};

TEST_F(DelegateLayoutStepTest, NothingIsStoredBeforeNext) {
  ReachLayout();
  EXPECT_EQ("", StoredLayout());
  EXPECT_EQ(3, Phase());
}

TEST_F(DelegateLayoutStepTest, NextWithPerformanceStoresAppliesAndGoesOn) {
  ReachLayout();
  PageSends(R"({"v":1,"type":"onb_layout","text":"performance"})");
  EXPECT_TRUE(PageShows("nextSteps"));
  EXPECT_EQ("performance", StoredLayout());
  EXPECT_EQ(5, Phase());
  EXPECT_EQ(LayoutMode::kPerformance, shell_.layout_mode());
  // The window that opens after the last page starts in Performance: the
  // island (rule 62) is not switched off for it.
  host_.island_enabled.clear();
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  host_.RunTasks();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_FALSE(IslandOffCall());
}

TEST_F(DelegateLayoutStepTest, NextWithBalancedStoresBalanced) {
  ReachLayout();
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  EXPECT_TRUE(PageShows("nextSteps"));
  EXPECT_EQ("balanced", StoredLayout());
  EXPECT_EQ(5, Phase());
  EXPECT_EQ(LayoutMode::kBalanced, shell_.layout_mode());
  // Guard for the Performance test above: under Balanced the new window's
  // island IS switched off, so that test's check can fail.
  host_.island_enabled.clear();
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  host_.RunTasks();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_TRUE(IslandOffCall());
}

TEST_F(DelegateLayoutStepTest, OnlyTheTwoBuiltLayoutsAreAccepted) {
  ReachLayout();
  for (const char* json : {
           R"({"v":1,"type":"onb_layout","text":"comfortable"})",
           R"({"v":1,"type":"onb_layout","text":""})",
           R"({"v":1,"type":"onb_layout"})",
       }) {
    PageSends(json);
    EXPECT_TRUE(PageShows("layout")) << json;
    EXPECT_EQ("", StoredLayout()) << json;
    EXPECT_EQ(3, Phase()) << json;
  }
}

TEST_F(DelegateLayoutStepTest, TheChoiceIsNotActedOnFromAnotherPage) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_layout","text":"performance"})");
  EXPECT_TRUE(PageShows("login"));
  EXPECT_EQ("", StoredLayout());
  EXPECT_NE(LayoutMode::kPerformance, shell_.layout_mode());
}

TEST_F(DelegateLayoutStepTest, BackFromTheLayoutPageWritesOneAndShowsTheName) {
  ReachLayout();
  PageSends(R"({"v":1,"type":"onb_back"})");
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_EQ(1, Phase());
  EXPECT_EQ("", StoredLayout());
}

TEST_F(DelegateLayoutStepTest, BackFromTheLastPageWritesThreeAndShowsLayout) {
  ReachLayout();
  PageSends(R"({"v":1,"type":"onb_layout","text":"performance"})");
  ASSERT_TRUE(PageShows("nextSteps"));
  PageSends(R"({"v":1,"type":"onb_back"})");
  EXPECT_TRUE(PageShows("layout"));
  EXPECT_EQ(3, Phase());
  EXPECT_EQ("performance", StoredLayout()) << "Back stores nothing more";
}

TEST_F(DelegateLayoutStepTest, TheGuestStoresNoLayout) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  ASSERT_TRUE(PageShows("guestPrivacy"));
  PageSends(GuestMessage(true));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_EQ("", StoredLayout());
}

// The guest choice counts only from the confirmation view the
// client showed, with the consent; a message from any other page is dropped.
TEST_F(DelegateOnboardingTest, AGuestMessageWhileSigningInIsDropped) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  PageSends(GuestMessage(true));
  EXPECT_EQ(std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
            port_.log.end());
  EXPECT_EQ(1, host_.create_calls) << "no Phi window";
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
}

TEST_F(DelegateOnboardingTest, AGuestMessageNeedsTheViewAndTheConsent) {
  StartOnboarding();
  PageSends(GuestMessage(true));  // The login page: no view shown yet.
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  EXPECT_TRUE(PageShows("guestPrivacy"));
  PageSends(GuestMessage(false));  // No consent.
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
  PageSends(GuestMessage(true));
  EXPECT_EQ(2, host_.create_calls);
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
}

// A sign-in that ends before its Browser arrives: the Browser, when it comes,
// is closed and never shown (it would be a blank off-the-record page over the
// onboarding page with no sign-in behind it).
class ArrivalAfterTheEndTest : public DelegateOnboardingTest {
 protected:
  void BrowserArrives() {
    framework_.RequestedBrowser(300, port_.incognito_token);
    host_.RunTasks();
  }
  void ExpectClosedNotShown() {
    for (const auto& present : host_.presents) {
      EXPECT_NE(present.window, 300) << "the stray Browser was shown";
    }
    EXPECT_EQ(shell_.login_browser(), 0);
    EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{300}));
  }
  // After the guest choice the onboarding window is on its way out as well
  // (it holds until the Phi window shows; the tasks here run its wait out):
  // closing the shell closes the Browser with it (rule 16).
  void ExpectNotShownAndGoneWithTheWindow(ShellId onboarding) {
    for (const auto& present : host_.presents) {
      EXPECT_NE(present.window, 300) << "the stray Browser was shown";
    }
    EXPECT_EQ(shell_.login_browser(), 0);
    EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), onboarding),
              host_.closes.end());
  }
};

TEST_F(ArrivalAfterTheEndTest, AfterCancel) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  BrowserArrives();
  ExpectClosedNotShown();
}

TEST_F(ArrivalAfterTheEndTest, AfterTheGuestChoice) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const ShellId onboarding = window_.shell();
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  PageSends(GuestMessage(true));
  BrowserArrives();
  ExpectNotShownAndGoneWithTheWindow(onboarding);
}

// A stray Browser no shell could hold (no onboarding window, no Phi window):
// closed from a task, not inside OnBrowserWindowCreated (shared ABI rule 2).
TEST_F(ArrivalAfterTheEndTest,
       WithNoShellItIsClosedFromATaskAndOnlyIfItIsThere) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  window_.Close();  // No window of any kind is left.
  host_.RunTasks();
  const size_t calls = port_.log.size();
  EXPECT_EQ(framework_.RequestedBrowser(300, port_.incognito_token), 0);
  EXPECT_EQ(port_.log.size(), calls) << "nothing is closed inside the callback";
  host_.RunTasks();
  ASSERT_GT(port_.log.size(), calls);
  EXPECT_EQ(port_.log.back(), "close-browser:300");
}

TEST_F(ArrivalAfterTheEndTest, WithNoShellItIsNotClosedIfItWentAlready) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  window_.Close();
  host_.RunTasks();
  const size_t calls = port_.log.size();
  framework_.RequestedBrowser(300, port_.incognito_token);
  delegate_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ(port_.log.size(), calls);
}

TEST_F(ArrivalAfterTheEndTest, AfterTheTenantRefused) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?error=access_denied&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  ASSERT_TRUE(taken);
  ASSERT_FALSE(auth_.signing_in());
  BrowserArrives();
  ExpectClosedNotShown();
}

TEST_F(DelegateOnboardingTest, CancellingShowsNoFailureOnTheWay) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const size_t before = host_.posts.size();
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  for (size_t i = before; i < host_.posts.size(); ++i) {
    EXPECT_NE(Member(host_.posts[i].json, "sign_in_failed"), "true")
        << "post " << i << ": " << host_.posts[i].json;
  }
}

TEST_F(DelegateOnboardingTest, ALinkOfThePageGoesToTheOpenerOneAtATime) {
  std::vector<std::string> spawned;
  LinkOpener links(
      &host_,
      [&spawned](const std::string& url) {
        spawned.push_back(url);
        return 99;
      },
      [](int) { return false; });
  delegate_.SetLinkOpener(&links);
  StartOnboarding();
  PageSends(
      R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/terms/"})");
  PageSends(
      R"({"v":1,"type":"onb_link","text":"http://phibrowser.com/privacy/"})");
  PageSends(R"({"v":1,"type":"onb_link","text":"http://evil.example/"})");
  EXPECT_EQ(spawned,
            (std::vector<std::string>{"http://phibrowser.com/terms/"}));
}

TEST_F(DelegateOnboardingTest, ASecondSignInWhileOneIsUnderWayIsIgnored) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  const size_t requests = port_.log.size();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_EQ(port_.log.size(), requests) << "no second Browser is asked for";
  EXPECT_NE(Member(LastPage(), "sign_in_failed"), "true")
      << "the sign-in under way is not shown as failed";
  EXPECT_TRUE(auth_.signing_in());
}

TEST_F(DelegateOnboardingTest, TheLastPageCannotGrantAccessWithoutAnAccount) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":true})");
  EXPECT_EQ(Access::kLoginRequired, delegate_.access()->access());
  EXPECT_EQ(1, host_.create_calls) << "no Phi window";
}

TEST_F(DelegateOnboardingTest,
       ContinuingAsAGuestOpensAPhiWindowThenClosesTheOnboarding) {
  StartOnboarding();
  const ShellId onboarding = window_.shell();
  framework_.ChromiumBrowser(100);  // The start-up Browser, held.
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  PageSends(GuestMessage(true));
  EXPECT_EQ(2, host_.create_calls) << "the Phi window, after the onboarding";
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())->GuestModeEnabled());
  EXPECT_TRUE(host_.closes.empty())
      << "the Phi window has no Browser yet: the onboarding window stays";
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  // The Browser the Phi window asked for arrives and is shown.
  const ShellId phi = host_.shows.back();
  framework_.RequestedBrowser(500, 1);
  ASSERT_EQ(host_.closes.size(), 1u);
  EXPECT_EQ(host_.closes[0], onboarding);
  EXPECT_NE(host_.closes[0], phi);
  EXPECT_EQ(window_.shell(), 0);
}

TEST_F(DelegateOnboardingTest,
       TheUserClosingTheWindowQuitsWhileAccessIsWithheld) {
  StartOnboarding();
  const ShellId onboarding = window_.shell();
  framework_.ChromiumBrowser(100);
  shell_.OnShellCloseRequested(onboarding);
  EXPECT_EQ(1, host_.quit_requests);
}

// Guard: the first login, then a sign-out, unchanged.
TEST_F(DelegateOnboardingTest, SignOutShowsTheOnboardingWindowAgain) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
                   OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
                   R"(","expires_in":86400})"));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  host_.RunTasks();  // The wait for the Phi window's Browser ends.
  EXPECT_EQ(window_.shell(), 0);
  delegate_.access()->SignOut();
  EXPECT_NE(window_.shell(), 0) << "the onboarding window is back";
  EXPECT_EQ(host_.kinds[window_.shell()], phi_framework::kShellKindOnboarding);
}

// --- A guest signs in from the avatar menu (Mac
// AppController+Menu.swift:2472-2482, LoginController.swift:159-203). ---

class GuestSignInDelegateTest : public DelegateOnboardingTest {
 protected:
  // A guest's start: a Phi window, no onboarding window. Returns the Phi
  // window.
  ShellId StartAsGuest() {
    SaveGuestChoice();
    delegate_.EnableAccess({"chrome"});
    delegate_.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate_.OnProfileLoaded("Default");
    EXPECT_EQ(Access::kGuest, delegate_.access()->access());
    EXPECT_EQ(window_.shell(), 0);
    EXPECT_EQ(1, host_.create_calls);
    return host_.shows.front();
  }
  // "Sign in" of the avatar menu; the login page is up and ready.
  void ChooseSignIn() {
    shell_.RequestSignIn();
    ASSERT_NE(window_.shell(), 0);
    shell_.OnShellPageReady(window_.shell());
  }
  void SignInCompletes(const std::string& sub) {
    http_.Answer(FakeHttp::Ok(
        R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
        OnboardingIdToken(sub, "Ann", "a@example.org") +
        R"(","expires_in":86400})"));
    bool taken = false;
    delegate_.OnAuthCallbackUrl(
        ("com.example.App://auth.example.test/macos/com.example.App/callback"
         "?code=C&state=" +
         Base64UrlEncode(std::string(16, 'x')))
            .c_str(),
        &taken);
    ASSERT_TRUE(taken);
  }
  bool Closed(ShellId shell) const {
    return std::find(host_.closes.begin(), host_.closes.end(), shell) !=
           host_.closes.end();
  }
  bool GuestPreference() const {
    return OpenGlobalPreferences(root_.string())->GuestModeEnabled();
  }
  // The guest's Phi window gets its Browser.
  void GuestBrowserArrives(ShellId phi) {
    ASSERT_EQ(phi, framework_.RequestedBrowser(kGuestBrowser, 1));
  }
  // The guest's Browser, closed with its window, goes; the wait for it ends
  // from a task.
  void GuestBrowserGoes() {
    delegate_.OnBrowserWindowClosing(kGuestBrowser);
    host_.RunTasks();
  }
  static constexpr int64_t kGuestBrowser = 500;
};

TEST_F(GuestSignInDelegateTest, SignInOpensTheLoginPageBesideThePhiWindow) {
  const ShellId phi = StartAsGuest();
  ChooseSignIn();
  EXPECT_EQ(host_.kinds[window_.shell()], phi_framework::kShellKindOnboarding);
  EXPECT_TRUE(host_.last_activate);
  EXPECT_TRUE(PageShows("login"));
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPage(), "guest_offered")))
      << LastPage();
  EXPECT_FALSE(Closed(phi));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(GuestPreference());
  // The page's sign-in starts as at a first login.
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_TRUE(auth_.signing_in());
  EXPECT_TRUE(PageShows("signingIn"));
}

TEST_F(GuestSignInDelegateTest, ClosingTheLoginWindowEndsTheSignInAndNoMore) {
  const ShellId phi = StartAsGuest();
  ChooseSignIn();
  const ShellId onboarding = window_.shell();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  framework_.RequestedBrowser(300, port_.incognito_token);
  shell_.OnShellCloseRequested(onboarding);
  EXPECT_EQ(0, host_.quit_requests);
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_FALSE(auth_.signed_in());
  host_.RunTasks();  // The Browser is closed from a task.
  EXPECT_NE(std::find(port_.log.begin(), port_.log.end(), "close-browser:300"),
            port_.log.end());
  EXPECT_TRUE(Closed(onboarding));
  EXPECT_FALSE(Closed(phi));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(GuestPreference());
  // "Sign in" can be chosen again and starts afresh.
  ChooseSignIn();
  EXPECT_NE(window_.shell(), onboarding);
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_TRUE(auth_.signing_in());
}

TEST_F(GuestSignInDelegateTest, AFinishedAccountTakesOverFromTheGuest) {
  OpenGlobalPreferences(root_.string())
      ->SetLoginPhase("auth0|abc", kLoginPhaseDone);
  const ShellId phi = StartAsGuest();
  GuestBrowserArrives(phi);
  ChooseSignIn();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  port_.log.clear();
  SignInCompletes("auth0|abc");
  // The account waits for the guest's Browser to be gone.
  EXPECT_NE(Access::kSignedIn, delegate_.access()->access());
  EXPECT_EQ(std::find(port_.log.begin(), port_.log.end(), "consume-discard"),
            port_.log.end());
  GuestBrowserGoes();
  EXPECT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_FALSE(GuestPreference());
  EXPECT_TRUE(Closed(phi)) << "the guest's window is gone";
  EXPECT_EQ(3, host_.create_calls) << "a Phi window of the account";
  const auto at = [&](const std::string& entry) {
    return std::find(port_.log.begin(), port_.log.end(), entry) -
           port_.log.begin();
  };
  ASSERT_LT(at("mark-discard"), static_cast<long>(port_.log.size()));
  ASSERT_LT(at("consume-discard"), static_cast<long>(port_.log.size()));
  EXPECT_LT(at("mark-discard"), at("consume-discard"));
}

// Mac LoginController.swift:511-560 (completeCurrentLogin
// only at the end of the flow): on a new account's pages the user is still a
// guest, with the guest's window, and nothing shows the account.
TEST_F(GuestSignInDelegateTest, ANewAccountsPagesLeaveTheGuestAGuest) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  const ShellId phi = StartAsGuest();
  GuestBrowserArrives(phi);
  ChooseSignIn();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  SignInCompletes("auth0|new");
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_FALSE(Closed(phi));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(GuestPreference());
  EXPECT_EQ(2, host_.create_calls) << "no Phi window of the account yet";
  // Nothing shows the account: the footer (the avatar menu, the feedback
  // button) and the settings window's Account page say guest.
  for (const FakeShellHost::Post& post : host_.posts) {
    EXPECT_EQ(post.json.find(R"("account":"signed_in")"), std::string::npos)
        << post.json;
  }
  settings.Open();
  shell_.OnShellPageReady(settings.shell());
  EXPECT_TRUE(JsonEq(R"("guest")", Member(host_.posts.back().json, "account")));

  PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
  EXPECT_TRUE(PageShows("layout"));
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  EXPECT_TRUE(PageShows("nextSteps"));
  EXPECT_FALSE(Closed(phi));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());

  // The last page: the guest's window goes under the discard mark, the
  // account's comes.
  port_.log.clear();
  const int created = host_.create_calls;
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  EXPECT_TRUE(Closed(phi));
  EXPECT_EQ(created, host_.create_calls) << "not before the Browser is gone";
  EXPECT_EQ(std::find(port_.log.begin(), port_.log.end(), "consume-discard"),
            port_.log.end());
  GuestBrowserGoes();
  EXPECT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_FALSE(GuestPreference());
  EXPECT_TRUE(Closed(phi));
  EXPECT_EQ(created + 1, host_.create_calls) << "a Phi window of the account";
  const auto at = [&](const std::string& entry) {
    return std::find(port_.log.begin(), port_.log.end(), entry) -
           port_.log.begin();
  };
  ASSERT_LT(at("mark-discard"), static_cast<long>(port_.log.size()));
  ASSERT_LT(at("consume-discard"), static_cast<long>(port_.log.size()));
  EXPECT_LT(at("mark-discard"), at("consume-discard"));
}

// Mac LoginController.swift:194-203 (the close cancels the web sign-in only)
// and OnboardingWindowController.swift:173-198 (a new login window finds the
// credentials and shows the account's page).
TEST_F(GuestSignInDelegateTest, ClosingAtTheNamePageIsACancelAndSignInResumes) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  const ShellId phi = StartAsGuest();
  ChooseSignIn();
  const ShellId onboarding = window_.shell();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  SignInCompletes("auth0|new");
  ASSERT_TRUE(PageShows("setName"));

  shell_.OnShellCloseRequested(onboarding);
  EXPECT_EQ(0, host_.quit_requests);
  EXPECT_TRUE(Closed(onboarding));
  EXPECT_FALSE(Closed(phi));
  EXPECT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(GuestPreference());
  EXPECT_TRUE(auth_.signed_in()) << "kept for this run, uncommitted";
  // Nothing shows the kept account: the footer and the settings window's
  // Account page say guest.
  for (const FakeShellHost::Post& post : host_.posts) {
    EXPECT_EQ(post.json.find(R"("account":"signed_in")"), std::string::npos)
        << post.json;
  }
  settings.Open();
  shell_.OnShellPageReady(settings.shell());
  EXPECT_TRUE(JsonEq(R"("guest")", Member(host_.posts.back().json, "account")));
  settings.Close();

  ChooseSignIn();
  EXPECT_NE(window_.shell(), onboarding);
  EXPECT_TRUE(PageShows("setName"));
  EXPECT_TRUE(JsonEq(R"("Ann")", Member(LastPage(), "prefilled_name")))
      << LastPage();
  EXPECT_FALSE(auth_.signing_in()) << "no new web sign-in";
  PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  host_.RunTasks();  // The guest's window had no Browser to wait for.
  EXPECT_EQ(Access::kSignedIn, delegate_.access()->access());
  EXPECT_TRUE(Closed(phi));
}

// The real order: the user became a guest at the
// onboarding window, which closed once the Phi window showed its Browser.
TEST_F(GuestSignInDelegateTest, AfterAGuestEntryTheLoginPageOffersNoGuestMode) {
  StartOnboarding();
  framework_.ChromiumBrowser(100);
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  PageSends(GuestMessage(true));
  framework_.RequestedBrowser(500, 1);
  host_.RunTasks();
  ASSERT_EQ(window_.shell(), 0);
  ChooseSignIn();
  EXPECT_TRUE(PageShows("login"));
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPage(), "guest_offered")))
      << LastPage();
}

TEST_F(GuestSignInDelegateTest, AGuestWhoDidNotAskCannotStartASignIn) {
  StartAsGuest();
  // An onboarding window of the guest's own (any way it came up) whose page
  // asks for a sign-in: refused, as the access state did not ask.
  window_.Show(OnboardingPage::kLogin);
  shell_.OnShellPageReady(window_.shell());
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  EXPECT_FALSE(auth_.signing_in());
}

// "Sign out" on the settings window's Account page signs
// out; the settings window goes with the Phi windows and the onboarding
// window comes back (Mac AccountSettingViewController.swift:612-627).
TEST_F(DelegateOnboardingTest, TheSettingsWindowsSignOutReturnsToOnboarding) {
  SettingsWindow settings(&host_);
  delegate_.SetSettingsWindow(&settings);
  shell_.SetSettings(&settings);
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  http_.Answer(
      FakeHttp::Ok(R"({"access_token":"AT","refresh_token":"RT","id_token":")" +
                   OnboardingIdToken("auth0|abc", "Ann", "a@example.org") +
                   R"(","expires_in":86400})"));
  bool taken = false;
  delegate_.OnAuthCallbackUrl(
      ("com.example.App://auth.example.test/macos/com.example.App/callback"
       "?code=C&state=" +
       Base64UrlEncode(std::string(16, 'x')))
          .c_str(),
      &taken);
  PageSends(R"({"v":1,"type":"onb_name","text":"Ann"})");
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  host_.RunTasks();
  settings.Open();
  const ShellId shell = settings.shell();
  shell_.OnShellPageReady(shell);
  EXPECT_TRUE(
      JsonEq(R"("signedIn")", Member(host_.posts.back().json, "account")));
  shell_.OnShellPageMessage(shell, R"({"v":1,"type":"set_sign_out"})");
  host_.RunTasks();
  EXPECT_EQ(Access::kLoginRequired, delegate_.access()->access());
  EXPECT_EQ(settings.shell(), 0);
  EXPECT_TRUE(host_.dead.count(shell) != 0);
  EXPECT_NE(window_.shell(), 0) << "the onboarding window is back";
  shell_.SetSettings(nullptr);
}
#endif  // !defined(PHI_OSS_BUILD)

// "Delete Profile" in the app menu's Spaces submenu. Mac
// runs the one flow of the Profiles pane (AppController+Menu.swift:1149-1155,
// ProfileDeletionFlow, SyncedDeletionConfirmation.swift:73-132): the same
// confirmation, guards and failure alert, here in dialogs of the Phi window.
class MenuDeleteTest : public FormProfileTest {
 protected:
  ShellId StartWithWork() {
    shell_.SetOverlayPort(&overlay_);
    const ShellId phi = StartPhi();
    // The menu asks which Chromium commands are enabled; the delegate's
    // command host would ask the fake framework.
    shell_.SetCommandHost(&command_host_);
    shell_.OnOverlayReady(phi);
    port_.profiles_json = kWithWork;
    delegate_.OnProfileLoaded("Default");
    host_.RunTasks();
    return phi;
  }
  // The last overlay item of `kind` ("menu", "dialog") opened for `shell`.
  std::string LastOpen(ShellId shell, const std::string& kind) const {
    for (size_t i = overlay_.posts.size(); i-- > 0;) {
      const std::string& json = overlay_.posts[i].json;
      if (overlay_.posts[i].shell == shell &&
          json.find(R"("type":"open")") != std::string::npos &&
          json.find(R"("kind":")" + kind + "\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  size_t Opens(const std::string& kind) const {
    size_t count = 0;
    for (const auto& post : overlay_.posts) {
      count += post.json.find(R"("kind":")" + kind + "\"") != std::string::npos;
    }
    return count;
  }
  void Answer(ShellId shell,
              const std::string& kind,
              const std::string& type,
              const std::string& member) {
    const std::string open = LastOpen(shell, kind);
    ASSERT_FALSE(open.empty());
    shell_.OnOverlayMessage(
        shell, (R"({"v":1,"type":")" + type + R"(","id":)" +
                std::to_string(OverlayId(open)) + "," + member + "}")
                   .c_str());
    host_.RunTasks();
  }
  void AskToDelete(ShellId phi) {
    shell_.OnShellPageMessage(
        phi, R"({"v":1,"type":"app_menu","x":1,"y":1,"width":24,"height":24})");
    host_.RunTasks();
    Answer(phi, "menu", "choose", R"("item":"app_delete_profile:Profile 1")");
  }
  void Press(ShellId phi, const std::string& button) {
    Answer(phi, "dialog", "button", R"("button":")" + button + "\"");
  }
  FakeCommandHost command_host_;
  FakeOverlayPort overlay_;
};

TEST_F(MenuDeleteTest, TheRowAsksWithThePanesTextsAndDeleteDeletes) {
  const ShellId phi = StartWithWork();
  OpenSettings();
  AskToDelete(phi);
  const std::string dialog = LastOpen(phi, "dialog");
  EXPECT_NE(dialog.find("\"title\":\"Delete profile \xE2\x80\x9CWork"
                        "\xE2\x80\x9D?\""),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find(R"("body":"Cookies, history, extensions, and other )"
                        R"(browser data in this profile will be permanently )"
                        R"(removed.")"),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find(R"("label":"Cancel")"), std::string::npos);
  EXPECT_TRUE(OverlayHas(
      dialog, R"({"label":"Delete","default":true,"destructive":true})"))
      << dialog;
  EXPECT_FALSE(Called(port_.log, "delete-profile:")) << "before the answer";
  port_.profiles_after_delete = kOnlyDefault;
  Press(phi, "delete");
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(),
                       "delete-profile:Profile 1"),
            1);
  // The Profiles pane, open, shows the result.
  EXPECT_EQ(Last().find("Profile 1"), std::string::npos) << Last();
  EXPECT_EQ(Opens("dialog"), 1u);
}

TEST_F(MenuDeleteTest, CancelDeletesNothing) {
  const ShellId phi = StartWithWork();
  AskToDelete(phi);
  Press(phi, "cancel");
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
}

// The menu greys a profile in use, but that is not the guard: a Space bound
// to it while the confirmation is up stops the deletion and the Phi window
// is told (Mac :110-121, :122-132).
TEST_F(MenuDeleteTest, AProfileBoundWhileAskingIsNotDeletedAndTheWindowSays) {
  const ShellId phi = StartWithWork();
  OpenSettings();
  AskToDelete(phi);
  shell_.OnShellPageMessage(
      phi,
      R"({"v":1,"type":"space_create","name":"Two","icon":"phi:phi-icon-mail",)"
      R"("theme":"mint","color":"#8AE25A","profile":"Profile 1"})");
  host_.RunTasks();
  Press(phi, "delete");
  EXPECT_FALSE(Called(port_.log, "delete-profile:")) << "deleted in use";
  const std::string dialog = LastOpen(phi, "dialog");
  EXPECT_NE(dialog.find("\"title\":\"Couldn't delete profile\""),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find("A Space is using this profile. Delete that Space or "
                        "change its profile first."),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find(R"("label":"OK")"), std::string::npos);
  // The menu's failure is the window's, not the settings page's.
  EXPECT_EQ(Member(Last(), "delete_failed"), "(absent)") << Last();
}

TEST_F(MenuDeleteTest, ADeletionThatDidNotTakeIsToldInTheWindow) {
  const ShellId phi = StartWithWork();
  AskToDelete(phi);
  Press(phi, "delete");  // profiles_after_delete stays empty.
  EXPECT_TRUE(Called(port_.log, "delete-profile:Profile 1"));
  const std::string dialog = LastOpen(phi, "dialog");
  EXPECT_NE(dialog.find("\"title\":\"Couldn't delete profile\""),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find("\"body\":\"Unknown error\""), std::string::npos)
      << dialog;
}

TEST_F(MenuDeleteTest, AForgedDefaultProfileRowAsksNothing) {
  const ShellId phi = StartWithWork();
  shell_.OnShellPageMessage(
      phi, R"({"v":1,"type":"app_menu","x":1,"y":1,"width":24,"height":24})");
  host_.RunTasks();
  Answer(phi, "menu", "choose", R"("item":"app_delete_profile:Default")");
  EXPECT_EQ(Opens("dialog"), 0u);
  EXPECT_FALSE(Called(port_.log, "delete-profile:"));
}

// Each profile has its own search engine and download
// folder (Mac ProfileDetailSettingsView.swift:52-74). The
// page names the profile; a change reaches that one alone.
class ProfileSettingsDelegateTest : public ProfilesPaneTest {
 protected:
  void SetUp() override {
    ProfilesPaneTest::SetUp();
    port_.profiles_json =
        R"([{"id":"Default","name":"Person 1","loaded":true},)"
        R"({"id":"Profile 1","name":"Work","loaded":false}])";
    port_.other["Profile 1"].loaded = false;
  }
  void Show(const std::string& id) {
    Send(R"({"v":1,"type":"set_profile_show","profile_id":")" + id + "\"}");
  }
  // The last state's member `key` is `value` (JSON text).
  testing::AssertionResult Posted(std::string_view key,
                                  std::string_view value) const {
    return JsonEq(value, Member(Last(), key));
  }
};

TEST_F(ProfileSettingsDelegateTest, OpeningTheWindowReadsNoOtherProfile) {
  Start();
  port_.log.clear();
  OpenSettings();
  EXPECT_FALSE(Called(port_.log, "engines:Profile 1"));
  EXPECT_FALSE(Called(port_.log, "download-dir:Profile 1"));
}

TEST_F(ProfileSettingsDelegateTest,
       AColdProfileLoadsAndFillsInWhenTheFrameworkSaysSo) {
  Start();
  OpenSettings();
  Show("Profile 1");
  // Asking for its engines is what starts the load
  // (phi_framework_api.h:973-978).
  EXPECT_TRUE(Called(port_.log, "engines:Profile 1"));
  EXPECT_TRUE(Posted("settings_profile", R"("Profile 1")")) << Last();
  EXPECT_TRUE(Posted("settings_loading", R"(true)")) << Last();
  port_.other["Profile 1"].loaded = true;
  delegate_.OnProfileLoaded("Profile 1");
  EXPECT_EQ(Member(Last(), "settings_loading"), "(absent)") << Last();
  EXPECT_TRUE(Posted("download_dir", R"("/home/u/Work")")) << Last();
}

TEST_F(ProfileSettingsDelegateTest, AChangeInOneProfileLeavesTheOtherAsItWas) {
  port_.other["Profile 1"].loaded = true;
  Start();
  OpenSettings();
  Show("Profile 1");
  port_.log.clear();
  Send(R"({"v":1,"type":"set_engine","profile_id":"Profile 1",)"
       R"("text":"bing.com"})");
  Send(R"({"v":1,"type":"set_folder","profile_id":"Profile 1"})");
  ASSERT_EQ(host_.folder_asks.size(), 1u);
  EXPECT_EQ(host_.folder_asks[0].start_folder, "/home/u/Work");
  shell_.OnFolderChosen(settings_.shell(), "/tmp/work");
  EXPECT_TRUE(Called(port_.log, "set-engine:Profile 1:bing.com"));
  EXPECT_TRUE(Called(port_.log, "set-download-dir:Profile 1:/tmp/work"));
  EXPECT_FALSE(Called(port_.log, "set-engine:Default"));
  EXPECT_FALSE(Called(port_.log, "set-download-dir:Default"));
  EXPECT_TRUE(Posted("engine", R"("bing.com")"));
  EXPECT_TRUE(Posted("download_dir", R"("/tmp/work")")) << Last();
  Show("Default");
  EXPECT_TRUE(Posted("engine", R"("google.com")"));
  EXPECT_TRUE(Posted("download_dir", R"("/home/u/Downloads")")) << Last();
}

TEST_F(ProfileSettingsDelegateTest, AProfileNotInTheListIsRefused) {
  Start();
  OpenSettings();
  port_.log.clear();
  Show("Profile 7");
  Send(R"({"v":1,"type":"set_engine","profile_id":"Profile 7",)"
       R"("text":"bing.com"})");
  Send(R"({"v":1,"type":"set_folder","profile_id":"Profile 7"})");
  for (const char* call :
       {"engines:Profile 7", "set-engine:", "set-download"}) {
    EXPECT_FALSE(Called(port_.log, call)) << call;
  }
  EXPECT_TRUE(host_.folder_asks.empty());
}

// The three developer settings go through the page's messages
// into PhiPreferences.json under Mac's key names, are read back at start,
// and move the agent channel's switch at once.
class DeveloperSettingsTest : public ProfilesPaneTest {
 protected:
  base::DictValue ReadFile() const {
    std::ifstream in(root_ / "Phi" / "PhiPreferences.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
    return dict ? std::move(*dict) : base::DictValue();
  }
  bool Key(const char* name) const {
    return ReadFile().FindBool(name).value_or(false);
  }
  AgentChannel channel_;
};

TEST_F(DeveloperSettingsTest,
       TheSwitchesAreOffAndNoFileIsWrittenBeforeAChange) {
  delegate_.SetAgentChannel(&channel_);
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "developer_mode"), "(absent)");
  EXPECT_EQ(Member(Last(), "agent_access"), "(absent)");
  EXPECT_FALSE(channel_.switch_on());
  EXPECT_FALSE(Key("PhiDeveloperModeEnabled"));
  channel_.Stop();
}

TEST_F(DeveloperSettingsTest, TheClicksWriteTheKeysAndMoveTheChannelSwitch) {
  delegate_.SetAgentChannel(&channel_);
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_developer_mode","text":"on"})");
  EXPECT_TRUE(Key("PhiDeveloperModeEnabled"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "developer_mode")));
  EXPECT_FALSE(channel_.switch_on());  // Both keys are the switch.
  Send(R"({"v":1,"type":"set_agent_access","text":"on"})");
  EXPECT_TRUE(Key("PhiCDPAgentAccessEnabled"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "agent_access")));
  EXPECT_TRUE(channel_.switch_on());
  Send(R"({"v":1,"type":"set_agent_access","text":"off"})");
  EXPECT_FALSE(Key("PhiCDPAgentAccessEnabled"));
  EXPECT_TRUE(Key("PhiDeveloperModeEnabled"));
  EXPECT_FALSE(channel_.switch_on());
  channel_.Stop();
}

TEST_F(DeveloperSettingsTest, TheAgentSwitchStaysOffWithoutDeveloperMode) {
  delegate_.SetAgentChannel(&channel_);
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_agent_access","text":"on"})");
  EXPECT_FALSE(Key("PhiCDPAgentAccessEnabled"));
  EXPECT_FALSE(channel_.switch_on());
  channel_.Stop();
}

TEST_F(DeveloperSettingsTest, DeveloperModeOffAlsoWritesTheAgentSwitchOff) {
  delegate_.SetAgentChannel(&channel_);
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_developer_mode","text":"on"})");
  Send(R"({"v":1,"type":"set_agent_access","text":"on"})");
  ASSERT_TRUE(channel_.switch_on());
  Send(R"({"v":1,"type":"set_developer_mode","text":"off"})");
  EXPECT_FALSE(Key("PhiDeveloperModeEnabled"));
  EXPECT_FALSE(Key("PhiCDPAgentAccessEnabled"));
  EXPECT_FALSE(channel_.switch_on());
  EXPECT_EQ(Member(Last(), "agent_access"), "(absent)");
  // Turning Developer mode on again does not let agents in by itself.
  Send(R"({"v":1,"type":"set_developer_mode","text":"on"})");
  EXPECT_FALSE(channel_.switch_on());
  EXPECT_EQ(Member(Last(), "agent_access"), "(absent)");
  channel_.Stop();
}

TEST_F(DeveloperSettingsTest, TheSwitchesAreReadBackAtTheNextStart) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_developer_mode","text":"on"})");
  Send(R"({"v":1,"type":"set_agent_access","text":"on"})");
  auto prefs = OpenGlobalPreferences(root_.string());
  EXPECT_TRUE(prefs->Setting(kDeveloperModeEnabled));
  EXPECT_TRUE(prefs->Setting(kCDPAgentAccessEnabled));
  EXPECT_TRUE(AgentControlSwitchOn(*prefs));
}

// Settings, Advanced: "Double-click to close tabs" goes through the page's
// message into PhiPreferences.json, is shown in the state, and reaches the
// shell controller at once and at start.
TEST_F(DeveloperSettingsTest, TheDoubleClickSwitchIsStoredShownAndMirrored) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "double_click_close"), "(absent)");
  EXPECT_FALSE(Key("doubleClickToCloseTabs"));
  EXPECT_FALSE(shell_.DoubleClickClosesTabs());
  Send(R"({"v":1,"type":"set_double_click_close","text":"on"})");
  EXPECT_TRUE(Key("doubleClickToCloseTabs"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "double_click_close")));
  EXPECT_TRUE(shell_.DoubleClickClosesTabs());
  Send(R"({"v":1,"type":"set_double_click_close","text":"off"})");
  EXPECT_FALSE(Key("doubleClickToCloseTabs"));
  EXPECT_EQ(Member(Last(), "double_click_close"), "(absent)");
  EXPECT_FALSE(shell_.DoubleClickClosesTabs());
}

TEST_F(DeveloperSettingsTest, TheDoubleClickSwitchIsReadBackAtTheNextStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kDoubleClickToCloseTabs, true);
  Start();
  EXPECT_TRUE(shell_.DoubleClickClosesTabs());
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "double_click_close")));
}

// Session restore: "Restore last session" (Mac SessionRestorePreference,
// default on) is stored in the device-wide file, shown, and
// sent with SetRestoreOnStartup to every LOADED profile; a profile that loads
// later gets the stored value (Windows phi_coordinator.cc:685-686, :4201-4223).
// The default-browser card: the state comes from the
// DefaultBrowser the library made, and the button sets it through it
// never without a desktop file name (nothing is run then).
class DefaultBrowserCardTest : public ProfilesPaneTest {
 protected:
  ~DefaultBrowserCardTest() override { delegate_.SetDefaultBrowser(nullptr); }
  void Use(const std::string& desktop) {
    browser_ = std::make_unique<DefaultBrowser>(
        desktop,
        [this](const std::vector<ProgramArgs>& commands) {
          runs_.push_back(commands);
          return answer_;
        },
        [](const std::function<void()>& work,
           const std::function<void()>& done) {
          work();
          done();
        });
    delegate_.SetDefaultBrowser(browser_.get());
  }
  std::optional<std::string> answer_ = "no\n";
  std::vector<std::vector<ProgramArgs>> runs_;
  std::unique_ptr<DefaultBrowser> browser_;
};

TEST_F(DefaultBrowserCardTest, TheCheckShowsWhatXdgSettingsSays) {
  Use("phi-browser.desktop");
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "default_browser"), "(absent)") << Last();
  Send(R"({"v":1,"type":"set_default_browser_check"})");
  EXPECT_TRUE(JsonEq(R"("not_default")", Member(Last(), "default_browser")))
      << Last();
  answer_ = "yes\n";
  Send(R"({"v":1,"type":"set_default_browser_check"})");
  EXPECT_TRUE(JsonEq(R"("default")", Member(Last(), "default_browser")))
      << Last();
  EXPECT_EQ(2u, runs_.size());
}

// The client sets it itself, then checks, and the card
// follows without another event; the framework's RequestDefaultBrowser is
// not called.
TEST_F(DefaultBrowserCardTest, TheButtonSetsThenChecksAndTheCardFollows) {
  Use("phi-browser.desktop");
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_default_browser_check"})");
  answer_ = "yes\n";
  Send(R"({"v":1,"type":"set_default_browser"})");
  ASSERT_EQ(2u, runs_.size());
  EXPECT_EQ(
      (std::vector<ProgramArgs>{
          {"xdg-settings", "set", "default-web-browser", "phi-browser.desktop"},
          {"xdg-settings", "check", "default-web-browser",
           "phi-browser.desktop"}}),
      runs_[1]);
  EXPECT_TRUE(JsonEq(R"("default")", Member(Last(), "default_browser")))
      << Last();
}

TEST_F(DefaultBrowserCardTest, WithoutADesktopFileNothingIsRun) {
  Use("");
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_default_browser_check"})");
  EXPECT_TRUE(JsonEq(R"("cannot_set")", Member(Last(), "default_browser")))
      << Last();
  Send(R"({"v":1,"type":"set_default_browser"})");
  EXPECT_TRUE(runs_.empty());
}

TEST_F(DefaultBrowserCardTest, WithoutADefaultBrowserNothingIsAsked) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_default_browser_check"})");
  Send(R"({"v":1,"type":"set_default_browser"})");
  EXPECT_EQ(Member(Last(), "default_browser"), "(absent)") << Last();
}

class RestoreSettingsTest : public DeveloperSettingsTest {
 protected:
  std::vector<std::string> Pushes() const {
    std::vector<std::string> out;
    for (const std::string& entry : port_.log) {
      if (entry.rfind("restore-on-startup:", 0) == 0) {
        out.push_back(entry);
      }
    }
    return out;
  }
};

TEST_F(RestoreSettingsTest, OnIsTheDefaultAndTheLoadingProfileIsToldSo) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "restore_last_session"), "(absent)");
  EXPECT_TRUE(shell_.RestoreLastSession());
  EXPECT_EQ(std::vector<std::string>{"restore-on-startup:Default=1"}, Pushes());
}

TEST_F(RestoreSettingsTest, APressIsStoredShownMirroredAndPushedToLoadedOnes) {
  port_.profiles_json = R"([{"id":"Default","name":"Person 1","loaded":true},)"
                        R"({"id":"Profile 1","name":"Work","loaded":false}])";
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_restore_last_session","text":"off"})");
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kRestoreLastSession));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "restore_last_session")));
  EXPECT_FALSE(shell_.RestoreLastSession());
  // The cold profile is not loaded: nothing is sent to it now.
  EXPECT_EQ((std::vector<std::string>{"restore-on-startup:Default=1",
                                      "restore-on-startup:Default=0"}),
            Pushes());
  // A profile loading later gets the stored value.
  delegate_.OnProfileLoaded("Profile 1");
  EXPECT_EQ("restore-on-startup:Profile 1=0", Pushes().back());
  Send(R"({"v":1,"type":"set_restore_last_session","text":"on"})");
  EXPECT_TRUE(
      OpenGlobalPreferences(root_.string())->Setting(kRestoreLastSession));
  EXPECT_EQ(Member(Last(), "restore_last_session"), "(absent)");
  EXPECT_TRUE(shell_.RestoreLastSession());
}

TEST_F(RestoreSettingsTest, TheStoredOffIsReadBackAtTheNextStart) {
  OpenGlobalPreferences(root_.string())->SetSetting(kRestoreLastSession, false);
  Start();
  EXPECT_FALSE(shell_.RestoreLastSession());
  EXPECT_EQ(std::vector<std::string>{"restore-on-startup:Default=0"}, Pushes());
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "restore_last_session")));
}

// Tab groups: "Group tabs opened from links" is stored, shown and
// handed to the shell controller at once and at start.
TEST_F(DeveloperSettingsTest, TheGroupLinksSwitchIsStoredShownAndMirrored) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "group_tabs_from_links"), "(absent)");
  EXPECT_FALSE(Key("groupTabsOpenedFromLinks"));
  EXPECT_FALSE(shell_.GroupTabsOpenedFromLinks());
  Send(R"({"v":1,"type":"set_group_tabs_from_links","text":"on"})");
  EXPECT_TRUE(Key("groupTabsOpenedFromLinks"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "group_tabs_from_links")));
  EXPECT_TRUE(shell_.GroupTabsOpenedFromLinks());
  Send(R"({"v":1,"type":"set_group_tabs_from_links","text":"off"})");
  EXPECT_FALSE(Key("groupTabsOpenedFromLinks"));
  EXPECT_FALSE(shell_.GroupTabsOpenedFromLinks());
}

TEST_F(DeveloperSettingsTest, TheGroupLinksSwitchIsReadBackAtTheNextStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kGroupTabsOpenedFromLinks, true);
  Start();
  EXPECT_TRUE(shell_.GroupTabsOpenedFromLinks());
}

// Settings, Advanced: "Open new tabs" is stored, shown and handed to the
// shell controller at once and at start.
TEST_F(DeveloperSettingsTest, TheNewTabsAtTopChoiceIsStoredShownAndMirrored) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "new_tabs_at_top"), "(absent)");
  EXPECT_FALSE(Key("newTabsAtTop"));
  EXPECT_FALSE(shell_.NewTabsAtTop());
  Send(R"({"v":1,"type":"set_new_tabs_at_top","text":"on"})");
  EXPECT_TRUE(Key("newTabsAtTop"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "new_tabs_at_top")));
  EXPECT_TRUE(shell_.NewTabsAtTop());
  Send(R"({"v":1,"type":"set_new_tabs_at_top","text":"off"})");
  EXPECT_FALSE(Key("newTabsAtTop"));
  EXPECT_FALSE(shell_.NewTabsAtTop());
}

TEST_F(DeveloperSettingsTest, TheNewTabsAtTopChoiceIsReadBackAtTheNextStart) {
  auto prefs = OpenGlobalPreferences(root_.string());
  prefs->SetSetting(kNewTabsAtTop, true);
  Start();
  EXPECT_TRUE(shell_.NewTabsAtTop());
}

// "Layout mode" is stored under Mac's key, shown and handed to
// the shell controller at once and at start; a value this client does not
// know reads as the default and stays in the file until the user chooses.
TEST_F(DeveloperSettingsTest, TheLayoutModeChoiceIsStoredShownAndMirrored) {
  Start();
  OpenSettings();
  // No stored key reads Balanced, and reading writes nothing.
  EXPECT_TRUE(JsonEq(R"("balanced")", Member(Last(), "layout_mode"))) << Last();
  EXPECT_EQ(ReadFile().FindString("layoutMode"), nullptr);
  EXPECT_EQ(LayoutMode::kBalanced, shell_.layout_mode());
  Send(R"({"v":1,"type":"set_layout_mode","text":"performance"})");
  EXPECT_EQ("performance", *ReadFile().FindString("layoutMode"));
  EXPECT_EQ(Member(Last(), "layout_mode"), "(absent)");
  Send(R"({"v":1,"type":"set_layout_mode","text":"balanced"})");
  {
    const base::DictValue file = ReadFile();
    ASSERT_TRUE(file.FindString("layoutMode"));
    EXPECT_EQ("balanced", *file.FindString("layoutMode"));
  }
  EXPECT_TRUE(JsonEq(R"("balanced")", Member(Last(), "layout_mode")));
  EXPECT_EQ(LayoutMode::kBalanced, shell_.layout_mode());
  Send(R"({"v":1,"type":"set_layout_mode","text":"performance"})");
  {
    const base::DictValue file = ReadFile();
    ASSERT_TRUE(file.FindString("layoutMode"));
    EXPECT_EQ("performance", *file.FindString("layoutMode"));
  }
  EXPECT_EQ(Member(Last(), "layout_mode"), "(absent)");
  EXPECT_EQ(LayoutMode::kPerformance, shell_.layout_mode());
}

// A mode chosen in a menu or by Ctrl+Shift+L takes the settings cards'
// path: stored, every window told, the open settings window refreshed.
TEST_F(DeveloperSettingsTest, AMenuChoiceOfTheLayoutModeTakesTheSettingsPath) {
  Start();
  OpenSettings();
  // The default is Balanced: choose Performance first.
  EXPECT_TRUE(JsonEq(R"("balanced")", Member(Last(), "layout_mode")));
  shell_.ApplyLayoutChoice(LayoutMode::kPerformance);
  EXPECT_EQ("performance", *ReadFile().FindString("layoutMode"));
  EXPECT_EQ(LayoutMode::kPerformance, shell_.layout_mode());
  EXPECT_EQ(Member(Last(), "layout_mode"), "(absent)");
  shell_.ApplyLayoutChoice(LayoutMode::kBalanced);
  {
    const base::DictValue file = ReadFile();
    ASSERT_TRUE(file.FindString("layoutMode"));
    EXPECT_EQ("balanced", *file.FindString("layoutMode"));
  }
  EXPECT_EQ(LayoutMode::kBalanced, shell_.layout_mode());
  EXPECT_TRUE(JsonEq(R"("balanced")", Member(Last(), "layout_mode"))) << Last();
}

TEST_F(DeveloperSettingsTest, TheLayoutModeIsReadBackAtTheNextStart) {
  StoreLayoutMode(*OpenGlobalPreferences(root_.string()),
                  LayoutMode::kBalanced);
  Start();
  EXPECT_EQ(LayoutMode::kBalanced, shell_.layout_mode());
}

// The toggle acts on what the windows show; a stored value this client
// does not know shows as the default (Balanced), so Performance
// comes next.
TEST_F(DeveloperSettingsTest,
       TheToggleFromAnUnknownStoredModeGivesThePerformance) {
  OpenGlobalPreferences(root_.string())
      ->SetStringSetting(kLayoutMode, "comfortable");
  Start();
  ASSERT_EQ(LayoutMode::kBalanced, kDefaultLayoutMode);
  ASSERT_EQ(kDefaultLayoutMode, shell_.layout_mode());
  shell_.ApplyLayoutChoice(shell_.layout_mode() == LayoutMode::kBalanced
                               ? LayoutMode::kPerformance
                               : LayoutMode::kBalanced);
  EXPECT_EQ("performance", *ReadFile().FindString("layoutMode"));
}

TEST_F(DeveloperSettingsTest, AnUnknownLayoutModeIsTheDefaultAndIsKept) {
  OpenGlobalPreferences(root_.string())
      ->SetStringSetting(kLayoutMode, "comfortable");
  Start();
  OpenSettings();
  EXPECT_EQ(kDefaultLayoutMode, shell_.layout_mode());
  const base::DictValue file = ReadFile();
  ASSERT_TRUE(file.FindString("layoutMode"));
  EXPECT_EQ("comfortable", *file.FindString("layoutMode"));
}

// "Enable Peek View" (Mac peekViewEnabled, default true,
// PhiPreferences.swift:243-244): stored, shown, pushed to the framework and
// handed to the shell controller at once. Its change sets the automatic
// switch to the same value (Mac NavigationsSettingsView.swift:110-116).
TEST_F(DeveloperSettingsTest, ThePeekSwitchIsStoredShownAndPushed) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "peek_view"), "(absent)");
  EXPECT_TRUE(shell_.peek().enabled());
  port_.log.clear();
  Send(R"({"v":1,"type":"set_peek_view","text":"off"})");
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kPeekViewEnabled));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "peek_view"))) << Last();
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kAutoPeekViewEnabled));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "auto_peek_view"))) << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=0,0"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 0);
  EXPECT_FALSE(shell_.peek().enabled());
  port_.log.clear();
  Send(R"({"v":1,"type":"set_peek_view","text":"on"})");
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())->Setting(kPeekViewEnabled));
  EXPECT_TRUE(
      OpenGlobalPreferences(root_.string())->Setting(kAutoPeekViewEnabled));
  EXPECT_EQ(Member(Last(), "peek_view"), "(absent)") << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 1);
  EXPECT_TRUE(shell_.peek().enabled());
}

// A profile that turned Peek off before the automatic switch existed has no
// autoPeekViewEnabled: it reads as Mac's default, true (:245-246); the
// framework's automatic Peek is the two together (phi_framework_api.h:
// 1128-1141), so it stays off with the master.
TEST_F(DeveloperSettingsTest, ThePeekSwitchOffIsPushedAtTheNextStart) {
  OpenGlobalPreferences(root_.string())->SetSetting(kPeekViewEnabled, false);
  Start();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=0,1"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 0);
  EXPECT_FALSE(shell_.peek().enabled());
}

// "Automatically peek from pinned tabs and bookmarks" (Mac
// autoPeekViewEnabled, default true, PhiPreferences.swift:245-246): stored,
// shown and pushed with the master. Only the master is read for live Peeks
// (Mac BrowserState.swift:929-943, :4764-4776): off, nothing is opened as a
// tab.
TEST_F(DeveloperSettingsTest, TheAutomaticPeekSwitchIsStoredShownAndPushed) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "auto_peek_view"), "(absent)") << Last();
  port_.log.clear();
  Send(R"({"v":1,"type":"set_auto_peek_view","text":"off"})");
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kAutoPeekViewEnabled));
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())->Setting(kPeekViewEnabled));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "auto_peek_view"))) << Last();
  EXPECT_NE(Member(Last(), "peek_view"), "false") << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,0"), 1);
  EXPECT_TRUE(shell_.peek().enabled());
  port_.log.clear();
  Send(R"({"v":1,"type":"set_auto_peek_view","text":"on"})");
  EXPECT_TRUE(
      OpenGlobalPreferences(root_.string())->Setting(kAutoPeekViewEnabled));
  EXPECT_EQ(Member(Last(), "auto_peek_view"), "(absent)") << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 1);
}

TEST_F(DeveloperSettingsTest, TheAutomaticPeekSwitchOffIsPushedAtTheNextStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kAutoPeekViewEnabled, false);
  Start();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,0"), 1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek=1,1"), 0);
  EXPECT_TRUE(shell_.peek().enabled());
}

// "Also peek links to the same site" (Mac autoPeekSameSiteLinksEnabled,
// default false, PhiPreferences.swift:247-248): stored, shown and pushed
// (phi_framework_api.h:2082-2090); the master's change keeps it as it is
// (Mac NavigationsSettingsView.swift:110-116 sets only the automatic one).
TEST_F(DeveloperSettingsTest, TheSameSitePeekSwitchIsStoredShownAndPushed) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "auto_peek_same_site"), "(absent)") << Last();
  port_.log.clear();
  Send(R"({"v":1,"type":"set_auto_peek_same_site","text":"on"})");
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())
                  ->Setting(kAutoPeekSameSiteLinksEnabled));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "auto_peek_same_site")))
      << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=1"),
            1);
  Send(R"({"v":1,"type":"set_peek_view","text":"off"})");
  Send(R"({"v":1,"type":"set_peek_view","text":"on"})");
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())
                  ->Setting(kAutoPeekSameSiteLinksEnabled));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "auto_peek_same_site")))
      << Last();
  port_.log.clear();
  Send(R"({"v":1,"type":"set_auto_peek_same_site","text":"off"})");
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kAutoPeekSameSiteLinksEnabled));
  EXPECT_EQ(Member(Last(), "auto_peek_same_site"), "(absent)") << Last();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=0"),
            1);
}

TEST_F(DeveloperSettingsTest, TheSameSitePeekSwitchOnIsPushedAtTheNextStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kAutoPeekSameSiteLinksEnabled, true);
  Start();
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=1"),
            1);
  EXPECT_EQ(std::count(port_.log.begin(), port_.log.end(), "peek-same-site=0"),
            0);
}

// "Peek panel size" (Mac peekPanelSize, PhiPreferences.swift:283-288): a
// text, large unless medium or small.
TEST_F(DeveloperSettingsTest, ThePeekPanelSizeIsStoredShownAndMirrored) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "peek_panel_size"), "(absent)");
  EXPECT_EQ(shell_.peek().size(), PeekSize::kLarge);
  Send(R"({"v":1,"type":"set_peek_panel_size","text":"medium"})");
  EXPECT_EQ(
      OpenGlobalPreferences(root_.string())->StringSetting(kPeekPanelSize),
      "medium");
  EXPECT_TRUE(JsonEq(R"("medium")", Member(Last(), "peek_panel_size")));
  EXPECT_EQ(shell_.peek().size(), PeekSize::kMedium);
  Send(R"({"v":1,"type":"set_peek_panel_size","text":"small"})");
  EXPECT_TRUE(JsonEq(R"("small")", Member(Last(), "peek_panel_size")));
  EXPECT_EQ(shell_.peek().size(), PeekSize::kSmall);
  Send(R"({"v":1,"type":"set_peek_panel_size","text":"large"})");
  EXPECT_EQ(Member(Last(), "peek_panel_size"), "(absent)");
  EXPECT_EQ(shell_.peek().size(), PeekSize::kLarge);
}

TEST_F(DeveloperSettingsTest, TheStoredPeekPanelSizeIsReadAtTheNextStart) {
  OpenGlobalPreferences(root_.string())
      ->SetStringSetting(kPeekPanelSize, "small");
  Start();
  EXPECT_EQ(shell_.peek().size(), PeekSize::kSmall);
}

TEST_F(DeveloperSettingsTest, AnUnknownStoredPeekPanelSizeReadsAsLarge) {
  OpenGlobalPreferences(root_.string())
      ->SetStringSetting(kPeekPanelSize, "huge");
  Start();
  OpenSettings();
  EXPECT_EQ(shell_.peek().size(), PeekSize::kLarge);
  EXPECT_EQ(Member(Last(), "peek_panel_size"), "(absent)");
}

// The settings row stores the value through the call the bar's
// menu uses, the shell controller has it at once, and an open settings window
// is sent a change made by the menu.
TEST_F(DeveloperSettingsTest, TheAlwaysShowFullUrlSwitchAndTheMenuAgree) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "always_show_url_path"), "(absent)");
  EXPECT_FALSE(shell_.always_show_url_path());
  Send(R"({"v":1,"type":"set_always_show_url_path","text":"on"})");
  EXPECT_TRUE(Key("alwaysShowURLPath"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "always_show_url_path")));
  EXPECT_TRUE(shell_.always_show_url_path());
  shell_.ApplyAlwaysShowUrlPath(false);  // The bar's menu row.
  EXPECT_FALSE(Key("alwaysShowURLPath"));
  EXPECT_EQ(Member(Last(), "always_show_url_path"), "(absent)");
}

// Settings, Advanced: the two tab indicator switches are stored, shown and
// handed to the shell controller at once and at start.
TEST_F(DeveloperSettingsTest,
       TheTabIndicatorSwitchesAreStoredShownAndMirrored) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "open_tab_indicators"), "(absent)");
  EXPECT_EQ(Member(Last(), "unloaded_tab_indicators"), "(absent)");
  EXPECT_FALSE(Key("showOpenTabIndicators"));
  EXPECT_FALSE(shell_.ShowsOpenTabIndicators());
  EXPECT_TRUE(shell_.ShowsUnloadedTabIndicators());
  Send(R"({"v":1,"type":"set_open_tab_indicators","text":"on"})");
  EXPECT_TRUE(Key("showOpenTabIndicators"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "open_tab_indicators")));
  EXPECT_TRUE(shell_.ShowsOpenTabIndicators());
  Send(R"({"v":1,"type":"set_unloaded_tab_indicators","text":"off"})");
  EXPECT_FALSE(Key("showUnloadedTabIndicators"));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "unloaded_tab_indicators")));
  EXPECT_FALSE(shell_.ShowsUnloadedTabIndicators());
  Send(R"({"v":1,"type":"set_open_tab_indicators","text":"off"})");
  Send(R"({"v":1,"type":"set_unloaded_tab_indicators","text":"on"})");
  EXPECT_FALSE(shell_.ShowsOpenTabIndicators());
  EXPECT_TRUE(shell_.ShowsUnloadedTabIndicators());
}

TEST_F(DeveloperSettingsTest,
       TheTabIndicatorSwitchesAreReadBackAtTheNextStart) {
  auto prefs = OpenGlobalPreferences(root_.string());
  prefs->SetSetting(kShowOpenTabIndicators, true);
  prefs->SetSetting(kShowUnloadedTabIndicators, false);
  Start();
  EXPECT_TRUE(shell_.ShowsOpenTabIndicators());
  EXPECT_FALSE(shell_.ShowsUnloadedTabIndicators());
}

// Keep pinned tabs loaded (Mac PhiPreferences keepPinnedTabsLoaded,
// default true, PhiPreferences.swift:235-236): the switch is stored on this
// machine and shown; nothing is written before the user changes it.
TEST_F(DeveloperSettingsTest, TheKeepPinnedTabsLoadedSwitchIsStoredAndShown) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "keep_pinned_tabs_loaded"), "(absent)");
  EXPECT_FALSE(ReadFile().FindBool("keepPinnedTabsLoaded").has_value());
  Send(R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"off"})");
  EXPECT_EQ(false, ReadFile().FindBool("keepPinnedTabsLoaded"));
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "keep_pinned_tabs_loaded")))
      << Last();
  Send(R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"on"})");
  EXPECT_EQ(true, ReadFile().FindBool("keepPinnedTabsLoaded"));
  EXPECT_EQ(Member(Last(), "keep_pinned_tabs_loaded"), "(absent)");
}

TEST_F(DeveloperSettingsTest,
       TheKeepPinnedTabsLoadedSwitchIsReadBackAtTheNextStart) {
  auto prefs = OpenGlobalPreferences(root_.string());
  prefs->SetSetting(kKeepPinnedTabsLoaded, false);
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "keep_pinned_tabs_loaded")))
      << Last();
}

// Keep pinned tabs loaded: the value is handed to the shell controller
// at once and at start (Mac Tab.swift:381-388).
TEST_F(DeveloperSettingsTest, TheKeepPinnedTabsLoadedSwitchIsMirrored) {
  Start();
  OpenSettings();
  EXPECT_TRUE(shell_.KeepsPinnedTabsLoaded());
  Send(R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"off"})");
  EXPECT_FALSE(shell_.KeepsPinnedTabsLoaded());
  Send(R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"on"})");
  EXPECT_TRUE(shell_.KeepsPinnedTabsLoaded());
}

TEST_F(DeveloperSettingsTest, TheKeepPinnedTabsLoadedSwitchIsMirroredAtStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kKeepPinnedTabsLoaded, false);
  Start();
  EXPECT_FALSE(shell_.KeepsPinnedTabsLoaded());
}

// Automatic picture-in-picture (Mac PhiPreferences.swift:323-333, the key and
// its raw texts; Mac PhiChromiumCoordinator.swift:2044-2050, the answer): on
// unless the stored text is "off", and parking is never asked for on Linux.
struct AutoPipAnswer {
  bool enabled;
  bool park_at_edge;
};
AutoPipAnswer AskAutoPip(ClientDelegate& delegate) {
  // The framework presets the defaults before it asks.
  AutoPipAnswer answer{true, false};
  delegate.GetAutoPictureInPicturePreferences(&answer.enabled,
                                              &answer.park_at_edge);
  return answer;
}

TEST_F(DeveloperSettingsTest, AutoPictureInPictureIsOnBeforeAnyChoice) {
  // Before the preferences are loaded the framework's defaults stay.
  EXPECT_TRUE(AskAutoPip(delegate_).enabled);
  EXPECT_FALSE(AskAutoPip(delegate_).park_at_edge);
  Start();
  EXPECT_TRUE(AskAutoPip(delegate_).enabled);
  EXPECT_FALSE(AskAutoPip(delegate_).park_at_edge);
}

TEST_F(DeveloperSettingsTest, TheAutoPictureInPictureSwitchIsStoredAndShown) {
  const StringSettingKey key{"autoPictureInPictureMode"};
  const auto stored = [this, &key] {
    return OpenGlobalPreferences(root_.string())->StringSetting(key);
  };
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "auto_picture_in_picture"), "(absent)");
  EXPECT_EQ(stored(), "");
  Send(R"({"v":1,"type":"set_auto_picture_in_picture","text":"off"})");
  EXPECT_EQ(stored(), "off");
  EXPECT_FALSE(AskAutoPip(delegate_).enabled);
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "auto_picture_in_picture")))
      << Last();
  Send(R"({"v":1,"type":"set_auto_picture_in_picture","text":"on"})");
  EXPECT_EQ(stored(), "normal");
  EXPECT_TRUE(AskAutoPip(delegate_).enabled);
  EXPECT_EQ(Member(Last(), "auto_picture_in_picture"), "(absent)");
}

// The stored text a test starts the client with.
class AutoPipStoredModeTest
    : public DeveloperSettingsTest,
      public testing::WithParamInterface<std::pair<const char*, bool>> {};

TEST_P(AutoPipStoredModeTest, OnlyOffTurnsItOff) {
  const auto [mode, enabled] = GetParam();
  const StringSettingKey key{"autoPictureInPictureMode"};
  OpenGlobalPreferences(root_.string())->SetStringSetting(key, mode);
  Start();
  const AutoPipAnswer answer = AskAutoPip(delegate_);
  EXPECT_EQ(enabled, answer.enabled);
  EXPECT_FALSE(answer.park_at_edge);
  // The settings switch shows the same, parked as on.
  OpenSettings();
  EXPECT_EQ(Member(Last(), "auto_picture_in_picture"),
            enabled ? "(absent)" : "false");
  // Reading rewrites nothing: another device's "parked" stays.
  EXPECT_EQ(mode, OpenGlobalPreferences(root_.string())->StringSetting(key));
}

INSTANTIATE_TEST_SUITE_P(Modes,
                         AutoPipStoredModeTest,
                         testing::Values(std::pair{"off", false},
                                         std::pair{"normal", true},
                                         std::pair{"parked", true},
                                         std::pair{"something", true},
                                         std::pair{"", true}));

// Mac PhiPreferences.swift:497, :617-623, default off: the
// Developer switch "Show operated pages exactly as rendered" is stored under
// Mac's key and shown; nothing is written before the user changes it.
TEST_F(DeveloperSettingsTest, TheUnstyledOperatingPageSwitchIsStoredAndShown) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "unstyled_operating_page"), "(absent)");
  EXPECT_FALSE(
      ReadFile().FindBool("PhiAgentUnstyledOperatingPage").has_value());
  Send(R"({"v":1,"type":"set_unstyled_operating_page","text":"on"})");
  EXPECT_EQ(true, ReadFile().FindBool("PhiAgentUnstyledOperatingPage"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "unstyled_operating_page")))
      << Last();
  Send(R"({"v":1,"type":"set_unstyled_operating_page","text":"off"})");
  EXPECT_EQ(false, ReadFile().FindBool("PhiAgentUnstyledOperatingPage"));
  EXPECT_EQ(Member(Last(), "unstyled_operating_page"), "(absent)");
}

// Mac DeveloperSettingsView.swift:467-471 stores it at once
// (PhiPreferences.swift:517, default off here): "Allow agents
// to operate your Spaces" is stored under Mac's key and shown; nothing is
// written before the user changes it.
TEST_F(DeveloperSettingsTest, TheUserSpaceOperationsSwitchIsStoredAndShown) {
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "user_space_operations"), "(absent)");
  EXPECT_FALSE(
      ReadFile().FindBool("PhiAgentUserSpaceOperationsEnabled").has_value());
  Send(R"({"v":1,"type":"set_user_space_operations","text":"on"})");
  EXPECT_EQ(true, ReadFile().FindBool("PhiAgentUserSpaceOperationsEnabled"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "user_space_operations")))
      << Last();
  Send(R"({"v":1,"type":"set_user_space_operations","text":"off"})");
  EXPECT_EQ(false, ReadFile().FindBool("PhiAgentUserSpaceOperationsEnabled"));
  EXPECT_EQ(Member(Last(), "user_space_operations"), "(absent)");
}

TEST_F(DeveloperSettingsTest, TheUserSpaceOperationsSwitchIsShownAfterRestart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kAgentUserSpaceOperationsEnabled, true);
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "user_space_operations")))
      << Last();
}

// It applies at once (Mac posts .agentUnstyledOperatingPageDidChange on each
// set, :620-621) and at start.
TEST_F(DeveloperSettingsTest, TheUnstyledOperatingPageSwitchIsMirrored) {
  Start();
  OpenSettings();
  EXPECT_FALSE(shell_.UnstyledOperatingPage());
  Send(R"({"v":1,"type":"set_unstyled_operating_page","text":"on"})");
  EXPECT_TRUE(shell_.UnstyledOperatingPage());
  Send(R"({"v":1,"type":"set_unstyled_operating_page","text":"off"})");
  EXPECT_FALSE(shell_.UnstyledOperatingPage());
}

TEST_F(DeveloperSettingsTest, TheUnstyledOperatingPageSwitchIsMirroredAtStart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kAgentUnstyledOperatingPage, true);
  Start();
  EXPECT_TRUE(shell_.UnstyledOperatingPage());
}

TEST_F(DeveloperSettingsTest, AProfileNotAllowedIsStoredByIdAndUnknownIdsStay) {
  // A profile that was deleted since: its id stays in the file.
  OpenGlobalPreferences(root_.string())
      ->SetStringList(kAgentDisallowedProfileIds, {"Gone"});
  port_.profiles_json = kWithWork;
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","allowed":true},)"
                     R"({"id":"Profile 1","name":"Work","allowed":true}])",
                     Member(Last(), "agent_profiles")))
      << Last();
  Send(R"({"v":1,"type":"set_agent_profile","profile_id":"Profile 1",)"
       R"("text":"off"})");
  EXPECT_EQ((std::vector<std::string>{"Gone", "Profile 1"}),
            OpenGlobalPreferences(root_.string())
                ->StringList(kAgentDisallowedProfileIds));
  EXPECT_TRUE(JsonEq(R"({"id":"Profile 1","name":"Work","allowed":false})",
                     Item(Last(), "agent_profiles", "Profile 1")))
      << Last();
  Send(R"({"v":1,"type":"set_agent_profile","profile_id":"Profile 1",)"
       R"("text":"on"})");
  EXPECT_EQ((std::vector<std::string>{"Gone"}),
            OpenGlobalPreferences(root_.string())
                ->StringList(kAgentDisallowedProfileIds));
  // Nothing in the file changed for a value that was already so.
  Send(R"({"v":1,"type":"set_agent_profile","profile_id":"Profile 1",)"
       R"("text":"on"})");
  EXPECT_EQ((std::vector<std::string>{"Gone"}),
            OpenGlobalPreferences(root_.string())
                ->StringList(kAgentDisallowedProfileIds));
}

TEST_F(DeveloperSettingsTest, ADisallowedProfileIsStillOffAfterARestart) {
  port_.profiles_json = kWithWork;
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_agent_profile","profile_id":"Profile 1",)"
       R"("text":"off"})");
  EXPECT_EQ((std::vector<std::string>{"Profile 1"}),
            OpenGlobalPreferences(root_.string())
                ->StringList(kAgentDisallowedProfileIds));
}

// "Do not ask again" of the close-Incognito-Space
// confirmation is PhiPreferences.json's suppressCloseIncognitoSpaceWarning
// (Mac PhiPreferences.swift:175, :241), read when the question would be
// asked and written by "Close" with the box on.
class CloseIncognitoPreferenceTest : public MenuDeleteTest {
 protected:
  // Ctrl+Alt+N in `phi` and its Browser `window` arrives; then Ctrl+W on
  // its only tab.
  void MakeAndCloseLastTab(ShellId phi, int64_t from, int64_t window) {
    bool handled = false;
    shell_.OnShellKey(
        phi, from, 0x4E,
        phi_framework::kShellKeyCtrl | phi_framework::kShellKeyAlt, &handled);
    host_.RunTasks();
    framework_.RequestedBrowser(window, instances_.next_token - 1);
    host_.RunTasks();
    shell_.OnShellKey(phi, window, 0x57, phi_framework::kShellKeyCtrl,
                      &handled);
    host_.RunTasks();
  }
};

TEST_F(CloseIncognitoPreferenceTest, TheTickIsKeptInThePreferencesFile) {
  const ShellId phi = StartWithWork();
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kSuppressCloseIncognitoSpaceWarning));
  MakeAndCloseLastTab(phi, 100, 200);
  ASSERT_EQ(Opens("dialog"), 1u);
  Answer(phi, "dialog", "button", R"("button":"close","checked":true)");
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())
                  ->Setting(kSuppressCloseIncognitoSpaceWarning));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  // The next close does not ask.
  MakeAndCloseLastTab(phi, 100, 201);
  EXPECT_EQ(Opens("dialog"), 1u);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200, 201}));
}

// The agent notification card's popup mode, chosen in the
// card head's menu, is PhiPreferences.json's PhiAgentNotificationPopupMuted
// (Mac keeps it in the account's defaults, notificationPopupMode,
// AccountUserDefaults.swift:361-386: Linux has no per-account store).
class NotificationPopupPreferenceTest : public MenuDeleteTest {
 protected:
  void OpenCardMenu(ShellId phi) {
    shell_.OnShellPageMessage(
        phi, R"({"v":1,"type":"notification_menu","x":40,"y":700})");
    host_.RunTasks();
  }
  // Whether the menu's row "Mute" is ticked.
  bool MuteTicked(ShellId phi) {
    const std::string row =
        OverlayMenuRow(LastOpen(phi, "menu"), "notification_mute");
    EXPECT_FALSE(row.empty());
    return row.find("\"checked\":true") != std::string::npos;
  }
};

TEST_F(NotificationPopupPreferenceTest, MuteIsKeptInThePreferencesFile) {
  const ShellId phi = StartWithWork();
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kAgentNotificationPopupMuted));
  OpenCardMenu(phi);
  EXPECT_FALSE(MuteTicked(phi));
  Answer(phi, "menu", "choose", R"("item":"notification_mute")");
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())
                  ->Setting(kAgentNotificationPopupMuted));
  OpenCardMenu(phi);
  Answer(phi, "menu", "choose", R"("item":"notification_popup")");
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kAgentNotificationPopupMuted));
}

// The stored mode holds after a restart: the menu of the next run ticks it.
TEST_F(NotificationPopupPreferenceTest, AStoredMuteSurvivesARestart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kAgentNotificationPopupMuted, true);
  const ShellId phi = StartWithWork();
  OpenCardMenu(phi);
  EXPECT_TRUE(MuteTicked(phi));
}

// Whether the sidebar is hidden is PhiPreferences.json's
// sidebarCollapsed, Mac's key and its only value for every window
// (PhiPreferences.swift:368-375; app defaults, not synced). Read at start;
// a missing or non-bool value reads shown and reading never writes (Choice:
// Mac migrates and writes at its first read, ShellSplitViewController.swift:
// 501-508; Linux has nothing to migrate).
class SidebarTogglePreferenceTest : public MenuDeleteTest {
 protected:
  fs::path File() const { return root_ / "Phi" / "PhiPreferences.json"; }
  std::string FileText() const {
    std::ifstream in(File(), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }
  std::optional<bool> Stored() const {
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(FileText(), base::JSON_PARSE_RFC);
    return dict ? dict->FindBool("sidebarCollapsed") : std::nullopt;
  }
};

TEST_F(SidebarTogglePreferenceTest, SidebarToggleAStoredTrueStartsHidden) {
  OpenGlobalPreferences(root_.string())->SetSetting(kSidebarCollapsed, true);
  StartWithWork();
  EXPECT_TRUE(shell_.sidebar_hidden());
}

TEST_F(SidebarTogglePreferenceTest, SidebarToggleAMissingValueReadsShown) {
  StartWithWork();
  EXPECT_FALSE(shell_.sidebar_hidden());
  EXPECT_EQ(std::nullopt, Stored());
}

// Compares the whole file: a build without sign-in (PHI_OSS_BUILD) opens its
// Phi window at once, whose session restore mark lands in the same file.
#if !defined(PHI_OSS_BUILD)
TEST_F(SidebarTogglePreferenceTest, SidebarToggleANonBoolReadsShownUnwritten) {
  fs::create_directories(root_ / "Phi");
  const std::string text = R"({"sidebarCollapsed":"yes"})";
  {
    std::ofstream out(File(), std::ios::binary);
    out << text;
  }
  StartWithWork();
  EXPECT_FALSE(shell_.sidebar_hidden());
  EXPECT_EQ(text, FileText());
}
#endif  // !defined(PHI_OSS_BUILD)

// The page's button stores the bool at once (Mac 0.3 s later,
// ShellSplitViewController.swift:320-324, the same file content; Choice).
TEST_F(SidebarTogglePreferenceTest, SidebarToggleTheButtonStoresTheBool) {
  const ShellId phi = StartWithWork();
  shell_.SetLayoutMode(LayoutMode::kBalanced);
  shell_.OnShellPageMessage(phi, R"({"v":1,"type":"toggle_sidebar"})");
  host_.RunTasks();
  EXPECT_EQ(std::optional<bool>(true), Stored());
  shell_.OnShellPageMessage(phi, R"({"v":1,"type":"toggle_sidebar"})");
  host_.RunTasks();
  EXPECT_EQ(std::optional<bool>(false), Stored());
}

// A "Bottom Buttons" row of the tab area's menu is
// PhiPreferences.json's setting under Mac's name, and holds after a restart.
class FooterButtonsPreferenceTest : public MenuDeleteTest {
 protected:
  void OpenAreaMenu(ShellId phi) {
    shell_.OnShellPageMessage(phi,
                              R"({"v":1,"type":"area_menu","x":40,"y":600})");
    host_.RunTasks();
  }
  // Whether the menu's row `id` is ticked.
  bool Ticked(ShellId phi, const char* id) {
    const std::string menu = LastOpen(phi, "menu");
    const std::string row = OverlayMenuRow(menu, id);
    EXPECT_FALSE(row.empty()) << menu;
    return row.find("\"checked\":true") != std::string::npos;
  }
};

TEST_F(FooterButtonsPreferenceTest, AChosenRowIsKeptInThePreferencesFile) {
  const ShellId phi = StartWithWork();
  OpenAreaMenu(phi);
  EXPECT_TRUE(Ticked(phi, "footer_downloads"));
  Answer(phi, "menu", "choose", R"("item":"footer_downloads")");
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kSidebarBottomBarShowsDownloads));
  EXPECT_TRUE(OpenGlobalPreferences(root_.string())
                  ->Setting(kSidebarBottomBarShowsProfile));
}

TEST_F(FooterButtonsPreferenceTest, AStoredChoiceSurvivesARestart) {
  OpenGlobalPreferences(root_.string())
      ->SetSetting(kSidebarBottomBarShowsProfile, false);
  const ShellId phi = StartWithWork();
  OpenAreaMenu(phi);
  EXPECT_FALSE(Ticked(phi, "footer_profile"));
  EXPECT_TRUE(Ticked(phi, "footer_downloads"));
}

// "Feedback" is listed only for a signed-in user
// (TabAreaContextMenuHelper.swift:249-252), and is Mac's setting
// sidebarBottomBarShowsFeedback (PhiPreferences.swift:163).
TEST_F(FooterButtonsPreferenceTest, AGuestsMenuHasNoFeedbackRow) {
  const ShellId phi = StartWithWork();
  OpenAreaMenu(phi);
  EXPECT_EQ(std::string::npos,
            LastOpen(phi, "menu").find(R"("id":"footer_feedback")"));
}

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(FooterButtonsPreferenceTest, ASignedInUsersFeedbackRowIsKept) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  const ShellId phi = StartWithWork();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  OpenAreaMenu(phi);
  EXPECT_TRUE(Ticked(phi, "footer_feedback"));
  Answer(phi, "menu", "choose", R"("item":"footer_feedback")");
  EXPECT_FALSE(OpenGlobalPreferences(root_.string())
                   ->Setting(kSidebarBottomBarShowsFeedback));
  OpenAreaMenu(phi);
  EXPECT_FALSE(Ticked(phi, "footer_feedback"));
  delegate_.SetAuthSession(nullptr);
}
#endif  // !defined(PHI_OSS_BUILD)

// The feedback form through the delegate.
class FeedbackDelegateTest : public FooterButtonsPreferenceTest {
 protected:
  void SignedIn(AuthSession* auth) {
    SaveSession("auth0|abc", kLoginPhaseDone);
    delegate_.SetAuthSession(auth);
    http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  }
  // The job directories of the account's queue.
  std::vector<fs::path> Jobs() const {
    std::vector<fs::path> jobs;
    const fs::path outbox =
        fs::path(AccountDir(std::string(port::AccountDirName("auth0|abc")))) /
        "feedbackOutbox";
    if (fs::is_directory(outbox)) {
      for (const auto& entry : fs::directory_iterator(outbox)) {
        jobs.push_back(entry.path());
      }
    }
    return jobs;
  }
  // The request id of the last logs call.
  int LastLogsRequest() const {
    for (size_t i = port_.log.size(); i-- > 0;) {
      if (port_.log[i].rfind("feedback-logs:", 0) == 0) {
        return std::stoi(port_.log[i].substr(port_.log[i].rfind(':') + 1));
      }
    }
    return -1;
  }
};

// phi_framework_api.h:635-639; Mac PhiChromiumCoordinator.swift:1994-1996:
// the Phi window the user is looking at, for a guest too.
TEST_F(FeedbackDelegateTest, ChromiumsRequestOpensTheFormInThePhiWindow) {
  const ShellId phi = StartWithWork();
  delegate_.OnShowFeedbackRequested();
  host_.RunTasks();
  EXPECT_FALSE(LastOpen(phi, "feedback").empty());
}

// Mac FeedbackViewController.swift:127-163, FeedbackOutbox.swift:303-325:
// a signed-in user's report lands in that account's queue.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(FeedbackDelegateTest, ASentReportIsQueuedInTheAccountsDirectory) {
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  SignedIn(&auth);
  const ShellId phi = StartWithWork();
  shell_.OnShellPageMessage(phi, R"({"v":1,"type":"feedback_button"})");
  host_.RunTasks();
  ASSERT_FALSE(LastOpen(phi, "feedback").empty());
  Answer(phi, "feedback", "feedback",
         R"("action":"send","text":"It froze","url":"")");
  ASSERT_NE(-1, LastLogsRequest());
  EXPECT_TRUE(Jobs().empty());
  delegate_.OnFeedbackSystemLogs(LastLogsRequest(), "key: value\n");
  host_.RunTasks();
  const std::vector<fs::path> jobs = Jobs();
  ASSERT_EQ(1u, jobs.size());
  std::ifstream in(jobs[0] / "manifest.json");
  const std::string manifest((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
  EXPECT_NE(std::string::npos, manifest.find("\"It froze\""));
  EXPECT_NE(std::string::npos, manifest.find("\"queued\""));
  EXPECT_NE(std::string::npos,
            manifest.find(jobs[0].filename().string()));  // The id.
  EXPECT_TRUE(fs::exists(jobs[0] / "logs" / "system_logs.txt"));
  delegate_.SetAuthSession(nullptr);
}
#endif  // !defined(PHI_OSS_BUILD)

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
// The uploader runs for the signed-in
// account when the client has started (Mac AppController.swift:188,
// FeedbackOutbox.swift:1436-1456) and when Send has stored a report
// (FeedbackOutbox.swift:132-133), against the test tenant's own origin.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
class FeedbackUploadDelegateTest : public FeedbackDelegateTest {
 protected:
  void SetUp() override {
    FeedbackDelegateTest::SetUp();
    config_ = TestAuthConfig("http://127.0.0.1:4321").value_or(AuthConfig());
    ASSERT_EQ("http", config_.scheme);
    delegate_.SetFeedbackHttpForTest(&http_);
  }
  std::unique_ptr<AuthSession> Session() {
    return std::make_unique<AuthSession>(
        config_, &http_, &secrets_, TokenStorage::kCryptohome,
        [](size_t n) { return std::string(n, 'x'); });
  }
  // The URLs of the requests made, held or answered.
  std::vector<std::string> Urls() const {
    std::vector<std::string> urls;
    urls.reserve(http_.requests.size());
    for (const HttpRequest& request : http_.requests) {
      urls.push_back(request.url);
    }
    return urls;
  }
  static constexpr char kPresign[] =
      "http://127.0.0.1:4321/api/auth/feedback/v2/attachments/presign";
  AuthConfig config_;
};

TEST_F(FeedbackUploadDelegateTest, AJobQueuedBeforeTheStartIsSentAtTheStart) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  FeedbackJob job;
  job.id = "JOB-A";
  job.description = "It froze";
  job.system_logs = "key: value\n";
  ASSERT_EQ("", WriteFeedbackJob(
                    AccountDir(std::string(port::AccountDirName("auth0|abc"))),
                    job, [] { return true; }));
  std::unique_ptr<AuthSession> auth = Session();
  delegate_.SetAuthSession(auth.get());
  http_.hold = true;
  StartWithWork();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  // The run asked for the token: one refresh, which the start's Validate
  // shares (auth_session.cc Validate).
  ASSERT_EQ(1u, http_.held.size());
  EXPECT_EQ("http://127.0.0.1:4321/oauth/token", http_.held[0].request.url);
  http_.Release(0, FakeHttp::Ok(R"({"access_token":"AT"})"));
  ASSERT_EQ(2u, http_.held.size());
  EXPECT_EQ(kPresign, http_.held[1].request.url);
  EXPECT_EQ("Bearer AT", [&] {
    for (const auto& [key, value] : http_.held[1].request.headers) {
      if (key == "Authorization") {
        return value;
      }
    }
    return std::string();
  }());
  delegate_.SetAuthSession(nullptr);
}

TEST_F(FeedbackUploadDelegateTest, ASentReportIsSentAtOnce) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  std::unique_ptr<AuthSession> auth = Session();
  delegate_.SetAuthSession(auth.get());
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  const ShellId phi = StartWithWork();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  const std::vector<std::string> before = Urls();
  EXPECT_EQ(0, std::count(before.begin(), before.end(), kPresign));
  http_.hold = true;
  shell_.OnShellPageMessage(phi, R"({"v":1,"type":"feedback_button"})");
  host_.RunTasks();
  Answer(phi, "feedback", "feedback",
         R"("action":"send","text":"It froze","url":"")");
  delegate_.OnFeedbackSystemLogs(LastLogsRequest(), "key: value\n");
  host_.RunTasks();
  ASSERT_EQ(1u, Jobs().size());
  const std::vector<std::string> urls = Urls();
  EXPECT_EQ(1, std::count(urls.begin(), urls.end(), kPresign));
  delegate_.SetAuthSession(nullptr);
}

// The uploader's waits go through the shell host's PostTask (2 s
// after a failed try), and the next try comes when that task runs.
TEST_F(FeedbackUploadDelegateTest, ATriesWaitIsAShellHostTask) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  FeedbackJob job;
  job.id = "JOB-A";
  job.description = "It froze";
  job.system_logs = "key: value\n";
  ASSERT_EQ("", WriteFeedbackJob(
                    AccountDir(std::string(port::AccountDirName("auth0|abc"))),
                    job, [] { return true; }));
  std::unique_ptr<AuthSession> auth = Session();
  delegate_.SetAuthSession(auth.get());
  http_.hold = true;
  StartWithWork();
  ASSERT_EQ(1u, http_.held.size());
  http_.Release(0, FakeHttp::Ok(R"({"access_token":"AT"})"));
  ASSERT_EQ(2u, http_.held.size());
  host_.tasks.clear();
  http_.Release(1, FakeHttp::Status(503, ""));
  bool waits = false;
  for (const auto& task : host_.tasks) {
    waits = waits || task.delay_ms == 2000;
  }
  EXPECT_TRUE(waits);
  EXPECT_EQ(2u, http_.held.size());
  host_.RunTasks();
  ASSERT_EQ(3u, http_.held.size());
  EXPECT_EQ(kPresign, http_.held[2].request.url);
  delegate_.SetAuthSession(nullptr);
}

// A job given up at the start, when
// no Phi window is active yet, is told in the first Phi window shown.
TEST_F(FeedbackUploadDelegateTest, AGiveUpAtTheStartIsToldInTheFirstWindow) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  const std::string account =
      AccountDir(std::string(port::AccountDirName("auth0|abc")));
  FeedbackJob job;
  job.id = "JOB-A";
  job.description = "Filed a week ago";
  job.created_at =
      static_cast<int64_t>(std::time(nullptr)) - int64_t{8} * 24 * 3600;
  ASSERT_EQ("", WriteFeedbackJob(account, job, [] { return true; }));
  const fs::path manifest =
      fs::path(account) / "feedbackOutbox" / "JOB-A" / "manifest.json";
  std::string text;
  {
    std::ifstream in(manifest);
    text.assign(std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>());
  }
  const size_t at = text.find("\"retryCount\": 0");
  ASSERT_NE(std::string::npos, at) << text;
  text.replace(at, 15, "\"retryCount\": 5");
  std::ofstream(manifest) << text;
  std::unique_ptr<AuthSession> auth = Session();
  delegate_.SetAuthSession(auth.get());
  http_.hold = true;
  const ShellId phi = StartWithWork();
  EXPECT_FALSE(fs::exists(manifest.parent_path()));
  for (const auto& call : http_.held) {
    EXPECT_EQ(std::string::npos, call.request.url.find("/feedback/"));
  }
  EXPECT_EQ(1u, shell_.overlay().NoticeCount(phi));
  delegate_.SetAuthSession(nullptr);
}

TEST_F(FeedbackUploadDelegateTest, AGuestsStartSendsNothing) {
  FeedbackJob job;
  job.id = "JOB-A";
  job.description = "It froze";
  ASSERT_EQ("", WriteFeedbackJob(
                    AccountDir(std::string(port::AccountDirName("auth0|abc"))),
                    job, [] { return true; }));
  StartWithWork();
  for (const std::string& url : Urls()) {
    EXPECT_EQ(std::string::npos, url.find("/feedback/")) << url;
  }
}
#endif  // !defined(PHI_OSS_BUILD)
#endif

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
// The avatar follows the account the windows show
// (Mac activateAuthenticatedAccountIfNeeded, Account.swift:170-178), and a
// sign-out removes what was kept for it (clearCachedAccount, :376-400,
// called from AuthManager.swift:1217).
class AvatarDelegateTest : public FeedbackDelegateTest {
 protected:
  void SetUp() override {
    FeedbackDelegateTest::SetUp();
    config_ = TestAuthConfig("http://127.0.0.1:4321").value_or(AuthConfig());
    delegate_.SetAvatarHttpForTest(&avatar_http_);
    avatar_http_.hold = true;
  }
  std::unique_ptr<AuthSession> Session() {
    return std::make_unique<AuthSession>(
        config_, &http_, &secrets_, TokenStorage::kCryptohome,
        [](size_t n) { return std::string(n, 'x'); });
  }
  // The last "avatar" number a window's footer was told; -1 for none.
  int LastAvatar(ShellId phi) const {
    int last = -1;
    for (const FakeShellHost::Post& post : host_.posts) {
      const size_t at = post.json.find("\"avatar\":");
      if (post.shell == phi && at != std::string::npos) {
        last = std::stoi(post.json.substr(at + 9));
      }
    }
    return last;
  }
  std::string Kept(const char* file) const {
    return (fs::path(
                AccountDir(std::string(port::AccountDirName("auth0|abc")))) /
            file)
        .string();
  }
  static HttpResponse Image() {
    HttpResponse r = FakeHttp::Ok(std::string("\x89PNG\r\n\x1a\nimg", 11));
    r.content_type = "image/png";
    return r;
  }
  AuthConfig config_;
  FakeHttp avatar_http_;
};

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(AvatarDelegateTest, ASignedInStartFetchesAndShowsTheAccountsPicture) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  std::unique_ptr<AuthSession> auth = Session();
  delegate_.SetAuthSession(auth.get());
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  const ShellId phi = StartWithWork();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  ASSERT_EQ(1u, avatar_http_.held.size());
  EXPECT_EQ("http://127.0.0.1:4321/api/auth/profile",
            avatar_http_.held[0].request.url);
  avatar_http_.Release(
      0,
      FakeHttp::Ok(R"({"code":0,"message":"ok","data":{"auth0_id":)"
                   R"("auth0|abc","picture":"http://127.0.0.1:4321/a.png"}})"));
  ASSERT_EQ(2u, avatar_http_.held.size());
  EXPECT_EQ("http://127.0.0.1:4321/a.png", avatar_http_.held[1].request.url);
  avatar_http_.Release(1, Image());
  host_.RunTasks();
  EXPECT_GT(LastAvatar(phi), 0);
  EXPECT_TRUE(fs::exists(Kept(kAccountAvatarFile)));

  // A sign-out removes the kept profile and picture.
  delegate_.access()->SignOut();
  host_.RunTasks();
  EXPECT_FALSE(fs::exists(Kept(kAccountAvatarFile)));
  EXPECT_FALSE(fs::exists(Kept(kAccountProfileFile)));
  delegate_.SetAuthSession(nullptr);
}
#endif  // !defined(PHI_OSS_BUILD)

TEST_F(AvatarDelegateTest, AGuestFetchesNothingAndShowsThePlaceholder) {
  SaveGuestChoice();
  const ShellId phi = StartWithWork();
  ASSERT_EQ(Access::kGuest, delegate_.access()->access());
  EXPECT_TRUE(avatar_http_.requests.empty());
  EXPECT_EQ(0, std::max(0, LastAvatar(phi)));
}
#endif

TEST_F(FeedbackDelegateTest, AGuestsSendQueuesNothing) {
  port_.fetch_feedback_logs = false;
  const ShellId phi = StartWithWork();
  delegate_.OnShowFeedbackRequested();
  host_.RunTasks();
  Answer(phi, "feedback", "feedback",
         R"("action":"send","text":"It froze","url":"")");
  EXPECT_TRUE(Jobs().empty());
  EXPECT_FALSE(fs::exists(root_ / "Phi" / "users" / kGuestDataAccountId /
                          "feedbackOutbox"));
}

// "Agent access request" in the Phi window, through the
// delegate. Allow turns Developer mode and the switch on through the
// settings' own paths (persisted, the channel's switch on, an open settings
// window shown both at once) and only then answers.
class AgentAccessDelegateTest : public MenuDeleteTest {
 protected:
  AgentChannel channel_;
};

TEST_F(AgentAccessDelegateTest, AllowTurnsOnDeveloperModeAndTheSwitch) {
  delegate_.SetAgentChannel(&channel_);
  const ShellId phi = StartWithWork();
  OpenSettings();
  ASSERT_FALSE(channel_.switch_on());
  std::vector<std::string> events;
  AgentAccessRequest request;
  request.id = 1;
  request.pid = 42;
  request.program = "/usr/bin/node";
  shell_.agent_access()->AskAgentAccess(request, [&](AgentAccessAnswer answer) {
    events.push_back(answer == AgentAccessAnswer::kAllowed
                         ? std::string("allowed ") +
                               (channel_.switch_on() ? "on" : "off")
                         : "other");
  });
  EXPECT_NE(LastOpen(phi, "dialog").find("Agent access request"),
            std::string::npos);
  Press(phi, "allow");
  EXPECT_EQ(std::vector<std::string>{"allowed on"}, events);
  std::unique_ptr<GlobalPreferences> file =
      OpenGlobalPreferences(root_.string());
  EXPECT_TRUE(file->Setting(kDeveloperModeEnabled));
  EXPECT_TRUE(file->Setting(kCDPAgentAccessEnabled));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "developer_mode")));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "agent_access")));
  channel_.Stop();
}

TEST_F(AgentAccessDelegateTest, DenyChangesNoSetting) {
  delegate_.SetAgentChannel(&channel_);
  const ShellId phi = StartWithWork();
  std::vector<AgentAccessAnswer> answers;
  shell_.agent_access()->AskAgentAccess(
      AgentAccessRequest{1, 42, "/usr/bin/node"},
      [&](AgentAccessAnswer answer) { answers.push_back(answer); });
  Press(phi, "deny");
  EXPECT_EQ(std::vector<AgentAccessAnswer>{AgentAccessAnswer::kDenied},
            answers);
  EXPECT_FALSE(channel_.switch_on());
  EXPECT_FALSE(
      OpenGlobalPreferences(root_.string())->Setting(kDeveloperModeEnabled));
  channel_.Stop();
}

// Settings, Advanced: "Color appearance" (Mac GeneralSettingView.swift:
// 211-225, ThemeManager.swift:71-79): stored as PhiUserAppearanceChoice,
// shown in the settings state, and pushed to the framework's SetAppearance
// (phi_framework_api.h:1966-1975) once at start and on every change.
class AppearanceSettingsTest : public DeveloperSettingsTest {
 protected:
  std::vector<std::string> Pushes() const {
    std::vector<std::string> out;
    for (const std::string& entry : port_.log) {
      if (entry.rfind("appearance=", 0) == 0) {
        out.push_back(entry);
      }
    }
    return out;
  }
};

TEST_F(AppearanceSettingsTest, TheDefaultSystemIsPushedOnceAtStart) {
  Start();
  EXPECT_EQ(std::vector<std::string>{"appearance=0"}, Pushes());
  OpenSettings();
  EXPECT_EQ(Member(Last(), "appearance"), "(absent)");
}

TEST_F(AppearanceSettingsTest, TheStoredChoiceIsPushedAtStart) {
  OpenGlobalPreferences(root_.string())
      ->SetIntSetting(kUserAppearanceChoice, 2);
  Start();
  EXPECT_EQ(std::vector<std::string>{"appearance=2"}, Pushes());
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"("dark")", Member(Last(), "appearance")));
}

TEST_F(AppearanceSettingsTest, APressIsStoredShownAndPushed) {
  Start();
  OpenSettings();
  Send(R"({"v":1,"type":"set_appearance","text":"dark"})");
  EXPECT_EQ(2, ReadFile().FindInt("PhiUserAppearanceChoice"));
  EXPECT_TRUE(JsonEq(R"("dark")", Member(Last(), "appearance")));
  Send(R"({"v":1,"type":"set_appearance","text":"light"})");
  EXPECT_EQ(1, ReadFile().FindInt("PhiUserAppearanceChoice"));
  EXPECT_TRUE(JsonEq(R"("light")", Member(Last(), "appearance")));
  Send(R"({"v":1,"type":"set_appearance","text":"system"})");
  EXPECT_EQ(0, ReadFile().FindInt("PhiUserAppearanceChoice"));
  EXPECT_EQ(Member(Last(), "appearance"), "(absent)");
  EXPECT_EQ((std::vector<std::string>{"appearance=0", "appearance=2",
                                      "appearance=1", "appearance=0"}),
            Pushes());
}

TEST_F(AppearanceSettingsTest, AnUnknownChoiceIsDropped) {
  Start();
  OpenSettings();
  for (const char* text : {"Dark", "2", "auto", ""}) {
    Send(std::string(R"({"v":1,"type":"set_appearance","text":")") + text +
         "\"}");
  }
  EXPECT_FALSE(ReadFile().FindInt("PhiUserAppearanceChoice"));
  EXPECT_EQ(std::vector<std::string>{"appearance=0"}, Pushes());
}

// --- "Archive tabs after" -------------------------------------------------
// The setting lives in the data account's own archive file
// (<account>/localDB/TabArchive.sqlite), opened and closed
// with the account's core store.
class ArchiveSettingsDelegateTest : public ProfilesPaneTest {
 protected:
  // Auto Archive's periodic scan posts itself again while a profile is on:
  // every profile of every account's file goes Off first, so the scan the
  // base's RunTasks runs ends it and no posted task is left behind.
  void TearDown() override {
    std::vector<std::string> dirs;
    for (const auto& entry : fs::recursive_directory_iterator(root_)) {
      if (entry.path().filename() == "TabArchive.sqlite") {
        dirs.push_back(entry.path().parent_path().string());
      }
    }
    for (const std::string& dir : dirs) {
      TabArchiveStore store;
      if (store.Open(dir) == TabArchiveStore::OpenResult::kOk) {
        const auto all = store.Preferences();
        for (const auto& [profile, preference] :
             all.value_or(std::map<std::string, TabArchivePreference>())) {
          store.SetPreference(profile, 0, 1);
        }
      }
    }
    host_.RunTasks();
    ProfilesPaneTest::TearDown();
  }
  static std::string Archive(const std::string& id, const std::string& text) {
    return R"({"v":1,"type":"set_archive_after","profile_id":")" + id +
           R"(","text":")" + text + "\"}";
  }
  std::string GuestArchiveDir() const {
    return AccountDir(kGuestDataAccountId) + "/localDB";
  }
  // What the file says now, read through a store of its own.
  std::optional<TabArchivePreference> Stored(const std::string& dir,
                                             const std::string& profile) {
    TabArchiveStore store;
    if (store.Open(dir) != TabArchiveStore::OpenResult::kOk) {
      return std::nullopt;
    }
    return store.Preference(profile);
  }
  void Seed(const std::string& dir, const std::string& profile, int minutes) {
    fs::create_directories(dir);
    TabArchiveStore store;
    ASSERT_EQ(store.Open(dir), TabArchiveStore::OpenResult::kOk);
    ASSERT_TRUE(store.SetPreference(profile, minutes, 1));
  }
};

TEST_F(ArchiveSettingsDelegateTest, AChoiceIsStoredWithTheClocksTime) {
  delegate_.SetWallClockForTest([] { return int64_t{1765000000000}; });
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(0)", Member(Last(), "archive_after"))) << Last();
  Send(Archive("Default", "4320"));
  EXPECT_TRUE(JsonEq(R"(4320)", Member(Last(), "archive_after"))) << Last();
  EXPECT_EQ(Member(Last(), "archive_error"), "(absent)") << Last();
  const TabArchivePreference stored =
      Stored(GuestArchiveDir(), "Default")
          .value_or(TabArchivePreference{.idle_minutes = -1});
  EXPECT_EQ(stored.idle_minutes, 4320);
  EXPECT_EQ(stored.enabled_at_ms, 1765000000000);
}

TEST_F(ArchiveSettingsDelegateTest, AStoredChoiceIsShownAfterARestart) {
  Seed(GuestArchiveDir(), "Default", 4320);
  Start();
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(4320)", Member(Last(), "archive_after"))) << Last();
}

// Auto Archive's scan follows the setting: with every
// profile Off nothing is posted; turning one on posts the scan 30 s later
// (T2) and the 300 s one (T1).
TEST_F(ArchiveSettingsDelegateTest, TurningAProfileOnStartsTheScan) {
  const auto posted = [this](int32_t delay) {
    return std::count_if(
        host_.tasks.begin(), host_.tasks.end(),
        [delay](const auto& task) { return task.delay_ms == delay; });
  };
  Start();
  OpenSettings();
  EXPECT_EQ(posted(30000), 0);
  EXPECT_EQ(posted(300000), 0);
  Send(Archive("Default", "4320"));
  EXPECT_EQ(posted(30000), 1);
  EXPECT_EQ(posted(300000), 1);
}

// A store opened with a profile on starts the scan (OpenDataAccount).
TEST_F(ArchiveSettingsDelegateTest, AStoredChoiceStartsTheScanAtStart) {
  Seed(GuestArchiveDir(), "Default", 720);
  Start();
  EXPECT_EQ(
      std::count_if(host_.tasks.begin(), host_.tasks.end(),
                    [](const auto& task) { return task.delay_ms == 300000; }),
      1);
}

TEST_F(ArchiveSettingsDelegateTest, AnUnreadableFileIsKeptAndTheErrorShown) {
  fs::create_directories(GuestArchiveDir());
  const fs::path file = fs::path(GuestArchiveDir()) / "TabArchive.sqlite";
  const std::string garbage(4096, 'Z');
  {
    std::ofstream out(file, std::ios::binary);
    out << garbage;
  }
  Start();
  OpenSettings();
  EXPECT_EQ(Member(Last(), "archive_after"), "(absent)") << Last();
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "archive_error"))) << Last();
  Send(Archive("Default", "720"));
  EXPECT_TRUE(JsonEq(R"(true)", Member(Last(), "archive_error"))) << Last();
  std::ifstream in(file, std::ios::binary);
  EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in),
                        std::istreambuf_iterator<char>()),
            garbage);
}

// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(ArchiveSettingsDelegateTest, ASignedInAccountHasItsOwnFile) {
  Seed(GuestArchiveDir(), "Default", 4320);
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  Start();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  OpenSettings();
  EXPECT_TRUE(JsonEq(R"(0)", Member(Last(), "archive_after"))) << Last();
  Send(Archive("Default", "1440"));
  const std::string account_dir =
      AccountDir(std::string(port::AccountDirName("auth0|abc"))) + "/localDB";
  EXPECT_EQ(Stored(account_dir, "Default")
                .value_or(TabArchivePreference{.idle_minutes = -1})
                .idle_minutes,
            1440);
  EXPECT_EQ(Stored(GuestArchiveDir(), "Default")
                .value_or(TabArchivePreference{.idle_minutes = -1})
                .idle_minutes,
            4320);
}
#endif  // !defined(PHI_OSS_BUILD)

// Mac ProfileManager.swift:398-408: a deleted profile's archive rows go.
TEST_F(ArchiveSettingsDelegateTest, ADeletedProfilesSettingGoes) {
  Seed(GuestArchiveDir(), "Profile 1", 720);
  Seed(GuestArchiveDir(), "Default", 1440);
  Start();
  OpenSettings();
  port_.profiles_json = kWithWork;
  port_.profiles_after_delete = kOnlyDefault;
  Send(kDelete);
  EXPECT_EQ(Stored(GuestArchiveDir(), "Profile 1")
                .value_or(TabArchivePreference{.idle_minutes = -1})
                .idle_minutes,
            0);
  EXPECT_EQ(Stored(GuestArchiveDir(), "Default")
                .value_or(TabArchivePreference{.idle_minutes = -1})
                .idle_minutes,
            1440);
}

// --- Archived Tabs restore -------------------------------------------------
// The page's restore request reaches the restorer (client/archive_restore.h)
// through the delegate: the account's store, the profile's stored Spaces,
// the Space's Browser from the shell (ActivateUserSpaceBrowser), its strip
// as the shell reads it, the framework's RestoreTabs batch (the test's
// stand-in) and the store's "archives changed" signal.
class ArchiveRestoreDelegateTest : public DelegateAccessTest {
 protected:
  static constexpr int64_t kBrowser = 100;
  static constexpr int32_t kPanel = 1;

  void SetUp() override {
    DelegateAccessTest::SetUp();
    archive_dir_ = AccountDir(kGuestDataAccountId) + "/localDB";
    SaveGuestChoice();
    // The History tab (tab 1) on Archived Tabs, its page ready.
    host_.next_page_panel = kPanel;
    host_.show_page_panel_by_rule = true;
    host_.page_panel_ready = true;
    TabsSnapshot tabs = ThreeTabs();
    tabs.items[0].url = "chrome://history/archived";
    tabs.items[0].visible_url = tabs.items[0].url;
    tabs_.windows[kBrowser] = tabs;
    shell_.SetTabBackend(&tabs_);
    delegate_.SetHistoryBackendForTest(&history_);
    // The framework's batch: each page appended to the fake strip under a
    // new id, its key answered (TabsProxy::RestoreTabs, no anchor).
    delegate_.SetArchiveRestoreTabsForTest(
        [this](int64_t window, const std::string& order, const std::string&,
               const std::string&) {
          batches_.push_back(order);
          std::string answer = "{";
          size_t at = 0;
          while ((at = order.find("\"key\":\"", at)) != std::string::npos) {
            at += 7;
            const std::string key = order.substr(at, order.find('"', at) - at);
            const size_t url_at = order.find("\"url\":\"", at) + 7;
            TabItem tab;
            tab.id = next_tab_++;
            tab.url = order.substr(url_at, order.find('"', url_at) - url_at);
            tabs_.windows[window].items.push_back(tab);
            answer += std::string(answer.size() > 1 ? "," : "") + "\"" + key +
                      "\":" + std::to_string(tab.id);
          }
          return answer + "}";
        });
  }
  void TearDown() override {
    shell_.SetTabBackend(nullptr);
    DelegateAccessTest::TearDown();
  }
  // The Phi window with the History tab; the Space its Browser shows.
  std::string StartWithHistoryTab() {
    Start();
    phi_ = framework_.ChromiumBrowser(kBrowser);
    shell_.OnOverlayReady(phi_);
    host_.RunTasks();
    const std::optional<AutoArchiveWindow> window =
        shell_.AutoArchiveWindowOf(kBrowser);
    return window ? window->space_id : std::string();
  }
  // A finalized one-page record of `space` in the guest account's file.
  void Seed(const std::string& id, const std::string& space) {
    TabArchiveStore store;
    ASSERT_EQ(store.Open(archive_dir_), TabArchiveStore::OpenResult::kOk);
    TabArchiveRecord record;
    record.id = id;
    record.archived_at_ms = 1765000000000;
    record.source_profile_id = "Default";
    record.source_space_id = space;
    record.source_space_name = "Space";
    record.members = {{"http://127.0.0.1:9/" + id, id}};
    ASSERT_TRUE(store.AddPending(record));
    ASSERT_TRUE(store.Finalize(id));
  }
  std::vector<std::string> StoredIds() {
    TabArchiveStore store;
    if (store.Open(archive_dir_) != TabArchiveStore::OpenResult::kOk) {
      return {"<unreadable>"};
    }
    std::vector<std::string> ids;
    for (const TabArchiveRecord& record :
         store.List("Default", /*include_pending=*/true)) {
      ids.push_back(record.id);
    }
    return ids;
  }
  void Ask(const std::string& id, const std::string& space) {
    shell_.OnPagePanelMessage(
        phi_, kPanel,
        (R"({"v":1,"type":"archive_restore","id":6,"ids":[")" + id +
         R"("],"space":")" + space + "\"}")
            .c_str());
  }
  // What the History page was sent.
  std::vector<std::string> Posted() const {
    const std::string prefix = "post-page:" + std::to_string(phi_) + ":" +
                               std::to_string(kPanel) + ":";
    std::vector<std::string> posted;
    for (const std::string& line : host_.panel_log) {
      if (line.rfind(prefix, 0) == 0) {
        posted.push_back(line.substr(prefix.size()));
      }
    }
    return posted;
  }
  std::vector<std::string> StripUrls() {
    std::vector<std::string> urls;
    for (const TabItem& item : tabs_.windows[kBrowser].items) {
      urls.push_back(item.url);
    }
    return urls;
  }

  FakeTabBackend tabs_;
  FakeHistoryBackend history_;
  ShellId phi_ = 0;
  // The data account's archive directory (the guest's unless a test signs
  // in).
  std::string archive_dir_;
  int32_t next_tab_ = 50;
  std::vector<std::string> batches_;
};

constexpr char kRestored[] =
    R"({"error":"none","id":6,"restored":["R1"],"type":"archive_restored",)"
    R"("v":1})";
constexpr char kArchivesChanged[] = R"({"v":1,"type":"archive_changed"})";

// Mac TabArchiveCoordinator.swift:543-569: the record's page lands at the end
// of its Space's strip, the record leaves the store, the page is answered.
TEST_F(ArchiveRestoreDelegateTest, APageRequestRestoresTheRecordEndToEnd) {
  const std::string space = StartWithHistoryTab();
  ASSERT_FALSE(space.empty());
  Seed("R1", space);
  Ask("R1", space);
  host_.RunTasks();
  ASSERT_EQ(batches_.size(), 1u);
  EXPECT_EQ(StripUrls(), (std::vector<std::string>{
                             "chrome://history/archived", "https://two/",
                             "https://t3/", "http://127.0.0.1:9/R1"}));
  EXPECT_TRUE(StoredIds().empty());
  const std::vector<std::string> posted = Posted();
  EXPECT_NE(std::find_if(posted.begin(), posted.end(),
                         [](const std::string& message) {
                           return JsonEq(kRestored, message);
                         }),
            posted.end())
      << testing::PrintToString(posted);
}

// The store's change (Mac LocalStore.tabArchiveChanged) is sent as the
// removal writes, before the restorer answers: the asking page ignores it
// while it is opening and reloads after the answer (NativeHistoryModel.swift:
// 255-257, :607-608).
TEST_F(ArchiveRestoreDelegateTest,
       TheStoreChangeReachesThePageBeforeTheRestoreAnswer) {
  const std::string space = StartWithHistoryTab();
  Seed("R1", space);
  host_.panel_log.clear();
  Ask("R1", space);
  host_.RunTasks();
  const std::vector<std::string> posted = Posted();
  const auto find = [&posted](const char* message) {
    return std::find_if(posted.begin(), posted.end(),
                        [message](const std::string& posted_message) {
                          return JsonEq(message, posted_message);
                        });
  };
  const auto changed = find(kArchivesChanged);
  const auto answered = find(kRestored);
  ASSERT_NE(changed, posted.end()) << testing::PrintToString(posted);
  ASSERT_NE(answered, posted.end()) << testing::PrintToString(posted);
  EXPECT_LT(changed - posted.begin(), answered - posted.begin());
}

// Mac TabArchiveCoordinator.swift:530: the data account
// changes while the restore waits for its Browser. A sign-out closes the Phi
// windows and reopens the guest's store (AccessController::SignOut,
// OpenDataAccount): nothing is restored, nothing is removed from either
// account's file, and no answer reaches the page (its window is gone).
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
TEST_F(ArchiveRestoreDelegateTest, AnAccountSwitchWhileWaitingRestoresNothing) {
  SaveSession("auth0|abc", kLoginPhaseDone);
  AuthSession auth(ProductionAuthConfig(), &http_, &secrets_,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  delegate_.SetAuthSession(&auth);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  const std::string guest_dir = archive_dir_;
  archive_dir_ =
      AccountDir(std::string(port::AccountDirName("auth0|abc"))) + "/localDB";
  const std::string space = StartWithHistoryTab();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  Seed("R1", space);
  host_.panel_log.clear();
  Ask("R1", space);  // The Browser's answer is posted, not run yet.
  delegate_.access()->SignOut();
  host_.RunTasks();
  EXPECT_TRUE(batches_.empty());
  EXPECT_EQ(StoredIds(), std::vector<std::string>{"R1"});
  archive_dir_ = guest_dir;
  EXPECT_TRUE(StoredIds().empty());
  for (const std::string& line : Posted()) {
    EXPECT_EQ(line.find("archive_restored"), std::string::npos) << line;
  }
  delegate_.SetAuthSession(nullptr);
}
#endif  // !defined(PHI_OSS_BUILD)

// The delegate ends while a restore waits for its Browser: the late Browser
// does nothing (ArchiveRestore::Stop), nothing is answered or removed.
TEST_F(ArchiveRestoreDelegateTest,
       TheDelegateEndingWhileWaitingAnswersNothing) {
  std::string space;
  {
    ClientDelegate delegate;
    delegate.EnableSpaces();
    delegate.SetShell(&shell_);
    shell_.SetDownloadsSource(&downloads_);  // As SetUp: no downloads.
    delegate.SetFrameworkPortForTest(&port_);
    delegate.SetInstanceHostForTest(&instances_);
    delegate.SetHistoryBackendForTest(&history_);
    int batches = 0;
    delegate.SetArchiveRestoreTabsForTest(
        [&batches](int64_t, const std::string&, const std::string&,
                   const std::string&) {
          ++batches;
          return std::string("{}");
        });
    delegate.EnableAccess({"chrome"});
    delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
    delegate.OnProfileLoaded("Default");
    phi_ = framework_.ChromiumBrowser(kBrowser);
    shell_.OnOverlayReady(phi_);
    host_.RunTasks();
    space = shell_.AutoArchiveWindowOf(kBrowser)
                .value_or(AutoArchiveWindow())
                .space_id;
    Seed("R1", space);
    host_.panel_log.clear();
    Ask("R1", space);  // The Browser's answer is posted.
    EXPECT_EQ(batches, 0);
  }
  host_.RunTasks();
  EXPECT_EQ(StoredIds(), std::vector<std::string>{"R1"});
  for (const std::string& line : Posted()) {
    EXPECT_EQ(line.find("archive_restored"), std::string::npos) << line;
  }
}

// The synced settings follow the mounted store (Mac
// SpaceManager.swift:8546-8551, :15473-15480; DataCoreSyncedSettings.swift).
// A store of the test's with scripted registers.
class ScriptedSettings final : public SyncedSettingsStore {
 public:
  explicit ScriptedSettings(const FakeShellHost* host) : host_(host) {}
  std::optional<SyncedRegisters> Registers() const override {
    if (!first_read_windows) {
      first_read_windows = host_->create_calls;
    }
    return registers;
  }
  SyncedEditAnswer Edit(SyncedSetting key, const SyncedValue& value) override {
    edits.emplace_back(key, value);
    if (registers) {
      (*registers)[key] = value;
    }
    return SyncedEditAnswer::kTaken;
  }
  void SetListener(std::function<void()> listener) override {
    listener_ = std::move(listener);
  }
  void Notify() {
    if (listener_) {
      listener_();
    }
  }

  std::optional<SyncedRegisters> registers = SyncedRegisters{
      {SyncedSetting::kOpenNewTabPageOnCmdT, SyncedValue(true)},
      {SyncedSetting::kAlwaysShowUrlPath, SyncedValue(false)},
      {SyncedSetting::kSuppressCloseIncognitoSpaceWarning, SyncedValue(false)},
      {SyncedSetting::kLayoutMode, SyncedValue(std::string("balanced"))},
      {SyncedSetting::kAutoPictureInPictureMode,
       SyncedValue(std::string("normal"))},
      {SyncedSetting::kAppearance, SyncedValue(int64_t{2})},
      {SyncedSetting::kNewTabsAtTop, SyncedValue(false)},
  };
  std::vector<std::pair<SyncedSetting, SyncedValue>> edits;
  // The Phi windows made when the registers were first read.
  mutable std::optional<int> first_read_windows;

 private:
  const FakeShellHost* const host_;
  std::function<void()> listener_;
};

class SettingsSpaceSource final : public FakeSpaceSource {
 public:
  explicit SettingsSpaceSource(const FakeShellHost* host) : settings(host) {
    SpaceInfo space;
    space.id = "default-space";
    space.name = "Default";
    space.profile_id = "Default";
    spaces.push_back(space);
  }
  SyncedSettingsStore* Settings() override { return &settings; }
  ScriptedSettings settings;
};

class SyncedSettingsDelegateTest : public AppearanceSettingsTest {
 protected:
  void SetUp() override {
    AppearanceSettingsTest::SetUp();
    delegate_.SetSpaceSourceOpenerForTest([this](const std::string&) {
      auto made = std::make_unique<SettingsSpaceSource>(&host_);
      source_ = made.get();
      return made;
    });
  }
  SettingsSpaceSource* source_ = nullptr;
};

// The store's values are in the file and told to the framework before
// any Phi window of the account is built.
TEST_F(SyncedSettingsDelegateTest, TheStoresValuesComeBeforeAnyWindow) {
  SaveGuestChoice();
  Start();
  ASSERT_NE(nullptr, source_);
  ASSERT_TRUE(source_->settings.first_read_windows.has_value());
  EXPECT_EQ(0, source_->settings.first_read_windows.value_or(-1));
  EXPECT_GT(host_.create_calls, 0);
  EXPECT_EQ(2, ReadFile().FindInt("PhiUserAppearanceChoice"));
  ASSERT_FALSE(Pushes().empty());
  EXPECT_EQ("appearance=2", Pushes().back());
}

// A settings write reaches the store from a later task.
TEST_F(SyncedSettingsDelegateTest, ASettingsWriteIsSentFromALaterTask) {
  Start();
  OpenSettings();
  ASSERT_NE(nullptr, source_);
  host_.RunTasks();
  source_->settings.edits.clear();
  Send(R"({"v":1,"type":"set_appearance","text":"light"})");
  EXPECT_TRUE(source_->settings.edits.empty());
  host_.RunTasks();
  ASSERT_EQ(1u, source_->settings.edits.size());
  EXPECT_EQ(SyncedSetting::kAppearance, source_->settings.edits[0].first);
  EXPECT_EQ(SyncedValue(int64_t{1}), source_->settings.edits[0].second);
}

// A change of the store reaches the file and the framework.
TEST_F(SyncedSettingsDelegateTest, AStoreChangeIsToldToEveryReader) {
  Start();
  ASSERT_NE(nullptr, source_);
  host_.RunTasks();
  SyncedRegisters changed =
      source_->settings.registers.value_or(SyncedRegisters{});
  changed[SyncedSetting::kAppearance] = SyncedValue(int64_t{1});
  source_->settings.registers = changed;
  source_->settings.Notify();
  EXPECT_EQ(1, ReadFile().FindInt("PhiUserAppearanceChoice"));
  EXPECT_EQ("appearance=1", Pushes().back());
}

// The settings switch reaches the store as the other synced settings do.
TEST_F(SyncedSettingsDelegateTest, TheAutoPictureInPictureSwitchIsSent) {
  Start();
  OpenSettings();
  ASSERT_NE(nullptr, source_);
  host_.RunTasks();
  source_->settings.edits.clear();
  Send(R"({"v":1,"type":"set_auto_picture_in_picture","text":"off"})");
  host_.RunTasks();
  ASSERT_EQ(1u, source_->settings.edits.size());
  EXPECT_EQ(SyncedSetting::kAutoPictureInPictureMode,
            source_->settings.edits[0].first);
  EXPECT_EQ(SyncedValue(std::string("off")), source_->settings.edits[0].second);
}

// A store change reaches the framework's question and the open settings
// window; "parked" shows as on (Mac: enabled unless "off",
// PhiChromiumCoordinator.swift:196-197) and is never a request to park here.
TEST_F(SyncedSettingsDelegateTest, AStoresPictureInPictureReachesItsReaders) {
  Start();
  OpenSettings();
  ASSERT_NE(nullptr, source_);
  host_.RunTasks();
  const auto arrive = [this](const char* mode) {
    SyncedRegisters changed =
        source_->settings.registers.value_or(SyncedRegisters{});
    changed[SyncedSetting::kAutoPictureInPictureMode] =
        SyncedValue(std::string(mode));
    source_->settings.registers = changed;
    source_->settings.Notify();
    host_.RunTasks();
  };
  arrive("off");
  EXPECT_FALSE(AskAutoPip(delegate_).enabled);
  EXPECT_TRUE(JsonEq(R"(false)", Member(Last(), "auto_picture_in_picture")))
      << Last();
  arrive("parked");
  EXPECT_TRUE(AskAutoPip(delegate_).enabled);
  EXPECT_FALSE(AskAutoPip(delegate_).park_at_edge);
  EXPECT_EQ(Member(Last(), "auto_picture_in_picture"), "(absent)");
}

// The first rows of a new store take the preference file's mode.
TEST_F(SyncedSettingsDelegateTest, TheFirstRowsCaptureThePictureInPictureMode) {
  OpenGlobalPreferences(root_.string())
      ->SetStringSetting(kAutoPictureInPictureMode, "off");
  std::string captured;
  delegate_.SetDataCoreHostProbeForTest([&captured](const DataCoreHost& host) {
    captured = host.settings.auto_picture_in_picture_mode;
  });
  Start();
  EXPECT_EQ("off", captured);
}

// The delegate starts the telemetry uploader after the
// access state is resolved. Without a configuration path it reads and
// writes nothing; the configurations here are made up.
// Needs sign-in or usage reporting, which a build without them (PHI_OSS_BUILD)
// does not have.
#if !defined(PHI_OSS_BUILD)
class TelemetryDelegateTest : public DelegateAccessTest {
 protected:
  void WriteTelemetryConfig() {
    fs::create_directories(root_ / "install");
    std::ofstream(root_ / "install" / "phi_telemetry.json")
        << R"({"analytics_endpoint":"https://collector.invalid/batch/",)"
           R"("analytics_key":"test-key-1","analytics_format":"posthog"})";
    delegate_.SetTelemetryConfigPath(
        (root_ / "install" / "phi_telemetry.json").string());
    delegate_.SetTelemetryHttpForTest(&http_);
  }
  fs::path Spool() const { return root_ / "Phi" / "phi_telemetry_spool.json"; }
  std::string StoredId() const {
    return OpenGlobalPreferences(root_.string())
        ->StringSetting(kPosthogAnonymousId);
  }
  // The events of request `index`; empty when there is none.
  std::vector<base::DictValue> Events(size_t index) const {
    std::vector<base::DictValue> events;
    if (index >= http_.requests.size()) {
      return events;
    }
    std::optional<base::Value> body =
        base::JSONReader::Read(http_.requests[index].body);
    if (!body || !body->is_dict()) {
      return events;
    }
    const base::ListValue* batch = body->GetDict().FindList("batch");
    if (!batch) {
      return events;
    }
    for (const base::Value& event : *batch) {
      if (event.is_dict()) {
        events.push_back(event.GetDict().Clone());
      }
    }
    return events;
  }
  // The names of the events of request `index`, in order.
  std::vector<std::string> EventNames(size_t index) const {
    std::vector<std::string> names;
    for (const base::DictValue& event : Events(index)) {
      const std::string* name = event.FindString("event");
      names.push_back(name ? *name : std::string());
    }
    return names;
  }
  // The one event named `name` of request `index`; empty when there is not
  // exactly one.
  base::DictValue EventNamed(size_t index, const std::string& name) const {
    base::DictValue found;
    int count = 0;
    for (base::DictValue& event : Events(index)) {
      const std::string* event_name = event.FindString("event");
      if (event_name && *event_name == name) {
        found = std::move(event);
        ++count;
      }
    }
    return count == 1 ? std::move(found) : base::DictValue();
  }
  std::string StoredText(const StringSettingKey& key) const {
    return OpenGlobalPreferences(root_.string())->StringSetting(key);
  }
  void TearDown() override {
    // A configured uploader always has its next pass posted; the exit
    // write ends the loop, so the base's last run of the tasks leaves none.
    delegate_.WriteTelemetrySpoolAtExit();
    DelegateAccessTest::TearDown();
  }
};

TEST_F(TelemetryDelegateTest, WithoutAPathNothingIsReadOrWritten) {
  // A file where an installed one would be is not looked for.
  std::ofstream(root_ / "phi_telemetry.json")
      << R"({"analytics_endpoint":"https://collector.invalid/batch/",)"
         R"("analytics_key":"test-key-1","analytics_format":"posthog"})";
  delegate_.SetTelemetryHttpForTest(&http_);
  Start();
  host_.RunTasks();
  ASSERT_TRUE(delegate_.telemetry());
  EXPECT_FALSE(delegate_.telemetry()->configured());
  delegate_.WriteTelemetrySpoolAtExit();
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_EQ(StoredId(), "");
  // Nor the launch records (Mac keeps them only with
  // PostHog set up, AppController.swift:320-377).
  EXPECT_EQ(StoredText(kPosthogVersionKey), "");
  EXPECT_EQ(StoredText(kPosthogBuildKey), "");
  EXPECT_EQ(StoredText(kApplicationOpenedLastEmission), "");
  EXPECT_FALSE(fs::exists(Spool()));
}

// Mac AppController.swift:371 (captureApplicationOpened at launch) with
// its properties (AppControlle+LaunchInfo.swift:357-370) and enrichment
// (AppController.swift:344-347).
TEST_F(TelemetryDelegateTest, TheLaunchSendsApplicationOpened) {
  WriteTelemetryConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  Start();
  ASSERT_TRUE(delegate_.telemetry()->configured());
  EXPECT_TRUE(http_.requests.empty());  // From a posted task only.
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(http_.requests[0].url, "https://collector.invalid/batch/");
  const base::DictValue event = EventNamed(0, "Application Opened");
  const std::string* name = event.FindString("event");
  ASSERT_TRUE(name);
  EXPECT_EQ(*name, "Application Opened");
  const base::DictValue* properties = event.FindDict("properties");
  ASSERT_TRUE(properties);
  EXPECT_EQ(properties->FindBool("from_background"), false);
  EXPECT_EQ(*properties->FindString("layout_mode"), "balanced");
  EXPECT_EQ(properties->FindBool("ai_enabled"), false);
  EXPECT_EQ(properties->FindBool("is_guest_mode"), false);
  EXPECT_EQ(*properties->FindString("version"), kPhiVersion);
  EXPECT_EQ(*properties->FindString("build"), kPhiBuild);
  // The sender properties.
  EXPECT_EQ(*properties->FindString("$lib"), "phibrowser-linux");
  EXPECT_EQ(*properties->FindString("$lib_version"), kPhiVersion);
  EXPECT_EQ(*properties->FindString("$app_version"), kPhiVersion);
  EXPECT_EQ(*properties->FindString("$app_build"), kPhiBuild);
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  EXPECT_EQ(*properties->FindString("$app_namespace"), "com.phibrowser.linux");
#else
  EXPECT_EQ(*properties->FindString("$app_namespace"),
            "com.phibrowser.canary.linux");
#endif
  EXPECT_EQ(*properties->FindString("$os"), "Linux");
  EXPECT_FALSE(properties->FindString("$os_version")->empty());
  EXPECT_EQ(*properties->FindString("$device_type"), "Desktop");
  EXPECT_EQ(*properties->FindString("phi_module"), "app");
  EXPECT_EQ(properties->size(), 16u);  // 6 + 8 sender + 2 kernel.
  EXPECT_FALSE(StoredId().empty());
  EXPECT_EQ(*properties->FindString("distinct_id"), StoredId());
}

// is_guest_mode is the resolved access state (Mac ApplicationState.isGuest).
TEST_F(TelemetryDelegateTest, AGuestLaunchSaysSo) {
  WriteTelemetryConfig();
  SaveGuestChoice();
  http_.Answer(FakeHttp::Ok("{}"));
  Start();
  ASSERT_EQ(Access::kGuest, delegate_.access()->access());
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(EventNamed(0, "Application Opened")
                .FindBoolByDottedPath("properties.is_guest_mode"),
            true);
}

// At exit the queue, the request in flight included, is
// written beside the preferences.
TEST_F(TelemetryDelegateTest, TheExitWritesTheSpool) {
  WriteTelemetryConfig();
  http_.hold = true;
  Start();
  host_.RunTasks();
  ASSERT_EQ(http_.held.size(), 1u);
  fs::remove(Spool());
  delegate_.WriteTelemetrySpoolAtExit();
  EXPECT_TRUE(fs::exists(Spool()));
}

// At a launch that finds no record, one batch
// with Application Installed, Application Opened and the settings snapshot
// in Mac's order (AppController.swift:371-374); the version, the build and
// the time of the launch's Application Opened are recorded (LI:106-113,
// LI:368).
TEST_F(TelemetryDelegateTest, TheLaunchSendsItsEventsInMacsOrder) {
  WriteTelemetryConfig();
  delegate_.SetWallClockForTest([] { return int64_t{1765000000000}; });
  http_.Answer(FakeHttp::Ok("{}"));
  Start();
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(EventNames(0), (std::vector<std::string>{
                               "Application Installed", "Application Opened",
                               "user_defaults_snapshot"}));
  const base::DictValue installed = EventNamed(0, "Application Installed");
  EXPECT_EQ(*installed.FindStringByDottedPath("properties.version"),
            kPhiVersion);
  EXPECT_EQ(*installed.FindStringByDottedPath("properties.phi_module"), "app");
  const base::DictValue snapshot = EventNamed(0, "user_defaults_snapshot");
  EXPECT_EQ(*snapshot.FindStringByDottedPath("properties.phi_module"),
            "settings");
  // The allow-list lets the settings through.
  EXPECT_EQ(*snapshot.FindStringByDottedPath("properties.layout_mode"),
            "balanced");
  EXPECT_EQ(*snapshot.FindStringByDottedPath("properties.appearance"),
            "system");
  EXPECT_EQ(snapshot.FindBoolByDottedPath("properties.peek_view_enabled"),
            true);
  // Nothing read the default browser before the snapshot.
  EXPECT_FALSE(snapshot.FindByDottedPath("properties.is_phi_default_browser"));
  EXPECT_EQ(StoredText(kPosthogVersionKey), kPhiVersion);
  EXPECT_EQ(StoredText(kPosthogBuildKey), kPhiBuild);
  EXPECT_EQ(StoredText(kApplicationOpenedLastEmission), "1765000000000");
}

// The same build recorded: no Installed or Updated (LI:94-96).
TEST_F(TelemetryDelegateTest, TheSameBuildSendsNoVersionEvent) {
  {
    auto preferences = OpenGlobalPreferences(root_.string());
    preferences->SetStringSetting(kPosthogVersionKey, kPhiVersion);
    preferences->SetStringSetting(kPosthogBuildKey, kPhiBuild);
  }
  WriteTelemetryConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  Start();
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(EventNames(0),
            (std::vector<std::string>{"Application Opened",
                                      "user_defaults_snapshot"}));
}

// Through the delegate: the first Phi window
// activation after none was active sends Application Opened only
// once an hour has passed since the last one, the launch's included (Mac
// LI:377-380, LI:425-434).
TEST_F(TelemetryDelegateTest, AnActivationSendsApplicationOpenedHourly) {
  WriteTelemetryConfig();
  SaveGuestChoice();
  int64_t now = 1765000000000;
  delegate_.SetWallClockForTest([&now] { return now; });
  http_.Answer(FakeHttp::Ok("{}"));
  http_.Answer(FakeHttp::Ok("{}"));
  Start();
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 1u);
  ASSERT_FALSE(host_.shows.empty());
  const phi_framework::ShellId window = host_.shows.back();

  // The start-up activation, inside the hour: nothing.
  now += int64_t{10} * 1000;
  shell_.OnShellActivated(window);
  host_.RunTasks();
  EXPECT_EQ(http_.requests.size(), 1u);

  shell_.OnShellDeactivated(window);
  now = 1765000000000 + int64_t{3600} * 1000;
  shell_.OnShellActivated(window);
  host_.RunTasks();
  ASSERT_EQ(http_.requests.size(), 2u);
  EXPECT_EQ(EventNames(1), (std::vector<std::string>{"Application Opened"}));
  const base::DictValue opened = EventNamed(1, "Application Opened");
  EXPECT_EQ(opened.FindBoolByDottedPath("properties.from_background"), true);
  EXPECT_EQ(opened.FindBoolByDottedPath("properties.is_guest_mode"), true);
  EXPECT_FALSE(opened.FindByDottedPath("properties.version"));
  EXPECT_FALSE(opened.FindByDottedPath("properties.build"));
  EXPECT_EQ(StoredText(kApplicationOpenedLastEmission), "1765003600000");

  // Another activation right after, after a deactivation: nothing.
  shell_.OnShellDeactivated(window);
  now += 1000;
  shell_.OnShellActivated(window);
  host_.RunTasks();
  EXPECT_EQ(http_.requests.size(), 2u);
}

// Unconfigured, an activation records nothing either.
TEST_F(TelemetryDelegateTest, WithoutAPathAnActivationRecordsNothing) {
  delegate_.SetTelemetryHttpForTest(&http_);
  SaveGuestChoice();
  Start();
  host_.RunTasks();
  ASSERT_FALSE(host_.shows.empty());
  shell_.OnShellActivated(host_.shows.back());
  host_.RunTasks();
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_EQ(StoredText(kApplicationOpenedLastEmission), "");
}

// The page's "Go back and try again", shown
// only with the failure or the time-out hint (ui/src/onboarding/
// OnboardingApp.tsx), is Mac's retry button (LoginViewController.swift:
// 612-621, login_retried :619). A cancel without either hint is no retry.
class RetryEventTest : public DelegateSignInWaitTest {
 protected:
  void SetUp() override {
    DelegateSignInWaitTest::SetUp();
    fs::create_directories(root_ / "install");
    std::ofstream(root_ / "install" / "phi_telemetry.json")
        << R"({"analytics_endpoint":"https://collector.invalid/batch/",)"
           R"("analytics_key":"test-key-1","analytics_format":"posthog"})";
    delegate_.SetTelemetryConfigPath(
        (root_ / "install" / "phi_telemetry.json").string());
    delegate_.SetTelemetryHttpForTest(&telemetry_http_);
    for (int i = 0; i < 8; ++i) {
      telemetry_http_.Answer(FakeHttp::Ok("{}"));
    }
  }
  void TearDown() override {
    delegate_.WriteTelemetrySpoolAtExit();
    DelegateSignInWaitTest::TearDown();
  }
  // How many login_retried every batch sent so far held.
  int Retries() {
    host_.RunTasks();
    int count = 0;
    for (const HttpRequest& request : telemetry_http_.requests) {
      std::optional<base::Value> body = base::JSONReader::Read(request.body);
      const base::ListValue* batch =
          body && body->is_dict() ? body->GetDict().FindList("batch") : nullptr;
      if (!batch) {
        continue;
      }
      for (const base::Value& event : *batch) {
        const std::string* name =
            event.is_dict() ? event.GetDict().FindString("event") : nullptr;
        count += name && *name == "login_retried";
      }
    }
    return count;
  }
  FakeHttp telemetry_http_;
};

TEST_F(RetryEventTest, TheButtonAfterAFailureSendsLoginRetried) {
  port_.incognito_token = 0;  // The sign-in fails at once.
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  ASSERT_TRUE(Failed());
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_EQ(Retries(), 1);
}

TEST_F(RetryEventTest, TheButtonAfterATimeoutSendsLoginRetried) {
  StartOnboarding();
  SignInWith(300);
  TimeoutFires();
  ASSERT_TRUE(TimedOut());
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_EQ(Retries(), 1);
}

TEST_F(RetryEventTest, ACancelWithoutAHintIsNoRetry) {
  StartOnboarding();
  SignInWith(300);
  ASSERT_FALSE(TimedOut());
  ASSERT_FALSE(Failed());
  PageSends(R"({"v":1,"type":"onb_cancel_sign_in"})");
  EXPECT_EQ(Retries(), 0);
}

// The onboarding's usage events through the delegate,
// the window and the uploader (made-up configuration; the uploader's own
// HTTP client, so the sign-in's answers stay the sign-in's).
class OobeDelegateTest : public GuestSignInDelegateTest {
 protected:
  void SetUp() override {
    GuestSignInDelegateTest::SetUp();
    fs::create_directories(root_ / "install");
    std::ofstream(root_ / "install" / "phi_telemetry.json")
        << R"({"analytics_endpoint":"https://collector.invalid/batch/",)"
           R"("analytics_key":"test-key-1","analytics_format":"posthog"})";
    delegate_.SetTelemetryConfigPath(
        (root_ / "install" / "phi_telemetry.json").string());
    delegate_.SetTelemetryHttpForTest(&telemetry_http_);
    for (int i = 0; i < 64; ++i) {
      telemetry_http_.Answer(FakeHttp::Ok("{}"));
    }
  }
  void TearDown() override {
    delegate_.WriteTelemetrySpoolAtExit();
    GuestSignInDelegateTest::TearDown();
  }
  // The uploader's passes run (a few rounds of the posted tasks).
  void Flush() {
    for (int i = 0; i < 4; ++i) {
      host_.RunTasks();
    }
  }
  // The events of a batch whose module is "oobe": properties.phi_module in a
  // PostHog body, module in the spool's rows (phi_telemetry_kernel.cc
  // BatchBody, GenericRow).
  static std::vector<base::DictValue> OobeIn(const std::string& body) {
    std::vector<base::DictValue> events;
    std::optional<base::Value> value = base::JSONReader::Read(body);
    const base::ListValue* batch = value && value->is_dict()
                                       ? value->GetDict().FindList("batch")
                                       : nullptr;
    if (!batch) {
      return events;
    }
    for (const base::Value& event : *batch) {
      if (!event.is_dict()) {
        continue;
      }
      const std::string* module =
          event.GetDict().FindStringByDottedPath("properties.phi_module");
      if (!module) {
        module = event.GetDict().FindString("module");
      }
      if (module && *module == "oobe") {
        events.push_back(event.GetDict().Clone());
      }
    }
    return events;
  }
  // Every oobe event sent so far, in order.
  std::vector<base::DictValue> Sent() const {
    std::vector<base::DictValue> events;
    for (const HttpRequest& request : telemetry_http_.requests) {
      for (base::DictValue& event : OobeIn(request.body)) {
        events.push_back(std::move(event));
      }
    }
    return events;
  }
  // As "event:step" (":" + last_step for an interruption; the name alone
  // for the finish).
  static std::vector<std::string> Names(
      const std::vector<base::DictValue>& events) {
    std::vector<std::string> names;
    names.reserve(events.size());
    for (const base::DictValue& event : events) {
      const std::string* name = event.FindString("event");
      std::string entry = name ? *name : "";
      const std::string* step = event.FindStringByDottedPath("properties.step");
      if (!step) {
        step = event.FindStringByDottedPath("properties.last_step");
      }
      if (step) {
        entry += ":" + *step;
      }
      names.push_back(entry);
    }
    return names;
  }
  std::vector<base::DictValue> SpoolOobe() const {
    std::ifstream in(root_ / "Phi" / "phi_telemetry_spool.json",
                     std::ios::binary);
    return OobeIn(std::string(std::istreambuf_iterator<char>(in), {}));
  }
  // Ctrl+Q with the keyboard in the sign-in window, then its task.
  void QuitChordInTheSignInWindow() {
    bool handled = false;
    shell_.OnShellKey(window_.shell(), 0, 0x51, phi_framework::kShellKeyCtrl,
                      &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  // Presses `button` of the dialog in the overlay of `shell`.
  void PressInDialog(ShellId shell, const std::string& button) {
    const std::string prefix = "post:" + std::to_string(shell) + ":";
    std::string open;
    for (const std::string& line : host_.overlay_log) {
      if (line.rfind(prefix, 0) == 0 &&
          OverlayHas(line.substr(prefix.size()), R"({"kind":"dialog"})")) {
        open = line.substr(prefix.size());
      }
    }
    ASSERT_FALSE(open.empty()) << "no dialog was opened";
    base::DictValue press;
    press.Set("v", 1);
    press.Set("type", "button");
    press.Set("id", static_cast<int>(OverlayId(open)));
    press.Set("button", button);
    const std::string json = WrittenJson(base::Value(std::move(press)));
    shell_.OnOverlayMessage(shell, json.c_str());
    host_.RunTasks();
  }

  FakeHttp telemetry_http_;
};

// Through the product: Mac OnboardingWindowController.swift:26-37,
// :237-241, :355-357; LoginController.swift:389-390.
TEST_F(OobeDelegateTest, TheGuestPathIsReported) {
  StartOnboarding();
  Flush();
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  PageSends(R"({"v":1,"type":"onb_back"})");
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  PageSends(GuestMessage(/*consent=*/true));
  ASSERT_EQ(Access::kGuest, delegate_.access()->access());
  Flush();
  const std::vector<base::DictValue> events = Sent();
  ASSERT_EQ(Names(events), std::vector<std::string>({
                               "oobe_step_viewed:login",
                               "oobe_step_completed:login",
                               "oobe_step_viewed:guest_privacy",
                               "oobe_step_viewed:login",
                               "oobe_step_completed:login",
                               "oobe_step_viewed:guest_privacy",
                               "oobe_step_completed:guest_privacy",
                               "oobe_finished",
                           }));
  EXPECT_EQ(events[2].FindIntByDottedPath("properties.step_index"), 2);
  EXPECT_EQ(events[2].FindBoolByDottedPath("properties.is_guest"), true);
  EXPECT_EQ(events.back().FindBoolByDottedPath("properties.is_guest"), true);
  EXPECT_EQ(events.back().FindIntByDottedPath("properties.steps_completed"), 2);
  const base::Value* total =
      events.back().FindByDottedPath("properties.total_duration_seconds");
  ASSERT_TRUE(total && total->is_double());
  EXPECT_GE(total->GetDouble(), 0);
  // Ended: the exit adds nothing.
  delegate_.WriteTelemetrySpoolAtExit();
  for (const std::string& name : Names(SpoolOobe())) {
    EXPECT_NE(name.rfind("oobe_interrupted", 0), 0u) << name;
  }
}

// Tests 3 and 9 through the product: the account's pages, a Back, the last
// page's Finish (Mac OnboardingWindowController.swift:22-25, :116-123,
// :337-343, :359-366, :233-235); the typed name is in no event.
TEST_F(OobeDelegateTest, TheAccountPathIsReportedWithoutTheName) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  SignInCompletes("auth0|abc");
  ASSERT_TRUE(PageShows("setName"));
  PageSends(R"({"v":1,"type":"onb_name","text":"Zed Quillfeather"})");
  ASSERT_TRUE(PageShows("layout"));
  PageSends(R"({"v":1,"type":"onb_back"})");
  ASSERT_TRUE(PageShows("setName"));
  PageSends(R"({"v":1,"type":"onb_name","text":"Zed Quillfeather"})");
  ASSERT_TRUE(PageShows("layout"));
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  ASSERT_TRUE(PageShows("nextSteps"));
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  Flush();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  const std::vector<base::DictValue> events = Sent();
  ASSERT_EQ(Names(events), std::vector<std::string>({
                               "oobe_step_viewed:login",
                               "oobe_step_completed:login",
                               "oobe_step_viewed:set_name",
                               "oobe_step_completed:set_name",
                               "oobe_step_viewed:layout_selection",
                               "oobe_step_viewed:set_name",
                               "oobe_step_completed:set_name",
                               "oobe_step_viewed:layout_selection",
                               "oobe_step_completed:layout_selection",
                               "oobe_step_viewed:next_step",
                               "oobe_step_completed:next_step",
                               "oobe_finished",
                           }));
  EXPECT_EQ(events.back().FindBoolByDottedPath("properties.is_guest"), false);
  EXPECT_EQ(events.back().FindIntByDottedPath("properties.steps_completed"), 6);
  for (const HttpRequest& request : telemetry_http_.requests) {
    EXPECT_EQ(request.body.find("Zed"), std::string::npos);
    EXPECT_EQ(request.body.find("Quillfeather"), std::string::npos);
    EXPECT_EQ(request.body.find("a@example.org"), std::string::npos);
  }
}

// Through the product: the user's close on the login page quits
// behind the gate, and the interruption is in the spool the exit writes.
TEST_F(OobeDelegateTest, TheUsersCloseIsReportedAndKept) {
  StartOnboarding();
  Flush();
  telemetry_http_.hold = true;  // Nothing more is answered.
  shell_.OnShellCloseRequested(window_.shell());
  EXPECT_EQ(1, host_.quit_requests);
  delegate_.WriteTelemetrySpoolAtExit();
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool), std::vector<std::string>({"oobe_interrupted:login"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "window_closed");
  EXPECT_EQ(spool[0].FindIntByDottedPath("properties.step_index"), 1);
  EXPECT_EQ(spool[0].FindBoolByDottedPath("properties.is_guest"), false);
}

// Through the product: the exit mid-onboarding records
// app_terminated without posting a task (AppController.swift:402,
// LoginController.swift:655-658) and the spool holds it.
TEST_F(OobeDelegateTest, TheExitMidOnboardingIsReportedWithoutATask) {
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_guest_view"})");
  Flush();
  telemetry_http_.hold = true;
  const size_t tasks = host_.tasks.size();
  delegate_.WriteTelemetrySpoolAtExit();
  EXPECT_EQ(host_.tasks.size(), tasks);
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool),
            std::vector<std::string>({"oobe_interrupted:guest_privacy"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "app_terminated");
  EXPECT_EQ(spool[0].FindBoolByDottedPath("properties.is_guest"), true);
}

// Through the product: Ctrl+Q in the onboarding window quits behind the gate
// and the interruption is app_terminated, once (Mac AppController.swift:
// 392-403; OnboardingWindowController.swift:247-249).
TEST_F(OobeDelegateTest, TheQuitChordInTheWindowIsAppTerminated) {
  StartOnboarding();
  Flush();
  telemetry_http_.hold = true;  // Nothing more is answered.
  bool handled = false;
  shell_.OnShellKey(window_.shell(), 0, 0x51, phi_framework::kShellKeyCtrl,
                    &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(1, host_.quit_requests);
  delegate_.WriteTelemetrySpoolAtExit();
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool), std::vector<std::string>({"oobe_interrupted:login"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "app_terminated");
}

// Through the product: a guest's quit from the Phi window while the login
// window is up (the app menu's Quit) closes the login window with the last
// Phi window; that close is the quit's: app_terminated.
TEST_F(OobeDelegateTest, AQuitFromThePhiWindowIsAppTerminated) {
  const ShellId phi = StartAsGuest();
  ChooseSignIn();
  Flush();
  telemetry_http_.hold = true;
  shell_.RequestQuit();
  EXPECT_EQ(1, host_.quit_requests);
  shell_.OnShellClosed(phi);
  delegate_.WriteTelemetrySpoolAtExit();
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool), std::vector<std::string>({"oobe_interrupted:login"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "app_terminated");
}

// Through the product: Ctrl+Q in the window a guest signs in in asks as in a
// Phi window; Cancel leaves the window open and reports nothing (Mac: only a
// close of the window or the termination itself reports, LoginController.swift
// :200-209, AppController.swift:392-403).
TEST_F(OobeDelegateTest, AQuitCalledOffInAGuestsSignInWindowReportsNothing) {
  const ShellId phi = StartAsGuest();
  shell_.OnOverlayReady(phi);
  ChooseSignIn();
  const ShellId sign_in = window_.shell();
  Flush();
  telemetry_http_.hold = true;
  QuitChordInTheSignInWindow();
  PressInDialog(phi, "cancel");
  EXPECT_EQ(0, host_.quit_requests);
  EXPECT_EQ(window_.shell(), sign_in);
  EXPECT_FALSE(Closed(sign_in));
  // The user's own close comes later: the one interruption is that close's.
  shell_.OnShellCloseRequested(sign_in);
  delegate_.WriteTelemetrySpoolAtExit();
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool), std::vector<std::string>({"oobe_interrupted:login"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "window_closed");
}

// Confirmed, the same quit as from a Phi window runs; the sign-in window goes
// with the last Phi window and its interruption is app_terminated, once.
TEST_F(OobeDelegateTest, AQuitConfirmedInAGuestsSignInWindowIsAppTerminated) {
  const ShellId phi = StartAsGuest();
  shell_.OnOverlayReady(phi);
  ChooseSignIn();
  Flush();
  telemetry_http_.hold = true;
  QuitChordInTheSignInWindow();
  EXPECT_EQ(0, host_.quit_requests) << "asked first";
  PressInDialog(phi, "quit");
  EXPECT_EQ(1, host_.quit_requests);
  shell_.OnShellClosed(phi);  // The framework's quit closes the windows.
  delegate_.WriteTelemetrySpoolAtExit();
  const std::vector<base::DictValue> spool = SpoolOobe();
  ASSERT_EQ(Names(spool), std::vector<std::string>({"oobe_interrupted:login"}));
  EXPECT_EQ(*spool[0].FindStringByDottedPath("properties.reason"),
            "app_terminated");
}

// A guest's later sign-in (the avatar menu's "Sign in") opens the
// window again: a new session, login viewed again (Mac LoginController.swift
// :180-199).
TEST_F(OobeDelegateTest, AGuestsLaterSignInIsANewSession) {
  StartAsGuest();
  Flush();
  EXPECT_TRUE(Sent().empty());
  ChooseSignIn();
  Flush();
  EXPECT_EQ(Names(Sent()),
            std::vector<std::string>({"oobe_step_viewed:login"}));
}

// --- The analytics identity through the product. The
// account id and the metrics client id are made up. ---

constexpr char kTelemetrySub[] = "sub-test-1";
constexpr char kTelemetryClientId[] = "00000000-0000-4000-8000-000000000001";

// Every event of every request `http` was handed, in order.
std::vector<base::DictValue> TelemetryEventsOf(const FakeHttp& http) {
  std::vector<base::DictValue> events;
  for (const HttpRequest& request : http.requests) {
    std::optional<base::Value> body = base::JSONReader::Read(request.body);
    const base::ListValue* batch =
        body && body->is_dict() ? body->GetDict().FindList("batch") : nullptr;
    if (!batch) {
      continue;
    }
    for (const base::Value& event : *batch) {
      if (event.is_dict()) {
        events.push_back(event.GetDict().Clone());
      }
    }
  }
  return events;
}

std::string TelemetryNameOf(const base::DictValue& event) {
  const std::string* name = event.FindString("event");
  return name ? *name : std::string();
}

std::string TelemetryDistinctIdOf(const base::DictValue& event) {
  const std::string* id =
      event.FindStringByDottedPath("properties.distinct_id");
  return id ? *id : std::string();
}

// The events named `name`.
std::vector<base::DictValue> TelemetryEventsNamed(
    const std::vector<base::DictValue>& events,
    const std::string& name) {
  std::vector<base::DictValue> found;
  for (const base::DictValue& event : events) {
    if (TelemetryNameOf(event) == name) {
      found.push_back(event.Clone());
    }
  }
  return found;
}

bool TelemetryBodiesHold(const FakeHttp& http, const std::string& text) {
  for (const HttpRequest& request : http.requests) {
    if (request.body.find(text) != std::string::npos) {
      return true;
    }
  }
  return false;
}

// A configured uploader over its own FakeHttp, and a saved session.
class TelemetryIdentityDelegateTest : public TelemetryDelegateTest {
 protected:
  TelemetryIdentityDelegateTest()
      : auth_(ProductionAuthConfig(),
              &http_,
              &secrets_,
              TokenStorage::kCryptohome,
              [](size_t n) { return std::string(n, 'x'); }) {}
  void Configure() {
    WriteTelemetryConfig();
    delegate_.SetTelemetryHttpForTest(&telemetry_http_);
    for (int i = 0; i < 16; ++i) {
      telemetry_http_.Answer(FakeHttp::Ok("{}"));
    }
  }
  // A start with the saved session of kTelemetrySub; Chromium answers
  // `consent` and the client id.
  void StartSignedIn(bool consent) {
    SaveSession(kTelemetrySub, kLoginPhaseDone);
    delegate_.SetAuthSession(&auth_);
    http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
    Configure();
    host_.metrics_reporting = consent;
    host_.metrics_client_id = kTelemetryClientId;
    Start();
    ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
    Flush();
  }
  void Flush() {
    for (int i = 0; i < 4; ++i) {
      host_.RunTasks();
    }
  }
  std::vector<base::DictValue> Sent() const {
    return TelemetryEventsOf(telemetry_http_);
  }

  AuthSession auth_;
  FakeHttp telemetry_http_;
};

// A restored session, with Mac Account.swift:187-202: a signed-in
// launch with the consent on is linked before the launch events, with the
// client id as the person property.
TEST_F(TelemetryIdentityDelegateTest, TelemetryARestoredSessionIsLinked) {
  StartSignedIn(/*consent=*/true);
  const std::vector<base::DictValue> events = Sent();
  ASSERT_FALSE(events.empty());
  EXPECT_EQ(TelemetryNameOf(events[0]), "$identify");
  EXPECT_EQ(TelemetryDistinctIdOf(events[0]), kTelemetrySub);
  const std::string* client_id = events[0].FindStringByDottedPath(
      "properties.$set.chromium_metrics_client_id");
  ASSERT_TRUE(client_id);
  EXPECT_EQ(*client_id, kTelemetryClientId);
  const std::vector<base::DictValue> opened =
      TelemetryEventsNamed(events, "Application Opened");
  ASSERT_EQ(opened.size(), 1u);
  EXPECT_EQ(TelemetryDistinctIdOf(opened[0]), kTelemetrySub);
  EXPECT_EQ(StoredText(kPosthogDistinctId), kTelemetrySub);
  EXPECT_GT(host_.metrics_reads, 0);
}

// Mac :189-192: the consent off, nothing links the events and the client
// id goes nowhere.
TEST_F(TelemetryIdentityDelegateTest, TelemetryWithoutConsentNothingIsLinked) {
  StartSignedIn(/*consent=*/false);
  const std::vector<base::DictValue> events = Sent();
  ASSERT_FALSE(events.empty());
  EXPECT_TRUE(TelemetryEventsNamed(events, "$identify").empty());
  for (const base::DictValue& event : events) {
    EXPECT_NE(TelemetryDistinctIdOf(event), kTelemetrySub);
  }
  EXPECT_FALSE(TelemetryBodiesHold(telemetry_http_, kTelemetrySub));
  EXPECT_FALSE(TelemetryBodiesHold(telemetry_http_, kTelemetryClientId));
}

// Mac AppController.swift:368-370, Account.swift:229-245: a
// guest's launch finds an account id stored and resets it before the
// launch's Application Opened, which goes under the new anonymous id.
TEST_F(TelemetryIdentityDelegateTest, TelemetryAGuestLaunchResetsFirst) {
  {
    auto preferences = OpenGlobalPreferences(root_.string());
    preferences->SetStringSetting(kPosthogAnonymousId, "ANON-1");
    preferences->SetStringSetting(kPosthogDistinctId, kTelemetrySub);
  }
  SaveGuestChoice();
  Configure();
  host_.metrics_reporting = true;
  host_.metrics_client_id = kTelemetryClientId;
  Start();
  ASSERT_EQ(Access::kGuest, delegate_.access()->access());
  Flush();
  const std::vector<base::DictValue> opened =
      TelemetryEventsNamed(Sent(), "Application Opened");
  ASSERT_EQ(opened.size(), 1u);
  const std::string id = TelemetryDistinctIdOf(opened[0]);
  EXPECT_NE(id, kTelemetrySub);
  EXPECT_NE(id, "ANON-1");
  EXPECT_EQ(id, StoredText(kPosthogAnonymousId));
  EXPECT_EQ(id, StoredText(kPosthogDistinctId));
  EXPECT_FALSE(TelemetryBodiesHold(telemetry_http_, kTelemetrySub));
}

// A sign-out, with Mac AuthManager.swift:1393-1399:
// user_logged_out still goes under the account; the identity resets right
// after it, and later events are anonymous under a new id.
TEST_F(TelemetryIdentityDelegateTest, TelemetrySignOutResetsAfterLoggedOut) {
  StartSignedIn(/*consent=*/true);
  const std::string anonymous = StoredText(kPosthogAnonymousId);
  delegate_.access()->SignOut();
  const std::string fresh = StoredText(kPosthogDistinctId);
  EXPECT_NE(fresh, kTelemetrySub);
  EXPECT_NE(fresh, anonymous);
  delegate_.telemetry()->Capture("app", "Application Opened",
                                 base::DictValue());
  Flush();
  const std::vector<base::DictValue> events = Sent();
  const std::vector<base::DictValue> logged_out =
      TelemetryEventsNamed(events, "user_logged_out");
  ASSERT_EQ(logged_out.size(), 1u);
  EXPECT_EQ(TelemetryDistinctIdOf(logged_out[0]), kTelemetrySub);
  const std::vector<base::DictValue> opened =
      TelemetryEventsNamed(events, "Application Opened");
  ASSERT_EQ(opened.size(), 2u);  // The launch's, then the one after.
  EXPECT_EQ(TelemetryDistinctIdOf(opened[1]), fresh);
}

// Unconfigured, nothing of the framework's consent is read, at the start or
// at a sign-out.
TEST_F(TelemetryIdentityDelegateTest, TelemetryUnconfiguredReadsNoConsent) {
  SaveSession(kTelemetrySub, kLoginPhaseDone);
  delegate_.SetAuthSession(&auth_);
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  delegate_.SetTelemetryHttpForTest(&telemetry_http_);
  host_.metrics_reporting = true;
  Start();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  delegate_.access()->SignOut();
  Flush();
  EXPECT_EQ(host_.metrics_reads, 0);
  EXPECT_TRUE(telemetry_http_.requests.empty());
}

// Through the product: the onboarding's tick is pushed in the
// task that grants access, while Chromium still answers the old value. The
// pushed tick links the first sign-in (Chromium gives no client id while
// it answers off: no $set) ...
TEST_F(OobeDelegateTest, TelemetryThePushedConsentLinksTheSignIn) {
  host_.metrics_reporting = false;
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  SignInCompletes(kTelemetrySub);
  PageSends(R"({"v":1,"type":"onb_name","text":"Zed"})");
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":true})");
  Flush();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  const std::vector<base::DictValue> identify =
      TelemetryEventsNamed(TelemetryEventsOf(telemetry_http_), "$identify");
  ASSERT_EQ(identify.size(), 1u);
  EXPECT_EQ(TelemetryDistinctIdOf(identify[0]), kTelemetrySub);
  EXPECT_FALSE(identify[0].FindByDottedPath("properties.$set"));
}

// ... and the pushed refusal keeps it anonymous although Chromium still
// answers on with a client id.
TEST_F(OobeDelegateTest, TelemetryThePushedRefusalKeepsItAnonymous) {
  host_.metrics_reporting = true;
  host_.metrics_client_id = kTelemetryClientId;
  StartOnboarding();
  PageSends(R"({"v":1,"type":"onb_sign_in"})");
  SignInCompletes(kTelemetrySub);
  PageSends(R"({"v":1,"type":"onb_name","text":"Zed"})");
  PageSends(R"({"v":1,"type":"onb_layout","text":"balanced"})");
  PageSends(R"({"v":1,"type":"onb_finish","share_metrics":false})");
  Flush();
  ASSERT_EQ(Access::kSignedIn, delegate_.access()->access());
  const std::vector<base::DictValue> events =
      TelemetryEventsOf(telemetry_http_);
  ASSERT_FALSE(events.empty());
  EXPECT_TRUE(TelemetryEventsNamed(events, "$identify").empty());
  EXPECT_FALSE(TelemetryBodiesHold(telemetry_http_, kTelemetrySub));
  EXPECT_FALSE(TelemetryBodiesHold(telemetry_http_, kTelemetryClientId));
}
#endif  // !defined(PHI_OSS_BUILD)

}  // namespace
}  // namespace phi_client
