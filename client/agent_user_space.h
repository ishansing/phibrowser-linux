// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_USER_SPACE_H_
#define CLIENT_AGENT_USER_SPACE_H_

#include <optional>

#include "client/access_controller.h"
#include "client/agent_verbs.h"

namespace phi_client {

// "Allow agents to operate your Spaces", the Developer pane's switch behind
// "Allow agents to control Phi": while
// it is off agents work only inside their own agent Spaces. Mac's key
// (PhiPreferences.swift:517); off by default here (as Windows
// phi_app_model.h:339-343), where Mac's default is on (:563-566). No agent
// verb changes it.
inline constexpr BoolSettingKey kAgentUserSpaceOperationsEnabled{
    "PhiAgentUserSpaceOperationsEnabled", false};

// What a request that reaches the user's own Spaces or data is answered
// while the switch is off: kUserSpaceOperationsDisabled; nullopt while it is
// on. Mac userSpaceOperationsRefusal (AgentSpaceRouter+Management.swift
// :40-48), without its guest-transition answer: Linux has no such state
// Call it for each request and keep nothing (Mac
// PhiPreferences.swift:553-562): a change applies to the next request.
// `preferences` null refuses. UI thread only, as the preferences.
std::optional<AgentErrorCode> AgentUserSpaceOperationsRefusal(
    const GlobalPreferences* preferences);

}  // namespace phi_client

#endif  // CLIENT_AGENT_USER_SPACE_H_
