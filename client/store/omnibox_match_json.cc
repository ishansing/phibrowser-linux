// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// OmniboxMatchUrl (client/omnibox_match.h). It sits in client/store
// because it reads the framework's JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include "client/omnibox_match.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

std::optional<std::string> OmniboxMatchUrl(std::string_view results_json,
                                           int line) {
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(results_json, base::JSON_PARSE_RFC);
  const base::ListValue* matches = root ? root->FindList("matches") : nullptr;
  if (!matches) {
    return std::nullopt;
  }
  for (const base::Value& value : *matches) {
    const base::DictValue* match = value.GetIfDict();
    const std::optional<int> at = match ? match->FindInt("line") : std::nullopt;
    if (!at || *at != line) {
      continue;
    }
    const std::string* url = match->FindString("url");
    return url ? *url : std::string();
  }
  return std::nullopt;
}

}  // namespace phi_client
