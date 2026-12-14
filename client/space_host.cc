// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/space_host.h"

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"

namespace phi_client {

uint64_t FrameworkInstanceHost::RequestSpaceBrowser(const char* profile_id) {
  if (!framework_ || !profile_id) {
    return 0;
  }
  phi_framework::CreateRequest request;
  request.kind = phi_framework::WindowKind::kSpace;
  request.profile_id = profile_id;
  return framework_->RequestBrowser(request).value;
}

uint64_t FrameworkInstanceHost::RequestIncognitoSpaceBrowser() {
  if (!framework_) {
    return 0;
  }
  phi_framework::CreateRequest request;
  request.kind = phi_framework::WindowKind::kSpace;
  request.incognito = true;
  return framework_->RequestBrowser(request).value;
}

void FrameworkInstanceHost::SetWindowSpace(int64_t window_id,
                                           const char* space_id) {
  if (framework_) {
    framework_->SetWindowSpace(window_id, space_id);
  }
}

void FrameworkInstanceHost::SetSpaceRoutingTable(const char* json) {
  if (framework_) {
    framework_->SetSpaceRoutingTable(json);
  }
}

void FrameworkInstanceHost::SetSpaceMenu(const char* json) {
  if (framework_) {
    framework_->SetSpaceMenu(json);
  }
}

int FrameworkInstanceHost::MaterializeGhostWindow(const char* profile_id,
                                                  int window_id) {
  return framework_ ? framework_->MaterializeGhostWindow(profile_id, window_id)
                    : 1;
}

bool FrameworkInstanceHost::DropGhostWindow(const char* profile_id,
                                            int window_id) {
  return framework_ && framework_->DropGhostWindow(profile_id, window_id);
}

void FrameworkInstanceHost::SetWindowClose(
    const std::string& close_id,
    const std::vector<int64_t>& members,
    int64_t front,
    const std::vector<WindowCloseGhost>& ghosts) {
  if (!framework_) {
    return;
  }
  // Views of `ghosts`, read during the call.
  std::vector<phi_framework::PhiFramework::WindowCloseGhost> views;
  views.reserve(ghosts.size());
  for (const WindowCloseGhost& ghost : ghosts) {
    views.push_back({static_cast<int32_t>(ghost.window_id), ghost.space.c_str(),
                     ghost.profile.c_str()});
  }
  framework_->SetWindowClose(close_id.c_str(), members.data(),
                             static_cast<int>(members.size()), front,
                             views.data(), static_cast<int>(views.size()));
}

void FrameworkInstanceHost::MarkWindowRecordsNothingOnClose(int64_t window_id) {
  if (framework_) {
    framework_->MarkWindowRecordsNothingOnClose(window_id);
  }
}

}  // namespace phi_client
