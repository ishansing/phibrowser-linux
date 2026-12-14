// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/sign_in_window_page.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/shell_json.h"

namespace phi_client {

namespace {

// As shell_json.cc's reader: nesting at most 32 deep, the outer object
// counting as 1.
constexpr size_t kMaxDepth = 32;

// A member that is an integer in [0, kMaxContentRectValue], written without a
// fraction or exponent (the reader gives such a number as a double).
bool ReadCoordinate(const base::DictValue& dict,
                    std::string_view key,
                    int32_t* out) {
  const base::Value* value = dict.Find(key);
  if (!value || !value->is_int()) {
    return false;
  }
  const int number = value->GetInt();
  if (number < 0 || number > kMaxContentRectValue) {
    return false;
  }
  *out = number;
  return true;
}

}  // namespace

std::string MakeSignInWindowState(const WindowFrame& frame) {
  // The frame slice exactly as a Phi window gets it (shell_json.cc's one
  // writer of it): the frame-only state, read back and given the mode.
  ShellState shell;
  shell.has_frame = true;
  shell.frame = frame;
  std::optional<base::DictValue> message = base::JSONReader::ReadDict(
      MakeStateMessage(shell, StateSlices::kFrame), base::JSON_PARSE_RFC);
  if (!message.has_value()) {
    return std::string();  // Not reached: shell_json.cc writes it.
  }
  base::DictValue* state = message->FindDict("state");
  if (!state) {
    return std::string();  // Not reached either.
  }
  state->Set("window", base::DictValue().Set("mode", "sign_in"));
  return WriteJson(*message);
}

bool ParseSignInArea(std::string_view json, ContentRect* rect) {
  if (!rect) {
    return false;
  }
  const std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      json, base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS,
      kMaxDepth + 1);
  if (!dict) {
    return false;
  }
  const std::optional<int> version = dict->FindInt("v");
  const std::string* type = dict->FindString("type");
  if (version != kProtocolVersion || !type || *type != "sign_in_area") {
    return false;
  }
  ContentRect read;
  if (!ReadCoordinate(*dict, "x", &read.x) ||
      !ReadCoordinate(*dict, "y", &read.y) ||
      !ReadCoordinate(*dict, "width", &read.width) ||
      !ReadCoordinate(*dict, "height", &read.height)) {
    return false;
  }
  *rect = read;
  return true;
}

}  // namespace phi_client
