// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTO_ARCHIVER_H_
#define CLIENT_AUTO_ARCHIVER_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "client/auto_archive.h"
#include "client/overlay_content.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

// What the archiver needs besides Auto Archive's own port (ClientDelegate;
// a test's fake). UI thread.
class AutoArchiverPort : public AutoArchivePort {
 public:
  // FrameworkTabBackend::CloseTab: Chromium's close of a user gesture that
  // is recorded for Reopen Closed Tab; asynchronous, and a page may refuse
  // it (beforeunload). False when it was not started.
  virtual bool CloseTab(int64_t window, int32_t tab) = 0;
  // A new record id (a UUID).
  virtual std::string NewRecordId() = 0;
  // The Phi window that holds the Browser `window`, 0 for none.
  virtual int64_t ShellOf(int64_t window) = 0;
  // OverlayManager::ShowNotice / CloseNotice; ShowNotice answers 0 when
  // nothing was shown.
  virtual uint32_t ShowNotice(int64_t shell,
                              const NoticeSpec& notice,
                              OverlayCallback callback) = 0;
  virtual void CloseNotice(int64_t shell, uint32_t id) = 0;
  // TabBackend::OpenTab: `url` as a new foreground tab of `window` (Mac
  // createTab); 0 when none was made.
  virtual int32_t OpenTab(int64_t window, const std::string& url) = 0;
  // The calls of the repair of a split that was only partly closed.
  // TabBackend::OpenBackgroundTab: `url` as an unloaded background tab after
  // `after_tab` (0: first), moving no focus and exempt from Space routing;
  // the new tab's id, 0 when none was made.
  virtual int32_t OpenBackgroundTab(int64_t window,
                                    const std::string& url,
                                    const std::string& title,
                                    int32_t after_tab) = 0;
  // TabBackend::CreateSplit: a split of two tabs, its panes in strip order;
  // the framework makes `primary` the active tab. The split's id, "" for
  // none.
  virtual std::string CreateSplit(int64_t window,
                                  int32_t primary,
                                  int32_t secondary,
                                  bool horizontal) = 0;
  // TabBackend::AddTabToSplit: `tab`, in no split, becomes pane `slot`.
  virtual bool AddTabToSplit(int64_t window,
                             const std::string& split,
                             int32_t tab,
                             int slot) = 0;
  // PhiFramework::UpdateSplitFractions: each pane's share, in slot order.
  virtual bool SetSplitFractions(int64_t window,
                                 const std::string& split,
                                 const std::vector<double>& fractions) = 0;
  virtual bool ActivateTab(int64_t window, int32_t tab) = 0;
  // PhiLinuxShellHost::TabDialogState (shell rule 61): the dialog `tab` of
  // the Browser `window` shows, a kTabDialog... constant; kTabDialogNone
  // also for a window or tab the framework does not know.
  virtual int32_t TabDialogState(int64_t window, int32_t tab) = 0;
  // A record left ClosingRecordIds (its close settled, with or without a
  // write): Mac posts tabArchiveChanged then (TabArchiveCoordinator.swift:
  // 218-222).
  virtual void ClosingArchivesChanged() {}
};

// Archives the units Auto Archive's scan finds due (Mac
// TabArchiveCoordinator.swift startArchive, discard and the per-profile
// toast, TAC below, at 68ff87a9). For each unit: a pending record is saved,
// the unit is checked again, its tabs are closed, and the record is
// finalized once they have left the Browser (TAC:184-278). Tabs on the
// close list are closed with no record (TAC:357-361, :396-413). After a
// scan, one notice per profile counts the tabs whose records were finalized
// (TAC:372-390).
//
// A split that was only partly closed when T4 ran out is repaired
// (TAC:255-274): each missing pane is opened again in its slot, the split is
// formed again and the draft deleted; when that fails, the tabs the repair
// opened are closed and the draft stays pending.
//
// Timers, each one deadline settled earlier by the window's changes
// (OnWindowChanged), no poll:
//   T4, 15 s, for a unit's tabs (or the close-list tabs) to leave the
//      Browser (TAC:21, :242-245, :405-407). When it runs out while a member
//      asks "Leave site?", it is started again, for as long as one asks
//      (Mac pauses it while the window shows any sheet, TAC:577-587; here
//      only a member's leave dialog counts). What is still there when it
//      runs out with none asking stays, and its draft is deleted;
//   T5, 10 s, for a reopened pane to appear in the Browser (TAC:476);
//   T6, 5 s, for the split to hold a pane in its slot or to form
//      (TAC:497, :503).
class AutoArchiver final : public AutoArchiveSink {
 public:
  static constexpr int kCloseTimeoutMs = 15 * 1000;
  static constexpr int kOpenTimeoutMs = 10 * 1000;
  static constexpr int kSplitTimeoutMs = 5 * 1000;
  // The notice's own timeout (Mac OverlayToastCenter.swift:25).
  static constexpr int kNoticeMs = 3000;

  // `port` outlives this object.
  explicit AutoArchiver(AutoArchiverPort& port);
  ~AutoArchiver() override;
  AutoArchiver(const AutoArchiver&) = delete;
  AutoArchiver& operator=(const AutoArchiver&) = delete;

