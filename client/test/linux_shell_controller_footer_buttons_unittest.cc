// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Bottom Buttons" of the tab area's menu (Mac
// TabAreaContextMenuHelper.swift:76-84, :236-278). The two values reach the
// shell pages as the slice `footer_buttons`: with the full state, and again
// to every window when a row is chosen.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/footer_buttons.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

class FooterButtonsTest : public testing::Test {
 protected:
  FooterButtonsTest() : controller_(&host_, &NoResource, 10, 11) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetOverlayPort(&port_);
  }

  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    host_.posts.clear();
    return shell;
  }
  ShellId OpenSecond() {
    const ShellId second = framework_.ChromiumBrowser(300);
    EXPECT_NE(second, 0);
    controller_.OnShellPageReady(second);
    host_.RunTasks();
    return second;
  }
  // Remembers what the controller asks to store.
  void Wire(FooterButtons initial) {
    controller_.SetFooterButtons(initial, [this](const FooterButtons& shown) {
      stored_.push_back(shown);
    });
  }
  std::vector<std::string> PostsTo(ShellId shell) {
    std::vector<std::string> posts;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("footer_buttons") != std::string::npos) {
        posts.push_back(Canonical(post.json));
      }
    }
    return posts;
  }
  std::string LastMenu() const {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (json.find("\"kind\":\"menu\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  // The area menu of `shell`, then the row `item` of it.
  void ChooseRow(ShellId shell, const char* item) {
    controller_.OnShellPageMessage(
        shell, R"({"v":1,"type":"area_menu","x":50,"y":600})");
    host_.RunTasks();
    const std::string menu = LastMenu();
    const uint32_t id = OverlayId(menu);
    ASSERT_NE(id, 0u);
    controller_.OnOverlayMessage(
        shell, (R"({"v":1,"type":"choose","id":)" + std::to_string(id) +
                R"(,"item":")" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  // With the feedback setting and the account (guest or signed in), and
  // the account's picture (0: the placeholder).
  static std::string Slice(bool profile,
                           bool downloads,
                           bool feedback = true,
                           bool signed_in = false,
                           int avatar = 0) {
    return std::string(
               R"({"v":1,"type":"state","state":{"footer_buttons":{"profile":)") +
           (profile ? "true" : "false") + R"(,"downloads":)" +
           (downloads ? "true" : "false") + R"(,"feedback":)" +
           (feedback ? "true" : "false") + R"(,"account":")" +
           (signed_in ? "signed_in" : "guest") + R"(","avatar":)" +
           std::to_string(avatar) + "}}}";
  }
  // The shell's resource at `path`; `*found` as GetShellResource sets it.
  std::string Fetch(const std::string& path, bool* found) {
    CollectingSink sink;
    *found = true;  // The controller must set it either way.
    controller_.GetShellResource(path.c_str(), &sink, found);
    return sink.text;
  }

  FakeShellHost host_;
  FakeOverlayPort port_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  std::vector<FooterButtons> stored_;
};

TEST_F(FooterButtonsTest, AChosenRowSwitchesItInEveryWindowAndStoresIt) {
  Wire({});
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  host_.posts.clear();
  ChooseRow(a, "footer_downloads");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, false)}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({Slice(true, false)}));
  ASSERT_EQ(stored_.size(), 1u);
  EXPECT_EQ(stored_[0], (FooterButtons{true, false}));

  // The second choice, from the other window, switches it back.
  host_.posts.clear();
  controller_.OnOverlayReady(b);
  ChooseRow(b, "footer_downloads");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true)}));
  ASSERT_EQ(stored_.size(), 2u);
  EXPECT_EQ(stored_[1], (FooterButtons{true, true}));
}

TEST_F(FooterButtonsTest, ProfileIsItsOwnValue) {
  Wire({true, false});
  const ShellId a = Open();
  ChooseRow(a, "footer_profile");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(false, false)}));
  ASSERT_EQ(stored_.size(), 1u);
  EXPECT_EQ(stored_[0], (FooterButtons{false, false}));
}

