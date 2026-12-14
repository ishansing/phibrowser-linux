// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auto_archive.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/store/tab_archive_store.h"
#include "client/tab_archive_state.h"

namespace phi_client {

namespace {

std::string Lower(std::string_view text) {
  std::string out(text);
  std::transform(out.begin(), out.end(), out.begin(), [](char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  });
  return out;
}

bool IsAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// The parts of a URL the two lists look at, as Foundation's URL gives them
// (scheme, host, path); `valid` is false for text with no scheme (RFC 3986:
// a letter, then letters, digits, "+", "-", ".").
struct UrlParts {
  bool valid = false;
  std::string scheme;  // Lower case.
  std::string host;    // Lower case; "" for none.
  std::string path;
};

UrlParts Parse(std::string_view url) {
  UrlParts parts;
  const size_t colon = url.find(':');
  if (colon == std::string_view::npos || colon == 0 || !IsAlpha(url[0])) {
    return parts;
  }
  for (size_t i = 1; i < colon; ++i) {
    const char c = url[i];
    if (!IsAlpha(c) && !(c >= '0' && c <= '9') && c != '+' && c != '-' &&
        c != '.') {
      return parts;
    }
  }
  parts.valid = true;
  parts.scheme = Lower(url.substr(0, colon));
  std::string_view rest = url.substr(colon + 1);
  rest = rest.substr(0, std::min(rest.find('?'), rest.find('#')));
  if (rest.substr(0, 2) == "//") {
    rest.remove_prefix(2);
    const size_t end = std::min(rest.find('/'), rest.size());
    std::string_view authority = rest.substr(0, end);
    const size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
      authority.remove_prefix(at + 1);
    }
    parts.host = Lower(authority.substr(0, authority.find(':')));
    rest.remove_prefix(end);
  }
  parts.path = std::string(rest);
  return parts;
}

// TAR:75-82: Chromium's debug URLs, quit and restart, and pages with nothing
// to restore.
bool IsDiscardedInternalHost(const std::string& host) {
  static const char* const kHosts[] = {
      "newtab",
      "conversation",
      "quit",
      "restart",
      "badcastcrash",
      "blink-oom",
      "checkcrash",
      "crash",
      "crashdump",
      "delayeduithreadhang",
      "gpuclean",
      "gpucrash",
      "gpuhang",
      "hang",
      "inducebrowsercrashforrealz",
      "inducebrowserdcheckforrealz",
      "kill",
      "memory-exhaust",
      "memory-pressure-critical",
      "memory-pressure-moderate",
      "shorthang",
      "uithreadhang",
      "v8-oom",
      "webuijserror",
  };
  return std::any_of(std::begin(kHosts), std::end(kHosts),
                     [&host](const char* entry) { return host == entry; });
}

// TAR:84-87: settings subpages that open a destructive dialog on load.
bool IsDiscardedSettingsPage(const std::string& page) {
  return page == "clearbrowserdata" || page == "resetprofilesettings" ||
         page == "triggeredresetprofilesettings";
}

// The first non-empty segment of `path` (Swift's split omits empty ones).
std::string FirstSegment(std::string_view path) {
  while (!path.empty() && path.front() == '/') {
    path.remove_prefix(1);
  }
  return std::string(path.substr(0, path.find('/')));
}

// Mac eligible's URL condition (TAC:146).
bool HasEligibleUrl(const AutoArchiveTab& tab) {
  return IsArchivableTabUrl(tab.url) || ClosesWithoutArchive(tab.url);
}

// An ordinary tab of a stored Space's Browser whose URL either list takes
// (TAC:143-150).
bool Eligible(const AutoArchiveTab& tab) {
  return !tab.bound && HasEligibleUrl(tab);
}

const AutoArchiveTab* FindTab(const AutoArchiveWindow& window, int32_t id) {
  for (const AutoArchiveTab& tab : window.tabs) {
    if (tab.id == id) {
      return &tab;
    }
  }
  return nullptr;
}

std::string KeyOf(const AutoArchiveWindow& window, const AutoArchiveTab& tab) {
  return TabArchiveActivityKey(window.profile_id, window.space_id, tab.url);
}

}  // namespace

