// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_PROFILE_ANSWER_H_
#define CLIENT_STORE_DATA_CORE_PROFILE_ANSWER_H_

#include <functional>
#include <optional>
#include <string>

#include "datacore/codec/host_v1.h"

namespace phi_client::data_core {

namespace host_v1 = phi_datacore::host_v1;

// The answer to the data core's observe_profiles effect from the
// framework's profile list |json| (phi_framework_api.h ListProfilesJson:
// [{"id":"Default","name":"Person 1","loaded":true}, ...]): every entry
// with an id, in the framework's order, its name as given (it may be
// empty) and device_only false (Linux has no device-only Profile,
// agent_pinned_tabs.h). An answer that is empty, not JSON, not a list or
// lists no entry with an id is "unavailable", never an empty list
// (phi_host.proto NativeProfileList).
host_v1::NativeProfileList ProfileAnswer(const std::string& json);

// The answer to observe_profile for |profile_id| from the framework's list
// |json| (Mac 84ad0715 DataCoreProfiles.swift:247-269): present when
// listed, with the incarnation that |incarnation| gives for it (the
// record's, profile_record.h; asked only for a listed profile),
// importing and agent false (Linux imports nothing into an account
// and has no agent profile, agent_pinned_tabs.h); absent when not listed,
// only by the proof that |absence| gives for it (the
// record's last incarnation of the basename, :257-266; asked only for a
// profile not listed); unavailable when the list is unreadable or the
// function asked cannot tell (nullopt; "A Profile that the host cannot
// find is no such answer", phi_host.proto ProfileObserved). Default has no
// case of its own here, as on Mac; its deletion is refused
// (DataCoreMount::DeleteNativeProfile).
host_v1::ProfileObserved ObservedProfile(
    const std::string& json,
    const std::string& profile_id,
    const std::function<std::optional<std::string>()>& incarnation,
    const std::function<std::optional<std::string>()>& absence);

// Whether |profile_id| is in the framework's list |json|; nullopt when the
// list is unreadable.
std::optional<bool> Listed(const std::string& json,
                           const std::string& profile_id);

// What the framework's list |json| says of a deletion of |profile_id|:
// DELETED when it is not listed (the framework hides a profile it
// scheduled for deletion at once, phi_profile_manager.cc:83-86, 122-133),
// NOT_DELETED when it is, UNKNOWN when the list is unreadable.
host_v1::ProfileDeletionOutcome DeletionSeen(const std::string& json,
                                             const std::string& profile_id);

// The answer to check_profile_names from the framework's list |json| (Mac
// 84ad0715 DataCoreProfiles.swift:219-235): the candidates that the creation of
// a profile refuses by Linux's one name rule (ProfileList::CheckName): empty
// after trimming, the name of a listed profile other than |check.excluding|, or
// the same as a reserved name ("Count each reserved name as taken",
// phi_host.proto CheckProfileNames); with the list as observe_profiles answers
// it. Unavailable when the list is.
host_v1::ProfileNamesChecked CheckedNames(
    const std::string& json,
    const host_v1::CheckProfileNames& check);

// The answer to compare_profile_names from the framework's list |json|
// (Mac :171-177): the names of the request that the rule takes for the
// same as its name (ProfileList::SameName); unavailable when the list is.
host_v1::ProfileNamesCompared ComparedNames(
    const std::string& json,
    const host_v1::CompareProfileNames& compare);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_PROFILE_ANSWER_H_
