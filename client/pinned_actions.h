// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PINNED_ACTIONS_H_
#define CLIENT_PINNED_ACTIONS_H_

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

// What the pinned grid does, for one Browser at a time: the store writes and
// the tab calls behind each gesture (Mac BrowserState.swift:1403-1434 click,
// 6511-6562 pin and unpin). A record is bound to a tab by the tab's mark
// (SetTabTag); the mark is set in a second step after the tab is opened, and
// Binding() names the tabs of that gap so the page never shows them as normal
// tabs.
class PinnedActions {
 public:
  // Both outlive this object; null store: every action does nothing.
  PinnedActions(TabBackend* backend, PinStore* store)
      : backend_(backend), store_(store) {}

  // Where a gesture happens.
  struct Where {
    int64_t instance = 0;  // The Browser.
    std::string profile_id;
    std::string space_id;
  };

  // Tabs of `instance` to hide while a bind is half done: a tab that was not
  // in the list when the bind began and carries no mark yet, and the tab
  // being pinned.
  std::set<int32_t> Binding(int64_t instance,
                            const std::vector<TabItem>& tabs) const;

  // Marks that belong to another kind of record (the bookmarks' guids)
  // are not orphans. Set once by whoever owns that record kind.
  void SetMarkClaim(MarkClaim claim) { claim_ = std::move(claim); }

  // The records and the tabs of the Browser, as the grid shows them.
  PinnedView View(const Where& where, const std::vector<TabItem>& tabs);

