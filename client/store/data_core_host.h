// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_HOST_H_
#define CLIENT_STORE_DATA_CORE_HOST_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// What the client gives the data core's side of the account store
// (client/store/data_core/): standard types only, so that code outside
// client/store/ hands it over without seeing the data core's or the kernel's
// headers.

namespace phi_client {

class SpaceSource;
// What a mount needs to sync (client/store/data_core/sync_host.h).
struct SyncHostConfig;

// The run-time switch: the account's store opens through the data core by
// default; PHI_LINUX_DATA_CORE=0 opens the client core's old store instead.
inline constexpr char kPhiDataCoreSwitch[] = "PHI_LINUX_DATA_CORE";

// The values of the ordinary settings that InitializeAccount sends and that
// Linux keeps today (PhiPreferences.json, access_controller.h); the keys
// Linux has no value for are sent with Mac's defaults (mount_request.h).
struct DataCoreSettings {
  bool open_new_tab_page_on_cmd_t = true;
  bool always_show_url_path = false;
  bool suppress_close_incognito_space_warning = false;
  std::string layout_mode = "performance";  // LayoutModeName's raw name.
  // "off", "normal" or "parked"; Mac's default.
  std::string auto_picture_in_picture_mode = "normal";
  int64_t appearance = 0;
  bool new_tabs_at_top = false;
};

// The account a data-core source opens, as OpenCoreSpaceSource found it.
struct DataCoreAccount {
  // The raw account id (the guest's is "default-account-id").
  std::string storage_id;
  bool guest = false;
  // The account directory, made and absolute (<user data dir>/Phi/users/
  // <AccountDirName>); the data core's files go into its dataCore/.
  std::string account_dir;
  // The localized title of the bookmark root (InitializeAccount).
  std::string root_title;
};

// A task that PostFromAnyThread runs on the UI thread.
using DataCoreTask = void (*)(void* context);

struct DataCoreHost {
  // UI thread: the framework's native profile list as JSON
  // (phi_framework_api.h ListProfilesJson), read fresh; "" when the
  // framework answered nothing.
  std::function<std::string()> list_profiles_json;
  // UI thread: asks the framework to delete the native profile
  // |profile_id| (phi_framework_api.h DeleteProfile, which answers
  // nothing); the caller reads the list back to learn whether it took.
  // Unset: no profile is deleted.
  std::function<void(const std::string& profile_id)> delete_native_profile;
  // UI thread: asks the framework for a native profile named |name| (the data
  // core's create_profile), behind any creation in flight; |done| runs once on
  // the UI thread, maybe from inside this call, with the new profile's id, ""
  // when none was made. Unset: no profile is made.
  std::function<void(const std::string& name,
                     std::function<void(const std::string& profile_id)> done)>
      create_native_profile;
  // UI thread: whether the mount's account is still the one whose data the
  // client uses (Mac DataCoreProfiles.swift:65-71, isCurrent). Unset: it is
  // not.
  std::function<bool()> is_current_account;
  // The browser's user data directory, absolute: the native profiles'
  // directories are in it, and the record of their incarnations is its
  // Phi/ProfileRecord::kFileName. Empty: no record, so observe_profile and
  // delete_profile settle nothing.
  std::string user_data_dir;
  // ANY thread: runs task(context) on the UI thread from a later task
  // (phi_linux_shell_api.h PostTaskFromAnyThread, rule 63); false when the
  // task will not run.
  std::function<bool(DataCoreTask task, void* context)> post_from_any_thread;
  // The backend identity of a signed-in account: SyncBackendName().
  std::string backend;
  DataCoreSettings settings;
  // The sync of an account's store; unset: the store does not sync (every sync
  // effect declined, as today). Never used for the guest's store.
  std::shared_ptr<const SyncHostConfig> sync;
  // Tests only: opens in place of the real data core (mount_source.h).
  std::function<std::unique_ptr<SpaceSource>(const DataCoreAccount&,
                                             const DataCoreHost&)>
      open_for_testing;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_HOST_H_
