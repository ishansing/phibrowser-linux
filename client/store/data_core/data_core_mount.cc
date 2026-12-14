// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/data_core_mount.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "client/profile_list.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core/data_core_source.h"
#include "client/store/data_core/mount_request.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core/profile_record.h"
#include "client/store/data_core/sync_host.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/mount.h"

namespace phi_client::data_core {

namespace {

using runtime::CoreStatus;

const char* CloseReportName(std::optional<host_v1::CloseReport> report) {
  if (!report) {
    return "no report";
  }
  switch (*report) {
    case host_v1::CloseReport::kClean:
      return "clean";
    case host_v1::CloseReport::kUnclean:
      return "unclean";
    case host_v1::CloseReport::kNotMounted:
      return "not mounted";
    default:
      return "other";
  }
}

int64_t MillisecondsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

}  // namespace

const char* MountFailureName(host_v1::MountFailure failure) {
  switch (failure) {
    case host_v1::MountFailure::kLockBusy:
      return "LOCK_BUSY";
    case host_v1::MountFailure::kLockInvalidPath:
      return "LOCK_INVALID_PATH";
    case host_v1::MountFailure::kLockIo:
      return "LOCK_IO";
    case host_v1::MountFailure::kNotActivated:
      return "NOT_ACTIVATED";
    case host_v1::MountFailure::kMigrationRequired:
      return "MIGRATION_REQUIRED";
    case host_v1::MountFailure::kActivation:
      return "ACTIVATION";
    case host_v1::MountFailure::kControl:
      return "CONTROL";
    case host_v1::MountFailure::kStore:
      return "STORE";
    case host_v1::MountFailure::kEntropy:
      return "ENTROPY";
    case host_v1::MountFailure::kClosed:
      return "CLOSED";
    case host_v1::MountFailure::kCancelled:
      return "CANCELLED";
    default:
      return "UNSPECIFIED";
  }
}

namespace {

const char* StoreErrorCodeName(host_v1::StoreErrorCode code) {
  switch (code) {
    case host_v1::StoreErrorCode::kControl:
      return "STORE_ERROR_CODE_CONTROL";
    case host_v1::StoreErrorCode::kVerificationIncomplete:
      return "STORE_ERROR_CODE_VERIFICATION_INCOMPLETE";
    case host_v1::StoreErrorCode::kVerificationUnclassified:
      return "STORE_ERROR_CODE_VERIFICATION_UNCLASSIFIED";
    case host_v1::StoreErrorCode::kUncleanClose:
      return "STORE_ERROR_CODE_UNCLEAN_CLOSE";
    case host_v1::StoreErrorCode::kInvalidPath:
      return "STORE_ERROR_CODE_INVALID_PATH";
    case host_v1::StoreErrorCode::kInvalidData:
      return "STORE_ERROR_CODE_INVALID_DATA";
    case host_v1::StoreErrorCode::kUnsupportedState:
      return "STORE_ERROR_CODE_UNSUPPORTED_STATE";
    case host_v1::StoreErrorCode::kRecoveryRequired:
      return "STORE_ERROR_CODE_RECOVERY_REQUIRED";
    case host_v1::StoreErrorCode::kCleanupPending:
      return "STORE_ERROR_CODE_CLEANUP_PENDING";
    case host_v1::StoreErrorCode::kStaleSession:
      return "STORE_ERROR_CODE_STALE_SESSION";
    case host_v1::StoreErrorCode::kOperationIdConflict:
      return "STORE_ERROR_CODE_OPERATION_ID_CONFLICT";
    case host_v1::StoreErrorCode::kAccountDeleted:
      return "STORE_ERROR_CODE_ACCOUNT_DELETED";
    case host_v1::StoreErrorCode::kBusy:
      return "STORE_ERROR_CODE_BUSY";
    case host_v1::StoreErrorCode::kExhausted:
      return "STORE_ERROR_CODE_EXHAUSTED";
    case host_v1::StoreErrorCode::kFenced:
      return "STORE_ERROR_CODE_FENCED";
    case host_v1::StoreErrorCode::kCommitOutcomeUnknown:
      return "STORE_ERROR_CODE_COMMIT_OUTCOME_UNKNOWN";
    case host_v1::StoreErrorCode::kStorage:
      return "STORE_ERROR_CODE_STORAGE";
    case host_v1::StoreErrorCode::kClock:
      return "STORE_ERROR_CODE_CLOCK";
    case host_v1::StoreErrorCode::kOther:
      return "STORE_ERROR_CODE_OTHER";
    default:
      return "STORE_ERROR_CODE_UNSPECIFIED";
  }
}

const char* IncompleteName(host_v1::Incomplete incomplete) {
  switch (incomplete) {
    case host_v1::Incomplete::kCancelled:
      return "INCOMPLETE_CANCELLED";
    case host_v1::Incomplete::kDeadline:
      return "INCOMPLETE_DEADLINE";
    case host_v1::Incomplete::kBusy:
      return "INCOMPLETE_BUSY";
    case host_v1::Incomplete::kRead:
      return "INCOMPLETE_READ";
    case host_v1::Incomplete::kInterrupted:
      return "INCOMPLETE_INTERRUPTED";
    default:
      return "INCOMPLETE_UNSPECIFIED";
  }
}

const char* MigrationAuthorityName(host_v1::MigrationAuthority authority) {
  switch (authority) {
    case host_v1::MigrationAuthority::kNone:
      return "MIGRATION_AUTHORITY_NONE";
    case host_v1::MigrationAuthority::kLegacy:
      return "MIGRATION_AUTHORITY_LEGACY";
    case host_v1::MigrationAuthority::kCore:
      return "MIGRATION_AUTHORITY_CORE";
    default:
      return "MIGRATION_AUTHORITY_UNSPECIFIED";
  }
}

const char* MigrationStageName(host_v1::MigrationStage stage) {
  switch (stage) {
    case host_v1::MigrationStage::kQuiescing:
      return "MIGRATION_STAGE_QUIESCING";
    case host_v1::MigrationStage::kSealed:
      return "MIGRATION_STAGE_SEALED";
    case host_v1::MigrationStage::kBuilding:
      return "MIGRATION_STAGE_BUILDING";
    case host_v1::MigrationStage::kVerified:
      return "MIGRATION_STAGE_VERIFIED";
    case host_v1::MigrationStage::kBlocked:
      return "MIGRATION_STAGE_BLOCKED";
    case host_v1::MigrationStage::kCoreActive:
      return "MIGRATION_STAGE_CORE_ACTIVE";
    case host_v1::MigrationStage::kRetained:
      return "MIGRATION_STAGE_RETAINED";
    default:
      return "MIGRATION_STAGE_UNSPECIFIED";
  }
}

}  // namespace

std::string UnavailableReason(const host_v1::MountUnavailable& unavailable) {
  std::string reason = MountFailureName(unavailable.failure);
  if (unavailable.store) {
    reason += std::string(", ") + StoreErrorCodeName(unavailable.store->code);
    if (unavailable.store->incomplete != host_v1::Incomplete::kUnspecified) {
      reason +=
          std::string(", ") + IncompleteName(unavailable.store->incomplete);
    }
  }
  if (unavailable.migration) {
    const host_v1::MigrationStatus& migration = *unavailable.migration;
    reason += std::string(", ") + MigrationAuthorityName(migration.authority);
    if (migration.legacy_source) {
      reason += ", legacy source";
    }
    // The attempt's migration UUID is its capability (phi_host.proto,
    // MigrationAttempt): never logged.
    if (migration.attempt) {
      reason += std::string(", attempt ") +
                MigrationStageName(migration.attempt->stage);
    }
  }
  return reason;
}

// What the kernel tells the host, on the pump thread: queued for the UI
// thread, but for what needs no UI.
class DataCoreMount::Sink final : public runtime::EventSink {
 public:
  explicit Sink(DataCoreMount* owner) : owner_(owner) {}