  // A press on a cell: switch to its tab, or open the saved URL, bind it and
  // switch. `tabs` is the Browser's current list. False when
  // the store has no such record (nothing happened). On a pinned split's
  // cell `guid` is the pane the press names, for two to four panes alike:
  // each closed record gets a bound tab; the reopened panes join the split
  // a pane is still in, each at the slot of its place in the unit, or with
  // none left all panes become one split in the grid's order with the
  // stored layout; that pane is focused. Panes all in a split are only
  // switched to.
  bool Click(const Where& where,
             const std::vector<TabItem>& tabs,
             const std::string& guid);
  // Pin: makes a record of the tab and binds the tab to it. A tab that
  // is bound already (any mark) is left alone.
  void Pin(const Where& where, const std::vector<TabItem>& tabs, int32_t tab);
  // Pin Split (Mac pinSplit, BrowserState+Split.swift:1220-1268): the two
  // to four panes of `split`, in slot order, become one unit of records
  // appended to the grid with the split's layout, in one write, and each
  // pane is marked with its record; panes in a tab group leave it first. The
  // split stays a split. Nothing changes when `split` has fewer than two or
  // more than four panes or more than the store keeps in a unit, or a pane
  // is not in `tabs` or is bound already; a mark that fails takes the unit
  // back.
  void PinSplit(const Where& where,
                const std::vector<TabItem>& tabs,
                const TabSplit& split);
  // Unpin Split on the cell of `guid`, any record of a pinned split (Mac
  // movePinnedTabOut, BrowserState.swift:8908-8970, and
  // unpinSplitPanesIntoNormalList, :8979-9047): with every pane open the
  // whole unit goes in one write, the panes lose their marks and their split
  // goes to the new-tab position whole. A pane closed (Mac :8932-8940,
  // unpinClosedPinnedSplit, BrowserState+Split.swift:387-398): the unit
  // goes in one write, the addresses open as one normal split
  // (OpenPagesAsSplit) in the grid's order with the stored layout, and then
  // the open panes close (kept when the split did not open); nothing when a
  // record has no address. A record alone: Unpin. A record whose unit is
  // not whole: nothing, and the problem sink hears it.
  void UnpinSplit(const Where& where,
                  const std::vector<TabItem>& tabs,
                  const std::string& guid);
  // Before a pane is added to the live `split` (Mac makeSplitNormalOpened,
  // BrowserState+Split.swift:1692-1717, demotePinnedSplitLeavingPlaceholder
  // :1723-1760). It applies when every pane of the split is bound to a
  // record of one whole pinned split (a mark resolved as the pinned view
  // resolves it) and every record of that unit has an address (its saved
  // one, else the live page's).
  //
  // Then a unit with the same records' addresses and titles in order and
  // the split's layout is created before the old unit's first row: its
  // closed cell (one create; a pane of the unit that is closed stays in
  // it). After that the old unit is removed (one call; the data core does
  // each in one write, the older local store row by row), so the copy has
  // the old unit's row. Last, the panes lose their marks and the split goes
  // before `top` whole (the first tab of the normal list; 0: the end of
  // the strip). Mac deletes first; creating first means a refused write
  // never loses the saved addresses.
  //
  // True when the pane may be added: the split was freed or is not a pinned
  // split. False when it is still pinned: a record without an address,
  // panes of no common unit, a pane not listed yet, or a refused write. A
  // refused create changes nothing. A refused removal of the old unit takes
  // the copy back. Each refused write is told to the problem sink.
  bool FreeSplitForNewPane(const Where& where,
                           const std::vector<TabItem>& tabs,
                           const TabSplit& split,
                           int32_t top);
  // Before a split is made with the pinned tab `tab` of `instance`, in no
  // split (Mac makeTabNormalOpened -> demotePinnedTabLeavingPlaceholder,
  // BrowserState+Split.swift:1655-1721): the tab loses its mark and goes
  // before `top` (as FreeSplitForNewPane). Its record stays in its place as a
  // closed cell of the saved address, where Mac writes a new record of that
  // address (which loses a custom icon); nothing is written.
  void FreeTabForSplit(int64_t instance, int32_t tab, int32_t top);
  // Ctrl+W on `tab` (Mac closeSplitSavedInSidebar, BrowserState+Split.swift:
  // 890-895, CommandDispatcher.swift:229-239): true when it is a pane of a
  // split bound to a record of a whole pinned split of any pane count, and
  // then every pane of its split was closed; the records stay.
  bool CloseSplitSavedInSidebar(const Where& where,
                                const std::vector<TabItem>& tabs,
                                int32_t tab);
  // Convert on the cell of `guid`, any record of a pinned split (Mac
  // convertSplitLayout and convertClosedPinnedSplitLayout,
  // Tab+Sidebar.swift:1249-1262): the unit takes `horizontal` (stacked, else
  // side by side) in the store first, in one write; a refused write changes
  // nothing else and is told to the problem sink. Then the live splits of
  // the unit in this Browser are laid out that way (FollowSplitLayouts). A
  // closed unit has only its records changed: the next press opens it so.
  // False when nothing was written (no such pinned split, refused).
  bool ConvertPinnedSplit(const Where& where,
                          const std::string& guid,
                          bool horizontal);
  // The pass over the live splits of the Browser whose panes are all bound
  // to records of one whole pinned split (Mac reconcilePinnedSplitPartners,
  // BrowserState+Split.swift:1396-1452, and handleSplitVisualsChanged
  // :653-663). The two directions are told apart by the layout each split
  // had when this object last saw or set it, not by "live and stored
  // differ":
  // - the split's layout is not the one last seen: the framework laid it
  //   out anew (the agent channel, say), so the unit is written with it,
  //   once, when the records hold another;
  // - otherwise, when every bound record holds one layout and it is not the
  //   split's (another device converted the unit, or panes joined a split
  //   with no layout), the split is laid out that way and nothing is
  //   written.
  // The framework lays a split out before its call returns, so the split's
  // layout is read from a fresh snapshot each time.
  void FollowSplitLayouts(const Where& where);
  // The same as the refresh pass runs it: only when `view` has a pinned
  // split with a pane open; otherwise the layouts kept for the Browser go
  // (a split seen again later counts as first seen) and the framework is
  // not asked.
  void FollowSplitLayouts(const Where& where, const PinnedView& view);
  // A drag in the grid: the unit of the record `guid` goes before the unit
  // of `before`, "" for the end (PinStore::MovePinUnit). A refused write is
  // told to the problem sink.
  void Move(const Where& where,
            const std::string& guid,
            const std::string& before);
  // Unpin: the record goes; this Browser's tab bound to it, if
  // any, becomes a normal tab, else the saved URL opens as a normal tab.
  void Unpin(const Where& where,
             const std::vector<TabItem>& tabs,
             const std::string& guid);
  // The cell's page goes back to the saved URL.
  void ReturnToSaved(const Where& where,
                     const std::vector<TabItem>& tabs,
                     const std::string& guid);
  // Opens `url` in a new tab, binds it to the record `guid` (the mark) and
  // switches to it; `keep_loaded` is set for pinned records (marked
  // while the setting is on) and not for bookmarks. Click uses it, and so
  // do the bookmark rows: the tab of the half done bind is hidden the same
  // way.
  void OpenBound(const Where& where,
                 const std::vector<TabItem>& tabs,
                 const std::string& guid,
                 const std::string& url,
                 bool keep_loaded);
  // A row whose icon is shown from the store or the history.
  struct IconSubject {
    std::string guid;
    std::string url;  // The saved URL the icon is for.
    // The row shows a chosen icon or the open page's favicon: nothing to
    // resolve.
    bool shown_elsewhere = false;
    // Compare the stored copy with the favicon database's: the row has no tab
    // open, and its record keeps the icon of a page of one profile.
    bool refresh = false;
    uint32_t stored = 0;  // Out: the revision, 0 for none.
  };
  // The icons of `subjects` of one kind of row ("" pinned cells, "bm"
  // bookmarks), by the same rules for both. What was kept for a row of this
  // kind that is not among them any more goes.
  void ResolveIconsFor(const Where& where,
                       const std::string& kind,
                       std::vector<IconSubject>* subjects);
  // Replace Saved URL with Current.
  void ReplaceSavedUrl(const Where& where,
                       const std::vector<TabItem>& tabs,
                       const std::string& guid);
  // The editor's Save (Mac applyPinnedTabEdit,
  // Tab+Sidebar.swift:755-789). `guid` is resolved now (the scope may have
  // changed while the editor was open); `url` is what the user typed,
  // normalised by Mac's rule (NormalizeEditedUrl) and kept in the
  // framework's chrome:// form. The record gets the address and `title`, and
  // its tab in this Browser, if open, loads the saved address in place,
  // changed or not. False when nothing was written (no such record, an
  // address that is no URL, the store refused; the problem sink hears the
  // last two).
  bool Edit(const Where& where,
            const std::vector<TabItem>& tabs,
            const std::string& guid,
            const std::string& title,
            const std::string& url);
  void ChangeIcon(const std::string& guid, const std::string& icon);
  // The record's own icon as served to the page (the bitmap of the revision
  // the last View reported), null for none.
  const FaviconBitmap* IconOf(const std::string& guid) const;
  // Keeps the open page's favicon in the record (Mac setFaviconSnapshotUpdater,
  // BrowserState.swift:917-925; Windows stores the live BGRA at pin time)
  // while the page is the saved one.
  // A row open in this Browser whose page's favicon may be kept with it:
  // the cells' are made from the view, other kinds of row (bookmarks) bring
  // theirs in `more`. `kind` is as for ResolveIconsFor.
  struct LiveIcon {
    std::string guid;
    std::string kind;       // "" pinned, "bm" bookmark.
    std::string saved_url;  // The URL the record saves.
    int32_t tab = 0;        // The row's tab, 0 for none.
    uint32_t favicon = 0;   // The tab's favicon revision.
    std::string tab_url;    // The tab's current URL.
  };
  void SaveFavicons(const Where& where,
                    const PinnedView& view,
                    const std::vector<LiveIcon>& more = {});
  // The page's current favicon counts as arriving again (Replace Saved URL
  // makes the page's URL the saved one: Mac's URL observer then keeps the
  // icon the page already has, BookmarkModel.swift:194-199).
  void ForgetSeen(int64_t instance, int32_t tab);
  // The framework said a favicon it was fetching has landed
  // (OnWindowChanged, kFaviconReady): the records still without an icon ask
  // again, once each time and a few times in all.
  void OnFaviconReady();
  // The answer to TabBackend::QueryStoredFavicon, not Valid() for none (Mac
  // ProfileScopedFaviconRepository.loadFavicon, FaviconDataProvider.swift:
  // 179-193). True when a row shows another icon now: the caller sends the
  // views again.
  bool OnStoredFavicon(int64_t request, const FaviconBitmap& bitmap);
  // A Browser closed: what is kept for it goes.
  void ForgetInstance(int64_t instance);
  // How many icons (and misses) are kept: a test's window on the bounds.
  size_t KeptIcons() const { return icons_.size(); }
  // The revision of the icon IconOf serves for the record, 0 for none.
  uint32_t IconRevision(const std::string& guid) const;
  // The new-tab position (Mac newTabPositionIndex,
  // BrowserState.swift:5536-5547): what an unpinned tab or split is put
  // before. `anchor` answers, for a Browser, the tab that new tabs go
  // before (the first of the normal list while "new tabs at top" is on) and
  // 0 for the end of the strip. Not set: the end. Asked at
  // the start of each Unpin, before a record goes.
  void SetNewTabAnchor(std::function<int32_t(int64_t instance)> anchor) {
    new_tab_anchor_ = std::move(anchor);
  }
  // Where a call that failed is told (the controller logs it).
  void SetProblemSink(std::function<void(const std::string&)> sink) {
    problem_ = std::move(sink);
  }
  // Clears the marks that name no record and writes the ones the view
  // resolved to a record's copy (PinnedView::rebinds).
  void ClearOrphans(const Where& where, const PinnedView& view);
  // The record of `where` that `guid` stands for now (PinStore::ResolvePin):
  // a guid from before a change of scope gives its copy; "" for none.
  std::string Resolve(const Where& where, const std::string& guid) const;
  // Records a change of scope left without a copy (PairAcrossScopeChange):
  // a mark naming one of them is an orphan, never resolved by the view (the
  // core's lineage pass would pick a copy the whole-set pairing refused).
  void LeaveUnresolved(const std::set<std::string>& guids) {
    unresolved_.insert(guids.begin(), guids.end());
  }
  // "Keep pinned tabs loaded" (on until told otherwise): a pinned tab
  // is marked only while it is on. A change takes effect at once in every
  // Browser: off unmarks what this object marked, on marks the open pinned
  // tabs of every Browser KeepLoaded has seen (Mac Tab.swift:381-388,
  // :599-602).
  void SetKeepPinnedTabsLoaded(bool on);
  // The pass over a Browser's cells: notes its bound tabs and, while the
  // setting is on, keeps each loaded, once per tab.
  void KeepLoaded(const Where& where, const PinnedView& view);
  // The tab `open` bound to a record is a normal tab again: its mark
  // cleared, no longer kept loaded. The record is not touched: it stays in
  // its slot as a closed cell (also the Peek's Open as Split View, Mac
  // demotePinnedTabLeavingPlaceholder, BrowserState+Split.swift:1603-1649).
  void Release(int64_t instance, int32_t open);
  // Whether Replace Saved URL with Current is enabled for the cell. Mac
  // compares the page's URL with the saved one as plain text, not by the
  // origin equivalence (BrowserState+PinnedTabScope.swift:184-194).
  static bool CanReplaceSavedUrl(const PinCell& cell);

