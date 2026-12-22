// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The custom shortcuts follow the data account (ClientDelegate::
// OpenDataAccount): the file of the account that opens moves the keys the
// shell declares as reserved, and a file that cannot be used hands over
// nothing.

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/access_state.h"
#include "client/auth_json.h"
#include "client/auth_session.h"
#include "client/client_delegate.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/secret_store.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/global_preferences_file.h"
#include "client/test/fake_auth.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
using phi_framework::kShellKeyCtrl;

phi_framework::PhiFramework* FakeFramework() {
  static int storage = 0;
  return reinterpret_cast<phi_framework::PhiFramework*>(&storage);
}

class SilentPort : public FrameworkPort {
 public:
  void SetPeekPreferences(bool, bool) override {}
  void SetAutoPeekSameSiteLinks(bool) override {}
  void MarkSignOutSessionDiscard() override {}
  void ConsumeSignOutSessionDiscard() override {}
  void SetMetricsReportingEnabled(bool) override {}
  void SetNewTabOpensOmnibox(bool) override {}
  void SetAppearance(int) override {}
  void SetRestoreOnStartup(const std::string&, bool) override {}
  bool FetchFeedbackSystemLogs(int64_t, int) override { return false; }
  std::string ListSearchEnginesJson(const std::string&) override { return ""; }
  bool SetDefaultSearchEngine(const std::string&, const std::string&) override {
    return false;
  }
  std::string DownloadDirectory(const std::string&) override { return ""; }
  bool SetDownloadDirectory(const std::string&, const std::string&) override {
    return false;
  }
  std::string ListProfilesJson() override { return "[]"; }
  void CreateProfile(const std::string&) override {}
  void RenameProfile(const std::string&, const std::string&) override {}
  void DeleteProfile(const std::string&) override {}
  void CloseBrowserWindow(int64_t) override {}
  uint64_t RequestIncognitoSpaceBrowser() override { return 0; }
};

std::unique_ptr<SpaceSource> NewSource(const std::string&) {
  auto made = std::make_unique<FakeSpaceSource>();
  SpaceInfo space;
  space.id = "default-space";
  space.profile_id = "Default";
  made->spaces = {space};
  return made;
}

// F9 and F10: free in the defaults, so a reserved key that appears is one a
// file moved a command to.
constexpr int32_t kVkF9 = 0x78;
constexpr int32_t kVkF10 = 0x79;
// New Tab's records, as the file holds them.
constexpr char kNewTabOnF9[] =
    R"([{"commandId":34014,"key":{"vk":120,"ctrl":true,"shift":false,)"
    R"("alt":false}}])";
constexpr char kNewTabOnF10[] =
    R"([{"commandId":34014,"key":{"vk":121,"ctrl":true,"shift":false,)"
    R"("alt":false}}])";

class ClientDelegateShortcutsTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_delegate_shortcuts_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  void WriteFile(const std::string& relative, const std::string& text) {
    const fs::path file = root_ / relative;
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
  }

  bool Reserved(const FakeShellHost& host, int32_t vk) const {
    for (const auto& chord : host.reserved) {
      if (chord.vk == vk && chord.modifiers == kShellKeyCtrl) {
        return true;
      }
    }
    return false;
  }

  fs::path root_;
};

TEST_F(ClientDelegateShortcutsTest, AGuestFileMovesNewTab) {
  WriteFile("Phi/CustomShortcuts.json", kNewTabOnF9);
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest(&NewSource);
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&shell);
  delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate.OnProfileLoaded("Default");
  EXPECT_TRUE(Reserved(host, kVkF9));
  EXPECT_FALSE(Reserved(host, kVkT));  // New Tab's old key is let go.
  delegate.SetShell(nullptr);
}

TEST_F(ClientDelegateShortcutsTest, NoFileKeepsTheDefaults) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest(&NewSource);
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&shell);
  delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate.OnProfileLoaded("Default");
  EXPECT_TRUE(Reserved(host, kVkT));
  EXPECT_FALSE(Reserved(host, kVkF9));
  EXPECT_FALSE(fs::exists(root_ / "Phi" / "CustomShortcuts.json"));
  delegate.SetShell(nullptr);
}

