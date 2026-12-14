// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/data_core_source.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/access_controller.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/session_restore/restore_record.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/account_defaults.h"
#include "client/store/data_core/bookmarks_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/pins_source.h"
#include "client/store/data_core/profiles_source.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/rules_source.h"
#include "client/store/data_core/settings_source.h"
#include "client/store/data_core/spaces_source.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "client/store/global_preferences_file.h"
#include "client/synced_settings.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/mount.h"

namespace phi_client::data_core {

namespace {

using model::Families;
using model::ReadModel;

void LogOpenFailure(const std::string& why) {
  std::fprintf(stderr,
               "[PhiClient] the local store could not be opened (data core: "
               "%s); using the built-in default Space\n",
               why.c_str());
}

ReadModel::Submitted SubmitTo(DataCoreMount& mount,
                              const host_v1::Submission& submission) {
  const runtime::Mount::SubmitResult submitted = mount.Submit(submission);
  ReadModel::Submitted result;
  switch (submitted.status) {
    case runtime::CoreStatus::kOk:
      result.status = ReadModel::SubmitStatus::kAccepted;
      result.ticket = submitted.ticket;
      break;
    case runtime::CoreStatus::kBusy:
      result.status = ReadModel::SubmitStatus::kBusy;
      break;
    default:
      result.status = ReadModel::SubmitStatus::kRefused;
      break;
  }
  return result;
}

class DataCoreSource final : public SpaceSource, private MountListener {
 public:
  // |mount| null: an account whose mount could not even be opened.
  DataCoreSource(std::shared_ptr<DataCoreMount> mount,
                 const SpaceInfo& built_in,
                 StoreOpenFailure failure)
      : mount_(std::move(mount)),
        model_(
            mount_ ? mount_->store() : std::string(),
            [mount = mount_.get()](const host_v1::Submission& submission) {
              if (!mount) {
                return ReadModel::Submitted();
              }
              return SubmitTo(*mount, submission);
            },
            [](const std::string& line) {
              std::fprintf(stderr, "[PhiClient] data core: %s\n", line.c_str());
            }),
        access_(model_),
        channel_(mount_.get(), model_),
        profiles_(
            access_,
            channel_,
            [mount = mount_.get()] {
              return mount ? mount->ListProfiles() : std::string();
            },
            [this] { WakeForHeld(); }),
        spaces_(access_,
                defaults_,
                built_in,
                channel_,
                [this] { return AppearanceChoice(); }),
        pins_(
            access_,
            channel_,
            [this] { WakeForHeld(); },
            &profiles_),
        bookmarks_(access_, defaults_, channel_, [this] { WakeForHeld(); }),
        rules_(access_, channel_, [this] { WakeForHeld(); }),
        settings_(access_, channel_, [this] { WakeForHeld(); }),
        failure_(failure) {}

  // The order of the teardown: no notice leaves the source after this line, the
  // mount stops telling it, then the mount closes.
  ~DataCoreSource() override {
    observer_ = nullptr;
    model_.Stop();
    if (mount_) {
      mount_->SetListener(nullptr);
      mount_->Release();
    }
  }
  DataCoreSource(const DataCoreSource&) = delete;
  DataCoreSource& operator=(const DataCoreSource&) = delete;

