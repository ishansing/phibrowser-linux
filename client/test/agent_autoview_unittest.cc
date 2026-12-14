// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The rule of Agent Autoview as a table. Mac
// AgentSpaceManager.swift:1175-1206 and Windows phi_coordinator.cc:6065-6094
// are the same rule; Linux applies it to each host window on its own.

#include "client/agent_autoview.h"

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kW1 = 1;
constexpr ShellId kW2 = 2;

AutoviewTask Task(int number,
                  bool running,
                  ShellId host = kW1,
                  bool user_holds = false,
                  bool has_browser = true) {
  AutoviewTask task;
  task.space_id = "agentspace-" + std::to_string(number);
  task.number = number;
  task.running = running;
  task.user_holds = user_holds;
  task.has_browser = has_browser;
  task.host = host;
  return task;
}

std::string Agent(int number) {
  return "agentspace-" + std::to_string(number);
}

using Switches = std::vector<AutoviewSwitch>;

TEST(AgentAutoviewTest, ThePreferenceIsMacsKeyAndIsOffByDefault) {
  EXPECT_STREQ("PhiAgentSpaceAutoView", kAgentSpaceAutoView.name);
  EXPECT_FALSE(kAgentSpaceAutoView.fallback);
}

TEST(AgentAutoviewTest, OffSwitchesNothing) {
  EXPECT_EQ(Switches(),
            AutoviewSwitches(false, {Task(1, true)}, {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, OneRunningTaskIsShownInItsHost) {
  EXPECT_EQ(Switches({{kW1, Agent(1)}}),
            AutoviewSwitches(true, {Task(1, true)}, {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, OfTwoRunningTheLowerNumberIsShown) {
  // Listed in the other order too: the number decides, not the position.
  EXPECT_EQ(Switches({{kW1, Agent(2)}}),
            AutoviewSwitches(true, {Task(3, true), Task(2, true)},
                             {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, WatchingARunningTaskStays) {
  EXPECT_EQ(Switches(), AutoviewSwitches(true, {Task(1, true), Task(2, true)},
                                         {{kW1, Agent(2)}}));
}

TEST(AgentAutoviewTest, WatchingAnIdleTaskWhileAnotherRunsSwitches) {
  EXPECT_EQ(Switches({{kW1, Agent(2)}}),
            AutoviewSwitches(true, {Task(1, false), Task(2, true)},
                             {{kW1, Agent(1)}}));
}

TEST(AgentAutoviewTest, TheUserHoldingControlOfTheWatchedTaskStays) {
  EXPECT_EQ(Switches(),
            AutoviewSwitches(true, {Task(1, false, kW1, true), Task(2, true)},
                             {{kW1, Agent(1)}}));
}

TEST(AgentAutoviewTest, ATaskTheUserHoldsIsNeverTheOneSurfaced) {
  EXPECT_EQ(Switches({{kW1, Agent(2)}}),
            AutoviewSwitches(true, {Task(1, true, kW1, true), Task(2, true)},
                             {{kW1, "default-space"}}));
  EXPECT_EQ(Switches(), AutoviewSwitches(true, {Task(1, true, kW1, true)},
                                         {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, ATaskWithoutABrowserIsSkipped) {
  EXPECT_EQ(
      Switches({{kW1, Agent(2)}}),
      AutoviewSwitches(true, {Task(1, true, kW1, false, false), Task(2, true)},
                       {{kW1, "default-space"}}));
  EXPECT_EQ(Switches(),
            AutoviewSwitches(true, {Task(1, true, kW1, false, false)},
                             {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, OnlyIdleTasksSwitchNothing) {
  EXPECT_EQ(Switches(), AutoviewSwitches(true, {Task(1, false), Task(2, false)},
                                         {{kW1, "default-space"}}));
}

TEST(AgentAutoviewTest, OnlyTheHostOfATaskSwitches) {
  // The task is hosted in W2: W1, which has the keyboard, is not touched.
  EXPECT_EQ(Switches({{kW2, Agent(1)}}),
            AutoviewSwitches(true, {Task(1, true, kW2)},
                             {{kW1, "default-space"}, {kW2, "default-space"}}));
}

TEST(AgentAutoviewTest, EachHostWindowFollowsItsOwnTasks) {
  EXPECT_EQ(Switches({{kW1, Agent(1)}, {kW2, Agent(2)}}),
            AutoviewSwitches(true, {Task(1, true, kW1), Task(2, true, kW2)},
                             {{kW1, "default-space"}, {kW2, "default-space"}}));
  // A host that watches a running task stays; the other one still switches.
  EXPECT_EQ(Switches({{kW2, Agent(2)}}),
            AutoviewSwitches(true, {Task(1, true, kW1), Task(2, true, kW2)},
                             {{kW1, Agent(1)}, {kW2, "default-space"}}));
}

TEST(AgentAutoviewTest, AWindowNotOnAnAgentSpaceTakesTheLowestOfItsOwn) {
  EXPECT_EQ(
      Switches({{kW2, Agent(3)}}),
      AutoviewSwitches(
          true, {Task(1, true, kW1), Task(3, true, kW2), Task(4, true, kW2)},
          {{kW2, "s2"}}));
}

}  // namespace
}  // namespace phi_client
