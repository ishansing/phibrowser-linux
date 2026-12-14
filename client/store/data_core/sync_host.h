// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SYNC_HOST_H_
#define CLIENT_STORE_DATA_CORE_SYNC_HOST_H_

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/mount.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/key_effects.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/replace_work.h"
#include "datacore/sync/setup_flow.h"
#include "datacore/sync/sync_router.h"
#include "datacore/sync/sync_state.h"

namespace phi_client {

class SyncInputs;

// What a mount needs to sync: the client gives it in DataCoreHost::sync for an
// account's store, and only there (the guest's store never syncs: Mac
// DataCoreMountOwner.swift:55-58). The ports are made when the mount opens and
// are the mount's alone.
struct SyncHostConfig {
  // Required: the `http` effect's port (SyncHttpPort in the product); made once
  // per mount, on the UI thread.
  std::function<std::unique_ptr<phi_datacore::sync::HttpPort>()> make_http;
  // Required: the account's device key (PlatformDeviceKeyVault in the product);
  // made once per mount, on the UI thread. Destroyed on the sequence after the
  // mount's key effects were closed. Given the mount's account (its storage id
  // and directory).
  std::function<std::unique_ptr<phi_datacore::sync::DeviceKeyVault>(
      const DataCoreAccount& account)>
      make_vault;
  // Optional: the invalidation stream's port (SyncStreamPort in the product);
  // made once per mount, on the UI thread right after make_http
  // (account_sync.cc pairs the two ports by that order), and destroyed on the
  // sequence after the router's last task (sync_router.h: the stream port
  // outlives the sequence's tasks). Unset: the stream is declined and the core
  // keeps to its schedule.
  std::function<std::unique_ptr<phi_datacore::sync::StreamPort>()> make_stream;
  // The cleanup of the account's sync state: the account's cleanup record
  // (CleanupRecordFile in the product), made once per mount on the UI thread
  // and destroyed on the sequence with the vault; and the rotation side of the
  // vault make_vault made (the PlatformDeviceKeyVault is both). Without both
  // the three cleanup effects are declined and the mount has no cleanup work
  // (key_effects.h).
  std::function<std::unique_ptr<phi_datacore::sync::CleanupRecordStore>(
      const DataCoreAccount& account)>
      make_record;
  std::function<phi_datacore::sync::DeviceKeyRotationVault*(
      phi_datacore::sync::DeviceKeyVault& vault)>
      rotation;
  // "Use your account's data": the account's replace record (ReplaceRecordFile
  // in the product), made once per mount on the UI thread and destroyed on the
  // sequence with the cleanup record; and the host duties (the delegate's, run
  // on the UI thread inside the setup's input; they may end the mount), given
  // the native ids of the Profiles the replace removes, answering the refusal's
  // wire word ("not_current", "importing", "agent_running", "default_space",
  // "windows_stayed", "unknown") or nullopt when every duty is met. The record
  // alone resumes a replace at the mount; with both a setup offers the replace.
  std::function<std::unique_ptr<phi_datacore::sync::ReplaceRecordStore>(
      const DataCoreAccount& account)>
      make_replace_record;
  std::function<std::optional<std::string>(
      const std::vector<std::string>& removed_profiles)>
      replace_duties;
  // OpenRequest.start_over_requests: only for a service that has the
  // routes (phi_host.proto OpenRequest).
  bool start_over_requests = false;
  // The user's fresh sign-in before a request to start sync over (Mac
  // AccountDataCore.swift:281-286 signIn / cancelSignIn). With
  // start_over_requests and both set, every setup of the mount offers starting
  // over (its StartOverContext); otherwise none does. `begin` hands its result
  // to `done` exactly once, later or from inside the call; `cancel` ends the
  // sign-in `begin` started (its `done` may hear kCancelled from inside).
  // Neither destroys anything of the host. UI thread.
  std::function<void(
      std::function<void(phi_datacore::sync::FreshSignInResult)> done)>
      begin_fresh_sign_in;
  std::function<void()> cancel_fresh_sign_in;
  // The device's name for the setup, read when a setup is made; unset: the host
  // name (gethostname), "Linux device" when it is empty or unreadable.
  std::function<std::string()> device_name;
  // The name of a native Profile made for a Profile of the account with a blank
  // name, in the user's language, read when a setup is made (the client
  // catalog's sync.core.pairing.newProfileName, Mac
  // DataCoreSyncSetup.swift:388-391); unset: the flow's default.
  std::function<std::string()> new_profile_name;
  // One log line, any thread; unset: stderr with "[PhiClient] sync: ". It gets
  // no account id, no token, path or code.
  std::function<void(const std::string&)> note;
  // Whether the vault's store can be used now, for "Set up sync": asked of the
  // vault make_vault made; `done` runs once, on the vault's thread. Unset: the
  // store counts as usable.
  std::function<void(phi_datacore::sync::DeviceKeyVault& vault,
                     std::function<void(bool usable)> done)>
      availability;
  // The client's inputs to this mount's sync: the host attaches itself when it
  // is made and detaches at its end; unset: none.
  std::shared_ptr<SyncInputs> inputs;
  // Tests only: the sequence; null: the process's (ProcessSyncSequence).
  phi_datacore::sync::SyncSequence* sequence = nullptr;
};

}  // namespace phi_client