  // Reads the account and waits for its first load; false when it will not
  // come (the source is then that of a store that did not open).
  bool Load(const DataCoreAccount& account) {
    model_.SetListener(
        [this](const Families& changed) { OnModelChanged(changed); });
    mount_->SetListener(this);
    mount_->WaitUntil([this] {
      return model_.loaded() || model_.failed() ||
             mount_->initialization_failed();
    });
    if (!model_.loaded()) {
      Fail();
      return false;
    }
    access_.set_usable(true);
    defaults_ = AccountDefaults(account.account_dir);
    spaces_.set_root_title(account.root_title);
    user_data_dir_ = account.account_dir;
    for (int level = 0; level < 3; ++level) {
      user_data_dir_ = user_data_dir_.substr(0, user_data_dir_.rfind('/'));
    }
    std::fprintf(stderr,
                 "[PhiClient] data core: first load done (spaces=%zu pins=%zu "
                 "bookmarks=%zu rules=%zu)\n",
                 model_.spaces()->spaces.size(), CountPins(), CountBookmarks(),
                 model_.rules()->rules.size());
    NoteDropped(Families::All());
    // Before the source is handed out: the notices of these writes have nobody
    // to tell, whoever takes it reads it all.
    spaces_.CarryThemesOver();
    held_ = StoreChange();
    WakeForHeld();
    return true;
  }

  // The source of a store that did not open: nothing more is read.
  void Fail() {
    access_.set_usable(false);
    model_.Stop();
    if (mount_) {
      mount_->SetListener(nullptr);
    }
  }

  // SpaceSource.
  std::vector<SpaceInfo> LoadSpaces() override { return spaces_.LoadSpaces(); }
  std::string LastActiveSpace() override { return defaults_.LastActiveSpace(); }
  void SaveLastActiveSpace(const std::string& space_id) override {
    defaults_.SaveLastActiveSpace(space_id);
  }
  // The writes wait for the core (write_channel.h); a notice that came
  // meanwhile is delivered after the call returned (DeliverHeld).
  std::string CreateSpace(const SpaceInfo& space,
                          const std::string& after_space_id) override {
    std::string id = spaces_.CreateSpace(space, after_space_id);
    WakeForHeld();
    return id;
  }
  bool UpdateSpace(const std::string& space_id,
                   const std::optional<std::string>& name,
                   const std::optional<std::string>& icon) override {
    const bool updated = spaces_.UpdateSpace(space_id, name, icon);
    WakeForHeld();
    return updated;
  }
  bool SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    const bool set = spaces_.SetSpaceTheme(space_id, theme);
    WakeForHeld();
    return set;
  }
  // The core hands the default role over itself:
  // |new_default_space| is not sent.
  bool DeleteSpace(const std::string& space_id,
                   const std::string& /*new_default_space*/) override {
    const bool deleted = spaces_.DeleteSpace(space_id);
    WakeForHeld();
    return deleted;
  }
  bool ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id) override {
    const bool changed = spaces_.ChangeSpaceProfile(space_id, profile_id);
    WakeForHeld();
    return changed;
  }
  std::string DefaultSpace() override { return spaces_.DefaultSpace(); }
  int32_t LastSidebarWidth() override { return defaults_.LastSidebarWidth(); }
  void SaveSidebarWidth(int32_t width) override {
    defaults_.SaveSidebarWidth(width);
  }
  session_restore::RestoreRecord LoadRestoreRecord() override {
    return defaults_.LoadRestoreRecord();
  }
  bool SaveRestoreRecord(
      const session_restore::RestoreRecord& record) override {
    return defaults_.SaveRestoreRecord(record);
  }
  PinStore* Pins() override { return &pins_; }
  BookmarkStore* Bookmarks() override { return &bookmarks_; }
  UrlRuleStore* UrlRules() override { return &rules_; }
  SyncedSettingsStore* Settings() override { return &settings_; }
  void SetObserver(SpaceSourceObserver* observer) override {
    observer_ = observer;
  }
  StoreOpenFailure OpenFailure() const override {
    return access_.usable() ? StoreOpenFailure::kNone : failure_;
  }
  // Through the write path; ProfilesSource wakes for the held notices
  // itself (also for PinsSource::SaveProfileNames).
  void FollowNativeProfiles() override { profiles_.FollowNativeProfiles(); }
  ProfileDeletion DeleteProfile(const std::string& profile_id) override {
    return profiles_.DeleteProfile(profile_id);
  }

