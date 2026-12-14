// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/test/json_equal.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The core's reader skips a leading byte order mark even in RFC mode; a
// page's JSON.parse refuses it.
std::optional<base::Value> Parse(std::string_view text) {
  if (text.starts_with("\xef\xbb\xbf")) {
    return std::nullopt;
  }
  return base::JSONReader::Read(text, base::JSON_PARSE_RFC);
}

std::string Show(const base::Value* value) {
  if (!value) {
    return "(missing)";
  }
  std::string text;
  base::JSONWriter::Write(*value, &text);
  return text;
}

std::optional<std::string> Difference(const std::string& path,
                                      const base::Value* expected,
                                      const base::Value* actual,
                                      const std::set<std::string>& json_text);

// `expected` and `actual` are a member named in `json_text`: strings that
// hold JSON text, compared by what that text says.
std::optional<std::string> TextDifference(
    const std::string& path,
    const base::Value* expected,
    const base::Value* actual,
    const std::set<std::string>& json_text) {
  if (!expected || !actual) {
    return Difference(path, expected, actual, {});
  }
  std::optional<base::Value> parsed[2];
  const base::Value* sides[2] = {expected, actual};
  const base::Value* texts[2] = {nullptr, nullptr};
  for (int i = 0; i < 2; ++i) {
    if (sides[i]->is_string()) {
      parsed[i] = Parse(sides[i]->GetString());
    }
    const std::optional<base::Value>& side = parsed[i];
    if (!side) {
      return "JSON differs at " + path + ": the " +
             (i == 0 ? "expected" : "actual") +
             " member is not a string of JSON text: " + Show(sides[i]);
    }
    texts[i] = &*side;
  }
  return Difference(path + "<json>", texts[0], texts[1], json_text);
}

// The first difference below `path`, as the failure message says it; nullopt
// when the two are the same. A null pointer is a member or item one side
// does not have. A member named in `json_text` is compared by the JSON text
// it holds.
std::optional<std::string> Difference(const std::string& path,
                                      const base::Value* expected,
                                      const base::Value* actual,
                                      const std::set<std::string>& json_text) {
  if (expected && actual && expected->is_dict() && actual->is_dict()) {
    std::set<std::string> keys;
    for (const base::DictValue* dict :
         {&expected->GetDict(), &actual->GetDict()}) {
      for (const auto [key, value] : *dict) {
        keys.insert(key);
      }
    }
    for (const std::string& key : keys) {
      const std::string below = std::string(path).append(".").append(key);
      const base::Value* a = expected->GetDict().Find(key);
      const base::Value* b = actual->GetDict().Find(key);
      std::optional<std::string> found =
          json_text.contains(key) ? TextDifference(below, a, b, json_text)
                                  : Difference(below, a, b, json_text);
      if (found) {
        return found;
      }
    }
    return std::nullopt;
  }
  if (expected && actual && expected->is_list() && actual->is_list()) {
    const base::ListValue& a = expected->GetList();
    const base::ListValue& b = actual->GetList();
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
      std::optional<std::string> found = Difference(
          std::string(path).append("[").append(std::to_string(i)).append("]"),
          i < a.size() ? &a[i] : nullptr, i < b.size() ? &b[i] : nullptr,
          json_text);
      if (found) {
        return found;
      }
    }
    return std::nullopt;
  }
  // base::Value's equality holds the type too: an int is not a double.
  if (expected && actual && *expected == *actual) {
    return std::nullopt;
  }
  return "JSON differs at " + path + ": expected " + Show(expected) +
         ", actual " + Show(actual);
}

}  // namespace

testing::AssertionResult JsonEq(std::string_view expected,
                                std::string_view actual) {
  return JsonEq(expected, actual, {});
}

testing::AssertionResult JsonEq(std::string_view expected,
                                std::string_view actual,
                                const std::set<std::string>& json_text) {
  const std::optional<base::Value> a = Parse(expected);
  if (!a) {
    return testing::AssertionFailure()
           << "the expected text is not JSON: " << expected;
  }
  const std::optional<base::Value> b = Parse(actual);
  if (!b) {
    return testing::AssertionFailure()
           << "the actual text is not JSON: " << actual;
  }
  const std::optional<std::string> found = Difference("$", &*a, &*b, json_text);
  if (found) {
    return testing::AssertionFailure() << *found;
  }
  return testing::AssertionSuccess();
}

}  // namespace phi_client
