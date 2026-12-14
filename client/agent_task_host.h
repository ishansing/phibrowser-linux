// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_TASK_HOST_H_
#define CLIENT_AGENT_TASK_HOST_H_

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "client/agent_verbs.h"

namespace phi_client {

// What the agent channel (agent_channel.h, I/O thread) needs to know of the
// agent tasks without asking the UI thread: per owning capability, the
// Browsers its sessions may see and the tasks it owns.
struct AgentTaskSnapshot {
  std::map<std::string, std::vector<int64_t>> windows;
  std::map<std::string, std::vector<std::string>> tasks;

  bool operator==(const AgentTaskSnapshot& other) const = default;
};

// Told on the UI thread whenever a task begins or ends (its Browser came, it
// was completed, its Browser closed, it expired).
class AgentTaskObserver {
 public:
  virtual ~AgentTaskObserver() = default;
  virtual void OnAgentTasksChanged(const AgentTaskSnapshot& snapshot) = 0;
  // An event for the control connections of the capability `owner` alone
  // (Mac broadcastToTaskDriver, AgentSpaceManager.swift:
  // 1544-1560; Windows EventAudience, phi_control_server.h:117-123): its
  // name and its payload, a JSON object's text.
  virtual void OnAgentEvent(const std::string& owner,
                            const std::string& type,
                            const std::string& payload_json) = 0;
};

// A DevTools target as the discovery document names it.
struct AgentTargetRef {
  std::string id;
  std::string type;
};

// The UI thread's half of the agent tasks, as the channel reaches it from a
// task it posts there. Everything on the UI thread.
class AgentTaskHost {
 public:
  using Reply = std::function<void(const AgentVerbResult& result)>;

  virtual ~AgentTaskHost() = default;

  // Runs a task verb (a registry row without a handler, agent_verbs.h) for
  // `principal`; `reply` is called exactly once, now or later (Windows
  // PhiVerbResult::Deferred: agentSpace.create answers when its Browser
  // came).
  virtual void RunAgentVerb(const AgentPrincipal& principal,
                            const std::string& type,
                            const std::string& payload_json,
                            Reply reply) = 0;

  // One answer per target: whether `owner`'s sessions may see it, i.e. it
  // is a page of a Browser in `owner`'s debugging scope (its tasks', and
  // the user Spaces it named while the switch is on). Fails closed.
  virtual std::vector<bool> AgentTargetsVisible(
      const std::string& owner,
      const std::vector<AgentTargetRef>& targets) = 0;

  // Who is told of task changes; null: nobody. Told the current state at
  // once.
  virtual void SetAgentTaskObserver(AgentTaskObserver* observer) = 0;

  // The framework finished a Reader extraction the tasks started
  // (PhiFrameworkDelegate::OnReaderArticleExtracted,
  // phi_framework_api.h:607-613). Default: nobody started one.
  virtual void OnReaderArticleExtracted(int request_id,
                                        const std::string& json) {}
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_TASK_HOST_H_
