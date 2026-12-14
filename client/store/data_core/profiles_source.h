// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_PROFILES_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_PROFILES_SOURCE_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "client/space_host.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"

// The account's profile rows in the data core: the core follows the framework's
// profiles (FollowNativeProfiles), and the user's deletion of a profile is the
// core's DeleteLocalProfile. Linux creates and renames profiles natively; the
// core keeps no name of them.

namespace phi_client::data_core {

class ProfilesSource {
 public:
  // |list_profiles| reads the framework's list fresh (UI thread);
  // |after_write| is called once after each call that submitted something
  // (the source then delivers the notices it held, data_core_source.cc).
  ProfilesSource(ReadAccess& access,
                 WriteChannel& channel,
                 std::function<std::string()> list_profiles,
                 std::function<void()> after_write)
      : access_(access),
        channel_(channel),
        list_profiles_(std::move(list_profiles)),
        after_write_(std::move(after_write)) {}
  ProfilesSource(const ProfilesSource&) = delete;
  ProfilesSource& operator=(const ProfilesSource&) = delete;

  // UI thread (space_host.h FollowNativeProfiles). Submits FollowNativeProfiles
  // and waits for its answer and the re-read of PROFILES and SPACES, only when
  // the framework's ids differ from the ids of the available rows (Mac posts
  // listDidChange only when "the set of ids changed",
  // ProfileManager.swift:165-169). Nothing when the store is not usable or the
  // list is unreadable. One line when the core did not follow; never
  // resubmitted (the core asks for the list again itself).
  void FollowNativeProfiles();
  // UI thread: every id of |ids| is a row of the PROFILES view that is
  // available (false when the store is not usable).
  bool AllAvailable(const std::vector<std::string>& ids) const;
  // UI thread (space_host.h DeleteProfile): follows the list, then submits
  // DeleteLocalProfile with no Space and waits for its answer and the re-read
  // of every family it can change. The core observes the profile and asks for
  // its native deletion inside that wait (the mount answers both,
  // data_core_mount.cc). kFailed, without a submission, when the store is not
  // usable; kNotHandled when the core has no row of it.
  ProfileDeletion DeleteProfile(const std::string& profile_id);

 private:
  // FollowNativeProfiles without |after_write_|; true when it submitted.
  bool Follow();
  // DeleteProfile after the follow; |*wrote| is set when it submitted.
  ProfileDeletion Delete(const std::string& profile_id, bool* wrote);
  // The operation of a deletion of |profile_id| the core lists as open
  // (ListProfileDeletions), "" for none.
  std::string OpenOperation(const std::string& profile_id);

  ReadAccess& access_;
  WriteChannel& channel_;
  const std::function<std::string()> list_profiles_;
  const std::function<void()> after_write_;
  // Profile -> the operation of its deletion that answered UNRESOLVED in this
  // run: "Send the same operation again" (phi_host.proto). Memory only.
  std::map<std::string, std::string> unresolved_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_PROFILES_SOURCE_H_
