// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The JSON of agentSpace.pinnedTabs.* (client/agent_pinned_tabs.h), here
// because it reads and writes JSON with the core's base.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_pinned_tabs.h"
#include "client/pinned_tabs.h"

namespace phi_client {

namespace {

// Swift's `obj[key] as? String`: the value when it is a string.
std::optional<std::string> StringMember(const base::DictValue& dict,
                                        std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

std::string Write(base::DictValue answer) {
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(answer)), &json);
  return json;
}

}  // namespace

AgentPinnedTabPayload ReadAgentPinnedTabPayload(std::string_view payload_json) {
  AgentPinnedTabPayload payload;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return payload;
  }
  payload.is_object = true;
  payload.profile_id = StringMember(*dict, "profileId");
  payload.space_id = StringMember(*dict, "spaceId");
  payload.guid = StringMember(*dict, "guid");
  payload.url = StringMember(*dict, "url");
  payload.title = StringMember(*dict, "title");
  return payload;
}

std::string AgentPinnedTabListJson(const std::vector<PinRecord>& records,
                                   const std::string& profile_id,
                                   const std::string& space_id) {
  base::ListValue list;
  int index = 0;
  for (const PinRecord& record : records) {
    base::DictValue row;
    row.Set("guid", record.guid);
    row.Set("url", record.url);
    row.Set("title", record.title);
    row.Set("index", index++);
    row.Set("profileId", profile_id);
    row.Set("spaceId", space_id);
    list.Append(std::move(row));
  }
  base::DictValue answer;
  answer.Set("pinnedTabs", std::move(list));
  return Write(std::move(answer));
}

std::string AgentPinnedTabAddJson(const std::string& guid,
                                  const std::string& profile_id,
                                  const std::string& space_id) {
  base::DictValue answer;
  answer.Set("guid", guid);
  answer.Set("profileId", profile_id);
  answer.Set("spaceId", space_id);
  return Write(std::move(answer));
}

}  // namespace phi_client