namespace phi_client::data_core {

namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;
namespace sync = phi_datacore::sync;

// The device's name the setup sends: |name|, or "Linux device" when it is
// empty.
std::string SyncDeviceName(const std::string& name);

// One setup of sync on this device, owned by whoever opened it (the settings
// side). It owns the flow (datacore/sync/setup_flow.h) for as long as the mount
// lives; when the mount ends it tells the owner once, on the UI thread
// (SetOnEnded), and then drops the flow: every input does nothing afterwards
// and view() shows kClosed. UI thread only. The handle may be destroyed at any
// time, inside its own callbacks too; its destruction may tell an opened pane's
// owner of a change (the pane reads again when the last setup closes).
class SyncSetupHandle {
 public:
  struct Slot;

  explicit SyncSetupHandle(std::shared_ptr<Slot> slot);
  SyncSetupHandle(const SyncSetupHandle&) = delete;
  SyncSetupHandle& operator=(const SyncSetupHandle&) = delete;
  ~SyncSetupHandle();

  // Told once per change of view() (the flow's listener); it may destroy
  // the handle.
  void SetOnChange(std::function<void()> on_change);
  // Told once, when the mount ended, before the flow is dropped; it may
  // destroy the handle.
  void SetOnEnded(std::function<void()> on_ended);

  // The mount ended (or the setup closed with it): nothing acts any more.
  bool ended() const;
  sync::SetupView view() const;
  // The code of new keys while the page is kRecoveryCode (setup_flow.h).
  std::string_view recovery_code() const;

  // The flow's inputs (setup_flow.h); nothing after the end. The factory
  // does not start the flow: the owner sets its callbacks, then Start().
  void Start();
  void Begin();
  void CodeSaved();
  void ShowCodeAgain();
  void Confirm(std::string_view code);
  void ChooseRecoveryCode();
  void RequestApproval();
  void Tick();
  void UseRecoveryCode();
  void Join(std::string_view code);
  void Retry();
  void Cancel();
  // The pairing pages (setup_flow.h).
  void ChooseProfile(const std::string& local, sync::ProfileTarget target);
  void ChooseAccountProfile(const std::string& account,
                            std::optional<sync::AccountProfileTarget> target);
  void ChooseSpace(const std::string& local, sync::SpaceTarget target);
  void PairingContinue();
  void PairingBack();
  void FinishPairing();
  // "Use your account's data" (setup_flow.h).
  void ChooseMerge();
  void ChooseAccountData();
  void BackToMethod();
  void ConfirmReplace();
  void RetryReplace();
  // Starting sync over (setup_flow.h), with the mount's start-over context
  // only.
  void ShowStartOver();
  void LeaveStartOver();
  void StartOverAgain();
  void ContinueStartOver();
  void CancelStartOverSignIn();
  void CancelStartOverRequest();
  void FinishStartOver();

 private:
  sync::SetupFlow* flow() const;

  std::shared_ptr<Slot> slot_;
};

// What a Sync pane shows of its mount's cleanup (Mac
// DataCoreSyncPaneView.swift:78-81).
struct SyncCleanupView {
  // A cleanup was asked for and has not ended: from the press until the
  // pane's devices read after its outcome answered (Mac :278-285).
  bool running = false;
  // The pending work the record holds, as last read (CleanupWork::
  // pending_mode; Mac :81, :284, :349).
  std::optional<host_v1::SyncCleanupMode> pending;
  // How the last cleanup asked for on this mount ended (Mac :79, :281-282);
  // kept until the mount ends or a setup paired (:141-147).
  std::optional<sync::CleanupOutcome> last;

  bool operator==(const SyncCleanupView&) const = default;
};

// One opened Sync pane of one mount that may sync, owned by whoever shows the
// pane (the settings side). It owns the pane's work
// (datacore/sync/pane_work.h), opened with the mount's sync view, until the
// mount ends; then it tells the owner once (SetOnEnded) and drops the work:
// Tick does nothing, view() and sync_view() answer their defaults. No timer:
// the owner drives Tick. UI thread only. The handle may be destroyed at any
// time, inside its own callbacks too.
class SyncPaneHandle {
 public:
  struct Slot;

