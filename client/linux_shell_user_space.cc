// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Phi windows' side of agentSpace.spaces.openTab and
// agentSpace.spaces.activate (agent_user_space_open.h UserSpaceWindows):
// Mac SpaceManager.swift:
// 6026-6156 over this controller's Space instances. "A Space's window" on
// Mac is its Browser here: one per Space in a Phi window, shown or not.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_user_space_open.h"
#include "client/linux_shell_controller.h"
#include "client/space_model.h"

namespace phi_client {

UserSpaceWindows::SpaceKind LinuxShellController::KindOfSpace(
    const std::string& space_id) const {
  if (!SpacesEnabled()) {
    return SpaceKind::kUnknown;
  }
  if (space_model_.FindAgentSpace(space_id)) {
    return SpaceKind::kAgent;
  }
  if (IsIncognitoSpaceId(space_id)) {
    return SpaceKind::kIncognito;
  }
  return space_model_.FindStored(space_id) ? SpaceKind::kUser
                                           : SpaceKind::kUnknown;
}

int64_t LinuxShellController::UserSpaceBrowser(
    const std::string& space_id,
    std::optional<int64_t> window) const {
  // Mac spaceWindow (AgentSpaceRouter+Management.swift:889-903): normal
  // windows only; the window used last first, as Mac's key window.
  for (const phi_framework::ShellId shell : focus_order_) {
    const auto it = windows_.find(shell);
    if (it == windows_.end() || IsIncognito(*it->second)) {
      continue;
    }
    const int64_t browser = space_model_.InstanceOf(shell, space_id);
    if (browser != 0 && (!window || *window == browser)) {
      return browser;
    }
  }
  return 0;
}

void LinuxShellController::OpenUserSpaceBrowser(const std::string& space_id,
                                                bool activate,
                                                Opened done) {
  // Copied: the calls below may re-enter and change what `space_id` points
  // into.
  const std::string space = space_id;
  const phi_framework::ShellId shell = FocusedNormalShell();
  if (shell == 0) {
    // No normal Phi window (only Incognito ones): a new one for the Space
    // (Mac's minted slot, SpaceManager.swift:6117-6119), shown without the
    // keyboard for a quiet open (orderBackSpawnedWindow, :6151-6153). Mac
    // restores the last session first when it has no window at all
    // (runAfterWindowlessRestore, :6090-6095); Linux has no such state: the
    // last Phi window closing quits.
    const phi_framework::ShellId opened =
        OpenNormalWindowWith(space, std::string(), activate);
    if (opened == 0) {
      done(0, false);
      return;
    }
    user_space_waits_.push_back({opened, space, std::move(done)});
    return;
  }
  // Waits before the switch: a parked window may be rebuilt inside it.
  user_space_waits_.push_back({shell, space, std::move(done)});
  // A pending request or a rebuild for this Space in this window.
  const auto for_it = [&](const auto& entry) {
    return entry.second.shell == shell && entry.second.space == space;
  };
  if (activate) {
    // Mac slot.activate (:6135-6141): the window switches to the Space and
    // asks for its Browser, or rebuilds the parked one.
    SelectSpace(shell, space);
  } else if (const SpaceInfo* info = space_model_.FindStored(space)) {
    // Mac spawnHiddenWindow (:6143-6155): its Browser comes unshown beside
    // the Space the window shows, as a restored sibling waits; never a
    // parked one rebuilt (:6120-6123). One already asked for is waited for.
    if (std::none_of(pending_.begin(), pending_.end(), for_it)) {
      const std::string profile = info->profile_id;
      const uint64_t token =
          instances_host_->RequestSpaceBrowser(profile.c_str());
      if (token == 0) {
        LogRefusedRequest(space, profile);
      } else {
        pending_[token] = {shell, space, {}};
      }
    }
  }
  // Nothing coming (a refused request, a window gone): answered now.
  const bool coming =
      space_model_.InstanceOf(shell, space) != 0 ||
      std::any_of(pending_.begin(), pending_.end(), for_it) ||
      std::any_of(materializing_.begin(), materializing_.end(), for_it);
  if (!coming) {
    FailUserSpaceWaits(shell, space);
  }
}

void LinuxShellController::ActivateUserSpaceBrowser(
    const std::string& space_id,
    std::function<void(int64_t browser)> done) {
  // Mac openWindowPastRestoreGate (SpaceManager.swift:6151-6187 at
  // 6a51b1a9). A Phi window already holds the Space's Browser (:6155-6161): the
  // one used last first, as Mac's key slot first. OpenUserSpaceBrowser is for a
  // Space with none (its wait is answered only by a new Browser).
  const int64_t browser = UserSpaceBrowser(space_id, std::nullopt);
  if (browser != 0) {
    const auto owner = instance_shell_.find(browser);
    const phi_framework::ShellId shell =
        owner == instance_shell_.end() ? 0 : owner->second;
    // slot.activate (:6158-6160), which ends in presentHostedSession: the
    // window is deminiaturized, shown or made key (:10743-10752).
    // FocusedShell, not FocusedNormalShell: with an Incognito window in
    // front the Phi window is not key, and Mac makes it key.
    if (shell != 0) {
      SelectSpace(shell, space_id);
      if (FindWindow(shell) && shell != FocusedShell()) {
        host_->ShowShell(shell, /*activate=*/true);
      }
    }
    // Choice: Mac answers at once (:6161); here from a later task, as
    // ResolveUserSpaceWaits does, so the caller's batch never runs inside
    // the switch's re-entrant calls. Undo: call `done(browser)` here.
    PostClosure(0, [this, shell, browser, done = std::move(done)] {
      const auto now = instance_shell_.find(browser);
      done(now != instance_shell_.end() && now->second == shell ? browser : 0);
    });
    return;
  }
  // None (:6163-6187): the Phi window used last (Mac's key slot) switches to
  // the Space, which asks for its Browser or rebuilds a parked one.
  OpenUserSpaceBrowser(
      space_id, /*activate=*/true,
      [done = std::move(done)](int64_t opened, bool) { done(opened); });
}

bool LinuxShellController::HasUserWindow() const {
  return FocusedNormalShell() != 0;
}

void LinuxShellController::ActivateUserSpace(const std::string& space_id) {
  // Mac activateInFocusedWindow (SpaceManager.swift:6026-6046).
  const phi_framework::ShellId shell = FocusedNormalShell();
  if (shell != 0) {
    SelectSpace(shell, space_id);
  }
}

void LinuxShellController::ResolveUserSpaceWaits(phi_framework::ShellId shell,
                                                 const std::string& space,
                                                 int64_t browser,
                                                 bool fresh) {
  for (auto wait = user_space_waits_.begin();
       wait != user_space_waits_.end();) {
    if (wait->shell != shell || wait->space != space) {
      ++wait;
      continue;
    }
    // From a later task: the tab the answer opens is not opened inside the
    // Browser's creation (header rule 7).
    PostClosure(0, [this, shell, browser, fresh, done = std::move(wait->done)] {
      const auto owner = instance_shell_.find(browser);
      const bool alive =
          owner != instance_shell_.end() && owner->second == shell;
      done(alive ? browser : 0, alive && fresh);
    });
    wait = user_space_waits_.erase(wait);
  }
}

void LinuxShellController::FailUserSpaceWaits(phi_framework::ShellId shell,
                                              const std::string& space) {
  std::vector<Opened> failed;
  for (auto wait = user_space_waits_.begin();
       wait != user_space_waits_.end();) {
    if (wait->shell != shell || (!space.empty() && wait->space != space)) {
      ++wait;
      continue;
    }
    failed.push_back(std::move(wait->done));
    wait = user_space_waits_.erase(wait);
  }
  // After the list is settled: an answer may re-enter.
  for (Opened& done : failed) {
    done(0, false);
  }
}

}  // namespace phi_client
