// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SESSION_RESTORE_WINDOW_CLOSE_H_
#define CLIENT_SESSION_RESTORE_WINDOW_CLOSE_H_

#include <string>
#include <vector>

#include "client/session_restore/lazy_restore.h"

namespace phi_client::session_restore {

// A new id for one close of a whole Phi window (PhiFramework::SetWindowClose):
// a random UUID in upper case, as the Mac sends (SpaceManager.swift:11390,
// UUID().uuidString). "" when no random bytes could be read: the caller then
// announces nothing (an empty id would take a record back).
std::string NewWindowCloseId();

// Whether a member of a whole Phi window's close that Undo Close brings back
// has no Space to go back into (Mac discardsWindowCloseMember,
// SpaceManager.swift:4608-4625): only a Browser with a close id and a
// restored Space; true when that Space now belongs to another profile than
// `profile_id` (an empty `profile_id` keeps the stamped Space), when no Space
// of `known` is it (deleted since), or when it is no automatic switch target
// (an agent's or an Incognito Space; Mac restoredSpaceTarget, :4569-4584).
// `known` is every Space the client knows, agent and Incognito ones included.
bool DiscardsWindowCloseMember(const std::string& window_close_id,
                               const std::string& restored_space,
                               const std::string& profile_id,
                               const std::vector<SpaceCandidate>& known);

}  // namespace phi_client::session_restore

#endif  // CLIENT_SESSION_RESTORE_WINDOW_CLOSE_H_
