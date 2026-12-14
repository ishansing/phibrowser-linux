// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_tasks.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"

namespace phi_client {

namespace {

constexpr int64_t kMsPerSecond = 1000;

int64_t Seconds(int seconds) {
  return static_cast<int64_t>(seconds) * kMsPerSecond;
}

// An explicit ttl as Mac clamps it (AgentSpaceManager.swift:415-417), in ms.
int64_t ClampedTtlMs(double ttl_seconds) {
  const double clamped =
      std::min(std::max(ttl_seconds, 1.0),
               static_cast<double>(AgentTasks::kMaxTtlSeconds));
  return static_cast<int64_t>(clamped * kMsPerSecond);
}

// Whether the task's clock runs: not persistent, held by the agent.
bool Ticks(const AgentTask& task) {
  return !task.persistent && task.ownership == AgentOwnership::kAgent;
}

}  // namespace

AgentTasks::AgentTasks() = default;
AgentTasks::~AgentTasks() = default;

const AgentTask* AgentTasks::Begin(const std::string& task_id,
                                   const std::string& owner,
                                   const std::string& agent_name,
                                   bool persistent,
                                   int64_t now_ms,
                                   const std::string& profile_id) {
  if (tasks_.count(task_id) != 0) {
    return nullptr;
  }
  AgentTask task;
  task.task_id = task_id;
  task.owner = owner;
  task.space_id = "agentspace-" + base::NumberToString(next_ordinal_++);
  task.number = NextNumber();
  task.agent_name = agent_name;
  task.profile_id = profile_id;
  task.persistent = persistent;
  task.deadline_ms = persistent ? 0 : now_ms + Seconds(kDefaultTtlSeconds);
  return &tasks_.emplace(task_id, std::move(task)).first->second;
}

bool AgentTasks::Bind(const std::string& task_id, int64_t window) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return false;
  }
  it->second.window = window;
  it->second.status = "running";
  return true;
}

void AgentTasks::Remove(const std::string& task_id) {
  tasks_.erase(task_id);
}

const AgentTask* AgentTasks::Find(const std::string& task_id) const {
  auto it = tasks_.find(task_id);
  return it == tasks_.end() ? nullptr : &it->second;
}

const AgentTask* AgentTasks::FindOwned(const std::string& owner,
                                       const std::string& task_id) const {
  const AgentTask* task = Find(task_id);
  return task && task->owner == owner ? task : nullptr;
}

const AgentTask* AgentTasks::FindByWindow(int64_t window) const {
  if (window == 0) {
    return nullptr;
  }
  for (const auto& [id, task] : tasks_) {
    if (task.window == window) {
      return &task;
    }
  }
  return nullptr;
}

void AgentTasks::Touch(const std::string& task_id, int64_t now_ms) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !Ticks(it->second)) {
    return;
  }
  it->second.deadline_ms =
      std::max(it->second.deadline_ms, now_ms + Seconds(kDefaultTtlSeconds));
}

void AgentTasks::Ping(const std::string& task_id,
                      std::optional<double> ttl_seconds,
                      int64_t now_ms) {
  Touch(task_id, now_ms);
  auto it = tasks_.find(task_id);
  if (!ttl_seconds || it == tasks_.end() || !Ticks(it->second)) {
    return;
  }
  it->second.deadline_ms = now_ms + ClampedTtlMs(*ttl_seconds);
}

void AgentTasks::ResetTtl(const std::string& task_id,
                          int seconds,
                          int64_t now_ms) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !Ticks(it->second)) {
    return;
  }
  it->second.deadline_ms = now_ms + ClampedTtlMs(seconds);
}

void AgentTasks::SetState(const std::string& task_id,
                          const std::string* caption,
                          const std::string* state,
                          int64_t now_ms) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  AgentTask& task = it->second;
  if (caption) {
    task.caption = *caption;
  }
  // A finished or failed task keeps its status (Mac setRunState,
  // AgentSpaceManager.swift:1341-1347; Windows overwrites it).
  if (task.status == "completed" || task.status == "failed") {
    return;
  }
  if (state && *state == "running") {
    task.status = "running";
    if (Ticks(task)) {
      task.deadline_ms = now_ms + Seconds(kDefaultTtlSeconds);
    }
  } else if (state && *state == "idle") {
    task.status = "idle";
  }
}

