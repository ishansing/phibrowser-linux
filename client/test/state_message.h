// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Reading the shell page's "state" message in tests by what it says, not by
// its bytes: the writer's key order and escape forms are not the contract.

#ifndef CLIENT_TEST_STATE_MESSAGE_H_
#define CLIENT_TEST_STATE_MESSAGE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {

// The slice `name` of the state message `json`; nullopt when `json` is not
// a state message (strict JSON) or has no such slice.
inline std::optional<base::Value> StateSlice(std::string_view json,
                                             std::string_view name) {
  std::optional<base::DictValue> message =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!message) {
    return std::nullopt;
  }
  const std::string* type = message->FindString("type");
  base::DictValue* state = message->FindDict("state");
  if (!type || *type != "state" || !state) {
    return std::nullopt;
  }
  base::Value* slice = state->Find(name);
  if (!slice) {
    return std::nullopt;
  }
  return slice->Clone();
}

// Whether the state message `json` carries the slice `name`.
inline bool HasStateSlice(std::string_view json, std::string_view name) {
  return StateSlice(json, name).has_value();
}

// `value` as compact JSON with sorted keys: one spelling for one content,
// so that a test may look for a member in it. A value that is neither an
// object nor a list is written as the one item of a list.
inline std::string Canonical(const base::Value& value) {
  if (value.is_dict()) {
    return WriteJson(value.GetDict());
  }
  if (value.is_list()) {
    return WriteJson(value.GetList());
  }
  return WriteJson(base::ListValue().Append(value.Clone()));
}

// The JSON text `json` in that spelling; the text itself when it is not
// strict JSON.
inline std::string Canonical(std::string_view json) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  return value ? Canonical(*value) : std::string(json);
}

// Each of `texts` in that spelling.
inline std::vector<std::string> CanonicalAll(
    const std::vector<std::string>& texts) {
  std::vector<std::string> result;
  result.reserve(texts.size());
  for (const std::string& text : texts) {
    result.push_back(Canonical(text));
  }
  return result;
}

// The slice `name` of the state message `json` as compact JSON with sorted
// keys, "" for none.
inline std::string SliceOf(std::string_view json, std::string_view name) {
  const std::optional<base::Value> slice = StateSlice(json, name);
  return slice ? Canonical(*slice) : "";
}

// The item of the slice `name` of the state message `json` whose integer
// "id" is `id`, as compact JSON with sorted keys; "" for none.
inline std::string SliceItemWithId(std::string_view json,
                                   std::string_view name,
                                   int id) {
  const std::optional<base::Value> slice = StateSlice(json, name);
  const base::ListValue* items =
      slice && slice->is_dict() ? slice->GetDict().FindList("items") : nullptr;
  if (items) {
    for (const base::Value& item : *items) {
      if (item.is_dict() && item.GetDict().FindInt("id") == id) {
        return Canonical(item);
      }
    }
  }
  return "";
}

// The item of the slice `name` of the state message `json` (its "items"
// list) whose string member `key` is `value`, as compact JSON with sorted
// keys; "" for none.
inline std::string SliceItem(std::string_view json,
                             std::string_view name,
                             std::string_view key,
                             std::string_view value) {
  const std::optional<base::Value> slice = StateSlice(json, name);
  const base::ListValue* items =
      slice && slice->is_dict() ? slice->GetDict().FindList("items") : nullptr;
  if (items) {
    for (const base::Value& item : *items) {
      const std::string* found =
          item.is_dict() ? item.GetDict().FindString(key) : nullptr;
      if (found && *found == value) {
        return Canonical(item);
      }
    }
  }
  return "";
}

// Success when the JSON object `object` has every member of the JSON object
// `members`, each with the same value (more members are fine).
inline testing::AssertionResult HasMembers(std::string_view object,
                                           std::string_view members) {
  const std::optional<base::DictValue> have =
      base::JSONReader::ReadDict(object, base::JSON_PARSE_RFC);
  const std::optional<base::DictValue> want =
      base::JSONReader::ReadDict(members, base::JSON_PARSE_RFC);
  if (!have || !want) {
    return testing::AssertionFailure()
           << "not a JSON object: " << (have ? members : object);
  }
  for (const auto [key, value] : *want) {
    const base::Value* found = have->Find(key);
    if (!found || !(*found == value)) {
      return testing::AssertionFailure()
             << "member " << key << " is not " << Canonical(value)
             << " in: " << object;
    }
  }
  return testing::AssertionSuccess();
}

// Success when the state message `json` carries the slice `name` and it
// says what the JSON text `expected` says (JsonEq).
inline testing::AssertionResult SliceIs(std::string_view json,
                                        std::string_view name,
                                        std::string_view expected) {
  const std::optional<base::Value> slice = StateSlice(json, name);
  if (!slice) {
    return testing::AssertionFailure()
           << "no slice " << name << " in: " << json;
  }
  return JsonEq(expected, Canonical(*slice));
}

}  // namespace phi_client

#endif  // CLIENT_TEST_STATE_MESSAGE_H_
