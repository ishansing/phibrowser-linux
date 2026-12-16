// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/content_blocking_state.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

namespace {

bool Flag(const base::DictValue& dict, std::string_view key) {
  return dict.FindBool(key).value_or(false);
}

std::string Text(const base::DictValue& dict, std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? *value : std::string();
}

// The framework writes its 64-bit numbers as doubles. One too large to be a
// whole number is as good as missing.
int64_t Whole(const base::DictValue& dict,
              std::string_view key,
              int64_t otherwise = 0) {
  constexpr double kLargest = 9007199254740992;  // 2^53
  const std::optional<double> value = dict.FindDouble(key);
  return value && std::abs(*value) <= kLargest ? static_cast<int64_t>(*value)
                                               : otherwise;
}

ContentBlockingState::Status StatusOf(std::string_view name) {
  using Status = ContentBlockingState::Status;
  if (name == "active") {
    return Status::kActive;
  }
  if (name == "building") {
    return Status::kBuilding;
  }
  if (name == "degraded") {
    return Status::kDegraded;
  }
  if (name == "no_lists") {
    return Status::kNoLists;
  }
  return Status::kDisabled;
}

ContentBlockingList ListOf(const base::DictValue& dict) {
  ContentBlockingList list;
  list.id = Text(dict, "id");
  list.category = Text(dict, "category");
  list.name = Text(dict, "name");
  list.custom = Flag(dict, "custom");
  list.source_url = Text(dict, "sourceUrl");
  list.homepage = Text(dict, "homepage");
  list.license = Text(dict, "license");
  list.checked = Flag(dict, "checked");
  list.available = Flag(dict, "available");
  list.downloading = Flag(dict, "downloading");
  list.downloaded_bytes = Whole(dict, "downloadedBytes");
  list.total_bytes = Whole(dict, "totalBytes", -1);
  list.last_error = Text(dict, "lastError");
  list.fetched_at_ms = Whole(dict, "fetchedAt");
  return list;
}

}  // namespace

std::optional<ContentBlockingState> ParseContentBlockingState(
    std::string_view json) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  ContentBlockingState state;
  state.block_ads = Flag(*dict, "blockAds");
  state.block_cookie_banners = Flag(*dict, "blockCookieBanners");
  state.block_trackers = Flag(*dict, "blockTrackers");
  state.status = StatusOf(Text(*dict, "status"));
  state.status_detail = Text(*dict, "statusDetail");
  state.generation_id = Whole(*dict, "generationId");
  if (const base::ListValue* domains = dict->FindList("siteExceptions")) {
    for (const base::Value& domain : *domains) {
      if (domain.is_string()) {
        state.site_exceptions.push_back(domain.GetString());
      }
    }
  }
  if (const base::ListValue* lists = dict->FindList("lists")) {
    for (const base::Value& item : *lists) {
      if (!item.is_dict()) {
        continue;
      }
      ContentBlockingList list = ListOf(item.GetDict());
      if (!list.id.empty()) {
        state.lists.push_back(std::move(list));
      }
    }
  }
  return state;
}

}  // namespace phi_client
