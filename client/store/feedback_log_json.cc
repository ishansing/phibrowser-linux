// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/feedback_log_json.h"

#include <time.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "base/values.h"

namespace phi_client {

namespace {

// A JSON number that is a whole number (Swift's Int64 decodes only those).
std::optional<int64_t> Whole(const base::Value* value) {
  if (!value || !(value->is_int() || value->is_double())) {
    return std::nullopt;
  }
  if (value->is_int()) {
    return value->GetInt();
  }
  const double d = value->GetDouble();
  if (d >= -9007199254740992.0 && d <= 9007199254740992.0 &&
      static_cast<double>(static_cast<int64_t>(d)) == d) {
    return static_cast<int64_t>(d);
  }
  return std::nullopt;
}

std::string IsoDate(int64_t unix_seconds) {
  const time_t when = static_cast<time_t>(unix_seconds);
  struct tm utc = {};
  gmtime_r(&when, &utc);
  std::array<char, 32> date{};
  strftime(date.data(), date.size(), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return std::string(date.data());
}

}  // namespace

base::DictValue FeedbackLogFileToDict(const FeedbackLogFile& file,
                                      bool iso_date) {
  base::DictValue record;
  record.Set("archivePath", file.archive_path);
  if (!file.relative_path.empty()) {
    record.Set("relativePath", file.relative_path);
  }
  if (file.original_bytes) {
    record.Set("originalBytes", static_cast<double>(*file.original_bytes));
  }
  record.Set("offset", static_cast<double>(file.offset));
  record.Set("collectedBytes", static_cast<double>(file.collected_bytes));
  record.Set("truncated", file.truncated);
  record.Set("status", file.status);
  if (iso_date) {
    record.Set("capturedAt", IsoDate(file.captured_at));
  } else {
    record.Set("capturedAt", static_cast<double>(file.captured_at));
  }
  return record;
}

std::optional<FeedbackLogFile> FeedbackLogFileFromDict(
    const base::DictValue& dict) {
  const std::string* archive = dict.FindString("archivePath");
  const std::string* status = dict.FindString("status");
  const std::optional<int64_t> offset = Whole(dict.Find("offset"));
  const std::optional<int64_t> collected = Whole(dict.Find("collectedBytes"));
  const std::optional<bool> truncated = dict.FindBool("truncated");
  const std::optional<int64_t> captured = Whole(dict.Find("capturedAt"));
  if (!archive || !status || !offset || !collected || !truncated || !captured) {
    return std::nullopt;
  }
  FeedbackLogFile file;
  file.archive_path = *archive;
  file.status = *status;
  file.offset = *offset;
  file.collected_bytes = *collected;
  file.truncated = *truncated;
  file.captured_at = *captured;
  if (const base::Value* path = dict.Find("relativePath")) {
    if (!path->is_string()) {
      return std::nullopt;
    }
    file.relative_path = path->GetString();
  }
  if (const base::Value* original = dict.Find("originalBytes")) {
    file.original_bytes = Whole(original);
    if (!file.original_bytes) {
      return std::nullopt;
    }
  }
  return file;
}

}  // namespace phi_client
