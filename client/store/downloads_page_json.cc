// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads page channel's JSON (client/downloads_page_json.h). It sits
// in client/store because it reads JSON with the core's reader, whose
// include roots only that directory is compiled with.

#include "client/downloads_page_json.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

namespace {

// ProfileDownloadAction's verbs (phi_linux_shell_api.h, rule 60).
constexpr std::array<std::string_view, 8> kVerbs = {"pause",
                                                    "resume",
                                                    "cancel",
                                                    "remove",
                                                    "open",
                                                    "show",
                                                    "validate-dangerous",
                                                    "validate-insecure"};

// The names of kPhiDownloadCreated (0) ... kPhiDownloadOpened (9).
constexpr std::array<std::string_view, 10> kEvents = {
    "created", "updated", "completed", "cancelled", "interrupted",
    "paused",  "resumed", "removed",   "destroyed", "opened"};
constexpr int32_t kEventRemoved = 7;
constexpr int32_t kEventDestroyed = 8;

// Download state complete (rule 60: 1).
constexpr int kStateComplete = 1;

// Times in ms since 1970 are written as whole numbers, not as 1.7e+12.
std::string Write(const base::Value& value) {
  std::string json;
  base::JSONWriter::WriteWithOptions(
      value, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION, &json);
  return json;
}

base::DictValue Envelope(std::string_view type) {
  base::DictValue message;
  message.Set("v", kDownloadsPageProtocolVersion);
  message.Set("type", std::string(type));
  return message;
}

std::optional<base::ListValue> ReadList(std::string_view json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_list()) {
    return std::nullopt;
  }
  return std::move(*value).TakeList();
}

std::optional<base::ListValue> ReadObjects(std::string_view json) {
  std::optional<base::ListValue> list = ReadList(json);
  if (!list) {
    return std::nullopt;
  }
  for (const base::Value& item : *list) {
    if (!item.is_dict()) {
      return std::nullopt;
    }
  }
  return list;
}

std::optional<base::ListValue> ReadStrings(std::string_view json) {
  std::optional<base::ListValue> list = ReadList(json);
  if (!list) {
    return std::nullopt;
  }
  for (const base::Value& item : *list) {
    if (!item.is_string()) {
      return std::nullopt;
    }
  }
  return list;
}

base::ListValue StringList(const std::vector<std::string>& strings) {
  base::ListValue list;
  for (const std::string& text : strings) {
    list.Append(text);
  }
  return list;
}

// Mac's check covers the items a complete download whose file it may show
// (DownloadsManager.swift:426, canShowInFolder as built at :161).
const std::string* CheckedPath(const base::DictValue& item) {
  const std::optional<int> state = item.FindInt("state");
  const std::optional<bool> show = item.FindBool("canShowInFolder");
  const std::optional<bool> removed = item.FindBool("fileExternallyRemoved");
  const std::string* path = item.FindString("targetFilePath");
  if (state != kStateComplete || !show.value_or(false) ||
      removed.value_or(false) || !path || path->empty()) {
    return nullptr;
  }
  return path;
}

bool ReadQuery(const base::DictValue& message, DownloadsPageMessage* out) {
  const base::Value* request = message.Find("request");
  if (!request || !(request->is_int() || request->is_double())) {
    return false;
  }
  const double number =
      request->is_int() ? request->GetInt() : request->GetDouble();
  if (!(number >= 1) || number != std::floor(number) || number > 9e15) {
    return false;
  }
  const base::ListValue* ids = message.FindList("profileIds");
  if (!ids) {
    return false;
  }
  out->type = DownloadsPageMessage::Type::kQuery;
  out->request = static_cast<int64_t>(number);
  for (const base::Value& id : *ids) {
    if (!id.is_string()) {
      return false;
    }
    out->profile_ids.push_back(id.GetString());
  }
  return true;
}

