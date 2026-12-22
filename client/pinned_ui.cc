// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pinned grid's part of PinnedBookmarksUi, and the pass over a window's
// tabs that makes the pinned and bookmark slices. Mac:
// BrowserState.swift:1403-1434 (click), 6511-6562 (pin, unpin),
// Tab+Sidebar.swift:99-458 (the cell's menu).

#include "client/pinned_bookmarks_ui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_actions.h"
#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/i18n.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/pinned_actions.h"
#include "client/pinned_tabs.h"
#include "client/png_encode.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/space_icon_picker_ui.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/window_spaces.h"

namespace phi_client {

namespace {

const PinCell* FindCell(const std::vector<PinCell>& cells,
                        const std::string& guid) {
  for (const PinCell& cell : cells) {
    if (cell.record.guid == guid) {
      return &cell;
    }
  }
  return nullptr;
}

}  // namespace

PinnedBookmarksUi::PinnedBookmarksUi(ShellFeatureHost& host) : host_(host) {}

void PinnedBookmarksUi::EnsureModels(SpaceSource* spaces) {
  TabBackend* tabs = host_.Tabs();
  if (pinned_ || !tabs || !spaces || !spaces->Pins()) {
    return;
  }
  pinned_ = std::make_unique<PinnedActions>(tabs, spaces->Pins());
  pinned_->SetKeepPinnedTabsLoaded(keep_pinned_loaded_);
  pinned_->SetNewTabAnchor(
      [this](int64_t browser) { return host_.NewTabAnchor(browser); });
  pinned_->SetProblemSink([](const std::string& text) {
    std::fprintf(stderr, "[PhiClient] pinned tabs: %s\n", text.c_str());
  });
  if (spaces->Bookmarks()) {
    bookmarks_ = std::make_unique<BookmarkActions>(tabs, spaces->Bookmarks(),
                                                   pinned_.get());
    bookmarks_->SetProblemSink([](const std::string& text) {
      std::fprintf(stderr, "[PhiClient] bookmarks: %s\n", text.c_str());
    });
    pinned_->SetMarkClaim([this](const std::string& mark) {
      // A store that is not open has no tree: no mark is judged by it.
      return !bookmarks_->Usable() || bookmark_marks_.count(mark) > 0;
    });
  }
}

void PinnedBookmarksUi::SetKeepPinnedTabsLoaded(bool on) {
  keep_pinned_loaded_ = on;
  if (pinned_) {
    pinned_->SetKeepPinnedTabsLoaded(on);
  }
}

void PinnedBookmarksUi::DropModels() {
  pinned_.reset();
  bookmarks_.reset();
}

PinnedBookmarksUi::WindowViews* PinnedBookmarksUi::Find(
    phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  return &windows_[shell];
}

const PinnedBookmarksUi::WindowViews* PinnedBookmarksUi::Peek(
    phi_framework::ShellId shell) const {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  const auto it = windows_.find(shell);
  return it == windows_.end() ? nullptr : &it->second;
}

void PinnedBookmarksUi::ForgetWindow(phi_framework::ShellId shell) {
  windows_.erase(shell);
}

PinnedBookmarksUi::TabFiling PinnedBookmarksUi::FileTabs(
    const PinnedActions::Where& where,
    const std::vector<TabItem>& tabs) const {
  TabFiling filing;
  // A bookmark's mark first: the pinned view leaves those alone too
  // (PinnedActions::SetMarkClaim).
  const std::set<std::string> marks =
      bookmarks_ ? bookmarks_->Bookmarks(where) : std::set<std::string>();
  std::set<std::string> bound_splits;
  if (bookmarks_) {
    for (const auto& [guid, split] : bookmarks_->SplitsOf(where.instance)) {
      bound_splits.insert(split);
    }
  }
  // Mac's order (BrowserState.swift:1327-1334): a pinned record first.
  for (const TabItem& tab : tabs) {
    const bool marked_bookmark = !tab.tag.empty() && marks.count(tab.tag) != 0;
    if (pinned_ && !marked_bookmark && !tab.tag.empty() &&
        !IsPeekMarker(tab.tag) && !pinned_->Resolve(where, tab.tag).empty()) {
      // The mark names one of the Space's records, or one from before a
      // change of scope that the view shows bound to its copy.
      filing.pinned.insert(tab.id);
    } else if (marked_bookmark || (!tab.split_id.empty() &&
                                   bound_splits.count(tab.split_id) != 0)) {
      filing.bookmark.insert(tab.id);
    }
  }
  return filing;
}

PinnedActions::Where PinnedBookmarksUi::WhereOf(
    phi_framework::ShellId shell) const {
  // The Space of the Browser whose tabs are judged and shown: while a switch
  // is under way the current Space is already the new one and the presented
  // Browser still the old Space's, whose tabs (and marks) belong to the old
  // one (client/window_spaces.h).
  const SpaceRef presented = host_.PresentedSpace(shell);
  PinnedActions::Where where;
  where.instance = host_.PresentedBrowser(shell);
  where.space_id = presented.id;
  where.profile_id = presented.profile_id;
  return where;
}

bool PinnedBookmarksUi::HasPinned(phi_framework::ShellId shell) const {
  // A window that shows no pinned tabs (Mac BrowserState.swift:899-907
  // isIsolated: off the record, an agent Space) has none.
  return pinned_ != nullptr && host_.ShowsPinsAndBookmarks(shell);
}

bool PinnedBookmarksUi::HasBookmarks(phi_framework::ShellId shell) const {
  return bookmarks_ != nullptr && host_.ShowsPinsAndBookmarks(shell);
}

std::vector<PinCell> PinnedBookmarksUi::Pinned(
    phi_framework::ShellId shell) const {
  const WindowViews* state = Peek(shell);
  return state ? state->pinned : std::vector<PinCell>();
}

BookmarkSection PinnedBookmarksUi::Bookmarks(
    phi_framework::ShellId shell) const {
  const WindowViews* state = Peek(shell);
  return state ? state->bookmarks : BookmarkSection();
}

PinnedBookmarksUi::Pass PinnedBookmarksUi::ViewTabs(
    phi_framework::ShellId shell,
    const std::vector<TabItem>& tabs) {
  Pass pass;
  pass.shell = shell;
  pass.view.normal = tabs;
  // A window that shows no pinned tabs and no bookmarks (Mac
  // BrowserState.swift:899-907 isIsolated): its tabs are all normal ones and
  // no store is read or written for it.
  const bool shows = host_.ShowsPinsAndBookmarks(shell);
  pass.pins = pinned_ != nullptr && shows;
  pass.marks = bookmarks_ != nullptr && shows;
  pass.where = WhereOf(shell);
  if (pass.marks) {
    // Marks naming a bookmark of this Space are not orphans.
    bookmark_marks_ = bookmarks_->Bookmarks(pass.where);
  }
  if (pass.pins) {
    pass.view = pinned_->View(pass.where, tabs);
  }
  if (pass.marks) {
    // A restored Browser's first report with tabs is the restore's.
    const bool restored =
        !tabs.empty() && restored_.erase(pass.where.instance) > 0;
    BookmarkView marks =
        bookmarks_->View(pass.where, pass.view.normal,
                         host_.SpaceName(pass.where.space_id), restored);
    pass.view.normal = std::move(marks.normal);
    pass.section = std::move(marks.section);
    pass.live_icons = BookmarkActions::LiveIcons(marks);
  }
  const WindowViews* kept = Find(shell);
  const WindowViews none;
  if (!kept) {
    kept = &none;
  }
  pass.pinned_changed = pass.pins && pass.view.cells != kept->pinned;
  pass.bookmarks_changed = pass.marks && !(pass.section == kept->bookmarks);
  return pass;
}

std::set<std::string> PinnedBookmarksUi::BoundSplitsOf(int64_t instance) const {
  std::set<std::string> splits;
  if (bookmarks_) {
    for (const auto& [guid, split] : bookmarks_->SplitsOf(instance)) {
      splits.insert(split);
    }
  }
  return splits;
}

void PinnedBookmarksUi::KeepViews(const Pass& pass) {
  if (WindowViews* state = Find(pass.shell)) {
    state->pinned = pass.view.cells;
    state->bookmarks = pass.section;
    // A cell that left the grid takes its picker with it (unpinned here or
    // in another window): the overlay ends it with kReplaced, which tells
    // the page.
    if (!state->icon_open.empty() &&
        !FindCell(state->pinned, state->icon_open)) {
      host_.Overlay().CloseIconPicker(pass.shell);
    }
  }
}

void PinnedBookmarksUi::SendViews(const Pass& pass) {
  if (pass.pinned_changed) {
    host_.SendStateSlice(pass.shell, StateSlices::kPinned);
  }
  if (pass.bookmarks_changed) {
    host_.SendStateSlice(pass.shell, StateSlices::kBookmarks);
  }
}

void PinnedBookmarksUi::AfterSend(const Pass& pass) {
  if (!pass.pins) {
    return;
  }
  // After the send, from copies: these calls re-enter (and may even drop
  // the models).
  if (pinned_) {
    pinned_->ClearOrphans(pass.where, pass.view);
  }
  if (pinned_) {
    pinned_->KeepLoaded(pass.where, pass.view);
  }
  if (pinned_) {
    pinned_->SaveFavicons(pass.where, pass.view, pass.live_icons);
  }
  // A live pinned split follows its records' layout, or they follow it.
  if (pinned_) {
    pinned_->FollowSplitLayouts(pass.where, pass.view);
  }
}

std::vector<TabItem> PinnedBookmarksUi::LeftAfterViews(
    const PinnedActions::Where& where,
    const std::vector<TabItem>& tabs) {
  std::vector<TabItem> normal = tabs;
  if (pinned_) {
    normal = pinned_->View(where, normal).normal;
  }
  if (bookmarks_) {
    normal = bookmarks_->View(where, normal, std::string()).normal;
  }
  return normal;
}

std::vector<BookmarkNode> PinnedBookmarksUi::BookmarkNodes(
    phi_framework::ShellId shell) {
  return bookmarks_ ? bookmarks_->Nodes(WhereOf(shell))
                    : std::vector<BookmarkNode>();
}

std::vector<PinnedBookmarksUi::SearchRow> PinnedBookmarksUi::SearchRows(
    phi_framework::ShellId shell) {
  std::vector<SearchRow> rows;
  if (HasPinned(shell)) {
    for (const PinCell& cell : Pinned(shell)) {
      SearchRow row;
      row.guid = cell.record.guid;
      // Mac storedTitle ?? tab.title, pinnedUrl ?? tab.url
      // (SearchTabsNativeProvider.swift:216-226): the record's title, as the
      // cell shows it, and the record's address, not the open page's.
      row.title =
          cell.record.title.empty() ? cell.tab_title : cell.record.title;
      row.url = cell.record.url.empty() ? cell.tab_url : cell.record.url;
      row.tab = cell.tab;
      row.active = cell.active;
      row.favicon = cell.favicon;
      row.stored = cell.stored;
      rows.push_back(std::move(row));
    }
  }
  if (!HasBookmarks(shell) || !Find(shell)) {
    return rows;
  }
  // The whole tree, not only the rows the section shows (Mac
  // getAllBookmarks, BookmarkModel.swift:800-815); open and active as the
  // section works them out, a folded one too (BookmarkView::bound).
  const std::vector<BookmarkNode> nodes = bookmarks_->Nodes(WhereOf(shell));
  const BookmarkView view =
      BuildBookmarkView(nodes, host_.RawTabs(shell), {}, false, std::string());
  // The kept icon revision of a row the section shows (it is served only for
  // those).
  const BookmarkSection shown = Bookmarks(shell);
  for (const BookmarkNode& node : nodes) {
    if (node.folder) {
      continue;
    }
    SearchRow row;
    row.bookmark = true;
    row.guid = node.guid;
    row.title = node.title;
    row.url = node.url;
    for (const BookmarkRow& bound : view.bound) {
      if (bound.node.guid == node.guid) {
        row.tab = bound.tab;
        row.active = bound.active;
        row.favicon = bound.favicon;
        break;
      }
    }
    for (const BookmarkRow& kept : shown.rows) {
      if (kept.node.guid == node.guid) {
        row.stored = kept.stored;
        break;
      }
    }
    rows.push_back(std::move(row));
  }
  return rows;
}

bool PinnedBookmarksUi::PressFromSearch(phi_framework::ShellId shell,
                                        bool bookmark,
                                        const std::string& guid) {
  const WindowViews* state = Find(shell);
  if (!state) {
    return false;
  }
  const PinnedActions::Where where = WhereOf(shell);
  if (where.instance == 0) {
    return false;
  }
  if (!bookmark) {
    // As kPinClick (OnPinAction): only a cell of this window's grid.
    const PinCell* found =
        HasPinned(shell) ? FindCell(state->pinned, guid) : nullptr;
    if (!found) {
      return false;
    }
    const PinCell cell = *found;  // Copied: the calls below re-enter.
    const bool closed_alone =
        cell.tab == 0 && PinnedUnit(state->pinned, cell).empty();
    if (closed_alone && host_.MovePinnedTabHere(shell, guid)) {
      return true;  // Its tab moved here from another Space (issue #6).
    }
    // Copied: the calls re-enter. The store is asked again: the cells are
    // the last pass's.
    const std::vector<TabItem> tabs = host_.RawTabs(shell);
    return pinned_->Click(where, tabs, guid);
  }
  if (!HasBookmarks(shell)) {
    return false;
  }
  const std::vector<BookmarkNode> nodes = bookmarks_->Nodes(where);
  if (std::none_of(nodes.begin(), nodes.end(), [&guid](const auto& node) {
        return node.guid == guid && !node.folder;
      })) {
    return false;
  }
  // As kBmClick (OnBookmarkAction), for a bookmark the section may not show.
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  bookmarks_->Click(where, tabs, guid);
  host_.RefreshAllTabs();
  return true;
}

void PinnedBookmarksUi::PinTab(phi_framework::ShellId shell, int32_t tab) {
  if (!pinned_ || !Find(shell)) {
    return;
  }
  pinned_->Pin(WhereOf(shell), host_.RawTabs(shell), tab);
  host_.RefreshAllTabs();
}

void PinnedBookmarksUi::ReleasePinnedTab(int64_t instance, int32_t tab) {
  if (pinned_) {
    pinned_->Release(instance, tab);
  }
}

void PinnedBookmarksUi::PinSplit(phi_framework::ShellId shell, int32_t tab) {
  if (!pinned_ || !Find(shell)) {
    return;
  }
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  const std::vector<TabSplit> splits = host_.Splits(shell);
  const TabSplit* split = FindSplitOfTab(splits, tab);
  if (!split) {
    return;
  }
  const TabSplit copy = *split;  // The calls below re-enter.
  pinned_->PinSplit(WhereOf(shell), tabs, copy);
  host_.RefreshAllTabs();
}

void PinnedBookmarksUi::OnFaviconReady() {
  if (pinned_) {
    pinned_->OnFaviconReady();
  }
}

void PinnedBookmarksUi::OnStoredFavicon(int64_t request,
                                        const FaviconBitmap& bitmap) {
  if (pinned_ && pinned_->OnStoredFavicon(request, bitmap)) {
    host_.RefreshAllTabs();
  }
}

bool PinnedBookmarksUi::CloseSplitSavedInSidebar(phi_framework::ShellId shell,
                                                 int64_t instance,
                                                 int32_t tab) {
  if (!pinned_ || !host_.ShowsPinsAndBookmarks(shell)) {
    return false;
  }
  const PinnedActions::Where where = WhereOf(shell);
  if (where.instance != instance) {
    return false;
  }
  // Mac asks one question of both (splitAllowsPaneRearrangement,
  // BrowserState+Split.swift:1123-1125).
  if (pinned_->CloseSplitSavedInSidebar(where, host_.RawTabs(shell), tab)) {
    return true;
  }
  return bookmarks_ &&
         bookmarks_->CloseSplitSavedInSidebar(where, host_.RawTabs(shell), tab);
}

bool PinnedBookmarksUi::IsPinnedWhole(phi_framework::ShellId shell,
                                      int32_t tab) const {
  if (!pinned_ || !host_.ShowsPinsAndBookmarks(shell)) {
    return false;
  }
  const std::vector<TabSplit> splits = host_.Splits(shell);
  const TabSplit* split = FindSplitOfTab(splits, tab);
  const TabFiling filing = FileTabs(WhereOf(shell), host_.RawTabs(shell));
  if (!split) {
    // The one open pane of a pinned split is no tab alone: Mac counts it as
    // a pane of its record's split (splitMembership, Tab.swift:993-1002).
    const std::vector<PinCell> cells = Pinned(shell);
    return filing.pinned.count(tab) != 0 &&
           std::none_of(
               cells.begin(), cells.end(), [tab, &cells](const PinCell& cell) {
                 return cell.tab == tab && !PinnedUnit(cells, cell).empty();
               });
  }
  return std::all_of(
      split->tabs.begin(), split->tabs.end(),
      [&filing](int32_t pane) { return filing.pinned.count(pane) != 0; });
}

bool PinnedBookmarksUi::FreeForNewPane(phi_framework::ShellId shell,
                                       int64_t instance,
                                       int32_t tab,
                                       int32_t top) {
  if (!pinned_ || !host_.ShowsPinsAndBookmarks(shell)) {
    return true;
  }
  const PinnedActions::Where where = WhereOf(shell);
  const std::vector<TabSplit> splits = host_.Splits(shell);
  const TabSplit* split = FindSplitOfTab(splits, tab);
  if (where.instance != instance) {
    return false;
  }
  if (!split) {
    pinned_->FreeTabForSplit(instance, tab, top);
    return true;
  }
  const TabSplit copy = *split;  // The calls below re-enter.
  const bool freed =
      pinned_->FreeSplitForNewPane(where, host_.RawTabs(shell), copy, top);
  host_.RefreshAllTabs();
  return freed;
}

void PinnedBookmarksUi::NoteRestoredBrowser(int64_t browser) {
  restored_.insert(browser);
}

void PinnedBookmarksUi::ForgetBrowser(int64_t browser) {
  if (pinned_) {
    pinned_->ForgetInstance(browser);
  }
  restored_.erase(browser);
  if (bookmarks_) {
    bookmarks_->ForgetBrowser(browser);
  }
}

void PinnedBookmarksUi::OnPinAction(phi_framework::ShellId shell,
                                    const PageAction& action) {
  const WindowViews* state = Find(shell);
  if (!state || !pinned_) {
    return;
  }
  if (action.kind == PageActionKind::kPinMenu) {
    OpenPinnedMenu(shell, action.guid, action.x, action.y);
    return;
  }
  if (action.kind == PageActionKind::kPinIconPicker) {
    OpenIconPicker(shell, action);
    return;
  }
  const PinCell* cell = FindCell(state->pinned, action.guid);
  if (!cell) {
    return;  // Not a cell of this window's grid.
  }
  // Copied: the calls re-enter.
  const PinnedActions::Where where = WhereOf(shell);
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  switch (action.kind) {
    case PageActionKind::kPinClick:
      if (where.instance != 0) {
        // A cell closed here whose tab is open in another Space of this
        // window takes that tab over instead of loading the saved URL
        // again (issue #6); a split's panes are not moved apart, so a
        // pinned split presses as before. The cell is copied first: the
        // move re-enters.
        const PinCell pressed = *cell;
        if (pressed.tab == 0 && PinnedUnit(state->pinned, pressed).empty() &&
            host_.MovePinnedTabHere(shell, action.guid)) {
          break;
        }
        pinned_->Click(where, tabs, action.guid);
      }
      break;
    case PageActionKind::kPinReturn:
      if (where.instance != 0) {
        pinned_->ReturnToSaved(where, tabs, action.guid);
      }
      break;
    case PageActionKind::kPinClose: {
      const std::vector<PinCell> unit = PinnedUnit(state->pinned, *cell);
      CloseOpenTabs(where.instance,
                    unit.empty() ? std::vector<PinCell>{*cell} : unit);
      break;
    }
    case PageActionKind::kPinMove:
      if (action.before_guid.empty() ||
          FindCell(state->pinned, action.before_guid)) {
        pinned_->Move(where, action.guid, action.before_guid);
        host_.RefreshAllTabs();
        // The page shows the dropped order until its next pinned slice, so it
        // gets one also when the move was refused or changed nothing.
        host_.SendStateSlice(shell, StateSlices::kPinned);
      }
      break;
    default:
      break;
  }
}

void PinnedBookmarksUi::CloseOpenTabs(int64_t browser,
                                      const std::vector<PinCell>& panes) {
  std::vector<int32_t> open;
  for (const PinCell& pane : panes) {
    if (pane.tab != 0) {
      open.push_back(pane.tab);
    }
  }
  if (!open.empty()) {
    host_.CloseTabs(browser, open);
  }
}

bool PinnedBookmarksUi::ShownLayoutOf(phi_framework::ShellId shell,
                                      const std::vector<PinCell>& unit) const {
  if (unit.empty()) {
    return false;
  }
  // The first pane's live split, as Mac's menu reads it (Tab+Sidebar.swift:
  // 198, the live group of the cell's first pane), else the records'
  // (:150-155, :283-288).
  if (unit.front().tab != 0) {
    for (const TabSplit& split : host_.Splits(shell)) {
      if (std::find(split.tabs.begin(), split.tabs.end(), unit.front().tab) !=
          split.tabs.end()) {
        return split.horizontal;
      }
    }
  }
  return unit.front().record.layout == "horizontal";
}

void PinnedBookmarksUi::OpenPinnedMenu(phi_framework::ShellId shell,
                                       const std::string& guid,
                                       int x,
                                       int y) {
  const WindowViews* state = Find(shell);
  const PinCell* found = state ? FindCell(state->pinned, guid) : nullptr;
  if (!found) {
    return;
  }
  const PinCell cell = *found;  // Copied before the questions below.
  const bool has_normal_tabs = !host_.NormalTabs(shell).empty();
  const std::vector<PinCell> unit = PinnedUnit(state->pinned, cell);
  MenuSpec menu =
      unit.empty()
          ? BuildPinnedMenu(cell, PinnedActions::CanReplaceSavedUrl(cell),
                            has_normal_tabs, x, y,
                            bookmarks_ ? bookmarks_->Nodes(WhereOf(shell))
                                       : std::vector<BookmarkNode>())
          : BuildPinnedSplitMenu(unit, has_normal_tabs, x, y,
                                 ShownLayoutOf(shell, unit));
  const int64_t browser = host_.PresentedBrowser(shell);
  host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, browser, guid](const OverlayResult& result) {
        OnPinnedMenuResult(shell, browser, guid, result);
      });
}