TEST_F(ClientDelegateShortcutsTest, ABadFileGivesTheDefaultsAndIsLeftAlone) {
  const std::string bad =
      R"([{"commandId":34014,"key":null},{"commandId":34014,"key":null}])";
  WriteFile("Phi/CustomShortcuts.json", bad);
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest(&NewSource);
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&shell);
  testing::internal::CaptureStderr();
  delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
  const std::string log = testing::internal::GetCapturedStderr();
  delegate.OnProfileLoaded("Default");
  EXPECT_TRUE(Reserved(host, kVkT));
  EXPECT_NE(std::string::npos, log.find("[PhiClient] custom shortcuts")) << log;
  EXPECT_EQ(std::string::npos, log.find("34014")) << "no file contents";
  std::ifstream in(root_ / "Phi" / "CustomShortcuts.json");
  const std::string kept((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  EXPECT_EQ(bad, kept);
  delegate.SetShell(nullptr);
}

// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have.
#if !defined(PHI_OSS_BUILD)
// Each account has its own file: signing in brings the account's keys and
// signing out the guest's again.
TEST_F(ClientDelegateShortcutsTest, AccountsHaveTheirOwnFiles) {
  WriteFile("Phi/CustomShortcuts.json", kNewTabOnF9);
  WriteFile("Phi/users/auth0_abc/CustomShortcuts.json", kNewTabOnF10);
  FakeSecrets secrets;
  StoredSession session;
  session.refresh_token = "RT";
  session.user.sub = "auth0|abc";
  secrets.values["PhiAuth"] = EncodeStoredSession(session);
  OpenGlobalPreferences(root_.string())
      ->SetLoginPhase("auth0|abc", kLoginPhaseDone);
  FakeHttp http;
  AuthSession auth(ProductionAuthConfig(), &http, &secrets,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  http.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));

  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest(&NewSource);
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&shell);
  delegate.SetAuthSession(&auth);
  delegate.EnableAccess({"chrome"});
  delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate.OnProfileLoaded("Default");
  ASSERT_EQ(Access::kSignedIn, delegate.access()->access());
  EXPECT_TRUE(Reserved(host, kVkF10));
  EXPECT_FALSE(Reserved(host, kVkF9));
  delegate.access()->SignOut();
  EXPECT_TRUE(Reserved(host, kVkF9));
  EXPECT_FALSE(Reserved(host, kVkF10));
  delegate.SetShell(nullptr);
  host.RunTasks();
}
// A bad file of the account that signs in gives the default keys, not the
// guest's.
TEST_F(ClientDelegateShortcutsTest, ABadAccountFileGivesTheDefaults) {
  WriteFile("Phi/CustomShortcuts.json", kNewTabOnF9);
  WriteFile("Phi/users/auth0_abc/CustomShortcuts.json", "broken");
  FakeSecrets secrets;
  StoredSession session;
  session.refresh_token = "RT";
  session.user.sub = "auth0|abc";
  secrets.values["PhiAuth"] = EncodeStoredSession(session);
  OpenGlobalPreferences(root_.string())
      ->SetLoginPhase("auth0|abc", kLoginPhaseDone);
  FakeHttp http;
  AuthSession auth(ProductionAuthConfig(), &http, &secrets,
                   TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'x'); });
  http.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest(&NewSource);
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&shell);
  delegate.SetAuthSession(&auth);
  delegate.EnableAccess({"chrome"});
  delegate.OnFrameworkReady(FakeFramework(), root_.c_str());
  delegate.OnProfileLoaded("Default");
  ASSERT_EQ(Access::kSignedIn, delegate.access()->access());
  EXPECT_TRUE(Reserved(host, kVkT));
  EXPECT_FALSE(Reserved(host, kVkF9));
  delegate.SetShell(nullptr);
  host.RunTasks();
}

#endif  // !defined(PHI_OSS_BUILD)

}  // namespace
}  // namespace phi_client
