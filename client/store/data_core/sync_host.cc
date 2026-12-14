// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_host.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/store/data_core/account_sync.h"
#include "client/store/data_core/sync_sequence.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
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

namespace phi_client::data_core {

namespace {

using runtime::CoreStatus;
using Submitted = sync::SyncStateModel::Submitted;
using SubmitStatus = sync::SyncStateModel::SubmitStatus;

// The platform the setup registers this device with.
constexpr char kPlatform[] = "linux";
// The device's name when the host name is empty or unreadable.
constexpr char kDefaultDeviceName[] = "Linux device";

Submitted ToSubmitted(const runtime::Mount::SubmitResult& result) {
  Submitted submitted;
  if (result.status == CoreStatus::kOk) {
    submitted.status = SubmitStatus::kAccepted;
    submitted.ticket = result.ticket;
  } else if (result.status == CoreStatus::kBusy) {
    submitted.status = SubmitStatus::kBusy;
  }
  return submitted;
}

void Wipe(std::string& text) {
  volatile char* const bytes = text.data();
  for (size_t i = 0; i < text.size(); ++i) {
    bytes[i] = 0;
  }
  text.clear();
}

// Leaves |owned| to the process: never destroyed.
template <class T>
void Leak(std::unique_ptr<T> owned) {
  [[maybe_unused]] T* const leaked = owned.release();
}

// The duties' wire word (SyncHostConfig::replace_duties); an unknown word
// is the app's "cannot say".
sync::ReplaceRefusal RefusalOfWord(const std::string& word) {
  if (word == "not_current") {
    return sync::ReplaceRefusal::kNotCurrent;
  }
  if (word == "importing") {
    return sync::ReplaceRefusal::kImporting;
  }
  if (word == "agent_running") {
    return sync::ReplaceRefusal::kAgentRunning;
  }
  if (word == "default_space") {
    return sync::ReplaceRefusal::kDefaultSpace;
  }
  if (word == "windows_stayed") {
    return sync::ReplaceRefusal::kWindowsStayed;
  }
  return sync::ReplaceRefusal::kUnknown;
}

std::string HostName() {
  char name[256] = {};
  if (gethostname(name, sizeof(name) - 1) != 0) {
    return std::string();
  }
  return std::string(name);
}

}  // namespace

std::string SyncDeviceName(const std::string& name) {
  return name.empty() ? std::string(kDefaultDeviceName) : name;
}

// --- SyncSetupHandle ---

struct SyncSetupHandle::Slot {
  std::unique_ptr<sync::SetupFlow> flow;
  std::function<void()> on_change;
  std::function<void()> on_ended;
  // The handle is destroyed (the flow may live on for the call it is in),
  // and what the host does then; cleared when the mount ends.
  bool closed = false;
  std::function<void()> on_closed;
  // The fresh sign-in this setup began and that has not answered (its attempt),
  // and how to end it. The process has one sign-in at a time: a setup ends only
  // its own.
  bool signing_in = false;
  uint64_t sign_in_attempt = 0;
  std::function<void()> cancel_sign_in;
};

namespace {

// Ends the fresh sign-in |slot|'s setup began, once. The flow ends it itself
// only on its own Cancel (setup_flow.cc); a dropped handle and the mount's end
// come here.
void EndFreshSignIn(SyncSetupHandle::Slot& slot) {
  if (!slot.signing_in) {
    return;
  }
  slot.signing_in = false;
  const std::function<void()> cancel = slot.cancel_sign_in;
  if (cancel) {
    cancel();
  }
}

}  // namespace

SyncSetupHandle::SyncSetupHandle(std::shared_ptr<Slot> slot)
    : slot_(std::move(slot)) {}

SyncSetupHandle::~SyncSetupHandle() {
  slot_->closed = true;
  // The flow's destructor ends no sign-in. Closed first: the sign-in's
  // kCancelled reaches no flow.
  EndFreshSignIn(*slot_);
  const std::function<void()> on_closed =
      std::exchange(slot_->on_closed, nullptr);
  if (on_closed) {
    on_closed();
  }
}

void SyncSetupHandle::SetOnChange(std::function<void()> on_change) {
  slot_->on_change = std::move(on_change);
}

void SyncSetupHandle::SetOnEnded(std::function<void()> on_ended) {
  slot_->on_ended = std::move(on_ended);
}

bool SyncSetupHandle::ended() const {
  return !slot_->flow;
}

sync::SetupView SyncSetupHandle::view() const {
  if (!slot_->flow) {
    sync::SetupView closed;
    closed.page = sync::SetupPage::kClosed;
    return closed;
  }
  return slot_->flow->view();
}

std::string_view SyncSetupHandle::recovery_code() const {
  return slot_->flow ? slot_->flow->recovery_code() : std::string_view();
}

sync::SetupFlow* SyncSetupHandle::flow() const {
  return slot_->flow.get();
}

void SyncSetupHandle::Start() {
  if (sync::SetupFlow* setup = flow()) {
    setup->Start();
  }
}
void SyncSetupHandle::Begin() {
  if (sync::SetupFlow* setup = flow()) {
    setup->Begin();
  }
}
void SyncSetupHandle::CodeSaved() {
  if (sync::SetupFlow* setup = flow()) {
    setup->CodeSaved();
  }
}
void SyncSetupHandle::ShowCodeAgain() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ShowCodeAgain();
  }
}
void SyncSetupHandle::Confirm(std::string_view code) {
  if (sync::SetupFlow* setup = flow()) {
    setup->Confirm(code);
  }
}
void SyncSetupHandle::ChooseRecoveryCode() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseRecoveryCode();
  }
}
void SyncSetupHandle::RequestApproval() {
  if (sync::SetupFlow* setup = flow()) {
    setup->RequestApproval();
  }
}
void SyncSetupHandle::Tick() {
  if (sync::SetupFlow* setup = flow()) {
    setup->Tick();
  }
}
void SyncSetupHandle::UseRecoveryCode() {
  if (sync::SetupFlow* setup = flow()) {
    setup->UseRecoveryCode();
  }
}
void SyncSetupHandle::Join(std::string_view code) {
  if (sync::SetupFlow* setup = flow()) {
    setup->Join(code);
  }
}
void SyncSetupHandle::Retry() {
  if (sync::SetupFlow* setup = flow()) {
    setup->Retry();
  }
}
void SyncSetupHandle::Cancel() {
  if (sync::SetupFlow* setup = flow()) {
    setup->Cancel();
  }
}

