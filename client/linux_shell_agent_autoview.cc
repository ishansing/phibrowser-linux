// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Agent Autoview in the shell controller: while the preference
// is on, the Phi window that hosts an agent task shows the agent that is
// working (Mac AgentSpaceManager.swift:1175-1206). The rule itself is
// AutoviewSwitches (agent_autoview.h); this is where it is fed and where its
// answer is carried out, as a press of the pip does, without the keyboard.

#include <utility>
#include <vector>

#include "client/agent_autoview.h"
#include "client/agent_spaces_ui.h"
#include "client/linux_shell_controller.h"
#include "client/space_model.h"

namespace phi_client {

void LinuxShellController::OnAgentRunStateChanged(bool settle) {
  // Off, or agents not allowed: nothing is waited for either.
  if (!autoview_settings_ || !autoview_settings_->On()) {
    return;
  }
  if (!settle) {
    EvaluateAutoview();
    return;
  }
  // After a task got its window, completed or was deleted Mac waits 0.8 s
  // (AgentSpaceManager.swift:788, :905, :941, :1440, :1464): the hidden
  // spawn's window churn settles, and the deletion's retreat (here the
  // window leaving the gone agent Space) is over. One wait covers every
  // event that comes meanwhile; the rule reads the state when it runs.
  if (autoview_posted_) {
    return;
  }
  autoview_posted_ = true;
  host_->PostTask(&LinuxShellController::RunAutoviewTask, this,
                  kAutoviewSettleMs);
}

// static
void LinuxShellController::RunAutoviewTask(void* context) {
  auto* controller = static_cast<LinuxShellController*>(context);
  controller->autoview_posted_ = false;
  controller->EvaluateAutoview();
}

void LinuxShellController::ToggleAgentAutoview() {
  // The row is grey while agents are not allowed (Windows
  // phi_app_menu.cc:484); a press that still arrives does nothing.
  if (!autoview_settings_ || !autoview_settings_->AgentsAllowed()) {
    return;
  }
  const bool on = !autoview_settings_->On();
  autoview_settings_->SetOn(on);
  // Mac MENU:1622-1634: turning it on surfaces a running agent at once.
  if (on) {
    EvaluateAutoview();
  }
}

AutoviewMenuState LinuxShellController::AutoviewMenu() const {
  AutoviewMenuState state;
  if (autoview_settings_) {
    state.on = autoview_settings_->On();
    state.available = autoview_settings_->AgentsAllowed();
  }
  return state;
}

void LinuxShellController::EvaluateAutoview() {
  // Not from the switch's own notices, and not while quitting (the Browsers
  // are going).
  if (!autoview_settings_ || autoview_running_ || quitting_ ||
      !autoview_settings_->On() || !autoview_settings_->AgentsAllowed()) {
    return;
  }
  std::vector<AutoviewTask> tasks;
  for (const AgentPip& pip : agent_spaces_.Pips()) {
    const SpaceModel::AgentSpace* space =
        space_model_.FindAgentSpace(pip.space_id);
    if (!space) {
      continue;  // Its host window is not known (yet).
    }
    AutoviewTask task;
    task.space_id = pip.space_id;
    task.number = pip.number;
    task.running = pip.running;
    task.user_holds = pip.user_holds;
    task.has_browser = pip.window != 0;
    task.host = space->host;
    tasks.push_back(std::move(task));
  }
  std::vector<AutoviewWindow> windows;
  for (const auto& [shell, entry] : windows_) {
    if (!entry->closing && TakesPartInSpaces(*entry)) {
      windows.push_back({shell, entry->current_space});
    }
  }
  // The switch is the pip's press (SelectSpace) except for the keyboard:
  // never moved here, and no window is shown, activated or raised.
  autoview_running_ = true;
  for (const AutoviewSwitch& next : AutoviewSwitches(true, tasks, windows)) {
    SelectSpace(next.shell, next.space_id, /*take_focus=*/false);
  }
  autoview_running_ = false;
}

}  // namespace phi_client
