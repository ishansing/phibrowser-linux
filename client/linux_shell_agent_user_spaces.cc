// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell controller's side of the agent's reads of the user's Spaces
// (client/agent_user_space_verbs.h): its Spaces, the Browsers of
// its normal Phi windows and their tabs, read when a verb asks and kept
// nowhere.

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_user_space_verbs.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_actions.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

class LinuxShellController::AgentUserSpacesView final : public AgentUserSpaces {
 public:
  explicit AgentUserSpacesView(LinuxShellController* controller)
      : controller_(controller) {}

  std::vector<SpaceInfo> Spaces() const override {
    // Mac SpaceManager.spaces: the agent Spaces are among them.
    std::vector<SpaceInfo> spaces = controller_->space_model_.listed();
    for (const SpaceModel::AgentSpace& agent :
         controller_->space_model_.agent_spaces()) {
      spaces.push_back(agent.info);
    }
    return spaces;
  }

  std::string DefaultSpaceId() const override {
    return controller_->DefaultSpaceId();
  }

  std::string ActiveSpaceId() const override {
    // Mac keySlot?.activeSpaceId ?? persistedActiveSpaceId
    // (SpaceManager.swift:1159-1161). The key slot is the normal Phi window
    // used last; a standalone incognito window is no slot
    // (PhiChromiumCoordinator.swift:2847-2851). Before any was used, the
    // first one is the key slot (createSlot, :1330-1332).
    const std::vector<const Window*> windows = NormalWindows();
    if (!windows.empty()) {
      return controller_->SpacesOf(*windows.front()).current.id;
    }
    const std::string last =
        controller_->spaces_ ? controller_->spaces_->LastActiveSpace() : "";
    return controller_->space_model_.Find(last) ? last : std::string();
  }

  std::vector<AgentUserSpaceWindow> Windows() const override {
    std::vector<AgentUserSpaceWindow> out;
    for (const Window* window : NormalWindows()) {
      for (int64_t instance : window->instances) {
        const std::string space =
            controller_->space_model_.SpaceOfWindow(instance);
        if (!space.empty()) {
          out.push_back({instance, space});
        }
      }
    }
    return out;
  }

  std::optional<std::vector<AgentUserTab>> Tabs(int64_t window) override {
    const std::string space = controller_->space_model_.SpaceOfWindow(window);
    const SpaceInfo* info = controller_->space_model_.Find(space);
    TabsSnapshot snapshot;
    if (!info || !controller_->tab_backend_ ||
        !controller_->tab_backend_->Snapshot(window, &snapshot)) {
      return std::nullopt;
    }
    PinnedActions::Where where;
    where.instance = window;
    where.space_id = space;
    where.profile_id = info->profile_id;
    const PinnedBookmarksUi::TabFiling filing =
        controller_->pinned_bookmarks_.FileTabs(where, snapshot.items);
    std::vector<AgentUserTab> tabs;
    for (const TabItem& item : snapshot.items) {
      AgentUserTab tab;
      tab.id = item.id;
      tab.url = item.url;
      tab.title = item.title;
      tab.active = item.active;
      tab.kind = filing.pinned.count(item.id) != 0     ? AgentTabKind::kPinned
                 : filing.bookmark.count(item.id) != 0 ? AgentTabKind::kBookmark
                                                       : AgentTabKind::kNormal;
      tabs.push_back(tab);
    }
    return tabs;
  }

 private:
  // The live Phi windows that take part in Spaces, the one used last first,
  // then the ones never used, by shell id.
  std::vector<const Window*> NormalWindows() const {
    std::vector<const Window*> out;
    std::set<phi_framework::ShellId> seen;
    const auto take = [&](phi_framework::ShellId shell) {
      const Window* window = controller_->FindWindow(shell);
      if (window && !IsIncognito(*window) && seen.insert(shell).second) {
        out.push_back(window);
      }
    };
    for (phi_framework::ShellId shell : controller_->focus_order_) {
      take(shell);
    }
    for (const auto& [shell, window] : controller_->windows_) {
      take(shell);
    }
    return out;
  }

  LinuxShellController* const controller_;
};

std::unique_ptr<AgentUserSpaces> LinuxShellController::MakeAgentUserSpaces() {
  return std::make_unique<AgentUserSpacesView>(this);
}

}  // namespace phi_client
