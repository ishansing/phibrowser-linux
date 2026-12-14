// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Creating a Space from the page.

#include <cstddef>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/json_member.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

std::string CreateJson(const std::string& name,
                       const std::string& icon = "phi:phi-icon-mail",
                       const std::string& theme = "mint",
                       const std::string& color = "#8AE25A",
                       const std::string& profile = "Default") {
  return "{\"v\":1,\"type\":\"space_create\",\"name\":\"" + name +
         "\",\"icon\":\"" + icon + "\",\"theme\":\"" + theme +
         "\",\"color\":\"" + color + "\",\"profile\":\"" + profile + "\"}";
}

std::string CreateIn(const std::string& profile) {
  return CreateJson("P", "phi:phi-icon-mail", "mint", "#8AE25A", profile);
}

ProfileInfo Profile(const char* id, const char* name) {
  ProfileInfo info;
  info.id = id;
  info.name = name;
  return info;
}

class CreateSpaceTest : public testing::Test {
 protected:
  CreateSpaceTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    // The client's list (ClientDelegate::RefreshProfiles gives it).
    controller_.SetProfiles(
        {Profile("Default", "Your Phi"), Profile("Work", "Work")});
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    return first_;
  }
  void Create(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }

  // The last post to `shell` whose JSON contains `needle`, "" when none.
  std::string LastPostWith(ShellId shell, const std::string& needle) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(needle) != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }
  std::string CurrentPostedTo(ShellId shell) {
    const std::string json = LastPostWith(shell, "\"current\":\"");
    size_t at = json.find("\"current\":\"");
    if (at == std::string::npos) {
      return "<none>";
    }
    at += 11;
    return json.substr(at, json.find('"', at) - at);
  }
  size_t Count(ShellId shell, const std::string& needle) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

TEST_F(CreateSpaceTest, TheNewSpaceIsStoredWithWhatTheFormSentAndShown) {
  const ShellId shell = Start();
  Create(shell, CreateJson("Work stuff"));
  ASSERT_EQ(source_.created.size(), 1u);
  const SpaceInfo& made = source_.created[0].first;
  EXPECT_EQ(made.name, "Work stuff");
  EXPECT_EQ(made.icon, "phi:phi-icon-mail");
  EXPECT_EQ(made.theme, "mint");
  EXPECT_EQ(made.color, "#8AE25A");
  // The page gets the list with the new item and the success event.
  const std::string state = LastPostWith(shell, "\"items\"");
  EXPECT_NE(state.find("\"id\":\"new-1\",\"name\":\"Work stuff\""),
            std::string::npos);
  EXPECT_NE(state.find("\"theme\":\"mint\""), std::string::npos);
  EXPECT_EQ(Member(LastPostWith(shell, "space_create_result"), "ok"), "true");
}

TEST_F(CreateSpaceTest, ItSitsAfterTheSpaceTheWindowShowedNotAtTheEnd) {
  const ShellId shell = Start();  // Shows default-space.
  Create(shell, CreateJson("A"));
  ASSERT_EQ(source_.created.size(), 1u);
  EXPECT_EQ(source_.created[0].second, "default-space");
  ASSERT_EQ(source_.spaces.size(), 4u);
  EXPECT_EQ(source_.spaces[1].id, "new-1");
  const std::string state = LastPostWith(shell, "\"items\"");
  EXPECT_LT(state.find("\"id\":\"default-space\""),
            state.find("\"id\":\"new-1\""));
  EXPECT_LT(state.find("\"id\":\"new-1\""), state.find("\"id\":\"s2\""));
}

// Multi-profile 04: the form's Profile row decides (Mac CreateSpacePanel.swift
// :435-440, `profileId` of createSpace), not the Space it was opened from.
TEST_F(CreateSpaceTest, ItIsMadeInTheProfileTheFormChose) {
  const ShellId shell = Start();  // Shows default-space, of Default.
  Create(shell, CreateIn("Work"));
  ASSERT_EQ(source_.created.size(), 1u);
  EXPECT_EQ(source_.created[0].first.profile_id, "Work");
  EXPECT_EQ(source_.created[0].second, "default-space");
  // Its first Browser is asked for in that profile (RequestBrowser).
  ASSERT_FALSE(instances_.requested_profiles.empty());
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
  EXPECT_EQ(CurrentPostedTo(shell), "new-1");
}