  void OnMountReady(const host_v1::MountReady& ready) override {
    MountItem item;
    item.kind = MountItem::Kind::kReady;
    item.ready = ready;
    owner_->Push(std::move(item));
  }
  void OnMountUnavailable(const host_v1::MountUnavailable& v) override {
    MountItem item;
    item.kind = MountItem::Kind::kUnavailable;
    item.unavailable = v;
    owner_->Push(std::move(item));
  }
  void OnCompleted(const host_v1::Completed& completed) override {
    MountItem item;
    item.kind = MountItem::Kind::kCompleted;
    item.completed = completed;
    owner_->Push(std::move(item));
  }
  void OnChanged(const host_v1::Changed& changed) override {
    MountItem item;
    item.kind = MountItem::Kind::kChanged;
    item.changed = changed;
    owner_->Push(std::move(item));
  }
  void OnPinScopeApplied(const host_v1::PinScopeApplied& applied) override {
    MountItem item;
    item.kind = MountItem::Kind::kPinScopeApplied;
    item.applied = applied;
    owner_->Push(std::move(item));
  }
  // The sync events go to the UI thread as every item does. StreamClosed is the
  // router's; the two Chromium events keep the defaults.
  void OnSyncStatus(const host_v1::SyncStatusChanged& status) override {
    MountItem item;
    item.kind = MountItem::Kind::kSyncStatus;
    item.sync_status = status;
    owner_->Push(std::move(item));
  }
  void OnSyncReport(const host_v1::SyncReport& report) override {
    MountItem item;
    item.kind = MountItem::Kind::kSyncReport;
    item.sync_report = report;
    owner_->Push(std::move(item));
  }
  void OnStartOverNotice() override {
    MountItem item;
    item.kind = MountItem::Kind::kStartOverNotice;
    owner_->Push(std::move(item));
  }
  void OnEnded(const runtime::EndReport& end) override {
    MountItem item;
    item.kind = MountItem::Kind::kEnded;
    item.end = end;
    owner_->Push(std::move(item));
  }
  void OnEffectAnswerFailed(const host_v1::EffectToken& /*token*/,
                            CoreStatus status) override {
    std::fprintf(stderr,
                 "[PhiClient] data core: an effect's answer was refused "
                 "(%u)\n",
                 static_cast<unsigned>(status));
  }

 private:
  DataCoreMount* const owner_;
};

// The Profile family's effects, on the pump thread. All but rename_profile need
// the framework (UI thread): they are queued. rename_profile is answered with
// the refusing form: a round of sync asks it, and Linux renames profiles
// natively (check_profile_names, create_profile and compare_profile_names are
// answered for the pairing and the start of sync).
class DataCoreMount::Profiles final : public runtime::ProfileEffects {
 public:
  explicit Profiles(DataCoreMount* owner) : owner_(owner) {}

  void ObserveProfiles(const host_v1::EffectToken& /*token*/,
                       const host_v1::Empty& /*effect*/,
                       runtime::EffectReply reply) override {
    MountItem item;
    item.kind = MountItem::Kind::kObserveProfiles;
    item.reply = reply;
    owner_->Push(std::move(item));
  }
  void CheckProfileNames(const host_v1::EffectToken& token,
                         const host_v1::CheckProfileNames& effect,
                         runtime::EffectReply reply) override {
    Queue<host_v1::Effect::kCheckProfileNames>(
        MountItem::Kind::kCheckProfileNames, token, effect, reply);
  }
  void CreateProfile(const host_v1::EffectToken& token,
                     const host_v1::CreateProfile& effect,
                     runtime::EffectReply reply) override {
    Queue<host_v1::Effect::kCreateProfile>(MountItem::Kind::kCreateProfile,
                                           token, effect, reply);
  }
  void CompareProfileNames(const host_v1::EffectToken& token,
                           const host_v1::CompareProfileNames& effect,
                           runtime::EffectReply reply) override {
    Queue<host_v1::Effect::kCompareProfileNames>(
        MountItem::Kind::kCompareProfileNames, token, effect, reply);
  }
  void RenameProfile(const host_v1::EffectToken& token,
                     const host_v1::RenameProfile& effect,
                     runtime::EffectReply reply) override {
    Decline<host_v1::Effect::kRenameProfile>(token, effect, reply);
  }
  void ObserveProfile(const host_v1::EffectToken& token,
                      const host_v1::ObserveProfile& effect,
                      runtime::EffectReply reply) override {
    Queue<host_v1::Effect::kObserveProfile>(MountItem::Kind::kObserveProfile,
                                            token, effect, reply);
  }
  void DeleteProfile(const host_v1::EffectToken& token,
                     const host_v1::DeleteProfile& effect,
                     runtime::EffectReply reply) override {
    Queue<host_v1::Effect::kDeleteProfile>(MountItem::Kind::kDeleteProfile,
                                           token, effect, reply);
  }

 private:
  template <size_t Index, class Member>
  void Queue(MountItem::Kind kind,
             const host_v1::EffectToken& token,
             const Member& member,
             const runtime::EffectReply& reply) {
    MountItem item;
    item.kind = kind;
    item.effect.token = token;
    item.effect.kind.emplace<Index>(member);
    item.reply = reply;
    owner_->Push(std::move(item));
  }

