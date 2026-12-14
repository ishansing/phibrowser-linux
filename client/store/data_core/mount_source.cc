// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/mount_source.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/data_core_source.h"
#include "client/store/data_core/sync_sequence.h"
#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/phi_core_api.h"

namespace phi_client {

namespace {

// The mounts of this process: never destroyed (their threads and the exit
// use it while the process ends).
data_core::MountRegistry& ProcessRegistry() {
  static data_core::MountRegistry* const kRegistry =
      new data_core::MountRegistry();
  return *kRegistry;
}

}  // namespace

std::unique_ptr<SpaceSource> DataCorePlaceholderSource(
    const SpaceInfo& built_in,
    StoreOpenFailure failure) {
  return data_core::UnopenedDataCoreSource(built_in, failure);
}

std::unique_ptr<SpaceSource> OpenDataCoreSpaceSource(
    const DataCoreAccount& account,
    const DataCoreHost& host,
    const SpaceInfo& built_in) {
  return data_core::OpenDataCoreSpaceSourceOn(
      phi_datacore::runtime::RealCoreApi(), ProcessRegistry(), account, host,
      built_in);
}

bool DataCoreAbiVersion(uint32_t* major, uint32_t* minor) {
  std::string bytes;
  if (phi_datacore::runtime::RealCoreApi().Info(&bytes) !=
      phi_datacore::runtime::CoreStatus::kOk) {
    return false;
  }
  const std::optional<phi_datacore::host_v1::CoreInfo> info =
      phi_datacore::host_v1::Decode<phi_datacore::host_v1::CoreInfo>(bytes);
  if (!info) {
    return false;
  }
  *major = info->abi_major;
  *minor = info->abi_minor;
  return true;
}

void CloseDataCoreMountsAtExit() {
  // The sync's sequence takes no more tasks: what a closing mount would release
  // on it (its ports, its vault) is left to the process.
  data_core::StopProcessSyncSequence();
  data_core::MountRegistry& registry = ProcessRegistry();
  if (registry.size() == 0) {
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  const bool closed = registry.CloseAll(&data_core::WaitForExit);
  const long long ms = static_cast<long long>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - start)
          .count());
  if (closed) {
    std::fprintf(stderr, "[PhiClient] data core: closed at exit in %lld ms\n",
                 ms);
  } else {
    std::fprintf(stderr,
                 "[PhiClient] data core: still closing at exit after %lld "
                 "ms; leaving\n",
                 ms);
  }
}

void WaitForDataCoreMountsClosed() {
  // No limit (as the account switch's WaitForClosed): the caller has nothing
  // else to do, and an outer bound is its own caller's.
  ProcessRegistry().CloseAll(
      [](std::unique_lock<std::mutex>& lock, std::condition_variable& changed,
         const std::function<bool()>& all_ended, uint32_t /*wait_ms*/) {
        changed.wait(lock, all_ended);
        return true;
      });
}

}  // namespace phi_client
