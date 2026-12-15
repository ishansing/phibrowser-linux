// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/exit_flush_guard.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

extern "C" uint32_t PhiClientAbiVersion();
extern "C" phi_framework::PhiFrameworkDelegate* PhiClientCreateDelegate();
extern "C" uint32_t PhiClientLinuxShellAbiVersion();
extern "C" phi_framework::PhiLinuxShellDelegate* PhiClientBindLinuxShell(
    phi_framework::PhiLinuxShellHost* host);

// The framework refuses a client whose version differs from its header's.
TEST(PhiClientMainTest, AbiVersionIsTheHeadersContract) {
  EXPECT_EQ(phi_framework::kPhiFrameworkAbiVersion, PhiClientAbiVersion());
}

TEST(PhiClientMainTest, ShellAbiVersionIsTheHeadersContract) {
  EXPECT_EQ(phi_framework::kPhiLinuxShellAbiVersion,
            PhiClientLinuxShellAbiVersion());
}

TEST(PhiClientMainTest, HandsTheFrameworkARealDelegate) {
  EXPECT_NE(nullptr, PhiClientCreateDelegate());
}

// The framework's order: create, bind, OnFrameworkReady, OnProfileLoaded.
TEST(PhiClientMainTest, ExportsWireTheDelegateToTheShell) {
  phi_client::FakeShellHost host;
  // A first run starts in the onboarding window (below); one with a saved
  // guest choice goes straight to a Phi window.
  host.command_line = {"chrome"};
  phi_framework::PhiFrameworkDelegate* delegate = PhiClientCreateDelegate();
  phi_framework::PhiLinuxShellDelegate* shell = PhiClientBindLinuxShell(&host);
  ASSERT_NE(nullptr, delegate);
  ASSERT_NE(nullptr, shell);

  // The library opens the account's store there: a directory of its own.
  const std::filesystem::path data_dir =
      std::filesystem::temp_directory_path() /
      ("phi_client_main_test_" + std::to_string(::getpid()));
  std::filesystem::create_directories(data_dir / "Phi");
  {
    std::ofstream saved(data_dir / "Phi" / "PhiPreferences.json");
    saved << R"({"schema":1,"guestModeEnabled":true})";
  }
  delegate->OnFrameworkReady(nullptr, data_dir.c_str());
  EXPECT_EQ(0, host.create_calls);
  delegate->OnProfileLoaded("Default");
  ASSERT_EQ(1u, host.shows.size());

  shell->OnShellPageReady(host.shows[0]);
  // The dialog this start opens (its store has no account rows) is told to the
  // page as an event of its own.
  std::erase_if(host.posts, [](const auto& post) {
    return post.json.find("\"overlay_open\"") != std::string::npos;
  });
  ASSERT_EQ(1u, host.posts.size());
  EXPECT_TRUE(phi_client::JsonEq(
      std::string(R"({"v":1,"type":"state","state":{"versions":)") +
          R"({"framework_abi":)" +
          std::to_string(phi_framework::kPhiFrameworkAbiVersion) +
          R"(,"shell_abi":)" +
          std::to_string(phi_framework::kPhiLinuxShellAbiVersion) +
          R"(},"sidebar":{"width":240},)"
          R"("placeholder":{"active":false},)"
          R"("tabs":{"items":[]},"nav":{"url":"","copy_url":"","title":"","not_secure":"","can_go_back":false,)"
          R"("can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1},)"
          R"("pinned":{"items":[]},)"
          R"("bookmarks":{"shown":false,"title":"","expanded":true,)"
          R"("items":[]},)"
          R"("spaces":{"items":[{"id":"default-space","name":"Default",)"
          R"("color":"#3A6FF8","icon":"phi:phi-icon-view-grid-add",)"
          R"("theme":"","profile":"","profile_id":"Default"}],)"
          R"("current":"default-space","profiles":[]},)"
          // Both bottom bar buttons, Mac's defaults.
          R"("footer_buttons":{"profile":true,"downloads":true,)"
          R"("feedback":true,"account":"guest","avatar":0},)"
          // The start tells the pages Mac's defaults.
          R"("tab_indicators":{"open":false,"unloaded":true},)"
          // And where the New Tab row is.
          R"("new_tabs_at_top":false,"layout_mode":"balanced"}})",
      host.posts[0].json));

  shell->OnShellCloseRequested(host.shows[0]);
  EXPECT_EQ(1u, host.close_requests.size());
  EXPECT_TRUE(host.closes.empty());
  std::error_code ignored;
  std::filesystem::remove_all(data_dir, ignored);
}

// A first run with nothing saved and no switch: the onboarding window is the
// only window; no Phi window, whatever the framework's profile
// does. Mac: ApplicationState.resolveInitialAccess; Windows
// ResolveInitialAccess.
// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have.
#if !defined(PHI_OSS_BUILD)
TEST(PhiClientMainTest, AFirstRunOpensTheOnboardingWindowNotAPhiWindow) {
  phi_client::FakeShellHost host;
  host.command_line = {"chrome", "--user-data-dir=/x --skip-onboarding"};
  phi_framework::PhiFrameworkDelegate* delegate = PhiClientCreateDelegate();
  ASSERT_NE(nullptr, PhiClientBindLinuxShell(&host));
  const std::filesystem::path data_dir =
      std::filesystem::temp_directory_path() /
      ("phi_client_main_test_first_" + std::to_string(::getpid()));
  std::filesystem::create_directories(data_dir);
  delegate->OnFrameworkReady(nullptr, data_dir.c_str());
  delegate->OnProfileLoaded("Default");
  ASSERT_EQ(1u, host.shows.size());
  EXPECT_EQ(phi_framework::kShellKindOnboarding, host.kinds[host.shows[0]])
      << "a switch inside another argument is not a switch";
  EXPECT_EQ(1, host.create_calls);
  std::error_code ignored;
  std::filesystem::remove_all(data_dir, ignored);
}
#endif  // !defined(PHI_OSS_BUILD)

TEST(PhiClientMainTest, TheEmbeddedPageIsServed) {
  phi_client::FakeShellHost host;
  PhiClientCreateDelegate();
  phi_framework::PhiLinuxShellDelegate* shell = PhiClientBindLinuxShell(&host);
  struct Sink : phi_framework::PhiStringSink {
    void Append(const char* data, size_t length) override {
      text.append(data, length);
    }
    std::string text;
  } sink;
  bool found = false;
  shell->GetShellResource("/", &sink, &found);
  EXPECT_TRUE(found);
  EXPECT_NE(std::string::npos, sink.text.find("TEST PAGE"));
}

// The exit flush belongs to the process that registered it: a forked child
// that calls exit() runs the handlers registered in the parent, and the
// worker thread the flush would wait for does not exist in the child.
TEST(ExitFlushGuardTest, RunsInTheProcessThatRegisteredIt) {
  EXPECT_TRUE(phi_client::ShouldFlushAtExit(1234, 1234));
}

TEST(ExitFlushGuardTest, DoesNothingInAnotherProcess) {
  EXPECT_FALSE(phi_client::ShouldFlushAtExit(1234, 1235));
}

TEST(ExitFlushGuardTest, DoesNothingBeforeAnythingWasRegistered) {
  EXPECT_FALSE(phi_client::ShouldFlushAtExit(0, 1234));
  EXPECT_FALSE(phi_client::ShouldFlushAtExit(0, 0));
}
