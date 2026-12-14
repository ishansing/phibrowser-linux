// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Show open tab indicators" and "Show unloaded tab
// indicators" reach the shell pages as the slice `tab_indicators`: with the
// full state, and again to every window when a value changes.

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class TabIndicatorsTest : public testing::Test {
 protected:
  TabIndicatorsTest() : controller_(&host_, &NoResource, 10, 11) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetSpaces(&source_, &instances_);
  }

  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    controller_.OnShellPageReady(shell);
    host_.posts.clear();
    return shell;
  }
  ShellId OpenSecond() {
    const ShellId second = framework_.ChromiumBrowser(300);
    EXPECT_NE(second, 0);
    controller_.OnShellPageReady(second);
    return second;
  }
  std::vector<std::string> PostsTo(ShellId shell) {
    std::vector<std::string> posts;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell) {
        posts.push_back(Canonical(post.json));
      }
    }
    return posts;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

constexpr char kOpenOnly[] =
    R"({"v":1,"type":"state","state":{"tab_indicators":)"
    R"({"open":true,"unloaded":true}}})";

TEST_F(TabIndicatorsTest, AChangeIsOneSliceToEveryWindow) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  host_.posts.clear();
  controller_.SetTabIndicators(true, true);
  EXPECT_EQ(PostsTo(a), CanonicalAll({kOpenOnly}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({kOpenOnly}));
  host_.posts.clear();
  controller_.SetTabIndicators(true, false);
  EXPECT_EQ(PostsTo(a),
            CanonicalAll({R"({"v":1,"type":"state","state":{"tab_indicators":)"
                          R"({"open":true,"unloaded":false}}})"}));
}

TEST_F(TabIndicatorsTest, TheSameValuesAgainSendNothing) {
  Open();
  controller_.SetTabIndicators(false, true);  // Mac's defaults: unchanged.
  EXPECT_TRUE(host_.posts.empty());
  controller_.SetTabIndicators(true, true);
  host_.posts.clear();
  controller_.SetTabIndicators(true, true);
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(TabIndicatorsTest, TheFullStateOfAPageReadyLaterCarriesTheValues) {
  const ShellId a = Open();
  controller_.SetTabIndicators(true, false);
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  ASSERT_EQ(PostsTo(a).size(), 1u);
  EXPECT_TRUE(SliceIs(PostsTo(a)[0], "tab_indicators",
                      R"({"open":true,"unloaded":false})"))
      << PostsTo(a)[0];
}

TEST_F(TabIndicatorsTest, AWindowOpenedAfterTheChangeHasTheValuesAtOnce) {
  Open();
  controller_.SetTabIndicators(true, false);
  host_.posts.clear();
  const ShellId b = OpenSecond();
  ASSERT_EQ(PostsTo(b).size(), 1u);
  EXPECT_TRUE(SliceIs(PostsTo(b)[0], "tab_indicators",
                      R"({"open":true,"unloaded":false})"))
      << PostsTo(b)[0];
}

TEST_F(TabIndicatorsTest, BeforeTheSettingsAreKnownThereIsNoSlice) {
  controller_.OnProfileLoaded();
  const ShellId a = host_.shows.at(0);
  controller_.OnShellPageReady(a);
  ASSERT_EQ(host_.posts.size(), 1u);
  EXPECT_EQ(host_.posts[0].json.find("tab_indicators"), std::string::npos);
}

}  // namespace
}  // namespace phi_client
