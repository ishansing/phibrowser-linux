// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The fake framework and sink of Auto Archive's tests: clocks and delayed
// tasks the test drives, no sleeps.

#ifndef CLIENT_TEST_AUTO_ARCHIVE_FAKES_H_
#define CLIENT_TEST_AUTO_ARCHIVE_FAKES_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/auto_archive.h"
#include "client/auto_archiver.h"
#include "client/overlay_content.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

inline constexpr int64_t kSecond = 1000;
inline constexpr int64_t kMinute = 60 * kSecond;
inline constexpr int64_t kHour = 60 * kMinute;
// "12 hours", the shortest interval.
inline constexpr int kTwelveHours = 720;
// An arbitrary wall clock start (2026-12-07).
inline constexpr int64_t kWallStart = int64_t{1796600000} * 1000;

// What the framework says of a tab in TabArchiveStateJson.
struct AutoArchiveFakeTabState {
  // The tab was last active at this monotonic time; nullopt: unknown (-1).
  std::optional<int64_t> active_at;
  bool audible = false;
  bool capturing = false;
  bool sharing = false;
  bool fullscreen = false;
};

class AutoArchiveFakePort : public AutoArchiverPort {
 public:
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    ++posted;
    if (!post_ok) {
      return false;
    }
    tasks.push_back({task_clock() + delay_ms, seq++, std::move(task)});
    return true;
  }
  int64_t MonotonicMs() override { return mono; }
  int64_t WallClockMs() override { return wall; }
  TabArchiveStore* Store() override { return store; }
  std::vector<AutoArchiveWindow> LiveWindows() override {
    ++live_reads;
    std::vector<AutoArchiveWindow> out;
    out.reserve(windows.size());
    for (const auto& [id, window] : windows) {
      out.push_back(window);
    }
    return out;
  }
  std::optional<AutoArchiveWindow> LiveWindow(int64_t window) override {
    const auto it = windows.find(window);
    if (it == windows.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  std::string TabArchiveStateJson(int64_t window) override {
    if (on_state_read) {
      on_state_read(window);
    }
    if (!windows.count(window)) {
      return "[]";
    }
    std::string json = "[";
    for (const AutoArchiveTab& tab : windows[window].tabs) {
      const auto state = states.find(tab.id);
      if (state == states.end()) {
        continue;
      }
      const AutoArchiveFakeTabState& s = state->second;
      const int64_t elapsed = s.active_at ? mono - *s.active_at : -1;
      if (json.size() > 1) {
        json += ",";
      }
      json += "{\"id\":" + std::to_string(tab.id) +
              ",\"lastActiveElapsedMs\":" + std::to_string(elapsed) +
              ",\"audible\":" + (s.audible ? "true" : "false") +
              ",\"capturing\":" + (s.capturing ? "true" : "false") +
              ",\"sharing\":" + (s.sharing ? "true" : "false") +
              ",\"fullscreen\":" + (s.fullscreen ? "true" : "false") + "}";
    }
    return json + "]";
  }
  bool IsDriven(int32_t tab) override { return driven.count(tab) > 0; }
  bool Quitting() override { return quitting; }
  void Log(const std::string& line) override { logs.push_back(line); }
  bool CloseTab(int64_t window, int32_t tab) override {
    closes.push_back({window, tab});
    if (on_close) {
      on_close(window, tab);
    }
    return close_ok;
  }
  std::string NewRecordId() override {
    return "record-" + std::to_string(++record_ids);
  }
  int64_t ShellOf(int64_t window) override {
    const auto it = shells.find(window);
    return it == shells.end() ? 0 : it->second;
  }
  uint32_t ShowNotice(int64_t shell,
                      const NoticeSpec& notice,
                      OverlayCallback callback) override {
    if (!notice_ok) {
      return 0;
    }
    notices.push_back({shell, notice.text, notice.timeout_ms, ++notice_ids,
                       notice.action, std::move(callback)});
    return notice_ids;
  }
  int32_t OpenTab(int64_t window, const std::string& url) override {
    opened_tabs.emplace_back(window, url);
    return ++last_tab_id;
  }
  std::vector<std::pair<int64_t, std::string>> opened_tabs;
  void CloseNotice(int64_t shell, uint32_t id) override {
    closed_notices.emplace_back(shell, id);
  }
  void ClosingArchivesChanged() override { ++closing_changes; }
  // The repair's calls act on `windows` as the framework does on its strip,
  // at once; with `hold_open` / `hold_split` set, the change waits in
  // `held` (a framework that is late) until Release().
  int32_t OpenBackgroundTab(int64_t window,
                            const std::string& url,
                            const std::string& title,
                            int32_t after_tab) override {
    opens.push_back({window, url, after_tab});
    if (!open_ok || !windows.count(window)) {
      return 0;
    }
    const int32_t id = ++last_tab_id;
    Apply(hold_open, [this, window, id, url, title, after_tab] {
      if (!windows.count(window)) {
        return;
      }
      std::vector<AutoArchiveTab>& tabs = windows[window].tabs;
      AutoArchiveTab tab;
      tab.id = id;
      tab.url = url;
      tab.title = title;
      auto at = tabs.begin();
      if (after_tab != 0) {
        at = std::find_if(
            tabs.begin(), tabs.end(),
            [after_tab](const AutoArchiveTab& t) { return t.id == after_tab; });
        at = at == tabs.end() ? tabs.end() : at + 1;
      }
      tabs.insert(at, tab);
    });
    return id;
  }
  std::string CreateSplit(int64_t window,
                          int32_t primary,
                          int32_t secondary,
                          bool horizontal) override {
    creates.push_back({window, primary, secondary, horizontal});
    if (!split_ok || !windows.count(window) || !HasTab(window, primary) ||
        !HasTab(window, secondary) || SplitIndexOf(window, primary) >= 0 ||
        SplitIndexOf(window, secondary) >= 0) {
      return "";
    }
    const std::string id = "split-new-" + std::to_string(++split_ids);
    // The framework activates the primary, then pairs in strip order.
    for (AutoArchiveTab& tab : windows[window].tabs) {
      tab.active = tab.id == primary;
    }
    Apply(hold_split, [this, window, id, primary, secondary, horizontal] {
      AutoArchiveSplit split;
      split.id = id;
      split.horizontal = horizontal;
      split.tabs = StripIndex(window, primary) < StripIndex(window, secondary)
                       ? std::vector<int32_t>{primary, secondary}
                       : std::vector<int32_t>{secondary, primary};
      split.fractions = {0.5, 0.5};
      windows[window].splits.push_back(split);
    });
    return id;
  }
  bool AddTabToSplit(int64_t window,
                     const std::string& split,
                     int32_t tab,
                     int slot) override {
    joins.push_back({window, split, tab, slot});
    if (!join_ok || !windows.count(window) || !HasTab(window, tab) ||
        SplitIndexOf(window, tab) >= 0) {
      return false;
    }
    AutoArchiveSplit* target = nullptr;
    for (AutoArchiveSplit& s : windows[window].splits) {
      if (s.id == split) {
        target = &s;
      }
    }
    if (!target || target->tabs.size() >= 4) {
      return false;
    }
    Apply(hold_split, [this, window, split, tab, slot] {
      for (AutoArchiveSplit& s : windows[window].splits) {
        if (s.id == split) {
          const size_t at =
              std::min(static_cast<size_t>(std::max(slot, 0)), s.tabs.size());
          s.tabs.insert(s.tabs.begin() + static_cast<ptrdiff_t>(at), tab);
          s.fractions.assign(s.tabs.size(),
                             1.0 / static_cast<double>(s.tabs.size()));
        }
      }
    });
    return true;
  }
  bool SetSplitFractions(int64_t window,
                         const std::string& split,
                         const std::vector<double>& fractions) override {
    fraction_calls.push_back({window, split, fractions});
    for (AutoArchiveSplit& s : windows[window].splits) {
      if (s.id == split && s.tabs.size() == fractions.size()) {
        s.fractions = fractions;
        return true;
      }
    }
    return false;
  }
  bool ActivateTab(int64_t window, int32_t tab) override {
    activations.emplace_back(window, tab);
    if (!HasTab(window, tab)) {
      return false;
    }
    for (AutoArchiveTab& t : windows[window].tabs) {
      t.active = t.id == tab;
    }
    return true;
  }

  int32_t TabDialogState(int64_t window, int32_t tab) override {
    ++dialog_reads;
    const auto it = dialogs.find({window, tab});
    return it == dialogs.end() ? phi_framework::kTabDialogNone : it->second;
  }

  // Runs the changes held back.
  void Release() {
    std::vector<std::function<void()>> run = std::move(held);
    held.clear();
    for (std::function<void()>& change : run) {
      change();
    }
  }
  bool HasTab(int64_t window, int32_t tab) const {
    return StripIndex(window, tab) >= 0;
  }
  // The split `tab` is a pane of in `window`, -1 for none.
  int SplitIndexOf(int64_t window, int32_t tab) const {
    const auto it = windows.find(window);
    if (it == windows.end()) {
      return -1;
    }
    for (size_t i = 0; i < it->second.splits.size(); ++i) {
      const std::vector<int32_t>& panes = it->second.splits[i].tabs;
      if (std::find(panes.begin(), panes.end(), tab) != panes.end()) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  int StripIndex(int64_t window, int32_t tab) const {
    const auto it = windows.find(window);
    if (it == windows.end()) {
      return -1;
    }
    for (size_t i = 0; i < it->second.tabs.size(); ++i) {
      if (it->second.tabs[i].id == tab) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  // The clock delayed tasks run by: Chromium's, which stops while the
  // machine sleeps (CLOCK_BOOTTIME does not).
  int64_t task_clock() const { return mono - slept; }

  // Moves both clocks by `ms`, running every task that falls due on the way,
  // each at its own time.
  void RunFor(int64_t ms) {
    const int64_t to = task_clock() + ms;
    for (;;) {
      auto due = std::min_element(
          tasks.begin(), tasks.end(), [](const Task& a, const Task& b) {
            return a.at != b.at ? a.at < b.at : a.seq < b.seq;
          });
      if (due == tasks.end() || due->at > to) {
        break;
      }
      const int64_t step = due->at - task_clock();
      mono += step;
      wall += step;
      std::function<void()> run = std::move(due->task);
      tasks.erase(due);
      run();
    }
    const int64_t rest = to - task_clock();
    mono += rest;
    wall += rest;
  }
  // The machine sleeps for `ms`: the boot clock and the wall clock move,
  // the task clock does not, nothing runs.
  void Sleep(int64_t ms) {
    mono += ms;
    wall += ms;
    slept += ms;
  }

  struct Task {
    int64_t at;
    int seq;
    std::function<void()> task;
  };
  std::vector<Task> tasks;
  int seq = 0;
  int posted = 0;
  // False: nothing can be posted (no shell).
  bool post_ok = true;
  int live_reads = 0;
  int64_t mono = 5 * kHour;
  int64_t wall = kWallStart;
  int64_t slept = 0;
  TabArchiveStore* store = nullptr;
  // ClosingArchivesChanged calls.
  int closing_changes = 0;
  std::map<int64_t, AutoArchiveWindow> windows;
  std::map<int32_t, AutoArchiveFakeTabState> states;
  std::set<int32_t> driven;
  bool quitting = false;
  std::function<void(int64_t)> on_state_read;
  std::vector<std::string> logs;
  // The archiver's calls.
  struct Close {
    int64_t window;
    int32_t tab;
  };
  std::vector<Close> closes;
  bool close_ok = true;
  std::function<void(int64_t, int32_t)> on_close;
  int record_ids = 0;
  std::map<int64_t, int64_t> shells;
  struct Notice {
    int64_t shell;
    std::string text;
    int timeout_ms;
    uint32_t id;
    std::string action;
    OverlayCallback callback;
  };
  std::vector<Notice> notices;
  bool notice_ok = true;
  uint32_t notice_ids = 0;
  std::vector<std::pair<int64_t, uint32_t>> closed_notices;
  // The repair's calls.
  struct Open {
    int64_t window;
    std::string url;
    int32_t after_tab;
  };
  std::vector<Open> opens;
  bool open_ok = true;
  int32_t last_tab_id = 100;
  struct Create {
    int64_t window;
    int32_t primary;
    int32_t secondary;
    bool horizontal;
  };
  std::vector<Create> creates;
  bool split_ok = true;
  int split_ids = 0;
  struct Join {
    int64_t window;
    std::string split;
    int32_t tab;
    int slot;
  };
  std::vector<Join> joins;
  bool join_ok = true;
  struct Fractions {
    int64_t window;
    std::string split;
    std::vector<double> fractions;
  };
  std::vector<Fractions> fraction_calls;
  std::vector<std::pair<int64_t, int32_t>> activations;
  // True: a new tab (`hold_open`) or a split's change (`hold_split`) waits
  // in `held` until Release().
  bool hold_open = false;
  bool hold_split = false;
  std::vector<std::function<void()>> held;
  // The dialog each tab shows, by Browser and tab (none when absent).
  std::map<std::pair<int64_t, int32_t>, int32_t> dialogs;
  int dialog_reads = 0;

 private:
  void Apply(bool hold, std::function<void()> change) {
    if (hold) {
      held.push_back(std::move(change));
    } else {
      change();
    }
  }
};

class AutoArchiveFakeSink : public AutoArchiveSink {
 public:
  void OnDue(const AutoArchiveDueUnit& unit) override {
    units.push_back(unit);
    if (on_due) {
      on_due();
    }
  }
  // The tabs of every unit handed over, each unit's in slot order.
  std::vector<std::vector<int32_t>> Tabs() const {
    std::vector<std::vector<int32_t>> out;
    out.reserve(units.size());
    for (const AutoArchiveDueUnit& unit : units) {
      std::vector<int32_t> tabs;
      tabs.reserve(unit.members.size());
      for (const AutoArchiveDueUnit::Member& member : unit.members) {
        tabs.push_back(member.tab);
      }
      out.push_back(tabs);
    }
    std::sort(out.begin(), out.end());
    return out;
  }
  std::vector<AutoArchiveDueUnit> units;
  std::function<void()> on_due;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_AUTO_ARCHIVE_FAKES_H_
