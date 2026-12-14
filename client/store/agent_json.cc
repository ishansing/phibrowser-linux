// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_json.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/phi_version.h"

namespace phi_client {

namespace {

// The names of the capability bits, for agentSpace.capabilities (Windows
// kCapabilityNames, phi_verbs_lifecycle.cc:52-61; only the bit that exists
// here).
struct CapabilityName {
  uint32_t bit;
  const char* name;
};
constexpr CapabilityName kCapabilityNames[] = {
    {kAgentSpaceCapability, "agentSpace"},
};

std::string Write(const base::Value& value) {
  std::string json;
  base::JSONWriter::Write(value, &json);
  return json;
}

std::string Write(base::DictValue dict) {
  return Write(base::Value(std::move(dict)));
}

base::DictValue ParseObject(std::string_view json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  return dict ? std::move(*dict) : base::DictValue();
}

// The legacy body of protocol 1: the fields, `ok`, and on failure `error`,
// the code's wire name (Windows PhiVerbResult::ToLegacyDict,
// phi_verb_registry.cc:282-294).
std::string LegacyBody(const AgentVerbResult& result) {
  base::DictValue body = ParseObject(result.fields_json);
  body.Set("ok", result.ok);
  if (!result.ok) {
    body.Set("error", result.reason.empty() ? AgentErrorCodeName(result.code)
                                            : std::string_view(result.reason));
  }
  return Write(std::move(body));
}

// Protocol 2's error object (Windows PhiVerbResult::ToV2Error, :302-316).
base::DictValue ErrorObject(const AgentVerbResult& result) {
  base::DictValue error;
  error.Set("code", AgentErrorCodeName(result.code));
  if (!result.message.empty()) {
    error.Set("message", result.message);
  }
  base::DictValue details = ParseObject(result.fields_json);
  if (!result.reason.empty()) {
    details.Set("reason", result.reason);
  }
  if (!details.empty()) {
    error.Set("details", std::move(details));
  }
  return error;
}

// The id the message answers: Chromium writes every reply id first, as
// {"id":<int32>,...} (crdtp dispatch.cc:292-317, :365-385), so only the
// digits after that prefix are read: a capture's megabytes are not parsed.
// The framework's own refusals have their keys sorted, {"error":{...},
// "id":N,...} (phi_devtools_transport.cc:349-367): a message that starts so
// and is small is parsed. nullopt for anything else.
std::optional<int> ReplyId(std::string_view message) {
  constexpr std::string_view kReply = "{\"id\":";
  constexpr std::string_view kRefusal = "{\"error\":";
  // The framework's refusals are a few dozen bytes.
  constexpr size_t kMaxRefusal = 4096;
  if (message.starts_with(kReply)) {
    message.remove_prefix(kReply.size());
    const size_t end = message.find_first_of(",}");
    // An int32 is at most 11 characters; std::from_chars refuses anything
    // but an optional minus and digits.
    if (end == std::string_view::npos || end == 0 || end > 11) {
      return std::nullopt;
    }
    int64_t id = 0;
    const char* last = message.data() + end;
    const auto [at, error] = std::from_chars(message.data(), last, id);
    if (error != std::errc() || at != last ||
        id < std::numeric_limits<int32_t>::min() ||
        id > std::numeric_limits<int32_t>::max()) {
      return std::nullopt;
    }
    return static_cast<int>(id);
  }
  if (message.starts_with(kRefusal) && message.size() <= kMaxRefusal) {
    return ParseObject(message).FindInt("id");
  }
  return std::nullopt;
}

// `command`'s id as Chromium reads it: an int, or an integral double an
// int32 holds (crdtp json.cc:849-855).
std::optional<int> CommandId(const base::DictValue& command) {
  const base::Value* id = command.Find("id");
  if (!id) {
    return std::nullopt;
  }
  if (id->is_int()) {
    return id->GetInt();
  }
  if (!id->is_double()) {
    return std::nullopt;
  }
  const double value = id->GetDouble();
  // In range first, so the cast is defined.
  if (value < std::numeric_limits<int32_t>::min() ||
      value > std::numeric_limits<int32_t>::max() ||
      static_cast<int>(value) != value) {
    return std::nullopt;
  }
  return static_cast<int>(value);
}

// Whether `command`'s id is one of the channel's own.
bool HasReservedId(const base::DictValue& command) {
  const std::optional<int> id = CommandId(command);
  // Below every int32 is Chromium's to refuse.
  return id && *id <= kAgentReservedIdMax;
}

// A refused command's answer (Windows's shape, phi_control_server.cc:
// 588-602): the error, the request's id as sent and its string sessionId.
AgentCdpVerdict Refusal(const base::DictValue& command,
                        int code,
                        const char* text) {
  base::DictValue reply;
  if (const base::Value* id = command.Find("id")) {
    reply.Set("id", id->Clone());
  }
  if (const std::string* session = command.FindString("sessionId")) {
    reply.Set("sessionId", *session);
  }
  base::DictValue error;
  error.Set("code", code);
  error.Set("message", text);
  reply.Set("error", std::move(error));
  AgentCdpVerdict answer;
  answer.action = AgentCdpVerdict::Action::kAnswer;
  answer.answer = Write(std::move(reply));
  return answer;
}

}  // namespace

std::optional<std::string> FilterTargetList(
    std::string_view document,
    const std::function<bool(const std::string& id, const std::string& type)>&
        visible) {
  std::optional<base::Value> parsed =
      base::JSONReader::Read(document, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_list()) {
    return std::nullopt;
  }
  base::ListValue out;
  for (base::Value& entry : parsed->GetList()) {
    std::string id;
    std::string type;
    if (const base::DictValue* dict = entry.GetIfDict()) {
      if (const std::string* value = dict->FindString("id")) {
        id = *value;
      }
      if (const std::string* value = dict->FindString("type")) {
        type = *value;
      }
    }
    if (visible(id, type) && !id.empty()) {
      out.Append(std::move(entry));
    }
  }
  return Write(base::Value(std::move(out)));
}

bool IsJsonObject(std::string_view document) {
  return base::JSONReader::ReadDict(document, base::JSON_PARSE_RFC).has_value();
}

AgentCdpVerdict JudgeBrowserSessionMessage(std::string_view message) {
  std::optional<base::DictValue> command =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  if (command && HasReservedId(*command)) {
    return Refusal(*command, -32600, "Request id reserved by Phi");
  }
  const std::string* method = command ? command->FindString("method") : nullptr;
  if (!method || *method != "Target.createTarget") {
    AgentCdpVerdict forward;
    // A sessionId that is no string is Chromium's to refuse: nothing to
    // follow.
    const base::Value* session = command ? command->Find("sessionId") : nullptr;
    if (method && *method == "Page.captureScreenshot" &&
        (!session || session->is_string())) {
      forward.capture = true;
      forward.session_id = session ? session->GetString() : std::string();
      forward.id = CommandId(*command);
    }
    return forward;
  }
  return Refusal(*command, -32000, "Not allowed in this session");
}

std::string AgentFollowUpCapture(int id, const std::string& session_id) {
  base::DictValue params;
  params.Set("format", "png");
  params.Set("fromSurface", false);
  base::DictValue command;
  command.Set("id", id);
  command.Set("method", "Page.captureScreenshot");
  command.Set("params", std::move(params));
  if (!session_id.empty()) {
    command.Set("sessionId", session_id);
  }
  return Write(std::move(command));
}

std::optional<int> ReservedReplyId(std::string_view message) {
  const std::optional<int> id = ReplyId(message);
  return id && *id <= kAgentReservedIdMax ? id : std::nullopt;
}

bool IsSessionGone(std::string_view reply) {
  if (reply.size() > 4096) {
    return false;
  }
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(reply, base::JSON_PARSE_RFC);
  const base::DictValue* error = dict ? dict->FindDict("error") : nullptr;
  return error && error->FindInt("code") == -32001;
}

std::optional<AgentReplyTo> ReadReplyTo(std::string_view message) {
  const std::optional<int> id = ReplyId(message);
  if (!id) {
    return std::nullopt;
  }
  AgentReplyTo reply;
  reply.id = *id;
  // A child session's sessionId is the object's last member. Only the end is
  // searched: a root session's reply has none, and may be megabytes.
  constexpr std::string_view kKey = ",\"sessionId\":\"";
  constexpr size_t kTail = 256;
  if (message.ends_with("\"}")) {
    const std::string_view tail =
        message.substr(message.size() - std::min(message.size(), kTail));
    const size_t at = tail.rfind(kKey);
    if (at != std::string_view::npos) {
      std::string_view value = tail.substr(at + kKey.size());
      value.remove_suffix(2);
      if (value.find('"') == std::string_view::npos) {
        reply.session_id = value;
      }
    }
  }
  return reply;
}

std::optional<AgentControlRequest> ReadControlMessage(std::string_view message,
                                                      int protocol,
                                                      std::string* refusal) {
  std::optional<base::DictValue> request =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  base::DictValue reply;
  const auto refuse = [protocol, &reply, refusal](const char* why) {
    if (protocol == 2) {
      reply.Set("ok", false);
      reply.Set("error", ErrorObject(AgentVerbResult::Fail(
                             AgentErrorCode::kInvalidPayload, why)));
    } else {
      reply.Set("error", why);
    }
    *refusal = Write(std::move(reply));
  };
  if (!request) {
    refuse("bad json");
    return std::nullopt;
  }
  AgentControlRequest out;
  out.id = request->FindInt("id");
  if (out.id) {
    reply.Set("id", *out.id);
  }
  const std::string* type = request->FindString("type");
  if (!type) {
    refuse("missing type");
    return std::nullopt;
  }
  out.type = *type;
  // The payload reaches the verb parsed and re-written, whichever wire
  // brought it; an unparseable v1 string is an empty payload.
  base::DictValue payload;
  if (protocol == 2) {
    if (const base::DictValue* given = request->FindDict("payload")) {
      payload = given->Clone();
    }
  } else if (const std::string* json = request->FindString("payloadJson")) {
    payload = ParseObject(*json);
  }
  out.payload_json = Write(std::move(payload));
  return out;
}

std::string ControlReply(int protocol,
                         std::optional<int> id,
                         const AgentVerbResult& result) {
  base::DictValue reply;
  if (id) {
    reply.Set("id", *id);
  }
  if (protocol == 2) {
    reply.Set("ok", result.ok);
    if (result.ok) {
      reply.Set("result", ParseObject(result.fields_json));
    } else {
      reply.Set("error", ErrorObject(result));
    }
  } else {
    reply.Set("responseJson", LegacyBody(result));
  }
  return Write(std::move(reply));
}

std::string AgentEventMessage(int protocol,
                              const std::string& type,
                              const std::string& payload_json) {
  base::DictValue message;
  message.Set("event", type);
  if (protocol == 2) {
    message.Set("payload", ParseObject(payload_json));
  } else {
    message.Set("payloadJson", payload_json);
  }
  return Write(std::move(message));
}

std::string AnswerControlMessage(
    std::string_view message,
    int protocol,
    const std::function<AgentVerbResult(const std::string& type,
                                        const std::string& payload_json)>&
        dispatch) {
  std::string refusal;
  std::optional<AgentControlRequest> request =
      ReadControlMessage(message, protocol, &refusal);
  if (!request) {
    return refusal;
  }
  return ControlReply(protocol, request->id,
                      dispatch(request->type, request->payload_json));
}

bool JsonObjectHas(std::string_view json, std::string_view key) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  return dict && dict->Find(key) != nullptr;
}

