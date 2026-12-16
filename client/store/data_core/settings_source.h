// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SETTINGS_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_SETTINGS_SOURCE_H_

#include <functional>
#include <optional>
#include <utility>

#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/synced_settings.h"

namespace phi_client::data_core {

// The account's synced settings from the data core's SETTINGS view and their
// one write, EditSetting (Mac DataCoreSpaceWriter.editSetting,
// DataCoreSyncedSettings.swift:153-160). The write waits for the core's answer
// and the re-read (write_channel.h).
class SettingsSource final : public SyncedSettingsStore {
 public:
  // |wrote| runs after every write the channel carried (the source then
  // delivers what it held, data_core_source.cc WakeForHeld).
  SettingsSource(ReadAccess& access,
                 WriteChannel& channel,
                 std::function<void()> wrote)
      : access_(access), channel_(channel), wrote_(std::move(wrote)) {}

  // The seven Linux keys of the view (the four others are left out);
  // nullopt while the store is not usable or SETTINGS is not read.
  std::optional<SyncedRegisters> Registers() const override;
  SyncedEditAnswer Edit(SyncedSetting key, const SyncedValue& value) override;
  void SetListener(std::function<void()> listener) override {
    listener_ = std::move(listener);
  }
  // The source's notice of a changed SETTINGS family (from a later drain,
  // never inside a call into the source).
  void Notify() const {
    if (listener_) {
      listener_();
    }
  }

 private:
  ReadAccess& access_;
  WriteChannel& channel_;
  const std::function<void()> wrote_;
  std::function<void()> listener_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_SETTINGS_SOURCE_H_
