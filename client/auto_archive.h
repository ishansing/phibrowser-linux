// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTO_ARCHIVE_H_
#define CLIENT_AUTO_ARCHIVE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "client/store/tab_archive_store.h"
#include "client/tab_archive_state.h"

namespace phi_client {

// Mac TabArchiveRecord.isArchivableURL (TabArchiveRecord.swift:56-60): a URL
// whose tab Auto Archive keeps a record of when it closes it.
bool IsArchivableTabUrl(const std::string& url);
// Mac TabArchiveRecord.closesWithoutArchive (:62-87): a URL whose idle tab
// closes without a record (nothing to restore, or a reopen has effects).
bool ClosesWithoutArchive(const std::string& url);

// One tab of a live Browser, as Auto Archive judges it.
struct AutoArchiveTab {
  int32_t id = 0;
  std::string url;  // The committed address (TabItem::url).
  std::string title;
  // Bound to a pinned record or a bookmark: the tab carries a tag, or it is
  // a pane of a split bound to a split bookmark in its Browser. Such a tab is
  // not an ordinary tab (Mac agentTabInventory kind "pinned" / "bookmark",
  // BrowserState.swift:1310-1336).
  bool bound = false;
  bool active = false;
};

// One split view of a live Browser (TabSplit and its fractions).
struct AutoArchiveSplit {
  std::string id;
  bool horizontal = false;        // Stacked panes (Mac SplitLayout.horizontal).
  std::vector<int32_t> tabs;      // Slot order, two to four.
  std::vector<double> fractions;  // Each pane's share, slot order.
  bool operator==(const AutoArchiveSplit&) const = default;
};

// One live Browser (a Space's instance that exists; a sleeping Space has
// none and is not woken).
struct AutoArchiveWindow {
  int64_t window = 0;
  std::string profile_id;
  std::string space_id;
  // The stored Space's name ("" for no stored Space).
  std::string space_name;
  // A Browser of a stored Space: not an Incognito window or Space, not an
  // agent Space (Mac eligible, TabArchiveCoordinator.swift:145).
  bool stored_space = false;
  std::vector<AutoArchiveTab> tabs;  // Strip order.
  std::vector<AutoArchiveSplit> splits;
  // Its Phi window shows it now, and that Phi window is the active one.
  bool presented = false;
  bool in_front = false;
};

// A unit the scan found due: one tab, or a whole split (Mac unit,
// TabArchiveCoordinator.swift:168-171).
struct AutoArchiveDueUnit {
  struct Member {
    int32_t tab = 0;
    std::string url;
    bool closes_without_archive = false;
  };
  int64_t window = 0;
  std::string profile_id;
  std::string space_id;
  std::vector<Member> members;  // Slot order for a split.
  // The latest last use of the members (ms since 1970).
  int64_t last_active_at_ms = 0;
};

// What Auto Archive needs of the framework and the process (ClientDelegate;
// a test's fake). UI thread.
class AutoArchivePort {
 public:
  virtual ~AutoArchivePort() = default;
  // Runs `task` on the UI thread after at least `delay_ms`; it cannot be
  // taken back and may never run when the process ends. False when there is
  // nothing to post it to.
  virtual bool PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // A monotonic clock in ms that counts the time the machine slept
  // (CLOCK_BOOTTIME): what the timers are measured with.
  virtual int64_t MonotonicMs() = 0;
  // The wall clock in ms since 1970: what is stored.
  virtual int64_t WallClockMs() = 0;
  // The data account's archive store, null when there is none or it is not
  // open.
  virtual TabArchiveStore* Store() = 0;
  // Every live Browser, and one of them (nullopt when it is not live).
  virtual std::vector<AutoArchiveWindow> LiveWindows() = 0;
  virtual std::optional<AutoArchiveWindow> LiveWindow(int64_t window) = 0;
  // PhiFramework::TabArchiveStateJson(window) ("[]" for an unknown window).
  virtual std::string TabArchiveStateJson(int64_t window) = 0;
  // An agent drives the tab (AgentDriveTable::IsDriven).
  virtual bool IsDriven(int32_t tab) = 0;
  // The quit has started (LinuxShellController's quitting): nothing is
  // scanned or written meanwhile (Mac stop(), AppController.swift:1319).
  virtual bool Quitting() = 0;
  virtual void Log(const std::string& line) = 0;
};

// Where the units that are due go (AutoArchiver archives them). A unit is
// handed over once per scan that finds it due; the
// sink may close tabs, and it may ask for a scan (ScanSoon) from inside.
class AutoArchiveSink {
 public:
  virtual ~AutoArchiveSink() = default;
  virtual void OnDue(const AutoArchiveDueUnit& unit) = 0;
  // The scan handed over every unit it found due (not called when the sink
  // stopped the module or changed the account).
  virtual void OnScanEnd() {}
};

// Auto Archive's scan, schedule and record of last use (Mac
// TabArchiveCoordinator.swift, TAC below, and TabArchiveRecord.swift,
// TAR below, at 280b18cf). For the
// profiles whose "Archive tabs after" is not Off it keeps the last use of
// the ordinary tabs of live Browsers in the store, by profile, Space and URL
// (TAC:311-333, :117-130), and hands every unit that is due to the sink.
//
// Timers (all of them through the port's PostDelayed, which
// cannot be taken back, so each kind keeps a generation and a stale task
// does nothing):
//   T1 the periodic scan, every 300 s (TAC:102-109; TabArchiveRecord.swift:
//      117-123), armed only while some profile is on;
//   T2 one scan 30 s after the start, a setting change or a wake; a new
//      request replaces the pending one (TAC:110-115);
//   T3 the uses are written 1 s after the last one (TAC:123-129).
// A T1 tick that comes more than a period late is taken as a wake (the
// client has no resume signal; Chromium's delayed tasks do not count a
// suspend, CLOCK_BOOTTIME does) and only asks for a T2 scan.
class AutoArchive {
 public:
  static constexpr int kScanIntervalMs = 300 * 1000;
  static constexpr int kSettleDelayMs = 30 * 1000;
  static constexpr int kUseFlushDelayMs = 1000;
  // Later than this after its time, a T1 tick is a wake.
  static constexpr int64_t kLateTickMs = kScanIntervalMs;
  // Activity older than 30 days and a day decides nothing
  // (TabArchiveRecord.swift:126-128).
  static constexpr int64_t kActivityRetentionMs =
      int64_t{43200 + 1440} * 60 * 1000;

