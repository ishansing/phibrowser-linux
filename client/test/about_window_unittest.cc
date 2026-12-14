// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The About window: a shell
// of kind about, one for the application, raised when opened again; what it
// shows of the client and the links its page may ask for.

#include "client/about_window.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/phi_version.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class FakeAboutActions final : public AboutActions {
 public:
  void OpenLink(const std::string& url) override { calls.push_back(url); }
  std::vector<std::string> calls;
};

class AboutWindowTest : public testing::Test {
 protected:
  AboutWindowTest() : window_(&host_) { window_.SetActions(&actions_); }

  ShellId Up() {
    window_.Open();
    window_.OnPageReady(window_.shell());
    return window_.shell();
  }
  std::string LastPost() const {
    return host_.posts.empty() ? "" : host_.posts.back().json;
  }

  FakeShellHost host_;
  FakeAboutActions actions_;
  AboutWindow window_;
};

TEST_F(AboutWindowTest, OpenMakesAnAboutShellOfMacsContentSize) {
  window_.Open();
  const ShellId shell = window_.shell();
  ASSERT_NE(shell, 0);
  EXPECT_EQ(host_.kinds[shell], phi_framework::kShellKindAbout);
  // Mac AboutView.swift:11.
  EXPECT_EQ(host_.last_width, 290);
  EXPECT_EQ(host_.last_height, 392);
  EXPECT_EQ(host_.shows, std::vector<ShellId>{shell});
  EXPECT_TRUE(host_.last_activate);
}

TEST_F(AboutWindowTest, OpeningAgainRaisesTheOneWindow) {
  window_.Open();
  const ShellId shell = window_.shell();
  window_.Open();
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(window_.shell(), shell);
  EXPECT_EQ(host_.shows, (std::vector<ShellId>{shell, shell}));
}

TEST_F(AboutWindowTest, ThePageGetsTheKeyboardWhenReadyAndWhenRaised) {
  auto focuses = [this] {
    return std::count(host_.focus_log.begin(), host_.focus_log.end(),
                      std::string("shell-page"));
  };
  window_.Open();
  EXPECT_EQ(focuses(), 0);
  window_.OnPageReady(window_.shell());
  EXPECT_EQ(focuses(), 1);
  window_.Open();
  EXPECT_EQ(focuses(), 2);
}

TEST_F(AboutWindowTest, TheReadyPageGetsTheNameAndTheVersionFromTheHeader) {
  Up();
  const std::string post = LastPost();
  EXPECT_TRUE(JsonEq(R"("about_state")", Member(post, "type")));
  EXPECT_TRUE(JsonEq(R"("Phi")", Member(post, "name")));
  EXPECT_TRUE(
      JsonEq(std::string("\"") + kPhiVersion + "\"", Member(post, "version")));
  EXPECT_TRUE(
      JsonEq(std::string("\"") + kPhiBuild + "\"", Member(post, "build")));
  // 0.1.5 build 0.
  EXPECT_STREQ(kPhiVersion, "0.1.5");
  EXPECT_STREQ(kPhiBuild, "0");
}

TEST_F(AboutWindowTest, NothingIsPostedBeforeThePageIsReady) {
  window_.Open();
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(AboutWindowTest, EachOfTheThreeLinksOpensItsAddress) {
  const ShellId shell = Up();
  for (const char* link : {"chromium", "source", "credits"}) {
    window_.OnPageMessage(
        shell,
        (std::string(R"({"v":1,"type":"about_open","text":")") + link + "\"}")
            .c_str());
  }
  host_.RunTasks();
  // Mac AboutView.swift:20-35 (the credits page falls back to the web one:
  // a Linux package has none).
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{
                "https://www.chromium.org/Home/", "chrome://credits",
                "https://www.chromium.org/developers/credits/"}));
  EXPECT_NE(window_.shell(), 0) << "the About window stays";
}

TEST_F(AboutWindowTest, AnyOtherLinkIsDropped) {
  const ShellId shell = Up();
  for (const char* link : {"", "https://evil.example/", "settings"}) {
    window_.OnPageMessage(
        shell,
        (std::string(R"({"v":1,"type":"about_open","text":")") + link + "\"}")
            .c_str());
  }
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(AboutWindowTest, ThePagesCloseClosesTheWindowFromALaterTask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"about_close"})");
  EXPECT_EQ(window_.shell(), shell);
  host_.RunTasks();
  EXPECT_EQ(host_.closes, std::vector<ShellId>{shell});
  EXPECT_EQ(window_.shell(), 0);
}

TEST_F(AboutWindowTest, TheTitleBarsCloseClosesTheWindow) {
  const ShellId shell = Up();
  window_.OnCloseRequested(shell);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{shell});
  EXPECT_EQ(window_.shell(), 0);
}

TEST_F(AboutWindowTest, NothingOpensWhenTheHostCannotMakeAShell) {
  host_.create_succeeds = false;
  testing::internal::CaptureStderr();
  window_.Open();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(window_.shell(), 0);
  EXPECT_TRUE(host_.shows.empty());
  EXPECT_NE(log.find("[PhiClient]"), std::string::npos) << log;
}

TEST_F(AboutWindowTest, AfterAClosedWindowOpenMakesANewOne) {
  const ShellId first = Up();
  window_.Close();
  window_.Open();
  EXPECT_NE(window_.shell(), 0);
  EXPECT_NE(window_.shell(), first);
}

TEST_F(AboutWindowTest, AnotherShellsEventsAreNotItsOwn) {
  const ShellId shell = Up();
  const size_t posts = host_.posts.size();
  window_.OnPageMessage(shell + 100, R"({"v":1,"type":"about_close"})");
  window_.OnPageReady(shell + 100);
  window_.OnCloseRequested(shell + 100);
  host_.RunTasks();
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(window_.shell(), shell);
}

TEST_F(AboutWindowTest, AMessageOfTheSettingsPageIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sign_out"})");
  window_.OnPageMessage(shell, nullptr);
  window_.OnPageMessage(shell, "{");
  host_.RunTasks();
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(AboutWindowTest, ALinkOfAWindowClosedBeforeTheTaskRanIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"about_open","text":"chromium"})");
  window_.Close();
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

}  // namespace
}  // namespace phi_client
