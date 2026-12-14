// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SEARCH_ENGINES_H_
#define CLIENT_SEARCH_ENGINES_H_

#include <string>
#include <vector>

#include "client/shell_json.h"

namespace phi_client {

// The framework's ListSearchEnginesJson answer (phi_framework_api.h:973-978:
// [{"keyword":"google.com","name":"Google","default":true}, ...]) as the
// settings page shows it, in its order; `selected` gets the default's keyword
// ("" for none). An entry without a keyword or a name is left out; anything
// that is not such a list (null, malformed) is an empty list. Implemented in
// client/store/search_engines.cc (it reads JSON with the core's base).
std::vector<SettingsSearchEngine> ParseSearchEngines(const char* json,
                                                     std::string* selected);

}  // namespace phi_client

#endif  // CLIENT_SEARCH_ENGINES_H_
