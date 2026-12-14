// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OMNIBOX_MATCH_H_
#define CLIENT_OMNIBOX_MATCH_H_

#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The url of the match `line` of a result set of OnOmniboxResults (its
// "matches"; "" for a match with an empty url, the engine hint); nullopt
// when the set has no such line or is not JSON. Written in
// client/store/omnibox_match_json.cc, with the core's JSON reader.
std::optional<std::string> OmniboxMatchUrl(std::string_view results_json,
                                           int line);

}  // namespace phi_client

#endif  // CLIENT_OMNIBOX_MATCH_H_