 private:
  // The device's Color appearance now, from its preference file, which
  // every writer writes at once (global_preferences_file.h). The account
  // directory is <user data dir>/Phi/users/<name> (port::EnsureAccountDir).
  int64_t AppearanceChoice() const {
    return OpenGlobalPreferences(user_data_dir_)
        ->IntSetting(kUserAppearanceChoice);
  }

  // MountListener.
  void OnInitialized() override { model_.Begin(); }
  void OnChanged(const host_v1::Changed& changed) override {
    model_.OnChanged(changed);
  }
  // The write being waited for sees its answer first; the model sees every
  // Completed (any of them may free the core's mailbox for a read). The
  // model goes last: its round end may destroy this source
  // (OnModelChanged).
  void OnCompleted(const host_v1::Completed& completed) override {
    channel_.OnCompleted(completed);
    if (id_read_ && completed.ticket == *id_read_) {
      KeepAppliedIds(completed);
    } else {
      // A read the core refused as BUSY goes again: this answer may have
      // freed its mailbox (as the model's reads, read_model.h).
      ReadAppliedIds();
    }
    model_.OnCompleted(completed);
  }
  // The answer of ReadAppliedIds: the map is kept (or a line written) and
  // the held notices go out from a later drain (OnWake).
  void KeepAppliedIds(const host_v1::Completed& completed) {
    id_read_.reset();
    const host_v1::PinIdChanges* changes =
        std::get_if<host_v1::Completed::kPinIdChanges>(&completed.result);
    if (changes && changes->converted && applied_) {
      pins_.KeepIdChanges(*applied_, *changes);
    } else {
      std::fprintf(stderr,
                   "[PhiClient] data core: the pin ids of a scope change "
                   "were not read (%s)\n",
                   changes ? "no conversion under its operation"
                           : Unwritten(completed).c_str());
    }
    applied_.reset();
    if (AnyHeld() && mount_) {
      mount_->Wake();
    }
  }
  // The core applied a scope choice by itself (after a kill between
  // ChangeScope's steps, at the next mount): its ids are read and kept before
  // the PINS notice goes out, so that the controller's view, which resolves the
  // marks it does not know (pinned_actions.cc ResolvePin), finds their copies.
  void OnPinScopeApplied(const host_v1::PinScopeApplied& applied) override {
    applied_ = applied.operation;
    ReadAppliedIds();
  }
  void OnWake() override { DeliverHeld(); }
  // The Space effects of a deletion, inside DeleteSpace's wait. The Space is
  // present and no import runs (Linux imports nothing into an account), unless
  // no shell is bound or the store is not usable: "unavailable", the deletion
  // writes nothing.
  host_v1::SpaceObserved OnObserveSpace(
      const host_v1::ObserveSpace& effect) override {
    host_v1::SpaceObserved answer;
    if (observer_ && access_.usable()) {
      host_v1::SpacePresent& present =
          answer.kind.emplace<host_v1::SpaceObserved::kPresent>();
      present.space = effect.space;
      present.importing = false;
    } else {
      answer.kind.emplace<host_v1::SpaceObserved::kUnavailable>();
    }
    return answer;
  }
  // The shell's windows answer (SpaceSourceObserver::Holds, a query: the
  // controller is inside its own DeleteSpace, which has moved them off);
  // the same answer for a lookup ("whether the windows left the Space
  // then"). No shell bound: UNKNOWN, the deletion stays open.
  host_v1::SpaceHideOutcome OnHideSpace(
      const host_v1::HideSpace& effect) override {
    spaces_.NoteHide(effect.operation);
    if (!observer_ || !access_.usable()) {
      return host_v1::SpaceHideOutcome::kUnknown;
    }
    switch (observer_->Holds(effect.space)) {
      case SpaceHold::kNone:
        return host_v1::SpaceHideOutcome::kHidden;
      case SpaceHold::kHeld:
        return host_v1::SpaceHideOutcome::kNotHidden;
      case SpaceHold::kUnknown:
        return host_v1::SpaceHideOutcome::kUnknown;
    }
    return host_v1::SpaceHideOutcome::kUnknown;
  }
  // An end we did not ask for keeps the last views, read-only.
  void OnEnded() override {
    channel_.OnEnded();
    model_.Stop();
    // No answer comes any more: an id read that is out ends here, and the
    // notices it held go out (with no map, as a failed read).
    applied_.reset();
    id_read_.reset();
    if (access_.usable()) {
      std::fprintf(stderr,
                   "[PhiClient] data core: the mount ended; the last data "
                   "read stays, read-only\n");
      // The shell is told of an end it did not ask for (Mac
      // AccountDataCore.swift:682-690 tells only an end `withoutClose`). The
      // observer only records and posts (space_host.h), so this may run inside
      // a write's wait.
      if (observer_ && mount_ && !mount_->closed_by_host()) {
        observer_->OnStoreEnded();
      }
    }
    DeliverHeld();  // Last: the observer may destroy this source.
  }