bool ReadAction(const base::DictValue& message, DownloadsPageMessage* out) {
  const std::string* profile = message.FindString("profileId");
  const std::string* guid = message.FindString("guid");
  const std::string* action = message.FindString("action");
  if (!profile || profile->empty() || !guid || guid->empty() || !action) {
    return false;
  }
  bool known = false;
  for (std::string_view verb : kVerbs) {
    known = known || verb == *action;
  }
  if (!known) {
    return false;
  }
  out->type = DownloadsPageMessage::Type::kAction;
  out->profile_id = *profile;
  out->guid = *guid;
  out->action = *action;
  return true;
}

}  // namespace

std::optional<DownloadsPageMessage> ParseDownloadsPageMessage(
    std::string_view json) {
  std::optional<base::DictValue> message =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!message || message->FindInt("v") != kDownloadsPageProtocolVersion) {
    return std::nullopt;
  }
  const std::string* type = message->FindString("type");
  DownloadsPageMessage out;
  if (type && *type == "downloads_query" && ReadQuery(*message, &out)) {
    return out;
  }
  if (type && *type == "downloads_action" && ReadAction(*message, &out)) {
    return out;
  }
  return std::nullopt;
}

std::string ProfileIdsJson(const std::vector<std::string>& ids) {
  return Write(base::Value(StringList(ids)));
}

std::string DownloadsProfilesMessage(
    const std::vector<DownloadsProfile>& profiles) {
  base::ListValue list;
  for (const DownloadsProfile& profile : profiles) {
    base::DictValue entry;
    entry.Set("id", profile.id);
    entry.Set("name", profile.name);
    list.Append(std::move(entry));
  }
  base::DictValue message = Envelope("downloads_profiles");
  message.Set("profiles", std::move(list));
  return Write(base::Value(std::move(message)));
}

std::vector<std::string> CompletedFilePaths(std::string_view items_json) {
  std::vector<std::string> paths;
  const std::optional<base::ListValue> items = ReadObjects(items_json);
  if (!items) {
    return paths;
  }
  for (const base::Value& item : *items) {
    if (const std::string* path = CheckedPath(item.GetDict())) {
      paths.push_back(*path);
    }
  }
  return paths;
}

std::string DownloadsReplyMessage(int64_t request,
                                  std::string_view items_json,
                                  std::string_view failed_json,
                                  const std::set<std::string>& missing,
                                  const std::vector<std::string>& asked) {
  std::optional<base::ListValue> items = ReadObjects(items_json);
  std::optional<base::ListValue> failed = ReadStrings(failed_json);
  if (!items || !failed) {
    items = base::ListValue();
    failed = StringList(asked);
  }
  for (base::Value& item : *items) {
    base::DictValue& dict = item.GetDict();
    const std::string* path = CheckedPath(dict);
    if (path && missing.count(*path) != 0) {
      // DownloadsManager.swift:437-442.
      dict.Set("canShowInFolder", false);
      dict.Set("canOpenDownload", false);
    }
  }
  base::DictValue message = Envelope("downloads_reply");
  // A request number is a whole number below 2^53 (ReadQuery).
  if (request <= std::numeric_limits<int>::max()) {
    message.Set("request", static_cast<int>(request));
  } else {
    message.Set("request", static_cast<double>(request));
  }
  message.Set("items", std::move(*items));
  message.Set("failed", std::move(*failed));
  return Write(base::Value(std::move(message)));
}

std::optional<std::string> DownloadsEventMessage(std::string_view profile_id,
                                                 std::string_view guid,
                                                 int32_t event,
                                                 std::string_view item_json) {
  if (event < 0 || event >= static_cast<int32_t>(kEvents.size())) {
    return std::nullopt;
  }
  base::Value item;
  if (event != kEventRemoved && event != kEventDestroyed) {
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(item_json, base::JSON_PARSE_RFC);
    if (!dict) {
      return std::nullopt;
    }
    item = base::Value(std::move(*dict));
  }
  base::DictValue message = Envelope("downloads_event");
  message.Set("profileId", std::string(profile_id));
  message.Set("guid", std::string(guid));
  message.Set("event", std::string(kEvents[static_cast<size_t>(event)]));
  message.Set("item", std::move(item));
  return Write(base::Value(std::move(message)));
}

}  // namespace phi_client