void AgentTasks::MarkError(const std::string& task_id,
                           const std::string& message) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  it->second.status = "failed";
  it->second.error_message = message;
  it->second.unseen_error = true;
}

void AgentTasks::Finish(const std::string& task_id,
                        bool success,
                        const std::string& message) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !it->second.persistent) {
    return;
  }
  AgentTask& task = it->second;
  task.finished = true;
  task.cursor.reset();
  task.status = success ? "completed" : "failed";
  task.unseen_completion = success;
  task.caption.clear();
  task.error_message = success ? std::string() : message;
  task.ownership = AgentOwnership::kAgent;
  task.deadline_ms = 0;
  task.handoff_message.clear();
  task.handoff_serial = 0;
}

void AgentTasks::Rebind(const std::string& task_id) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !it->second.finished) {
    return;
  }
  AgentTask& task = it->second;
  task.finished = false;
  task.status = "running";
  task.caption.clear();
  task.error_message.clear();
  task.unseen_error = false;
  task.unseen_completion = false;
}

void AgentTasks::SetHandoff(const std::string& task_id,
                            const std::string& message) {
  auto it = tasks_.find(task_id);
  if (it != tasks_.end()) {
    it->second.handoff_message = message;
    it->second.handoff_serial = ++handoffs_;
  }
}

void AgentTasks::ClearHandoff(const std::string& task_id) {
  auto it = tasks_.find(task_id);
  if (it != tasks_.end()) {
    it->second.handoff_message.clear();
    it->second.handoff_serial = 0;
  }
}

void AgentTasks::SetCursor(const std::string& task_id, double x, double y) {
  auto it = tasks_.find(task_id);
  if (it != tasks_.end() && !it->second.finished) {
    it->second.cursor = std::make_pair(x, y);
  }
}

void AgentTasks::MarkSeen(const std::string& task_id) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  it->second.unseen_error = false;
  it->second.unseen_completion = false;
}

std::vector<AgentTask> AgentTasks::All() const {
  std::vector<AgentTask> all;
  all.reserve(tasks_.size());
  for (const auto& [id, task] : tasks_) {
    all.push_back(task);
  }
  return all;
}

std::string AgentBadge(const AgentTask& task) {
  if (task.status == "failed" || task.unseen_error) {
    return "error";
  }
  if (task.status == "completed") {
    return task.unseen_completion ? "completed" : "";
  }
  if (task.ownership == AgentOwnership::kUser) {
    return "user";
  }
  return task.status == "idle" ? "idle" : "working";
}

void AgentTasks::SetOwnership(const std::string& task_id,
                              AgentOwnership ownership,
                              int64_t now_ms) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  AgentTask& task = it->second;
  task.ownership = ownership;
  if (ownership == AgentOwnership::kUser) {
    task.deadline_ms = 0;  // The user's control pauses the clock.
  } else if (!task.persistent) {
    task.deadline_ms = now_ms + Seconds(kInterRoundTtlSeconds);
  }
}

std::vector<std::string> AgentTasks::Expired(int64_t now_ms) const {
  std::vector<std::string> out;
  for (const auto& [id, task] : tasks_) {
    // Mac compares with `<` (AgentSpaceManager.swift:472-474).
    if (Ticks(task) && task.deadline_ms != 0 && task.deadline_ms < now_ms) {
      out.push_back(id);
    }
  }
  return out;
}

std::vector<AgentTask> AgentTasks::TasksOf(const std::string& owner) const {
  std::vector<AgentTask> out;
  for (const auto& [id, task] : tasks_) {
    if (task.owner == owner) {
      out.push_back(task);
    }
  }
  return out;
}

std::vector<int64_t> AgentTasks::WindowsOf(const std::string& owner) const {
  std::vector<int64_t> out;
  for (const auto& [id, task] : tasks_) {
    if (task.owner == owner && task.window != 0) {
      out.push_back(task.window);
    }
  }
  return out;
}

std::vector<std::string> AgentTasks::Owners() const {
  std::vector<std::string> out;
  for (const auto& [id, task] : tasks_) {
    if (std::find(out.begin(), out.end(), task.owner) == out.end()) {
      out.push_back(task.owner);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

int AgentTasks::NextNumber() const {
  int number = 1;
  for (;;) {
    const bool taken = std::any_of(
        tasks_.begin(), tasks_.end(),
        [number](const auto& entry) { return entry.second.number == number; });
    if (!taken) {
      return number;
    }
    ++number;
  }
}

}  // namespace phi_client