  template <size_t Index, class Member>
  static void Decline(const host_v1::EffectToken& token,
                      const Member& member,
                      const runtime::EffectReply& reply) {
    host_v1::Effect effect;
    effect.token = token;
    effect.kind.emplace<Index>(member);
    const CoreStatus status = reply.Answer(runtime::Declined(effect).result);
    if (status != CoreStatus::kOk) {
      std::fprintf(stderr,
                   "[PhiClient] data core: a Profile effect's answer was "
                   "refused (%u)\n",
                   static_cast<unsigned>(status));
    }
  }

  DataCoreMount* const owner_;
};

// The Space family's effects, on the pump thread: both need the shell's windows
// (UI thread) and are queued.
class DataCoreMount::Spaces final : public runtime::SpaceEffects {
 public:
  explicit Spaces(DataCoreMount* owner) : owner_(owner) {}

  void ObserveSpace(const host_v1::EffectToken& /*token*/,
                    const host_v1::ObserveSpace& effect,
                    runtime::EffectReply reply) override {
    MountItem item;
    item.kind = MountItem::Kind::kObserveSpace;
    item.observe_space = effect;
    item.reply = reply;
    owner_->Push(std::move(item));
  }
  void HideSpace(const host_v1::EffectToken& /*token*/,
                 const host_v1::HideSpace& effect,
                 runtime::EffectReply reply) override {
    MountItem item;
    item.kind = MountItem::Kind::kHideSpace;
    item.hide_space = effect;
    item.reply = reply;
    owner_->Push(std::move(item));
  }

