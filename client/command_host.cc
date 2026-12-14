// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/command_host.h"

#include <cstdint>

namespace phi_client {

bool FrameworkCommandHost::ExecuteChromiumCommand(int64_t window_id,
                                                  int command_id) {
  return framework_ &&
         framework_->ExecuteChromiumCommand(window_id, command_id);
}

bool FrameworkCommandHost::IsChromiumCommandEnabled(int64_t window_id,
                                                    int command_id) {
  return framework_ &&
         framework_->IsChromiumCommandEnabled(window_id, command_id);
}

void FrameworkCommandHost::NewTab(int64_t window_id, const char* url) {
  if (framework_) {
    framework_->NewTab(window_id, url);
  }
}

void FrameworkCommandHost::GoBack(int64_t window_id) {
  if (framework_) {
    framework_->GoBack(window_id);
  }
}

void FrameworkCommandHost::GoForward(int64_t window_id) {
  if (framework_) {
    framework_->GoForward(window_id);
  }
}

void FrameworkCommandHost::Reload(int64_t window_id, bool bypass_cache) {
  if (framework_) {
    framework_->Reload(window_id, bypass_cache);
  }
}

void FrameworkCommandHost::ExitContentFullscreen(int64_t window_id) {
  if (framework_) {
    framework_->ExitContentFullscreen(window_id);
  }
}

}  // namespace phi_client
