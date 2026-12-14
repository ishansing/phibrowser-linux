// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// For tests that look into one part of a message a writer made: by parsed
// content, so that key order and escape forms do not matter.

#ifndef CLIENT_TEST_JSON_MEMBER_H_
#define CLIENT_TEST_JSON_MEMBER_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

// The member `key` of the message `json` as JSON text; "(absent)" when there
// is none, "(not an object)" when `json` is no JSON object.
inline std::string Member(std::string_view json, std::string_view key) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return "(not an object)";
  }
  const base::Value* value = dict->Find(key);
  if (!value) {
    return "(absent)";
  }
  std::string text;
  base::JSONWriter::Write(*value, &text);
  return text;
}

// The items of the list in member `key` of `json`, each as its own JSON
// text; empty when there is no such list.
inline std::vector<std::string> Items(std::string_view json,
                                      std::string_view key) {
  std::vector<std::string> items;
  const std::optional<base::ListValue> list =
      base::JSONReader::ReadList(Member(json, key), base::JSON_PARSE_RFC);
  if (list) {
    for (const base::Value& item : *list) {
      std::string text;
      base::JSONWriter::Write(item, &text);
      items.push_back(std::move(text));
    }
  }
  return items;
}

// The item of that list whose "id" is `id`; "(no such item)" without one.
inline std::string Item(std::string_view json,
                        std::string_view key,
                        std::string_view id) {
  const std::string wanted = "\"" + std::string(id) + "\"";
  for (std::string& item : Items(json, key)) {
    if (Member(item, "id") == wanted) {
      return std::move(item);
    }
  }
  return "(no such item)";
}

// `line` with the JSON object it ends in, if any, written again by one writer,
// so that two lines that say the same compare equal. A line without one is
// returned as it is.
inline std::string Rewritten(std::string_view line) {
  const size_t at = line.find('{');
  if (at == std::string_view::npos) {
    return std::string(line);
  }
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(line.substr(at), base::JSON_PARSE_RFC);
  if (!dict) {
    return std::string(line);
  }
  std::string json;
  base::JSONWriter::Write(*dict, &json);
  return std::string(line.substr(0, at)) + json;
}

inline std::vector<std::string> Rewritten(std::vector<std::string> lines) {
  for (std::string& line : lines) {
    line = Rewritten(std::string_view(line));
  }
  return lines;
}

}  // namespace phi_client

#endif  // CLIENT_TEST_JSON_MEMBER_H_
