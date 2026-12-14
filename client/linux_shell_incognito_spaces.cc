// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// How an Incognito Space ends: closed by the user after
// a confirmation, or gone by itself once no Phi window holds a Browser of it
// (Mac SpaceManager.swift:8786-8860). Its making and switching are in
// linux_shell_controller.cc (01a).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/i18n.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

struct PostedGone {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  std::string space;
};

struct PostedReap {
  LinuxShellController* controller;
};

}  // namespace

void LinuxShellController::AskCloseIncognitoSpace(phi_framework::ShellId shell,
                                                  const std::string& space_id) {
  if (!SpacesEnabled() || !IsIncognitoSpaceId(space_id) ||
      !space_model_.Find(space_id) || !FindWindow(shell)) {
    return;
  }
  // Mac SpaceManager.swift:8796: "Do not ask again" was ticked once, so no
  // question.
  if (close_incognito_suppressed_ && close_incognito_suppressed_()) {
    CloseIncognitoSpace(space_id);
    return;
  }
  DialogSpec dialog;
  dialog.title =
      std::string(i18n::T("spaces.closeIncognitoConfirmation.title"));
  dialog.checkbox = DialogCheckbox{std::string(
      i18n::T("spaces.closeIncognitoConfirmation.doNotAskAgainCheckbox"))};
  // Mac's first button, the default one, is Close; the page puts the default
  // last.
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = std::string(i18n::T("app.renameSpaceDialog.cancelButton"));
  DialogButton close;
  close.id = "close";
  close.label =
      std::string(i18n::T("spaces.closeIncognitoConfirmation.closeButton"));
  close.is_default = true;
  dialog.buttons = {cancel, close};
  dialog.theme = space_model_.Find(space_id)->theme;
  // The dialog is its Phi window's, as Delete's: the answer acts on
  // the Space it asked about, looked up again then.
  overlay_manager_.OpenDialog(
      shell, std::move(dialog), [this, space_id](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.id != "close") {
          return;  // Cancel and Escape store nothing (Mac
                   // SpaceManager.swift:8805).
        }
        if (result.checked && suppress_close_incognito_) {
          suppress_close_incognito_();
        }
        CloseIncognitoSpace(space_id);
      });
}

bool LinuxShellController::AskInsteadOfClosingLastTabs(
    int64_t instance,
    const std::vector<int32_t>& tabs) {
  Window* window = WindowOfInstance(instance);
  if (!window || window->presented != instance) {
    return false;
  }
  const std::string space = space_model_.SpaceOfWindow(instance);
  if (!IsIncognitoSpaceId(space)) {
    return false;
  }
  for (const TabItem& tab : window->tabs.state().items) {
    if (std::find(tabs.begin(), tabs.end(), tab.id) == tabs.end()) {
      return false;  // A tab stays: an ordinary close.
    }
  }
  AskCloseIncognitoSpace(window->shell, space);
  return true;
}