bool IsArchivableTabUrl(const std::string& url) {
  if (ClosesWithoutArchive(url)) {
    return false;
  }
  const UrlParts parts = Parse(url);
  if (!parts.valid) {
    return false;
  }
  return (parts.scheme != "http" && parts.scheme != "https") ||
         !parts.host.empty();
}

bool ClosesWithoutArchive(const std::string& url) {
  const size_t colon = url.find(':');
  if (colon == std::string::npos) {
    return false;
  }
  const std::string scheme = Lower(std::string_view(url).substr(0, colon));
  if (scheme == "about" || scheme == "blob" || scheme == "data" ||
      scheme == "javascript") {
    return true;
  }
  if (scheme != "chrome" && scheme != "phi") {
    return false;
  }
  const UrlParts parts = Parse(url);
  if (!parts.valid || parts.host.empty()) {
    return false;
  }
  if (IsDiscardedInternalHost(parts.host)) {
    return true;
  }
  return parts.host == "settings" &&
         IsDiscardedSettingsPage(Lower(FirstSegment(parts.path)));
}

AutoArchive::AutoArchive(AutoArchivePort& port, AutoArchiveSink& sink)
    : port_(port), sink_(sink) {}

AutoArchive::~AutoArchive() {
  *alive_ = false;
}

void AutoArchive::OnStoreChanged() {
  if (stopped_) {
    return;
  }
  // Mac resetActivityIfNeeded (TAC:419-424): nothing of the old account's
  // uses is written to or judged with the new one.
  ++store_generation_;
  ++flush_generation_;
  uses_.clear();
  dirty_.clear();
  preferences_.clear();
  ReadPreferences();
  ArmForPreferences();
}

void AutoArchive::OnPreferenceChanged() {
  if (stopped_) {
    return;
  }
  ReadPreferences();
  ArmForPreferences();
}

void AutoArchive::OnActiveTab(int64_t window, int32_t tab) {
  if (stopped_) {
    return;
  }
  const auto known = active_.find(window);
  const int32_t old = known == active_.end() ? 0 : known->second;
  if (known != active_.end() && old == tab) {
    return;
  }
  active_[window] = tab;
  if (!AnyOn()) {
    return;
  }
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(window);
  if (!live) {
    return;
  }
  if (old != 0) {
    NoteUse(*live, old);
  }
  if (tab != 0) {
    NoteUse(*live, tab);
  }
}

void AutoArchive::OnWindowClosed(int64_t window) {
  active_.erase(window);
}

void AutoArchive::ScanSoon(int delay_ms) {
  if (stopped_) {
    return;
  }
  // A new request replaces the pending one (TAC:110-115).
  const uint64_t generation = ++settle_generation_;
  settle_armed_ =
      PostGuarded(delay_ms, [this, generation] { OnSettleTick(generation); });
}

std::optional<int64_t> AutoArchive::DueLastActive(
    const AutoArchiveDueUnit& unit) {
  TabArchiveStore* store = port_.Store();
  if (stopped_ || port_.Quitting() || !store || unit.members.empty()) {
    return std::nullopt;
  }
  // TAC:225: the setting is read again.
  const std::optional<TabArchivePreference> preference =
      store->Preference(unit.profile_id);
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(unit.window);
  if (!preference || !live || !live->stored_space ||
      live->profile_id != unit.profile_id) {
    return std::nullopt;
  }
  const std::map<int32_t, TabArchiveTabState> rows =
      ReadTabArchiveStates(port_.TabArchiveStateJson(unit.window));
  int64_t latest = 0;
  for (const AutoArchiveDueUnit::Member& member : unit.members) {
    // TAC:226-229: still an ordinary tab of the Browser with the record's
    // URL, and not protected.
    const AutoArchiveTab* tab = FindTab(*live, member.tab);
    if (!tab || !Eligible(*tab) || tab->url != member.url ||
        IsProtected(*tab, rows)) {
      return std::nullopt;
    }
    // TAC:230-231, :445-451: the last use as kept now.
    const auto use = uses_.find(KeyOf(*live, *tab));
    if (use == uses_.end()) {
      return std::nullopt;
    }
    latest = std::max(latest, use->second.at_ms);
  }
  if (!preference->IsDue(latest, port_.WallClockMs())) {
    return std::nullopt;
  }
  return latest;
}

