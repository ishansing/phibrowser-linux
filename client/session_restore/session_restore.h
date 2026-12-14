// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SESSION_RESTORE_SESSION_RESTORE_H_
#define CLIENT_SESSION_RESTORE_SESSION_RESTORE_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"

namespace phi_client::session_restore {

// One live Phi window as a write sees it.
struct LiveWindow {
  // The Phi window (its shell id): which saved entry it claimed.
  int64_t shell = 0;
  // Its Browsers' ids -> Spaces, Incognito Spaces left out (Mac
  // persistSlotsSnapshot, SM:5317-5323).
  std::map<int64_t, std::string> window_map;
  // The Space it shows, and the regular Space it showed last.
  std::string active_space;
  std::string last_regular_space;
  // The window's own state, as the framework reported it (RestoreEntry).
  bool maximized = false;
  bool fullscreen = false;
  // Its windowed rectangle as last reported, if it was.
  std::optional<WindowRect> rect;
};

// What one write is made of; the controller builds it from its windows.
struct LiveLayout {
  // In the controller's window order.
  std::vector<LiveWindow> windows;
  // The position in `windows` of the window used last, if any.
  std::optional<size_t> key_position;
  // A Phi window is being torn down (Mac isAnySlotTearingDown).
  bool any_window_closing = false;
  std::set<std::string> agent_spaces;
  // The stored Spaces: a parked window of a Space no longer here retires.
  std::set<std::string> live_spaces;
  std::string default_space;
  std::function<std::string(const std::string&)> profile_of_space;
};

// The record of one account for one run: what the start read (and which of
// its windows have been claimed), and the writes with their gates. The
// controller forwards to it from the birth path, a Phi window's close and a
// Space switch; everything it decides is in restore_record.h.
class SessionRestore {
 public:
  // The record read when the account's first window opens (Mac
  // loadRestoreSnapshot, SM:5650-5705): entries with no window are dropped.
  void Load(RestoreRecord record);
  // Whether the start had a record to put windows back from.
  bool has_record() const { return !record_.empty(); }
  const RestoreRecord& record() const { return record_; }
  // The entry the startup window stands for (LandingEntry).
  std::optional<size_t> landing_entry() const { return landing_; }

  // The claim of a Browser by its previous-session id (ClaimRestored with
  // that id only); the id is consumed.
  std::optional<Claim> ClaimById(int32_t restored_from);

  // The Phi window an entry's Browsers go to, 0 for none yet.
  int64_t WindowOf(size_t entry) const;
  void BindWindow(size_t entry, int64_t shell);
  void ForgetWindow(int64_t shell);

  // The saved entry `shell` claimed, if any.
  std::optional<size_t> EntryOf(int64_t shell) const;

  // The parked windows of the run: previous-session id -> Space (Mac
  // parkedGhostSpaceIdsByWindowId), from the cold start's receipts.
  const GhostMap& parked() const { return parked_; }
  // A cold-start receipt: every window id Chromium reports parked, the
  // whole registry. Replaces the park records (Mac applyParkedGhostReceipt,
  // SpaceManager.swift:2191-2236); a window the record maps to no Space is
  // put in `unmapped`. True when what is parked changed (Mac
  // coldStartReceiptWritesSnapshot): the caller writes the record then.
  bool ApplyReceipt(const std::set<int64_t>& window_ids,
                    std::vector<int64_t>* unmapped);
  // The parked window a switch of `shell` to `space` rebuilds: one of the entry
  // that window claimed (Mac parkedGhostWindowId(forSpaceId:in:),
  // SpaceManager.swift:4056-4060).
  std::optional<int64_t> GhostFor(int64_t shell,
                                  const std::string& space) const;
  // The parked windows of the entry `shell` claimed, and of `space` in any
  // entry.
  GhostMap GhostsOfWindow(int64_t shell) const;
  GhostMap GhostsOfSpace(const std::string& space) const;
  // Retires a parked window's records, the park record and the unclaimed id
  // together (Mac consumeParkedGhost, SpaceManager.swift:4084-4094), and
  // hands back what it removed for ReinstateGhost (Mac
  // reinstateParkedGhost, :4119-4124). None when nothing was parked.
  struct ConsumedGhost {
    int64_t window_id = 0;
    std::string space;
    std::optional<size_t> entry;
  };
  std::optional<ConsumedGhost> ConsumeGhost(int64_t window_id);
  void ReinstateGhost(const ConsumedGhost& ghost);

  // Writes the live layout as the record through `save` (false: not written),
  // unless a gate refuses; true when it landed. A refused or failed write stays
  // pending for the next write or Flush. Each live window folds in the
  // still-parked windows of its entry; an entry no window speaks for is written
  // for what it still has parked (Mac plannedSnapshotEntries). `retiring` are
  // parked windows left out of this write (Mac
  // persistSlotsSnapshot(retiringGhostWindowIds:)).
  bool Write(const LiveLayout& layout,
             const std::function<bool(const RestoreRecord&)>& save,
             const std::set<int64_t>& retiring = {});
  bool pending() const { return pending_; }
  // The start of a quit (Mac markTerminating, SM:4704-4716): the caller
  // flushes a pending write first, then freezes; Thaw lifts it (Mac
  // clearTerminating, SM:4727-4730) and writes nothing.
  void Freeze() { frozen_ = true; }
  void Thaw() { frozen_ = false; }
  bool frozen() const { return frozen_; }

 private:
  RestoreRecord record_;
  std::optional<size_t> landing_;
  // Saved ids not claimed yet -> their entry (Mac restoreIndexByWindowId).
  std::map<int64_t, size_t> unclaimed_;
  std::map<size_t, int64_t> windows_;
  GhostMap parked_;
  // The landing Space each entry was last written live with (Mac
  // liveActiveSpaceIdsByRestoreIndex): a parked-only entry lands there.
  std::map<size_t, std::string> live_active_;
  // The window state each entry was last written live with (maximized,
  // fullscreen): a parked-only entry keeps it (Mac SM:5427, 5473).
  std::map<size_t, std::pair<bool, bool>> live_state_;
  // The windowed rectangle each entry was last written live with.
  std::map<size_t, std::optional<WindowRect>> live_rect_;
  bool pending_ = false;
  bool frozen_ = false;
};

}  // namespace phi_client::session_restore

#endif  // CLIENT_SESSION_RESTORE_SESSION_RESTORE_H_
