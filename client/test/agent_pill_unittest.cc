// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_pill.h"

#include <string>
#include <vector>

#include "client/agent_tasks.h"
#include "client/overlay_content.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The expectations are Mac's table read off AgentSpaceManager.swift:
// 122-248 (adb9b209), without its two "Phi" rows.
TEST(AgentPillTest, AKnownAgentGetsItsProductName) {
  const struct {
    const char* name;
    const char* label;
  } kCases[] = {
      {"claude", "Claude Code"},
      {"Claude Code", "Claude Code"},
      {"/usr/bin/codex", "Codex"},
      {"OpenAI agent", "Codex"},
      {"ChatGPT", "Codex"},
      {"openclaw", "OpenClaw"},
      {"hermes-cli", "Hermes"},
      {"Cursor Agent", "Cursor"},
      {"Grok Bot", "Grok Bot"},
      {"xai-grok-pager", "Grok Build"},
      {"antigravity", "Antigravity"},
      {"gh copilot", "GitHub Copilot"},
      {"opencode", "OpenCode"},
      {"qwen-code", "Qwen Code"},
      {"CodeBuddy", "CodeBuddy"},
      {"pi", "Pi"},
      {"pi.dev", "Pi"},
      {"pi-coding-agent", "Pi"},
      {"dev.pi.agent", "Pi"},
  };
  for (const auto& c : kCases) {
    const AgentDriverLabel label = LabelForAgent(c.name);
    EXPECT_EQ(c.label, label.text) << c.name;
    EXPECT_NE("", label.image) << c.name;
  }
}

// The image of each rule, in Mac's order
// (AgentSpaceManager.swift:123-203, adb9b209); no Phi row.
TEST(AgentPillTest, EveryRuleNamesItsBrandImage) {
  const struct {
    const char* name;
    const char* image;
  } kCases[] = {
      {"Claude Code", "agent-claude"},
      {"codex", "agent-openai"},
      {"openai", "agent-openai"},
      {"ChatGPT", "agent-openai"},
      {"openclaw", "agent-openclaw"},
      {"hermes-cli", "agent-hermes"},
      {"Cursor Agent", "agent-cursor"},
      // "grok bot" before "grok": the first holds the second.
      {"Grok Bot", "agent-grokbot"},
      {"Grok Build", "agent-grok"},
      {"antigravity", "agent-antigravity"},
      {"gh copilot", "agent-copilot"},
      {"OpenCode", "agent-opencode"},
      {"qwen-code", "agent-qwen"},
      {"CodeBuddy", "agent-codebuddy"},
      {"Pi", "agent-pi"},
      {"pi.dev", "agent-pi"},
      {"pi-coding-agent", "agent-pi"},
      {"dev.pi.agent", "agent-pi"},
      {"pi.bundle", "agent-pi"},
      // Not Pi: "pi" is matched as a whole token (:194-201).
      {"api-runner", ""},
      {"raspberry", ""},
      {"verify", ""},
      {"", ""},
      // Mac's Phi rows are left out.
      {"Phi", ""},
      {"phi-agent", ""},
  };
  for (const auto& c : kCases) {
    EXPECT_EQ(c.image, LabelForAgent(c.name).image) << '"' << c.name << '"';
  }
}

// Mac PILL :572-582: the pill's mark is the agent's image, the
// terminal one for a name without one.
TEST(AgentPillTest, ThePillsMarkIsTheImageElseTheTerminal) {
  AgentTask task;
  task.agent_name = "claude-code";
  EXPECT_EQ("agent-claude", PillForTask(task).mark);
  task.agent_name = "verify";
  EXPECT_EQ("terminal", PillForTask(task).mark);
}

// Mac friendlyName (:241-248): trimmed, the last dotted part, "Code agent"
// for none; the terminal mark. "Phi" and "phi-agent" earn no label of
// Phi's own on Linux: their friendly name.
TEST(AgentPillTest, AnyOtherNameIsItsFriendlyNameAndTheTerminalMark) {
  const struct {
    const char* name;
    const char* label;
  } kCases[] = {
      {"", "Code agent"},
      {"   ", "Code agent"},
      {"Unknown process", "Code agent"},
      {"  my-bot  ", "my-bot"},
      {"com.example.robot", "robot"},
      {"robot.", "robot"},
      {"Phi", "Phi"},
      {"phi-agent.bundle", "bundle"},
      {"api-runner", "api-runner"},
  };
  for (const auto& c : kCases) {
    const AgentDriverLabel label = LabelForAgent(c.name);
    EXPECT_EQ(c.label, label.text) << '"' << c.name << '"';
    EXPECT_EQ("", label.image) << c.name;
  }
}

