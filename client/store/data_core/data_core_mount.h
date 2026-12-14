// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_DATA_CORE_MOUNT_H_
#define CLIENT_STORE_DATA_CORE_DATA_CORE_MOUNT_H_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/mount.h"

// The platform half of one data core mount, under mount_source.h: the pump
// thread, the hand-over of its events to the UI thread, the start-up wait,
// InitializeAccount on an empty account, and the close at an account switch and
// at exit.
//
// Threads. Each mount has one thread of its own, the pump thread: it calls
// the kernel's PumpOnce until the mount ended, then JoinClose until the
// worker is joined, and never runs the client's logic. What it receives
// for the UI thread goes into the mount's queue (one mutex), and it posts
// ONE drain task (DataCoreHost::post_from_any_thread) while none is
// pending. Everything else runs on the UI thread: the drain, the start-up
// wait (which drains the queue itself: a posted task cannot run while the
// UI thread waits), the profile list, every submission.

namespace phi_client::data_core {

namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;

class DataCoreMount;
class ProfileRecord;
class SyncHost;

// What the pump thread hands to the UI thread, one event at a time.
struct MountItem {
  enum class Kind {
    kReady,
    kUnavailable,
    kCompleted,
    kObserveProfiles,
    // observe_profile and delete_profile.
    kObserveProfile,
    kDeleteProfile,
    // check_profile_names, create_profile and compare_profile_names.
    kCheckProfileNames,
    kCreateProfile,
    kCompareProfileNames,
    // The Space effects of a deletion.
    kObserveSpace,
    kHideSpace,
    kChanged,
    // The core applied a scope choice by itself.
    kPinScopeApplied,
    // Queued by the UI thread itself (DataCoreMount::Wake).
    kWake,
    // The sync events and the key store's state told by the key effects.
    kSyncStatus,
    kSyncReport,
    kStartOverNotice,
    kKeyStore,
    // A task of the mount's sync host on the UI thread (the cleanup record's
    // reads, the quiesce's notice; SyncHost::ToHost).
    kSyncTask,
    kEnded,
  };
  Kind kind = Kind::kEnded;
  host_v1::MountReady ready;
  host_v1::MountUnavailable unavailable;
  host_v1::Completed completed;
  host_v1::Changed changed;
  host_v1::PinScopeApplied applied;
  // The Profile effects but observe_profiles: the effect as the core sent
  // it.
  host_v1::Effect effect;
  host_v1::ObserveSpace observe_space;
  host_v1::HideSpace hide_space;
  host_v1::SyncStatusChanged sync_status;
  host_v1::SyncReport sync_report;
  // kKeyStore: the store could not be read (true) or can again (false).
  bool key_store_unreadable = false;
  // kSyncTask.
  std::function<void(SyncHost&)> sync_task;
  // The effects' kinds: where the answer goes (any thread, once).
  std::optional<runtime::EffectReply> reply;
  runtime::EndReport end;
};

// What the mount hands on to the account's reader, on the UI thread. Every call
// comes from a drain or a wait of the mount; a listener may call Submit from
// inside it.
class MountListener {
 public:
  // The account has its first rows (its SETTINGS read listed some, or
  // InitializeAccount changed it): the families can be read.
  virtual void OnInitialized() {}
  // The core's Changed.
  virtual void OnChanged(const host_v1::Changed& /*changed*/) {}
  // The core applied a requested Pin scope by itself (phi_host.proto
  // PinScopeApplied), after the Changed that names PINS.
  virtual void OnPinScopeApplied(const host_v1::PinScopeApplied& /*applied*/) {}
  // Every Completed, after the mount handled its own: any of them may free
  // the core's mailbox for a read that was refused as BUSY.
  virtual void OnCompleted(const host_v1::Completed& /*completed*/) {}
  // The mount ended; nothing more arrives.
  virtual void OnEnded() {}
  // What the listener asked for with DataCoreMount::Wake, from a later
  // drain or wait.
  virtual void OnWake() {}
  // The Space effects of a deletion, answered with what these return. The
  // defaults promise nothing (effects.h Declined): "unavailable" (the deletion
  // fails and writes nothing) and UNKNOWN (the deletion stays open).
  virtual host_v1::SpaceObserved OnObserveSpace(
      const host_v1::ObserveSpace& /*effect*/) {
    host_v1::SpaceObserved answer;
    answer.kind.emplace<host_v1::SpaceObserved::kUnavailable>();
    return answer;
  }
  virtual host_v1::SpaceHideOutcome OnHideSpace(
      const host_v1::HideSpace& /*effect*/) {
    return host_v1::SpaceHideOutcome::kUnknown;
  }

