// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FOOTER_BUTTONS_H_
#define CLIENT_FOOTER_BUTTONS_H_

namespace phi_client {

// Which buttons the sidebar's bottom bar draws: Mac's
// sidebarBottomBarShowsProfile, sidebarBottomBarShowsDownloads and
// sidebarBottomBarShowsFeedback, all on by default (PhiPreferences.swift:
// 160-163, :215-230). `signed_in` is not a setting: the windows show a
// signed-in account's data, not the guest's; the feedback button and its row
// are only there then (SidebarBottomBar.swift:45, :591-596;
// TabAreaContextMenuHelper.swift:249-252).
struct FooterButtons {
  bool profile = true;
  bool downloads = true;
  bool feedback = true;
  bool signed_in = false;
  // Not a setting either: the number of the
  // signed-in account's picture, served as /avatar/<number>.png; 0 while
  // the button draws the placeholder.
  int avatar = 0;
  bool operator==(const FooterButtons&) const = default;
};

}  // namespace phi_client

#endif  // CLIENT_FOOTER_BUTTONS_H_
