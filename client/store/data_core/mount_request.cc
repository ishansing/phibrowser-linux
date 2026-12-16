// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/mount_request.h"

#include <sys/stat.h>

#include <cerrno>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"

namespace phi_client::data_core {

namespace {

using host_v1::EditSetting;
using host_v1::SettingKey;

EditSetting Boolean(SettingKey key, bool value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kBoolean>(value);
  return setting;
}

EditSetting Text(SettingKey key, std::string value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kText>(std::move(value));
  return setting;
}

EditSetting Integer(SettingKey key, int64_t value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kInteger>(value);
  return setting;
}

}  // namespace

host_v1::OpenRequest MountRequest(const DataCoreAccount& account,
                                  const std::string& backend,
                                  bool start_over_requests) {
  host_v1::OpenRequest request;
  request.backend_identity = account.guest ? kGuestBackend : backend;
  request.account_storage_id = account.storage_id;
  request.control_directory = account.account_dir + "/" + kControlDirectoryName;
  request.data_file = kDataFile;
  // "permits the empty-account activation and nothing else" (phi_host.proto
  // OpenRequest).
  request.no_legacy_source = true;
  // "Set it only for a service that has them" (phi_host.proto OpenRequest).
  request.start_over_requests = start_over_requests && !account.guest;
  return request;
}

bool MakeControlDirectory(const std::string& directory) {
  if (mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
    return false;
  }
  struct stat info = {};
  return stat(directory.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

host_v1::InitializeAccount FirstRows(
    const std::vector<host_v1::NativeProfile>& profiles,
    const std::string& root_title,
    const DataCoreSettings& settings) {
  host_v1::InitializeAccount init;
  init.profiles = profiles;
  init.owner = kOwnerProfile;
  init.root_title = root_title;
  // Every SettingKey but PIN_SCOPE and DEFAULT_SPACE_ROLE once
  // (phi_host.proto InitializeAccount). Where Linux has no value, Mac's
  // default (phibrowser-mac Sources/UserInterface/Preferences/
  // PhiPreferences.swift: :200 always show the bookmark bar, :202 on the
  // new tab page, :972 theme, :975 selection tint).
  init.preferences = {
      Boolean(SettingKey::kOpenNewTabPageOnCmdT,
              settings.open_new_tab_page_on_cmd_t),
      Boolean(SettingKey::kAlwaysShowUrlPath, settings.always_show_url_path),
      Boolean(SettingKey::kAlwaysShowBookmarkBar, false),
      Boolean(SettingKey::kShowBookmarkBarOnNewTabPage, true),
      Boolean(SettingKey::kSuppressCloseIncognitoSpaceWarning,
              settings.suppress_close_incognito_space_warning),
      Text(SettingKey::kLayoutMode, settings.layout_mode),
      Text(SettingKey::kAutoPictureInPictureMode,
           settings.auto_picture_in_picture_mode),
      Integer(SettingKey::kAppearance, settings.appearance),
      Text(SettingKey::kTheme, "default"),
      Boolean(SettingKey::kSelectionTint, true),
      Boolean(SettingKey::kNewTabsAtTop, settings.new_tabs_at_top),
  };
  return init;
}

}  // namespace phi_client::data_core