 protected:
  ~MountListener() = default;
};

// Every mount that is open or still closing, for the drain task, a reopen
// of a directory whose close still runs, and the exit. Thread-safe; the
// process's own is never destroyed (other threads use it during exit).
class MountRegistry {
 public:
  // How the exit waits: at most |wait_ms| until |all_ended| holds, with
  // |lock| (of the registry's mutex) held and released as a
  // condition_variable wait does; true when it holds.
  using ExitWait = std::function<bool(std::unique_lock<std::mutex>& lock,
                                      std::condition_variable& changed,
                                      const std::function<bool()>& all_ended,
                                      uint32_t wait_ms)>;

  MountRegistry() = default;
  MountRegistry(const MountRegistry&) = delete;
  MountRegistry& operator=(const MountRegistry&) = delete;

  // The drain task (post_from_any_thread's task; |registry| is a
  // MountRegistry): every mount still here hands its queue to the UI
  // thread. A mount that is gone is not found: nothing happens for it.
  static void DrainTask(void* registry);

  void Add(std::shared_ptr<DataCoreMount> mount);
  // UI thread: returns when no mount of |directory| is still here (an account
  // closed and reopened at once: the old mount holds the core's lock until it
  // ends). No limit.
  void WaitForClosed(const std::string& directory);
  // The pump thread joined |mount|'s worker.
  void Finished(DataCoreMount* mount);
  // UI thread: |mount|'s source is gone.
  void Released(DataCoreMount* mount);
  // At exit: asks every mount here to close, then waits with |wait| at
  // most kDataCoreExitWaitMs for all to end. True when none is left.
  bool CloseAll(const ExitWait& wait);
  size_t size();

  // Tests only: called (registry lock held) when WaitForClosed starts to
  // wait.
  std::function<void()> on_wait_for_closed;

 private:
  // Drops |mount| when it is both finished and released. Lock held.
  void DropIfDone(DataCoreMount* mount);

  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::shared_ptr<DataCoreMount>> mounts_;
};

// The waits of the real exit: a condition_variable wait_for.
bool WaitForExit(std::unique_lock<std::mutex>& lock,
                 std::condition_variable& changed,
                 const std::function<bool()>& all_ended,
                 uint32_t wait_ms);

class DataCoreMount : public std::enable_shared_from_this<DataCoreMount> {
 public:
  struct Options {
    runtime::CoreApi* api = nullptr;
    DataCoreAccount account;
    DataCoreHost host;
    MountRegistry* registry = nullptr;
    // False in tests that drive the pump on their own thread (PumpStep).
    bool start_thread = true;
  };

  // UI thread: makes the control directory, starts the mount and its
  // thread and adds it to the registry. Null, with the reason on stderr
  // in |*why|, when the directory cannot be made or the core refuses the
  // request (nothing is left to join then).
  static std::shared_ptr<DataCoreMount> Open(Options options, std::string* why);

  DataCoreMount(const DataCoreMount&) = delete;
  DataCoreMount& operator=(const DataCoreMount&) = delete;
  ~DataCoreMount();

  // UI thread: waits, with no limit, until the mount is ready, unavailable or
  // over, handling the queue each time it is woken. True when ready.
  bool WaitUntilMounted();
  // UI thread: waits in the same way until |done| holds, or the mount is
  // unavailable or over (no limit). |done| is asked before the first wait and
  // after each batch of the queue.
  void WaitUntil(const std::function<bool()>& done);
  // UI thread: the one listener; null stops telling. One set while the
  // account already has its first rows is told so at once.
  void SetListener(MountListener* listener);
  // UI thread: queues an item that calls the listener's OnWake from the next
  // drain or wait, never from inside this call (a notice held during a write is
  // delivered that way).
  void Wake();
  // UI thread: the kernel's Submit (ready mounts only).
  runtime::Mount::SubmitResult Submit(const host_v1::Submission& submission);
  // UI thread: the framework's profile list, read fresh ("" without the
  // host function).
  std::string ListProfiles() const;
  // UI thread: the store of MountReady ("" before it).
  const std::string& store() const { return store_; }
  // UI thread: the account has its first rows.
  bool initialized() const { return initialized_; }
  // UI thread: the first rows cannot come in this mount: the SETTINGS read
  // failed or was refused, InitializeAccount was refused or did not change the
  // account, or an account without first rows was given no readable profile
  // list (the start-up wait ends then).
  bool initialization_failed() const { return initialization_failed_; }
  // UI thread: the mount ended after the client asked it to close (a CLEAN,
  // UNCLEAN or NOT_MOUNTED report after BeginClose; mount.cc Mount::End). Set
  // before MountListener::OnEnded.
  bool closed_by_host() const { return closed_by_host_; }
  // UI thread: handles every item queued so far, in order.
  void Drain();
  // UI thread: the source's first load ended: the sync, when the mount has one,
  // asks for the unlock.
  void StartSync();
  // The mount's sync (sync_host.h); null when it has none (no
  // configuration, the guest's store). UI thread for its UI-thread calls.
  SyncHost* sync_host() const { return sync_.get(); }
  // UI thread: the source is gone (an account switch): ends the sync, asks
  // the core to close and returns at once; the pump thread joins.
  void Release();
  // Any thread: closes the sync's effects, then begin_close with the core's
  // own deadline.
  void BeginClose();

