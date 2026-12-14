// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_CORE_SPACE_SOURCE_H_
#define CLIENT_STORE_CORE_SPACE_SOURCE_H_

#include <memory>
#include <string>

#include "client/space_host.h"
#include "client/store/data_core_host.h"

// The account's local store (phi-client-core) behind SpaceSource. This
// directory is compiled with the core's flags and include roots (see
// build-client.py), not with the client's: it is the one place that sees the
// core's store types. Callers include only this header.

namespace phi_client {

// Opens the store of `account_id` under `<user_data_dir>/Phi` (the empty id is
// the guest account, as before) through the core's OpenAccountStore, makes the
// default Space in an empty store and reads the account's defaults. Never null.
// An open that failed is logged to stderr and leaves a source whose list is the
// built-in default Space and whose last-active Space is not saved (Windows does
// the same: phi_coordinator.cc:3711-3722, phi_space_manager.cc:97-99). The
// store is used on the calling (UI) thread only. With |data_core| the account
// is opened through the data core instead
// (client/store/data_core/mount_source.h; the default): its account directory
// is made as for the old store, which is not opened. kPhiDataCoreSwitch set to
// "0" (PhiDataCoreEnabled) opens the old store.
std::unique_ptr<SpaceSource> OpenCoreSpaceSource(
    const std::string& user_data_dir,
    const std::string& account_id = std::string(),
    const DataCoreHost* data_core = nullptr);

// Whether the value of kPhiDataCoreSwitch leaves the data core on: anything but
// exactly "0" (null, unset, is on).
bool PhiDataCoreEnabled(const char* value);

}  // namespace phi_client

#endif  // CLIENT_STORE_CORE_SPACE_SOURCE_H_