  explicit SyncPaneHandle(std::shared_ptr<Slot> slot);
  SyncPaneHandle(const SyncPaneHandle&) = delete;
  SyncPaneHandle& operator=(const SyncPaneHandle&) = delete;
  ~SyncPaneHandle();

  // Told once per change of view() or sync_view(), one call for an input
  // that changes both; it may destroy the handle.
  void SetOnChange(std::function<void()> on_change);
  // Told once, when the mount ended, before the work is dropped; it may
  // destroy the handle.
  void SetOnEnded(std::function<void()> on_ended);

  // The work is dropped (after SetOnEnded's call): nothing acts any more.
  bool ended() const;
  sync::PaneView view() const;
  sync::SyncView sync_view() const;
  // The default after the end.
  SyncCleanupView cleanup_view() const;
  // The pane's 3 s read (PaneWork::Tick).
  void Tick();
  // The user's decision on a waiting request (PaneWork::Approve, Deny); nothing
  // after the end.
  void Approve(std::string_view request_id, std::string_view verification_code);
  void Deny(std::string_view request_id);
  // The answer to another device's request to start sync over
  // (PaneWork::ApproveStartOver, DeclineStartOver, DismissStartOverAnswer);
  // nothing after the end.
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code);
  void DeclineStartOver();
  void DismissStartOverAnswer();

 private:
  std::shared_ptr<Slot> slot_;
};

// The sync of one mount: the device key effects (KeyEffects) as the router's
// `others`, the router (`http` through the given port, and the invalidation
// stream through its port), the state model, the setups and the opened panes.
// Made by DataCoreMount::Open for a mount whose host has a configuration;
// nothing else makes one. With the cleanup's configuration the key effects also
// answer the three cleanup effects over the account's cleanup record and the
// vault's rotation, the quiesce's hook closes the stream, and a CleanupWork
// (datacore/sync/cleanup_work.h) resumes a pending cleanup after the first
// load, releases the barrier at READY and holds every round (OnForeground,
// SyncNow) while the barrier holds (Mac AccountDataCore.swift:225-232,
// :323-327, :435-449, :776-777).
//
// Threads and order (the lifetime contracts of sync_router.h and
// key_effects.h):
// - Made on the UI thread before Mount::Open; the mount is opened with
//   sink() and with effects() as Handlers.sync, and Attach(mount) is called
//   before the pump's first step.
// - UI thread: OnReady (MountReady: the model is made), Start (after the
//   source's first load: the unlock), the routed events, MakeSetup, End.
// - Any thread: CloseEffects (the router and the key effects stop
//   answering; the exit calls it before begin_close).
// - The pump thread, after the mount's worker was joined: Retire(keep)
//   destroys the router and the key effects and hands the ports (the
//   stream's too), the vault and the cleanup record to the sequence's last
//   task of this mount, together with |keep| (what keeps the mount's kernel
//   object and CoreApi alive), so that no sequence task of this mount runs
//   after its ports are gone. A refused task leaves the
//   ports to the process (the exit).
class SyncHost {
 public:
  // Tells the UI thread (the mount's queue) that the key store became
  // unreadable (true) or is readable again (false).
  using KeyStoreSignal = std::function<void(bool unreadable)>;
  // Runs |task| on the UI thread with this host, through the mount's queue (the
  // cleanup record's reads, the quiesce's notice); any thread. A task the mount
  // drops (it is closing) does not run.
  using ToHost = std::function<void(std::function<void(SyncHost&)> task)>;

  // Null without both factories (the configuration is then not usable).
  static std::unique_ptr<SyncHost> Make(const SyncHostConfig& config,
                                        const DataCoreAccount& account,
                                        runtime::EventSink& mount_sink,
                                        KeyStoreSignal key_store,
                                        ToHost to_host);
  SyncHost(const SyncHost&) = delete;
  SyncHost& operator=(const SyncHost&) = delete;
  ~SyncHost();

  // The mount's EventSink and Handlers.sync.
  runtime::EventSink& sink();
  runtime::SyncEffects* effects();
  // After Mount::Open, before the first pump step.
  void Attach(runtime::Mount& mount);