 private:
  DataCoreMount* const owner_;
};

// --- MountRegistry ---

void MountRegistry::DrainTask(void* registry) {
  auto* self = static_cast<MountRegistry*>(registry);
  std::vector<std::shared_ptr<DataCoreMount>> mounts;
  {
    std::lock_guard<std::mutex> lock(self->mutex_);
    mounts = self->mounts_;
  }
  for (const std::shared_ptr<DataCoreMount>& mount : mounts) {
    mount->Drain();
  }
}

void MountRegistry::Add(std::shared_ptr<DataCoreMount> mount) {
  std::lock_guard<std::mutex> lock(mutex_);
  mounts_.push_back(std::move(mount));
}

void MountRegistry::WaitForClosed(const std::string& directory) {
  std::unique_lock<std::mutex> lock(mutex_);
  const auto closing = [&] {
    // Only a mount whose source is gone is closing; one still held would
    // never end while this thread waits (the core refuses the second
    // mount itself, LOCK_BUSY).
    return std::any_of(mounts_.begin(), mounts_.end(),
                       [&](const std::shared_ptr<DataCoreMount>& mount) {
                         return mount->released_ && !mount->finished_ &&
                                mount->directory() == directory;
                       });
  };
  if (!closing()) {
    return;
  }
  std::fprintf(stderr,
               "[PhiClient] data core: waiting for the account's last mount "
               "to close\n");
  if (on_wait_for_closed) {
    on_wait_for_closed();
  }
  changed_.wait(lock, [&] { return !closing(); });
}

void MountRegistry::Finished(DataCoreMount* mount) {
  std::lock_guard<std::mutex> lock(mutex_);
  mount->finished_ = true;
  DropIfDone(mount);
  changed_.notify_all();
}

void MountRegistry::Released(DataCoreMount* mount) {
  std::lock_guard<std::mutex> lock(mutex_);
  mount->released_ = true;
  DropIfDone(mount);
  changed_.notify_all();
}

void MountRegistry::DropIfDone(DataCoreMount* mount) {
  if (!mount->finished_ || !mount->released_) {
    return;
  }
  mounts_.erase(std::remove_if(mounts_.begin(), mounts_.end(),
                               [&](const std::shared_ptr<DataCoreMount>& m) {
                                 return m.get() == mount;
                               }),
                mounts_.end());
}

bool MountRegistry::CloseAll(const ExitWait& wait) {
  std::unique_lock<std::mutex> lock(mutex_);
  for (const std::shared_ptr<DataCoreMount>& mount : mounts_) {
    if (!mount->finished_) {
      mount->BeginClose();
    }
  }
  const auto all_ended = [&] {
    return std::all_of(
        mounts_.begin(), mounts_.end(),
        [](const std::shared_ptr<DataCoreMount>& m) { return m->finished_; });
  };
  if (all_ended()) {
    return true;
  }
  return wait(lock, changed_, all_ended, kDataCoreExitWaitMs);
}

size_t MountRegistry::size() {
  std::lock_guard<std::mutex> lock(mutex_);
  return mounts_.size();
}

bool WaitForExit(std::unique_lock<std::mutex>& lock,
                 std::condition_variable& changed,
                 const std::function<bool()>& all_ended,
                 uint32_t wait_ms) {
  return changed.wait_for(lock, std::chrono::milliseconds(wait_ms), all_ended);
}

// --- DataCoreMount ---

DataCoreMount::DataCoreMount(Options options, std::string directory)
    : options_(std::move(options)),
      directory_(std::move(directory)),
      opened_at_(std::chrono::steady_clock::now()),
      sink_(std::make_unique<Sink>(this)),
      profiles_handler_(std::make_unique<Profiles>(this)),
      spaces_handler_(std::make_unique<Spaces>(this)) {}

DataCoreMount::~DataCoreMount() = default;

std::shared_ptr<DataCoreMount> DataCoreMount::Open(Options options,
                                                   std::string* why) {
  // An account's store syncs when the host gives a configuration; the guest's
  // never (Mac DataCoreMountOwner.swift: 55-58), and never asks for start-over
  // requests (:172).
  const SyncHostConfig* config = options.host.sync.get();
  if (config && options.account.guest) {
    std::fprintf(stderr,
                 "[PhiClient] data core: the guest's store does not sync\n");
    config = nullptr;
  }
  const host_v1::OpenRequest request =
      MountRequest(options.account, options.host.backend,
                   config && config->start_over_requests);
  if (!MakeControlDirectory(request.control_directory)) {
    *why = "its directory could not be made";
    return nullptr;
  }
  std::shared_ptr<DataCoreMount> self(
      new DataCoreMount(std::move(options), request.control_directory));
  runtime::EventSink* sink = self->sink_.get();
  runtime::Handlers handlers;
  handlers.profiles = self->profiles_handler_.get();
  handlers.spaces = self->spaces_handler_.get();
  if (config) {
    // The sync's parts are made before the mount opens, and the mount is opened
    // with the router's sink and the router as Handlers.sync. The key store's
    // state is told on the sequence: queued for the UI thread. The mount
    // outlives the sequence's tasks of its sync (SyncHost::Retire), so |raw| is
    // there when the signal comes. The cleanup record's answers and the
    // quiesce's notice come the same way: the record goes with the sequence's
    // last task too.
    DataCoreMount* const raw = self.get();
    self->sync_ = SyncHost::Make(
        *config, self->options_.account, *self->sink_,
        [raw](bool unreadable) {
          MountItem item;
          item.kind = MountItem::Kind::kKeyStore;
          item.key_store_unreadable = unreadable;
          raw->Push(std::move(item));
        },
        [raw](std::function<void(SyncHost&)> task) {
          MountItem item;
          item.kind = MountItem::Kind::kSyncTask;
          item.sync_task = std::move(task);
          raw->Push(std::move(item));
        });
    if (!self->sync_) {
      std::fprintf(stderr,
                   "[PhiClient] data core: the sync configuration is not "
                   "usable; the store does not sync\n");
    } else {
      sink = &self->sync_->sink();
      handlers.sync = self->sync_->effects();
    }
  }
  runtime::Mount::OpenResult opened =
      runtime::Mount::Open(*self->options_.api, request, *sink, handlers);
  if (opened.status != CoreStatus::kOk || !opened.mount) {
    *why = "the request was refused (" +
           std::to_string(static_cast<unsigned>(opened.status)) + ")";
    return nullptr;
  }
  self->mount_ = std::move(opened.mount);
  if (self->sync_) {
    // Before the pump's first step (sync_router.h).
    self->sync_->Attach(*self->mount_);
  }
  self->options_.registry->Add(self);
  if (self->options_.start_thread) {
    // Detached: the thread holds the mount until it joined the worker, and
    // nobody waits for it but WaitForClosed and the exit (the registry).
    std::thread([self] { self->RunPump(); }).detach();
  }
  return self;
}

namespace {

// Sends the answer of a Space effect (|what| names it in the line of a
// refused answer).
void SendSpaceAnswer(const runtime::EffectReply& reply,
                     const char* what,
                     runtime::EffectResult result) {
  const CoreStatus status = reply.Answer(std::move(result));
  if (status != CoreStatus::kOk) {
    std::fprintf(stderr,
                 "[PhiClient] data core: the answer of %s was refused (%u)\n",
                 what, static_cast<unsigned>(status));
  }
}

runtime::EffectResult Observed(host_v1::SpaceObserved observed) {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kSpaceObserved>(
      std::move(observed));
  return result;
}

runtime::EffectResult Hidden(host_v1::SpaceHideOutcome outcome) {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kSpaceHidden>().outcome = outcome;
  return result;
}

// The answer of a mount whose source is gone: the forms that promise
// nothing, "unavailable" for the profile list (phi_host.proto
// NativeProfileList) and the Space observation ("The deletion fails and
// writes nothing"), UNKNOWN for the hide ("The deletion stays open"), the
// declined form for observe_profile (unavailable), delete_profile
// (UNKNOWN: "The deletion stays open"), check_profile_names and
// compare_profile_names (unavailable) and create_profile (unresolved); the
// client is not asked.
void AnswerWithoutTheClient(MountItem& item) {
  if (!item.reply) {
    return;
  }
  switch (item.kind) {
    case MountItem::Kind::kObserveProfiles: {
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfiles>(
          ProfileAnswer(std::string()));
      item.reply->Answer(std::move(result));
      return;
    }
    case MountItem::Kind::kObserveSpace: {
      host_v1::SpaceObserved unavailable;
      unavailable.kind.emplace<host_v1::SpaceObserved::kUnavailable>();
      SendSpaceAnswer(*item.reply, "observe_space",
                      Observed(std::move(unavailable)));
      return;
    }
    case MountItem::Kind::kHideSpace:
      SendSpaceAnswer(*item.reply, "hide_space",
                      Hidden(host_v1::SpaceHideOutcome::kUnknown));
      return;
    case MountItem::Kind::kObserveProfile:
    case MountItem::Kind::kDeleteProfile:
    case MountItem::Kind::kCheckProfileNames:
    case MountItem::Kind::kCreateProfile:
    case MountItem::Kind::kCompareProfileNames:
      item.reply->Answer(runtime::Declined(item.effect).result);
      return;
    default:
      return;
  }
}

void LogRefusedAnswer(CoreStatus status) {
  if (status != CoreStatus::kOk) {
    std::fprintf(stderr,
                 "[PhiClient] data core: a Profile effect's answer was "
                 "refused (%u)\n",
                 static_cast<unsigned>(status));
  }
}

using WorkOutcome = ProfileRecord::Work::Outcome;

host_v1::ProfileCreation Unresolved() {
  host_v1::ProfileCreation answer;
  answer.kind.emplace<host_v1::ProfileCreation::kUnresolved>();
  return answer;
}

host_v1::ProfileCreation NotCreated() {
  host_v1::ProfileCreation answer;
  answer.kind.emplace<host_v1::ProfileCreation::kNotCreated>();
  return answer;
}

host_v1::ProfileCreated MadeProfile(const std::string& basename,
                                    const std::string& incarnation) {
  host_v1::ProfileCreated made;
  made.profile = basename;
  made.incarnation = incarnation;
  return made;
}

host_v1::ProfileCreation Created(const std::string& basename,
                                 const std::string& incarnation) {
  host_v1::ProfileCreation answer;
  answer.kind.emplace<host_v1::ProfileCreation::kCreated>(
      MadeProfile(basename, incarnation));
  return answer;
}

host_v1::ProfileCreation Gone(const std::string& basename,
                              const std::string& incarnation) {
  host_v1::ProfileCreation answer;
  answer.kind.emplace<host_v1::ProfileCreation::kGone>(
      MadeProfile(basename, incarnation));
  return answer;
}

// Writes |work| with |outcome| (Mac DataCoreProfiles.swift:282-289, settle):
// |answer| when it was written, unresolved when not (a throw, :336-337).
host_v1::ProfileCreation Settle(ProfileRecord& record,
                                ProfileRecord::Work work,
                                WorkOutcome outcome,
                                host_v1::ProfileCreation answer) {
  work.outcome = outcome;
  return record.PutWork(work) ? std::move(answer) : Unresolved();
}

// What became of a creation the record holds (Mac DataCoreProfiles.swift:
// 341-376, creationAnswer), from the framework's list |json|.
host_v1::ProfileCreation CreationAnswer(const std::string& json,
                                        ProfileRecord& record,
                                        const ProfileRecord::Work& known) {
  if (known.outcome == WorkOutcome::kNotCreated) {
    return NotCreated();
  }
  const std::optional<bool> listed =
      known.basename ? Listed(json, *known.basename) : std::nullopt;
  if (!known.basename || !listed) {
    return Unresolved();
  }
  const std::string& basename = *known.basename;
  if (known.outcome == WorkOutcome::kCreated) {
    if (!known.incarnation) {
      return Unresolved();
    }
    if (*listed) {
      const std::optional<std::string> now = record.Incarnation(basename);
      if (!now) {
        return Unresolved();
      }
      if (*now == *known.incarnation) {
        return Created(basename, *now);
      }
    } else if (!record.MarkGone(basename)) {
      // Nothing to mark, or the mark could not be written (a throw on Mac,
      // :357): only the second is no answer.
      const std::optional<std::vector<ProfileRecord::Profile>> profiles =
          record.Read();
      if (!profiles ||
          std::ranges::any_of(*profiles, [&](const ProfileRecord::Profile& p) {
            return p.basename == basename && !p.gone;
          })) {
        return Unresolved();
      }
    }
    // The record proves that the Profile of this creation is gone.
    return Gone(basename, *known.incarnation);
  }
  // An intent: Chromium chooses the basename, so one whose basename was
  // never written cannot be tied to a profile; one whose basename was
  // written is settled by the list (:361-375).
  if (!*listed) {
    return Unresolved();
  }
  const std::optional<std::string> made = record.Incarnation(basename);
  if (!made) {
    return Unresolved();
  }
  ProfileRecord::Work settled = known;
  settled.incarnation = *made;
  return Settle(record, std::move(settled), WorkOutcome::kCreated,
                Created(basename, *made));
}

void SendCreation(const runtime::EffectReply& reply,
                  host_v1::ProfileCreation answer) {
  runtime::EffectResult result;
  result.emplace<host_v1::EffectCompletion::kProfileCreation>(
      std::move(answer));
  LogRefusedAnswer(reply.Answer(std::move(result)));
}

}  // namespace

void DataCoreMount::Push(MountItem item) {
  bool post = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_) {
      // Answered here, on the pump: the UI thread may be waiting for this
      // very close (MountRegistry::WaitForClosed).
      AnswerWithoutTheClient(item);
      return;
    }
    queue_.push_back(std::move(item));
    post = !drain_pending_;
    drain_pending_ = true;
  }
  woken_.notify_all();
  if (!post) {
    return;
  }
  // False: the UI thread takes no more tasks (shutdown). The items stay
  // queued and go with the mount; the next item tries again.
  const DataCoreHost& host = options_.host;
  if (!host.post_from_any_thread ||
      !host.post_from_any_thread(&MountRegistry::DrainTask,
                                 options_.registry)) {
    std::lock_guard<std::mutex> lock(mutex_);
    drain_pending_ = false;
  }
}