  // The scan whose units this archives (for the re-check and the rescan);
  // null before it exists and after it is gone.
  void SetScanner(AutoArchive* scanner) { scanner_ = scanner; }

  void OnDue(const AutoArchiveDueUnit& unit) override;
  void OnScanEnd() override;
  // The tabs of `window` changed (after the shell took the change in).
  void OnWindowChanged(int64_t window);
  // The Browser `window` closes.
  void OnWindowClosed(int64_t window);
  // The data account's store was reopened: what is in flight is dropped
  // with nothing written (its draft stays pending in the old account's
  // file) and no notice is shown for it.
  void OnStoreChanged();
  // Nothing runs after this; a draft in flight stays pending.
  void Stop();

  // The records whose close is in flight, from the draft until the close
  // settled (Mac closingArchiveIds, TabArchiveCoordinator.swift:53, :216,
  // :220): the History page does not list them.
  std::set<std::string> ClosingRecordIds() const;

  // A tab of a unit whose close is in flight.
  bool InFlight(int32_t tab) const { return in_flight_.count(tab) > 0; }

 private:
  struct Flight {
    int64_t window = 0;
    std::vector<int32_t> tabs;  // The unit's, in slot order.
    // A close-list close (no record); `rescan` when it was part of a unit.
    bool discard = false;
    bool rescan = false;
    TabArchiveRecord record;  // The draft; no id for a close-list close.
    std::string split_id;     // The unit's split, "" for a single tab.
    uint64_t batch = 0;       // 0: counted in no notice.
    // The repair of a split that was only partly closed (TAC:255-274): the
    // panes in slot order (0: not opened yet), the tabs it opened, the split
    // it forms or grows (`split_id` is the unit's own at the draft), and
    // what it waits for: `awaited_tab` to appear, or `split` to hold `want`;
    // `wait` names the deadline of that wait (0: none).
    bool repairing = false;
    std::vector<int32_t> panes;
    std::vector<int32_t> reopened;
    std::string split;
    int32_t awaited_tab = 0;
    std::vector<int32_t> want;
    uint64_t wait = 0;
  };
  // One profile's archives of one scan (Mac batches, TAC:353, :372-390).
  struct Batch {
    std::string profile_id;
    std::set<int64_t> windows;
    int open = 0;
    int count = 0;
    bool scan_ended = false;
  };

  void Discard(const AutoArchiveDueUnit& unit);
  void Archive(const AutoArchiveDueUnit& unit);
  void Launch(Flight flight);
  // The flight's tabs left the Browser, or its Browser is gone.
  void Check(uint64_t id);
  void OnDeadline(uint64_t id);
  void WindowGone(uint64_t id);
  enum class RepairStep { kWait, kFail, kDone };
  Flight* FlightOf(uint64_t id);
  // What the repair's current wait waits for is there.
  static bool WaitIsOver(const AutoArchiveWindow& live, const Flight& flight);
  // The repair: opens the next missing pane or forms the split, until it
  // has to wait, has failed or is done.
  void Repair(uint64_t id);
  // One step of it: one framework call, or the end.
  RepairStep RepairNext(uint64_t id, const AutoArchiveWindow& live);
  // Arms the deadline of the repair's current wait.
  void Await(uint64_t id, int timeout_ms);
  void OnRepairDeadline(uint64_t id, uint64_t wait);
  // The draft stays; the tabs the repair opened are closed when `close`.
  void FailRepair(uint64_t id, bool close);
  // Closes these tabs of `window`, or each when it appears (TAC:462-468).
  void CloseReopened(int64_t window, const std::vector<int32_t>& tabs);
  void CloseOrphans(int64_t window);
  // Ends every flight with nothing written.
  void DropFlights();
  std::vector<uint64_t> FlightsIn(int64_t window) const;
  // Deletes a draft ("" for a close-list flight's none).
  void DropDraft(const std::string& record_id);
  // An archive of `batch` ended before its close (nothing archived).
  void Unopen(uint64_t batch);
  // Ends a flight; `count` panes were archived.
  void Settle(uint64_t id, int count);
  void MaybeNotify(uint64_t batch);
  void Notify(const Batch& batch);
  // The notice's button, pressed in the Phi window `shell`.
  void ViewArchive(int64_t shell, const std::string& profile_id);
  bool PostGuarded(int delay_ms, std::function<void()> task);

  AutoArchiverPort& port_;
  AutoArchive* scanner_ = nullptr;
  bool stopped_ = false;
  uint64_t next_id_ = 0;
  std::map<uint64_t, Flight> flights_;
  std::set<int32_t> in_flight_;
  std::map<uint64_t, Batch> batches_;
  // This scan's batch of each profile.
  std::map<std::string, uint64_t> scan_batches_;
  // The notice this shows in each Phi window (Mac replaces the toast at the
  // same place, OverlayToastCenter.swift:205-217).
  std::map<int64_t, uint32_t> notices_;
  // Tabs a failed repair opened that were not there yet to close, by
  // Browser: closed when they appear.
  std::map<int64_t, std::set<int32_t>> orphans_;
  // A repair step is calling the framework.
  bool repairing_now_ = false;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_AUTO_ARCHIVER_H_