 private:
  struct Opening {
    bool watching = false;      // A tab is being opened for a cell.
    std::set<int32_t> known;    // The tabs listed when the open began.
    std::set<int32_t> pinning;  // The tabs being pinned.
  };
  const PinRecord* Find(const std::vector<PinRecord>& records,
                        const std::string& guid) const;
  // The records of the pinned split `record` is a pane of, in the grid's
  // order (PinRecord::unit); none for a pinned tab alone and when the split
  // is not whole in `records`.
  std::vector<const PinRecord*> UnitOf(const std::vector<PinRecord>& records,
                                       const PinRecord& record) const;
  // A press on a pinned split's cell (Mac openPinnedSplit and
  // tryRecreatePendingPinnedSplit, BrowserState+Split.swift:1504-1612):
  // `unit` its two to four records in the grid's order, `focus` the guid of
  // the pane the press named.
  void OpenPinnedSplit(const Where& where,
                       const std::vector<TabItem>& tabs,
                       const std::vector<PinRecord>& unit,
                       const std::string& focus);
  void Bound(int64_t instance, int32_t tab);
  // Marks `tab` while the setting is on.
  void Keep(int64_t instance, int32_t tab);
  TabBackend* const backend_;
  PinStore* const store_;
  struct Icon {
    std::string url;    // The saved URL the icon was found for.
    std::string owner;  // "profile|space" of the View that made it.
    FaviconBitmap bitmap;
    uint32_t rev = 0;    // 0: none (a miss, kept so the store is read once).
    bool asked = false;  // Asked since the last event that may bring it.
    // The favicon database was asked for this entry, or need not be: the open
    // page's icon was just kept. `request`: the answer still to come, 0 none;
    // `asked_by`: the Browser whose row it is for.
    bool database_asked = false;
    int64_t request = 0;
    int64_t asked_by = 0;
  };
  void ResolveIcons(const Where& where, PinnedView* view);
  // Whether the record's stored icon has the pixels of `revision`.
  bool IsStored(const std::string& guid, uint32_t revision) const;
  void MoveToEnd(int64_t instance, int32_t tab);
  // The tab new tabs go before, 0 for the end of the strip (SetNewTabAnchor).
  int32_t NewTabAnchor(int64_t instance) const;
  // An existing tab (a whole split with it) goes before `anchor`, or to the
  // end when `anchor` is 0.
  void PlaceAtNewTabPosition(int64_t instance, int32_t tab, int32_t anchor);
  // A tab just opened goes before `anchor`; nothing when it is 0.
  void PlaceNewTab(int64_t instance, int32_t tab, int32_t anchor);
  // A record that went with no tab open here: its saved page opens as a
  // background tab after the last of `tabs` (Unpin).
  void ReopenUnpinned(const Where& where,
                      const std::vector<TabItem>& tabs,
                      const std::string& url,
                      const std::string& title,
                      int32_t anchor);
  std::map<std::string, Icon> icons_;  // By guid.
  // The records whose icon OnStoredFavicon wrote in this run: never twice, so
  // that no store and database that disagree for good make a write each time.
  std::set<std::string> refresh_written_;
  // The tab favicon revision last looked at, by (Browser, tab).
  std::map<std::pair<int64_t, int32_t>, uint32_t> seen_;
  std::function<void(const std::string&)> problem_;
  std::function<int32_t(int64_t)> new_tab_anchor_;
  MarkClaim claim_;
  std::set<std::string> unresolved_;
  std::map<int64_t, Opening> opening_;
  bool keep_pinned_loaded_ = true;
  // The tabs bound to pinned records here, marked or not, by Browser.
  std::map<int64_t, std::set<int32_t>> bound_;
  // The ones of bound_ the framework was told to keep loaded.
  std::map<int64_t, std::set<int32_t>> kept_;
  // Where each Browser KeepLoaded has seen is.
  std::map<int64_t, Where> seen_in_;
  // The layout of each live split (true: stacked) as FollowSplitLayouts
  // last saw or set it, by Browser and split id.
  std::map<int64_t, std::map<std::string, bool>> split_layouts_;
};

}  // namespace phi_client

#endif  // CLIENT_PINNED_ACTIONS_H_