// Mac protected (TAC:173-182): in use, playing sound, capturing, sharing,
// in fullscreen, or driven by an agent.
bool AutoArchive::IsProtected(
    const AutoArchiveTab& tab,
    const std::map<int32_t, TabArchiveTabState>& rows) {
  const auto row = rows.find(tab.id);
  return tab.active || port_.IsDriven(tab.id) ||
         (row != rows.end() && (row->second.audible || row->second.capturing ||
                                row->second.sharing || row->second.fullscreen));
}

void AutoArchive::Stop() {
  Disarm();
  // Mac stop() cancels the pending write (TAC:97).
  ++flush_generation_;
  stopped_ = true;
}

bool AutoArchive::AnyOn() const {
  return std::any_of(
      preferences_.begin(), preferences_.end(),
      [](const auto& entry) { return entry.second.idle_minutes != 0; });
}

bool AutoArchive::ReadPreferences() {
  TabArchiveStore* store = port_.Store();
  std::optional<std::map<std::string, TabArchivePreference>> read =
      store ? store->Preferences() : std::nullopt;
  if (!read) {
    // No store for this account: nothing is on.
    if (!store) {
      preferences_.clear();
    }
    return false;
  }
  preferences_ = std::move(*read);
  return true;
}

bool AutoArchive::IsOn(const std::string& profile_id) const {
  const auto found = preferences_.find(profile_id);
  return found != preferences_.end() && found->second.idle_minutes != 0;
}

void AutoArchive::ArmForPreferences() {
  // With every profile Off no timer stays armed (Mac keeps its timer).
  if (!AnyOn()) {
    Disarm();
    return;
  }
  ScanSoon();
  if (!periodic_armed_) {
    ArmPeriodic();
  }
}

void AutoArchive::ArmPeriodic() {
  const uint64_t generation = ++periodic_generation_;
  periodic_due_ms_ = port_.MonotonicMs() + kScanIntervalMs;
  periodic_armed_ = PostGuarded(
      kScanIntervalMs, [this, generation] { OnPeriodicTick(generation); });
}

void AutoArchive::Disarm() {
  ++periodic_generation_;
  ++settle_generation_;
  periodic_armed_ = false;
  settle_armed_ = false;
}

void AutoArchive::OnPeriodicTick(uint64_t generation) {
  if (stopped_ || generation != periodic_generation_) {
    return;
  }
  const int64_t late = port_.MonotonicMs() - periodic_due_ms_;
  if (late > kLateTickMs) {
    // The machine slept through the tick: as after a wake, the scan comes
    // 30 s later (TAC:86-88), once the restored session has settled.
    ArmPeriodic();
    ScanSoon();
    return;
  }
  // This tick is spent; the next is posted only if the scan leaves some
  // profile on (one that finds every profile Off posts none).
  periodic_armed_ = false;
  Scan();
  if (!stopped_ && !periodic_armed_ && AnyOn()) {
    ArmPeriodic();
  }
}

void AutoArchive::OnSettleTick(uint64_t generation) {
  if (stopped_ || generation != settle_generation_) {
    return;
  }
  settle_armed_ = false;
  Scan();
}