// A profile the client does not list is refused, never replaced
// by another one; the form stays open with its message.
TEST_F(CreateSpaceTest, AProfileTheClientDoesNotListIsRefused) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  testing::internal::CaptureStderr();
  Create(shell, CreateIn("Gone"));
  Create(shell, CreateIn(""));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("create Space refused"), std::string::npos);
  EXPECT_TRUE(source_.created.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(Count(shell, "\"ok\":false"), 2u);
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
}

// The framework refuses the Browser (RequestBrowser answers 0: the profile
// cannot be had): the Space just made is taken back, the window stays where
// it was and the form is told. No half-made Space is left in the list.
TEST_F(CreateSpaceTest, ARefusedBrowserTakesTheNewSpaceBackAndTellsTheForm) {
  const ShellId shell = Start();
  const ShellId other = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(shell);
  controller_.OnShellPageReady(other);
  instances_.next_token_fails = true;
  testing::internal::CaptureStderr();
  Create(shell, CreateIn("Work"));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("no Browser could be asked for in its profile"),
            std::string::npos)
      << log;
  EXPECT_EQ(source_.spaces.size(), 3u);
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.deletions[0], "new-1|");
  EXPECT_EQ(Member(LastPostWith(shell, "space_create_result"), "ok"), "false");
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
  // Neither window lists it any more.
  EXPECT_EQ(LastPostWith(shell, "\"items\"").find("new-1"), std::string::npos);
  EXPECT_EQ(LastPostWith(other, "\"items\"").find("new-1"), std::string::npos);
  // It was not kept as the last active Space either.
  for (const std::string& saved : source_.saved) {
    EXPECT_NE(saved, "new-1");
  }
}

TEST_F(CreateSpaceTest,
       TheInvokingWindowSwitchesToItAndTheOtherOnlyGetsTheItem) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);  // Also default.
  controller_.OnShellPageReady(a);
  controller_.OnShellPageReady(b);
  const size_t before_b = Count(b, "\"spaces\"");
  Create(a, CreateJson("C"));
  EXPECT_EQ(CurrentPostedTo(a), "new-1");
  // b: one more spaces slice, with the item, its current unchanged.
  EXPECT_EQ(Count(b, "\"spaces\""), before_b + 1);
  EXPECT_NE(LastPostWith(b, "\"spaces\"").find("\"id\":\"new-1\""),
            std::string::npos);
  EXPECT_EQ(CurrentPostedTo(b), "default-space");
  // a asked for a Browser of the new Space (a first visit), b did not.
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
}

TEST_F(CreateSpaceTest, TheChoiceOfTheNewSpaceIsSavedAsTheLastOne) {
  const ShellId shell = Start();
  Create(shell, CreateJson("D"));
  ASSERT_FALSE(source_.saved.empty());
  EXPECT_EQ(source_.saved.back(), "new-1");  // The next start shows it.
}

TEST_F(CreateSpaceTest, AnEmptyNameBecomesSpaceNWithNTheCountPlusOne) {
  const ShellId shell = Start();
  Create(shell, CreateJson(""));
  ASSERT_EQ(source_.created.size(), 1u);
  EXPECT_EQ(source_.created[0].first.name, "Space 4");
}

TEST_F(CreateSpaceTest, TheNameIsTrimmedAndWhitespaceOnlyCountsAsEmpty) {
  const ShellId shell = Start();
  Create(shell, CreateJson("  \\t Hello world \\n"));
  Create(shell, CreateJson("   "));
  ASSERT_EQ(source_.created.size(), 2u);
  EXPECT_EQ(source_.created[0].first.name, "Hello world");
  EXPECT_EQ(source_.created[1].first.name, "Space 5");
}

TEST_F(CreateSpaceTest, NeitherDuplicateNorLongNamesAreRefused) {
  const ShellId shell = Start();
  Create(shell, CreateJson("Name s2"));
  Create(shell, CreateJson(std::string(5000, 'x')));
  EXPECT_EQ(source_.created.size(), 2u);
  EXPECT_EQ(source_.created[1].first.name.size(), 5000u);
}

TEST_F(CreateSpaceTest, ARefusingStoreChangesNothingAndTheFormIsTold) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  source_.create_fails = true;
  const std::string before = LastPostWith(shell, "\"items\"");
  testing::internal::CaptureStderr();
  Create(shell, CreateJson("E"));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("create Space"),
            std::string::npos);  // Visible in the log.
  EXPECT_EQ(source_.spaces.size(), 3u);
  EXPECT_EQ(LastPostWith(shell, "\"items\""), before);  // No list resent.
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
  EXPECT_TRUE(source_.saved.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(Member(LastPostWith(shell, "space_create_result"), "ok"), "false");
}

