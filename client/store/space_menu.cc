// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/space_menu.h"

#include <string>
#include <utility>
#include <vector>

#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

std::string SpaceMenuJson(const std::vector<SpaceMenuRow>& rows) {
  base::ListValue list;
  for (const SpaceMenuRow& row : rows) {
    base::DictValue entry;
    entry.Set("id", row.id);
    entry.Set("name", row.name);
    entry.Set("windowId", static_cast<double>(row.window));
    list.Append(std::move(entry));
  }
  std::string json;
  base::JSONWriter::Write(base::Value(std::move(list)), &json);
  return json;
}

}  // namespace phi_client
