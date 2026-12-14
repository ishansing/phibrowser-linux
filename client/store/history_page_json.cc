// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The History page channel's JSON (client/history_page_json.h). It sits in
// client/store because it reads JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include "client/history_page_json.h"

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

namespace phi_client {

namespace {

std::optional<double> Number(const base::DictValue& dict,
                             std::string_view key) {
  const base::Value* value = dict.Find(key);
  if (!value || !(value->is_int() || value->is_double())) {
    return std::nullopt;
  }
  return value->is_int() ? value->GetInt() : value->GetDouble();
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
  if (!value || !std::isfinite(*value)) {
    return false;
  }
  *out = *value;
  return true;
}

// A whole number written as an integer when it fits one, so that the
// framework reads seconds and limits as the page sent them.
base::Value NumberValue(double value) {
  if (value == std::floor(value) && value >= -2147483648.0 &&
      value <= 2147483647.0) {
    return base::Value(static_cast<int>(value));
  }
  return base::Value(value);
}

bool ReadQuery(const base::DictValue& query, HistoryPageRequest* request) {
  if (!ReadString(query, "kind", &request->kind) ||
      (request->kind != "visits" && request->kind != "groups" &&
       request->kind != "groupVisits") ||
      !ReadString(query, "keyword", &request->keyword) ||
      !ReadString(query, "host", &request->host) ||
      !ReadNumber(query, "begin", &request->begin) ||
      !ReadNumber(query, "end", &request->end) ||
      !ReadString(query, "cursor", &request->cursor) ||
      !ReadNumber(query, "limit", &request->limit)) {
    return false;
  }
  if (request->kind == "visits") {
    return true;
  }
  const base::ListValue* days = query.FindList("dayStarts");
  if (!days) {
    return false;
  }
  for (const base::Value& day : *days) {
    if (!(day.is_int() || day.is_double())) {
      return false;
    }
    request->day_starts.push_back(day.is_int() ? day.GetInt()
                                               : day.GetDouble());
  }
  return request->kind == "groups" ||
         ReadString(query, "groupId", &request->group_id);
}

bool ReadAround(const base::DictValue& message, HistoryPageRequest* request) {
  request->kind = "context";
  request->limit = kHistoryContextLimit;
  const std::optional<bool> older = message.FindBool("older");
  if (!older) {
    return false;
  }
  request->older = *older;
  return ReadString(message, "anchor", &request->anchor) &&
         ReadNumber(message, "end", &request->end) &&
         ReadString(message, "cursor", &request->cursor);
}

// A non-empty list of at most kHistoryMaxIds strings.
bool ReadIds(const base::DictValue& message, HistoryPageRequest* request) {
  const base::ListValue* ids = message.FindList("ids");
  if (!ids || ids->empty() ||
      ids->size() > static_cast<size_t>(kHistoryMaxIds)) {
    return false;
  }
  for (const base::Value& id : *ids) {
    if (!id.is_string()) {
      return false;
    }
    request->ids.push_back(id.GetString());
  }
  return true;
}

bool ReadCount(const base::DictValue& message, HistoryPageRequest* request) {
  const std::optional<int> count = message.FindInt("count");
  if (!count || *count < 1 || *count > kHistoryMaxIds) {
    return false;
  }
  request->count = *count;
  return true;
}

bool ReadClear(const base::DictValue& message, HistoryPageRequest* request) {
  const std::optional<int> period = message.FindInt("period");
  const std::optional<bool> site_data = message.FindBool("include_site_data");
  if (!period || *period < 0 || *period > kHistoryLastClearPeriod ||
      !site_data) {
    return false;
  }
  request->period = *period;
  request->include_site_data = *site_data;
  return true;
}

// A non-empty list of pages, each with a url and a title (strings). How many
// may open is HistoryPages' check.
bool ReadPages(const base::DictValue& message, HistoryPageRequest* request) {
  const base::ListValue* pages = message.FindList("pages");
  if (!pages || pages->empty()) {
    return false;
  }
  for (const base::Value& value : *pages) {
    const base::DictValue* page = value.GetIfDict();
    HistoryOpenPage open;
    if (!page || !ReadString(*page, "url", &open.url) ||
        !ReadString(*page, "title", &open.title)) {
      return false;
    }
    request->pages.push_back(std::move(open));
  }
  return true;
}

// A non-empty list of strings. How many may open is HistoryPages' check.
bool ReadUrls(const base::DictValue& message, HistoryPageRequest* request) {
  const base::ListValue* urls = message.FindList("urls");
  if (!urls || urls->empty()) {
    return false;
  }
  for (const base::Value& value : *urls) {
    const std::string* url = value.GetIfString();
    if (!url) {
      return false;
    }
    request->urls.push_back(*url);
  }
  return true;
}

}  // namespace

std::optional<HistoryPageRequest> ParseHistoryPageRequest(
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
  HistoryPageRequest request;
  request.id = static_cast<int64_t>(*id);
  if (*type == "history_query") {
    const base::DictValue* query = message->FindDict("query");
    if (!query || !ReadQuery(*query, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_around") {
    if (!ReadAround(*message, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_delete" || *type == "history_existing") {
    request.kind = *type == "history_delete" ? "delete" : "existing";
    if (!ReadIds(*message, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_confirm_delete") {
    request.kind = "confirm";
    if (!ReadCount(*message, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_clear") {
    request.kind = "clear";
    if (!ReadClear(*message, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_open_here") {
    request.kind = "openHere";
    if (!ReadString(*message, "url", &request.url)) {
      return std::nullopt;
    }
  } else if (*type == "history_open_tabs") {
    request.kind = "openTabs";
    if (!ReadPages(*message, &request)) {
      return std::nullopt;
    }
  } else if (*type == "history_open_window") {
    request.kind = "openWindow";
    if (!ReadUrls(*message, &request)) {
      return std::nullopt;
    }
  } else {
    return std::nullopt;
  }
  return request;
}

std::string HistoryQueryJson(const HistoryPageRequest& request,
                             const std::string& host) {
  base::DictValue query;
  query.Set("kind", request.kind);
  query.Set("cursor", request.cursor);
  query.Set("limit", NumberValue(request.limit));
  query.Set("end", NumberValue(request.end));
  if (request.kind == "context") {
    query.Set("anchorVisitId", request.anchor);
    query.Set("older", request.older);
  } else {
    query.Set("keyword", request.keyword);
    query.Set("host", host);
    query.Set("begin", NumberValue(request.begin));
  }
  if (request.kind == "groups" || request.kind == "groupVisits") {
    base::ListValue days;
    for (double day : request.day_starts) {
      days.Append(NumberValue(day));
    }
    query.Set("dayStarts", std::move(days));
  }
  if (request.kind == "groupVisits") {
    query.Set("groupId", request.group_id);
  }
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(query)), &json);
  return json;
}

std::string HistoryVisitIdsJson(const std::vector<std::string>& ids) {
  base::ListValue list;
  for (const std::string& id : ids) {
    list.Append(id);
  }
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(list)), &json);
  return json;
}

bool IsHistoryPayloadObject(std::string_view text) {
  return base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC).has_value();
}

}  // namespace phi_client
