// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The JSON of agentSpace.profiles.* (client/agent_profiles.h), here because
// it reads and writes JSON with the core's base.

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_profiles.h"

namespace phi_client {

namespace {

// Swift's `obj[key] as? String`: the value when it is a string.
std::optional<std::string> StringMember(const base::DictValue& dict,
                                        std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

// Swift's `obj[key] as? Bool ?? false` on a JSON value: true for true and
// for the number 1 (an NSNumber bridges to Bool only for 0 and 1).
bool TrueMember(const base::DictValue& dict, std::string_view key) {
  const base::Value* value = dict.Find(key);
  if (!value) {
    return false;
  }
  if (value->is_bool()) {
    return value->GetBool();
  }
  return (value->is_int() || value->is_double()) && value->GetDouble() == 1.0;
}

}  // namespace

AgentProfilePayload ReadAgentProfilePayload(std::string_view payload_json) {
  AgentProfilePayload payload;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return payload;
  }
  payload.is_object = true;
  payload.profile_id = StringMember(*dict, "profileId");
  payload.display_name = StringMember(*dict, "displayName");
  payload.agent_only = TrueMember(*dict, "agentOnly");
  return payload;
}

std::string AgentProfileCreatedJson(const std::string& profile_id,
                                    bool agent_only) {
  base::DictValue answer;
  answer.Set("profileId", profile_id);
  answer.Set("agentOnly", agent_only);
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(answer)), &json);
  return json;
}

}  // namespace phi_client