// The window's Space is gone from the list (another window's create reloaded
// a list the store had shortened): the profile comes from the form, so the
// Space is still made, after a Space the list no longer has (the store then
// appends it, Mac afterSpaceId).
TEST_F(CreateSpaceTest, ASourceSpaceThatIsNotInTheListStillMakesTheSpace) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);  // Also default.
  controller_.OnShellPageReady(a);
  controller_.OnShellPageReady(b);
  source_.spaces.erase(source_.spaces.begin());  // default-space is gone.
  Create(a, CreateJson("C"));                    // Reloads the list.
  ASSERT_EQ(source_.created.size(), 1u);
  Create(b, CreateJson("D"));
  ASSERT_EQ(source_.created.size(), 2u);
  EXPECT_EQ(source_.created[1].second, "default-space");
  EXPECT_EQ(Member(LastPostWith(b, "space_create_result"), "ok"), "true");
}

// Guard (never red): a create message of a shell the controller does not know,
// or one that has closed, is dropped by OnShellPageMessage before the create
// runs; the page of such a shell is gone, so there is nobody to answer.
TEST_F(CreateSpaceTest, AMessageFromAShellThatIsNotThereMakesNothing) {
  const ShellId a = Start();
  const size_t posts = host_.posts.size();
  Create(a + 1000, CreateJson("X"));
  EXPECT_TRUE(source_.created.empty());
  EXPECT_EQ(host_.posts.size(), posts);
}

TEST_F(CreateSpaceTest, ABadThemeOrColourIsRefusedBeforeTheStore) {
  const ShellId shell = Start();
  testing::internal::CaptureStderr();
  Create(shell, CreateJson("F", "phi:phi-icon-mail", "no-such-theme"));
  Create(shell, CreateJson("G", "phi:phi-icon-mail", "mint", "red"));
  Create(shell, CreateJson("H", "phi:phi-icon-mail", "mint", "#12345"));
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(source_.created.empty());
  EXPECT_EQ(Count(shell, "\"ok\":false"), 3u);
}

// The icon of a new Space: a Phi icon or an emoji of the catalog, a skin
// variant included, as the change of an icon (IsSpaceIconValue). Mac's
// create path stores the value as given (SpaceManager.swift:5936-5953), but
// its form can only send one of those (IconPicker.swift:180-185, :696-702);
// anything else is made with the default icon (IconPickerSelection.swift:
// 12-17, defaultPhiIconId), the Space still made.
TEST_F(CreateSpaceTest, ACatalogEmojiIsStoredAsTheNewSpaceIcon) {
  const ShellId shell = Start();
  Create(shell, CreateJson("A", "emoji:1F680"));
  Create(shell, CreateJson("B", "emoji:1F44D-1F3FB"));
  ASSERT_EQ(source_.created.size(), 2u);
  EXPECT_EQ(source_.created[0].first.icon, "emoji:1F680");
  EXPECT_EQ(source_.created[1].first.icon, "emoji:1F44D-1F3FB");
}

TEST_F(CreateSpaceTest, AnIconValueThatIsNoneMakesTheSpaceWithTheDefaultIcon) {
  const ShellId shell = Start();
  Create(shell, CreateJson("A", "emoji:41"));            // Not in the catalog.
  Create(shell, CreateJson("B", "emoji:1f680"));         // Not its spelling.
  Create(shell, CreateJson("C", "rocket"));              // No kind.
  Create(shell, CreateJson("D", ""));                    // Empty.
  Create(shell, CreateJson("E", "phi:phi-icon-Mail!"));  // Not a Phi id.
  ASSERT_EQ(source_.created.size(), 5u);
  for (const auto& made : source_.created) {
    EXPECT_EQ(made.first.icon, "phi:phi-icon-view-grid-add") << made.first.name;
  }
  EXPECT_EQ(Count(shell, "\"ok\":true"), 5u);
}

