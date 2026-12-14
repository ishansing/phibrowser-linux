// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_RESOURCES_H_
#define CLIENT_RESOURCES_H_

#include <string_view>

namespace phi_client {

// Looks up an embedded shell page file by its path relative to the page root
// ("index.html", "placeholder.js"). Defined by the file tools/gen-resources.py
// generates from the page directory (build-client.py, page_dir()). On success
// `*data` views static storage that lives as long as the library.
bool FindEmbeddedResource(std::string_view path, std::string_view* data);

}  // namespace phi_client

#endif  // CLIENT_RESOURCES_H_
