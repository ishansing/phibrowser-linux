// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PIN_STORE_H_
#define CLIENT_PIN_STORE_H_

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "client/pinned_rebind.h"
#include "client/pinned_tabs.h"
#include "client/tab_backend.h"

namespace phi_client {

// Who shares a set of pinned records (Mac PinnedTabScope,
// LocalStore+PinnedTabScope.swift:9-22; the core's store::PinScope): each
// Space its own, the Spaces of one profile, or the whole app. Ordered from
// the narrowest: a change to a lower value copies, to a higher one merges.
enum class PinnedTabScope { kSpace = 0, kProfile = 1, kApp = 2 };

// What came of PinStore::ChangeScope.
enum class PinScopeChange {
  kChanged,      // The records were migrated and the scope is the new one.
  kUnchanged,    // The scope already was that one: nothing was written.
  kUnavailable,  // The store is not open (Mac storeUnavailable).
  kFailed,       // The write failed; the store is as it was before.
  // The core held the change back (ApplyPinScope answered
  // SCOPE_APPLICATION_BLOCKED, e.g. while a hidden Space still holds pins);
  // the choice was cancelled and the store is as it was before (as kFailed).
  kBlocked,
};

// A record of the current scope found by its guid (PinStore::ActivePin): the
// owner its collection is keyed by ("" for a level the scope does not keep)
// and the record as Pins gives it.
struct ActivePinRecord {
  std::string profile_id;
  std::string space_id;
  PinRecord record;
};

// Where the pinned records live: the account's local store (phi-client-core
// LocalStore, pinned rows). Which records a Browser sees is the store's
// scope rule: the caller passes the Space and its profile and never
// decides the scope. Used on the UI thread only. On the data core
// (the default) each record write, from CreatePin
// to SetLastSeen, waits for the core's answer and the re-read, so
// Pins() shows it when the call returns.
class PinStore {
 public:
  virtual ~PinStore() = default;
  // Whether the store is open. A store that is not has no records, which
  // must not be read as "every record was deleted" (marks are kept then).
  virtual bool Usable() const = 0;
  // The records of (profile, space) in display order, the records of a
  // pinned split next to each other (PinRecord::unit). Empty when the
  // store is not usable.
  virtual std::vector<PinRecord> Pins(const std::string& profile_id,
                                      const std::string& space_id) = 0;
  // Appends a record with a new guid (Mac moveNormalTabToPinned makes one,
  // BrowserState.swift:8455-8506); the same URL twice is two records. The
  // guid, "" when the store refuses.
  virtual std::string CreatePin(const std::string& profile_id,
                                const std::string& space_id,
                                const std::string& url,
                                const std::string& title) = 0;
  // Pin Split (Mac pinSplit, BrowserState+Split.swift:1252-1258): one record
  // for each of two to four `panes` in slot order, put into the grid as ONE
  // unit with `layout`, in one write: appended when `index` is empty, else
  // its first record at that row index of Pins (the core's CreatePins.index;
  // Mac sends one for the closed split that a freed pinned split leaves,
  // :1755-1759). The guids in the panes' order; none when the store refuses
  // (nothing is written then).
  struct PinPane {
    std::string url;
    std::string title;
  };
  virtual std::vector<std::string> CreatePinUnit(
      const std::string& profile_id,
      const std::string& space_id,
      const std::vector<PinPane>& panes,
      const std::string& layout,
      std::optional<size_t> index) = 0;
  // The most panes CreatePinUnit takes in one unit: asked before a Pin
  // Split changes anything (its panes leave their tab group first).
  virtual size_t MaxPinUnitPanes() const = 0;
  // Unpin Split (Mac unpinSplitPanesIntoNormalList, BrowserState.swift:
  // 9036-9038): the whole unit of the record `guid` goes in one write, every
  // pane with it. RemovePin takes this record alone and keeps the rest of
  // its unit.
  virtual bool RemovePinUnit(const std::string& guid,
                             const std::string& profile_id,
                             const std::string& space_id) = 0;
  // Reorder (Mac movePinnedTab and movePinnedSplit, BrowserState.swift:
  // 8628-8684): the whole unit of the record `guid`, its members in their
  // order, goes before the unit of the record `before`, or after the last
  // unit when `before` is "", in one write. True also when that is where it
  // is. False, and nothing written, when (profile, space) has no record
  // `guid` or no `before`, or `before` is of the same unit.
  virtual bool MovePinUnit(const std::string& guid,
                           const std::string& before,
                           const std::string& profile_id,
                           const std::string& space_id) = 0;
  virtual bool RemovePin(const std::string& guid,
                         const std::string& profile_id,
                         const std::string& space_id) = 0;
  // Convert on a pinned split (Mac updatePinnedSplitLayout,
  // BrowserState+Split.swift:1353-1360): the unit of the record `guid`, its
  // members in their order, takes `layout` ("vertical" side by side,
  // "horizontal" stacked) in one write. False, and nothing written, for a
  // record in no unit or no record.
  virtual bool SetPinUnitLayout(const std::string& guid,
                                const std::string& layout) = 0;
  // Replace Saved URL with Current.
  virtual bool UpdatePinUrl(const std::string& guid,
                            const std::string& url) = 0;
  // The editor's Save: the record's address and title in
  // one write (Mac updatePinnedTab, LocalStore+PinnedTabScope.swift:
  // 361-389). The record must be one of the current scope; an empty `url`
  // is refused.
  virtual bool UpdatePin(const std::string& guid,
                         const std::string& url,
                         const std::string& title) = 0;
  // `icon` is a storage value ("phi:<id>") or "default".
  virtual bool UpdatePinIcon(const std::string& guid,
                             const std::string& icon) = 0;
  // The record's stored favicon (Mac cachedFaviconData, Windows
  // favicon_bgra: what the tab showed when it was pinned, kept up to date
  // while the page is open). False when there is none or it is malformed.
  virtual bool Favicon(const std::string& guid, FaviconBitmap* out) = 0;
  virtual bool SetFavicon(const std::string& guid,
                          const FaviconBitmap& bitmap) = 0;
  // A click stamps the record (Mac BrowserState.swift:1426-1427).
  virtual bool SetLastSeen(const std::string& guid) = 0;