std::vector<MountItem> DataCoreMount::TakeItems() {
  std::vector<MountItem> items;
  std::lock_guard<std::mutex> lock(mutex_);
  items.assign(std::make_move_iterator(queue_.begin()),
               std::make_move_iterator(queue_.end()));
  queue_.clear();
  return items;
}

void DataCoreMount::Drain() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    drain_pending_ = false;
  }
  for (MountItem& item : TakeItems()) {
    Handle(item);
  }
}

bool DataCoreMount::WaitUntilMounted() {
  WaitUntil([this] { return ready_; });
  return ready_ && !unavailable_;
}

void DataCoreMount::WaitUntil(const std::function<bool()>& done) {
  while (!done() && !unavailable_ && !ended_) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      woken_.wait(lock, [&] { return !queue_.empty(); });
    }
    // drain_pending_ stays: a drain task may be posted already, and it
    // takes what arrives after this wait.
    for (MountItem& item : TakeItems()) {
      Handle(item);
    }
  }
}

void DataCoreMount::SetListener(MountListener* listener) {
  listener_ = listener;
  if (listener_ && initialized_) {
    listener_->OnInitialized();
  }
}

void DataCoreMount::Wake() {
  MountItem item;
  item.kind = MountItem::Kind::kWake;
  Push(std::move(item));
}

runtime::Mount::SubmitResult DataCoreMount::Submit(
    const host_v1::Submission& submission) {
  return mount_->Submit(submission);
}

