// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_PILL_H_
#define CLIENT_AGENT_PILL_H_

#include <string>
#include <string_view>
#include <vector>

#include "client/agent_tasks.h"
#include "client/overlay_content.h"

namespace phi_client {

// What the pill calls the agent driving a task: Mac's
// AgentDriverBadge label (AgentSpaceManager.swift:122-248) as text, without
// its two "Phi" rows: Linux has no first-party agent and checks no
// signature, so a name an agent gives itself earns no label of Phi's own
// (Linux-differs). `image`: the brand image of an
// agent the table names (Mac's assetName; ui/src/shared/assets/
// agents), "" for any other name, which shows the terminal mark.
struct AgentDriverLabel {
  std::string text;
  std::string image;
};
AgentDriverLabel LabelForAgent(std::string_view agent_name);

// The pill of `task` (Mac AgentSpaceOverlayView.update, PILL :569-619): its
// agent's label and mark; the caption: "<warning sign> <message>" in red
// for a failed task, else the agent's caption, else "Agent is working..."
// while the agent holds control and "Agent paused" while the user does,
// on one line of at most 240 characters (setCaption, :625-632); and who
// holds control.
AgentPillSpec PillForTask(const AgentTask& task);

// The pill over a tab of the user's own Space an agent drives (Mac
// WebContentViewController.swift:4202-4237): the
// label and mark of `agent_name` (LabelForAgent; "" gives the generic
// "Code agent", as Mac's badge for no name); Mac's caption, "An agent is
// using this tab..." with Take control while it is `driving`, else "You
// have this tab -- the agent is waiting" with Hand back and Finish (:4229-
// 4230, an ellipsis and an em dash in Mac's text).
AgentPillSpec PillForUserTab(bool driving, std::string_view agent_name);

// The one name among `names` (the agentName the live tasks gave
// themselves), "" when there is none or there are several different ones
// (Mac AgentCDPDriverRoster.soleRecentDriverName, REG:423-428: "with
// several the pill stays generic").
std::string SoleAgentName(const std::vector<std::string>& names);

}  // namespace phi_client

#endif  // CLIENT_AGENT_PILL_H_
