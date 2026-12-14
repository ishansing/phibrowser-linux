// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_space_management.h"

namespace phi_client {

namespace {

std::optional<std::string> StringField(const base::DictValue& dict,
                                       std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

std::string Write(const base::DictValue& dict) {
  std::string json;
  base::JSONWriter::Write(dict, &json);
  return json;
}

}  // namespace

AgentSpacePayload ReadAgentSpacePayload(std::string_view payload_json) {
  AgentSpacePayload out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.valid = true;
  out.space_id = StringField(*dict, "spaceId");
  out.name = StringField(*dict, "name");
  out.theme_id = StringField(*dict, "themeId");
  out.color_hex = StringField(*dict, "colorHex");
  out.icon_name = StringField(*dict, "iconName");
  out.profile_id = StringField(*dict, "profileId");
  out.activate = dict->FindBool("activate").value_or(false);
  return out;
}

std::string AgentSpaceCreatedJson(const std::string& space_id,
                                  const std::string& profile_id,
                                  const std::string& theme_id,
                                  const std::string& icon_name) {
  base::DictValue out;
  out.Set("spaceId", space_id);
  out.Set("profileId", profile_id);
  out.Set("themeId", theme_id);
  out.Set("iconName", icon_name);
  return Write(out);
}

std::string AgentSpaceUpdatedJson(const std::string& theme_id,
                                  const std::optional<std::string>& icon_name) {
  base::DictValue out;
  out.Set("themeId", theme_id);
  if (icon_name) {
    out.Set("iconName", *icon_name);
  }
  return Write(out);
}

}  // namespace phi_client