void SyncSetupHandle::ChooseProfile(const std::string& local,
                                    sync::ProfileTarget target) {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseProfile(local, std::move(target));
  }
}

void SyncSetupHandle::ChooseAccountProfile(
    const std::string& account,
    std::optional<sync::AccountProfileTarget> target) {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseAccountProfile(account, std::move(target));
  }
}

void SyncSetupHandle::ChooseSpace(const std::string& local,
                                  sync::SpaceTarget target) {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseSpace(local, std::move(target));
  }
}

void SyncSetupHandle::PairingContinue() {
  if (sync::SetupFlow* setup = flow()) {
    setup->PairingContinue();
  }
}

void SyncSetupHandle::PairingBack() {
  if (sync::SetupFlow* setup = flow()) {
    setup->PairingBack();
  }
}

void SyncSetupHandle::FinishPairing() {
  if (sync::SetupFlow* setup = flow()) {
    setup->FinishPairing();
  }
}

void SyncSetupHandle::ChooseMerge() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseMerge();
  }
}

void SyncSetupHandle::ChooseAccountData() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ChooseAccountData();
  }
}

void SyncSetupHandle::BackToMethod() {
  if (sync::SetupFlow* setup = flow()) {
    setup->BackToMethod();
  }
}

void SyncSetupHandle::ConfirmReplace() {
  // The duties may end the mount, which drops the flow: the slot is held.
  const std::shared_ptr<Slot> slot = slot_;
  if (sync::SetupFlow* setup = flow()) {
    setup->ConfirmReplace();
  }
}

void SyncSetupHandle::RetryReplace() {
  if (sync::SetupFlow* setup = flow()) {
    setup->RetryReplace();
  }
}

void SyncSetupHandle::ShowStartOver() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ShowStartOver();
  }
}

void SyncSetupHandle::LeaveStartOver() {
  if (sync::SetupFlow* setup = flow()) {
    setup->LeaveStartOver();
  }
}

void SyncSetupHandle::StartOverAgain() {
  if (sync::SetupFlow* setup = flow()) {
    setup->StartOverAgain();
  }
}

void SyncSetupHandle::ContinueStartOver() {
  if (sync::SetupFlow* setup = flow()) {
    setup->ContinueStartOver();
  }
}

void SyncSetupHandle::CancelStartOverSignIn() {
  if (sync::SetupFlow* setup = flow()) {
    setup->CancelStartOverSignIn();
  }
}

void SyncSetupHandle::CancelStartOverRequest() {
  if (sync::SetupFlow* setup = flow()) {
    setup->CancelStartOverRequest();
  }
}

void SyncSetupHandle::FinishStartOver() {
  if (sync::SetupFlow* setup = flow()) {
    setup->FinishStartOver();
  }
}

// --- SyncPaneHandle ---

struct SyncPaneHandle::Slot {
  // Dropped when the handle is destroyed or the mount ends.
  std::unique_ptr<sync::PaneWork> work;
  sync::SyncView sync;
  // What the owner was last told of (or could read at the open).
  sync::PaneView told_pane;
  sync::SyncView told_sync;
  // The mount's cleanup as the host last handed it, and what the owner was last
  // told of it.
  SyncCleanupView cleanup;
  SyncCleanupView told_cleanup;
  std::function<void()> on_change;
  std::function<void()> on_ended;
  // What the host does when the handle is destroyed (a cleanup that waited
  // for this pane's turn goes); cleared when the mount ends.
  std::function<void()> on_closed;

  // True while on_change runs: it is not called from inside itself.
  bool telling = false;

  // Tells the owner of each change of either view, one call for what changed
  // together. The caller holds the slot: the owner may destroy the handle.
  void Notify() {
    if (telling) {
      return;  // Told after the call in progress returns.
    }
    telling = true;
    while (work && (work->view() != told_pane || sync != told_sync ||
                    cleanup != told_cleanup)) {
      told_pane = work->view();
      told_sync = sync;
      told_cleanup = cleanup;
      const std::function<void()> changed = on_change;
      if (changed) {
        changed();
      }
    }
    telling = false;
  }
};

SyncPaneHandle::SyncPaneHandle(std::shared_ptr<Slot> slot)
    : slot_(std::move(slot)) {}

SyncPaneHandle::~SyncPaneHandle() {
  slot_->on_change = nullptr;
  slot_->on_ended = nullptr;
  // The work may be in the call that brought us here (its listener may
  // destroy it: pane_work.h).
  slot_->work.reset();
  const std::function<void()> on_closed =
      std::exchange(slot_->on_closed, nullptr);
  if (on_closed) {
    on_closed();
  }
}

void SyncPaneHandle::SetOnChange(std::function<void()> on_change) {
  slot_->on_change = std::move(on_change);
}

void SyncPaneHandle::SetOnEnded(std::function<void()> on_ended) {
  slot_->on_ended = std::move(on_ended);
}

bool SyncPaneHandle::ended() const {
  return !slot_->work;
}

sync::PaneView SyncPaneHandle::view() const {
  return slot_->work ? slot_->work->view() : sync::PaneView();
}

sync::SyncView SyncPaneHandle::sync_view() const {
  return slot_->sync;
}

