// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_EDITED_URL_H_
#define CLIENT_EDITED_URL_H_

#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The address an editor's Save stores for what the user typed (Mac
// LocalStore.normalizedURL, LocalStore+Bookmark.swift:2478-2487 at origin/dev
// 3a026ec8): as typed with a scheme, else with https:// in front. nullopt:
// nothing is to be written. What Mac's URL(string:) refuses is read off the
// data core's copy of it (crates/phi-core/src/url_input.rs: trim :33-37,
// scheme :202-223, authority :226-271); whether a host beyond ASCII is one is
// left to the core.
std::optional<std::string> NormalizeEditedUrl(std::string_view typed);

// `url` with a phi:// scheme (any case) in the framework's chrome:// form, as
// the address bar sends it (Mac URLProcessor.swift:21-22); anything else as
// it is.
std::string ForFrameworkUrl(std::string_view url);

}  // namespace phi_client

#endif  // CLIENT_EDITED_URL_H_