void PinnedBookmarksUi::OnPinnedMenuResult(phi_framework::ShellId shell,
                                           int64_t browser,
                                           const std::string& menu_guid,
                                           const OverlayResult& result) {
  if (result.kind != OverlayResult::Kind::kChosen) {
    return;
  }
  const WindowViews* state = Find(shell);
  if (!state || !pinned_ || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  const PinnedActions::Where where = WhereOf(shell);
  std::string guid = menu_guid;
  const PinCell* found = FindCell(state->pinned, guid);
  if (!found) {
    // The scope changed while the menu was open: the choice acts on the
    // record's copy (Mac updatePinnedTab(resolving:),
    // LocalStore+PinnedTabScope.swift:361-404).
    guid = pinned_->Resolve(where, guid);
    found = guid.empty() ? nullptr : FindCell(state->pinned, guid);
  }
  if (!found) {
    return;
  }
  const PinCell cell = *found;  // The calls below re-enter.
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  const std::vector<TabItem> normal = host_.NormalTabs(shell);
  const std::string& id = result.id;
  BookmarkSubject subject;
  subject.tab = cell.tab;
  subject.url = cell.record.url;
  subject.title = cell.record.title;
  subject.pin_guid = guid;
  const std::vector<PinCell> unit = PinnedUnit(state->pinned, cell);
  if (!unit.empty()) {
    // A pinned split's cell: its rows act on every pane.
    if (id == menu_id::kUnpinSplit) {
      // As the press: without a presented Browser no tab can open.
      if (where.instance != 0) {
        pinned_->UnpinSplit(where, tabs, guid);
        host_.RefreshAllTabs();
      }
    } else if (id == menu_id::kConvertSplit) {
      // The other layout than the row showed (Mac Tab+Sidebar.swift:
      // 1249-1262: the live split's, else the records').
      if (pinned_->ConvertPinnedSplit(where, guid,
                                      !ShownLayoutOf(shell, unit))) {
        host_.RefreshAllTabs();
      }
    } else if (id == menu_id::kClose) {
      CloseOpenTabs(browser, unit);
    } else if (id == menu_id::kCloseOthers) {
      std::vector<int32_t> ids;
      ids.reserve(normal.size());
      for (const TabItem& tab : normal) {
        ids.push_back(tab.id);
      }
      host_.CloseTabs(browser, ids);
    }
    return;
  }
  if (OnBookmarkChoice(shell, browser, subject, id)) {
    return;
  }
  if (id == menu_id::kUnpin) {
    pinned_->Unpin(where, tabs, guid);
    host_.RefreshAllTabs();
  } else if (id == menu_id::kDuplicate) {
    const std::string& url = cell.Url();
    if (!url.empty() && browser != 0) {
      host_.Tabs()->OpenTab(browser, url);
    }
  } else if (id == menu_id::kPinChangeIcon) {
    AskIconPicker(shell, guid);
  } else if (id == menu_id::kEditPinnedItem) {
    OpenPinEditor(shell, browser, cell);
  } else if (id == menu_id::kReplaceSavedUrl) {
    pinned_->ReplaceSavedUrl(where, tabs, guid);
    host_.RefreshAllTabs();
  } else if (id == menu_id::kClose) {
    CloseOpenTabs(browser, {cell});
  } else if (id == menu_id::kCloseOthers) {
    std::vector<int32_t> ids;
    ids.reserve(normal.size());
    for (const TabItem& tab : normal) {
      ids.push_back(tab.id);
    }
    host_.CloseTabs(browser, ids);
  }
}

void PinnedBookmarksUi::OpenPinEditor(phi_framework::ShellId shell,
                                      int64_t browser,
                                      const PinCell& cell) {
  // Mac editPinnedTab (Tab+Sidebar.swift:737-753): the stored title and the
  // SAVED address, shown with phi:// for chrome:// (EditPinnedTabView.swift:
  // 393-399); the .pin mode's texts (:502, :551, the labels and placeholders,
  // :786, :795). The header shows the saved page's favicon (:450-467).
  EditorSpec editor;
  editor.icon_url = cell.record.url;
  editor.title = std::string(i18n::T("common.pinnedTabEditor.editTitle"));
  editor.subtitle = std::string(i18n::T("common.pinnedTabEditor.editSubtitle"));
  EditorPane pane;
  // storedTitle ?? title (:740): an empty record title is none, as the cell.
  pane.name = cell.record.title.empty() ? cell.tab_title : cell.record.title;
  pane.url = CopyLinkText(cell.record.url);
  pane.name_label = std::string(i18n::T("common.editor.nameField.label"));
  pane.url_label = std::string(i18n::T("common.editor.urlField.label"));
  pane.name_placeholder =
      std::string(i18n::T("common.pinnedTabEditor.nameField.placeholder"));
  pane.url_placeholder =
      std::string(i18n::T("common.editor.urlField.placeholder"));
  editor.panes = {pane};
  editor.cancel = std::string(i18n::T("app.renameSpaceDialog.cancelButton"));
  editor.save = std::string(i18n::T("common.editor.saveButton"));
  const std::string guid = cell.record.guid;
  host_.Overlay().OpenEditor(
      shell, std::move(editor),
      [this, shell, browser, guid](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.panes.size() != 1 || !pinned_ ||
            host_.PresentedBrowser(shell) != browser || !Find(shell)) {
          return;
        }
        pinned_->Edit(WhereOf(shell), host_.RawTabs(shell), guid,
                      result.panes[0].name, result.panes[0].url);
        host_.RefreshAllTabs();
      });
}

