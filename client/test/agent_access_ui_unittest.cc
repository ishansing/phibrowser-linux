// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Agent access request": the expected texts are
// Windows' (phi_control_dispatcher.cc:405-419, :347-350, :427-433), without
// the part about the user's own Spaces, which belongs to a switch Linux does
// not have.

#include "client/agent_access_ui.h"

#include <sys/types.h>

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_access_host.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr phi_framework::ShellId kShell = 5;

std::string Button(uint32_t id, const std::string& button) {
  return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
         ",\"button\":\"" + button + "\"}";
}
std::string Dismiss(uint32_t id, const std::string& reason) {
  return "{\"v\":1,\"type\":\"dismiss\",\"id\":" + std::to_string(id) +
         ",\"reason\":\"" + reason + "\"}";
}

// Windows' question for `who`, as the dialog must carry it.
DialogSpec Expected(const std::string& who) {
  DialogSpec dialog;
  dialog.title = "Agent access request";
  dialog.body =
      "A program wants to connect to Phi as an agent:\n" + who +
      "\n\nAllowing turns on \xE2\x80\x9C"
      "Allow agents to control "
      "Phi (CDP)\xE2\x80\x9D in Settings \xE2\x96\xB8 Developer. Any program "
      "running as you that can read Phi\xE2\x80\x99s profile folder may then "
      "open its own agent Spaces and drive them. Phi cannot tell such "
      "programs apart, so this stays on for every one of them until you "
      "turn it off.";
  DialogButton allow;
  allow.id = "allow";
  allow.label = "Allow";
  DialogButton deny;
  deny.id = "deny";
  deny.label = "Deny";
  deny.is_default = true;
  dialog.buttons = {allow, deny};
  return dialog;
}

AgentAccessRequest Request(uint64_t id,
                           const std::string& program = "/usr/bin/node",
                           pid_t pid = 42) {
  AgentAccessRequest request;
  request.id = id;
  request.pid = pid;
  request.program = program;
  return request;
}

class AgentAccessUiTest : public testing::Test {
 protected:
  AgentAccessUiTest() : host_(&port_), access_(host_) {
    host_.agent_host_shell = kShell;
    host_.Overlay().OnOverlayReady(kShell);
    access_.SetTurnOn([this] {
      events_.push_back("turn on");
      ++turned_on_;
    });
  }

  AgentAccessHost::Reply Recorder(const std::string& name) {
    return [this, name](AgentAccessAnswer answer) {
      events_.push_back(name + " " +
                        (answer == AgentAccessAnswer::kAllowed  ? "allowed"
                         : answer == AgentAccessAnswer::kDenied ? "denied"
                                                                : "refused"));
    };
  }
  // The id of the dialog the last post opened; 0 when none was posted.
  uint32_t OpenDialogId() {
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      const std::string& json = post.json;
      if (json.find("\"kind\":\"dialog\"") != std::string::npos) {
        id = OverlayId(json);
      }
    }
    return id;
  }
  int DialogPosts() {
    int count = 0;
    for (const auto& post : port_.posts) {
      count +=
          post.json.find("\"kind\":\"dialog\"") != std::string::npos ? 1 : 0;
    }
    return count;
  }

  // Before access_: its destructor answers who still waits.
  std::vector<std::string> events_;
  int turned_on_ = 0;
  FakeOverlayPort port_;
  FakeFeatureHost host_;
  AgentAccessUi access_;
};

TEST_F(AgentAccessUiTest, TheQuestionIsAskedInTheHostWindow) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  ASSERT_TRUE(host_.Overlay().DialogOpen(kShell));
  const uint32_t id = OpenDialogId();
  ASSERT_NE(0u, id);
  EXPECT_EQ(port_.posts.back().json,
            MakeOverlayOpenDialog(id, Expected("/usr/bin/node (pid 42)")));
  EXPECT_TRUE(events_.empty());
}

TEST_F(AgentAccessUiTest, WithNoPhiWindowNobodyIsAsked) {
  host_.agent_host_shell = 0;
  access_.AskAgentAccess(Request(1), Recorder("a"));
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
  EXPECT_EQ(0, DialogPosts());
}

TEST_F(AgentAccessUiTest, WithNothingToTurnTheSwitchOnNobodyIsAsked) {
  access_.SetTurnOn(nullptr);
  access_.AskAgentAccess(Request(1), Recorder("a"));
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
  EXPECT_FALSE(host_.Overlay().DialogOpen(kShell));
}

TEST_F(AgentAccessUiTest, WhenTheDialogCannotOpenNobodyIsAsked) {
  // Another dialog of the window is open: a dialog is modal.
  DialogSpec other;
  other.title = "Delete Space?";
  ASSERT_NE(0u, host_.Overlay().OpenDialog(kShell, other, {}));
  access_.AskAgentAccess(Request(1), Recorder("a"));
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
}

TEST_F(AgentAccessUiTest, AllowTurnsTheSwitchOnAndThenAnswers) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  host_.Overlay().OnOverlayMessage(kShell, Button(OpenDialogId(), "allow"));
  EXPECT_EQ((std::vector<std::string>{"turn on", "a allowed"}), events_);
  EXPECT_FALSE(host_.Overlay().DialogOpen(kShell));
}

