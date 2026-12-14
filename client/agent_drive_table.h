// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_DRIVE_TABLE_H_
#define CLIENT_AGENT_DRIVE_TABLE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace phi_client {

// What the drive table needs of the framework and the process
// (ClientDelegate; a test's fake). UI thread.
class AgentDriveTablePort {
 public:
  virtual ~AgentDriveTablePort() = default;
  // PhiFramework::SetUserReclaimedTabs (phi_framework_api.h:1223-1230): the
  // whole set, replacing the last one; empty clears it.
  virtual void SetUserReclaimedTabs(const std::vector<int32_t>& tabs) = 0;
  // Runs `task` on the UI thread after at least `delay_ms`; it cannot be
  // taken back and may never run when the process ends. False when there is
  // nothing to post it to (the task is dropped).
  virtual bool PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // A monotonic clock in milliseconds that also counts the time the machine
  // slept (CLOCK_BOOTTIME; Windows' GetTickCount64): a changed wall clock
  // moves nothing, and a suspend counts as time that passed.
  virtual int64_t NowMs() = 0;
  // A line for the client's log.
  virtual void Log(const std::string& line) = 0;
};

// Which tab in the USER's own Spaces an agent is driving, and which of them
// the user took back: Mac's AgentUserSpaceDriveRegistry (REG below,
// phibrowser-mac Sources/States/AgentSpace/AgentUserSpaceDriveRegistry.swift
// at f616b194), which Windows ports as PhiAgentDriveRegistry. Nothing is
// drawn here: the mask and the pill read the answers.
//
// Fed by the framework's three reports (phi_framework_api.h:508-534):
//   drove     arms a hold on the tab, or refreshes it; a session that names
//             another tab than it held has MOVED (one session, one tab).
//   observed  never arms; it only refreshes the holds already on the tab.
//   stopped   drops the session's hold.
// The user's take-back is per TAB and holds against every driver; the set
// is pushed to the framework, which then refuses drive commands on it.
//
// Time limits (REG:65, :70, :71): a hold not refreshed for
// more than 30 s goes; a take-back lasts 30 min and then goes with the holds
// it kept; both are checked every 2 s, and only while there is a hold or a
// take-back (REG:344-361). Mac's 10 s wait for a tab the app opened is not
// needed: the framework reports such a tab synchronously under
// SetAgentDriveContext (phi_framework_api.h:1796-1806).
//
// A tab that went away (closed, its window closed, its Space deleted) drops
// its holds and take-back (REG:221-229). Linux sees that only in window
// snapshots, so it is settled at the next check, when every snapshot of
// the change has come (a tab moving between windows is listed by neither for
// a moment).
//
// UI thread only (the framework's reports come on it,
// phi_framework_impl.cc:638). The port is called synchronously from the
// calls above, and from the posted check.
class AgentDriveTable {
 public:
  static constexpr int64_t kIdleTimeoutMs = int64_t{30} * 1000;
  static constexpr int64_t kReclaimGraceMs = int64_t{30} * 60 * 1000;
  static constexpr int kSweepIntervalMs = 2000;

  // `port` outlives the table.
  explicit AgentDriveTable(AgentDriveTablePort& port);
  ~AgentDriveTable();
  AgentDriveTable(const AgentDriveTable&) = delete;
  AgentDriveTable& operator=(const AgentDriveTable&) = delete;

  // Called with a tab whenever one of IsDriven, HasHold, IsReclaimed or
  // IsReclaimedWithDriver changes for it (not for a take-back that ran out
  // by the clock: that one at the check that ends it). It must not call
  // back into the table.
  void SetOnChanged(std::function<void(int32_t tab)> on_changed);

  // The framework's reports (PhiFrameworkDelegate::OnAgent*UserSpaceTab).
  void OnDrove(int64_t tab, int64_t window, int64_t session);
  void OnObserved(int64_t tab, int64_t window, int64_t session);
  void OnStopped(int64_t tab, int64_t session);

  // What the windows hold now: a window's tabs from its snapshot
  // (OnWindowChanged), and a window that closed (OnBrowserWindowClosing).
  void OnWindowTabs(int64_t window, const std::vector<int32_t>& tabs);
  void OnWindowClosed(int64_t window);

  // The user's buttons on the pill (REG:257-305).
  void TakeControl(int32_t tab);
  void HandBack(int32_t tab);
  void Finish(int32_t tab);

  // An agent drives the tab now: the mask's condition (REG:242-244).
  bool IsDriven(int32_t tab) const;
  // A hold on the tab, driving or taken back: the pill's (REG:235-238).
  bool HasHold(int32_t tab) const;
  // The user took the tab back and the take-back has not run out
  // (REG:307-310).
  bool IsReclaimed(int32_t tab) const;
  // Taken back with a driver still holding it: "Hand back" and "Finish"
  // (REG:248-250).
  bool IsReclaimedWithDriver(int32_t tab) const;

 private:
  struct Hold {
    int32_t tab = 0;
    int64_t last_seen = 0;
    bool reclaimed = false;
  };
  // Where a tracked tab was last seen (rule 21).
  struct Place {
    int64_t window = 0;
    // A snapshot listed the tab in `window`.
    bool listed = false;
    // `window` closed since.
    bool window_closed = false;
  };
  struct State {
    bool driven = false;
    bool held = false;
    bool reclaimed = false;
    bool reclaimed_with_driver = false;
    bool operator==(const State&) const = default;
  };

  State StateOf(int32_t tab) const;
  // Runs `change`, then tells OnChanged about each of `tabs` whose state it
  // changed. OnChanged must not call back into the table.
  void ChangeAndNotify(const std::vector<int32_t>& tabs,
                       const std::function<void()>& change);
  // Drops the holds on `tab`; with `only_reclaimed`, those the user took.
  void EraseHolds(int32_t tab, bool only_reclaimed);
  void Locate(int32_t tab, int64_t window);
  void ForgetUntracked();
  void PushReclaimed();
  bool NeedsSweep() const;
  void ArmSweep();
  void StopSweepIfIdle();
  void Sweep();

  AgentDriveTablePort& port_;
  std::function<void(int32_t)> on_changed_;
  std::map<int64_t, Hold> holds_;                 // By session.
  std::map<int32_t, int64_t> reclaimed_;          // Tab -> when it was taken.
  std::map<int64_t, std::set<int32_t>> windows_;  // Last snapshot's tabs.
  std::map<int32_t, Place> places_;               // Tracked tabs only.
  bool sweep_armed_ = false;
  uint64_t sweep_generation_ = 0;
  // False once the table is gone: a posted check does nothing then.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_DRIVE_TABLE_H_
