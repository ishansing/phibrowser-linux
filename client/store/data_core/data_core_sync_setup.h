// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_SETUP_H_
#define CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_SETUP_H_

#include <memory>

#include "client/store/sync_setup_source.h"
#include "datacore/sync/setup_flow.h"

namespace phi_client::data_core {

class SyncSetupHandle;

// The settings side's view of a setup: the flow's view in the protocol's words
// (protocol/README.md "Settings window", member "sync.setup"). The code is not
// in it (RecoveryCode).
SyncSetupSnapshot MakeSyncSetupSnapshot(
    const phi_datacore::sync::SetupView& view);

// A SyncSetupSource over |handle| (owned; destroyed with the source, which
// destroys the flow and the code it held). Null without a handle.
std::unique_ptr<SyncSetupSource> MakeDataCoreSyncSetup(
    std::unique_ptr<SyncSetupHandle> handle);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_SETUP_H_
