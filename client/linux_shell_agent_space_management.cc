// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The user's Spaces as agentSpace.spaces.create and .update reach them:
// the store and the Space strip's own
// rules, without the strip's habit of taking the window to a new Space.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_space_management.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/space_model.h"

namespace phi_client {

class LinuxShellController::AgentSpaceLink final : public AgentUserSpaceHost {
 public:
  explicit AgentSpaceLink(LinuxShellController* controller)
      : controller_(controller) {}

  SpaceKind KindOfSpace(const std::string& space_id) const override {
    const SpaceModel& model = controller_->space_model_;
    if (model.FindAgentSpace(space_id)) {
      return SpaceKind::kAgent;
    }
    if (model.FindStored(space_id)) {
      return SpaceKind::kStored;
    }
    return IsIncognitoSpaceId(space_id) && model.Find(space_id)
               ? SpaceKind::kIncognito
               : SpaceKind::kNone;
  }

  const SpaceInfo* StoredSpace(const std::string& space_id) const override {
    return controller_->space_model_.FindStored(space_id);
  }

  std::vector<ProfileInfo> SpaceProfiles() const override {
    return controller_->base_state_.profiles;
  }

  // Mac activeSpaceId: the Space of the focused window; here the normal Phi
  // window used last (the settings window's New Space uses it too).
  std::string ActiveSpace() const override {
    const Window* window =
        controller_->FindWindow(controller_->FocusedNormalShell());
    return window ? controller_->SpacesOf(*window).current.id : std::string();
  }

  std::string ProfileOfUserSpace(const std::string& space_id) const override {
    return controller_->ProfileOfSpace(space_id);
  }

  // Mac createSpace(makeDefaultActive: false) appends it (SpaceManager.swift:
  // 5936-5953); with `activate`, activateInFocusedWindow (:6026-6047), which
  // does nothing without a window.
  std::string CreateUserSpace(const SpaceInfo& space, bool activate) override {
    if (!controller_->SpacesEnabled() ||
        !controller_->ListsProfile(space.profile_id)) {
      return "";
    }
    std::string id = controller_->spaces_->CreateSpace(space, std::string());
    if (id.empty()) {
      return "";
    }
    controller_->RefreshSpaces();
    if (activate) {
      const phi_framework::ShellId shell = controller_->FocusedNormalShell();
      if (shell != 0) {
        controller_->SelectSpace(shell, id);
      }
    }
    return id;
  }

  // The strip's own rename, icon and colour (linux_shell_spaces.cc).
  void UpdateUserSpace(const std::string& space_id,
                       const std::optional<std::string>& name,
                       const std::optional<std::string>& icon,
                       const std::optional<std::string>& theme) override {
    if (name) {
      controller_->RenameSpace(space_id, *name);
    }
    if (icon) {
      controller_->SetSpaceIcon(space_id, *icon);
    }
    if (theme) {
      controller_->SetSpaceTheme(space_id, *theme);
    }
  }

 private:
  LinuxShellController* controller_;
};

std::unique_ptr<AgentUserSpaceHost> LinuxShellController::MakeAgentSpaceLink(
    LinuxShellController* controller) {
  return std::make_unique<AgentSpaceLink>(controller);
}

}  // namespace phi_client
