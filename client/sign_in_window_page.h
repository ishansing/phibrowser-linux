// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SIGN_IN_WINDOW_PAGE_H_
#define CLIENT_SIGN_IN_WINDOW_PAGE_H_

#include <string>
#include <string_view>

#include "client/shell_json.h"

namespace phi_client {

// The messages between the client and the shell page of the fresh sign-in's
// window (protocol/README.md, window
// mode "sign_in" and "sign_in_area"). The page draws a drag strip across the
// window's top with the page-drawn frame and reports where the login Browser
// goes below it.

// {"v":1,"type":"state","state":{"window":{"mode":"sign_in"},"frame":...}}:
// the page's whole state, with the same frame slice a Phi window gets.
std::string MakeSignInWindowState(const WindowFrame& frame);

// As ParseContentRect, for type "sign_in_area": the area the login Browser
// goes, in DIPs.
bool ParseSignInArea(std::string_view json, ContentRect* rect);

}  // namespace phi_client

#endif  // CLIENT_SIGN_IN_WINDOW_PAGE_H_
