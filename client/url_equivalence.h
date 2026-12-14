// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_URL_EQUIVALENCE_H_
#define CLIENT_URL_EQUIVALENCE_H_

#include <string_view>

namespace phi_client {

// Whether two URLs count as the same page for "has the pinned page left its
// saved URL" (double click). Mac
// URLProcessor.areEquivalentForOriginNavigation
// (Utilities/URLProcessor.swift:32-42, 85-102): the scheme and the host are
// compared in lower case, a leading "www." of an http(s) host is ignored and a
// path that is only "/" equals no path; the port, any other path, the query
// and the fragment stay significant. A URL that does not parse (no scheme) is
// compared as plain text.
bool UrlsEquivalentForOrigin(std::string_view a, std::string_view b);

}  // namespace phi_client

#endif  // CLIENT_URL_EQUIVALENCE_H_