AgentTask Task() {
  AgentTask task;
  task.task_id = "t1";
  task.agent_name = "claude";
  task.status = "running";
  return task;
}

// Mac AgentSpaceOverlayView.update (PILL :569-619): the caption and the
// buttons by who holds control.
TEST(AgentPillTest, TheCaptionFollowsWhoHoldsControl) {
  AgentTask task = Task();
  AgentPillSpec pill = PillForTask(task);
  EXPECT_EQ("Claude Code", pill.name);
  EXPECT_EQ("agent-claude", pill.mark);
  EXPECT_EQ("Agent is working\xE2\x80\xA6", pill.caption);
  EXPECT_FALSE(pill.error);
  EXPECT_FALSE(pill.user);
  task.ownership = AgentOwnership::kUser;
  pill = PillForTask(task);
  EXPECT_EQ("Agent paused", pill.caption);
  EXPECT_TRUE(pill.user);
  task.caption = "Reading the docs";
  EXPECT_EQ("Reading the docs", PillForTask(task).caption);
  task.ownership = AgentOwnership::kAgent;
  EXPECT_EQ("Reading the docs", PillForTask(task).caption);
}

// PILL :590-596: a failed task says its message in red, whatever caption.
TEST(AgentPillTest, AFailedTaskShowsItsMessage) {
  AgentTask task = Task();
  task.caption = "Reading the docs";
  task.status = "failed";
  task.error_message = "no network";
  const AgentPillSpec pill = PillForTask(task);
  EXPECT_EQ("\xE2\x9A\xA0\xEF\xB8\x8E no network", pill.caption);
  EXPECT_TRUE(pill.error);
}

// PILL :625-632 (setCaption): one line, whitespace runs collapsed, at most
// 240 characters and an ellipsis.
TEST(AgentPillTest, TheCaptionIsOneLineOfAtMost240Characters) {
  AgentTask task = Task();
  task.caption = "  two\n\nlines\t here ";
  EXPECT_EQ("two lines here", PillForTask(task).caption);
  task.caption = std::string(300, 'a');
  EXPECT_EQ(std::string(240, 'a') + "\xE2\x80\xA6", PillForTask(task).caption);
  // Counted in characters, not bytes: 250 e-acutes.
  task.caption.clear();
  for (int i = 0; i < 250; ++i) {
    task.caption += "\xC3\xA9";
  }
  const std::string capped = PillForTask(task).caption;
  EXPECT_EQ(240u * 2 + 3, capped.size());
}

// --- The pill over a user's tab ------------------------------------------

// Mac WebContentViewController.swift:4227-4230 (f616b194): while the agent
// drives the tab, its caption with Take control (ownership .agent).
TEST(AgentPillTest, ADrivenUserTabOffersTakeControl) {
  const AgentPillSpec pill = PillForUserTab(/*driving=*/true, "claude");
  EXPECT_EQ(pill.caption, "An agent is using this tab\xE2\x80\xA6");
  EXPECT_FALSE(pill.user);
  EXPECT_FALSE(pill.error);
  EXPECT_EQ(pill.name, "Claude Code");
  EXPECT_EQ(pill.mark, "agent-claude");
}

// Mac :4230: the user holds it, the agent waits (ownership .user: Hand back
// and Finish).
TEST(AgentPillTest, AHeldUserTabOffersHandBackAndFinish) {
  const AgentPillSpec pill = PillForUserTab(/*driving=*/false, "");
  EXPECT_EQ(pill.caption,
            "You have this tab \xE2\x80\x94 the agent is waiting");
  EXPECT_TRUE(pill.user);
}

// Mac :4234-4236 with no name: the badge's generic name and the terminal
// mark (LabelForAgent's fallback, AgentSpaceManager.swift:122-248).
TEST(AgentPillTest, AUserTabWithNoAgentNameIsGeneric) {
  const AgentPillSpec pill = PillForUserTab(/*driving=*/true, "");
  EXPECT_EQ(pill.name, "Code agent");
  EXPECT_EQ(pill.mark, "terminal");
}

// Mac REG:423-428 (soleRecentDriverName): one name, else none.
TEST(AgentPillTest, OnlyASoleAgentNameNamesTheUserTab) {
  EXPECT_EQ(SoleAgentName({}), "");
  EXPECT_EQ(SoleAgentName({"claude"}), "claude");
  EXPECT_EQ(SoleAgentName({"claude", "claude"}), "claude");
  EXPECT_EQ(SoleAgentName({"", "codex", ""}), "codex");
  EXPECT_EQ(SoleAgentName({"claude", "codex"}), "");
}

}  // namespace
}  // namespace phi_client
