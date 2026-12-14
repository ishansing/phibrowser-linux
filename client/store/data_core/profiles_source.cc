// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/profiles_source.h"

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/space_host.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core/write_channel.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/profiles_view.h"
#include "datacore/model/read_model.h"

namespace phi_client::data_core {

namespace {

constexpr char kFollowCall[] = "FollowNativeProfiles";
constexpr char kDeleteCall[] = "DeleteProfile";

model::Families Of(std::initializer_list<host_v1::Family> families) {
  model::Families set;
  for (const host_v1::Family family : families) {
    set.Add(family);
  }
  return set;
}

void LogNotFollowed(const std::string& why) {
  std::fprintf(stderr,
               "[PhiClient] data core: the profile list was not followed "
               "(%s)\n",
               why.c_str());
}

}  // namespace

void ProfilesSource::FollowNativeProfiles() {
  if (Follow() && after_write_) {
    after_write_();
  }
}

ProfileDeletion ProfilesSource::DeleteProfile(const std::string& profile_id) {
  // A data-core account whose store did not open does not delete the native
  // profile behind a store it could not read (Linux's own choice).
  if (!access_.usable()) {
    return ProfileDeletion::kFailed;
  }
  bool wrote = Follow();
  const ProfileDeletion result = Delete(profile_id, &wrote);
  if (wrote && after_write_) {
    after_write_();
  }
  return result;
}

ProfileDeletion ProfilesSource::Delete(const std::string& profile_id,
                                       bool* wrote) {
  const std::shared_ptr<const model::ProfilesView> view =
      access_.model().profiles();
  std::optional<bool> available;  // Unset: no row of it.
  if (view) {
    for (const model::ProfileView& row : view->profiles) {
      if (row.id == profile_id) {
        available = row.available;
      }
    }
  }
  if (!available) {
    // The core holds nothing of it: the caller deletes it natively as with the
    // client core's store.
    return ProfileDeletion::kNotHandled;
  }
  std::string operation;
  if (const auto open = unresolved_.find(profile_id);
      open != unresolved_.end()) {
    operation = open->second;
  } else if (!*available) {
    // A deletion an earlier run left open keeps the row unavailable
    // (OpenProfileDeletionStage PREPARED, DISPATCHED): it goes on under its
    // operation ("The same operation again joins a deletion under way, or
    // goes on from the store's records, also after a new mount").
    *wrote = true;
    operation = OpenOperation(profile_id);
  }
  if (operation.empty() && !RandomOperation(&operation)) {
    LogUnwritten(kDeleteCall, "no operation id");
    return ProfileDeletion::kFailed;
  }
  host_v1::Submission submission;
  host_v1::DeleteLocalProfile& deletion =
      submission.work.emplace<host_v1::Submission::kDeleteLocalProfile>();
  deletion.operation = operation;
  deletion.store = channel_.store();
  deletion.profile = profile_id;
  // No Space: a profile a Space uses was refused before.
  *wrote = true;
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Submit(std::move(submission),
                      Of({host_v1::Family::kProfiles, host_v1::Family::kSpaces,
                          host_v1::Family::kPins, host_v1::Family::kBookmarks,
                          host_v1::Family::kRules}),
                      &why);
  if (!completed) {
    LogUnwritten(kDeleteCall, why);
    return ProfileDeletion::kFailed;
  }
  const host_v1::LocalProfileDeletion* answer =
      std::get_if<host_v1::Completed::kLocalProfileDeletion>(
          &completed->result);
  if (!answer) {
    LogUnwritten(kDeleteCall, Unwritten(*completed));
    return ProfileDeletion::kFailed;
  }
  unresolved_.erase(profile_id);
  switch (answer->outcome) {
    case host_v1::LocalProfileDeletionOutcome::kDeleted:
      return ProfileDeletion::kDeleted;
    case host_v1::LocalProfileDeletionOutcome::kRefused:
      if (answer->refusal == host_v1::ProfileDeletionRefusal::kSpacesChanged) {
        // A live Space the shell did not count (Linux's own choice).
        return ProfileDeletion::kInUse;
      }
      LogUnwritten(
          kDeleteCall,
          "refused " + std::to_string(static_cast<unsigned>(answer->refusal)));
      return ProfileDeletion::kFailed;
    case host_v1::LocalProfileDeletionOutcome::kUnresolved:
      unresolved_[profile_id] = operation;
      [[fallthrough]];
    default:
      LogUnwritten(
          kDeleteCall,
          "outcome " + std::to_string(static_cast<unsigned>(answer->outcome)));
      return ProfileDeletion::kFailed;
  }
}

std::string ProfilesSource::OpenOperation(const std::string& profile_id) {
  host_v1::Submission submission;
  submission.work.emplace<host_v1::Submission::kListProfileDeletions>().store =
      channel_.store();
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Submit(std::move(submission), model::Families(), &why);
  const host_v1::ProfileDeletions* listed =
      completed ? std::get_if<host_v1::Completed::kProfileDeletions>(
                      &completed->result)
                : nullptr;
  if (!listed) {
    LogUnwritten("ListProfileDeletions",
                 completed ? Unwritten(*completed) : why);
    return std::string();
  }
  for (const host_v1::OpenProfileDeletion& open : listed->deletions) {
    // An empty operation: "when any operation resumes the deletion".
    if (open.profile == profile_id) {
      return open.operation;
    }
  }
  return std::string();
}

bool ProfilesSource::AllAvailable(const std::vector<std::string>& ids) const {
  const std::shared_ptr<const model::ProfilesView> view =
      access_.model().profiles();
  if (!access_.usable() || !view) {
    return false;
  }
  for (const std::string& id : ids) {
    bool found = false;
    for (const model::ProfileView& row : view->profiles) {
      found |= row.id == id && row.available;
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

bool ProfilesSource::Follow() {
  if (!access_.usable()) {
    return false;
  }
  const host_v1::NativeProfileList list = ProfileAnswer(list_profiles_());
  const host_v1::NativeProfiles* native =
      std::get_if<host_v1::NativeProfileList::kObserved>(&list.kind);
  if (!native) {
    return false;  // An unreadable list proves nothing (NativeProfileList).
  }
  std::set<std::string> native_ids;
  for (const host_v1::NativeProfile& profile : native->profiles) {
    native_ids.insert(profile.id);
  }
  std::set<std::string> available;
  if (const std::shared_ptr<const model::ProfilesView> view =
          access_.model().profiles()) {
    for (const model::ProfileView& row : view->profiles) {
      if (row.available) {
        available.insert(row.id);
      }
    }
  }
  if (native_ids == available) {
    return false;
  }
  // "A change is announced with the Profiles and the Spaces before the
  // answer" (phi_host.proto FollowNativeProfiles). The core asks for the
  // list meanwhile (observe_profiles): the mount answers it inside this
  // wait.
  host_v1::Submission submission;
  submission.work.emplace<host_v1::Submission::kFollowNativeProfiles>().store =
      channel_.store();
  std::string why;
  const std::optional<host_v1::Completed> completed = channel_.Submit(
      std::move(submission),
      Of({host_v1::Family::kProfiles, host_v1::Family::kSpaces}), &why);
  if (!completed) {
    LogUnwritten(kFollowCall, why);
    return true;
  }
  const host_v1::NativeProfilesFollowed* followed =
      std::get_if<host_v1::Completed::kNativeProfilesFollowed>(
          &completed->result);
  if (!followed) {
    LogUnwritten(kFollowCall, Unwritten(*completed));
    return true;
  }
  switch (followed->outcome) {
    case host_v1::NativeProfilesOutcome::kChanged:
    case host_v1::NativeProfilesOutcome::kUnchanged:
      break;
    case host_v1::NativeProfilesOutcome::kHeld:
      // "The core asks for the list again later" (NativeProfilesOutcome).
      LogNotFollowed("held " +
                     std::to_string(static_cast<unsigned>(followed->hold)));
      break;
    case host_v1::NativeProfilesOutcome::kUnavailable:
      LogNotFollowed("the list was unavailable");
      break;
    default:
      LogNotFollowed("outcome " +
                     std::to_string(static_cast<unsigned>(followed->outcome)));
      break;
  }
  return true;
}

}  // namespace phi_client::data_core