SyncCleanupView SyncPaneHandle::cleanup_view() const {
  if (!slot_->work) {
    return SyncCleanupView();
  }
  SyncCleanupView view = slot_->cleanup;
  // The pane's own part: its turn, and its devices read after the outcome.
  view.running = view.running || slot_->work->view().exclusive_running;
  return view;
}

void SyncPaneHandle::Tick() {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->Tick();
  }
}

void SyncPaneHandle::Approve(std::string_view request_id,
                             std::string_view verification_code) {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->Approve(request_id, verification_code);
  }
}

void SyncPaneHandle::Deny(std::string_view request_id) {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->Deny(request_id);
  }
}

void SyncPaneHandle::ApproveStartOver(std::string_view join_request_id,
                                      std::string_view verification_code) {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->ApproveStartOver(join_request_id, verification_code);
  }
}

void SyncPaneHandle::DeclineStartOver() {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->DeclineStartOver();
  }
}

void SyncPaneHandle::DismissStartOverAnswer() {
  const std::shared_ptr<Slot> slot = slot_;
  if (slot->work) {
    slot->work->DismissStartOverAnswer();
  }
}

std::unique_ptr<SyncPaneHandle> SyncHost::OpenPane() {
  if (!model_ || ended_) {
    return nullptr;
  }
  auto slot = std::make_shared<SyncPaneHandle::Slot>();
  SyncPaneHandle::Slot* const raw = slot.get();
  slot->sync = model_->view();
  slot->work = std::make_unique<sync::PaneWork>(
      store_, [this](const host_v1::Submission& work) { return Submit(work); },
      [this](const std::string& line) { Note(line); });
  // Every caller of the work holds the slot, so |raw| is there.
  slot->work->SetListener([this, raw] {
    raw->Notify();
    // The last pane's devices read after an outcome ends the cleanup for every
    // pane (the listener is called from a copy).
    if (CleanupRunning() != told_running_) {
      TellPanesOfCleanup();
    }
  });
  // Listed first: a cleanup sent from this pane's turn reaches it.
  std::erase_if(panes_, [](const auto& pane) { return pane.expired(); });
  panes_.push_back(slot);
  slot->cleanup = CleanupView();
  slot->on_closed = [this] { SendCleanupWhenReady(); };
  // The view before Open (pane_work.h): the first reads go at once
  // (Mac DataCoreSyncPaneView.swift:93-96).
  slot->work->OnSyncView(slot->sync);
  // While a cleanup runs the first reads wait for it (Mac's pane model and its
  // queue outlive the pane, DataCoreSyncPaneView.swift: 104-116, and bind's
  // read goes through `work.run`, :350).
  if (cleanup_asked_) {
    slot->work->Hold([this] { SendCleanupWhenReady(); });
  }
  slot->work->Open();
  if (SetupOpen()) {
    slot->work->SetSetupOpen(true);
  }
  slot->told_pane = slot->work->view();
  slot->told_sync = slot->sync;
  slot->told_cleanup = slot->cleanup;
  return std::make_unique<SyncPaneHandle>(std::move(slot));
}

void SyncHost::ForEachPane(
    const std::function<void(SyncPaneHandle::Slot&)>& input) {
  const std::vector<std::weak_ptr<SyncPaneHandle::Slot>> panes = panes_;
  for (const std::weak_ptr<SyncPaneHandle::Slot>& weak : panes) {
    const std::shared_ptr<SyncPaneHandle::Slot> slot = weak.lock();
    if (slot && slot->work) {
      input(*slot);
    }
  }
}

void SyncHost::EndPanes() {
  ForEachPane([](SyncPaneHandle::Slot& slot) {
    // The end is told instead of a change.
    slot.on_change = nullptr;
    slot.on_closed = nullptr;
    slot.sync = sync::SyncView();
    slot.work->OnEnded();
    const std::function<void()> on_ended = slot.on_ended;
    if (on_ended) {
      on_ended();
    }
    slot.work.reset();
  });
  panes_.clear();
}

void SyncHost::OnSyncViewChanged() {
  // A copy: an owner's callback may change the model's view.
  const sync::SyncView view = model_->view();
  ForEachPane([&view](SyncPaneHandle::Slot& slot) {
    slot.sync = view;
    slot.work->OnSyncView(view);
    // Nothing more when the work's own change already told it.
    slot.Notify();
  });
}

bool SyncHost::SetupOpen() const {
  return std::any_of(setups_.begin(), setups_.end(), [](const auto& weak) {
    const std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock();
    return slot && slot->flow && !slot->closed;
  });
}

void SyncHost::TellPanesSetupOpen() {
  ForEachPane([this](SyncPaneHandle::Slot& slot) {
    // Asked for each pane: an owner told of one may open or close a setup.
    slot.work->SetSetupOpen(SetupOpen());
  });
}

// --- SyncHost ---

// The kernel's refusals of the layer's own answers, for the log (on the
// sequence): the effect's kind and the status only (ports.h SyncNotes).
class SyncHost::Notes final : public sync::SyncNotes {
 public:
  explicit Notes(const SyncHost* host) : host_(host) {}
  void OnAnswerRefused(std::string_view kind, CoreStatus status) override {
    host_->Note("the answer of " + std::string(kind) + " was refused (" +
                std::to_string(static_cast<unsigned>(status)) + ")");
  }

 private:
  const SyncHost* const host_;
};

// The key effects' listener, on the sequence: handed to the UI thread through
// the mount's queue.
class SyncHost::KeyListener final : public sync::KeyStoreListener {
 public:
  explicit KeyListener(KeyStoreSignal signal) : signal_(std::move(signal)) {}
  void OnKeyStoreUnreadable(bool unreadable) override {
    if (signal_) {
      signal_(unreadable);
    }
  }

 private:
  const KeyStoreSignal signal_;
};