namespace {

// How many lines of one agentSpace.log call are looked at (Windows
// phi_verbs_lifecycle.cc:436-445; Mac keeps as many, AgentSpaceRouter.swift
// :387, :436).
constexpr size_t kMaxLogEntries = 200;

bool HasInk(const std::string& text) {
  return text.find_first_not_of(" \t\r\n") != std::string::npos;
}

// One line as Windows checks it (phi_verbs_lifecycle.cc:423-434).
bool IsLogLine(const base::DictValue& line) {
  const std::string* kind = line.FindString("kind");
  if (kind && *kind == "activity") {
    const std::string* agent = line.FindString("agent");
    std::string key = agent ? *agent : std::string();
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return key == "codex" || key == "claude";
  }
  const std::string* text = line.FindString("text");
  const std::string* detail = line.FindString("detail");
  return text && (HasInk(*text) || (detail && HasInk(*detail)));
}

// Windows phi_verbs_lifecycle.cc:435-458: `entries` when it is a list (its
// first kMaxLogEntries looked at, the rest ignored), else the top-level
// line when its text is a string.
bool HasLogLine(const base::DictValue& payload) {
  if (const base::ListValue* entries = payload.FindList("entries")) {
    size_t count = 0;
    for (const base::Value& entry : *entries) {
      if (const base::DictValue* line = entry.GetIfDict()) {
        if (IsLogLine(*line)) {
          return true;
        }
      }
      if (++count >= kMaxLogEntries) {
        break;
      }
    }
    return false;
  }
  return payload.FindString("text") && IsLogLine(payload);
}

}  // namespace

