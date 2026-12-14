// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/window_spaces.h"

#include <cstdint>
#include <string>

#include "client/space_model.h"

namespace phi_client {

namespace {

SpaceRef RefOf(const SpaceModel& model, const std::string& space_id) {
  SpaceRef ref;
  ref.id = space_id;
  if (const SpaceInfo* space = model.Find(space_id)) {
    ref.profile_id = space->profile_id;
  } else if (const SpaceModel::AgentSpace* agent =
                 model.FindAgentSpace(space_id)) {
    ref.profile_id = agent->info.profile_id;  // Its task's.
  }
  return ref;
}

}  // namespace

WindowSpaces SpacesOf(const SpaceModel& model,
                      const std::string& current_space,
                      int64_t presented) {
  WindowSpaces spaces;
  spaces.current = RefOf(model, current_space);
  const std::string held =
      presented != 0 ? model.SpaceOfWindow(presented) : std::string();
  spaces.presented = held.empty() ? spaces.current : RefOf(model, held);
  return spaces;
}

}  // namespace phi_client
