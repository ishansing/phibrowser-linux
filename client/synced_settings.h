// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SYNCED_SETTINGS_H_
#define CLIENT_SYNCED_SETTINGS_H_

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "client/access_controller.h"

// The synced settings follow the mounted store (Mac: its
// data-core branch's docs/phi-data-core.md "The synced settings"): the store's
// registers are the source, the device's preference file (PhiPreferences.json)
// is the cache that every reader reads. Standard types only: the data core's
// side is client/store/data_core/settings_source.h.

namespace phi_client {

// The seven ordinary synced settings Linux has, by the data core's key number
// (phi_host.proto SettingKey). The four Linux lacks (bookmark bar twice,
// global theme, selection tint) are never sent and never written.
enum class SyncedSetting : int {
  kOpenNewTabPageOnCmdT = 1,
  kAlwaysShowUrlPath = 2,
  kSuppressCloseIncognitoSpaceWarning = 5,
  kLayoutMode = 6,
  kAutoPictureInPictureMode = 7,
  kAppearance = 10,
  kNewTabsAtTop = 13,
};

// In the core's key order (Mac DataCoreSyncedSettings.swift:38-42).
inline constexpr std::array<SyncedSetting, 7> kSyncedSettings = {
    SyncedSetting::kOpenNewTabPageOnCmdT,
    SyncedSetting::kAlwaysShowUrlPath,
    SyncedSetting::kSuppressCloseIncognitoSpaceWarning,
    SyncedSetting::kLayoutMode,
    SyncedSetting::kAutoPictureInPictureMode,
    SyncedSetting::kAppearance,
    SyncedSetting::kNewTabsAtTop,
};

// One value as the core's SettingRow and EditSetting carry it.
using SyncedValue = std::variant<bool, std::string, int64_t>;

// The store's registers of the seven keys: a key is there when the store has
// a register for it (none before the first rows); its value is nullopt when
// the store holds one this version does not accept ("held": the host keeps
// what it shows, phi_host.proto SettingRow).
using SyncedRegisters = std::map<SyncedSetting, std::optional<SyncedValue>>;

// What became of an edit (Mac DataCoreSettingRows.taken,
// DataCoreSyncedSettings.swift:117-125).
enum class SyncedEditAnswer {
  kTaken,     // Changed, or unchanged: the store holds the value.
  kRefused,   // Rejected, not sent, failed: the store keeps its value.
  kNoAnswer,  // The mount ended before the answer: nothing is known.
};

// The settings side of one account's store (SpaceSource::Settings). UI
// thread.
class SyncedSettingsStore {
 public:
  // The registers, nullopt while the settings are not read (or the store is
  // not usable).
  virtual std::optional<SyncedRegisters> Registers() const = 0;
  // Writes one value and waits for the store's answer (synchronous, as
  // every write of the data core's source).
  virtual SyncedEditAnswer Edit(SyncedSetting key,
                                const SyncedValue& value) = 0;
  // Told after the store's settings changed, from a later task, never from
  // inside a call into the store (the source's observer rule); null stops.
  virtual void SetListener(std::function<void()> listener) = 0;

 protected:
  ~SyncedSettingsStore() = default;
};

// The value of `key` in the preference file as the store would take it
// (Mac reads through the legacy registry,
// SyncableSettings.swift:91-104, :124-147, :183-189): booleans and the
// appearance with their defaults; the layout the raw text when it is one of
// the core's three modes ("comfortable", which Linux shows as Balanced, is
// kept), else "balanced", the default (layout_mode.h); picture in picture
// the raw text when it is one of Mac's three modes, else "normal", Mac's
// default (PhiPreferences.swift:315-323). The capture of a new store's first
// rows reads the same way.
SyncedValue ReadSyncedSetting(const GlobalPreferences& preferences,
                              SyncedSetting key);
// Writes `value` into the preference file when the key takes it (Mac write
// guards, SyncableSettings.swift:99-101, :149-150, :165-166, :191): the
// appearance 0...2, the layout one of the core's three modes, picture in
// picture "off", "normal" or "parked". False when not written.
bool WriteSyncedSetting(GlobalPreferences& preferences,
                        SyncedSetting key,
                        const SyncedValue& value);

// The preference file with a hook on the writes of the seven keys (Mac
// watches the places, not the writers,
// DataCoreSettings.swift:121-139): `on_write` runs after a write of one of
// them that changed the stored value. Everything else is passed through.
std::unique_ptr<GlobalPreferences> WatchSyncedWrites(
    std::unique_ptr<GlobalPreferences> preferences,
    std::function<void()> on_write);

// The one mirror between the preference file and the followed store (Mac
// DataCoreSettingsMirror, DataCoreSyncedSettings.swift:170-260). UI thread.
class SyncedSettingsMirror {
 public:
  // `applied` runs once after a delivery or a restore wrote the file (every
  // reader takes the settings again: ClientDelegate's SettingsChanged).
  // `post` runs a task from a later UI task; false when it will not run.
  SyncedSettingsMirror(GlobalPreferences& preferences,
                       std::function<void()> applied,
                       std::function<bool(std::function<void()> task)> post);
  ~SyncedSettingsMirror();
  SyncedSettingsMirror(const SyncedSettingsMirror&) = delete;
  SyncedSettingsMirror& operator=(const SyncedSettingsMirror&) = delete;

  // Follows `store` (null: none, nothing is sent and the file keeps what it
  // shows); forgets what the previous store delivered (Mac follow,
  // :205-210) and, when the registers are read, delivers them now (Mac
  // followCoreSettings, SpaceManager.swift:15473-15480). The previous store
  // is not touched: its listener goes with it.
  void Follow(SyncedSettingsStore* store);
  // A delivery of the followed store (Mac deliver, :215-222).
  void Deliver();
  // A synced key was written: a send from a later UI task (one at a time).
  void RequestSend();
  // The send itself (Mac send, :232-246; answered, :248-259).
  void Send();

 private:
  // Whether a held key (no value in its register) is sent.
  bool SendsHeld(SyncedSetting key, const SyncedValue& current) const;

  GlobalPreferences& preferences_;
  const std::function<void()> applied_;
  const std::function<bool(std::function<void()>)> post_;
  SyncedSettingsStore* store_ = nullptr;
  // The registers the store last delivered, with the values taken since;
  // nullopt before the followed store's first delivery.
  std::optional<SyncedRegisters> core_;
  // The file's value of each held key when its row was first seen held in
  // this mount.
  std::map<SyncedSetting, SyncedValue> held_baseline_;
  bool send_pending_ = false;
  // Its posted tasks run only while the mirror lives.
  std::shared_ptr<bool> alive_;
};

}  // namespace phi_client

#endif  // CLIENT_SYNCED_SETTINGS_H_
