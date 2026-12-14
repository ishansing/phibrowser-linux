// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_RESTORE_ANSWER_H_
#define CLIENT_RESTORE_ANSWER_H_

#include <cstdint>
#include <optional>
#include <string_view>

namespace phi_client {

// The id RestoreTabs gave the page asked for under `key`. The framework
// answers with a JSON object from key to the new tab's id, written by
// base::JSONWriter (phi_framework_impl.cc: `{"k":42}`, `{}` when nothing was
// restored); this reads any well-formed JSON object whose members are
// integers, so spacing or member order does not matter. nullopt for anything
// else (not an object, a member that is not a whole number of at least 0,
// trailing text), for a key that is not there and for an id outside
// [1, INT32_MAX].
std::optional<int32_t> RestoredTabId(std::string_view json,
                                     std::string_view key);

}  // namespace phi_client

#endif  // CLIENT_RESTORE_ANSWER_H_