TEST_F(CreateSpaceTest, TheSettingsCreateTakesTheSameIcons) {
  const ShellId shell = Start();
  ASSERT_NE(shell, 0);
  EXPECT_TRUE(controller_.CreateSpaceForSettings("A", "Default", "emoji:1F680",
                                                 "mint", "#8AE25A"));
  EXPECT_TRUE(controller_.CreateSpaceForSettings("B", "Default", "emoji:41",
                                                 "mint", "#8AE25A"));
  ASSERT_EQ(source_.created.size(), 2u);
  EXPECT_EQ(source_.created[0].first.icon, "emoji:1F680");
  EXPECT_EQ(source_.created[1].first.icon, "phi:phi-icon-view-grid-add");
}

// The settings window's creation is the strip's, started
// from the Phi window used last.
TEST_F(CreateSpaceTest, TheSettingsCreateMakesTheSpaceInTheWindowUsedLast) {
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(a);
  controller_.OnShellPageReady(b);
  controller_.OnShellActivated(a);
  controller_.OnShellActivated(b);  // b was used last.
  EXPECT_TRUE(controller_.CreateSpaceForSettings(
      " Made ", "Work", "phi:phi-icon-mail", "mint", "#8AE25A"));
  host_.RunTasks();
  ASSERT_EQ(source_.created.size(), 1u);
  const SpaceInfo& made = source_.created[0].first;
  EXPECT_EQ(made.name, "Made");
  EXPECT_EQ(made.icon, "phi:phi-icon-mail");
  EXPECT_EQ(made.theme, "mint");
  EXPECT_EQ(made.color, "#8AE25A");
  EXPECT_EQ(made.profile_id, "Work");
  // After the Space b showed; only b goes to it.
  EXPECT_EQ(source_.created[0].second, "default-space");
  EXPECT_EQ(CurrentPostedTo(b), "new-1");
  EXPECT_EQ(CurrentPostedTo(a), "default-space");
  // The strip's windows list it.
  EXPECT_NE(LastPostWith(a, "\"items\"").find("\"id\":\"new-1\""),
            std::string::npos);
}

TEST_F(CreateSpaceTest, TheSettingsCreateNamesAnEmptyNameSpaceN) {
  Start();
  EXPECT_TRUE(controller_.CreateSpaceForSettings(
      "  ", "Default", "phi:phi-icon-mail", "mint", "#8AE25A"));
  ASSERT_EQ(source_.created.size(), 1u);
  EXPECT_EQ(source_.created[0].first.name, "Space 4");
}

TEST_F(CreateSpaceTest, TheSettingsCreateRefusesWhatTheStripRefuses) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  testing::internal::CaptureStderr();
  EXPECT_FALSE(controller_.CreateSpaceForSettings(
      "A", "Default", "phi:phi-icon-mail", "no-such-theme", "#8AE25A"));
  EXPECT_FALSE(controller_.CreateSpaceForSettings(
      "B", "Default", "phi:phi-icon-mail", "mint", "red"));
  EXPECT_FALSE(controller_.CreateSpaceForSettings(
      "C", "No Such Profile", "phi:phi-icon-mail", "mint", "#8AE25A"));
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(source_.created.empty());
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
}

TEST_F(CreateSpaceTest, TheSettingsCreateTakesBackASpaceTheWindowCannotShow) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  instances_.next_token_fails = true;
  testing::internal::CaptureStderr();
  EXPECT_FALSE(controller_.CreateSpaceForSettings(
      "A", "Work", "phi:phi-icon-mail", "mint", "#8AE25A"));
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(source_.spaces.size(), 3u);
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.deletions[0], "new-1|");
  EXPECT_EQ(CurrentPostedTo(shell), "default-space");
}

TEST_F(CreateSpaceTest, TheSettingsCreateWithNoPhiWindowIsRefused) {
  // Spaces are on, but no window was ever opened.
  testing::internal::CaptureStderr();
  EXPECT_FALSE(controller_.CreateSpaceForSettings(
      "A", "Default", "phi:phi-icon-mail", "mint", "#8AE25A"));
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(source_.created.empty());
}

TEST_F(CreateSpaceTest, WithoutSpacesNothingHappens) {
  FakeShellHost host;
  LinuxShellController plain(&host, &NoResource, 10, 5);
  plain.OnProfileLoaded();
  ASSERT_FALSE(host.shows.empty());
  plain.OnShellPageMessage(host.shows[0], CreateJson("I").c_str());
  EXPECT_TRUE(source_.created.empty());
  ASSERT_FALSE(host.posts.empty());
  EXPECT_EQ(Member(host.posts.back().json, "ok"), "false");
  host.RunTasks();
}

}  // namespace
}  // namespace phi_client
