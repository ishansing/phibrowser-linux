// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_PANE_H_
#define CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_PANE_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/sync_state.h"

namespace phi_client::data_core {

class SyncPaneHandle;

// The settings side's view of one opened pane: the mount's sync view and the
// pane's work in the protocol's words (protocol/README.md "Settings window",
// member "sync").
SyncPaneSnapshot MakeSyncPaneSnapshot(const phi_datacore::sync::SyncView& sync,
                                      const phi_datacore::sync::PaneView& pane);

// How the mount's last cleanup ended, in the protocol's word ("cleanup" member
// "message"); "" for none.
std::string CleanupMessageWord(
    const std::optional<phi_datacore::sync::CleanupOutcome>& outcome);

// What the pane reaches besides its work: the mount's sync host, through
// the client's inputs of that mount (account_sync.h SyncInputs), and the
// poster to the UI thread.
struct SyncPaneEntries {
  // Sync Now (SyncStateModel::SyncNow).
  std::function<void()> sync_now;
  // The held device-key reads again (SyncHost::RetryHeldKeys).
  std::function<void()> retry_keys;
  // SyncHost::KeyStoreAvailability: |done| on any thread.
  std::function<void(std::function<void(bool)> done)> availability;
  // ClosurePoster(DataCoreHost::post_from_any_thread).
  std::function<bool(std::function<void()>)> post;
  // A new setup on the same mount (SyncHost::MakeSetup); null after its end.
  std::function<std::unique_ptr<SyncSetupSource>()> open_setup;
  // The cleanup of this device and its retry (SyncHost::RunCleanup,
  // RetryPendingCleanup).
  std::function<void(SyncCleanupAction)> run_cleanup;
  std::function<void()> retry_cleanup;
};

// A SyncPaneSource over |handle| (owned; destroyed with the source).
std::unique_ptr<SyncPaneSource> MakeDataCoreSyncPane(
    std::unique_ptr<SyncPaneHandle> handle,
    SyncPaneEntries entries);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_DATA_CORE_SYNC_PANE_H_
