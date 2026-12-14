// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORED_URL_H_
#define CLIENT_STORED_URL_H_

#include <string>
#include <string_view>

namespace phi_client {

// The form in which the data core stores |url| when a host submits it as
// user_text, as Mac does for every bookmark and pin write
// (Mac's data-core branch, DataCoreBookmarks.swift:203-207,
// DataCorePins.swift:138-140). A copy of the core's rule for a URL that has
// a scheme (DC crates/phi-core/src/url_input.rs parse, :198-315): the path,
// the query and the fragment are each kept when every byte is allowed for
// that component or a "%" with two hex digits, else the whole component is
// percent-encoded with upper-case hex, its existing escapes included
// (:96-103); the path's first segment uses a set without ":" (:278-284).
// The scheme and the authority are copied unchanged: a tab's URL comes from
// GURL, whose authority is already the core's form (a
// lone "%" in a userinfo is not). A text the core's parse refuses (a
// bad character before the scheme's ":") is returned unchanged.
//
// It is used to compare a tab's URL with a saved one (both sides through
// it, so a raw row of the old store still matches its raw tab). The
// contract test pins it to the real core. F(F(x)) == F(x).
std::string StoredUrlForm(std::string_view url);

// Whether |a| and |b| are the same text in that form: a tab's URL against a
// saved one, either side raw (the old store) or stored (the data core).
bool SameStoredUrl(std::string_view a, std::string_view b);

}  // namespace phi_client

#endif  // CLIENT_STORED_URL_H_
