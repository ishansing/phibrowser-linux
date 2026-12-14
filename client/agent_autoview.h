// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_AUTOVIEW_H_
#define CLIENT_AGENT_AUTOVIEW_H_

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"

namespace phi_client {

// Agent Autoview: while it is on, the Phi window that hosts an
// agent task follows the agent that is working. The preference is Mac's
// UserDefaults name (PhiPreferences.swift:493, :602-610; default off);
// Windows keeps the same key (phi_app_model.h).
inline constexpr BoolSettingKey kAgentSpaceAutoView{"PhiAgentSpaceAutoView",
                                                    false};

// How long after a task has its window, completes or is deleted the rule is
// evaluated: Mac waits "so the hidden spawn's window churn settles" and the
// deletion's retreat has finished (AgentSpaceManager.swift:788, :905, :941,
// :1440, :1464). The run-state edge and the menu toggle evaluate at once.
inline constexpr int kAutoviewSettleMs = 800;

// What the rule reads of an agent task that has a Browser.
struct AutoviewTask {
  std::string space_id;
  // The pip's number: the lowest running one is surfaced.
  int number = 0;
  bool running = false;
  // The user holds control (Mac ownership .user).
  bool user_holds = false;
  // The task's Browser came; one without is never surfaced (Mac
  // windowId != 0).
  bool has_browser = true;
  // The Phi window that hosts the task: an agent Space exists only there.
  phi_framework::ShellId host = 0;
};

// What the rule reads of a Phi window: the Space it shows.
struct AutoviewWindow {
  phi_framework::ShellId shell = 0;
  std::string current_space;
};

// One window to switch to one agent Space.
struct AutoviewSwitch {
  phi_framework::ShellId shell = 0;
  std::string space_id;

  bool operator==(const AutoviewSwitch& other) const = default;
};

// Which window shows which agent Space (Mac AgentSpaceManager.swift:
// 1175-1206, Windows phi_coordinator.cc:6065-6094), evaluated for each host
// window on its own, since an agent Space is shown only in its host: nothing
// when `enabled` is false; a window that shows a running task, or one the
// user holds control of, stays; any other window shows, of the running
// tasks the agent controls that it hosts and that have a Browser, the one
// with the lowest number, unless it shows that one already. A window that
// hosts no such task is never switched.
std::vector<AutoviewSwitch> AutoviewSwitches(
    bool enabled,
    const std::vector<AutoviewTask>& tasks,
    const std::vector<AutoviewWindow>& windows);

// The preference and the master switch, as the controller reads them.
class AgentAutoviewSettings {
 public:
  virtual ~AgentAutoviewSettings() = default;
  virtual bool On() const = 0;
  virtual void SetOn(bool on) = 0;
  // "Allow agents to control Phi" and Developer mode are both on; Windows
  // needs the switch both for the row and for
  // the rule (phi_app_menu.cc:484, phi_coordinator.cc:6066).
  virtual bool AgentsAllowed() const = 0;
};

// The "Agent Autoview" row of "..." > More Tools: checked while the
// preference is on, grey while agents are not allowed (Windows
// phi_app_menu.cc:480-486).
struct AutoviewMenuState {
  bool on = false;
  bool available = false;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_AUTOVIEW_H_
