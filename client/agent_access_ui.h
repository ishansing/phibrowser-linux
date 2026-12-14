// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_ACCESS_UI_H_
#define CLIENT_AGENT_ACCESS_UI_H_

#include <sys/types.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_access_host.h"

namespace phi_client {

class ShellFeatureHost;
struct OverlayResult;

// The program line of the question: "<path> (pid N)", the path
// "<unknown program>" when unknown, control characters as '?', and a long
// one shortened in the middle (Windows phi_control_dispatcher.cc:347-350).
std::string AgentProgramText(const std::string& program, pid_t pid);

// "Agent access request" (Windows
// AuthorizeAgentPeerOnUi, phi_control_dispatcher.cc:335-441): the question
// asked in the normal Phi window used last when an agent connects while
// "Allow agents to control Phi" is off. One question at a time: requests
// that come while it is open wait for the same answer. Allow turns the
// switch on (through `turn_on`) and then answers; Deny is the default, and
// Enter, Escape and the window closing are Deny too. No Phi window, or no
// way to open the dialog: refused without a question. The question closes,
// unanswered, when the last request it waits for is withdrawn.
//
// UI thread only.
class AgentAccessUi : public AgentAccessHost {
 public:
  explicit AgentAccessUi(ShellFeatureHost& host);
  ~AgentAccessUi() override;
  AgentAccessUi(const AgentAccessUi&) = delete;
  AgentAccessUi& operator=(const AgentAccessUi&) = delete;

  // What Allow does before it answers: Developer mode on if it is off, then
  // the switch, both persisted (Mac openAccessGates,
  // AgentCDPListener.swift:928-940; Windows phi_control_dispatcher.cc:435).
  // Null: nothing can turn it on, so nobody is asked.
  void SetTurnOn(std::function<void()> turn_on);

  // AgentAccessHost:
  void AskAgentAccess(const AgentAccessRequest& request, Reply reply) override;
  void WithdrawAgentAccess(uint64_t id) override;

 private:
  void OnAnswer(uint32_t dialog, const OverlayResult& result);
  // Answers every waiting request with `answer` and forgets the question.
  void AnswerAll(AgentAccessAnswer answer);

  ShellFeatureHost& host_;
  std::function<void()> turn_on_;
  // The open question: where, which dialog, who waits.
  phi_framework::ShellId shell_ = 0;
  uint32_t dialog_ = 0;
  std::map<uint64_t, Reply> waiting_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_ACCESS_UI_H_