  // Both outlive this object.
  AutoArchive(AutoArchivePort& port, AutoArchiveSink& sink);
  ~AutoArchive();
  AutoArchive(const AutoArchive&) = delete;
  AutoArchive& operator=(const AutoArchive&) = delete;

  // The data account's store was opened, closed or changed (also the first
  // time): what was kept of the old one goes, unwritten; with some profile
  // on, a T2 scan and T1; with none, no timer.
  void OnStoreChanged();
  // A profile's "Archive tabs after" changed (TAC:61-70).
  void OnPreferenceChanged();
  // The active tab of `window` is now `tab` (0: none). A change notes a use
  // of the tab that was active and of the new one (Mac focusingTab,
  // BrowserState.swift:317-330).
  void OnActiveTab(int64_t window, int32_t tab);
  void OnWindowClosed(int64_t window);
  // A T2 scan (for the sink, Mac scheduleCheck(after:)); a new request
  // replaces the pending one. `delay_ms` 0 is Mac's scheduleCheck(after: 0).
  void ScanSoon(int delay_ms = kSettleDelayMs);
  // The re-check after the draft was saved (Mac startArchive, TAC:225-231):
  // the unit's latest last use when, with the profile's setting read again,
  // every member is still in its Browser with the unit's URL, still an
  // ordinary tab, not protected, and the unit is still due; nullopt
  // otherwise.
  std::optional<int64_t> DueLastActive(const AutoArchiveDueUnit& unit);
  // Nothing runs after this (the delegate's end).
  void Stop();

  // A timer of this object is armed (T1 or T2).
  bool armed() const { return periodic_armed_ || settle_armed_; }
  // Scans now, as a timer does.
  void ScanForTest() { Scan(); }

 private:
  struct Use {
    std::string profile_id;
    int64_t at_ms = 0;
  };
  bool AnyOn() const;
  // Reads every profile's setting; false when the store cannot answer.
  bool ReadPreferences();
  bool IsOn(const std::string& profile_id) const;
  bool IsProtected(const AutoArchiveTab& tab,
                   const std::map<int32_t, TabArchiveTabState>& rows);
  // T1, T2 and their re-arming after the preferences were read.
  void ArmForPreferences();
  void ArmPeriodic();
  void Disarm();
  void OnPeriodicTick(uint64_t generation);
  void OnSettleTick(uint64_t generation);
  void Scan();
  // The scan itself, on the store that was open when it began.
  void ScanStore(TabArchiveStore& store);
  void NoteUse(const AutoArchiveWindow& window, int32_t tab);
  void SetUse(const std::string& key,
              const std::string& profile_id,
              int64_t at_ms);
  void PostFlush();
  // PostDelayed of a task that does nothing once this object is gone.
  bool PostGuarded(int delay_ms, std::function<void()> task);
  void Flush();

  AutoArchivePort& port_;
  AutoArchiveSink& sink_;
  bool stopped_ = false;
  bool scanning_ = false;
  std::map<std::string, TabArchivePreference> preferences_;
  bool periodic_armed_ = false;
  uint64_t periodic_generation_ = 0;
  int64_t periodic_due_ms_ = 0;
  bool settle_armed_ = false;
  uint64_t settle_generation_ = 0;
  uint64_t flush_generation_ = 0;
  // Bumped by OnStoreChanged: a posted flush of an older store does nothing.
  uint64_t store_generation_ = 0;
  // Uses by activity key (Mac activity, dirtyActivityKeys).
  std::map<std::string, Use> uses_;
  std::set<std::string> dirty_;
  std::map<int64_t, int32_t> active_;
  // False once this object is gone: a posted task does nothing then.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_AUTO_ARCHIVE_H_