SyncHost::SyncHost(const SyncHostConfig& config,
                   KeyStoreSignal key_store,
                   ToHost to_host)
    : sequence_(config.sequence ? config.sequence : &ProcessSyncSequence()),
      device_name_(config.device_name),
      new_profile_name_(config.new_profile_name),
      start_over_requests_(config.start_over_requests),
      begin_fresh_sign_in_(config.begin_fresh_sign_in),
      cancel_fresh_sign_in_(config.cancel_fresh_sign_in),
      note_(config.note),
      inputs_(config.inputs),
      availability_(config.availability),
      to_host_(std::move(to_host)),
      notes_(std::make_unique<Notes>(this)),
      key_listener_(std::make_unique<KeyListener>(std::move(key_store))),
      replace_duties_(config.replace_duties) {}

std::unique_ptr<SyncHost> SyncHost::Make(const SyncHostConfig& config,
                                         const DataCoreAccount& account,
                                         runtime::EventSink& mount_sink,
                                         KeyStoreSignal key_store,
                                         ToHost to_host) {
  if (!config.make_http || !config.make_vault) {
    return nullptr;
  }
  std::unique_ptr<SyncHost> host(
      new SyncHost(config, std::move(key_store), std::move(to_host)));
  host->http_ = config.make_http();
  // The invalidation stream, when the client gives one; right after the http
  // port (SyncHostConfig::make_stream).
  if (host->http_ && config.make_stream) {
    host->stream_ = config.make_stream();
  }
  host->vault_ = config.make_vault(account);
  if (!host->http_ || !host->vault_) {
    return nullptr;
  }
  // The cleanup's record and the vault's rotation side, only for an account's
  // store, as the device key (Mac AccountDataCore.swift:644: the cleanup
  // effects only `owner.syncs`).
  sync::DeviceKeyRotationVault* rotation = nullptr;
  if (config.make_record && config.rotation) {
    rotation = config.rotation(*host->vault_);
    if (rotation) {
      host->record_ = config.make_record(account);
    }
  }
  // The replace record, only for an account's store with sync (Mac
  // AccountDataCore.swift:183-185, :817).
  if (config.make_replace_record) {
    host->replace_record_ = config.make_replace_record(account);
  }
  // The key effects first, as the router's `others`; then the router. With the
  // record and the rotation the key effects answer the three cleanup effects
  // (key_effects.h); the quiesce's hook closes this mount's stream (Mac
  // AccountDataCore.swift:323-327, quiesceSync, without the Chromium
  // passphrases).
  sync::KeyEffects::Ports keys;
  keys.sequence = host->sequence_;
  keys.vault = host->vault_.get();
  keys.notes = host->notes_.get();
  keys.listener = host->key_listener_.get();
  if (host->record_) {
    keys.record = host->record_.get();
    keys.rotation = rotation;
    SyncHost* const raw = host.get();
    keys.quiesce = [raw] { raw->Quiesce(); };
  }
  host->key_effects_ = std::make_unique<sync::KeyEffects>(keys);
  sync::SyncRouter::Ports ports;
  ports.sequence = host->sequence_;
  ports.http = host->http_.get();
  ports.notes = host->notes_.get();
  // Null: the stream is declined (the kernel's form).
  ports.stream = host->stream_.get();
  host->router_ = std::make_unique<sync::SyncRouter>(ports, mount_sink,
                                                     host->key_effects_.get());
  if (host->inputs_) {
    host->inputs_->Attach(host.get());
  }
  return host;
}

SyncHost::~SyncHost() {
  if (inputs_) {
    inputs_->Detach(this);
  }
  // A host destroyed without End (a mount that never opened): the flows go
  // first, without a notice (nobody holds one before MountReady).
  for (const std::weak_ptr<SyncSetupHandle::Slot>& weak : setups_) {
    if (std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock()) {
      slot->on_closed = nullptr;
      slot->flow.reset();
    }
  }
  for (const std::weak_ptr<SyncPaneHandle::Slot>& weak : panes_) {
    if (std::shared_ptr<SyncPaneHandle::Slot> slot = weak.lock()) {
      slot->on_closed = nullptr;
    }
  }
  ForEachPane([](SyncPaneHandle::Slot& slot) { slot.work.reset(); });
  model_.reset();
  // Without Retire (the mount never pumped): the router before its
  // `others`, both before the ports (the members' order).
  std::lock_guard<std::mutex> lock(parts_mutex_);
  router_.reset();
  key_effects_.reset();
}

runtime::EventSink& SyncHost::sink() {
  return router_->sink();
}

runtime::SyncEffects* SyncHost::effects() {
  return router_.get();
}

void SyncHost::Attach(runtime::Mount& mount) {
  mount_ = &mount;
  router_->Attach(mount);
}

void SyncHost::OnReady(const std::string& store) {
  if (model_ || ended_) {
    return;
  }
  store_ = store;
  model_ = std::make_unique<sync::SyncStateModel>(
      store_, [this](const host_v1::Submission& work) { return Submit(work); },
      [this](const std::string& line) { Note(line); });
  model_->SetListener([this] { OnSyncViewChanged(); });
  if (record_) {
    // One cleanup work per mount of an account's store.
    cleanup_ = std::make_unique<sync::CleanupWork>(
        store_,
        [this](const host_v1::Submission& work) { return Submit(work); },
        [this] { ReadRecord(); },
        [this](sync::CleanupWork::RecordChange change) {
          UpdateRecord(std::move(change));
        },
        [this](const std::string& line) { Note(line); });
    cleanup_->SetListener([this](const sync::CleanupOutcome& outcome) {
      OnCleanupOutcome(outcome);
    });
    // The panes' "Try again" follows the record.
    cleanup_->SetRecordListener([this] { TellPanesOfCleanup(); });
  }
  if (replace_record_) {
    // The replace's resume at this mount.
    replace_resume_ = std::make_unique<sync::ReplaceResume>(
        store_,
        [this](const host_v1::Submission& work) { return Submit(work); },
        [this] {
          ReadReplaceRecord(
              [](SyncHost& host, const sync::ReplaceRecordRead& read) {
                if (host.replace_resume_) {
                  host.replace_resume_->OnRecordRead(read);
                }
              });
        },
        [this](sync::ReplaceRecord record) {
          WriteReplaceRecord(std::move(record), [](SyncHost& host, bool done) {
            if (host.replace_resume_) {
              host.replace_resume_->OnRecordChanged(done);
            }
          });
        },
        [this] {
          RemoveReplaceRecord([](SyncHost& host, bool done) {
            if (host.replace_resume_) {
              host.replace_resume_->OnRecordChanged(done);
            }
          });
        },
        [this](const std::string& line) { Note(line); });
  }
}

