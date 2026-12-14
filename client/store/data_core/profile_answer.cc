// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/profile_answer.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/profile_list.h"
#include "datacore/codec/host_v1.h"

namespace phi_client::data_core {

host_v1::NativeProfileList ProfileAnswer(const std::string& json) {
  std::vector<host_v1::NativeProfile> profiles;
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (value && value->is_list()) {
    for (const base::Value& entry : value->GetList()) {
      if (!entry.is_dict()) {
        continue;
      }
      const std::string* id = entry.GetDict().FindString("id");
      if (!id || id->empty()) {
        continue;
      }
      const std::string* name = entry.GetDict().FindString("name");
      host_v1::NativeProfile profile;
      profile.id = *id;
      profile.name = name ? *name : std::string();
      // Linux has no device-only Profile ("Linux has no agent profile",
      // agent_pinned_tabs.h).
      profile.device_only = false;
      profiles.push_back(std::move(profile));
    }
  }
  host_v1::NativeProfileList answer;
  if (profiles.empty()) {
    // "This is never said with an empty list" (phi_host.proto
    // NativeProfileList): the framework always lists Default.
    answer.kind.emplace<host_v1::NativeProfileList::kUnavailable>();
  } else {
    answer.kind.emplace<host_v1::NativeProfileList::kObserved>().profiles =
        std::move(profiles);
  }
  return answer;
}

std::optional<bool> Listed(const std::string& json,
                           const std::string& profile_id) {
  const host_v1::NativeProfileList answer = ProfileAnswer(json);
  const host_v1::NativeProfiles* observed =
      std::get_if<host_v1::NativeProfileList::kObserved>(&answer.kind);
  if (!observed) {
    return std::nullopt;
  }
  for (const host_v1::NativeProfile& profile : observed->profiles) {
    if (profile.id == profile_id) {
      return true;
    }
  }
  return false;
}

host_v1::ProfileObserved ObservedProfile(
    const std::string& json,
    const std::string& profile_id,
    const std::function<std::optional<std::string>()>& incarnation,
    const std::function<std::optional<std::string>()>& absence) {
  host_v1::ProfileObserved answer;
  const std::optional<bool> listed = Listed(json, profile_id);
  const std::function<std::optional<std::string>()>& ask =
      listed.value_or(false) ? incarnation : absence;
  std::optional<std::string> value;
  if (listed && ask) {
    value = ask();
  }
  if (!value) {
    answer.kind.emplace<host_v1::ProfileObserved::kUnavailable>();
  } else if (listed.value_or(false)) {
    host_v1::ProfilePresent& present =
        answer.kind.emplace<host_v1::ProfileObserved::kPresent>();
    present.profile = profile_id;
    present.incarnation = std::move(*value);
    present.importing = false;
    present.agent = false;
  } else {
    host_v1::ProfileAbsent& absent =
        answer.kind.emplace<host_v1::ProfileObserved::kAbsent>();
    absent.profile = profile_id;
    absent.incarnation = std::move(*value);
  }
  return answer;
}

host_v1::ProfileDeletionOutcome DeletionSeen(const std::string& json,
                                             const std::string& profile_id) {
  const std::optional<bool> listed = Listed(json, profile_id);
  if (!listed) {
    return host_v1::ProfileDeletionOutcome::kUnknown;
  }
  return *listed ? host_v1::ProfileDeletionOutcome::kNotDeleted
                 : host_v1::ProfileDeletionOutcome::kDeleted;
}

host_v1::ProfileNamesChecked CheckedNames(
    const std::string& json,
    const host_v1::CheckProfileNames& check) {
  host_v1::NativeProfileList list = ProfileAnswer(json);
  host_v1::NativeProfiles* observed =
      std::get_if<host_v1::NativeProfileList::kObserved>(&list.kind);
  host_v1::ProfileNamesChecked answer;
  if (!observed) {
    answer.kind.emplace<host_v1::ProfileNamesChecked::kUnavailable>();
    return answer;
  }
  ProfileList names;
  names.Update(json.c_str());
  host_v1::ProfileNameAnswers& checked =
      answer.kind.emplace<host_v1::ProfileNamesChecked::kChecked>();
  for (const std::string& candidate : check.candidates) {
    const bool reserved =
        std::ranges::any_of(check.reserved, [&](const std::string& name) {
          return ProfileList::SameName(name, candidate);
        });
    if (reserved || names.CheckName(candidate, check.excluding) !=
                        ProfileList::NameCheck::kOk) {
      checked.refused.push_back(candidate);
    }
  }
  checked.profiles = std::move(observed->profiles);
  return answer;
}

host_v1::ProfileNamesCompared ComparedNames(
    const std::string& json,
    const host_v1::CompareProfileNames& compare) {
  host_v1::NativeProfileList list = ProfileAnswer(json);
  host_v1::NativeProfiles* observed =
      std::get_if<host_v1::NativeProfileList::kObserved>(&list.kind);
  host_v1::ProfileNamesCompared answer;
  if (!observed) {
    answer.kind.emplace<host_v1::ProfileNamesCompared::kUnavailable>();
    return answer;
  }
  host_v1::ProfileNameComparison& compared =
      answer.kind.emplace<host_v1::ProfileNamesCompared::kCompared>();
  for (const std::string& name : compare.names) {
    if (ProfileList::SameName(name, compare.name)) {
      compared.same.push_back(name);
    }
  }
  compared.profiles = std::move(observed->profiles);
  return answer;
}

}  // namespace phi_client::data_core
