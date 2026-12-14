// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_MAKE_DIRECTORIES_H_
#define CLIENT_STORE_MAKE_DIRECTORIES_H_

#include <string>

namespace phi_client {

// mkdir -p: creates `path` and the missing directories above it, mode 0700.
// True when the directory exists afterwards. (POSIX only: the library does
// not import libstdc++'s filesystem symbols, see client/imports.txt.)
bool MakeDirectories(const std::string& path);

}  // namespace phi_client

#endif  // CLIENT_STORE_MAKE_DIRECTORIES_H_
