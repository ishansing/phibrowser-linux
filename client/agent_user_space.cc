// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space.h"

#include <optional>

#include "client/access_controller.h"
#include "client/agent_verbs.h"

namespace phi_client {

std::optional<AgentErrorCode> AgentUserSpaceOperationsRefusal(
    const GlobalPreferences* preferences) {
  if (preferences && preferences->Setting(kAgentUserSpaceOperationsEnabled)) {
    return std::nullopt;
  }
  return AgentErrorCode::kUserSpaceOperationsDisabled;
}

}  // namespace phi_client
