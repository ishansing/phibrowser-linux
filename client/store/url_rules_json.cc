// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ParseUrlRulesSave (client/url_rule_editing.h). It sits in client/store
// because it reads the page's JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/url_rule_editing.h"

namespace phi_client {

namespace {

// One row of "rows", or nullopt when it is not well formed.
std::optional<UrlRuleRow> RowOf(const base::Value& item) {
  const base::DictValue* entry = item.GetIfDict();
  if (!entry) {
    return std::nullopt;
  }
  const std::string* id = entry->FindString("id");
  const std::string* kind = entry->FindString("kind");
  const std::string* value = entry->FindString("value");
  const std::string* space_id = entry->FindString("space_id");
  const std::optional<bool> ask = entry->FindBool("ask");
  const base::ListValue* touched = entry->FindList("touched");
  if (!id || !kind || !value || !space_id || !ask || !touched) {
    return std::nullopt;
  }
  const std::optional<UrlRuleKind> parsed_kind = UrlRuleKindOf(*kind);
  if (!parsed_kind) {
    return std::nullopt;
  }
  UrlRuleRow row;
  row.store_id = *id;
  row.kind = *parsed_kind;
  row.value = *value;
  row.space_id = *space_id;
  row.ask = *ask;
  for (const base::Value& word : *touched) {
    const std::string* text = word.GetIfString();
    if (!text) {
      return std::nullopt;
    }
    if (*text == "value") {
      row.value_touched = true;
    } else if (*text == "kind") {
      row.kind_touched = true;
    } else if (*text == "ask") {
      row.ask_touched = true;
    } else if (*text == "target") {
      row.target_touched = true;
    } else {
      return std::nullopt;
    }
  }
  return row;
}

}  // namespace

bool ParseUrlRulesSave(std::string_view json,
                       std::vector<UrlRuleRow>* rows,
                       std::vector<std::string>* removed_ids) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  const base::DictValue* top = value ? value->GetIfDict() : nullptr;
  if (!top || top->FindInt("v") != 1) {
    return false;
  }
  const std::string* type = top->FindString("type");
  const base::ListValue* raw_rows = top->FindList("rows");
  const base::ListValue* raw_removed = top->FindList("removed");
  if (!type || *type != "set_url_rules" || !raw_rows || !raw_removed) {
    return false;
  }
  std::vector<UrlRuleRow> parsed_rows;
  for (const base::Value& item : *raw_rows) {
    std::optional<UrlRuleRow> row = RowOf(item);
    if (!row) {
      return false;
    }
    parsed_rows.push_back(std::move(*row));
  }
  std::vector<std::string> parsed_removed;
  for (const base::Value& item : *raw_removed) {
    const std::string* id = item.GetIfString();
    if (!id) {
      return false;
    }
    parsed_removed.push_back(*id);
  }
  *rows = std::move(parsed_rows);
  *removed_ids = std::move(parsed_removed);
  return true;
}

}  // namespace phi_client
