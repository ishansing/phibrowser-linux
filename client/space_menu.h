// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SPACE_MENU_H_
#define CLIENT_SPACE_MENU_H_

#include <cstdint>
#include <string>
#include <vector>

namespace phi_client {

// One Space of the page context menu's "Open Link in Space": `window` is the
// session id of the Browser a Phi window shows for it, 0 for none (the
// framework leaves out of a window's menu the entry with that window's id,
// render_view_context_menu.cc:2336-2340).
struct SpaceMenuRow {
  std::string id;
  std::string name;
  int64_t window = 0;
};

// The JSON of PhiFramework::SetSpaceMenu (phi_framework_api.h:1143-1150), an
// array of {id, name, windowId} in `rows`' order.
std::string SpaceMenuJson(const std::vector<SpaceMenuRow>& rows);

}  // namespace phi_client

#endif  // CLIENT_SPACE_MENU_H_
