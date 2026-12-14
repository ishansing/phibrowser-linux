// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_MOUNT_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_MOUNT_SOURCE_H_

#include <cstdint>
#include <memory>

#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core_host.h"

// The account's store through the data core: the platform half of the mount
// that the kernel (datacore/runtime) leaves to its host. Standard types and the
// client's SpaceSource only, so that core_space_source.cc can call it.

namespace phi_client {

// How long the pump thread's poll waits when nothing arrives (it only bounds an
// idle sleep; the pump ends on the mount's own end, not on a flag).
inline constexpr uint32_t kDataCorePollWaitMs = 500;
// How long the process's exit waits for the data core's mounts to close.
inline constexpr uint32_t kDataCoreExitWaitMs = 2000;

// Mounts |account| (UI thread) and waits, with no limit, until the mount is
// ready or unavailable, answering meanwhile what needs the UI thread. Never
// null. Ready: the account's source (data_core_source.h DataCoreSourceOver).
// Unavailable, or a directory or request the core refuses: the same list with
// OpenFailure() kOther, after the stderr line of the old store's failure.
std::unique_ptr<SpaceSource> OpenDataCoreSpaceSource(
    const DataCoreAccount& account,
    const DataCoreHost& host,
    const SpaceInfo& built_in);

// The source of an account whose store is not open: |built_in| alone,
// every write refused, OpenFailure() |failure|.
std::unique_ptr<SpaceSource> DataCorePlaceholderSource(
    const SpaceInfo& built_in,
    StoreOpenFailure failure);

// The data core's interface version (CoreInfo abi_major and abi_minor,
// from the kernel's Info call); false when the call or its answer fails.
bool DataCoreAbiVersion(uint32_t* major, uint32_t* minor);

// At the process's exit (an atexit handler, phi_client_main.cc): asks every
// mount that is open or still closing to close and waits at most
// kDataCoreExitWaitMs for them to end.
void CloseDataCoreMountsAtExit();

// For tools and tests, never the browser (whose exit keeps
// CloseDataCoreMountsAtExit and its kDataCoreExitWaitMs): asks every mount of
// this process to close and waits, with no limit, until all have ended. A tool
// calls it after its sources are gone, so that the account's lock is free for
// the next process (the seed tool).
void WaitForDataCoreMountsClosed();

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_MOUNT_SOURCE_H_