void SyncHost::Start() {
  // After the source's first load (Mac AccountDataCore.swift:775, startSync in
  // install, after the first data).
  if (model_ && !ended_) {
    model_->OnMountReady();
  }
  // Then a pending cleanup resumes (Mac AccountDataCore.swift:776-777).
  if (cleanup_ && !ended_ && !started_) {
    started_ = true;
    cleanup_->OnMountReady();
  }
  // Then a replace the record keeps is sent again, once per mount, without a
  // setup (Mac AccountDataCore.swift:778-781).
  if (replace_resume_ && !ended_ && !resume_started_) {
    resume_started_ = true;
    replace_resume_->OnMountReady();
  }
}

void SyncHost::OnCompleted(const host_v1::Completed& completed) {
  if (model_) {
    model_->OnCompleted(completed);
  }
  if (cleanup_) {
    cleanup_->OnCompleted(completed);
  }
  if (replace_resume_) {
    replace_resume_->OnCompleted(completed);
  }
  // A copy: a flow's owner may open or close a setup from its callback.
  const std::vector<std::weak_ptr<SyncSetupHandle::Slot>> setups = setups_;
  for (const std::weak_ptr<SyncSetupHandle::Slot>& weak : setups) {
    std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock();
    if (slot && slot->flow) {
      slot->flow->OnCompleted(completed);
    }
  }
  ForEachPane([&completed](SyncPaneHandle::Slot& slot) {
    slot.work->OnCompleted(completed);
  });
}

void SyncHost::OnSyncStatus(const host_v1::SyncStatusChanged& status) {
  if (model_) {
    model_->OnSyncStatus(status);
  }
  // READY releases a held barrier (Mac AccountDataCore.swift:225-232).
  if (cleanup_) {
    cleanup_->OnSyncStatus(status);
  }
}

void SyncHost::OnSyncReport(const host_v1::SyncReport& report) {
  if (model_) {
    model_->OnSyncReport(report);
  }
}

void SyncHost::OnStartOverNotice() {
  // Mac PANE:176-185: an open setup's waiting or ready page reads its request
  // (FLOW:788-793). The panes' work does nothing while a setup is open
  // (pane_work.cc), so both are told and never both read. A copy: an owner may
  // open or close a setup from its callback.
  const std::vector<std::weak_ptr<SyncSetupHandle::Slot>> setups = setups_;
  for (const std::weak_ptr<SyncSetupHandle::Slot>& weak : setups) {
    const std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock();
    if (slot && slot->flow && !slot->closed) {
      slot->flow->OnStartOverNotice();
    }
  }
  ForEachPane(
      [](SyncPaneHandle::Slot& slot) { slot.work->OnStartOverNotice(); });
}

void SyncHost::OnKeyStoreUnreadable(bool unreadable) {
  if (model_) {
    model_->SetKeyStoreLocked(unreadable);
  }
}

void SyncHost::End() {
  if (ended_) {
    return;
  }
  ended_ = true;
  if (inputs_) {
    inputs_->Detach(this);
  }
  // No setup's destruction reaches a pane from here on.
  for (const std::weak_ptr<SyncSetupHandle::Slot>& weak : setups_) {
    if (std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock()) {
      slot->on_closed = nullptr;
    }
  }
  // Before the model: its end is no change for a pane's owner.
  EndPanes();
  if (model_) {
    model_->OnEnded();
  }
  if (cleanup_) {
    cleanup_->OnEnded();
  }
  if (replace_resume_) {
    replace_resume_->OnEnded();
  }
  // A cleanup in flight is never told after the end (cleanup_work.cc), so
  // running ends here.
  cleanup_asked_.reset();
  cleanup_sent_ = false;
  // Each setup's owner is told before its flow goes.
  const std::vector<std::weak_ptr<SyncSetupHandle::Slot>> setups =
      std::move(setups_);
  setups_.clear();
  for (const std::weak_ptr<SyncSetupHandle::Slot>& weak : setups) {
    std::shared_ptr<SyncSetupHandle::Slot> slot = weak.lock();
    if (!slot || !slot->flow) {
      continue;
    }
    const std::function<void()> on_ended = slot->on_ended;
    if (on_ended) {
      on_ended();
    }
    slot->flow.reset();
    // After the flow, so that its kCancelled reaches nothing.
    EndFreshSignIn(*slot);
  }
  CloseEffects();
}