  // UI thread.
  void OnReady(const std::string& store);
  void Start();
  void OnCompleted(const host_v1::Completed& completed);
  void OnSyncStatus(const host_v1::SyncStatusChanged& status);
  void OnSyncReport(const host_v1::SyncReport& report);
  void OnStartOverNotice();
  void OnKeyStoreUnreadable(bool unreadable);
  // The mount ends (Release, or an end the client did not ask for): every
  // pane's owner is told and its work dropped, the model ends, every
  // setup's owner is told and its flow dropped, the effects are closed.
  // Idempotent.
  void End();
  // A new setup; null before MountReady and after End.
  std::unique_ptr<SyncSetupHandle> MakeSetup();
  // The work of a Sync pane that opens now: its first reads are asked for
  // at once. Null before MountReady and after End.
  std::unique_ptr<SyncPaneHandle> OpenPane();
  // Null before MountReady.
  const sync::SyncView* view() const;

  // Any thread. Idempotent.
  void CloseEffects();
  // Pump thread, after the join. Once.
  void Retire(std::shared_ptr<void> keep);

  // A Phi window was activated: the device-key reads held while the store was
  // unreadable are asked again (SyncInputs calls it; any thread).
  void RetryHeldKeys();
  // Whether the device key's store can be used now (for the pane's "Set up
  // sync"): `done` runs once, on the vault's thread, or at once with false
  // after End; never when the mount ends before the vault answered (the vault
  // drops a call it has not started). UI thread.
  void KeyStoreAvailability(std::function<void(bool usable)> done);
  // The client's inputs (through SyncInputs); UI thread; nothing before
  // MountReady and after End.
  void OnSignInCompleted();
  void OnTokenRenewed();
  void OnForeground();
  // Sync Now from the Sync pane (Mac DataCoreSyncPaneView.swift: 255-256): a
  // round of the user's demand while the model is ready; UI thread; nothing
  // before MountReady and after End, nor while the cleanup's barrier holds (Mac
  // AccountDataCore.swift:448-449), as OnForeground.
  void SyncNow();

  // The cleanup work of this mount (the Sync pane shows it). Without the
  // cleanup's configuration, before the source's first load ended (Start) and
  // after End nothing is sent and the listener is told the work was
  // unavailable, at once. UI thread.
  //
  // One cleanup at a time (Mac DataCoreSyncPaneView.swift: 276): while one runs
  // (CleanupRunning) a second does nothing and tells nothing. It waits for the
  // turn of every open pane's work (Mac :280, PaneWork::Hold): the pane's reads
  // asked before it go first, none goes while it runs; a pane that closes
  // meanwhile does not hold it back, and a pane that opens meanwhile reads
  // after it. Its outcome is kept as the panes' message (SyncCleanupView::last)
  // and each pane reads its devices once (:281-285). The listener may end the
  // mount.
  void RunCleanup(host_v1::SyncCleanupMode mode);
  void SetCleanupListener(sync::CleanupWork::Listener listener);
  // "Try again": the record's pending work, as RunCleanup (Mac :288-293);
  // nothing without one.
  void RetryPendingCleanup();
  // From the press until every pane read its devices after the outcome
  // (Mac :278-279); false after the end.
  bool CleanupRunning() const;

 private:
  // CloseEffects with |parts_mutex_| held.
  void CloseEffectsLocked();
  class Notes;
  class KeyListener;

  SyncHost(const SyncHostConfig& config,
           KeyStoreSignal key_store,
           ToHost to_host);

  void Note(const std::string& line) const;
  sync::SyncStateModel::Submitted Submit(const host_v1::Submission& work);
  sync::SyncStateModel::Submitted SubmitSecret(const host_v1::Submission& work,
                                               std::string_view secret);
  std::optional<std::string> TakeSecret(uint64_t ticket);
  std::string DeviceName() const;
  // Calls |input| on each pane that still has its work. A copy of the list:
  // an owner may open or close a pane from a callback.
  void ForEachPane(const std::function<void(SyncPaneHandle::Slot&)>& input);
  void EndPanes();
  void OnSyncViewChanged();
  // A setup handle that is not yet destroyed has its flow.
  bool SetupOpen() const;
  void TellPanesSetupOpen();
  // The cleanup work's record calls (UI thread) and the quiesce hook (the
  // sequence).
  void ReadRecord();
  void UpdateRecord(sync::CleanupWork::RecordChange change);
  void Quiesce();
  // The replace record's calls: each answer is handed to
  // |answer| on the UI thread through the mount's queue, once; nothing
  // after Retire took the record.
  void ReadReplaceRecord(
      std::function<void(SyncHost&, const sync::ReplaceRecordRead&)> answer);
  void WriteReplaceRecord(sync::ReplaceRecord record,
                          std::function<void(SyncHost&, bool)> answer);
  void RemoveReplaceRecord(std::function<void(SyncHost&, bool)> answer);
  // The setup's replace context, its record answers routed to |slot|'s
  // flow; nullopt without the record and the duties.
  std::optional<sync::ReplaceContext> ReplaceContextFor(
      const std::weak_ptr<SyncSetupHandle::Slot>& slot);
  // A round may be asked: the model is there, the mount did not end and
  // the cleanup's barrier does not hold (Mac AccountDataCore.swift:448-449).
  bool RoundAllowed() const;
  // Tells the cleanup's listener (a copy of it) how a work ended.
  void TellCleanup(const sync::CleanupOutcome& outcome);
  // A work RunCleanup started ended (or could not start).
  void OnCleanupOutcome(const sync::CleanupOutcome& outcome);
  // Sends the asked cleanup once every open pane holds its turn.
  void SendCleanupWhenReady();
  SyncCleanupView CleanupView() const;
  // The start-over context of the setup in |slot| (the fresh sign-in bound to
  // it; its result reaches that setup's flow while it lives); nullopt without
  // start_over_requests or the sign-in.
  std::optional<sync::StartOverContext> StartOverContextFor(
      const std::weak_ptr<SyncSetupHandle::Slot>& slot) const;
  // Hands CleanupView() to every pane and tells each owner of a change.
  void TellPanesOfCleanup();

