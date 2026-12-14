// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_VERBS_H_
#define CLIENT_AGENT_VERBS_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The verbs of the agent control channel's own WebSocket (/phi-agent): the
// closed error-code table, what a verb answers, and the registry of the
// verbs. The shapes are the Windows client's
// (phibrowser-win client/phi_verb_registry.h:30-140,
// client/phi_verb_registry.cc:1158-1178), rewritten. The task-less rows are
// answered on the channel's I/O thread; the task rows are
// answered on the UI thread (agent_task_host.h).

// The closed set of error codes a verb can fail with, in Windows's order
// (phi_verb_registry.h:67-91); the wire name is the snake_case name.
enum class AgentErrorCode : uint8_t {
  kInvalidPayload,
  kUnknownVerb,
  kScopeNotAllowed,
  kNotOwner,
  kUnknownTask,
  kSpaceNotOpen,
  kWindowNotOpen,
  kUserDenied,
  kOriginMismatch,
  kOriginChanged,
  kCapabilityRequired,
  kUserSpaceOperationsDisabled,
  kTestRigOnly,
  kPrefNotAgentSettable,
  kConfirmRequired,
  kBusy,
  kTimeout,
  kCreateFailed,
  kCreateTimeout,
  kNotInstalled,
  kTotpNotSupported,
  kInternal,
};
std::string_view AgentErrorCodeName(AgentErrorCode code);
// Every code's wire name, in enum order.
std::span<const std::string_view> AgentErrorCodeNames();

// What an admitted connection may do, as bits (Windows PhiCapability,
// phi_verb_registry.h:36-60). Only the first exists here: an agent's own
// agent Spaces, what every admitted connection holds.
enum AgentCapability : uint32_t {
  kAgentSpaceCapability = 1,
};

// Who is asking: the wire the connection negotiated, the launch's agent
// capability it was handed, the bits it holds, the tasks that capability
// owns as the UI thread last published them (for agentSpace.capabilities),
// and the connection.
struct AgentPrincipal {
  int protocol = 1;
  std::string capability_id;
  uint32_t capabilities = 0;
  std::vector<std::string> tasks;
  // The channel's number of the connection asking (the drive context's
  // tag); 0 for none.
  uint64_t connection = 0;
};

// A verb's answer: success with `fields_json` (a JSON object's text), or a
// failure with its code and, for protocol 2, a message.
struct AgentVerbResult {
  static AgentVerbResult Ok(std::string fields_json = "{}");
  static AgentVerbResult Fail(AgentErrorCode code, std::string message = {});
  // A failure Windows names by a reason the closed table folds into `code`
  // (PhiErrorCodeForReason, phi_verb_registry.cc:170-184): protocol 1 says
  // the reason in `error`, protocol 2 in details.reason (:302-316).
  static AgentVerbResult FailWithReason(AgentErrorCode code,
                                        std::string reason);

  bool ok = true;
  AgentErrorCode code = AgentErrorCode::kInternal;
  std::string message;
  std::string reason;
  std::string fields_json = "{}";
};

// One registry row: the verb's name, the payload key that must be present
// for the row to claim a request ("" for none; two rows of one name are
// told apart by it, Windows PhiVerbSpec::selector), the capability bits it
// needs, and its handler (the payload is a JSON object's text). A row
// without a handler is answered on the UI thread (agent_task_host.h).
struct AgentVerbSpec {
  std::string_view name;
  std::string_view selector;
  uint32_t required;
  AgentVerbResult (*handler)(const AgentPrincipal& principal,
                             std::string_view payload_json);
};
std::span<const AgentVerbSpec> AgentVerbTable();

// The row that claims `type` with `payload_json`: the first of that name
// whose selector the payload carries; null when none does.
const AgentVerbSpec* FindAgentVerb(std::string_view type,
                                   std::string_view payload_json);

// Whether the principal may call the row (its required bits).
bool MayCallAgentVerb(const AgentVerbSpec& spec,
                      const AgentPrincipal& principal);

// Finds the verb and runs it: unknown_verb for a name the table does not
// have, capability_required for one the principal may not call (Windows
// PhiControlDispatcher::Dispatch, phi_control_dispatcher.cc:1420-1446),
// internal for a UI-thread row (the channel sends those to the UI thread
// instead).
AgentVerbResult DispatchAgentVerb(std::string_view type,
                                  std::string_view payload_json,
                                  const AgentPrincipal& principal);

}  // namespace phi_client

#endif  // CLIENT_AGENT_VERBS_H_