  // A round of the model ended with these views changed (never during the first
  // load, never re-entered: read_model.h). The observer may destroy this source
  // (its owner switches the account): nothing follows the call, here or in the
  // frames above (OnCompleted, the model's round end, which then touches
  // nothing of itself; the mount's drain holds the mount,
  // MountRegistry::DrainTask). While a write waits, the round's notice is held:
  // the observer is the controller, inside its own call (space_host.h: never
  // from inside a call into the source).
  void OnModelChanged(const Families& changed) {
    NoteDropped(changed);
    held_.spaces |= changed.Has(host_v1::Family::kSpaces);
    held_.pins |= changed.Has(host_v1::Family::kPins);
    held_.bookmarks |= changed.Has(host_v1::Family::kBookmarks);
    held_.rules |= changed.Has(host_v1::Family::kRules);
    // The settings' notice is held the same way.
    held_settings_ |= changed.Has(host_v1::Family::kSettings);
    if (!channel_.writing()) {
      DeliverHeld();
    }
  }

  static bool Any(const StoreChange& change) {
    return change.spaces || change.pins || change.bookmarks || change.rules;
  }
  bool AnyHeld() const { return Any(held_) || held_settings_; }

  // After a write returned: the held notice comes from a later drain of the
  // mount, never from inside the call (the shell's own write is followed by its
  // notice).
  void WakeForHeld() {
    ReadAppliedIds();
    if (AnyHeld() && mount_) {
      mount_->Wake();
    }
  }

  // Tells the observer what is held; a write that waits keeps it (its end
  // wakes again). Same rule as before: the observer may destroy this
  // source, so nothing follows the call.
  void DeliverHeld() {
    if (channel_.writing() || applied_ || !AnyHeld()) {
      return;
    }
    // The settings first: their listener (the mirror) keeps the source,
    // the observer may destroy it.
    if (held_settings_) {
      held_settings_ = false;
      if (access_.usable()) {
        settings_.Notify();
      }
    }
    if (!Any(held_)) {
      return;
    }
    const StoreChange change = held_;
    held_ = StoreChange();
    if (observer_ && access_.usable()) {
      observer_->OnStoreChanged(change);
    }
  }

  // The read of the ids of the core's own conversion (applied_), without a
  // wait: submitted here, answered in OnCompleted. Not while a write waits
  // or ChangeScope runs (it reads the map of the conversion it saw itself;
  // the write's end comes back here through WakeForHeld).
  void ReadAppliedIds() {
    if (!applied_ || id_read_ || channel_.writing() || pins_.changing_scope()) {
      return;
    }
    if (!mount_ || !access_.usable() || *applied_ == pins_.converted_by()) {
      applied_.reset();
      return;
    }
    const runtime::Mount::SubmitResult submitted =
        mount_->Submit(PinsSource::IdChangesRead(*applied_));
    if (submitted.status == runtime::CoreStatus::kOk) {
      id_read_ = submitted.ticket;
    } else if (submitted.status != runtime::CoreStatus::kBusy) {
      std::fprintf(stderr,
                   "[PhiClient] data core: the pin ids of a scope change "
                   "were not read (not accepted)\n");
      applied_.reset();
    }
  }

