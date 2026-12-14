// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_USER_SPACE_OPEN_JSON_H_
#define CLIENT_AGENT_USER_SPACE_OPEN_JSON_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The JSON of agentSpace.spaces.openTab and agentSpace.spaces.activate
// (agent_user_space_open.h), implemented in
// client/store/agent_user_space_open_json.cc.

// The payload: {spaceId, url?, activate?, windowId?} as the skill sends it
// (helpers.mjs openSpaceTab, enterContext).
struct AgentSpaceOpenPayload {
  bool is_object = false;
  std::optional<std::string> space_id;  // When a string.
  std::optional<std::string> url;       // When a string.
  // Mac reads `activate` as `as? Bool` and `windowId` as `as? Int`
  // (AgentSpaceRouter+Management.swift:368-369): anything else is as if it
  // were absent.
  std::optional<bool> activate;
  std::optional<int64_t> window_id;
};
AgentSpaceOpenPayload ReadAgentSpaceOpenPayload(std::string_view payload_json);

// {windowId}, or {windowId, windowOpened} when it opened a Browser (Mac
// :374, :395-396).
std::string AgentSpaceOpenAnswerJson(int64_t window,
                                     std::optional<bool> window_opened);

}  // namespace phi_client

#endif  // CLIENT_AGENT_USER_SPACE_OPEN_JSON_H_
