// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/restore_answer.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

namespace {

// Whether a member's value leaves the answer readable: an id as the framework
// writes it, or a whole number past int32 (the reader gives that as a
// double), which spoils only its own key. A sign, a fraction or any other
// kind of value spoils all.
bool IsAcceptableValue(const base::Value& value) {
  if (value.is_int()) {
    return value.GetInt() >= 0;
  }
  return value.is_double() && value.GetDouble() > INT32_MAX &&
         std::trunc(value.GetDouble()) == value.GetDouble();
}

}  // namespace

std::optional<int32_t> RestoredTabId(std::string_view json,
                                     std::string_view key) {
  const std::optional<base::DictValue> answer = base::JSONReader::ReadDict(
      json, base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS);
  if (!answer) {
    return std::nullopt;
  }
  for (const auto& member : *answer) {
    if (!IsAcceptableValue(member.second)) {
      return std::nullopt;
    }
  }
  const std::optional<int> id = answer->FindInt(key);
  if (!id || *id < 1) {
    return std::nullopt;
  }
  return id;
}

}  // namespace phi_client