std::unique_ptr<SyncSetupHandle> SyncHost::MakeSetup() {
  if (!model_ || ended_) {
    return nullptr;
  }
  auto slot = std::make_shared<SyncSetupHandle::Slot>();
  SyncSetupHandle::Slot* const raw = slot.get();
  slot->flow = std::make_unique<sync::SetupFlow>(
      store_, DeviceName(), kPlatform,
      [this](const host_v1::Submission& work) { return Submit(work); },
      [this](const host_v1::Submission& work, std::string_view secret) {
        return SubmitSecret(work, secret);
      },
      [this](uint64_t ticket) { return TakeSecret(ticket); },
      // Mac DataCoreSyncPaneView.swift:133-135: a paired setup starts sync.
      [this] {
        if (model_) {
          model_->OnSetupPaired();
        }
        // Mac DataCoreSyncPaneView.swift:144-147: the cleanup's message no
        // longer describes this device.
        if (cleanup_last_) {
          cleanup_last_.reset();
          TellPanesOfCleanup();
        }
        // Mac DataCoreSyncPaneView.swift:135, :144-147.
        ForEachPane(
            [](SyncPaneHandle::Slot& slot) { slot.work->OnSetupPaired(); });
      },
      [this](const std::string& line) { Note(line); },
      // The client catalog's name (account_sync.cc).
      new_profile_name_ ? new_profile_name_()
                        : std::string(sync::SetupFlow::kDefaultNewProfileName),
      StartOverContextFor(slot), ReplaceContextFor(slot));
  // The flow lives in the slot: while it calls its listener the slot is
  // there. A copy of the callback: the owner may destroy the handle in it.
  slot->flow->SetListener([raw] {
    const std::function<void()> on_change = raw->on_change;
    if (on_change) {
      on_change();
    }
  });
  raw->on_closed = [this] { TellPanesSetupOpen(); };
  setups_.push_back(slot);
  auto handle = std::make_unique<SyncSetupHandle>(std::move(slot));
  // The panes wait while it is open (Mac DataCoreSyncPaneView.swift:172).
  TellPanesSetupOpen();
  return handle;
}

std::optional<sync::StartOverContext> SyncHost::StartOverContextFor(
    const std::weak_ptr<SyncSetupHandle::Slot>& slot) const {
  // Mac AccountDataCore.swift:281-286: only where the mount asks for
  // requests to start over, with the user's fresh sign-in.
  if (!start_over_requests_ || !begin_fresh_sign_in_ ||
      !cancel_fresh_sign_in_) {
    return std::nullopt;
  }
  if (const std::shared_ptr<SyncSetupHandle::Slot> held = slot.lock()) {
    held->cancel_sign_in = cancel_fresh_sign_in_;
  }
  sync::StartOverContext context;
  context.begin_sign_in = [slot,
                           begin = begin_fresh_sign_in_](uint64_t attempt) {
    const std::shared_ptr<SyncSetupHandle::Slot> held = slot.lock();
    if (!held) {
      return;
    }
    held->signing_in = true;
    held->sign_in_attempt = attempt;
    // The result may come from inside: the flow takes it there (CallOut).
    // It reaches the flow while this setup's handle and the mount live.
    begin([slot, attempt](sync::FreshSignInResult result) {
      const std::shared_ptr<SyncSetupHandle::Slot> held = slot.lock();
      if (!held) {
        return;
      }
      if (held->sign_in_attempt == attempt) {
        held->signing_in = false;
      }
      if (held->flow && !held->closed) {
        held->flow->OnFreshSignIn(attempt, result);
      }
    });
  };
  context.cancel_sign_in = [slot] {
    if (const std::shared_ptr<SyncSetupHandle::Slot> held = slot.lock()) {
      EndFreshSignIn(*held);
    }
  };
  return context;
}

const sync::SyncView* SyncHost::view() const {
  return model_ ? &model_->view() : nullptr;
}

void SyncHost::CloseEffects() {
  std::lock_guard<std::mutex> lock(parts_mutex_);
  CloseEffectsLocked();
}

void SyncHost::CloseEffectsLocked() {
  if (router_) {
    router_->Close();
  }
  if (key_effects_) {
    key_effects_->Close();
  }
}

void SyncHost::RetryHeldKeys() {
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (key_effects_) {
    key_effects_->RetryHeld();
  }
}

void SyncHost::KeyStoreAvailability(std::function<void(bool)> done) {
  // The vault is this host's until Retire (pump thread) takes it.
  std::unique_lock<std::mutex> lock(parts_mutex_);
  if (ended_ || !vault_) {
    lock.unlock();
    done(false);
    return;
  }
  if (!availability_) {
    lock.unlock();
    done(true);
    return;
  }
  // Only queues a job on the vault's worker.
  availability_(*vault_, std::move(done));
}

void SyncHost::OnSignInCompleted() {
  if (model_ && !ended_) {
    model_->OnSignInCompleted();
  }
}

void SyncHost::OnTokenRenewed() {
  if (model_ && !ended_) {
    model_->OnTokenRenewed();
  }
}

void SyncHost::OnForeground() {
  if (RoundAllowed()) {
    model_->OnForeground();
  }
}

void SyncHost::Retire(std::shared_ptr<void> keep) {
  {
    std::lock_guard<std::mutex> lock(parts_mutex_);
    CloseEffectsLocked();
    // The router before its `others` (sync_router.h).
    router_.reset();
    key_effects_.reset();
  }
  // The ports and the vault go with the sequence's last task of this mount,
  // after every task the router and the key effects posted; |keep| holds the
  // kernel's mount, its CoreApi and this host's notes and listener until then.
  // Whoever drops the mount's last reference destroys it; the UI is done with
  // it by then (it holds a reference while it calls in).
  struct Last {
    std::unique_ptr<sync::StreamPort> stream;
    std::unique_ptr<sync::HttpPort> http;
    std::unique_ptr<sync::DeviceKeyVault> vault;
    std::unique_ptr<sync::CleanupRecordStore> record;
    std::unique_ptr<sync::ReplaceRecordStore> replace_record;
    std::shared_ptr<void> keep;
  };
  auto last = std::make_shared<Last>();
  {
    // KeyStoreAvailability reads the vault on the UI thread.
    std::lock_guard<std::mutex> lock(parts_mutex_);
    last->stream = std::move(stream_);
    last->http = std::move(http_);
    last->vault = std::move(vault_);
    last->record = std::move(record_);
    last->replace_record = std::move(replace_record_);
  }
  last->keep = std::move(keep);
  if (sequence_->Post([last] {
        // The record before |keep|: its answers queue on the mount.
        last->record.reset();
        last->replace_record.reset();
        last->vault.reset();
        // The router's close task ran before this one: it closed the
        // stream's connection through the port (sync_router.h).
        last->stream.reset();
        last->http.reset();
        last->keep.reset();
      })) {
    return;
  }
  // The exit: the sequence stopped without joining, so a task of this
  // mount may still be running. Everything it may use is left to the
  // process, the mount included (the vault's destructor would wait for
  // its job in hand).
  Leak(std::make_unique<std::shared_ptr<Last>>(std::move(last)));
}

