// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_verbs.h"

#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "client/agent_json.h"
#include "client/channel.h"

namespace phi_client {

namespace {

// Windows phi_verb_registry.cc:26-49, in enum order.
constexpr std::string_view kErrorCodeNames[] = {
    "invalid_payload",
    "unknown_verb",
    "scope_not_allowed",
    "not_owner",
    "unknown_task",
    "space_not_open",
    "window_not_open",
    "user_denied",
    "origin_mismatch",
    "origin_changed",
    "capability_required",
    "user_space_operations_disabled",
    "test_rig_only",
    "pref_not_agent_settable",
    "confirm_required",
    "busy",
    "timeout",
    "create_failed",
    "create_timeout",
    "not_installed",
    "totp_not_supported",
    "internal",
};
static_assert(std::size(kErrorCodeNames) ==
                  static_cast<size_t>(AgentErrorCode::kInternal) + 1,
              "every AgentErrorCode needs a wire name");

// agentSpace.ping without a task: a liveness probe. Windows answers its
// app phase and pending saves as well (phi_verbs_lifecycle.cc:101-109), for
// its own test suite; Linux has neither, and the skill reads neither.
AgentVerbResult Ping(const AgentPrincipal& principal,
                     std::string_view payload_json) {
  return AgentVerbResult::Ok();
}

AgentVerbResult Capabilities(const AgentPrincipal& principal,
                             std::string_view payload_json) {
  return AgentVerbResult::Ok(AgentCapabilitiesJson(principal));
}

// agentSpace.app.info: which Phi build is answering. About the app, not the
// user's data: no task and no gate (Mac AgentSpaceRouter.swift:105-119).
AgentVerbResult AppInfo(const AgentPrincipal& principal,
                        std::string_view payload_json) {
  return AgentVerbResult::Ok(AgentAppInfoJson(kCanaryChannel));
}

// Documentation order, as Windows's table (phi_verb_registry.cc:1161-1236).
// The task rows have no handler: the UI thread answers them
// (agent_task_host.h).
constexpr AgentVerbSpec kVerbs[] = {
    {"agentSpace.ping", "taskId", kAgentSpaceCapability, nullptr},
    {"agentSpace.ping", "", kAgentSpaceCapability, &Ping},
    {"agentSpace.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.capabilities", "", kAgentSpaceCapability, &Capabilities},
    {"agentSpace.app.info", "", kAgentSpaceCapability, &AppInfo},
    {"agentSpace.create", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.complete", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.getOwnership", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.handoff", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.takeover", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.setState", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.log", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.markError", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.readUserMessages", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.openTab", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.listProfiles", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.panelSize", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.cursor", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.effect", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.resolveTabIds", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.getJavaScriptDialogState", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.handleJavaScriptDialog", "", kAgentSpaceCapability, nullptr},
    // The user's Space URL rules, in Windows's place
    // (phi_verb_registry.cc:1599-1621); Mac registers them behind the switch
    // (ExtensionMessageRouter.swift:451-465). Answered by agent_url_rules.h.
    {"agentSpace.urlRules.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.urlRules.add", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.urlRules.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.urlRules.delete", "", kAgentSpaceCapability, nullptr},
    // The user's bookmarks, after the URL rules as in Windows's
    // table (phi_verb_registry.cc:1653-1691); Mac registers them behind the
    // switch (ExtensionMessageRouter.swift:535-552). bookmarks.remove
    // removes a single bookmark; a folder is refused (as
    // Windows phi_verb_registry.cc:1692-1697). Answered by agent_bookmarks.h.
    {"agentSpace.bookmarks.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.bookmarks.add", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.bookmarks.addFolder", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.bookmarks.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.bookmarks.move", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.bookmarks.remove", "", kAgentSpaceCapability, nullptr},
    // The user's pinned tabs, after the URL rules as in Windows's
    // table (phi_verb_registry.cc:1699-1719); Mac registers them behind the
    // switch. Answered by agent_pinned_tabs.h.
    {"agentSpace.pinnedTabs.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.pinnedTabs.add", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.pinnedTabs.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.pinnedTabs.remove", "", kAgentSpaceCapability, nullptr},
    // Tab groups: the taskId path only, in the order of Windows's table
    // (phi_verb_registry.cc:1772-1806).
    {"agentSpace.tabGroups.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.create", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.addTabs", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.removeTabs", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.ungroup", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.tabGroups.close", "", kAgentSpaceCapability, nullptr},
    // Split view: the taskId path only, two panes, in the order
    // of Windows's table (phi_verb_registry.cc:1810-1836); Mac registers them
    // with no further condition (ExtensionMessageRouter.swift:483-497).
    {"agentSpace.splitView.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.splitView.create", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.splitView.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.splitView.swap", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.splitView.remove", "", kAgentSpaceCapability, nullptr},
    // Downloads: the taskId path only (Mac registers them with no further
    // condition, ExtensionMessageRouter.swift:501-518). Never open or show.
    {"agentSpace.downloads.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.downloads.get", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.downloads.pause", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.downloads.resume", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.downloads.cancel", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.downloads.remove", "", kAgentSpaceCapability, nullptr},
    // captureWindow: the taskId path, Windows's shape (no outPath: the host's,
    // phi_verb_registry.cc:1245-1250).
    {"agentSpace.captureWindow", "", kAgentSpaceCapability, nullptr},
    // Reader: the taskId path, in Windows's place after captureWindow
    // (phi_verb_registry.cc:1324-1340); Mac registers them with no further
    // condition (ExtensionMessageRouter.swift:377-382).
    {"agentSpace.readerArticle", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.readerDocument", "", kAgentSpaceCapability, nullptr},
    // The reads of the user's own Spaces, in Windows's place
    // after the reader rows (phi_verb_registry.cc:1496, :1536, :1554). App
    // level, of no task; refused while "Allow agents to operate your Spaces"
    // is off (Mac ExtensionMessageRouter.swift:415-438). Answered on the UI
    // thread, which has the windows (agent_user_space_verbs.h).
    {"agentSpace.spaces.list", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.spaces.listTabs", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.spaces.focus", "", kAgentSpaceCapability, nullptr},
    // In the user's Spaces, behind "Allow agents
    // to operate your Spaces" (agent_user_space_open.h); after the reads' rows
    // (Windows phi_verb_registry.cc:1542, :1559).
    {"agentSpace.spaces.openTab", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.spaces.activate", "", kAgentSpaceCapability, nullptr},
    // An agent's notification card, app-level and not of a task
    // (Mac Notifications/MessageCard/ExtensionMessageRouter.swift:138-140;
    // Windows phi_verb_registry.cc:2024-2034). Answered on the UI thread, which
    // owns the cards.
    {"notification.show", "", kAgentSpaceCapability, nullptr},
    // The user's Spaces, behind "Allow agents to operate your
    // Spaces" (Mac ExtensionMessageRouter.swift:65-80); delete is registered
    // and always refused.
    {"agentSpace.spaces.create", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.spaces.update", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.spaces.delete", "", kAgentSpaceCapability, nullptr},
    // The user's profiles, behind "Allow agents to operate your
    // Spaces" (Mac ExtensionMessageRouter.swift:439-446); profiles.delete is
    // not registered. Answered on the UI thread, which has
    // the profile list (agent_profiles.h).
    {"agentSpace.profiles.create", "", kAgentSpaceCapability, nullptr},
    {"agentSpace.profiles.rename", "", kAgentSpaceCapability, nullptr},
};

}  // namespace

std::string_view AgentErrorCodeName(AgentErrorCode code) {
  const size_t index = static_cast<size_t>(code);
  return kErrorCodeNames[index < std::size(kErrorCodeNames)
                             ? index
                             : std::size(kErrorCodeNames) - 1];
}

std::span<const std::string_view> AgentErrorCodeNames() {
  return kErrorCodeNames;
}

AgentVerbResult AgentVerbResult::Ok(std::string fields_json) {
  AgentVerbResult result;
  result.fields_json = std::move(fields_json);
  return result;
}

AgentVerbResult AgentVerbResult::Fail(AgentErrorCode code,
                                      std::string message) {
  AgentVerbResult result;
  result.ok = false;
  result.code = code;
  result.message = std::move(message);
  return result;
}

AgentVerbResult AgentVerbResult::FailWithReason(AgentErrorCode code,
                                                std::string reason) {
  AgentVerbResult result = Fail(code);
  result.reason = std::move(reason);
  return result;
}

std::span<const AgentVerbSpec> AgentVerbTable() {
  return kVerbs;
}

const AgentVerbSpec* FindAgentVerb(std::string_view type,
                                   std::string_view payload_json) {
  for (const AgentVerbSpec& spec : kVerbs) {
    if (spec.name == type &&
        (spec.selector.empty() || JsonObjectHas(payload_json, spec.selector))) {
      return &spec;
    }
  }
  return nullptr;
}

bool MayCallAgentVerb(const AgentVerbSpec& spec,
                      const AgentPrincipal& principal) {
  return (spec.required & ~principal.capabilities) == 0;
}

AgentVerbResult DispatchAgentVerb(std::string_view type,
                                  std::string_view payload_json,
                                  const AgentPrincipal& principal) {
  const AgentVerbSpec* spec = FindAgentVerb(type, payload_json);
  if (!spec) {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb,
                                 "no verb named `" + std::string(type) + "`");
  }
  if (!MayCallAgentVerb(*spec, principal)) {
    return AgentVerbResult::Fail(AgentErrorCode::kCapabilityRequired);
  }
  if (!spec->handler) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  return spec->handler(principal, payload_json);
}

}  // namespace phi_client
