// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Settings window's default-browser card: the state is read
// with `xdg-settings check default-web-browser <CHROME_DESKTOP>` off the UI
// thread, and only a yes is "the default".

#include "client/default_browser.h"

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// A runner that records what it is asked to run and answers what the test
// says; and an "other thread" that only runs when the test says so.
class DefaultBrowserTest : public testing::Test {
 protected:
  std::unique_ptr<DefaultBrowser> Make(std::string desktop) {
    auto browser = std::make_unique<DefaultBrowser>(
        std::move(desktop),
        [this](const std::vector<ProgramArgs>& commands) {
          runs_.push_back(commands);
          return answer_;
        },
        [this](std::function<void()> work, std::function<void()> done) {
          queued_.emplace_back(std::move(work), std::move(done));
        });
    browser->SetOnChanged([this] { ++changes_; });
    return browser;
  }

  // Runs the queued work and then its answer, as the worker and the UI
  // thread would.
  void Finish() {
    while (!queued_.empty()) {
      auto [work, done] = std::move(queued_.front());
      queued_.erase(queued_.begin());
      work();
      done();
    }
  }

  std::optional<std::string> answer_ = "no\n";
  std::vector<std::vector<ProgramArgs>> runs_;
  std::vector<std::pair<std::function<void()>, std::function<void()>>> queued_;
  int changes_ = 0;
};

TEST_F(DefaultBrowserTest, NothingIsKnownBeforeTheFirstRead) {
  auto browser = Make("phi-browser.desktop");
  EXPECT_EQ(DefaultBrowserState::kUnknown, browser->state());
  EXPECT_TRUE(runs_.empty());
}

TEST_F(DefaultBrowserTest, TheCheckAsksXdgSettingsAboutTheDesktopFile) {
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  EXPECT_TRUE(runs_.empty()) << "not on the calling thread";
  Finish();
  EXPECT_EQ((std::vector<std::vector<ProgramArgs>>{
                {{"xdg-settings", "check", "default-web-browser",
                  "phi-browser.desktop"}}}),
            runs_);
}

TEST_F(DefaultBrowserTest, YesIsTheDefault) {
  answer_ = "yes\n";
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  Finish();
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
  EXPECT_EQ(1, changes_);
}

TEST_F(DefaultBrowserTest, NoIsNotTheDefault) {
  answer_ = "no\n";
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  Finish();
  EXPECT_EQ(DefaultBrowserState::kNotDefault, browser->state());
  EXPECT_EQ(1, changes_);
}

// Choice: any other answer,
// or no answer (xdg-settings missing or failing), is shown as not the
// default, and the button stays usable.
TEST_F(DefaultBrowserTest, AnyOtherAnswerIsNotTheDefault) {
  for (const std::optional<std::string>& answer :
       {std::optional<std::string>(), std::optional<std::string>(""),
        std::optional<std::string>("yes, maybe\n"),
        std::optional<std::string>("YES\n")}) {
    answer_ = answer;
    auto browser = Make("phi-browser.desktop");
    browser->Check();
    Finish();
    EXPECT_EQ(DefaultBrowserState::kNotDefault, browser->state())
        << answer.value_or("<none>");
  }
}

TEST_F(DefaultBrowserTest, WhitespaceAroundYesDoesNotMatter) {
  answer_ = "  yes \n";
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  Finish();
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
}

// Choice: no CHROME_DESKTOP (a start from a build directory)
// cannot be set, and nothing is run.
TEST_F(DefaultBrowserTest, WithoutADesktopFileNothingRunsAndItCannotBeSet) {
  auto browser = Make("");
  browser->Check();
  Finish();
  EXPECT_TRUE(runs_.empty());
  EXPECT_EQ(DefaultBrowserState::kCannotSet, browser->state());
  EXPECT_EQ(1, changes_);
}

TEST_F(DefaultBrowserTest, TheSameAnswerAgainChangesNothing) {
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  Finish();
  browser->Check();
  Finish();
  EXPECT_EQ(2u, runs_.size());
  EXPECT_EQ(1, changes_);
  answer_ = "yes\n";
  browser->Check();
  Finish();
  EXPECT_EQ(2, changes_);
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
}

// A read asked for while one runs may have begun before what it is about:
// one more read follows the running one, however many were asked for.
TEST_F(DefaultBrowserTest, ReadsAskedForDuringAReadMakeOneMore) {
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  browser->Check();
  browser->Check();
  ASSERT_EQ(1u, queued_.size());
  answer_ = "yes\n";
  Finish();
  EXPECT_EQ(2u, runs_.size());
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
}

TEST_F(DefaultBrowserTest, AnAnswerAfterTheCardIsGoneDoesNothing) {
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  browser.reset();
  Finish();
  EXPECT_EQ(1u, runs_.size());
  EXPECT_EQ(0, changes_);
}