AgentTaskPayload ReadAgentTaskPayload(std::string_view payload_json) {
  AgentTaskPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  const std::string* task_id = dict ? dict->FindString("taskId") : nullptr;
  if (!task_id) {
    return out;
  }
  out.valid = true;
  out.task_id = *task_id;
  if (const std::string* name = dict->FindString("agentName")) {
    out.agent_name = *name;
  }
  const std::string* profile = dict->FindString("profileId");
  if (!profile) {
    profile = dict->FindString("profileName");
  }
  if (profile) {
    out.profile = *profile;
  }
  out.persistent = dict->FindBool("persistent").value_or(false);
  out.keep = dict->FindBool("keep").value_or(true);
  out.ttl_seconds = dict->FindDouble("ttlSeconds");
  const auto optional_string =
      [&dict](std::string_view key) -> std::optional<std::string> {
    const std::string* value = dict->FindString(key);
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };
  out.caption = optional_string("caption");
  out.state = optional_string("state");
  out.message = optional_string("message");
  out.status = optional_string("status");
  out.url = optional_string("url");
  out.touch = dict->FindBool("touch").value_or(true);
  out.has_log_line = HasLogLine(*dict);
  return out;
}

AgentCursorPayload ReadAgentCursorPayload(std::string_view payload_json) {
  AgentCursorPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  const std::string* task_id = dict ? dict->FindString("taskId") : nullptr;
  const std::optional<double> x = dict ? dict->FindDouble("x") : std::nullopt;
  const std::optional<double> y = dict ? dict->FindDouble("y") : std::nullopt;
  if (!task_id || !x || !y) {
    return out;
  }
  out.valid = true;
  out.task_id = *task_id;
  out.x = *x;
  out.y = *y;
  return out;
}

