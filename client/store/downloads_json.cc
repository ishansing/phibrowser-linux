// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ParseDownloadList and ParseDownloadExtras (client/downloads_model.h). They
// sit in client/store because they read the framework's JSON with the core's
// reader, whose include roots only that directory is compiled with.

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/downloads_model.h"

namespace phi_client {

namespace {

// A JSON number (the framework writes doubles and ints alike), or nullopt.
std::optional<double> Number(const base::DictValue& entry, const char* key) {
  const base::Value* value = entry.Find(key);
  if (!value) {
    return std::nullopt;
  }
  if (value->is_int()) {
    return value->GetInt();
  }
  if (value->is_double() && std::isfinite(value->GetDouble())) {
    return value->GetDouble();
  }
  return std::nullopt;
}

bool Flag(const base::DictValue& entry, const char* key) {
  const std::optional<bool> value = entry.FindBool(key);
  return value.value_or(false);
}

std::string Text(const base::DictValue& entry, const char* key) {
  const std::string* value = entry.FindString(key);
  return value ? *value : std::string();
}

std::optional<DownloadState> StateOf(const std::string& state) {
  if (state == "in_progress") {
    return DownloadState::kInProgress;
  }
  if (state == "complete") {
    return DownloadState::kComplete;
  }
  if (state == "cancelled") {
    return DownloadState::kCancelled;
  }
  if (state == "interrupted") {
    return DownloadState::kInterrupted;
  }
  return std::nullopt;
}

// The one place a danger value is read; nothing at all is normal.
std::optional<DownloadDanger> DangerOf(const std::string& danger) {
  if (danger.empty() || danger == "normal") {
    return DownloadDanger::kNormal;
  }
  if (danger == "scanning") {
    return DownloadDanger::kScanning;
  }
  if (danger == "warning") {
    return DownloadDanger::kWarning;
  }
  if (danger == "blocked") {
    return DownloadDanger::kBlocked;
  }
  if (danger == "policyBlocked") {
    return DownloadDanger::kPolicyBlocked;
  }
  return std::nullopt;
}

const base::ListValue* ListOf(const std::optional<base::Value>& root) {
  return root ? root->GetIfList() : nullptr;
}

}  // namespace

std::vector<DownloadRow> ParseDownloadList(std::string_view json) {
  std::vector<DownloadRow> rows;
  const std::optional<base::Value> root =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::ListValue* list = ListOf(root);
  if (!list) {
    return rows;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry) {
      continue;
    }
    const std::optional<double> id = Number(*entry, "id");
    const std::optional<DownloadState> state = StateOf(Text(*entry, "state"));
    const std::optional<DownloadDanger> danger =
        DangerOf(Text(*entry, "danger"));
    if (!id || *id < 1 || *id > 4294967295.0 || *id != std::floor(*id) ||
        !state || !danger) {
      continue;
    }
    DownloadRow row;
    row.id = static_cast<uint32_t>(*id);
    row.name = Text(*entry, "name");
    row.url = Text(*entry, "url");
    row.host = Text(*entry, "host");
    row.path = Text(*entry, "path");
    row.state = *state;
    row.paused = Flag(*entry, "paused");
    row.received = Number(*entry, "received").value_or(0);
    row.total = Number(*entry, "total").value_or(0);
    row.speed = Number(*entry, "speed").value_or(0);
    const double end = Number(*entry, "endTime").value_or(0);
    // A null time comes as a negative number (seconds before 1970).
    row.end_time = end > 0 && end < 1e15 ? static_cast<int64_t>(end) : 0;
    const std::optional<bool> exists = entry->FindBool("exists");
    row.exists = exists.value_or(true);
    row.danger = *danger;
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<DownloadExtra> ParseDownloadExtras(std::string_view json) {
  std::vector<DownloadExtra> extras;
  const std::optional<base::Value> root =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::ListValue* list = ListOf(root);
  if (!list) {
    return extras;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry) {
      continue;
    }
    DownloadExtra extra;
    extra.url = Text(*entry, "url");
    extra.target_path = Text(*entry, "targetPath");
    extra.mime = Text(*entry, "mimeType");
    const double start = Number(*entry, "startTime").value_or(0);
    extra.start_ms =
        start > 0 && start < 1e17 ? static_cast<int64_t>(start) : 0;
    extra.can_resume = Flag(*entry, "canResume");
    extra.insecure = Flag(*entry, "insecure");
    extras.push_back(std::move(extra));
  }
  return extras;
}

}  // namespace phi_client