  sync::SyncSequence* const sequence_;
  const std::function<std::string()> device_name_;
  const std::function<std::string()> new_profile_name_;
  // The context's parts (SyncHostConfig).
  const bool start_over_requests_;
  const std::function<void(std::function<void(sync::FreshSignInResult)>)>
      begin_fresh_sign_in_;
  const std::function<void()> cancel_fresh_sign_in_;
  const std::function<void(const std::string&)> note_;
  // Attached in Make, detached at End and in the destructor.
  const std::shared_ptr<SyncInputs> inputs_;
  const std::function<void(sync::DeviceKeyVault&, std::function<void(bool)>)>
      availability_;
  const ToHost to_host_;
  std::unique_ptr<Notes> notes_;
  std::unique_ptr<KeyListener> key_listener_;
  std::unique_ptr<sync::HttpPort> http_;
  // Null without the configuration's make_stream. Without Retire (the
  // mount never pumped) no stream was opened, so the router's close task
  // does not use it (stream_pump.cc Drop).
  std::unique_ptr<sync::StreamPort> stream_;
  std::unique_ptr<sync::DeviceKeyVault> vault_;
  // Null without the cleanup's configuration; taken by Retire like vault_.
  std::unique_ptr<sync::CleanupRecordStore> record_;
  // Null without make_replace_record; taken by Retire like record_.
  std::unique_ptr<sync::ReplaceRecordStore> replace_record_;
  const std::function<std::optional<std::string>(
      const std::vector<std::string>&)>
      replace_duties_;

  // Destroyed by Retire, under |parts_mutex_| (CloseEffects may run on
  // another thread meanwhile); Retire also takes http_ and vault_ under it.
  std::mutex parts_mutex_;
  std::unique_ptr<sync::KeyEffects> key_effects_;
  std::unique_ptr<sync::SyncRouter> router_;

  // UI thread only.
  runtime::Mount* mount_ = nullptr;
  std::string store_;
  // Used on the UI thread only; may be destroyed on another thread after
  // the host's last use (End), with the mount: the owner's release orders
  // it (the sequence's last task, the registry or the UI drops it last).
  std::unique_ptr<sync::SyncStateModel> model_;
  // Made with the model when the mount has a cleanup record.
  std::unique_ptr<sync::CleanupWork> cleanup_;
  sync::CleanupWork::Listener cleanup_listener_;
  // The cleanup asked for and not ended (its mode), whether it was sent, and
  // the last outcome (SyncCleanupView::last).
  std::optional<host_v1::SyncCleanupMode> cleanup_asked_;
  bool cleanup_sent_ = false;
  // While RunCleanup holds the panes: nothing is sent yet.
  bool cleanup_holding_ = false;
  // The running the panes were last told (CleanupView().running).
  bool told_running_ = false;
  std::optional<sync::CleanupOutcome> cleanup_last_;
  // Start ran: the cleanup work had its OnMountReady.
  bool started_ = false;
  // The replace's resume at this mount (made with the model when the mount has
  // a replace record), and whether Start ran it.
  std::unique_ptr<sync::ReplaceResume> replace_resume_;
  bool resume_started_ = false;
  std::vector<std::weak_ptr<SyncSetupHandle::Slot>> setups_;
  std::vector<std::weak_ptr<SyncPaneHandle::Slot>> panes_;
  bool ended_ = false;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_SYNC_HOST_H_
