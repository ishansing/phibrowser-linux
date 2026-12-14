// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SPACE_ICON_PICKER_UI_H_
#define CLIENT_SPACE_ICON_PICKER_UI_H_

#include <map>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"

namespace phi_client {

// Where an icon picker sits for the item whose box the shell page answered
// with `anchor` (x, y, width, height, view_width): under it, centred on it, 2
// below, kept 8 inside the client area, the left edge first when the window
// is narrower than the picker.
// Only x and y of the result are set.
IconPickerSpec PlaceIconPicker(const PageAction& anchor);
// The same for the Edit Theme strip (232 wide).
ThemePickerSpec PlaceThemePicker(const PageAction& anchor);

// The Space icon picker of the Phi windows:
// the menus' Change Icon... opens it in the overlay under
// the current Space's item in the strip, and a press on an icon applies it
// to the Space that was current when it opened. Mac: the strip's popover of
// IconPicker (SpacesStripView.swift:1473-1482, IconPicker.swift).
//
// It owns its state per Phi window, made when a live window first needs it
// and dropped by ForgetWindow. It keeps no reference to that state across a
// call out (the host, the overlay): after each it looks the window up again
// by its shell id (ADR 0001).
class SpaceIconPickerUi {
 public:
  // `host` outlives the module.
  explicit SpaceIconPickerUi(ShellFeatureHost& host);
  SpaceIconPickerUi(const SpaceIconPickerUi&) = delete;
  SpaceIconPickerUi& operator=(const SpaceIconPickerUi&) = delete;

  // The menu row: asks the shell page for the current Space item's box (the
  // page answers with the icon_picker action), for the Space current now.
  void Ask(phi_framework::ShellId shell);
  // The page's icon_picker action: opens the picker under `anchor` (the
  // item's box) when it answers this window's request for the Space it
  // asked about, which is still the current one.
  void Open(phi_framework::ShellId shell, const PageAction& anchor);

  // The Edit Theme strip of the same item, the
  // same handshake with its own pair: the menu row asks (event
  // open_theme_picker), the page answers with the theme_picker action, and a
  // press on a swatch applies the theme to the Space recorded at open.
  void AskTheme(phi_framework::ShellId shell);
  void OpenTheme(phi_framework::ShellId shell, const PageAction& anchor);

  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

 private:
  // The picker's end: tells the shell page, and applies a chosen icon to
  // `space_id` if that Space is still there.
  void OnResult(phi_framework::ShellId shell,
                const std::string& space_id,
                const OverlayResult& result);

  // The strip's end: tells the shell page, and applies a chosen theme to
  // `space_id` if that stored Space is still there.
  void OnThemeResult(phi_framework::ShellId shell,
                     const std::string& space_id,
                     const OverlayResult& result);

  ShellFeatureHost& host_;
  // Per window, the Space that was current when the row asked the page for
  // its anchor; used up by the page's answer. One map for each picker.
  std::map<phi_framework::ShellId, std::string> asked_;
  std::map<phi_framework::ShellId, std::string> asked_theme_;
};

}  // namespace phi_client

#endif  // CLIENT_SPACE_ICON_PICKER_UI_H_
