// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/agent_page_theme.h"

namespace phi_client {

std::optional<AgentPageCdpMessage> ParseAgentPageCdpMessage(
    std::string_view json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  AgentPageCdpMessage message;
  message.id = dict->FindInt("id");
  if (const std::string* method = dict->FindString("method")) {
    message.method = *method;
  }
  if (const base::DictValue* params = dict->FindDict("params")) {
    if (const std::string* session = params->FindString("sessionId")) {
      message.param_session_id = *session;
    }
    if (const base::DictValue* info = params->FindDict("targetInfo")) {
      if (const std::string* type = info->FindString("type")) {
        message.target_type = *type;
      }
    }
  }
  if (const base::DictValue* result = dict->FindDict("result")) {
    if (const std::string* identifier = result->FindString("identifier")) {
      message.identifier = *identifier;
    }
  }
  return message;
}

}  // namespace phi_client
