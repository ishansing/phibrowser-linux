// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space_open.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/strings/string_number_conversions.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space_open_json.h"
#include "client/agent_verbs.h"

namespace phi_client {

namespace {

constexpr std::string_view kOpenTabVerb = "agentSpace.spaces.openTab";
constexpr std::string_view kActivateVerb = "agentSpace.spaces.activate";

// Mac String.isNTP (Tab.swift:1195-1197).
bool IsNewTabPage(const std::string& url) {
  return url.starts_with("chrome://newtab") || url.starts_with("phi://newtab");
}

}  // namespace

AgentUserSpaceOpen::AgentUserSpaceOpen(UserSpaceWindows& windows)
    : windows_(windows) {}

bool AgentUserSpaceOpen::Handles(std::string_view type) {
  return type == kOpenTabVerb || type == kActivateVerb;
}

void AgentUserSpaceOpen::Run(const AgentPrincipal& principal,
                             const std::string& type,
                             const std::string& payload_json,
                             const AgentTaskHost::Reply& reply) {
  // The switch first, before the payload (Mac registers both verbs
  // behind the gate, ExtensionMessageRouter.swift:65-80).
  const std::optional<AgentErrorCode> refusal =
      tabs_ ? tabs_->UserSpaceRefusal()
            : std::optional<AgentErrorCode>(
                  AgentErrorCode::kUserSpaceOperationsDisabled);
  if (refusal) {
    reply(AgentVerbResult::Fail(*refusal));
    return;
  }
  if (type == kOpenTabVerb) {
    OpenTab(principal, payload_json, reply);
  } else {
    Activate(principal, payload_json, reply);
  }
}

void AgentUserSpaceOpen::OpenTab(const AgentPrincipal& principal,
                                 const std::string& payload_json,
                                 const AgentTaskHost::Reply& reply) {
  // Mac AgentSpaceRouter+Management.swift:364-402.
  const AgentSpaceOpenPayload payload = ReadAgentSpaceOpenPayload(payload_json);
  if (!payload.space_id || !payload.url || payload.url->empty()) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  const std::string& space = *payload.space_id;
  const std::string& url = *payload.url;
  const bool activate = payload.activate.value_or(kOpenTabActivatesByDefault);
  const UserSpaceWindows::SpaceKind kind = windows_.KindOfSpace(space);
  // spaceWindow refuses an agent Space and counts only normal windows
  // (:889-903).
  const int64_t browser =
      kind == UserSpaceWindows::SpaceKind::kUser
          ? windows_.UserSpaceBrowser(space, payload.window_id)
          : 0;
  if (browser != 0) {
    OpenTabIn(principal, browser, url, activate);
    if (named_) {
      named_(principal, space);
    }
    reply(AgentVerbResult::Ok(AgentSpaceOpenAnswerJson(browser, std::nullopt)));
    return;
  }
  if (payload.window_id) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kWindowNotOpen));  // :377
    return;
  }
  if (kind != UserSpaceWindows::SpaceKind::kUser) {
    // :378-382; not in the closed table.
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                          "unknown_space"));
    return;
  }
  // :383-399: the Space gets a Browser first; answered once it is there.
  windows_.OpenUserSpaceBrowser(
      space, activate,
      [this, principal, url, activate, reply](int64_t opened, bool fresh) {
        if (opened == 0) {
          reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
          return;
        }
        if (!tabs_) {  // The framework side went meanwhile.
          reply(AgentVerbResult::Fail(
              AgentErrorCode::kUserSpaceOperationsDisabled));
          return;
        }
        // :390: a New Tab is the seed tab of the window just opened.
        if (!IsNewTabPage(url)) {
          OpenTabIn(principal, opened, url, activate);
        }
        reply(AgentVerbResult::Ok(AgentSpaceOpenAnswerJson(opened, fresh)));
      });
}

void AgentUserSpaceOpen::OpenTabIn(const AgentPrincipal& principal,
                                   int64_t browser,
                                   const std::string& url,
                                   bool activate) {
  // Mac opens the tab with focusAfterCreate = activate (:419-423); the
  // framework opens only foreground tabs (phi_framework_api.h:1292-1298),
  // so without `activate` the selection goes back to the tab the user had,
  // as Windows does (phi_verbs_spaces.cc:463-470), but outside the drive
  // context: selecting the user's own tab again is not the agent driving
  // it, and under the context it would mask that tab (FA:1785-1787).
  const int32_t previous = activate ? -1 : tabs_->ActiveTab(browser);
  {
    const AgentDriveContext context(*tabs_, AgentDriveTag(principal));
    tabs_->OpenTabBypassingRouting(browser, url);
  }
  if (previous >= 0) {
    // Refused or gone: the new tab stays selected; the answer is the same
    // (Windows does not read it either, phi_verbs_spaces.cc:467-473).
    tabs_->ActivateTab(browser, previous);
  }
}

void AgentUserSpaceOpen::Activate(const AgentPrincipal& principal,
                                  const std::string& payload_json,
                                  const AgentTaskHost::Reply& reply) {
  // Mac AgentSpaceRouter+Management.swift:437-452.
  const AgentSpaceOpenPayload payload = ReadAgentSpaceOpenPayload(payload_json);
  if (!payload.space_id) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  const std::string& space = *payload.space_id;
  switch (windows_.KindOfSpace(space)) {
    case UserSpaceWindows::SpaceKind::kUser:
      break;
    case UserSpaceWindows::SpaceKind::kAgent:
      reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                            "agent_space"));  // :445
      return;
    case UserSpaceWindows::SpaceKind::kUnknown:
    case UserSpaceWindows::SpaceKind::kIncognito:
      // :442-444; an Incognito Space too.
      reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                            "unknown_space"));
      return;
  }
  if (!windows_.HasUserWindow()) {
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                          "no_focused_window"));  // :446-448
    return;
  }
  {
    // Windows arms the context for it (kVerbMutates, phi_verb_registry.cc:
    // 1559-1560; phi_control_dispatcher.cc:1042-1050).
    const AgentDriveContext context(*tabs_, AgentDriveTag(principal));
    windows_.ActivateUserSpace(space);
  }
  reply(AgentVerbResult::Ok());
}

std::string AgentDriveTag(const AgentPrincipal& principal) {
  return "agent-connection-" + base::NumberToString(principal.connection);
}

}  // namespace phi_client
