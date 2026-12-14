// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_DATA_CORE_TEST_DIR_H_
#define CLIENT_TEST_DATA_CORE_TEST_DIR_H_

#include <filesystem>

#include "client/store/data_core/mount_source.h"

namespace phi_client {

// For a fixture that removes a directory in which a data core mount was
// opened. A mount released at an account switch closes in the background
// and its worker lets the store's files go (a WAL database's -wal and -shm
// are deleted then) only when it ends; a walk of the directory meanwhile
// meets a file that vanishes, and remove_all ends the program. So every mount
// of this process ends first, through the registry (the core's join), held ones
// included; then the directory goes. A directory that still cannot be removed
// ends the test program as before.
inline void RemoveDirOnceDataCoreMountsEnded(const std::filesystem::path& dir) {
  WaitForDataCoreMountsClosed();
  std::filesystem::remove_all(dir);
}

}  // namespace phi_client

#endif  // CLIENT_TEST_DATA_CORE_TEST_DIR_H_