  // The scope the store has (the core's default, Profile, when the store is
  // not open: Mac SpacesSettingsView.swift:705-709).
  virtual PinnedTabScope Scope() const = 0;
  // Changes the scope and migrates the records to it in one write (Mac
  // changePinnedTabScope, LocalStore+PinnedTabScope.swift:129-199). The
  // preferred owner's collection comes first where collections merge; either
  // id may be empty.
  virtual PinScopeChange ChangeScope(PinnedTabScope scope,
                                     const std::string& preferred_profile_id,
                                     const std::string& preferred_space_id) = 0;
  // Writes every profile's id and name into the store (Mac
  // ProfileManager.swift:144-155 on every read of the list, :521-529), so
  // that a change to Profile gives each of them its set even when no Space
  // uses it. False when the store refused.
  virtual bool SaveProfileNames(
      const std::map<std::string, std::string>& names) = 0;
  // Once the framework deleted `profile_id`: its records without a Space and
  // its profile row leave the store in one write (Mac ProfileManager.swift:
  // 427-439 -> deleteProfileRowCascadeThrowing, LocalStore.swift:
  // 1418-1440). True also when it had none; false when the store is not open
  // or refused, and always for the default profile, whose rows it never
  // deletes.
  virtual bool ForgetProfile(const std::string& profile_id) = 0;
  // The records of (profile, space) as Pins gives them, each with its
  // lineage and variant: what a change of scope pairs them by
  // (PairAcrossScopeChange). Empty when the store is not usable.
  virtual std::vector<PinVariant> Variants(const std::string& profile_id,
                                           const std::string& space_id) = 0;
  // The guid of the record of (profile, space) that `guid` stands for now:
  // itself while it is one of them, else the copy of its pin a change of
  // scope made, when the store can tell which (the core's ResolveActivePin;
  // Mac activePinnedTab(resolving:), LocalStore+PinnedTabScope.swift:
  // 306-356). "" for none.
  virtual std::string ResolvePin(const std::string& guid,
                                 const std::string& profile_id,
                                 const std::string& space_id) = 0;
  // The old guid -> new guid of the records of (profile, space) that the
  // last change of scope replaced, as the store recorded the change (the
  // data core's PinIdChanges of the owner (profile, space) has under the
  // scope now); a record the change did not replace is not in it. What a
  // change of scope pairs the open tabs by (PairAfterScopeChange). nullopt
  // only for a store that keeps no such map (the old store): its records are
  // then paired by Variants. The data core answers an empty map when it could
  // not read the change's map, so that the open tabs of replaced records are
  // left unresolved.
  virtual std::optional<std::map<std::string, std::string>> ScopeIdChanges(
      const std::string& profile_id,
      const std::string& space_id) = 0;
  // The record `guid` when it is one of the current scope's collections
  // (Mac isPinnedTabInActiveScope, LocalStore+PinnedTabScope.swift:282-292;
  // a backup row a change of scope left is not), with its owner, which
  // RemovePin names. nullopt otherwise, and
  // when the store is not open.
  virtual std::optional<ActivePinRecord> ActivePin(const std::string& guid) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_PIN_STORE_H_
