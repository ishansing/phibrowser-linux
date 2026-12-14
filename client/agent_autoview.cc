// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_autoview.h"

#include <algorithm>
#include <vector>

namespace phi_client {

std::vector<AutoviewSwitch> AutoviewSwitches(
    bool enabled,
    const std::vector<AutoviewTask>& tasks,
    const std::vector<AutoviewWindow>& windows) {
  std::vector<AutoviewSwitch> switches;
  if (!enabled) {
    return switches;
  }
  for (const AutoviewWindow& window : windows) {
    // Watching a running agent, or holding control of one: stay put (Mac
    // AgentSpaceManager.swift:1194-1197).
    const auto watched =
        std::find_if(tasks.begin(), tasks.end(), [&](const AutoviewTask& task) {
          return task.host == window.shell &&
                 task.space_id == window.current_space;
        });
    if (watched != tasks.end() && (watched->running || watched->user_holds)) {
      continue;
    }
    // Of the running tasks the agent controls that have a Browser, the
    // lowest number (:1198-1201), among the ones this window hosts.
    const AutoviewTask* next = nullptr;
    for (const AutoviewTask& task : tasks) {
      if (task.host == window.shell && task.running && !task.user_holds &&
          task.has_browser && (!next || task.number < next->number)) {
        next = &task;
      }
    }
    if (next && next->space_id != window.current_space) {
      switches.push_back({window.shell, next->space_id});
    }
  }
  return switches;
}

}  // namespace phi_client