void PinnedBookmarksUi::AskIconPicker(phi_framework::ShellId shell,
                                      const std::string& guid) {
  WindowViews* state = Find(shell);
  if (!state || !FindCell(state->pinned, guid)) {
    return;
  }
  state->icon_asked = guid;
  host_.PostToShellPage(shell, MakeOpenPinIconPickerMessage(guid));
}

void PinnedBookmarksUi::OpenIconPicker(phi_framework::ShellId shell,
                                       const PageAction& anchor) {
  WindowViews* state = Find(shell);
  if (!state || state->icon_asked.empty()) {
    return;  // Nobody asked: the answer is stale or not the page's.
  }
  const std::string guid = std::move(state->icon_asked);
  state->icon_asked.clear();
  const PinCell* found = FindCell(state->pinned, guid);
  if (guid != anchor.guid || !found) {
    return;
  }
  // Under the cell (PlaceIconPicker), its own icon selected when it is one
  // of the set, and with the Reset Icon button (Mac Tab+Sidebar.swift:504-515,
  // IconPicker.swift:75-81).
  IconPickerSpec picker = PlaceIconPicker(anchor);
  picker.selected = found->record.icon;
  picker.reset = true;
  const uint32_t id = host_.Overlay().OpenIconPicker(
      shell, std::move(picker),
      [this, shell, guid](const OverlayResult& result) {
        OnIconPickerResult(shell, guid, result);
      });
  // Looked up again (ADR 0001): opening ended an earlier item, whose
  // callback ran.
  state = Find(shell);
  if (id == 0 || !state) {
    return;
  }
  state->icon_open = guid;
  host_.PostToShellPage(shell, MakePinIconPickerStateMessage(guid, true));
}