void AutoArchive::Scan() {
  // TAC:281: no scan inside a scan; none while quitting or without a store.
  if (stopped_ || scanning_ || port_.Quitting()) {
    return;
  }
  TabArchiveStore* store = port_.Store();
  if (!store) {
    return;
  }
  scanning_ = true;
  ScanStore(*store);
  scanning_ = false;
}

void AutoArchive::ScanStore(TabArchiveStore& store) {
  if (!ReadPreferences()) {
    return;
  }
  if (!AnyOn()) {
    Disarm();
    return;
  }
  const uint64_t store_generation = store_generation_;
  const int64_t now = port_.WallClockMs();

  // The units of the ordinary tabs of live Browsers of profiles that are on
  // (TAC:294-310).
  struct Unit {
    const AutoArchiveWindow* window = nullptr;
    std::vector<const AutoArchiveTab*> members;
    bool archivable = true;
  };
  const std::vector<AutoArchiveWindow> windows = port_.LiveWindows();
  std::vector<Unit> units;
  for (const AutoArchiveWindow& window : windows) {
    if (!window.stored_space || !IsOn(window.profile_id)) {
      continue;
    }
    std::set<int32_t> visited;
    for (const AutoArchiveTab& tab : window.tabs) {
      if (visited.count(tab.id) || !Eligible(tab)) {
        continue;
      }
      std::vector<int32_t> panes = {tab.id};
      for (const AutoArchiveSplit& split : window.splits) {
        if (std::find(split.tabs.begin(), split.tabs.end(), tab.id) !=
            split.tabs.end()) {
          panes = split.tabs;
          break;
        }
      }
      Unit unit;
      unit.window = &window;
      for (int32_t pane : panes) {
        visited.insert(pane);
        const AutoArchiveTab* member = FindTab(window, pane);
        if (member && Eligible(*member)) {
          unit.members.push_back(member);
        } else {
          // A pane that is bound, on neither list, or not in the strip yet
          // keeps the whole split (TAC:300-310).
          unit.archivable = false;
        }
      }
      units.push_back(std::move(unit));
    }
  }

  // The last use of every member (TAC:311-333).
  std::set<std::string> unread;
  for (const Unit& unit : units) {
    for (const AutoArchiveTab* member : unit.members) {
      const std::string key = KeyOf(*unit.window, *member);
      if (!uses_.count(key)) {
        unread.insert(key);
      }
    }
  }
  const std::map<std::string, int64_t> saved = store.Activity(unread);
  std::map<int64_t, std::map<int32_t, TabArchiveTabState>> states;
  std::set<int32_t> protected_tabs;
  for (const Unit& unit : units) {
    const AutoArchiveWindow& window = *unit.window;
    if (!states.count(window.window)) {
      states[window.window] =
          ReadTabArchiveStates(port_.TabArchiveStateJson(window.window));
    }
    const std::map<int32_t, TabArchiveTabState>& rows = states[window.window];
    for (const AutoArchiveTab* member : unit.members) {
      const auto row = rows.find(member->id);
      // A tab with no row left the window after it was listed: it counts as
      // used now, like a tab whose time is unknown.
      const bool is_protected = IsProtected(*member, rows);
      if (is_protected) {
        protected_tabs.insert(member->id);
      }
      const std::string key = KeyOf(window, *member);
      const auto in_memory = uses_.find(key);
      const auto stored = saved.find(key);
      const int64_t previous = in_memory != uses_.end()
                                   ? in_memory->second.at_ms
                               : stored != saved.end() ? stored->second
                                                       : now;
      int64_t last_use = now;
      if (!is_protected && row != rows.end() && row->second.elapsed_ms >= 0) {
        last_use = std::max(previous, now - row->second.elapsed_ms);
      }
      // Never later than now: a clock set back keeps no use in the future.
      SetUse(key, window.profile_id, std::min(now, last_use));
    }
  }

  // Every use is collected before any unit is judged: an active duplicate
  // URL keeps every tab of its key (TAC:351-352).
  for (const Unit& unit : units) {
    if (!unit.archivable || unit.members.empty() ||
        std::any_of(unit.members.begin(), unit.members.end(),
                    [&protected_tabs](const AutoArchiveTab* member) {
                      return protected_tabs.count(member->id) > 0;
                    })) {
      continue;
    }
    const AutoArchiveWindow& window = *unit.window;
    // Every member's use was set above; the setting was read at the start
    // (a sink that changes it re-reads preferences_ between units).
    int64_t latest = 0;
    for (const AutoArchiveTab* member : unit.members) {
      latest = std::max(latest, uses_.at(KeyOf(window, *member)).at_ms);
    }
    const auto preference = preferences_.find(window.profile_id);
    if (preference == preferences_.end() ||
        !preference->second.IsDue(latest, now)) {
      continue;
    }
    AutoArchiveDueUnit due;
    due.window = window.window;
    due.profile_id = window.profile_id;
    due.space_id = window.space_id;
    due.last_active_at_ms = latest;
    for (const AutoArchiveTab* member : unit.members) {
      due.members.push_back(
          {member->id, member->url, ClosesWithoutArchive(member->url)});
    }
    sink_.OnDue(due);
    // The sink may have stopped this object or changed the account.
    if (stopped_ || store_generation_ != store_generation) {
      return;
    }
  }
  sink_.OnScanEnd();
  if (stopped_ || store_generation_ != store_generation) {
    return;
  }
  Flush();
  store.PruneActivity(now - kActivityRetentionMs);
}