AgentEffectPayload ReadAgentEffectPayload(std::string_view payload_json) {
  AgentEffectPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  const std::string* task_id = dict ? dict->FindString("taskId") : nullptr;
  const std::string* kind = dict ? dict->FindString("kind") : nullptr;
  if (!task_id || !kind ||
      (*kind != "click" && *kind != "type" && *kind != "scroll")) {
    return out;
  }
  out.valid = true;
  out.task_id = *task_id;
  out.kind = *kind;
  const std::optional<double> x = dict->FindDouble("x");
  const std::optional<double> y = dict->FindDouble("y");
  if (x && y) {
    out.x = x;
    out.y = y;
  }
  const std::optional<double> w = dict->FindDouble("w");
  const std::optional<double> h = dict->FindDouble("h");
  if (w && h) {
    out.w = w;
    out.h = h;
  }
  out.dy = dict->FindDouble("dy");
  return out;
}

AgentDialogPayload ReadAgentDialogPayload(std::string_view payload_json) {
  AgentDialogPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  const std::string* target = dict ? dict->FindString("targetId") : nullptr;
  if (!target) {
    return out;
  }
  if (const base::Value* accept = dict->Find("accept")) {
    if (!accept->is_bool()) {
      return out;
    }
    out.accept = accept->GetBool();
  }
  if (const base::Value* text = dict->Find("promptText")) {
    if (!text->is_string()) {
      return out;
    }
    out.prompt_text = text->GetString();
  }
  out.valid = true;
  out.target_id = *target;
  return out;
}