  // The pump thread's body: PumpStep until it is over, then the join.
  void RunPump();
  // One PumpOnce; false when the pump is over (ended or failed).
  bool PumpStep();
  // JoinClose until the worker is joined (or the core refuses), then tells
  // the registry.
  void Join();

  const std::string& directory() const { return directory_; }
  // UI thread.
  // The core's MountUnavailable, when it sent one (UnavailableReason).
  const std::optional<host_v1::MountUnavailable>& unavailable() const {
    return unavailable_;
  }

 private:
  class Sink;
  class Profiles;
  class Spaces;

  DataCoreMount(Options options, std::string directory);

  // Pump thread: queues |item| and posts the drain when none is pending.
  void Push(MountItem item);
  // UI thread.
  void Handle(MountItem& item);
  void AnswerSpaceEffect(MountItem& item);
  void ReadSettings();
  void TryInitialize();
  void SetInitialized();
  void FailInitialization(const char* why);
  std::vector<MountItem> TakeItems();
  // delete_profile's answer: the native profile is deleted only when |effect|
  // names its incarnation (the record's) and is no lookup.
  host_v1::ProfileDeletionOutcome DeleteNativeProfile(
      const host_v1::DeleteProfile& effect);
  // The record of the native profiles' incarnations, made and read at its first
  // use; null without the host's user data directory. Shared: a creation the
  // framework answers after the mount ended still writes into it.
  std::shared_ptr<ProfileRecord> Record();
  // create_profile (Mac DataCoreProfiles.swift:305-339): answered at once, or
  // once the framework answered the creation.
  void CreateProfile(const host_v1::CreateProfile& effect,
                     const runtime::EffectReply& reply);
  // UI thread: an answer may still be sent (the source is there and the
  // mount did not end).
  bool Answering();

  Options options_;
  const std::string directory_;
  const std::chrono::steady_clock::time_point opened_at_;
  std::unique_ptr<Sink> sink_;
  std::unique_ptr<Profiles> profiles_handler_;
  std::unique_ptr<Spaces> spaces_handler_;
  std::unique_ptr<runtime::Mount> mount_;
  // After mount_: destroyed before the kernel's mount it was attached to.
  std::unique_ptr<SyncHost> sync_;
  // UI thread only: Record().
  std::shared_ptr<ProfileRecord> profile_record_;

  // The queue, under |mutex_|; |woken_| tells the start-up wait.
  std::mutex mutex_;
  std::condition_variable woken_;
  std::deque<MountItem> queue_;
  bool drain_pending_ = false;
  // The source is gone: nothing of the client is asked any more, and
  // effects are answered "unavailable" where they arrive.
  bool closing_ = false;

  // Read and written under the registry's lock only.
  bool finished_ = false;
  bool released_ = false;

  // UI thread only.
  bool ready_ = false;
  bool ended_ = false;
  bool closed_by_host_ = false;
  std::optional<host_v1::MountUnavailable> unavailable_;
  std::string store_;
  std::optional<uint64_t> settings_ticket_;
  std::optional<uint64_t> initialize_ticket_;
  bool needs_first_rows_ = false;
  std::optional<std::vector<host_v1::NativeProfile>> profiles_;
  // The last profile list the framework gave was unavailable.
  bool profiles_unavailable_ = false;
  bool initialized_ = false;
  bool initialization_failed_ = false;
  MountListener* listener_ = nullptr;

  friend class MountRegistry;
};

// OpenDataCoreSpaceSource (mount_source.h) on |api| and |registry|.
std::unique_ptr<SpaceSource> OpenDataCoreSpaceSourceOn(
    runtime::CoreApi& api,
    MountRegistry& registry,
    const DataCoreAccount& account,
    const DataCoreHost& host,
    const SpaceInfo& built_in);

// The name of |failure| as phi_host.proto spells it (LOCK_BUSY, ...).
const char* MountFailureName(host_v1::MountFailure failure);
// |unavailable| for a log line: the failure as MountFailureName gives it,
// then, by the proto's full value names (STORE_ERROR_CODE_..., so that a
// code is not mistaken for a failure), what the core gave with it: the
// StoreError's code and incomplete cause; the migration status's
// authority, legacy source and attempt stage. No ID of any kind.
std::string UnavailableReason(const host_v1::MountUnavailable& unavailable);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_DATA_CORE_MOUNT_H_