void DataCoreMount::Handle(MountItem& item) {
  switch (item.kind) {
    case MountItem::Kind::kReady:
      ready_ = true;
      store_ = item.ready.store;
      std::fprintf(stderr, "[PhiClient] data core: mount ready after %lld ms\n",
                   static_cast<long long>(MillisecondsSince(opened_at_)));
      if (sync_) {
        sync_->OnReady(store_);
      }
      ReadSettings();
      return;
    case MountItem::Kind::kUnavailable:
      unavailable_ = item.unavailable;
      return;
    case MountItem::Kind::kCompleted: {
      const host_v1::Completed& completed = item.completed;
      // Every Completed reaches the sync (its model, each setup) before the
      // mount's own tickets and the listener.
      if (sync_) {
        sync_->OnCompleted(completed);
      }
      if (settings_ticket_ && completed.ticket == *settings_ticket_) {
        settings_ticket_.reset();
        const host_v1::Snapshot* snapshot =
            std::get_if<host_v1::Completed::kSnapshot>(&completed.result);
        const host_v1::SettingsSnapshot* settings =
            snapshot
                ? std::get_if<host_v1::Snapshot::kSettings>(&snapshot->content)
                : nullptr;
        if (!settings) {
          FailInitialization("the settings could not be read");
        } else if (settings->settings.empty()) {
          // "A store without first rows lists nothing" (phi_host.proto
          // SettingsSnapshot).
          needs_first_rows_ = true;
          if (!profiles_ && profiles_unavailable_) {
            FailInitialization("no profile list for the first rows");
          } else {
            TryInitialize();
          }
        } else {
          std::fprintf(stderr,
                       "[PhiClient] data core: the account is initialized\n");
          SetInitialized();
        }
      } else if (initialize_ticket_ &&
                 completed.ticket == *initialize_ticket_) {
        initialize_ticket_.reset();
        const host_v1::Outcome* outcome =
            std::get_if<host_v1::Completed::kOutcome>(&completed.result);
        if (outcome && outcome->kind.index() == host_v1::Outcome::kChanged) {
          std::fprintf(stderr, "[PhiClient] data core: account initialized\n");
          SetInitialized();
        } else {
          std::fprintf(
              stderr,
              "[PhiClient] data core: the account could not be "
              "initialized (%zu)\n",
              outcome ? outcome->kind.index() : completed.result.index());
          FailInitialization("InitializeAccount did not change the account");
        }
      }
      if (listener_) {
        listener_->OnCompleted(completed);
      }
      return;
    }
    case MountItem::Kind::kObserveProfiles: {
      if (!item.reply) {
        return;  // Every observe_profiles item carries its reply (Profiles).
      }
      host_v1::NativeProfileList answer = ProfileAnswer(ListProfiles());
      const host_v1::NativeProfiles* observed =
          std::get_if<host_v1::NativeProfileList::kObserved>(&answer.kind);
      std::optional<std::vector<host_v1::NativeProfile>> listed;
      if (observed) {
        listed = observed->profiles;
      }
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfiles>(std::move(answer));
      const CoreStatus status = item.reply->Answer(std::move(result));
      if (status != CoreStatus::kOk) {
        std::fprintf(stderr,
                     "[PhiClient] data core: the profile list's answer was "
                     "refused (%u)\n",
                     static_cast<unsigned>(status));
      }
      if (listed) {
        profiles_ = std::move(listed);
        profiles_unavailable_ = false;
        TryInitialize();
      } else {
        profiles_unavailable_ = true;
        // An account that waits for its first rows has none to show in this
        // start; it falls back.
        if (needs_first_rows_ && !profiles_) {
          FailInitialization("no profile list for the first rows");
        }
      }
      return;
    }
    case MountItem::Kind::kObserveProfile: {
      const host_v1::ObserveProfile* effect =
          std::get_if<host_v1::Effect::kObserveProfile>(&item.effect.kind);
      if (!item.reply || !effect) {
        return;  // Profiles::Queue sets both.
      }
      // A profile the list does not hold is absent by the record's proof, as
      // Mac (DataCoreProfiles.swift:257-266).
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfileObserved>(
          ObservedProfile(
              ListProfiles(), effect->profile,
              [this, effect]() -> std::optional<std::string> {
                const std::shared_ptr<ProfileRecord> record = Record();
                return record ? record->Incarnation(effect->profile)
                              : std::nullopt;
              },
              [this, effect]() -> std::optional<std::string> {
                const std::shared_ptr<ProfileRecord> record = Record();
                return record ? record->MarkGoneForProof(effect->profile)
                              : std::nullopt;
              }));
      LogRefusedAnswer(item.reply->Answer(std::move(result)));
      return;
    }
    case MountItem::Kind::kDeleteProfile: {
      const host_v1::DeleteProfile* effect =
          std::get_if<host_v1::Effect::kDeleteProfile>(&item.effect.kind);
      if (!item.reply || !effect) {
        return;  // Profiles::Queue sets both.
      }
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfileDeleted>().outcome =
          DeleteNativeProfile(*effect);
      LogRefusedAnswer(item.reply->Answer(std::move(result)));
      return;
    }
    case MountItem::Kind::kCheckProfileNames: {
      const host_v1::CheckProfileNames* effect =
          std::get_if<host_v1::Effect::kCheckProfileNames>(&item.effect.kind);
      if (!item.reply || !effect) {
        return;  // Profiles::Queue sets both.
      }
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfileNames>(
          CheckedNames(ListProfiles(), *effect));
      LogRefusedAnswer(item.reply->Answer(std::move(result)));
      return;
    }
    case MountItem::Kind::kCompareProfileNames: {
      const host_v1::CompareProfileNames* effect =
          std::get_if<host_v1::Effect::kCompareProfileNames>(&item.effect.kind);
      if (!item.reply || !effect) {
        return;  // Profiles::Queue sets both.
      }
      runtime::EffectResult result;
      result.emplace<host_v1::EffectCompletion::kProfileNamesCompared>(
          ComparedNames(ListProfiles(), *effect));
      LogRefusedAnswer(item.reply->Answer(std::move(result)));
      return;
    }
    case MountItem::Kind::kCreateProfile: {
      const host_v1::CreateProfile* effect =
          std::get_if<host_v1::Effect::kCreateProfile>(&item.effect.kind);
      if (!item.reply || !effect) {
        return;  // Profiles::Queue sets both.
      }
      CreateProfile(*effect, *item.reply);
      return;
    }
    case MountItem::Kind::kObserveSpace:
    case MountItem::Kind::kHideSpace:
      AnswerSpaceEffect(item);
      return;
    case MountItem::Kind::kChanged:
      if (listener_) {
        listener_->OnChanged(item.changed);
      }
      return;
    case MountItem::Kind::kPinScopeApplied:
      if (listener_) {
        listener_->OnPinScopeApplied(item.applied);
      }
      return;
    case MountItem::Kind::kWake:
      if (listener_) {
        listener_->OnWake();
      }
      return;
    case MountItem::Kind::kSyncStatus:
      if (sync_) {
        sync_->OnSyncStatus(item.sync_status);
      }
      return;
    case MountItem::Kind::kSyncReport:
      if (sync_) {
        sync_->OnSyncReport(item.sync_report);
      }
      return;
    case MountItem::Kind::kStartOverNotice:
      if (sync_) {
        sync_->OnStartOverNotice();
      }
      return;
    case MountItem::Kind::kKeyStore:
      if (sync_) {
        sync_->OnKeyStoreUnreadable(item.key_store_unreadable);
      }
      return;
    case MountItem::Kind::kSyncTask:
      if (sync_ && item.sync_task) {
        item.sync_task(*sync_);
      }
      return;
    case MountItem::Kind::kEnded:
      ended_ = true;
      closed_by_host_ = item.end.closed_by_host;
      // An end the client did not ask for ends the sync too.
      if (sync_) {
        sync_->End();
      }
      // Why the client ended it, by size only; never anything of the message
      // itself.
      if (item.end.refused == runtime::EndReport::Refused::kTooLarge) {
        std::fprintf(stderr,
                     "[PhiClient] data core: a message of the core was "
                     "refused: %zu bytes, over the limit of %zu bytes\n",
                     item.end.refused_bytes, host_v1::kMaxMessageBytes);
      } else if (item.end.refused == runtime::EndReport::Refused::kNotDecoded) {
        std::fprintf(stderr,
                     "[PhiClient] data core: a message of the core was "
                     "refused: it could not be decoded (%zu bytes)\n",
                     item.end.refused_bytes);
      }
      std::fprintf(stderr, "[PhiClient] data core: mount ended (%s%s)\n",
                   CloseReportName(item.end.report),
                   item.end.closed_by_host ? ", closed by the client" : "");
      if (listener_) {
        listener_->OnEnded();
      }
      return;
  }
}

std::string DataCoreMount::ListProfiles() const {
  return options_.host.list_profiles_json ? options_.host.list_profiles_json()
                                          : std::string();
}