std::optional<std::vector<std::string>> ReadAgentTargetIdsPayload(
    std::string_view payload_json) {
  const base::DictValue dict = ParseObject(payload_json);
  const base::ListValue* list = dict.FindList("targetIds");
  if (!list) {
    return std::nullopt;
  }
  std::vector<std::string> out;
  for (const base::Value& value : *list) {
    if (!value.is_string()) {
      return std::nullopt;
    }
    out.push_back(value.GetString());
  }
  return out;
}

std::string AgentTabIdsJson(const std::vector<int32_t>& tab_ids) {
  base::ListValue list;
  for (int32_t id : tab_ids) {
    list.Append(id);
  }
  base::DictValue out;
  out.Set("tabIds", std::move(list));
  return Write(std::move(out));
}

std::optional<std::string> AgentDialogStateJson(
    std::string_view framework_json) {
  std::optional<base::DictValue> state =
      base::JSONReader::ReadDict(framework_json, base::JSON_PARSE_RFC);
  if (!state || !state->FindBool("found").value_or(false)) {
    return std::nullopt;
  }
  base::DictValue out;
  out.Set("open", state->FindBool("open").value_or(false));
  if (const std::string* type = state->FindString("type")) {
    out.Set("type", *type);
  }
  if (const std::string* message = state->FindString("message")) {
    out.Set("message", *message);
  }
  return Write(std::move(out));
}

std::string AgentDialogHandledJson(bool handled) {
  base::DictValue out;
  out.Set("handled", handled);
  return Write(std::move(out));
}

namespace {

const char* OwnershipWire(AgentOwnership ownership) {
  return ownership == AgentOwnership::kUser ? "user" : "agent";
}

// A windowId field as Mac's `as? Int` reads it: an integer; one past int's
// range comes as a double with no fraction. Absent otherwise.
std::optional<int64_t> ReadWindowId(const base::DictValue& dict) {
  const base::Value* window = dict.Find("windowId");
  if (!window) {
    return std::nullopt;
  }
  if (window->is_int()) {
    return window->GetInt();
  }
  if (window->is_double()) {
    const double value = window->GetDouble();
    if (value > -9.0e15 && value < 9.0e15 &&
        static_cast<double>(static_cast<int64_t>(value)) == value) {
      return static_cast<int64_t>(value);
    }
  }
  return std::nullopt;
}

// A Browser's id as JSON: an integer (Browser session ids are small), a
// double only past int's range (Mac answers windowId as an Int).
base::Value WindowIdValue(int64_t window) {
  if (window >= INT32_MIN && window <= INT32_MAX) {
    return base::Value(static_cast<int>(window));
  }
  return base::Value(static_cast<double>(window));
}

}  // namespace