void SyncHost::Note(const std::string& line) const {
  if (note_) {
    note_(line);
    return;
  }
  std::fprintf(stderr, "[PhiClient] sync: %s\n", line.c_str());
}

Submitted SyncHost::Submit(const host_v1::Submission& work) {
  if (!mount_) {
    return Submitted();
  }
  return ToSubmitted(mount_->Submit(work));
}

Submitted SyncHost::SubmitSecret(const host_v1::Submission& work,
                                 std::string_view secret) {
  if (!mount_) {
    return Submitted();
  }
  // The flow's view of the code; nothing of it is kept here.
  return ToSubmitted(mount_->SubmitSecret(work, secret));
}

std::optional<std::string> SyncHost::TakeSecret(uint64_t ticket) {
  std::optional<std::string> secret;
  if (!mount_) {
    return secret;
  }
  // Copied into the string the flow wipes; the core's buffer is wiped and freed
  // by the kernel when the call returns.
  const CoreStatus status =
      mount_->TakeSecret(ticket, [&secret](std::span<const uint8_t> bytes) {
        secret.emplace(reinterpret_cast<const char*>(bytes.data()),
                       bytes.size());
      });
  if (status != CoreStatus::kOk && secret) {
    Wipe(*secret);
    secret.reset();
  }
  return secret;
}

void SyncHost::SyncNow() {
  if (RoundAllowed()) {
    model_->SyncNow();
  }
}

void SyncHost::RunCleanup(host_v1::SyncCleanupMode mode) {
  // One at a time (Mac DataCoreSyncPaneView.swift:276).
  if (CleanupRunning()) {
    return;
  }
  // Only once the first load ended (Mac runs a cleanup over the installed
  // read model's session, AccountDataCore.swift:775-777) and before the end.
  if (!cleanup_ || !started_ || ended_) {
    sync::CleanupOutcome outcome;
    outcome.mode = mode;
    outcome.end = sync::CleanupOutcome::End::kUnavailable;
    OnCleanupOutcome(outcome);
    return;
  }
  // Running from the press (Mac :278); the work after each pane's turn
  // (:280).
  cleanup_asked_ = mode;
  cleanup_sent_ = false;
  // Every pane holds before any is told and before the work may go: an
  // owner's callback or a turn may close a pane, and a work refused at once
  // must find every pane held to release it.
  cleanup_holding_ = true;
  ForEachPane([this](SyncPaneHandle::Slot& slot) {
    slot.work->Hold([this] { SendCleanupWhenReady(); });
  });
  cleanup_holding_ = false;
  TellPanesOfCleanup();
  SendCleanupWhenReady();
}

void SyncHost::SendCleanupWhenReady() {
  if (!cleanup_asked_ || cleanup_sent_ || cleanup_holding_ || ended_ ||
      !cleanup_) {
    return;
  }
  bool ready = true;
  ForEachPane([&ready](SyncPaneHandle::Slot& slot) {
    ready = ready && slot.work->held();
  });
  if (!ready) {
    return;
  }
  cleanup_sent_ = true;
  // May tell OnCleanupOutcome before it returns (a refused submission).
  cleanup_->Run(*cleanup_asked_);
}

void SyncHost::OnCleanupOutcome(const sync::CleanupOutcome& outcome) {
  if (!ended_) {
    // Mac :281-285: the message, then each pane reads its devices; running
    // ends with that read (PaneWork's exclusive_running).
    cleanup_asked_.reset();
    cleanup_sent_ = false;
    cleanup_last_ = outcome;
    const SyncCleanupView view = CleanupView();
    ForEachPane([&view](SyncPaneHandle::Slot& slot) {
      slot.cleanup = view;
      slot.work->Release();
    });
    TellPanesOfCleanup();
  }
  TellCleanup(outcome);
}

void SyncHost::RetryPendingCleanup() {
  // Mac :288-293: the record's pending work; nothing without one.
  if (!cleanup_ || ended_) {
    return;
  }
  if (const std::optional<host_v1::SyncCleanupMode> mode =
          cleanup_->pending_mode()) {
    RunCleanup(*mode);
  }
}

bool SyncHost::CleanupRunning() const {
  if (ended_) {
    return false;
  }
  if (cleanup_asked_) {
    return true;
  }
  return std::any_of(panes_.begin(), panes_.end(), [](const auto& weak) {
    const std::shared_ptr<SyncPaneHandle::Slot> slot = weak.lock();
    return slot && slot->work && slot->work->view().exclusive_running;
  });
}

SyncCleanupView SyncHost::CleanupView() const {
  SyncCleanupView view;
  // Mac :276, :279: until every pane's devices read after the outcome.
  view.running = CleanupRunning();
  if (cleanup_) {
    view.pending = cleanup_->pending_mode();
  }
  view.last = cleanup_last_;
  return view;
}

void SyncHost::TellPanesOfCleanup() {
  // A copy: an owner's callback may change the host's cleanup.
  const SyncCleanupView view = CleanupView();
  told_running_ = view.running;
  ForEachPane([&view](SyncPaneHandle::Slot& slot) {
    slot.cleanup = view;
    slot.Notify();
  });
}

