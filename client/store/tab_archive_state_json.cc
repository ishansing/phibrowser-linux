// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/tab_archive_state.h"

namespace phi_client {

namespace {

// A JSON number that is a whole number in range.
std::optional<int64_t> WholeNumber(const base::Value* value) {
  if (!value) {
    return std::nullopt;
  }
  if (value->is_int()) {
    return value->GetInt();
  }
  if (value->is_double()) {
    const double number = value->GetDouble();
    if (number == static_cast<double>(static_cast<int64_t>(number)) &&
        number >= static_cast<double>(std::numeric_limits<int64_t>::min()) &&
        number < static_cast<double>(std::numeric_limits<int64_t>::max())) {
      return static_cast<int64_t>(number);
    }
  }
  return std::nullopt;
}

}  // namespace

std::map<int32_t, TabArchiveTabState> ReadTabArchiveStates(
    std::string_view json) {
  std::map<int32_t, TabArchiveTabState> rows;
  const std::optional<base::Value> parsed =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_list()) {
    return rows;
  }
  for (const base::Value& item : parsed->GetList()) {
    const base::DictValue* row = item.GetIfDict();
    if (!row) {
      continue;
    }
    const std::optional<int64_t> id = WholeNumber(row->Find("id"));
    if (!id || *id <= 0 || *id > std::numeric_limits<int32_t>::max()) {
      continue;
    }
    TabArchiveTabState state;
    state.elapsed_ms =
        WholeNumber(row->Find("lastActiveElapsedMs")).value_or(-1);
    state.audible = row->FindBool("audible").value_or(false);
    state.capturing = row->FindBool("capturing").value_or(false);
    state.sharing = row->FindBool("sharing").value_or(false);
    state.fullscreen = row->FindBool("fullscreen").value_or(false);
    rows[static_cast<int32_t>(*id)] = state;
  }
  return rows;
}

}  // namespace phi_client