void PinnedBookmarksUi::OnIconPickerResult(phi_framework::ShellId shell,
                                           const std::string& guid,
                                           const OverlayResult& result) {
  WindowViews* state = Find(shell);
  if (!state) {
    return;
  }
  if (state->icon_open == guid) {
    state->icon_open.clear();
  }
  host_.PostToShellPage(shell, MakePinIconPickerStateMessage(guid, false));
  // A press on an icon or an emoji (the same gate as a Space's picker), or
  // Reset Icon (the value "default": the page's own icon back; Mac
  // Tab+Sidebar.swift:510-513).
  std::string icon;
  if (result.kind == OverlayResult::Kind::kChosen &&
      IsSpaceIconValue(result.id)) {
    icon = result.id;
  } else if (result.kind == OverlayResult::Kind::kButton &&
             result.id == "reset") {
    icon = "default";
  } else {
    return;
  }
  // Looked up again: the cell may have been unpinned while the picker was
  // open, and the window gone.
  state = Find(shell);
  if (!state || !pinned_ || !FindCell(state->pinned, guid)) {
    return;
  }
  pinned_->ChangeIcon(guid, icon);
  host_.RefreshAllTabs();
}

void PinnedBookmarksUi::ServeIcon(std::string_view path,
                                  phi_framework::PhiStringSink* body,
                                  bool* found) {
  // "<guid>/<revision>.png": as a tab's, the revision only names the file.
  constexpr std::string_view kSuffix = ".png";
  const size_t slash = path.find('/');
  if (!pinned_ || slash == std::string_view::npos || slash == 0 ||
      path.size() < slash + 1 + kSuffix.size() ||
      path.substr(path.size() - kSuffix.size()) != kSuffix) {
    return;
  }
  // Only the current revision is served: a request for another is for a
  // state the page has already left, and must not be answered with newer
  // pixels under the old name.
  // The revision is an unsigned 32-bit hash: it does not fit ReadDigits'
  // int32_t, and half of all icons have one above INT32_MAX.
  const std::string_view digits =
      path.substr(slash + 1, path.size() - slash - 1 - kSuffix.size());
  uint64_t revision = 0;
  for (char c : digits) {
    if (c < '0' || c > '9' || revision > 0xFFFFFFFFull) {
      return;
    }
    revision = revision * 10 + static_cast<uint64_t>(c - '0');
  }
  const std::string guid(path.substr(0, slash));
  if (digits.empty() || revision > 0xFFFFFFFFull ||
      pinned_->IconRevision(guid) != revision) {
    return;
  }
  const FaviconBitmap* icon = pinned_->IconOf(guid);
  if (!icon || !icon->Valid()) {
    return;
  }
  const std::string png =
      EncodePngFromBgra(icon->bgra.data(), icon->width, icon->height);
  if (png.empty()) {
    return;
  }
  body->Append(png.data(), png.size());
  *found = true;
}

}  // namespace phi_client
