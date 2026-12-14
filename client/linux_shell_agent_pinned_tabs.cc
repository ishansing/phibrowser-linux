// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell controller's side of the agent's pinned-tab verbs
// (client/agent_pinned_tabs.h): the Spaces and where
// the user is come from the agent's reads (AgentUserSpaces), the
// records from the account's pin store, and a write is followed as the
// user's own pin edits are.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "client/agent_pinned_tabs.h"
#include "client/agent_user_space_verbs.h"
#include "client/linux_shell_controller.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

class LinuxShellController::AgentPinnedTabsView final
    : public AgentPinnedTabHost {
 public:
  AgentPinnedTabsView(LinuxShellController* controller, AgentUserSpaces* spaces)
      : controller_(controller), spaces_(spaces) {}

  std::vector<SpaceInfo> PinSpaces() override { return spaces_->Spaces(); }
  std::string PinActiveSpaceId() override { return spaces_->ActiveSpaceId(); }
  std::string PinDefaultSpaceId() override { return spaces_->DefaultSpaceId(); }
  std::vector<ProfileInfo> PinProfiles() override {
    return controller_->base_state_.profiles;
  }
  PinStore* AgentPinStore() override {
    return controller_->spaces_ ? controller_->spaces_->Pins() : nullptr;
  }

  void AgentPinWritten(const std::string& guid,
                       const std::optional<std::string>& new_url) override {
    if (new_url && controller_->tab_backend_) {
      LoadInBoundTabs(guid, *new_url);
    }
    // The user's own pin edits end the same way (ShellFeatureHost::
    // RefreshAllTabs): each window's pinned area again; a mark that names
    // no record any more is cleared there (PinnedActions::ClearOrphans).
    controller_->RefreshTabsStates();
  }

 private:
  // Every tab of every Browser of the Phi windows bound to `guid` loads
  // `url` in place (Mac navigateOpenPinnedTab in each BrowserState that
  // shows the record, BrowserState.swift:983-991, :1038-1044).
  void LoadInBoundTabs(const std::string& guid, const std::string& url) {
    std::vector<int64_t> browsers;
    for (const auto& [shell, window] : controller_->windows_) {
      if (!IsIncognito(*window)) {
        browsers.insert(browsers.end(), window->instances.begin(),
                        window->instances.end());
      }
    }
    for (int64_t browser : browsers) {
      TabsSnapshot snapshot;
      if (!controller_->tab_backend_->Snapshot(browser, &snapshot)) {
        continue;
      }
      for (const TabItem& tab : snapshot.items) {
        if (tab.tag == guid) {
          controller_->tab_backend_->NavigateTabInPlace(browser, tab.id, url);
        }
      }
    }
  }

  LinuxShellController* const controller_;
  AgentUserSpaces* const spaces_;
};

std::unique_ptr<AgentPinnedTabHost> LinuxShellController::MakeAgentPinnedTabs(
    AgentUserSpaces* spaces) {
  return std::make_unique<AgentPinnedTabsView>(this, spaces);
}

}  // namespace phi_client