std::string AgentCreateAnswerJson(const AgentTask& task) {
  base::DictValue out;
  out.Set("spaceId", task.space_id);
  out.Set("windowId", WindowIdValue(task.window));
  out.Set("ownership", OwnershipWire(task.ownership));
  return Write(std::move(out));
}

std::string AgentOwnershipEventJson(const AgentTask& task) {
  base::DictValue out;
  out.Set("taskId", task.task_id);
  out.Set("owner", task.ownership == AgentOwnership::kUser ? "user" : "agent");
  return Write(std::move(out));
}

std::string AgentTaskListJson(const std::vector<AgentTask>& tasks,
                              int64_t now_ms) {
  base::ListValue list;
  for (const AgentTask& task : tasks) {
    base::DictValue row;
    row.Set("taskId", task.task_id);
    row.Set("spaceId", task.space_id);
    row.Set("number", task.number);
    row.Set("windowId", WindowIdValue(task.window));
    row.Set("ownership", OwnershipWire(task.ownership));
    row.Set("status", task.status);
    row.Set("caption", task.caption);
    row.Set("persistent", task.persistent);
    // Linux has no console the user types into.
    row.Set("pendingUserMessages", 0);
    row.Set("agentName", task.agent_name);
    if (task.ownership == AgentOwnership::kUser || task.deadline_ms == 0) {
      row.Set("keepAliveRemainingSeconds", base::Value());
    } else {
      const int64_t left_ms = std::max<int64_t>(0, task.deadline_ms - now_ms);
      row.Set("keepAliveRemainingSeconds",
              static_cast<int>((left_ms + 500) / 1000));
    }
    list.Append(std::move(row));
  }
  base::DictValue out;
  out.Set("tasks", std::move(list));
  out.Set("transcriptMirror", false);
  return Write(std::move(out));
}

std::string AgentProfileListJson(const std::vector<ProfileInfo>& profiles,
                                 const std::vector<std::string>& disallowed) {
  base::ListValue list;
  for (const ProfileInfo& profile : profiles) {
    base::DictValue row;
    row.Set("profileId", profile.id);
    row.Set("displayName", profile.name);
    row.Set("agentSpacesAllowed",
            std::find(disallowed.begin(), disallowed.end(), profile.id) ==
                disallowed.end());
    list.Append(std::move(row));
  }
  base::DictValue out;
  out.Set("profiles", std::move(list));
  return Write(std::move(out));
}

std::string AgentAppInfoJson(bool canary_channel) {
  base::DictValue out;
  out.Set("name", "Phi Browser");
  out.Set("version", kPhiVersion);
  out.Set("channel", canary_channel ? "canary" : "stable");
  out.Set("buildNumber", kPhiBuild);
  return Write(std::move(out));
}

AgentTabGroupPayload ReadAgentTabGroupPayload(std::string_view payload_json) {
  AgentTabGroupPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.is_object = true;
  const auto text = [&dict](const char* key) -> std::optional<std::string> {
    const std::string* value = dict->FindString(key);
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };
  out.task_id = text("taskId");
  out.space_id = text("spaceId");
  out.window_id = ReadWindowId(*dict);
  out.token = text("token");
  out.title = text("title");
  out.color = text("color");
  out.collapsed = dict->FindBool("collapsed");
  if (const base::ListValue* list = dict->FindList("tabIds")) {
    std::vector<int32_t> ids;
    for (const base::Value& value : *list) {
      if (!value.is_int()) {
        return out;
      }
      ids.push_back(value.GetInt());
    }
    out.tab_ids = std::move(ids);
  }
  return out;
}

std::string AgentTabGroupListJson(
    const std::vector<AgentTabGroupEntry>& groups) {
  base::ListValue list;
  for (const AgentTabGroupEntry& group : groups) {
    base::ListValue tab_ids;
    for (int32_t id : group.tab_ids) {
      tab_ids.Append(id);
    }
    base::DictValue row;
    row.Set("token", group.token);
    row.Set("title", group.title);
    row.Set("color", group.color);
    row.Set("collapsed", group.collapsed);
    row.Set("tabIds", std::move(tab_ids));
    list.Append(std::move(row));
  }
  base::DictValue out;
  out.Set("groups", std::move(list));
  return Write(std::move(out));
}

