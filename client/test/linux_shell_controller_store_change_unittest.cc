// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A store that changed under the shell:
// the source tells its observer which parts changed, and the controller
// shows them again through the paths it already has: the Space list, the
// sidebar's pinned and bookmark sections, the routing table. A source the
// controller no longer uses is no longer observed.

#include <cstddef>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class StoreChangeTest : public testing::Test {
 protected:
  StoreChangeTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space")};
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&tabs_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The store is set, the shell opens and Browser 100 arrives in the
  // default Space.
  void Start() {
    controller_.SetSpaces(&source_, &instances_);
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
  }
  // How many posts to the shell's page hold `needle`.
  size_t PostsWith(const std::string& needle) const {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell_ && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  void Changed(const StoreChange& change) {
    source_.FireStoreChanged(change);
    host_.RunTasks();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// A Linux choice: a Space the store gained is in the strip once the source
// says the Spaces changed; nothing is written.
TEST_F(StoreChangeTest, ChangedSpacesAreShownAgain) {
  Start();
  ASSERT_NE(shell_, 0u);
  source_.spaces.push_back(Space("s-from-the-store"));
  EXPECT_EQ(PostsWith("s-from-the-store"), 0u);
  StoreChange change;
  change.spaces = true;
  Changed(change);
  EXPECT_GT(PostsWith("s-from-the-store"), 0u);
  EXPECT_TRUE(source_.created.empty());
}

// A Linux choice: the pinned section reads the store on every paint
// (PinnedActions::View); a pins change repaints it.
TEST_F(StoreChangeTest, ChangedPinsAreShownAgain) {
  Start();
  PinRecord pin;
  pin.guid = "P1";
  pin.url = "http://localhost:8123/pinned-from-the-store";
  pin.title = "pinned-from-the-store";
  source_.pins.records = {pin};
  EXPECT_EQ(PostsWith("pinned-from-the-store"), 0u);
  StoreChange change;
  change.pins = true;
  Changed(change);
  EXPECT_GT(PostsWith("pinned-from-the-store"), 0u);
}

// A Linux choice: the same for the bookmark section.
TEST_F(StoreChangeTest, ChangedBookmarksAreShownAgain) {
  Start();
  BookmarkNode node;
  node.guid = "B1";
  node.title = "bookmark-from-the-store";
  node.url = "http://localhost:8123/b";
  source_.bookmarks.trees["default-space"] = {node};
  EXPECT_EQ(PostsWith("bookmark-from-the-store"), 0u);
  StoreChange change;
  change.bookmarks = true;
  Changed(change);
  EXPECT_GT(PostsWith("bookmark-from-the-store"), 0u);
}

// A Linux choice: changed rules reach the framework's routing table.
TEST_F(StoreChangeTest, ChangedRulesArePushedToTheFramework) {
  Start();
  const size_t pushes = instances_.routing_tables.size();
  UrlRule rule;
  rule.id = "r1";
  rule.space_id = "default-space";
  rule.host = "rule-from-the-store.localhost";
  source_.url_rules.rules = {rule};
  StoreChange change;
  change.rules = true;
  Changed(change);
  ASSERT_EQ(instances_.routing_tables.size(), pushes + 1);
  EXPECT_NE(
      instances_.routing_tables.back().find("rule-from-the-store.localhost"),
      std::string::npos)
      << instances_.routing_tables.back();
}

// A change that names nothing repaints and pushes nothing.
TEST_F(StoreChangeTest, AChangeOfNothingDoesNothing) {
  Start();
  const size_t posts = host_.posts.size();
  const size_t pushes = instances_.routing_tables.size();
  const int loads = source_.loads;
  Changed(StoreChange());
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_EQ(instances_.routing_tables.size(), pushes);
  EXPECT_EQ(source_.loads, loads);
}

// Hazard: the controller observes the source it is given and
// never calls the one it replaced (its owner may have destroyed it; the
// owner stops its notices, ClientDelegate::OpenDataAccount). A notice that
// still comes from the replaced one only re-reads the current source.
TEST_F(StoreChangeTest, AReplacedSourceIsNeverReadAgain) {
  Start();
  EXPECT_NE(source_.observer, nullptr);
  FakeSpaceSource next;
  next.spaces = {Space("default-space")};
  controller_.SetSpaces(&next, &instances_);
  EXPECT_NE(next.observer, nullptr);
  const int old_loads = source_.loads;
  const int loads = next.loads;
  StoreChange change;
  change.spaces = true;
  source_.FireStoreChanged(change);
  host_.RunTasks();
  EXPECT_EQ(source_.loads, old_loads);
  EXPECT_GT(next.loads, loads);
}

}  // namespace
}  // namespace phi_client