void SyncHost::TellCleanup(const sync::CleanupOutcome& outcome) {
  // A copy: the listener may set another listener.
  const sync::CleanupWork::Listener listener = cleanup_listener_;
  if (listener) {
    listener(outcome);
  }
}

void SyncHost::SetCleanupListener(sync::CleanupWork::Listener listener) {
  cleanup_listener_ = std::move(listener);
}

void SyncHost::ReadRecord() {
  // The record is this host's until Retire (pump thread) takes it; a read
  // asked after that is not answered: the mount ends.
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (!record_) {
    return;
  }
  // Every read is answered once, on the UI thread, in the order asked: the
  // store answers its calls in order and the mount's queue keeps it. A second
  // answer of one read is dropped.
  auto answered = std::make_shared<std::atomic<bool>>(false);
  record_->Read([answered, to_host = to_host_](
                    std::optional<sync::CleanupRecord> record) {
    if (answered->exchange(true) || !to_host) {
      return;
    }
    to_host([record = std::move(record)](SyncHost& host) mutable {
      if (host.cleanup_) {
        host.cleanup_->OnRecordRead(std::move(record));
      }
    });
  });
}

void SyncHost::UpdateRecord(sync::CleanupWork::RecordChange change) {
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (!record_) {
    return;
  }
  // The work reads the record again after it (cleanup_work.h).
  record_->Update(std::move(change), [](bool /*written*/) {});
}

void SyncHost::ReadReplaceRecord(
    std::function<void(SyncHost&, const sync::ReplaceRecordRead&)> answer) {
  // As ReadRecord: once, on the UI thread, in the order asked; nothing
  // after Retire took the record.
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (!replace_record_) {
    return;
  }
  auto answered = std::make_shared<std::atomic<bool>>(false);
  replace_record_->Read(
      [answered, to_host = to_host_,
       answer = std::move(answer)](sync::ReplaceRecordRead read) {
        if (answered->exchange(true) || !to_host) {
          return;
        }
        to_host([answer, read = std::move(read)](SyncHost& host) {
          answer(host, read);
        });
      });
}

void SyncHost::WriteReplaceRecord(sync::ReplaceRecord record,
                                  std::function<void(SyncHost&, bool)> answer) {
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (!replace_record_) {
    return;
  }
  auto answered = std::make_shared<std::atomic<bool>>(false);
  replace_record_->Write(
      std::move(record),
      [answered, to_host = to_host_, answer = std::move(answer)](bool done) {
        if (answered->exchange(true) || !to_host) {
          return;
        }
        to_host([answer, done](SyncHost& host) { answer(host, done); });
      });
}

void SyncHost::RemoveReplaceRecord(
    std::function<void(SyncHost&, bool)> answer) {
  std::lock_guard<std::mutex> lock(parts_mutex_);
  if (!replace_record_) {
    return;
  }
  auto answered = std::make_shared<std::atomic<bool>>(false);
  replace_record_->Remove(
      [answered, to_host = to_host_, answer = std::move(answer)](bool done) {
        if (answered->exchange(true) || !to_host) {
          return;
        }
        to_host([answer, done](SyncHost& host) { answer(host, done); });
      });
}

std::optional<sync::ReplaceContext> SyncHost::ReplaceContextFor(
    const std::weak_ptr<SyncSetupHandle::Slot>& slot) {
  // The replace is offered only with the record and the duties (Mac
  // DataCoreReplace.swift:248-253).
  if (!replace_record_ || !replace_duties_) {
    return std::nullopt;
  }
  sync::ReplaceContext context;
  context.duties =
      [duties = replace_duties_](const std::vector<std::string>& profiles)
      -> std::optional<sync::ReplaceRefusal> {
    const std::optional<std::string> word = duties(profiles);
    if (!word) {
      return std::nullopt;
    }
    return RefusalOfWord(*word);
  };
  context.new_operation = [] {
    std::string operation;
    return RandomOperation(&operation) ? operation : std::string();
  };
  // Each answer goes to this setup's flow while it is there.
  const auto flow_of = [](const std::weak_ptr<SyncSetupHandle::Slot>& weak)
      -> std::shared_ptr<SyncSetupHandle::Slot> {
    std::shared_ptr<SyncSetupHandle::Slot> held = weak.lock();
    return held && held->flow ? held : nullptr;
  };
  context.read_record = [this, slot, flow_of] {
    ReadReplaceRecord(
        [slot, flow_of](SyncHost&, const sync::ReplaceRecordRead& read) {
          if (const auto held = flow_of(slot)) {
            held->flow->OnReplaceRecordRead(read);
          }
        });
  };
  const auto changed = [slot, flow_of](SyncHost&, bool done) {
    if (const auto held = flow_of(slot)) {
      held->flow->OnReplaceRecordChanged(done);
    }
  };
  context.write_record = [this, changed](sync::ReplaceRecord record) {
    WriteReplaceRecord(std::move(record), changed);
  };
  context.remove_record = [this, changed] { RemoveReplaceRecord(changed); };
  return context;
}

void SyncHost::Quiesce() {
  // On the sequence, after the barrier was recorded (cleanup_effects.h).
  {
    std::lock_guard<std::mutex> lock(parts_mutex_);
    if (router_) {
      router_->CloseStream();
    }
  }
  // The work reads the record with the barrier.
  if (to_host_) {
    to_host_([](SyncHost& host) {
      if (host.cleanup_) {
        host.cleanup_->RecordChanged();
      }
    });
  }
}

bool SyncHost::RoundAllowed() const {
  return model_ && !ended_ && !(cleanup_ && cleanup_->barrier_held());
}

std::string SyncHost::DeviceName() const {
  return SyncDeviceName(device_name_ ? device_name_() : HostName());
}

}  // namespace phi_client::data_core