std::string AgentTabGroupTokenJson(const std::string& token) {
  base::DictValue out;
  out.Set("token", token);
  return Write(std::move(out));
}

AgentSplitPayload ReadAgentSplitPayload(std::string_view payload_json) {
  AgentSplitPayload out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.is_object = true;
  const auto text = [&dict](const char* key) -> std::optional<std::string> {
    const std::string* value = dict->FindString(key);
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };
  out.task_id = text("taskId");
  out.space_id = text("spaceId");
  out.window_id = ReadWindowId(*dict);
  out.split_id = text("splitId");
  out.layout = text("layout");
  out.ratio = dict->FindDouble("ratio");
  if (const base::ListValue* list = dict->FindList("tabIds")) {
    std::vector<int32_t> ids;
    for (const base::Value& value : *list) {
      if (!value.is_int()) {
        ids.clear();
        break;
      }
      ids.push_back(value.GetInt());
    }
    if (ids.size() == list->size()) {
      out.tab_ids = std::move(ids);
    }
  }
  const std::optional<int> primary = dict->FindInt("primaryTabId");
  const std::optional<int> secondary = dict->FindInt("secondaryTabId");
  if (!out.tab_ids && primary && secondary) {
    out.tab_ids = std::vector<int32_t>{*primary, *secondary};
  }
  if (const base::ListValue* list = dict->FindList("fractions")) {
    std::vector<double> shares;
    for (const base::Value& value : *list) {
      if (!value.is_int() && !value.is_double()) {
        return out;
      }
      shares.push_back(value.GetDouble());
    }
    out.fractions = std::move(shares);
  }
  return out;
}

std::string AgentSplitListJson(const std::vector<AgentSplitEntry>& splits) {
  base::ListValue list;
  for (const AgentSplitEntry& split : splits) {
    base::ListValue tab_ids;
    for (int32_t id : split.tab_ids) {
      tab_ids.Append(id);
    }
    base::ListValue fractions;
    for (double share : split.fractions) {
      fractions.Append(share);
    }
    base::DictValue row;
    row.Set("splitId", split.split_id);
    row.Set("paneCount", static_cast<int>(split.tab_ids.size()));
    if (split.tab_ids.size() >= 2) {
      row.Set("primaryTabId", split.tab_ids[0]);
      row.Set("secondaryTabId", split.tab_ids[1]);
    }
    row.Set("tabIds", std::move(tab_ids));
    row.Set("layout", split.horizontal ? "horizontal" : "vertical");
    if (!split.fractions.empty()) {
      row.Set("ratio", split.fractions[0]);
    }
    row.Set("fractions", std::move(fractions));
    list.Append(std::move(row));
  }
  base::DictValue out;
  out.Set("splits", std::move(list));
  return Write(std::move(out));
}

std::string AgentSplitIdJson(const std::string& split_id) {
  base::DictValue out;
  out.Set("splitId", split_id);
  return Write(std::move(out));
}

std::string AgentDownloadListJson(std::string_view framework_json) {
  std::optional<base::Value> rows =
      base::JSONReader::Read(framework_json, base::JSON_PARSE_RFC);
  base::DictValue out;
  out.Set("downloads", rows && rows->is_list()
                           ? std::move(*rows)
                           : base::Value(base::ListValue()));
  return Write(std::move(out));
}

AgentDownloadPayload ReadAgentDownloadPayload(std::string_view payload_json) {
  AgentDownloadPayload out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.is_object = true;
  const auto text = [&dict](const char* key) -> std::optional<std::string> {
    const std::string* value = dict->FindString(key);
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };
  out.task_id = text("taskId");
  out.space_id = text("spaceId");
  out.window_id = ReadWindowId(*dict);
  out.guid = text("guid");
  return out;
}

