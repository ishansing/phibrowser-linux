// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The JSON of agentSpace.urlRules.* (client/agent_url_rules.h), here because
// it reads and writes JSON with the core's base.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_url_rules.h"
#include "client/url_rule_store.h"

namespace phi_client {

namespace {

// Swift's `obj[key] as? String`: the value when it is a string.
std::optional<std::string> StringMember(const base::DictValue& dict,
                                        std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

// Swift's `obj[key] as? Bool` on a JSON value: a bool, or the numbers 0 and
// 1 (an NSNumber bridges to Bool only then).
std::optional<bool> BoolMember(const base::DictValue& dict,
                               std::string_view key) {
  const base::Value* value = dict.Find(key);
  if (!value) {
    return std::nullopt;
  }
  if (value->is_bool()) {
    return value->GetBool();
  }
  if (!value->is_int() && !value->is_double()) {
    return std::nullopt;
  }
  const double number = value->GetDouble();  // An int reads as a double too.
  if (number != 0.0 && number != 1.0) {
    return std::nullopt;
  }
  return number == 1.0;
}

}  // namespace

AgentUrlRulePayload ReadAgentUrlRulePayload(std::string_view payload_json) {
  AgentUrlRulePayload payload;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return payload;
  }
  payload.is_object = true;
  payload.id = StringMember(*dict, "id");
  payload.space_id = StringMember(*dict, "spaceId");
  payload.host = StringMember(*dict, "host");
  payload.has_path_prefix = dict->contains("pathPrefix");
  payload.path_prefix = StringMember(*dict, "pathPrefix");
  payload.ask = BoolMember(*dict, "ask");
  return payload;
}

std::string AgentUrlRuleListJson(const std::vector<UrlRule>& rules) {
  base::ListValue list;
  for (const UrlRule& rule : rules) {
    base::DictValue row;
    row.Set("id", rule.id);
    row.Set("spaceId", rule.space_id);
    row.Set("host", rule.host);
    if (rule.path_prefix) {
      row.Set("pathPrefix", *rule.path_prefix);
    } else {
      row.Set("pathPrefix", base::Value());
    }
    row.Set("ask", rule.ask);
    row.Set("sortOrder", rule.sort_order);
    list.Append(std::move(row));
  }
  base::DictValue answer;
  answer.Set("rules", std::move(list));
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(answer)), &json);
  return json;
}

}  // namespace phi_client
