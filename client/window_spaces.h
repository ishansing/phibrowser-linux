// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_WINDOW_SPACES_H_
#define CLIENT_WINDOW_SPACES_H_

#include <cstdint>
#include <string>

#include "client/space_model.h"

namespace phi_client {

// A Space and the profile its Browsers are made in ("" for a Space the list
// does not hold).
struct SpaceRef {
  std::string id;
  std::string profile_id;
};

// The two answers to "which Space does this act on" for a Phi window. They
// differ only while a switch is under way: SelectSpace sets the current Space
// first (the sidebar switches) and presents the new Space's Browser
// after, so in between the old Space's Browser is still the presented one.
struct WindowSpaces {
  // The window's current Space: the one its sidebar shows (Mac
  // SpaceWindowSlot.activeSpaceId, SpaceManager.swift:9076, flipped at once,
  // :9990).
  SpaceRef current;
  // The Space of the Browser the window presents, whose tabs the window shows
  // (Mac: the visible session's own BrowserState.spaceId,
  // SpaceManager.swift:9357, BrowserState.swift:630). With no Browser
  // presented, or one of no Space, the current Space.
  SpaceRef presented;
};

// The answers for a window whose current Space is `current_space` and whose
// presented Browser is `presented` (0: none): the one place they are worked
// out.
WindowSpaces SpacesOf(const SpaceModel& model,
                      const std::string& current_space,
                      int64_t presented);

}  // namespace phi_client

#endif  // CLIENT_WINDOW_SPACES_H_