std::optional<std::string> AgentDownloadJson(std::string_view framework_json,
                                             const std::string& guid) {
  const std::optional<base::Value> rows =
      base::JSONReader::Read(framework_json, base::JSON_PARSE_RFC);
  const base::ListValue* list = rows ? rows->GetIfList() : nullptr;
  if (!list) {
    return std::nullopt;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* row = value.GetIfDict();
    const std::string* id = row ? row->FindString("guid") : nullptr;
    if (id && *id == guid) {
      base::DictValue out;
      out.Set("download", row->Clone());
      return Write(std::move(out));
    }
  }
  return std::nullopt;
}

std::string AgentDownloadGuidJson(const std::string& guid) {
  base::DictValue out;
  out.Set("guid", guid);
  return Write(std::move(out));
}

std::string AgentCapabilitiesJson(const AgentPrincipal& principal) {
  base::DictValue out;
  out.Set("protocol", principal.protocol);
  out.Set("capabilityId", principal.capability_id);
  base::ListValue capabilities;
  for (const CapabilityName& row : kCapabilityNames) {
    if (principal.capabilities & row.bit) {
      capabilities.Append(row.name);
    }
  }
  out.Set("capabilities", std::move(capabilities));
  base::ListValue tasks;
  for (const std::string& task : principal.tasks) {
    tasks.Append(task);
  }
  out.Set("tasks", std::move(tasks));
  // No Space is granted yet.
  out.Set("grantedSpaces", base::ListValue());
  base::ListValue verbs;
  std::string_view previous;
  for (const AgentVerbSpec& spec : AgentVerbTable()) {
    // Two rows can share a name (a selector tells them apart): once.
    if (spec.name != previous && MayCallAgentVerb(spec, principal)) {
      verbs.Append(spec.name);
      previous = spec.name;
    }
  }
  out.Set("verbs", std::move(verbs));
  base::ListValue codes;
  for (std::string_view name : AgentErrorCodeNames()) {
    codes.Append(name);
  }
  out.Set("errorCodes", std::move(codes));
  return Write(std::move(out));
}

std::optional<AgentNotificationRequest> ReadAgentNotificationPayload(
    std::string_view payload_json) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* title = dict->FindString("title");
  const std::string* message = dict->FindString("message");
  if (!title || !message) {
    return std::nullopt;
  }
  AgentNotificationRequest request;
  request.title = *title;
  request.message = *message;
  if (const base::Value* button = dict->Find("buttonTitle");
      button && !button->is_none()) {
    if (!button->is_string()) {
      return std::nullopt;
    }
    request.button_title = button->GetString();
  }
  if (const base::Value* expires = dict->Find("expiresInSeconds");
      expires && !expires->is_none()) {
    if (expires->is_int()) {
      request.expires_in_seconds = expires->GetInt();
    } else if (expires->is_double()) {
      // Swift decodes an Int from a JSON number only when it is whole and
      // fits.
      const double seconds = expires->GetDouble();
      if (seconds != std::floor(seconds) ||
          seconds < std::numeric_limits<int>::min() ||
          seconds > std::numeric_limits<int>::max()) {
        return std::nullopt;
      }
      request.expires_in_seconds = static_cast<int>(seconds);
    } else {
      return std::nullopt;
    }
  }
  return request;
}

std::string AgentNotificationIdJson(const std::string& id) {
  base::DictValue out;
  out.Set("notificationId", id);
  return Write(std::move(out));
}

std::string AgentNotificationResponseJson(const std::string& id,
                                          AgentNotificationDecision decision) {
  base::DictValue out;
  out.Set("notificationId", id);
  out.Set("decision", AgentNotificationDecisionName(decision));
  return Write(std::move(out));
}

}  // namespace phi_client
