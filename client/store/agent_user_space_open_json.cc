// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space_open_json.h"

#include <climits>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

AgentSpaceOpenPayload ReadAgentSpaceOpenPayload(std::string_view payload_json) {
  AgentSpaceOpenPayload out;
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.is_object = true;
  if (const std::string* space = dict->FindString("spaceId")) {
    out.space_id = *space;
  }
  if (const std::string* url = dict->FindString("url")) {
    out.url = *url;
  }
  out.activate = dict->FindBool("activate");
  // A Browser id is a JSON number; an integral double counts (ids above
  // 2^31 arrive as doubles).
  if (const base::Value* window = dict->Find("windowId")) {
    if (window->is_int()) {
      out.window_id = window->GetInt();
    } else if (window->is_double()) {
      const double value = window->GetDouble();
      // In range first (NaN fails both), so the cast is defined.
      if (value > -9.0e15 && value < 9.0e15 &&
          static_cast<double>(static_cast<int64_t>(value)) == value) {
        out.window_id = static_cast<int64_t>(value);
      }
    }
  }
  return out;
}

std::string AgentSpaceOpenAnswerJson(int64_t window,
                                     std::optional<bool> window_opened) {
  base::DictValue answer;
  // An int when it fits, as agentSpace.create's (agent_json.cc
  // WindowIdValue).
  if (window >= INT32_MIN && window <= INT32_MAX) {
    answer.Set("windowId", static_cast<int>(window));
  } else {
    answer.Set("windowId", static_cast<double>(window));
  }
  if (window_opened) {
    answer.Set("windowOpened", *window_opened);
  }
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(answer)), &json);
  return json;
}

}  // namespace phi_client
