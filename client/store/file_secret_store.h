// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_FILE_SECRET_STORE_H_
#define CLIENT_STORE_FILE_SECRET_STORE_H_

#include <memory>
#include <string>

#include "client/secret_store.h"

namespace phi_client {

// A SecretStore that keeps each secret in a file of its own under `dir`, mode
// 0600, written whole through a temp file and a rename (the core's
// port::WriteFileDurable). For FydeOS, where cryptohome protects the user data
// directory; on a plain desktop the file would be plain text, and
// TokenStorage::kNone keeps it from being used. Names are letters, digits, '.',
// '_' and '-' only; any other name is refused (no path can be built from it).
std::unique_ptr<SecretStore> NewFileSecretStore(const std::string& dir);

}  // namespace phi_client

#endif  // CLIENT_STORE_FILE_SECRET_STORE_H_