void LinuxShellController::VoidIncognitoRequests(const std::string& space_id) {
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (it->second.space == space_id) {
      forgotten_tokens_.insert(it->first);
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
}

void LinuxShellController::CloseIncognitoSpace(const std::string& space_id) {
  if (!SpacesEnabled() || !IsIncognitoSpaceId(space_id) ||
      !space_model_.Find(space_id) || closing_incognito_.count(space_id)) {
    return;
  }
  closing_incognito_.insert(space_id);
  // Step 1: every Phi window showing it goes to the default Space, never the
  // Space before (Mac SpaceManager.swift:7128-7129, isIncognitoSpaceId ?
  // currentDefaultSpaceId).
  const std::string target = DefaultSpaceId();
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (auto& [shell, entry] : windows_) {
    shells.push_back(shell);
  }
  for (const phi_framework::ShellId shell : shells) {
    Window* window = FindWindow(shell);
    if (window && SpacesOf(*window).current.id == space_id) {
      SelectSpace(shell, target);
    }
  }
  // A window that could not leave stops it: closing the Browser it shows
  // would leave it empty (Mac SpaceManager.swift:8829-8833, :7090-7101).
  for (const phi_framework::ShellId shell : shells) {
    Window* window = FindWindow(shell);
    if (window && SpacesOf(*window).current.id == space_id) {
      std::fprintf(stderr,
                   "[PhiClient] Incognito Space %s was not closed: a window "
                   "could not leave it\n",
                   space_id.c_str());
      closing_incognito_.erase(space_id);
      return;
    }
  }
  VoidIncognitoRequests(space_id);
  // Step 2: its Browser in every Phi window, closed without beforeunload
  // (Mac closeRetiredWindow). Pairs first: the host may call back.
  std::vector<std::pair<phi_framework::ShellId, int64_t>> instances;
  for (const phi_framework::ShellId shell : shells) {
    if (const int64_t instance = space_model_.InstanceOf(shell, space_id)) {
      instances.emplace_back(shell, instance);
    }
  }
  for (const auto& [shell, instance] : instances) {
    host_->CloseInstanceWithoutUnload(shell, instance);
  }
  // Step 3: the record goes from every strip (Mac
  // removeIncognitoSpaceDescriptor).
  closing_incognito_.erase(space_id);
  space_model_.RemoveIncognitoSpace(space_id);
  SendSpaceList();
}

void LinuxShellController::PostIncognitoGone(phi_framework::ShellId shell,
                                             const std::string& space_id) {
  host_->PostTask(&LinuxShellController::RunIncognitoGoneTask,
                  new PostedGone{this, shell, space_id}, 0);
}

void LinuxShellController::RunIncognitoGoneTask(void* context) {
  std::unique_ptr<PostedGone> posted(static_cast<PostedGone*>(context));
  posted->controller->LeaveGoneIncognitoSpace(posted->shell, posted->space);
}

void LinuxShellController::LeaveGoneIncognitoSpace(
    phi_framework::ShellId shell,
    const std::string& space_id) {
  Window* window = FindWindow(shell);
  if (window && !window->closing && window->current_space == space_id &&
      space_model_.InstanceOf(shell, space_id) == 0) {
    // Not the whole window, as for a normal Space: it goes to the
    // default Space, as a confirmed close does (a Linux choice; Mac's slot
    // closes here, SpaceManager.swift:11284-11288).
    SelectSpace(shell, DefaultSpaceId());
    window = FindWindow(shell);
    if (window && window->current_space == space_id) {
      RequestShellClose(shell);  // It cannot leave: the window closes.
    }
  }
  ReapIncognitoSpaces();
}

void LinuxShellController::PostReap() {
  host_->PostTask(&LinuxShellController::RunReapTask, new PostedReap{this}, 0);
}

void LinuxShellController::RunReapTask(void* context) {
  std::unique_ptr<PostedReap> posted(static_cast<PostedReap*>(context));
  posted->controller->ReapIncognitoSpaces();
}

void LinuxShellController::ReapIncognitoSpaces() {
  std::vector<std::string> gone;
  for (const SpaceInfo& space : space_model_.listed()) {
    if (!IsIncognitoSpaceId(space.id) || closing_incognito_.count(space.id)) {
      continue;
    }
    bool held = std::any_of(
        pending_.begin(), pending_.end(),
        [&](const auto& entry) { return entry.second.space == space.id; });
    for (const auto& [shell, window] : windows_) {
      held = held || space_model_.InstanceOf(shell, space.id) != 0 ||
             (!window->closing && window->current_space == space.id);
    }
    if (!held) {
      gone.push_back(space.id);
    }
  }
  for (const std::string& id : gone) {
    space_model_.RemoveIncognitoSpace(id);
  }
  if (!gone.empty()) {
    SendSpaceList();
  }
}

}  // namespace phi_client
