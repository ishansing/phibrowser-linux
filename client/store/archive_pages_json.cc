// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Archived Tabs channel's JSON (client/archive_pages_json.h). It sits in
// client/store because it reads JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include "client/archive_pages_json.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/history_page_json.h"

namespace phi_client {

namespace {

std::optional<double> Number(const base::DictValue& dict,
                             std::string_view key) {
  const base::Value* value = dict.Find(key);
  if (!value || !(value->is_int() || value->is_double())) {
    return std::nullopt;
  }
  const double number = value->is_int() ? value->GetInt() : value->GetDouble();
  return std::isfinite(number) ? std::optional<double>(number) : std::nullopt;
}

bool ReadString(const base::DictValue& dict,
                std::string_view key,
                std::string* out) {
  const std::string* value = dict.FindString(key);
  if (!value) {
    return false;
  }
  *out = *value;
  return true;
}

bool ReadNumber(const base::DictValue& dict,
                std::string_view key,
                double* out) {
  const std::optional<double> value = Number(dict, key);
  if (!value) {
    return false;
  }
  *out = *value;
  return true;
}

// The members every answer starts with.
base::DictValue Answer(const char* type, int64_t id) {
  base::DictValue message;
  message.Set("v", kHistoryPageProtocolVersion);
  message.Set("type", type);
  // An integer where it fits one, as the page sent it.
  if (id <= 2147483647) {
    message.Set("id", static_cast<int>(id));
  } else {
    message.Set("id", static_cast<double>(id));
  }
  return message;
}

// The members both replies with a status start with.
base::DictValue Reply(const char* type, int64_t id, int status) {
  base::DictValue message = Answer(type, id);
  message.Set("status", status);
  return message;
}

std::string Written(base::DictValue message) {
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(message)), &json);
  return json;
}

base::ListValue Strings(const std::vector<std::string>& strings) {
  base::ListValue list;
  for (const std::string& text : strings) {
    list.Append(text);
  }
  return list;
}

base::DictValue ItemValue(const ArchiveItem& item) {
  base::DictValue value;
  value.Set("id", item.id);
  value.Set("time", item.time);
  base::ListValue members;
  for (const ArchiveItem::Member& member : item.members) {
    base::DictValue entry;
    entry.Set("title", member.title);
    entry.Set("url", member.url);
    members.Append(std::move(entry));
  }
  value.Set("members", std::move(members));
  value.Set("spaceId", item.space_id);
  value.Set("spaceName", item.space_name);
  value.Set("spaceAvailable", item.space_available);
  value.Set("layout", item.layout);
  return value;
}

}  // namespace

std::optional<ArchivePageRequest> ParseArchivePageRequest(
    std::string_view json) {
  std::optional<base::DictValue> message =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!message || message->FindInt("v") != kHistoryPageProtocolVersion) {
    return std::nullopt;
  }
  const std::string* type = message->FindString("type");
  const std::optional<double> id = Number(*message, "id");
  if (!type || !id || !(*id >= 1) || *id != std::floor(*id) || *id > 9e15) {
    return std::nullopt;
  }
  ArchivePageRequest request;
  request.id = static_cast<int64_t>(*id);
  if (*type == "archive_delete") {
    request.kind = ArchivePageRequest::Kind::kDelete;
    const base::ListValue* ids = message->FindList("ids");
    if (!ids || ids->empty()) {
      return std::nullopt;
    }
    for (const base::Value& item : *ids) {
      if (!item.is_string()) {
        return std::nullopt;
      }
      request.ids.push_back(item.GetString());
    }
    return request;
  }
  if (*type == "archive_restore") {
    request.kind = ArchivePageRequest::Kind::kRestore;
    const base::ListValue* ids = message->FindList("ids");
    if (!ids || ids->empty() ||
        !ReadString(*message, "space", &request.space) ||
        request.space.empty()) {
      return std::nullopt;
    }
    for (const base::Value& item : *ids) {
      if (!item.is_string()) {
        return std::nullopt;
      }
      request.ids.push_back(item.GetString());
    }
    return request;
  }
  if (*type == "archive_confirm_delete") {
    request.kind = ArchivePageRequest::Kind::kConfirmDelete;
    const std::optional<double> count = Number(*message, "count");
    if (!count || !(*count >= 1) || *count != std::floor(*count) ||
        *count > kMaxArchiveDeletion) {
      return std::nullopt;
    }
    request.count = static_cast<int>(*count);
    return request;
  }
  const base::DictValue* query = message->FindDict("query");
  if (*type != "archive_query" || !query ||
      !ReadString(*query, "keyword", &request.keyword) ||
      !ReadString(*query, "host", &request.host) ||
      !ReadNumber(*query, "begin", &request.begin) ||
      !ReadNumber(*query, "end", &request.end) ||
      !ReadString(*query, "source", &request.source) ||
      !ReadString(*query, "cursor", &request.cursor) ||
      !ReadNumber(*query, "limit", &request.limit)) {
    return std::nullopt;
  }
  return request;
}

std::string ArchiveReplyJson(int64_t id,
                             int status,
                             const ArchiveResult* result,
                             bool bad_host) {
  base::DictValue message = Reply("archive_reply", id, status);
  if (result) {
    base::DictValue value;
    base::ListValue items;
    for (const ArchiveItem& item : result->items) {
      items.Append(ItemValue(item));
    }
    value.Set("archives", std::move(items));
    value.Set("nextCursor", result->next_cursor);
    base::ListValue sources;
    for (const ArchiveSourceSpace& source : result->sources) {
      base::DictValue entry;
      entry.Set("id", source.id);
      entry.Set("name", source.name);
      sources.Append(std::move(entry));
    }
    value.Set("sources", std::move(sources));
    base::ListValue restore_spaces;
    for (const ArchiveSourceSpace& space : result->restore_spaces) {
      base::DictValue entry;
      entry.Set("id", space.id);
      entry.Set("name", space.name);
      restore_spaces.Append(std::move(entry));
    }
    value.Set("restoreSpaces", std::move(restore_spaces));
    message.Set("result", std::move(value));
  } else {
    message.Set("result", base::Value());
  }
  if (bad_host) {
    message.Set("reason", "host");
  }
  return Written(std::move(message));
}

std::string ArchiveDeletedJson(int64_t id,
                               int status,
                               const ArchiveDeletion* result) {
  base::DictValue message = Reply("archive_deleted", id, status);
  if (result) {
    base::DictValue value;
    value.Set("deleted", Strings(result->deleted));
    value.Set("alreadyGone", Strings(result->already_gone));
    value.Set("failed", Strings(result->failed));
    message.Set("result", std::move(value));
  } else {
    message.Set("result", base::Value());
  }
  return Written(std::move(message));
}

std::string ArchiveRestoredJson(int64_t id,
                                std::string_view error,
                                const std::vector<std::string>& restored) {
  base::DictValue message = Answer("archive_restored", id);
  message.Set("restored", Strings(restored));
  message.Set("error", error);
  return Written(std::move(message));
}

}  // namespace phi_client
