// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/settings_source.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/synced_settings.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/model/settings_view.h"

namespace phi_client::data_core {

namespace {

// SyncedSetting is the core's key number (phi_host.proto SettingKey).
static_assert(static_cast<int>(host_v1::SettingKey::kOpenNewTabPageOnCmdT) ==
              static_cast<int>(SyncedSetting::kOpenNewTabPageOnCmdT));
static_assert(static_cast<int>(host_v1::SettingKey::kAlwaysShowUrlPath) ==
              static_cast<int>(SyncedSetting::kAlwaysShowUrlPath));
static_assert(
    static_cast<int>(
        host_v1::SettingKey::kSuppressCloseIncognitoSpaceWarning) ==
    static_cast<int>(SyncedSetting::kSuppressCloseIncognitoSpaceWarning));
static_assert(static_cast<int>(host_v1::SettingKey::kLayoutMode) ==
              static_cast<int>(SyncedSetting::kLayoutMode));
static_assert(
    static_cast<int>(host_v1::SettingKey::kAutoPictureInPictureMode) ==
    static_cast<int>(SyncedSetting::kAutoPictureInPictureMode));
static_assert(static_cast<int>(host_v1::SettingKey::kAppearance) ==
              static_cast<int>(SyncedSetting::kAppearance));
static_assert(static_cast<int>(host_v1::SettingKey::kNewTabsAtTop) ==
              static_cast<int>(SyncedSetting::kNewTabsAtTop));

std::optional<SyncedSetting> LinuxKey(host_v1::SettingKey key) {
  for (SyncedSetting synced : kSyncedSettings) {
    if (static_cast<int>(synced) == static_cast<int>(key)) {
      return synced;
    }
  }
  return std::nullopt;
}

std::optional<SyncedValue> ValueOf(const model::SettingView& row) {
  if (const bool* flag = std::get_if<bool>(&row.value)) {
    return *flag;
  }
  if (const std::string* text = std::get_if<std::string>(&row.value)) {
    return *text;
  }
  if (const int64_t* number = std::get_if<int64_t>(&row.value)) {
    return *number;
  }
  return std::nullopt;
}

}  // namespace

std::optional<SyncedRegisters> SettingsSource::Registers() const {
  const std::shared_ptr<const model::SettingsView> view =
      access_.usable() ? access_.model().settings() : nullptr;
  if (!view) {
    return std::nullopt;
  }
  SyncedRegisters registers;
  for (const model::SettingView& row : view->settings) {
    if (const std::optional<SyncedSetting> key = LinuxKey(row.key)) {
      registers[*key] = ValueOf(row);
    }
  }
  return registers;
}

SyncedEditAnswer SettingsSource::Edit(SyncedSetting key,
                                      const SyncedValue& value) {
  if (!access_.usable()) {
    return SyncedEditAnswer::kRefused;
  }
  host_v1::Command command;
  host_v1::EditSetting& edit =
      command.kind.emplace<host_v1::Command::kEditSetting>();
  edit.key = static_cast<host_v1::SettingKey>(static_cast<int>(key));
  std::visit([&edit](const auto& v) { edit.value = v; }, value);
  model::Families reads;
  reads.Add(host_v1::Family::kSettings);
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Execute(std::move(command), reads, &why);
  if (wrote_) {
    wrote_();
  }
  if (!completed) {
    // The line names no value.
    LogUnwritten("EditSetting", why);
    return why == "the mount ended" ? SyncedEditAnswer::kNoAnswer
                                    : SyncedEditAnswer::kRefused;
  }
  const host_v1::Outcome* outcome =
      std::get_if<host_v1::Completed::kOutcome>(&completed->result);
  if (outcome && (outcome->kind.index() == host_v1::Outcome::kChanged ||
                  outcome->kind.index() == host_v1::Outcome::kUnchanged)) {
    return SyncedEditAnswer::kTaken;
  }
  LogUnwritten("EditSetting", Unwritten(*completed));
  return SyncedEditAnswer::kRefused;
}

}  // namespace phi_client::data_core