TEST_F(AgentAccessUiTest, DenyEnterAndEscapeAreDeny) {
  // Enter presses the default button, Deny: the page sends that button.
  access_.AskAgentAccess(Request(1), Recorder("a"));
  host_.Overlay().OnOverlayMessage(kShell, Button(OpenDialogId(), "deny"));
  access_.AskAgentAccess(Request(2), Recorder("b"));
  host_.Overlay().OnOverlayMessage(kShell, Dismiss(OpenDialogId(), "escape"));
  EXPECT_EQ((std::vector<std::string>{"a denied", "b denied"}), events_);
  EXPECT_EQ(0, turned_on_);
}

TEST_F(AgentAccessUiTest, TheWindowClosingIsDeny) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  host_.Overlay().OnShellGone(kShell);
  EXPECT_EQ(std::vector<std::string>{"a denied"}, events_);
}

TEST_F(AgentAccessUiTest, AReloadedOverlayPageIsNoAnswer) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  host_.Overlay().OnOverlayDismissed(
      kShell, phi_framework::kOverlayDismissedPageReloaded);
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
}

TEST_F(AgentAccessUiTest, GoingAwayAnswersWhoWaits) {
  std::vector<std::string> events;
  {
    AgentAccessUi access(host_);
    access.SetTurnOn([] {});
    access.AskAgentAccess(Request(1), [&](AgentAccessAnswer answer) {
      events.push_back(answer == AgentAccessAnswer::kRefused ? "refused"
                                                             : "other");
    });
  }
  EXPECT_EQ(std::vector<std::string>{"refused"}, events);
}

TEST_F(AgentAccessUiTest, ALaterRequestWaitsForTheSameAnswer) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  access_.AskAgentAccess(Request(2, "/usr/bin/python3", 7), Recorder("b"));
  EXPECT_EQ(1, DialogPosts());
  host_.Overlay().OnOverlayMessage(kShell, Button(OpenDialogId(), "allow"));
  EXPECT_EQ((std::vector<std::string>{"turn on", "a allowed", "b allowed"}),
            events_);
  EXPECT_EQ(1, turned_on_);
}

TEST_F(AgentAccessUiTest, AWithdrawnRequestLeavesTheQuestionToTheOthers) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  access_.AskAgentAccess(Request(2), Recorder("b"));
  access_.WithdrawAgentAccess(1);
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
  EXPECT_TRUE(host_.Overlay().DialogOpen(kShell));
  host_.Overlay().OnOverlayMessage(kShell, Button(OpenDialogId(), "deny"));
  EXPECT_EQ((std::vector<std::string>{"a refused", "b denied"}), events_);
}

TEST_F(AgentAccessUiTest, TheLastWithdrawalClosesTheQuestionUnanswered) {
  access_.AskAgentAccess(Request(1), Recorder("a"));
  const uint32_t id = OpenDialogId();
  access_.WithdrawAgentAccess(1);
  EXPECT_EQ(std::vector<std::string>{"a refused"}, events_);
  EXPECT_FALSE(host_.Overlay().DialogOpen(kShell));
  EXPECT_EQ(port_.posts.back().json, MakeOverlayClose(id));
  // An unknown id changes nothing; the next request asks again.
  access_.WithdrawAgentAccess(9);
  access_.AskAgentAccess(Request(2), Recorder("b"));
  EXPECT_TRUE(host_.Overlay().DialogOpen(kShell));
  EXPECT_EQ(2, DialogPosts());
}

TEST(AgentProgramTextTest, PathAndPid) {
  EXPECT_EQ("/usr/bin/node (pid 42)", AgentProgramText("/usr/bin/node", 42));
  EXPECT_EQ("<unknown program> (pid 9)", AgentProgramText("", 9));
}

TEST(AgentProgramTextTest, ControlCharactersAreShownAsQuestionMarks) {
  EXPECT_EQ("/tmp/a?b?c (pid 1)", AgentProgramText(std::string("/tmp/a\nb\x7f"
                                                               "c"),
                                                   1));
}

TEST(AgentProgramTextTest, ALongPathIsShortenedInTheMiddle) {
  const std::string head(60, 'h');
  const std::string tail(60, 't');
  // 49 characters, an ellipsis, the last 50: 100 in all.
  EXPECT_EQ(
      std::string(49, 'h') + "\xE2\x80\xA6" + std::string(50, 't') + " (pid 3)",
      AgentProgramText(head + tail, 3));
  const std::string exact(100, 'x');
  EXPECT_EQ(exact + " (pid 3)", AgentProgramText(exact, 3));
}

TEST(AgentProgramTextTest, AShortenedPathKeepsWholeCharacters) {
  // 120 two-byte characters (U+00E9): cut between characters, not bytes.
  std::string path;
  for (int i = 0; i < 120; ++i) {
    path += "\xC3\xA9";
  }
  std::string expected;
  for (int i = 0; i < 49; ++i) {
    expected += "\xC3\xA9";
  }
  expected += "\xE2\x80\xA6";
  for (int i = 0; i < 50; ++i) {
    expected += "\xC3\xA9";
  }
  EXPECT_EQ(expected + " (pid 4)", AgentProgramText(path, 4));
}

}  // namespace
}  // namespace phi_client
