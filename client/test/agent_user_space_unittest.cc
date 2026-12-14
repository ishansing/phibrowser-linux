// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space.h"

#include <optional>

#include "client/agent_verbs.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Off until the user turns it on, so a
// request is refused with Mac's error (AgentSpaceRouter+Management.swift
// :40-48); no preferences at all refuses too.
TEST(AgentUserSpaceTest, RefusesWhileTheSwitchIsOff) {
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            AgentUserSpaceOperationsRefusal(nullptr));
  FakePreferences preferences;
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            AgentUserSpaceOperationsRefusal(&preferences));
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            AgentUserSpaceOperationsRefusal(&preferences));
}

// Mac PhiPreferences.swift:553-562: read at each request, so a
// change applies to the next one without a restart, both ways.
TEST(AgentUserSpaceTest, ReadsTheSwitchAtEachRequest) {
  FakePreferences preferences;
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  EXPECT_EQ(std::nullopt, AgentUserSpaceOperationsRefusal(&preferences));
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            AgentUserSpaceOperationsRefusal(&preferences));
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  EXPECT_EQ(std::nullopt, AgentUserSpaceOperationsRefusal(&preferences));
}

}  // namespace
}  // namespace phi_client
