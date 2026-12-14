// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_TASKS_H_
#define CLIENT_AGENT_TASKS_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace phi_client {

// Who drives an agent task's Browser.
enum class AgentOwnership { kAgent, kUser };

// One agent task: a hidden Browser of its own that a local agent drives,
// keyed by the skill's taskId and owned by the capability of the connection
// that asked for it.
struct AgentTask {
  std::string task_id;
  // The agent capability that owns it (agent_verbs.h AgentPrincipal::
  // capability_id): only that capability lists, pings or completes it.
  std::string owner;
  // "agentspace-N", N counted up for the run (Windows phi_agent_spaces.cc
  // Create; Linux has no Space record for it).
  std::string space_id;
  // The lowest number no live task holds, taken when the task begins and
  // freed when it ends: the pip's "R1" (Mac AgentSpaceManager.swift:
  // 493-500, :704-707).
  int number = 0;
  // The Browser; 0 while it is on its way.
  int64_t window = 0;
  // As the create named it (Windows phi_verbs_lifecycle.cc:283-287), ""
  // when none; listed as given (Mac AgentSpaceRouter.swift:286). The
  // pill's "Code agent" for none is left for later.
  std::string agent_name;
  // The profile its Browser was asked for in (a basename).
  std::string profile_id;
  AgentOwnership ownership = AgentOwnership::kAgent;
  // starting | running | idle | completed | failed (Mac AgentTaskStatus).
  std::string status = "starting";
  std::string caption;
  // What agentSpace.markError said, for the pill (Mac task.status
  // .failed(message), AgentSpaceManager.swift:1388-1394).
  std::string error_message;
  bool persistent = false;
  // A persistent task completed and kept, its Browser with it, until a
  // create of the same task runs it again (Windows CompleteTask,
  // phi_agent_space_manager.cc:481-512).
  bool finished = false;
  // An error the user has not seen: set by markError, cleared when the user
  // shows the task's Space (Mac hasUnseenError, AgentSpaceManager.swift:
  // 1392, :949-952).
  bool unseen_error = false;
  // A completion the user has not seen: set when a kept task completes,
  // cleared when the user shows its Space (Mac SpacesStripView.swift:
  // 1336-1340, "a check when a completed task hasn't been visited yet").
  bool unseen_completion = false;
  // When the task expires, in the caller's milliseconds; 0: never (a
  // persistent task, or while the user holds control).
  int64_t deadline_ms = 0;
  // What agentSpace.handoff asked of the user, for its prompt (Mac
  // interruptByAgentRequest, AgentSpaceManager.swift:991-1002); "" for
  // none.
  std::string handoff_message;
  // Which handoff is pending: 0 for none, else a number that only grows
  // across all tasks, so a later handoff is told from an earlier one.
  uint64_t handoff_serial = 0;
  // The agent's last reported cursor point, in the page's CSS pixels from
  // the web area's top left (Mac cursorBySpaceId, kept while the
  // task lives and cleared when it completes, AgentSpaceManager.swift:
  // 1428, :1459); set by agentSpace.cursor, kept across ownership flips.
  std::optional<std::pair<double, double>> cursor;
};

// The corner badge of a task's pip, by Mac's precedence (SpacesStripView.
// swift:1346-1353): "error" for a failed task or an unseen error,
// "completed" for an unseen completion, "user" while the user holds
// control, "idle" between steps, "working" otherwise; "" for a completed
// task the user has seen (Linux keeps it, Mac drops its record:
// AgentSpaceManager.swift:1427-1436).
std::string AgentBadge(const AgentTask& task);

// The agent tasks: ownership, numbers and the keep-alive clock. Pure state
// and time arithmetic, the Linux twin of Windows PhiAgentSpaces
// (phi_agent_spaces.h) with Mac's rules where they differ (Mac
// AgentSpaceManager.swift): it owns no Browser and calls nothing; every
// call that reads or moves the clock is given the time. UI thread only.
class AgentTasks {
 public:
  // The three lifetimes (Mac AgentSpaceManager.swift:384-399, Windows
  // phi_agent_spaces.h:40-42), in seconds: a driving round, the grace
  // between rounds after a hand-back, the ceiling of an explicit ping.
  static constexpr int kDefaultTtlSeconds = 120;
  static constexpr int kInterRoundTtlSeconds = 30 * 60;
  static constexpr int kMaxTtlSeconds = 60 * 60;

  AgentTasks();
  ~AgentTasks();
  AgentTasks(const AgentTasks&) = delete;
  AgentTasks& operator=(const AgentTasks&) = delete;

