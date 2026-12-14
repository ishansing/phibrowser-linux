// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PROFILE_LIST_H_
#define CLIENT_PROFILE_LIST_H_

#include <string>
#include <vector>

#include "client/space_model.h"

namespace phi_client {

// The id of the default profile (Mac LocalStore.defaultProfileId,
// LocalStore.swift:63; Chromium's first profile directory).
inline constexpr char kDefaultProfileId[] = "Default";

// One profile as the framework lists it (phi_framework_api.h:952-956).
struct ProfileInfo {
  std::string id;    // The on-disk basename.
  std::string name;  // The framework's display name.
  bool loaded = false;
  bool IsDefault() const { return id == kDefaultProfileId; }
};

// A profile with the number of Spaces bound to it (Mac
// ProfilesSettingsView.swift:179): what the Profiles pane, and later the
// New Space form's menu and the hover card, read.
struct ProfileEntry {
  std::string id;
  std::string name;
  bool loaded = false;
  bool is_default = false;
  int space_count = 0;
};

// The client's ONE list of profiles. The framework's ListProfilesJson is its
// only source; the count of Spaces is the client's own, since the framework
// does not know which profile a Space uses. UI thread.
class ProfileList {
 public:
  // Takes the framework's ListProfilesJson answer. True when it replaced the
  // list. An answer that is null, unreadable or holds no usable profile
  // leaves the last good list and logs one line (false). An entry without an
  // id or a name is left out.
  bool Update(const char* json);
  // `profile_id` finished loading (OnProfileLoaded): its flag is set, since
  // the list read at that moment may still show it cold. An unknown id
  // changes nothing.
  void MarkLoaded(const std::string& profile_id);

  // The ONE name rule for a profile (Mac ProfileManager.swift:176-189,
  // :217-228), used by create and, later, rename: the name is trimmed, may
  // not be empty and may not be another profile's name with the case
  // ignored. Chromium itself allows equal names; Phi does not. ASCII case
  // only: the page checks the same way, so what it enables the client takes.
  enum class NameCheck { kOk, kEmpty, kDuplicate };
  // `name` without the whitespace around it (ASCII: space, \t \n \v \f \r).
  static std::string TrimName(const std::string& name);
  // `except_id`: the profile being renamed, whose own name is no duplicate.
  NameCheck CheckName(const std::string& name,
                      const std::string& except_id = std::string()) const;
  // Whether the rule takes two names for the same name: both trimmed, the
  // case ignored (Mac DataCoreProfileNames.same, DataCoreProfiles.swift:
  // 93-96).
  static bool SameName(const std::string& one, const std::string& other);

  const std::vector<ProfileInfo>& profiles() const { return profiles_; }
  const ProfileInfo* Find(const std::string& profile_id) const;
  // The profiles in the framework's order, each with the number of `spaces`
  // whose profile it is. A Space of no listed profile counts for none; the
  // Incognito Space is one: its profile is the off-the-record one under
  // Default, which the list does not hold and the user sees no name for.
  std::vector<ProfileEntry> Entries(const std::vector<SpaceInfo>& spaces) const;

 private:
  std::vector<ProfileInfo> profiles_;
};

}  // namespace phi_client

#endif  // CLIENT_PROFILE_LIST_H_