// phi_host.proto DeleteProfile: "Delete the native Profile, and only while it
// is the physical Profile that `incarnation` names"; "With `lookup` the host
// deletes nothing and says what this deletion did" (answered from the list, no
// receipt). The framework's DeleteProfile answers nothing; it hides a profile
// it took at once, so the list read back says whether it took (as
// client_delegate.cc's own deletion reads it). It calls nothing of the client
// back.
//
// "Only while it is the physical Profile that `incarnation` names" is checked
// against the record (profile_record.h). A listed profile is compared with the
// incarnation of its directory now (Mac DataCoreProfiles.swift:472-477). One
// that is not listed is not deleted by a new deletion (:473); a lookup compares
// it with the last incarnation the record kept for it, so that it still finds a
// deletion that took (answered from the list). Another or an unknown
// incarnation names no physical profile of this host: NOT_DELETED (:469, :477).
// A record that cannot tell settles nothing: UNKNOWN (:474, :487-488). A
// deletion that took marks the physical profile gone (:484-485).
host_v1::ProfileDeletionOutcome DataCoreMount::DeleteNativeProfile(
    const host_v1::DeleteProfile& effect) {
  // "The default Profile is never deleted, whatever is asked" (Mac 84ad0715
  // DataCoreProfiles.swift:468-469): refused before the list, the record or the
  // framework is consulted. Mac writes the refusal into its record's work
  // receipts; Linux keeps none, so nothing is written.
  if (effect.profile == kDefaultProfileId) {
    return host_v1::ProfileDeletionOutcome::kNotDeleted;
  }
  const std::optional<bool> listed = Listed(ListProfiles(), effect.profile);
  const std::shared_ptr<ProfileRecord> record = Record();
  if (!listed || !record) {
    return host_v1::ProfileDeletionOutcome::kUnknown;
  }
  if (!*listed && !effect.lookup) {
    return host_v1::ProfileDeletionOutcome::kNotDeleted;
  }
  const std::optional<std::string> current =
      *listed ? record->Incarnation(effect.profile)
              : record->Latest(effect.profile);
  if (!current && (*listed || !record->Readable())) {
    return host_v1::ProfileDeletionOutcome::kUnknown;
  }
  if (!current || effect.incarnation != *current) {
    return host_v1::ProfileDeletionOutcome::kNotDeleted;
  }
  if (!effect.lookup) {
    if (!options_.host.delete_native_profile) {
      return host_v1::ProfileDeletionOutcome::kUnknown;
    }
    options_.host.delete_native_profile(effect.profile);
  }
  const host_v1::ProfileDeletionOutcome outcome =
      DeletionSeen(ListProfiles(), effect.profile);
  if (outcome == host_v1::ProfileDeletionOutcome::kDeleted) {
    record->MarkGone(effect.profile);
  }
  return outcome;
}

// The record is made at the first profile effect of this mount and read then,
// once (once per mount, not per answer). None without the user data directory.
std::shared_ptr<ProfileRecord> DataCoreMount::Record() {
  if (!profile_record_ && !options_.host.user_data_dir.empty()) {
    ProfileRecord::Options options;
    options.path = options_.host.user_data_dir + "/Phi/" +
                   std::string(ProfileRecord::kFileName);
    options.profiles_dir = options_.host.user_data_dir;
    profile_record_ = ProfileRecord::Shared(std::move(options));
  }
  return profile_record_;
}

bool DataCoreMount::Answering() {
  std::lock_guard<std::mutex> lock(mutex_);  // For closing_ (Push).
  return !closing_ && !ended_;
}

// phi_host.proto CreateProfile: "Keep with the Profile which creation of which
// store it was made for, before the answer, so that a later lookup finds it:
// one creation makes one Profile at most ... A name that the creation refuses
// after all makes no Profile; the host chooses no other name." Step by step as
// Mac (DataCoreProfiles.swift:305-339), the work in the record keyed by the
// store of MountReady and the creation, the names by Linux's one rule
// (ProfileList::CheckName), the framework asked through the client's creation
// queue.
void DataCoreMount::CreateProfile(const host_v1::CreateProfile& effect,
                                  const runtime::EffectReply& reply) {
  const std::shared_ptr<ProfileRecord> record = Record();
  // A record that cannot be read answers "cannot tell" (:336-337, the
  // throw of record.read()).
  if (!record || !record->Readable()) {
    SendCreation(reply, Unresolved());
    return;
  }
  if (const std::optional<ProfileRecord::Work> known =
          record->FindWork(store_, effect.creation)) {
    SendCreation(reply, CreationAnswer(ListProfiles(), *record, *known));
    return;
  }
  ProfileRecord::Work intent;
  intent.store = store_;
  intent.operation = effect.creation;
  intent.run = record->run();
  if (effect.lookup) {
    // No intent: this creation never ran, and it will not (:311-315).
    SendCreation(reply, Settle(*record, std::move(intent),
                               WorkOutcome::kNotCreated, NotCreated()));
    return;
  }
  const std::string json = ListProfiles();
  if (!Listed(json, kDefaultProfileId).has_value()) {
    SendCreation(reply, Unresolved());  // The list cannot be read (:316).
    return;
  }
  const std::string name = ProfileList::TrimName(effect.name);
  intent.name = name;
  ProfileList listed;
  listed.Update(json.c_str());
  if (listed.CheckName(name) != ProfileList::NameCheck::kOk) {
    // A name that the creation refuses makes no Profile (:317-324).
    SendCreation(reply, Settle(*record, std::move(intent),
                               WorkOutcome::kNotCreated, NotCreated()));
    return;
  }
  // Not for a mount that is no longer the client's account: nothing is
  // made and no intent is kept, so its lookup says that it never ran
  // (:325-327).
  const DataCoreHost& host = options_.host;
  if (!host.is_current_account || !host.is_current_account() ||
      !host.create_native_profile) {
    SendCreation(reply, Unresolved());
    return;
  }
  // The intent before the framework call (:328; a failed write means no call).
  if (!record->PutWork(intent)) {
    SendCreation(reply, Unresolved());
    return;
  }
  // The answer waits for the framework's (the pairing's effects have no
  // deadline, phi_host.proto Effect). It may come after the mount ended: the
  // record keeps what the creation made all the same, and nothing is sent on a
  // dead token.
  host.create_native_profile(name, [weak = weak_from_this(), record, intent,
                                    reply](const std::string& basename) {
    ProfileRecord::Work made = intent;
    std::optional<host_v1::ProfileCreation> answer;
    if (basename.empty()) {
      answer = Settle(*record, made, WorkOutcome::kNotCreated,
                      NotCreated());  // :329-331.
    } else {
      made.basename = basename;  // :333-334.
      if (!record->PutWork(made)) {
        answer = Unresolved();
      }
    }
    const std::shared_ptr<DataCoreMount> mount = weak.lock();
    if (!mount || !mount->Answering()) {
      return;
    }
    SendCreation(reply,
                 answer ? std::move(*answer)
                        : CreationAnswer(mount->ListProfiles(), *record, made));
  });
}

