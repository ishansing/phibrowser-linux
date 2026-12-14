// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_SYNC_PANE_SOURCE_H_
#define CLIENT_STORE_SYNC_PANE_SOURCE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/store/sync_setup_source.h"

// One opened Sync pane of one account's mount, as the settings side sees it
// standard types only, so that code outside client/store/ never sees the
// kernel's headers (data_core_host.h's rule). The values are the words of the
// settings protocol (protocol/README.md "Settings window", member "sync"); the
// page has the texts.

namespace phi_client {

// The core's SyncReport as the pane shows it (datacore ReportView).
struct SyncPaneReport {
  // "none", "offline", "service_error", "not_signed_in", "device_removed",
  // "device_key_missing", "reset_required", "local_state_missing",
  // "unnamed_failure".
  std::string problem = "none";
  // "none", "syncing", "up_to_date".
  std::string status = "none";
  uint32_t failed_rounds = 0;
  std::optional<int64_t> last_success_ms;

  bool operator==(const SyncPaneReport&) const = default;
};

// One device of the account, as the service listed it.
struct SyncPaneDevice {
  std::string name;
  std::string platform;
  // "active", "revoked", "other".
  std::string status = "other";
  int64_t created_ms = 0;
  std::optional<int64_t> revoked_ms;
  bool this_device = false;

  bool operator==(const SyncPaneDevice&) const = default;
};

// A request of another device that waits for this device's approval
// (phi_host.proto PendingJoinRequest; Mac DataCoreSyncPaneView.swift:637-679),
// in the service's order.
struct SyncPaneRequest {
  std::string request_id;
  std::string name;
  std::string platform;
  // XXXX-XXXX, as the core gave it (no secret, proto:4477-4479).
  std::string verification_code;
  int64_t expires_ms = 0;
  // Its decision runs (Mac :672-674): its row takes no press.
  bool busy = false;

  bool operator==(const SyncPaneRequest&) const = default;
};

// Another device's request to start sync over (phi_host.proto StartOverRequest;
// Mac DataCoreSyncPaneView.swift:680-707), as the last read had it.
struct SyncPaneStartOver {
  // The id of the request's join row: what an answer names.
  std::string join_request_id;
  std::string name;
  std::string platform;
  // XXXX-XXXX, "" when the core has none to compare.
  std::string verification_code;
  int64_t created_ms = 0;
  // From then on the asking device may delete the account's sync data.
  int64_t execute_after_ms = 0;
  // Approve is offered (its date has not come by this device's clock).
  bool approvable = false;

  bool operator==(const SyncPaneStartOver&) const = default;
};

// The cleanup works the pane asks for (phi_host.proto RemoveThisDevice,
// ResetAccountSyncData, ReconfigureSync).
enum class SyncCleanupAction {
  kRemoveThisDevice,
  kResetAccountSyncData,
  kSetUpAgain,
};

struct SyncPaneSnapshot {
  // "not_started", "unlocking", "resolving", "ready", "waiting",
  // "needs_join", "not_signed_in", "device_key_missing", "stopped".
  std::string state = "not_started";
  std::optional<SyncPaneReport> report;
  bool sync_now = false;
  bool setup_offered = true;
  bool key_store_locked = false;
  // "loading", "listed", "not_signed_in", "unavailable".
  std::string listing = "loading";
  // With "listed" only, in the service's order.
  std::vector<SyncPaneDevice> devices;
  // The mount's cleanup: one runs (from the press until the devices read after
  // it), the record holds a pending one, and the last one's outcome as its word
  // ("" for none).
  bool cleanup_running = false;
  bool cleanup_pending = false;
  std::string cleanup_message;
  // The requests that wait for this device's approval and the note of the last
  // decision as its word ("" for none).
  std::vector<SyncPaneRequest> requests;
  std::string request_note;
  // Another device's request to start sync over; an answer to it runs (from the
  // press until the reads after it); the last answer as its word ("approved",
  // "declined", "failed"; "" for none) until the user closed its message, and
  // with "failed" the note's word (Mac DataCoreSyncPaneView.swift:245-252,
  // :789-805).
  std::optional<SyncPaneStartOver> start_over;
  bool start_over_answering = false;
  std::string start_over_answer;
  std::string start_over_answer_note;

  bool operator==(const SyncPaneSnapshot&) const = default;
};

// UI thread only. Destroying it closes the pane's work.
class SyncPaneSource {
 public:
  virtual ~SyncPaneSource() = default;

  virtual SyncPaneSnapshot Snapshot() const = 0;
  // The pane's 3 s read (the owner's timer).
  virtual void Tick() = 0;
  // A round, as the user's Sync Now (the model acts only while ready).
  virtual void SyncNow() = 0;
  // The device-key reads held while the key store was locked, again.
  virtual void RetryKeyStore() = 0;
  // Whether the device key's store can be used now; |done| runs once, on the
  // UI thread from a later task, unless the source or its mount went first.
  virtual void CheckKeyStore(std::function<void(bool usable)> done) = 0;
  // A new setup of sync on this pane's mount (Mac
  // DataCoreSyncPaneView.swift:127-139, the pane's own boundCore), not started;
  // null after the mount ended.
  virtual std::unique_ptr<SyncSetupSource> OpenSetup() = 0;
  // A cleanup of this device (Mac DataCoreSyncPaneView.swift: 275-286): nothing
  // while one runs.
  virtual void RunCleanup(SyncCleanupAction action) = 0;
  // "Try again": the record's pending work (Mac :288-293); nothing without
  // one.
  virtual void RetryPendingCleanup() = 0;
  // The user's decision on a waiting request (Mac
  // DataCoreSyncPaneView.swift:193-202): Approve with the code its row showed.
  // Nothing while that request's decision runs.
  virtual void Approve(std::string_view request_id,
                       std::string_view verification_code) = 0;
  virtual void Deny(std::string_view request_id) = 0;
  // The answer to another device's request to start sync over (Mac
  // DataCoreSyncPaneView.swift:226-241, :794-800): approve the request's join
  // row |join_request_id| with the code the code step showed (nothing while an
  // answer runs); decline the request the snapshot shows; close the answer's
  // message.
  virtual void ApproveStartOver(std::string_view join_request_id,
                                std::string_view verification_code) = 0;
  virtual void DeclineStartOver() = 0;
  virtual void DismissStartOverAnswer() = 0;
  // Told once per change of Snapshot(); it may destroy the source.
  virtual void SetListener(std::function<void()> changed) = 0;
  // Told once when the mount ended (nothing acts afterwards); it may destroy
  // the source.
  virtual void SetEnded(std::function<void()> ended) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_SYNC_PANE_SOURCE_H_