  // One line per family whose view left rows out (the model counts them,
  // datacore/model: "dropped with one log line").
  void NoteDropped(const Families& families) {
    const auto note = [](const char* family, size_t dropped) {
      if (dropped > 0) {
        std::fprintf(stderr,
                     "[PhiClient] data core: %zu %s rows left out (no owner, "
                     "target or parent)\n",
                     dropped, family);
      }
    };
    if (families.Has(host_v1::Family::kPins) && model_.pins()) {
      note("PINS", model_.pins()->dropped);
      pins_.NoteSplits(*model_.pins());
    }
    if (families.Has(host_v1::Family::kBookmarks) && model_.bookmarks()) {
      note("BOOKMARKS", model_.bookmarks()->dropped);
    }
    if (families.Has(host_v1::Family::kRules) && model_.rules()) {
      note("RULES", model_.rules()->dropped);
    }
  }

  size_t CountPins() const {
    size_t count = 0;
    for (const auto& [owner, pins] : model_.pins()->by_owner) {
      count += pins.size();
    }
    return count;
  }
  size_t CountBookmarks() const {
    size_t count = 0;
    for (const auto& [owner, tree] : model_.bookmarks()->trees) {
      count += tree.nodes.size();
    }
    return count;
  }

  const std::shared_ptr<DataCoreMount> mount_;
  ReadModel model_;
  // Empty and refusing until the first load is done (as the client core's
  // source keeps them while its store is not open).
  AccountDefaults defaults_;
  // Set by the first load.
  std::string user_data_dir_;
  ReadAccess access_;
  WriteChannel channel_;
  ProfilesSource profiles_;
  SpacesSource spaces_;
  PinsSource pins_;
  BookmarksSource bookmarks_;
  RulesSource rules_;
  SettingsSource settings_;
  const StoreOpenFailure failure_;
  SpaceSourceObserver* observer_ = nullptr;
  // What the model changed and the observer was not told yet.
  StoreChange held_;
  bool held_settings_ = false;
  // The operation of a conversion the core applied by itself whose ids are
  // not kept yet (the PINS notice waits for them), and the ticket of their
  // read.
  std::optional<std::string> applied_;
  std::optional<uint64_t> id_read_;
};

}  // namespace

std::unique_ptr<SpaceSource> DataCoreSourceOver(
    const std::shared_ptr<DataCoreMount>& mount,
    const DataCoreAccount& account,
    const SpaceInfo& built_in) {
  const bool ready = mount->WaitUntilMounted();
  auto source = std::make_unique<DataCoreSource>(
      mount, built_in, StoreOpenFailure::kAccountDataUnavailable);
  if (!ready) {
    const std::optional<host_v1::MountUnavailable>& unavailable =
        mount->unavailable();
    LogOpenFailure(unavailable ? UnavailableReason(*unavailable)
                               : std::string("the mount ended"));
    source->Fail();
    return source;
  }
  if (!source->Load(account)) {
    LogOpenFailure(mount->initialization_failed()
                       ? "the account's first rows could not be made"
                       : "the first read failed");
    return source;
  }
  // The unlock after the first load (Mac AccountDataCore.swift:775, in install
  // after the first data).
  mount->StartSync();
  return source;
}

std::unique_ptr<SpaceSource> UnopenedDataCoreSource(const SpaceInfo& built_in,
                                                    StoreOpenFailure failure) {
  return std::make_unique<DataCoreSource>(nullptr, built_in, failure);
}

}  // namespace phi_client::data_core