// The listener (the source) answers from the shell's windows; without one, the
// forms that promise nothing.
void DataCoreMount::AnswerSpaceEffect(MountItem& item) {
  if (!item.reply) {
    return;  // Every Space item carries its reply (Spaces).
  }
  if (!listener_) {
    AnswerWithoutTheClient(item);
    return;
  }
  if (item.kind == MountItem::Kind::kObserveSpace) {
    SendSpaceAnswer(*item.reply, "observe_space",
                    Observed(listener_->OnObserveSpace(item.observe_space)));
  } else {
    SendSpaceAnswer(*item.reply, "hide_space",
                    Hidden(listener_->OnHideSpace(item.hide_space)));
  }
}

void DataCoreMount::ReadSettings() {
  host_v1::Submission read;
  read.work.emplace<host_v1::Submission::kRead>().family =
      host_v1::Family::kSettings;
  const runtime::Mount::SubmitResult submitted = mount_->Submit(read);
  if (submitted.status != CoreStatus::kOk) {
    std::fprintf(stderr,
                 "[PhiClient] data core: the settings read was refused "
                 "(%u)\n",
                 static_cast<unsigned>(submitted.status));
    FailInitialization("the settings read was refused");
    return;
  }
  settings_ticket_ = submitted.ticket;
}

void DataCoreMount::TryInitialize() {
  // Once, when the account has no first rows and the native list is known
  // ("A failed enumeration is not an empty list: the host does not submit
  // then", phi_host.proto InitializeAccount).
  if (!needs_first_rows_ || !profiles_ || !ready_) {
    return;
  }
  needs_first_rows_ = false;
  host_v1::Submission submission;
  host_v1::ExecuteCommand& execute =
      submission.work.emplace<host_v1::Submission::kExecute>();
  if (!RandomOperation(&execute.operation)) {
    std::fprintf(stderr,
                 "[PhiClient] data core: no random operation id; the account "
                 "is not initialized\n");
    FailInitialization("no operation id");
    return;
  }
  execute.store = store_;
  execute.command.emplace().kind.emplace<host_v1::Command::kInitializeAccount>(
      FirstRows(*profiles_, options_.account.root_title,
                options_.host.settings));
  const runtime::Mount::SubmitResult submitted = mount_->Submit(submission);
  if (submitted.status != CoreStatus::kOk) {
    std::fprintf(stderr,
                 "[PhiClient] data core: InitializeAccount was refused (%u)\n",
                 static_cast<unsigned>(submitted.status));
    FailInitialization("InitializeAccount was refused");
    return;
  }
  initialize_ticket_ = submitted.ticket;
}

void DataCoreMount::SetInitialized() {
  initialized_ = true;
  if (listener_) {
    listener_->OnInitialized();
  }
}

void DataCoreMount::FailInitialization(const char* why) {
  if (initialized_ || initialization_failed_) {
    return;
  }
  initialization_failed_ = true;
  std::fprintf(stderr,
               "[PhiClient] data core: the account's first rows cannot come "
               "in this start (%s)\n",
               why);
}

// Every effect still queued is answered here, before the close. The core would
// not wait for it: a close with an effect unanswered is joined at once (CLEAN)
// and the effect is dead afterwards (measured on the real core:
// data_core_real_mount_unittest.cc, ACloseWithAProfileEffectUnanswered).
void DataCoreMount::Release() {
  std::vector<MountItem> left;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    closing_ = true;
    left.assign(std::make_move_iterator(queue_.begin()),
                std::make_move_iterator(queue_.end()));
    queue_.clear();
  }
  for (MountItem& item : left) {
    AnswerWithoutTheClient(item);
  }
  // The sync ends first (its model, its setups, its effects), then the core is
  // asked to close (Mac AccountDataCore.swift:974-975, :986-989).
  if (sync_) {
    sync_->End();
  }
  if (!ended_) {
    BeginClose();
  }
  options_.registry->Released(this);
}

void DataCoreMount::StartSync() {
  if (sync_) {
    sync_->Start();
  }
}

void DataCoreMount::BeginClose() {
  // At the exit the router and the key effects stop answering before the core
  // closes; both are any-thread.
  if (sync_) {
    sync_->CloseEffects();
  }
  mount_->BeginClose(0);
}

bool DataCoreMount::PumpStep() {
  const runtime::Mount::PumpResult result =
      mount_->PumpOnce(kDataCorePollWaitMs);
  if (result == runtime::Mount::PumpResult::kFailed) {
    // The worker may still run: it ends only when asked to.
    mount_->BeginClose(0);
  }
  return result == runtime::Mount::PumpResult::kEvent ||
         result == runtime::Mount::PumpResult::kIdle;
}

void DataCoreMount::Join() {
  // "A mount that fails still needs phi_core_join_close_v1" (phi_core.h).
  runtime::Mount::JoinStatus joined = runtime::Mount::JoinStatus::kRunning;
  while (joined == runtime::Mount::JoinStatus::kRunning) {
    joined = mount_->JoinClose(kDataCorePollWaitMs);
  }
  // The router and the key effects go now; the ports and the vault go with the
  // sequence's last task of this mount, which keeps the mount (its kernel
  // object and CoreApi) until then.
  if (sync_) {
    sync_->Retire(shared_from_this());
  }
  options_.registry->Finished(this);
}

void DataCoreMount::RunPump() {
  while (PumpStep()) {
  }
  Join();
}

// --- The source ---

namespace {

void LogOpenFailure(const std::string& why) {
  std::fprintf(stderr,
               "[PhiClient] the local store could not be opened (data core: "
               "%s); using the built-in default Space\n",
               why.c_str());
}

}  // namespace

std::unique_ptr<SpaceSource> OpenDataCoreSpaceSourceOn(
    runtime::CoreApi& api,
    MountRegistry& registry,
    const DataCoreAccount& account,
    const DataCoreHost& host,
    const SpaceInfo& built_in) {
  DataCoreMount::Options options;
  options.api = &api;
  options.account = account;
  options.host = host;
  options.registry = &registry;
  // The account's last mount must be gone before this one can take the
  // core's lock (DC crates/phi-store/src/locking.rs: a second mount of
  // the directory is LOCK_BUSY).
  registry.WaitForClosed(MountRequest(account, host.backend).control_directory);
  std::string why;
  std::shared_ptr<DataCoreMount> mount =
      DataCoreMount::Open(std::move(options), &why);
  if (!mount) {
    LogOpenFailure(why);
    // A request that cannot be made or that the core refuses is Mac's `refused`
    // (AccountDataCore.swift:574-584), not `mountFailed`.
    return DataCorePlaceholderSource(built_in,
                                     StoreOpenFailure::kAccountDataRefused);
  }
  return DataCoreSourceOver(mount, account, built_in);
}

}  // namespace phi_client::data_core