void AutoArchive::NoteUse(const AutoArchiveWindow& window, int32_t tab) {
  // Mac noteUse (TAC:117-130): an eligible tab of a profile that is on.
  if (!window.stored_space || !IsOn(window.profile_id) || port_.Quitting() ||
      !port_.Store()) {
    return;
  }
  const AutoArchiveTab* item = FindTab(window, tab);
  if (!item || !Eligible(*item)) {
    return;
  }
  SetUse(KeyOf(window, *item), window.profile_id, port_.WallClockMs());
  PostFlush();
}

void AutoArchive::SetUse(const std::string& key,
                         const std::string& profile_id,
                         int64_t at_ms) {
  const auto known = uses_.find(key);
  if (known != uses_.end() && known->second.at_ms == at_ms) {
    return;
  }
  uses_[key] = Use{profile_id, at_ms};
  dirty_.insert(key);
}

void AutoArchive::PostFlush() {
  // T3: one write a second after the last use of a burst (TAC:123-129).
  const uint64_t generation = ++flush_generation_;
  const uint64_t store_generation = store_generation_;
  PostGuarded(kUseFlushDelayMs, [this, generation, store_generation] {
    if (generation == flush_generation_ &&
        store_generation == store_generation_) {
      Flush();
    }
  });
}

bool AutoArchive::PostGuarded(int delay_ms, std::function<void()> task) {
  return port_.PostDelayed(
      delay_ms, [alive = std::weak_ptr<bool>(alive_), task = std::move(task)] {
        const std::shared_ptr<bool> live = alive.lock();
        if (live && *live) {
          task();
        }
      });
}

void AutoArchive::Flush() {
  if (stopped_ || port_.Quitting() || dirty_.empty()) {
    return;
  }
  TabArchiveStore* store = port_.Store();
  if (!store) {
    return;
  }
  std::map<std::string, std::pair<std::string, int64_t>> updates;
  for (const std::string& key : dirty_) {
    const Use& use = uses_.at(key);
    updates[key] = {use.profile_id, use.at_ms};
  }
  if (store->UpsertActivity(updates)) {
    dirty_.clear();
  } else {
    port_.Log("auto archive: the tabs' last use could not be saved");
  }
}

}  // namespace phi_client
