// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/space_icon_picker_ui.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_model.h"

namespace phi_client {

namespace {

// The least gap between the picker and the client area's edge (the
// downloads popup's, downloads_ui.cc kEdge).
constexpr int kEdge = 8;
// Below the item, as the shell page's picker was (the old .space-popover).
constexpr int kGap = 2;

// The Space `space_id` of the list, null when it is not there.
const SpaceInfo* FindSpace(const std::vector<SpaceInfo>& spaces,
                           const std::string& space_id) {
  const auto it = std::find_if(
      spaces.begin(), spaces.end(),
      [&](const SpaceInfo& space) { return space.id == space_id; });
  return it == spaces.end() ? nullptr : &*it;
}

// The left edge of a picker `width` wide: centred on the item, 8 inside the
// client area, the left edge first.
int PlaceLeft(const PageAction& anchor, int width) {
  const int centred = anchor.x + anchor.width / 2 - width / 2;
  return std::max(kEdge, std::min(centred, anchor.view_width - kEdge - width));
}

}  // namespace

IconPickerSpec PlaceIconPicker(const PageAction& anchor) {
  IconPickerSpec picker;
  picker.x = PlaceLeft(anchor, OverlayManager::kIconPickerWidth);
  picker.y = anchor.y + anchor.height + kGap;
  return picker;
}

ThemePickerSpec PlaceThemePicker(const PageAction& anchor) {
  ThemePickerSpec picker;
  picker.x = PlaceLeft(anchor, OverlayManager::kThemePickerWidth);
  picker.y = anchor.y + anchor.height + kGap;
  return picker;
}

SpaceIconPickerUi::SpaceIconPickerUi(ShellFeatureHost& host) : host_(host) {}

void SpaceIconPickerUi::ForgetWindow(phi_framework::ShellId shell) {
  asked_.erase(shell);
  asked_theme_.erase(shell);
}

void SpaceIconPickerUi::Ask(phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell) || !host_.SpacesOn()) {
    return;
  }
  const std::string current = host_.CurrentSpace(shell).id;
  if (current.empty()) {
    return;
  }
  asked_[shell] = current;
  host_.PostToShellPage(shell, MakeOpenIconPickerMessage());
}

void SpaceIconPickerUi::Open(phi_framework::ShellId shell,
                             const PageAction& anchor) {
  const auto it = asked_.find(shell);
  if (it == asked_.end()) {
    return;  // Nobody asked: the answer is stale or not the page's.
  }
  const std::string space_id = std::move(it->second);
  asked_.erase(it);
  // The page answers for the Space it shows. One that switched since the
  // question (or since the answer) gets no picker: the menu was for another.
  if (!host_.HasWindow(shell) || anchor.space_id != space_id ||
      host_.CurrentSpace(shell).id != space_id) {
    return;
  }
  const std::vector<SpaceInfo> spaces = host_.Spaces(shell);
  const SpaceInfo* space = FindSpace(spaces, space_id);
  if (!space) {
    return;
  }
  // Under the item, centred on it (PlaceIconPicker).
  IconPickerSpec picker = PlaceIconPicker(anchor);
  picker.selected = space->icon;
  const uint32_t id = host_.Overlay().OpenIconPicker(
      shell, std::move(picker),
      [this, shell, space_id](const OverlayResult& result) {
        OnResult(shell, space_id, result);
      });
  if (id != 0) {
    host_.PostToShellPage(shell, MakeIconPickerStateMessage(true));
  }
}

void SpaceIconPickerUi::AskTheme(phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell) || !host_.SpacesOn()) {
    return;
  }
  const std::string current = host_.CurrentSpace(shell).id;
  if (current.empty()) {
    return;
  }
  asked_theme_[shell] = current;
  host_.PostToShellPage(shell, MakeOpenThemePickerMessage());
}

void SpaceIconPickerUi::OpenTheme(phi_framework::ShellId shell,
                                  const PageAction& anchor) {
  const auto it = asked_theme_.find(shell);
  if (it == asked_theme_.end()) {
    return;  // Nobody asked: the answer is stale or not the page's.
  }
  const std::string space_id = std::move(it->second);
  asked_theme_.erase(it);
  // As Open: the page answers for the Space it shows, which is still the
  // one the menu was for.
  if (!host_.HasWindow(shell) || anchor.space_id != space_id ||
      host_.CurrentSpace(shell).id != space_id) {
    return;
  }
  const std::vector<SpaceInfo> spaces = host_.Spaces(shell);
  const SpaceInfo* space = FindSpace(spaces, space_id);
  if (!space) {
    return;
  }
  ThemePickerSpec strip = PlaceThemePicker(anchor);
  strip.selected = space->theme;
  const uint32_t id = host_.Overlay().OpenThemePicker(
      shell, std::move(strip),
      [this, shell, space_id](const OverlayResult& result) {
        OnThemeResult(shell, space_id, result);
      });
  if (id != 0) {
    // The strip's hover cards wait while either picker is open.
    host_.PostToShellPage(shell, MakeIconPickerStateMessage(true));
  }
}

void SpaceIconPickerUi::OnThemeResult(phi_framework::ShellId shell,
                                      const std::string& space_id,
                                      const OverlayResult& result) {
  if (host_.HasWindow(shell)) {
    host_.PostToShellPage(shell, MakeIconPickerStateMessage(false));
  }
  if (result.kind != OverlayResult::Kind::kChosen ||
      !IsBuiltInThemeId(result.id) || IsIncognitoSpaceId(space_id)) {
    return;
  }
  // Looked up again (ADR 0001): the Space may have been deleted while the
  // strip was open. As the icon's, the theme goes to the Space the strip was
  // opened for, whatever the window shows by now.
  if (!FindSpace(host_.Spaces(shell), space_id)) {
    return;
  }
  host_.SetSpaceTheme(space_id, result.id);
}

void SpaceIconPickerUi::OnResult(phi_framework::ShellId shell,
                                 const std::string& space_id,
                                 const OverlayResult& result) {
  if (host_.HasWindow(shell)) {
    host_.PostToShellPage(shell, MakeIconPickerStateMessage(false));
  }
  if (result.kind != OverlayResult::Kind::kChosen ||
      !IsSpaceIconValue(result.id)) {
    return;
  }
  // Looked up again (ADR 0001): the Space may have been deleted while the
  // picker was open. It need not be current any more: Mac applies the icon
  // to the Space the picker was opened for (SpacesStripView.swift:1476-1479).
  if (!FindSpace(host_.Spaces(shell), space_id)) {
    return;
  }
  host_.SetSpaceIcon(space_id, result.id);
}

}  // namespace phi_client
