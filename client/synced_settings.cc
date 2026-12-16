// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/synced_settings.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/access_controller.h"
#include "client/layout_mode.h"

namespace phi_client {

namespace {

// The core's three layout modes (DC crates/phi-core/src/settings.rs
// Key::accepts; Mac LayoutMode). Linux builds two; "comfortable" is kept.
bool IsCoreLayoutMode(const std::string& mode) {
  return mode == "balanced" || mode == "performance" || mode == "comfortable";
}

// Mac's three picture-in-picture modes (PhiPreferences.swift:56-59), the
// ones the core accepts. Linux writes "off" and "normal" itself and keeps a
// "parked" that arrives.
bool IsAutoPictureInPictureMode(const std::string& mode) {
  return mode == "off" || mode == "normal" || mode == "parked";
}

// The preference key of a boolean synced setting; null for the others.
const BoolSettingKey* BoolKeyOf(SyncedSetting key) {
  switch (key) {
    case SyncedSetting::kOpenNewTabPageOnCmdT:
      return &kOpenNewTabPageOnCmdT;
    case SyncedSetting::kAlwaysShowUrlPath:
      return &kAlwaysShowUrlPath;
    case SyncedSetting::kSuppressCloseIncognitoSpaceWarning:
      return &kSuppressCloseIncognitoSpaceWarning;
    case SyncedSetting::kNewTabsAtTop:
      return &kNewTabsAtTop;
    case SyncedSetting::kLayoutMode:
    case SyncedSetting::kAutoPictureInPictureMode:
    case SyncedSetting::kAppearance:
      return nullptr;
  }
  return nullptr;
}

bool SameName(const char* a, const char* b) {
  return std::string(a) == b;
}

bool IsSyncedBool(const BoolSettingKey& key) {
  for (SyncedSetting synced : kSyncedSettings) {
    const BoolSettingKey* bool_key = BoolKeyOf(synced);
    if (bool_key && SameName(bool_key->name, key.name)) {
      return true;
    }
  }
  return false;
}

// The file with a hook on the seven keys' writes (WatchSyncedWrites).
class WatchedPreferences final : public GlobalPreferences {
 public:
  WatchedPreferences(std::unique_ptr<GlobalPreferences> file,
                     std::function<void()> on_write)
      : file_(std::move(file)), on_write_(std::move(on_write)) {}

  bool GuestModeEnabled() const override { return file_->GuestModeEnabled(); }
  void SetGuestModeEnabled(bool enabled) override {
    file_->SetGuestModeEnabled(enabled);
  }
  int LoginPhase(const std::string& sub) const override {
    return file_->LoginPhase(sub);
  }
  void SetLoginPhase(const std::string& sub, int phase) override {
    file_->SetLoginPhase(sub, phase);
  }
  void SetAnalyticsEnabled(bool enabled) override {
    file_->SetAnalyticsEnabled(enabled);
  }
  bool Setting(const BoolSettingKey& key) const override {
    return file_->Setting(key);
  }
  void SetSetting(const BoolSettingKey& key, bool value) override {
    if (!IsSyncedBool(key)) {
      file_->SetSetting(key, value);
      return;
    }
    const bool before = file_->Setting(key);
    file_->SetSetting(key, value);
    Report(before != file_->Setting(key));
  }
  int IntSetting(const IntSettingKey& key) const override {
    return file_->IntSetting(key);
  }
  void SetIntSetting(const IntSettingKey& key, int value) override {
    if (!SameName(key.name, kUserAppearanceChoice.name)) {
      file_->SetIntSetting(key, value);
      return;
    }
    const int before = file_->IntSetting(key);
    file_->SetIntSetting(key, value);
    Report(before != file_->IntSetting(key));
  }
  std::vector<std::string> StringList(
      const StringListSettingKey& key) const override {
    return file_->StringList(key);
  }
  void SetStringList(const StringListSettingKey& key,
                     const std::vector<std::string>& value) override {
    file_->SetStringList(key, value);
  }
  std::string StringSetting(const StringSettingKey& key) const override {
    return file_->StringSetting(key);
  }
  void SetStringSetting(const StringSettingKey& key,
                        const std::string& value) override {
    if (!SameName(key.name, kLayoutMode.name) &&
        !SameName(key.name, kAutoPictureInPictureMode.name)) {
      file_->SetStringSetting(key, value);
      return;
    }
    const std::string before = file_->StringSetting(key);
    file_->SetStringSetting(key, value);
    Report(before != file_->StringSetting(key));
  }

 private:
  void Report(bool changed) {
    if (changed && on_write_) {
      on_write_();
    }
  }

