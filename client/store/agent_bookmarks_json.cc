// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The JSON of agentSpace.bookmarks.* (client/agent_bookmarks.h), here because
// it reads and writes JSON with the core's base.

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/agent_bookmarks.h"
#include "client/bookmark_store.h"

namespace phi_client {

namespace {

// Swift's `obj[key] as? String`: the value when it is a string.
std::optional<std::string> StringMember(const base::DictValue& dict,
                                        std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

// Mac guards a corrupt cycle with a depth cap of 20 (MM:1381-1390).
constexpr int kMaxDepth = 20;

using Children = std::map<std::string, std::vector<const BookmarkNode*>>;

base::ListValue NodesUnder(const Children& children,
                           const std::string& parent,
                           int depth) {
  base::ListValue list;
  const auto found = children.find(parent);
  if (found == children.end()) {
    return list;
  }
  int index = 0;
  for (const BookmarkNode* node : found->second) {
    base::DictValue row;
    row.Set("guid", node->guid);
    row.Set("title", node->title);
    row.Set("index", index++);
    row.Set("isFolder", node->folder);
    if (node->folder) {
      row.Set("children", depth < kMaxDepth
                              ? NodesUnder(children, node->guid, depth + 1)
                              : base::ListValue());
    } else {
      row.Set("url", node->url);
      if (!node->panes.empty()) {
        row.Set("secondaryUrl", node->panes.front().url);
      }
    }
    list.Append(std::move(row));
  }
  return list;
}

std::string Write(base::DictValue answer) {
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(answer)), &json);
  return json;
}

}  // namespace

AgentBookmarkPayload ReadAgentBookmarkPayload(std::string_view payload_json) {
  AgentBookmarkPayload payload;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return payload;
  }
  payload.is_object = true;
  payload.space_id = StringMember(*dict, "spaceId");
  payload.url = StringMember(*dict, "url");
  payload.title = StringMember(*dict, "title");
  payload.parent_guid = StringMember(*dict, "parentGuid");
  payload.guid = StringMember(*dict, "guid");
  return payload;
}

std::string AgentBookmarkListJson(const std::string& space_id,
                                  const std::string& profile_id,
                                  const std::vector<BookmarkNode>& nodes) {
  // Nodes come parents first, siblings in order.
  Children children;
  for (const BookmarkNode& node : nodes) {
    children[node.parent].push_back(&node);
  }
  base::DictValue answer;
  answer.Set("spaceId", space_id);
  answer.Set("profileId", profile_id);
  answer.Set("bookmarks", NodesUnder(children, std::string(), 0));
  return Write(std::move(answer));
}

std::string AgentBookmarkGuidJson(const std::string& guid) {
  base::DictValue answer;
  answer.Set("guid", guid);
  return Write(std::move(answer));
}

std::string AgentBookmarkSpaceJson(const std::string& space_id) {
  base::DictValue answer;
  answer.Set("spaceId", space_id);
  return Write(std::move(answer));
}

}  // namespace phi_client