  // A new task of `owner`, starting, with no Browser yet, expiring
  // kDefaultTtlSeconds from `now_ms` unless persistent (Mac records it
  // before its window exists, AgentSpaceManager.swift:724-743). Null when
  // `task_id` is taken, whoever owns it.
  const AgentTask* Begin(const std::string& task_id,
                         const std::string& owner,
                         const std::string& agent_name,
                         bool persistent,
                         int64_t now_ms,
                         const std::string& profile_id = std::string());
  // The task's Browser came: running. False for an unknown task.
  bool Bind(const std::string& task_id, int64_t window);
  void Remove(const std::string& task_id);

  const AgentTask* Find(const std::string& task_id) const;
  // The task when `owner` owns it; null for an unknown task and for one of
  // another owner alike (Mac AgentSpaceRouter.swift:52-57: the boundary
  // reveals nothing about another driver's tasks).
  const AgentTask* FindOwned(const std::string& owner,
                             const std::string& task_id) const;
  const AgentTask* FindByWindow(int64_t window) const;
  bool empty() const { return tasks_.empty(); }

  // A control message for the task: the deadline moves to at least
  // kDefaultTtlSeconds from now and never earlier (Mac touchKeepAlive
  // without a ttl, AgentSpaceManager.swift:409-424).
  void Touch(const std::string& task_id, int64_t now_ms);
  // agentSpace.ping: a touch, then an explicit `ttl_seconds` sets the
  // deadline in both directions, clamped to [1, kMaxTtlSeconds] (Mac
  // AgentSpaceRouter.swift:92-103). Persistent and user-held tasks keep
  // theirs.
  void Ping(const std::string& task_id,
            std::optional<double> ttl_seconds,
            int64_t now_ms);
  // Sets the deadline to exactly `seconds` from now, clamped as Ping.
  void ResetTtl(const std::string& task_id, int seconds, int64_t now_ms);
  // setState: `caption` and `state` apply independently; "running" resets
  // the deadline to kDefaultTtlSeconds, "idle" leaves it (Windows
  // phi_agent_spaces.cc SetState); a completed or failed task keeps its
  // status and deadline (Mac setRunState, AgentSpaceManager.swift:
  // 1341-1347).
  void SetState(const std::string& task_id,
                const std::string* caption,
                const std::string* state,
                int64_t now_ms);
  // markError: the task fails with `message` (Mac AgentSpaceManager.swift:
  // 1388-1394; Windows phi_verbs_lifecycle.cc:469-486).
  void MarkError(const std::string& task_id, const std::string& message);
  // A persistent task completed with keep: kept, finished, completed or
  // failed with `message`, its caption cleared, the agent's again, no
  // deadline (Windows CompleteTask, phi_agent_space_manager.cc:481-512).
  // Nothing for any other task.
  void Finish(const std::string& task_id,
              bool success,
              const std::string& message);
  // A finished task is created again: it runs, as a new record of Mac's
  // re-bind does (AgentSpaceManager.swift:860-876; Windows
  // PhiAgentSpaces::Create, phi_agent_spaces.cc:51-59).
  void Rebind(const std::string& task_id);
  // The user showed the task's Space: what was unseen is seen (Mac
  // userDidSurface, AgentSpaceManager.swift:949-952).
  void MarkSeen(const std::string& task_id);
  // Every task, by task id.
  std::vector<AgentTask> All() const;
  const std::map<std::string, AgentTask>& Tasks() const { return tasks_; }
  // agentSpace.handoff: its message, kept for the card, and a new handoff
  // number. ClearHandoff: the card's reason is over (control went back to
  // the agent).
  void SetHandoff(const std::string& task_id, const std::string& message);
  void ClearHandoff(const std::string& task_id);
  // agentSpace.cursor: the point the agent last reported.
  void SetCursor(const std::string& task_id, double x, double y);
  // Handing to the user pauses the clock; handing back re-arms it with the
  // inter-round grace (Mac AgentSpaceManager.swift:1100-1148).
  void SetOwnership(const std::string& task_id,
                    AgentOwnership ownership,
                    int64_t now_ms);

  // The tasks whose deadline has passed: agent-held, not persistent (Mac
  // sweepExpiredTasks, AgentSpaceManager.swift:468-481).
  std::vector<std::string> Expired(int64_t now_ms) const;
  // The tasks of `owner`, by task id.
  std::vector<AgentTask> TasksOf(const std::string& owner) const;
  // The Browsers of `owner`'s tasks that have one.
  std::vector<int64_t> WindowsOf(const std::string& owner) const;
  // Every owner with a task.
  std::vector<std::string> Owners() const;

 private:
  int NextNumber() const;

  std::map<std::string, AgentTask> tasks_;
  int next_ordinal_ = 1;
  uint64_t handoffs_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_TASKS_H_