  const std::unique_ptr<GlobalPreferences> file_;
  const std::function<void()> on_write_;
};

}  // namespace

SyncedValue ReadSyncedSetting(const GlobalPreferences& preferences,
                              SyncedSetting key) {
  if (const BoolSettingKey* bool_key = BoolKeyOf(key)) {
    return preferences.Setting(*bool_key);
  }
  if (key == SyncedSetting::kAppearance) {
    return static_cast<int64_t>(preferences.IntSetting(kUserAppearanceChoice));
  }
  if (key == SyncedSetting::kAutoPictureInPictureMode) {
    const std::string mode =
        preferences.StringSetting(kAutoPictureInPictureMode);
    return IsAutoPictureInPictureMode(mode) ? mode : std::string("normal");
  }
  const std::string raw = preferences.StringSetting(kLayoutMode);
  return IsCoreLayoutMode(raw)
             ? raw
             : std::string(LayoutModeName(kDefaultLayoutMode));
}

bool WriteSyncedSetting(GlobalPreferences& preferences,
                        SyncedSetting key,
                        const SyncedValue& value) {
  if (const BoolSettingKey* bool_key = BoolKeyOf(key)) {
    const bool* flag = std::get_if<bool>(&value);
    if (!flag) {
      return false;
    }
    preferences.SetSetting(*bool_key, *flag);
    return true;
  }
  if (key == SyncedSetting::kAppearance) {
    const int64_t* choice = std::get_if<int64_t>(&value);
    if (!choice || *choice < 0 || *choice > 2) {
      return false;
    }
    preferences.SetIntSetting(kUserAppearanceChoice, static_cast<int>(*choice));
    return true;
  }
  const std::string* mode = std::get_if<std::string>(&value);
  if (key == SyncedSetting::kAutoPictureInPictureMode) {
    if (!mode || !IsAutoPictureInPictureMode(*mode)) {
      return false;
    }
    preferences.SetStringSetting(kAutoPictureInPictureMode, *mode);
    return true;
  }
  if (!mode || !IsCoreLayoutMode(*mode)) {
    return false;
  }
  preferences.SetStringSetting(kLayoutMode, *mode);
  return true;
}

std::unique_ptr<GlobalPreferences> WatchSyncedWrites(
    std::unique_ptr<GlobalPreferences> preferences,
    std::function<void()> on_write) {
  return std::make_unique<WatchedPreferences>(std::move(preferences),
                                              std::move(on_write));
}

SyncedSettingsMirror::SyncedSettingsMirror(
    GlobalPreferences& preferences,
    std::function<void()> applied,
    std::function<bool(std::function<void()> task)> post)
    : preferences_(preferences),
      applied_(std::move(applied)),
      post_(std::move(post)),
      alive_(std::make_shared<bool>(true)) {}

SyncedSettingsMirror::~SyncedSettingsMirror() = default;

void SyncedSettingsMirror::Follow(SyncedSettingsStore* store) {
  store_ = store;
  core_.reset();
  held_baseline_.clear();
  if (!store) {
    return;
  }
  // Only the followed store's notices count (Mac deliver :216 and
  // docs/phi-data-core.md "The settings of the followed mount only").
  std::weak_ptr<bool> alive = alive_;
  store->SetListener([this, alive, store] {
    if (!alive.expired() && store == store_) {
      Deliver();
    }
  });
  Deliver();
}

void SyncedSettingsMirror::Deliver() {
  if (!store_) {
    return;
  }
  const std::optional<SyncedRegisters> next = store_->Registers();
  if (!next) {
    return;
  }
  // Mac DataCoreSettingRows.changes (:91-101): at the first delivery every
  // key whose file value differs, later only a key whose store value moved;
  // a register new within the mount keeps the file's value. A held key is
  // never written.
  bool wrote = false;
  for (const auto& [key, value] : *next) {
    if (!value) {
      held_baseline_.try_emplace(key, ReadSyncedSetting(preferences_, key));
      continue;
    }
    held_baseline_.erase(key);
    if (core_) {
      const auto previous = core_->find(key);
      if (previous == core_->end() || previous->second == value) {
        continue;
      }
    }
    if (ReadSyncedSetting(preferences_, key) != *value) {
      wrote |= WriteSyncedSetting(preferences_, key, *value);
    }
  }
  core_ = *next;
  if (wrote && applied_) {
    applied_();
  }
  // Mac deliver :221: what still differs is sent.
  RequestSend();
}

void SyncedSettingsMirror::RequestSend() {
  if (send_pending_ || !post_) {
    return;
  }
  send_pending_ = true;
  std::weak_ptr<bool> alive = alive_;
  if (!post_([this, alive] {
        if (alive.expired()) {
          return;
        }
        send_pending_ = false;
        Send();
      })) {
    send_pending_ = false;
  }
}

void SyncedSettingsMirror::Send() {
  // Mac send (:232-246): nothing before the followed store's first
  // delivery; each Linux key with a register whose file value differs from
  // the store's, in the core's key order.
  bool restored = false;
  for (SyncedSetting key : kSyncedSettings) {
    if (!store_ || !core_) {
      break;
    }
    const auto found = core_->find(key);
    if (found == core_->end()) {
      continue;
    }
    const std::optional<SyncedValue> held = found->second;
    const SyncedValue current = ReadSyncedSetting(preferences_, key);
    if (held ? current == *held : !SendsHeld(key, current)) {
      continue;
    }
    SyncedSettingsStore* const asked = store_;
    const SyncedEditAnswer answer = asked->Edit(key, current);
    if (store_ != asked || !core_) {
      // The mirror followed another store meanwhile: this answer is not
      // the next store's (its own delivery has sent what differs).
      break;
    }
    // Mac answered (:248-259).
    if (answer == SyncedEditAnswer::kTaken) {
      (*core_)[key] = current;
      held_baseline_.erase(key);
    } else if (answer == SyncedEditAnswer::kRefused && held &&
               ReadSyncedSetting(preferences_, key) != *held) {
      restored |= WriteSyncedSetting(preferences_, key, *held);
    }
  }
  if (restored && applied_) {
    applied_();
  }
}

bool SyncedSettingsMirror::SendsHeld(SyncedSetting key,
                                     const SyncedValue& current) const {
  // A key whose row has no value (the store holds one this
  // version does not accept) is sent only after the user changed it here
  // since the row was first seen held in this mount (phi_host.proto
  // SettingRow; DC crates/phi-core/src/settings.rs plan_edit). Mac's
  // mirror sends it at once (DataCoreSyncedSettings.swift:107-115):
  // `return true;` here is Mac's rule.
  const auto baseline = held_baseline_.find(key);
  return baseline != held_baseline_.end() && baseline->second != current;
}

}  // namespace phi_client
