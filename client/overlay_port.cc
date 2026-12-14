// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/overlay_port.h"

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

bool HostOverlayPort::Show(phi_framework::ShellId shell,
                           const OverlayRect& rect,
                           const OverlayMargin& margin,
                           const std::vector<OverlayRect>& regions,
                           bool focus) {
  const phi_framework::PhiOverlayPlacement placement{
      {rect.x, rect.y, rect.width, rect.height},
      margin.left,
      margin.top,
      margin.right,
      margin.bottom};
  std::vector<phi_framework::PhiShellRect> shell_regions;
  shell_regions.reserve(regions.size());
  for (const OverlayRect& region : regions) {
    shell_regions.push_back({region.x, region.y, region.width, region.height});
  }
  return host_->ShowOverlayWithRegions(shell, &placement, shell_regions.data(),
                                       shell_regions.size(), focus);
}

void HostOverlayPort::Hide(phi_framework::ShellId shell) {
  host_->HideOverlay(shell);
}

bool HostOverlayPort::Post(phi_framework::ShellId shell,
                           const std::string& json) {
  return host_->PostToOverlay(shell, json.c_str());
}

}  // namespace phi_client