// "Set as default" (as Mac's setAsDefault: set, then
// checkDefaultBrowser, AccountSettingViewController.swift:405-408): the set
// and the check, in that order, on one worker; the card follows the check.
TEST_F(DefaultBrowserTest, SetRunsTheSetAndThenTheCheckOnOneWorker) {
  answer_ = "yes\n";
  auto browser = Make("phi-browser.desktop");
  browser->Set();
  EXPECT_TRUE(runs_.empty()) << "not on the calling thread";
  ASSERT_EQ(1u, queued_.size());
  Finish();
  EXPECT_EQ((std::vector<std::vector<ProgramArgs>>{
                {{"xdg-settings", "set", "default-web-browser",
                  "phi-browser.desktop"},
                 {"xdg-settings", "check", "default-web-browser",
                  "phi-browser.desktop"}}}),
            runs_);
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
  EXPECT_EQ(1, changes_);
}

// Choice: a set that fails or an xdg-settings that is missing
// leaves the card at "not the default", with no error.
TEST_F(DefaultBrowserTest, ASetThatCameToNothingIsNotTheDefault) {
  for (const std::optional<std::string>& answer :
       {std::optional<std::string>(), std::optional<std::string>("no\n")}) {
    answer_ = answer;
    auto browser = Make("phi-browser.desktop");
    browser->Set();
    Finish();
    EXPECT_EQ(DefaultBrowserState::kNotDefault, browser->state());
  }
}

TEST_F(DefaultBrowserTest, WithoutADesktopFileSetRunsNothing) {
  auto browser = Make("");
  browser->Set();
  Finish();
  EXPECT_TRUE(runs_.empty());
  EXPECT_EQ(DefaultBrowserState::kCannotSet, browser->state());
}

// A press during a read is not lost: the set and its check follow the read.
TEST_F(DefaultBrowserTest, ASetAskedForDuringAReadFollowsIt) {
  auto browser = Make("phi-browser.desktop");
  browser->Check();
  browser->Set();
  ASSERT_EQ(1u, queued_.size());
  answer_ = "yes\n";
  Finish();
  ASSERT_EQ(2u, runs_.size());
  EXPECT_EQ(2u, runs_[1].size());
  EXPECT_EQ("set", runs_[1][0][1]);
  EXPECT_EQ(DefaultBrowserState::kDefault, browser->state());
}

// The real runner: programs from PATH, one after the other, the standard
// output of the last.
TEST(SpawnCommandsTest, GivesTheStandardOutputOfTheProgram) {
  EXPECT_EQ(std::optional<std::string>("yes\n"),
            SpawnCommands()({{"sh", "-c", "echo yes"}}));
}

TEST(SpawnCommandsTest, AProgramThatIsNotThereGivesNothing) {
  EXPECT_EQ(std::nullopt,
            SpawnCommands()({{"phi-no-such-program-for-the-test"}}));
}

TEST(SpawnCommandsTest, AProgramThatFailsGivesNothing) {
  EXPECT_EQ(std::nullopt, SpawnCommands()({{"sh", "-c", "echo no; exit 2"}}));
}

TEST(SpawnCommandsTest, ArgumentsAreNotShellText) {
  EXPECT_EQ(std::optional<std::string>("a b;echo x\n"),
            SpawnCommands()({{"sh", "-c", "echo \"$0\"", "a b;echo x"}}));
}

// What a "set, then check" would need: the second starts after the first
// has ended.
TEST(SpawnCommandsTest, CommandsRunInOrderAndTheLastAnswers) {
  const fs::path dir = fs::path(testing::TempDir()) /
                       ("default_browser_" + std::to_string(getpid()));
  fs::create_directories(dir);
  const std::string file = (dir / "mark").string();
  EXPECT_EQ(
      std::optional<std::string>("first\n"),
      SpawnCommands()({{"sh", "-c", "sleep 0.2; echo first > \"$0\"", file},
                       {"cat", file}}));
  fs::remove_all(dir);
}

// As Mac's setAsDefault, which checks whatever came of the set
// (AccountSettingViewController.swift:405-408): a failing first command does
// not stop the next, and only the last one's end decides the answer.
TEST(SpawnCommandsTest, AFailingFirstCommandStillRunsTheNext) {
  EXPECT_EQ(std::optional<std::string>("yes\n"),
            SpawnCommands()({{"sh", "-c", "exit 1"}, {"echo", "yes"}}));
  EXPECT_EQ(
      std::optional<std::string>("yes\n"),
      SpawnCommands()({{"phi-no-such-program-for-the-test"}, {"echo", "yes"}}));
  EXPECT_EQ(std::nullopt,
            SpawnCommands()({{"echo", "yes"}, {"sh", "-c", "exit 1"}}));
}

}  // namespace
}  // namespace phi_client
