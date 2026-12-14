// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Reads a message posted to the overlay page by what it says, for tests: the
// order of its members is no part of the contract.

#ifndef CLIENT_TEST_OVERLAY_MESSAGE_H_
#define CLIENT_TEST_OVERLAY_MESSAGE_H_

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

// The members of the message; none when the text is not a JSON object.
inline base::DictValue OverlayMessage(std::string_view json) {
  std::optional<base::DictValue> message =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  return message ? std::move(*message) : base::DictValue();
}

// The message's own "id" (not a menu row's), 0 when it has none: items are
// numbered from 1.
inline uint32_t OverlayId(std::string_view json) {
  return static_cast<uint32_t>(
      OverlayMessage(json).FindDouble("id").value_or(0));
}

// Whether the message closes the item `id`.
inline bool IsOverlayClose(std::string_view json, uint32_t id) {
  const base::DictValue message = OverlayMessage(json);
  const std::string* type = message.FindString("type");
  return type && *type == "close" && message.FindDouble("id") == id;
}

// `value` as compact JSON, its keys sorted.
inline std::string WrittenJson(const base::Value& value) {
  std::string text;
  base::JSONWriter::Write(value, &text);
  return text;
}

// `json` written again with its keys sorted, so that two texts that say the
// same are equal; `json` itself when it is not JSON.
inline std::string CanonicalJson(std::string_view json) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  return value ? WrittenJson(*value) : std::string(json);
}

// The same for each of a list of messages.
inline std::vector<std::string> CanonicalJson(std::vector<std::string> jsons) {
  for (std::string& json : jsons) {
    json = CanonicalJson(std::string_view(json));
  }
  return jsons;
}

// The message's members but "v", "type" and "id".
inline std::string OverlayRest(std::string_view json) {
  base::DictValue message = OverlayMessage(json);
  message.Remove("v");
  message.Remove("type");
  message.Remove("id");
  return WrittenJson(base::Value(std::move(message)));
}

// The message's member `key`, "" when it has none.
inline std::string OverlayMember(std::string_view json, std::string_view key) {
  const base::DictValue message = OverlayMessage(json);
  const base::Value* value = message.Find(key);
  return value ? WrittenJson(*value) : std::string();
}

namespace overlay_message_internal {

// The first object at or below `value` that has every member of `members`.
inline const base::DictValue* Find(const base::Value& value,
                                   const base::DictValue& members) {
  if (const base::ListValue* list = value.GetIfList()) {
    for (const base::Value& item : *list) {
      if (const base::DictValue* found = Find(item, members)) {
        return found;
      }
    }
  }
  const base::DictValue* dict = value.GetIfDict();
  if (!dict) {
    return nullptr;
  }
  bool all = true;
  for (const auto [key, member] : members) {
    const base::Value* mine = dict->Find(key);
    all = all && mine && *mine == member;
  }
  if (all) {
    return dict;
  }
  for (const auto [key, member] : *dict) {
    if (const base::DictValue* found = Find(member, members)) {
      return found;
    }
  }
  return nullptr;
}

inline void AddRowIds(const base::DictValue& menu,
                      std::vector<std::string>* ids) {
  const base::ListValue* items = menu.FindList("items");
  if (!items) {
    return;
  }
  for (const base::Value& item : *items) {
    if (const std::string* id = item.GetDict().FindString("id")) {
      ids->push_back(*id);
    }
    AddRowIds(item.GetDict(), ids);
  }
}

}  // namespace overlay_message_internal

// The first object of the message, the message itself or one inside it, that
// has every member of the JSON object `members`; "" when none has.
inline std::string OverlayFind(std::string_view json,
                               std::string_view members) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::DictValue wanted = OverlayMessage(members);
  if (!value || wanted.empty()) {
    return "";
  }
  const base::DictValue* found = overlay_message_internal::Find(*value, wanted);
  return found ? WrittenJson(base::Value(found->Clone())) : std::string();
}

inline bool OverlayHas(std::string_view json, std::string_view members) {
  return !OverlayFind(json, members).empty();
}

// The row `id` of a menu message, at any depth, without its submenu; "" when
// the menu has no such row.
inline std::string OverlayMenuRow(std::string_view menu, std::string_view id) {
  base::DictValue wanted;
  wanted.Set("id", id);
  base::DictValue row = OverlayMessage(
      OverlayFind(menu, WrittenJson(base::Value(std::move(wanted)))));
  row.Remove("items");
  return row.empty() ? std::string() : WrittenJson(base::Value(std::move(row)));
}

// The top-level rows of a menu message, in order.
inline std::vector<std::string> OverlayRows(std::string_view menu) {
  std::vector<std::string> rows;
  const base::DictValue message = OverlayMessage(menu);
  if (const base::ListValue* items = message.FindList("items")) {
    for (const base::Value& item : *items) {
      rows.push_back(WrittenJson(item));
    }
  }
  return rows;
}

// The ids of every row of a menu message, a row before its submenu's.
inline std::vector<std::string> OverlayRowIds(std::string_view menu) {
  std::vector<std::string> ids;
  overlay_message_internal::AddRowIds(OverlayMessage(menu), &ids);
  return ids;
}

}  // namespace phi_client

#endif  // CLIENT_TEST_OVERLAY_MESSAGE_H_
