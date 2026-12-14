// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_JSON_H_
#define CLIENT_AGENT_JSON_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_notifications.h"
#include "client/agent_tasks.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"

namespace phi_client {

// The JSON half of the agent control channel (agent_channel.h). Declared
// here, written in client/store/agent_json.cc, which is compiled with the
// core's JSON reader (the rest of the client has none).

// The framework's /json or /json/list document cut down to the targets
// `visible(id, type)` admits; an entry without an id is dropped. nullopt
// when the document is not a JSON list: the caller answers 503 (Windows
// FilterTargetList, phi_control_server.cc:551-585).
std::optional<std::string> FilterTargetList(
    std::string_view document,
    const std::function<bool(const std::string& id, const std::string& type)>&
        visible);

// Whether `document` is a JSON object (what /json/version must be, Windows
// :1037-1046).
bool IsJsonObject(std::string_view document);

// The request ids the agent channel keeps for its own messages on a CDP
// session: every id at or below this one. Negative, so that it
// meets neither the ids agents count up from 1 nor the framework's own
// injected ids, which count up from 1 << 30 (phi_devtools_transport.cc:
// 609-610).
inline constexpr int kAgentReservedIdMax = -(1 << 30) - 1;

// What the agent channel does with one message the peer sent on a
// browser-level CDP session, before the framework sees it.
struct AgentCdpVerdict {
  enum class Action {
    kForward,  // Sent to the framework as it is.
    kAnswer,   // Not sent; `answer` goes back to the peer.
  };
  Action action = Action::kForward;
  std::string answer;
  // A forwarded Page.captureScreenshot: the channel follows it
  // with a capture of its own on the same session (more while it is
  // unanswered), and `session_id` is the message's top-level sessionId
  // (empty when it has none).
  bool capture = false;
  std::string session_id;
  // The capture's request id, to know its answer by; nullopt
  // when it has none an int32 holds (Chromium then answers without one).
  std::optional<int> id;
};

// The judgement. The rule is Windows's (RefusedCdpCommand,
// phi_control_server.cc:1434-1452): Target.createTarget is refused, in
// every session, with or without a top-level sessionId, because it opens a
// foreground tab in the user's window; the answer is {"id":N,"error":
// {"code":-32000,"message":"Not allowed in this session"}}, with the id
// and any string sessionId of the request echoed (the refusal's shape,
// :588-602, which sets no id when the request had none). Windows lets a
// principal that may write the user's Spaces create targets
// (DevToolsMayCreateTargets, phi_control_server.h:112-116); Linux has no
// such principal yet, so nobody is exempt. Every
// other message, a message that is no JSON object and one without a
// string method included, is forwarded unchanged: what a session may
// reach is the framework's scope alone (phi_devtools_transport.h:46-97).
// Unlike Windows, which looks for the name in the raw text first, every
// message is parsed, so an escaped spelling of the method is refused too.
AgentCdpVerdict JudgeBrowserSessionMessage(std::string_view message);

// The channel's own capture: {"id":`id`,"method":
// "Page.captureScreenshot","params":{"format":"png","fromSurface":false}},
// with "sessionId": `session_id` when it is not empty. fromSurface false
// still forces a renderer frame (render_widget_host_impl.cc:2386-2389),
// which releases the agent's capture, but PageHandler hands it off before it
// touches the page's device emulation (page_handler.cc:1467-1478): a capture
// that saves and restores the emulation while the agent's own is pending
// restores the agent's temporary one last (a clip left the next image
// shifted; a clip follow-up made the agent's image 1x1).
std::string AgentFollowUpCapture(int id, const std::string& session_id);

// The reserved id (kAgentReservedIdMax) that `message`, one the framework
// sent on a session, answers; nullopt when it answers none. Chromium writes
// every reply id first, as {"id":<int32>,...} (crdtp dispatch.cc:292-317,
// :365-385; a child session's sessionId is appended last,
// devtools_session.cc:484-487), so only the digits after that prefix are
// read: a capture's megabytes are not parsed. The framework's own refusals
// have their keys sorted, {"error":{...},"id":N,...}
// (phi_devtools_transport.cc:349-367): a message that starts so and is
// small is parsed. Anything else (an event, a reply to the agent) answers
// none.
std::optional<int> ReservedReplyId(std::string_view message);

// Whether `reply`, to one of the channel's captures, is the refusal of a
// session that is gone (-32001, "Session with given id not found."). A
// capture's own answer is far longer than a refusal.
bool IsSessionGone(std::string_view reply);

// Which request a message the framework sent answers: its id
// and the sessionId it carries ("" for the session's own target; Chromium
// appends a child session's last, devtools_session.cc:484-487). Read like
// ReservedReplyId, from the two ends only. nullopt for anything that is no
// reply with an id.
struct AgentReplyTo {
  int id = 0;
  std::string session_id;
};
std::optional<AgentReplyTo> ReadReplyTo(std::string_view message);

// Answers one text message of a /phi-agent channel on wire `protocol`
// (Windows ServeControlChannel, :1200-1258):
//   v1  {id, type, payloadJson}  -> {id, responseJson:"{...,ok[,error]}"}
//   v2  {id, type, payload}      -> {id, ok:true, result:{...}}
//                                   {id, ok:false, error:{code[,message]
//                                                         [,details]}}
// A message without a type or that is not a JSON object is answered
// without calling `dispatch`.
std::string AnswerControlMessage(
    std::string_view message,
    int protocol,
    const std::function<AgentVerbResult(const std::string& type,
                                        const std::string& payload_json)>&
        dispatch);

// One message of a /phi-agent channel, read: its id (when it had an int
// one), its verb and its payload as a JSON object's text.
struct AgentControlRequest {
  std::optional<int> id;
  std::string type;
  std::string payload_json;
};

// Reads one text message on wire `protocol` (the request half of
// AnswerControlMessage). nullopt when it is no JSON object or has no type:
// `refusal` is then the whole answer to send.
std::optional<AgentControlRequest> ReadControlMessage(std::string_view message,
                                                      int protocol,
                                                      std::string* refusal);

// The answer to the request with `id` on wire `protocol` (the reply half
// of AnswerControlMessage), for a verb answered now or later.
std::string ControlReply(int protocol,
                         std::optional<int> id,
                         const AgentVerbResult& result);

// An event pushed on a /phi-agent channel on wire `protocol` (Windows
// PushEvent, phi_control_server.cc:1514-1530): v1 {event,
// payloadJson} with the payload's text as given, v2 {event, payload} with
// it as an object (an empty one when it does not read).
std::string AgentEventMessage(int protocol,
                              const std::string& type,
                              const std::string& payload_json);

// Whether `json` is an object with the key `key` (a verb row's selector).
bool JsonObjectHas(std::string_view json, std::string_view key);

// The payload of a task verb (agentSpace.create, complete, ping and the
// other task verbs): `valid` when it is an object whose taskId is a
// string (Mac AgentSpaceRouter.swift :124-127, :92-94, :485-487 and each
// handler's first guard: anything else is invalid_payload). An optional
// field of another type is taken as absent, as Mac's `as?` casts do.
struct AgentTaskPayload {
  bool valid = false;
  std::string task_id;
  std::string agent_name;
  // create (Windows phi_verb_registry.cc:521-531): profileId, or its alias
  // profileName (Mac AgentSpaceRouter.swift:138-141), "" for none;
  // persistent, false unless true.
  std::string profile;
  bool persistent = false;
  // complete (Windows :532-539): status "success" or anything else for a
  // failure, keep a persistent task (default true).
  std::optional<std::string> status;
  bool keep = true;
  std::optional<double> ttl_seconds;
  // setState (Mac :310-329).
  std::optional<std::string> caption;
  std::optional<std::string> state;
  // markError (Mac :474-483).
  std::optional<std::string> message;
  // openTab (Mac :579-584).
  std::optional<std::string> url;
  // log: whether to refresh the keep-alive (Mac :392, default true), and
  // whether it carries a line Windows accepts (phi_verbs_lifecycle.cc:
  // 413-461): a top-level `text`, or an `entries` list of which the first
  // 200 are looked at; a line counts when its text, or with a text its
  // detail, has a non-blank character, or it is a codex / claude
  // "activity" row. The lines themselves are dropped.
  bool touch = true;
  bool has_log_line = false;
};
AgentTaskPayload ReadAgentTaskPayload(std::string_view payload_json);

// The payload of agentSpace.cursor (Mac AgentSpaceRouter.swift:331-345;
// Windows kAgentCursor, phi_verb_registry.cc:577-581): taskId a string, x and
// y numbers, else invalid_payload. tabId is accepted and unused (Mac :339).
struct AgentCursorPayload {
  bool valid = false;
  std::string task_id;
  double x = 0;
  double y = 0;
};
AgentCursorPayload ReadAgentCursorPayload(std::string_view payload_json);

// The payload of agentSpace.effect (Mac :347-372; Windows kAgentEffect,
// :582-590): taskId, and kind one of click, type, scroll, else
// invalid_payload. The point exists only when x and y are both numbers and
// the size only when w and h are (Mac :357-364); dy is a number or absent.
struct AgentEffectPayload {
  bool valid = false;
  std::string task_id;
  std::string kind;
  std::optional<double> x;
  std::optional<double> y;
  std::optional<double> w;
  std::optional<double> h;
  std::optional<double> dy;
};
AgentEffectPayload ReadAgentEffectPayload(std::string_view payload_json);

// The payload of agentSpace.resolveTabIds: targetIds, an array of strings
// (it may be empty; Mac framework phi_protocol.pdl:17-26). nullopt when it
// is missing or not that.
std::optional<std::vector<std::string>> ReadAgentTargetIdsPayload(
    std::string_view payload_json);

// agentSpace.resolveTabIds' answer: {tabIds:[int]}.
std::string AgentTabIdsJson(const std::vector<int32_t>& tab_ids);

// The payload of the two JavaScript-dialog verbs (Windows
// phi_verb_registry.cc:623-632): targetId, a required string; accept, a bool
// (default false); promptText, a string. A field of the wrong type is an
// invalid payload, as Windows's schema check.
struct AgentDialogPayload {
  bool valid = false;
  std::string target_id;
  bool accept = false;
  std::optional<std::string> prompt_text;
};
AgentDialogPayload ReadAgentDialogPayload(std::string_view payload_json);

// agentSpace.getJavaScriptDialogState's answer from the framework's state
// JSON (phi_framework_api.h:1411-1416): {open, type?, message?}
// (Windows phi_verbs_lifecycle.cc:903-917). nullopt when the framework found
// no such target or its JSON does not read.
std::optional<std::string> AgentDialogStateJson(
    std::string_view framework_json);

// agentSpace.handleJavaScriptDialog's answer: {handled}.
std::string AgentDialogHandledJson(bool handled);

// agentSpace.create's answer: {spaceId, windowId, ownership} (Mac
// AgentSpaceRouter.swift:156-165; Windows phi_verbs_lifecycle.cc:255-262).
std::string AgentCreateAnswerJson(const AgentTask& task);

// agentSpace.ownershipChanged's payload: {taskId, owner} with owner
// "user" or "agent" (Mac broadcastOwnership, AgentSpaceManager.swift:
// 1544-1560; Windows PushOwnershipChanged, phi_agent_space_manager.cc:
// 637-650).
std::string AgentOwnershipEventJson(const AgentTask& task);

// agentSpace.list's answer for `tasks` at `now_ms`: {tasks:[{taskId,
// spaceId, number, windowId, ownership, status, caption, persistent,
// pendingUserMessages, agentName, keepAliveRemainingSeconds}],
// transcriptMirror:false} (Mac AgentSpaceRouter.swift:240-298; the
// remaining seconds rounded, null while the user holds control or with no
// deadline; Windows's transcriptMirror, which the skill reads, false as
// Linux keeps no transcript).
std::string AgentTaskListJson(const std::vector<AgentTask>& tasks,
                              int64_t now_ms);

// agentSpace.listProfiles' answer: {profiles:[{profileId, displayName,
// agentSpacesAllowed}]} for `profiles` in their order, a profile allowed
// unless its id is in `disallowed` (Mac AgentSpaceRouter.swift:214-237;
// Windows phi_verbs_lifecycle.cc:523-553).
std::string AgentProfileListJson(const std::vector<ProfileInfo>& profiles,
                                 const std::vector<std::string>& disallowed);

// agentSpace.app.info's fields: {name, version, channel, buildNumber} (Mac
// handleAppInfo, AgentSpaceRouter.swift:105-119). The version and the build
// number are the About window's (phi_version.h); the channel is Mac's word
// for it (FeedbackOutbox.swift:1297-1316): "canary" for a Canary build,
// "stable" for a Release one. Linux has no "debug" channel.
std::string AgentAppInfoJson(bool canary_channel);

// The payload of the agentSpace.tabGroups verbs (Mac AgentSpaceRouter+
// Management.swift:866-1037), as Mac's `as?` casts read it: a field of
// another type is absent. `is_object`: the payload is a JSON object at all.
// `tab_ids` is absent unless tabIds is an array of integers only (Mac
// intArray, :895-899).
struct AgentTabGroupPayload {
  bool is_object = false;
  std::optional<std::string> task_id;
  // A string spaceId: the user's Space path; windowId narrows it to one
  // Browser (Mac withLayoutWindow, AgentSpaceRouter+Management.swift:
  // 928-930: `as? String`, `as? Int`).
  std::optional<std::string> space_id;
  std::optional<int64_t> window_id;
  std::optional<std::vector<int32_t>> tab_ids;
  std::optional<std::string> token;
  std::optional<std::string> title;
  std::optional<std::string> color;
  std::optional<bool> collapsed;
};
AgentTabGroupPayload ReadAgentTabGroupPayload(std::string_view payload_json);

// One group as agentSpace.tabGroups.list answers it.
struct AgentTabGroupEntry {
  std::string token;
  std::string title;
  std::string color;
  bool collapsed = false;
  std::vector<int32_t> tab_ids;  // Its members, in strip order.
};
// agentSpace.tabGroups.list's answer: {groups:[{token, title, color,
// collapsed, tabIds}]} (Mac :903-920).
std::string AgentTabGroupListJson(
    const std::vector<AgentTabGroupEntry>& groups);
// agentSpace.tabGroups.create's answer: {token} (Mac :942).
std::string AgentTabGroupTokenJson(const std::string& token);

// The payload of the agentSpace.splitView verbs (Mac
// AgentSpaceRouter+Management.swift:1043-1147): a field of another type is
// absent, as Mac's `as?` casts read it. `is_object`: the payload is a JSON
// object at all. `tab_ids` is tabIds when that is an array of integers only,
// else [primaryTabId, secondaryTabId] when both are integers (Mac :1070-1077);
// `fractions` is present when it is an array of numbers only.
struct AgentSplitPayload {
  bool is_object = false;
  std::optional<std::string> task_id;
  // As AgentTabGroupPayload's.
  std::optional<std::string> space_id;
  std::optional<int64_t> window_id;
  std::optional<std::vector<int32_t>> tab_ids;
  std::optional<std::string> split_id;
  std::optional<std::string> layout;
  std::optional<std::vector<double>> fractions;
  std::optional<double> ratio;
};
AgentSplitPayload ReadAgentSplitPayload(std::string_view payload_json);

// One split as agentSpace.splitView.list answers it.
struct AgentSplitEntry {
  std::string split_id;
  std::vector<int32_t> tab_ids;   // Its panes, in slot order.
  bool horizontal = false;        // Stacked.
  std::vector<double> fractions;  // Each pane's share, in slot order.
};
// agentSpace.splitView.list's answer: {splits:[{splitId, tabIds, paneCount,
// primaryTabId, secondaryTabId, layout, fractions, ratio}]} (Mac
// :1043-1060): primary and secondary are the first two panes, ratio the
// first pane's share.
std::string AgentSplitListJson(const std::vector<AgentSplitEntry>& splits);
// agentSpace.splitView.create's answer: {splitId} (Mac :1088).
std::string AgentSplitIdJson(const std::string& split_id);

// agentSpace.downloads.list's answer: {downloads:[...]} (Mac AgentSpaceRouter+
// Management.swift:1546-1560), the rows of the framework's
// DownloadsJsonForAgent passed on as they are; anything but an array is no
// download (Windows phi_verbs_window.cc:933-940).
std::string AgentDownloadListJson(std::string_view framework_json);

// The payload of the agentSpace.downloads verbs: a field of another type is
// absent, as Mac's `as?` casts read it. `is_object`: the payload is a JSON
// object at all.
struct AgentDownloadPayload {
  bool is_object = false;
  std::optional<std::string> task_id;
  // A string spaceId: the user's Space path; windowId narrows it, as for
  // AgentTabGroupPayload.
  std::optional<std::string> space_id;
  std::optional<int64_t> window_id;
  std::optional<std::string> guid;
};
AgentDownloadPayload ReadAgentDownloadPayload(std::string_view payload_json);
// agentSpace.downloads.get's answer: {download:{...}}, the row `guid` of the
// framework's DownloadsJsonForAgent passed on as it is (Mac :1562-1576);
// nullopt when there is none.
std::optional<std::string> AgentDownloadJson(std::string_view framework_json,
                                             const std::string& guid);
// The answer of pause, resume, cancel and remove: {guid} (Mac :1527-1544).
std::string AgentDownloadGuidJson(const std::string& guid);

// agentSpace.capabilities' fields (Windows VerbCapabilities,
// phi_verbs_lifecycle.cc:143-200): the protocol, the capability id, the
// names of the capability bits held, the principal's tasks, the granted
// Spaces (none here), the verbs the principal may call (each name once)
// and every error code.
std::string AgentCapabilitiesJson(const AgentPrincipal& principal);

// notification.show's payload decoded as Mac's AgentNotificationRequest
// (NotificationCardManager.swift:224-229, JSONDecoder): `title` and
// `message` strings; `buttonTitle` a string, null or absent ("");
// `expiresInSeconds` a whole number (60.0 too, not 1.5), null or absent
// (300). nullopt when it does not decode (invalid_params, :238-239); the
// checks of AgentNotificationRequestValid come after. Other keys are
// ignored.
std::optional<AgentNotificationRequest> ReadAgentNotificationPayload(
    std::string_view payload_json);
// notification.show's answer, {notificationId} (Mac :259).
std::string AgentNotificationIdJson(const std::string& id);
// The event notification.response's payload, {notificationId, decision}
// (Mac :468).
std::string AgentNotificationResponseJson(const std::string& id,
                                          AgentNotificationDecision decision);

}  // namespace phi_client

#endif  // CLIENT_AGENT_JSON_H_