TEST_F(FooterButtonsTest, AWindowOpenedLaterHasTheValuesInItsFirstState) {
  Wire({false, true});
  Open();
  host_.posts.clear();
  const ShellId b = OpenSecond();
  const std::vector<std::string> posts = PostsTo(b);
  ASSERT_FALSE(posts.empty());
  EXPECT_TRUE(SliceIs(posts[0], "footer_buttons",
                      R"({"profile":false,)"
                      R"("downloads":true,"feedback":true,)"
                      R"("account":"guest","avatar":0})"))
      << posts[0];
}

// A run without the stored preferences still switches, and stores nothing.
TEST_F(FooterButtonsTest, WithoutStoredValuesTheChoiceStillSwitches) {
  const ShellId a = Open();
  ChooseRow(a, "footer_profile");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(false, true)}));
}

// sidebar-bottom-bar B5a1: the account the windows show reaches every
// window's footer (Mac SidebarBottomBar.swift:45, :591-596: the feedback
// button follows the access state).
TEST_F(FooterButtonsTest, TheAccountReachesEveryWindow) {
  Wire({});
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  host_.posts.clear();
  controller_.SetSignedIn(true);
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true, true, true)}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({Slice(true, true, true, true)}));
  // Not a setting: nothing is stored.
  EXPECT_TRUE(stored_.empty());
  host_.posts.clear();
  controller_.SetSignedIn(true);
  EXPECT_TRUE(PostsTo(a).empty());
}

// Mac toggleButtonVisibility (TabAreaContextMenuHelper.swift:189-193) for
// sidebarBottomBarShowsFeedback (PhiPreferences.swift:163).
TEST_F(FooterButtonsTest, TheFeedbackRowSwitchesItsOwnValue) {
  Wire({});
  controller_.SetSignedIn(true);
  const ShellId a = Open();
  ChooseRow(a, "footer_feedback");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true, false, true)}));
  ASSERT_EQ(stored_.size(), 1u);
  EXPECT_FALSE(stored_[0].feedback);
  EXPECT_TRUE(stored_[0].profile);
  EXPECT_TRUE(stored_[0].downloads);
}

// The account's picture reaches every window's footer
// as a number, and its bytes are the shell's resource /avatar/<number>.png
// while it is the one shown (Mac ProfileButton.swift:74-88 draws the
// account's bytes or the placeholder).
TEST_F(FooterButtonsTest, TheAccountsPictureReachesEveryWindowAsAResource) {
  Wire({});
  controller_.SetSignedIn(true);
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  host_.posts.clear();
  controller_.SetAccountPicture("PNG-1");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true, true, true, 1)}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({Slice(true, true, true, true, 1)}));
  EXPECT_TRUE(stored_.empty());  // Not a setting.
  bool found = false;
  EXPECT_EQ("PNG-1", Fetch("/avatar/1.png", &found));
  EXPECT_TRUE(found);
  Fetch("/avatar/0.png", &found);
  EXPECT_FALSE(found);

  // Another picture: a new number, the old one is gone.
  host_.posts.clear();
  controller_.SetAccountPicture("PNG-2");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true, true, true, 2)}));
  Fetch("/avatar/1.png", &found);
  EXPECT_FALSE(found);
  EXPECT_EQ("PNG-2", Fetch("/avatar/2.png", &found));
  EXPECT_TRUE(found);

  // The placeholder: 0, and no picture is served.
  host_.posts.clear();
  controller_.SetAccountPicture("");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, true, true, true, 0)}));
  Fetch("/avatar/2.png", &found);
  EXPECT_FALSE(found);
  Fetch("/avatar/x.png", &found);
  EXPECT_FALSE(found);
}

TEST_F(FooterButtonsTest, ARowChosenKeepsThePictureAndALaterWindowHasIt) {
  Wire({});
  controller_.SetAccountPicture("PNG-1");
  const ShellId a = Open();
  ChooseRow(a, "footer_downloads");
  EXPECT_EQ(PostsTo(a), CanonicalAll({Slice(true, false, true, false, 1)}));
  ASSERT_EQ(stored_.size(), 1u);
  host_.posts.clear();
  const ShellId b = OpenSecond();
  bool seen = false;
  for (const FakeShellHost::Post& post : host_.posts) {
    seen = seen || (post.shell == b &&
                    post.json.find(R"("avatar":1)") != std::string::npos);
  }
  EXPECT_TRUE(seen);
}

}  // namespace
}  // namespace phi_client
