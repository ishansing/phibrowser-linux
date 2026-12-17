// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PINNED_BOOKMARKS_UI_H_
#define CLIENT_PINNED_BOOKMARKS_UI_H_

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_actions.h"
#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/overlay_content.h"
#include "client/pinned_actions.h"
#include "client/pinned_tabs.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/tab_state.h"

namespace phi_client {

// The pinned grid and the bookmark section of the Phi windows: the two models
// (PinnedActions, BookmarkActions, which holds the first), the cells' and
// rows' actions, menus and dialogs, the inline rename, Ctrl+D, and the pinned
// records' icon files. Mac: BrowserState.swift:1403-1434, 6511-6562,
// Tab+Sidebar.swift:99-458 (pinned); BookmarkModel.swift,
// BookmarkModel+Sidebar.swift, BrowserState+Bookmark.swift (bookmarks).
// Implemented in pinned_ui.cc and bookmarks_ui.cc.
//
// It is the one writer of the page's "pinned" and "bookmarks" slices. They
// come out of a pass the controller drives together with its own tabs and
// nav slices (LinuxShellController::SendTabsState): ViewTabs, then KeepViews
// when anything changed, the controller's send, SendViews, AfterSend.
//
// It owns its state per Phi window (the two slices as last kept), made when
// a live window first needs it and dropped by ForgetWindow. It keeps no
// reference to that state across a call out (the host, the tab backend, the
// models, which call the tab backend and the stores): after each it looks the
// window up again by its shell id (ADR 0001).
class PinnedBookmarksUi {
 public:
  // What a bookmark is made of when it comes from the tab menu or a pinned
  // cell's menu: a live tab (`tab` != 0), else a closed cell's saved page.
  struct BookmarkSubject {
    int32_t tab = 0;
    std::string url;
    std::string title;
    std::string pin_guid;  // The closed cell's record, for its icon.
  };

  // One pass over a window's tabs: what ViewTabs worked out, for the rest of
  // the pass. Copies only.
  struct Pass {
    phi_framework::ShellId shell = 0;
    // The models were there and the window keeps profile data.
    bool pins = false;
    bool marks = false;
    PinnedActions::Where where;
    // The views: `view.normal` is what is left after both, the controller's
    // tabs slice.
    PinnedView view;
    BookmarkSection section;
    std::vector<PinnedActions::LiveIcon> live_icons;
    // Each slice differs from what was last kept.
    bool pinned_changed = false;
    bool bookmarks_changed = false;
  };

  // `host` outlives the module.
  explicit PinnedBookmarksUi(ShellFeatureHost& host);
  PinnedBookmarksUi(const PinnedBookmarksUi&) = delete;
  PinnedBookmarksUi& operator=(const PinnedBookmarksUi&) = delete;

  // --- The models ---

  // Makes the models once the tab backend (the host's) and `spaces`' pin
  // store are there; the bookmark model too when `spaces` has a bookmark
  // store. Nothing when they are made already.
  void EnsureModels(SpaceSource* spaces);
  // "Keep pinned tabs loaded" (PinnedActions::SetKeepPinnedTabsLoaded); held
  // for models made later.
  void SetKeepPinnedTabsLoaded(bool on);
  bool KeepsPinnedTabsLoaded() const { return keep_pinned_loaded_; }
  // Another account's store: the models hold the old one's records.
  void DropModels();
  bool HasBookmarkStore() const { return bookmarks_ != nullptr; }
  // The splits of the Browser `instance` bound to a split bookmark
  // (BookmarkActions::SplitsOf); empty without a bookmark model.
  std::set<std::string> BoundSplitsOf(int64_t instance) const;

  // --- The pass (LinuxShellController::SendTabsState) ---

  // Sorts `tabs`, the presented Browser's tabs, into the pinned grid, the
  // bookmark section and what is left; compares the two slices with what was
  // last kept. A window that keeps no profile data reads and writes no store:
  // every tab is left.
  Pass ViewTabs(phi_framework::ShellId shell, const std::vector<TabItem>& tabs);
  // Keeps the pass's two slices as the window's (before any send).
  void KeepViews(const Pass& pass);
  // Sends the slices that changed: pinned, then bookmarks.
  void SendViews(const Pass& pass);
  // The upkeep after the send: marks that name no record are cleared, bound
  // tabs kept loaded, icons saved. From the pass's copies only.
  void AfterSend(const Pass& pass);

  // --- The page's slices, for the state message ---

  bool HasPinned(phi_framework::ShellId shell) const;
  bool HasBookmarks(phi_framework::ShellId shell) const;
  std::vector<PinCell> Pinned(phi_framework::ShellId shell) const;
  BookmarkSection Bookmarks(phi_framework::ShellId shell) const;

  // --- For tab search ---

  // A pinned cell or a bookmark as tab search lists it.
  struct SearchRow {
    bool bookmark = false;  // Else a pinned cell.
    std::string guid;
    std::string title;
    std::string url;
    int32_t tab = 0;  // The bound tab in the presented Browser, 0 for none.
    bool active = false;
    uint32_t favicon = 0;  // As PinCell and BookmarkRow.
    uint32_t stored = 0;

    friend bool operator==(const SearchRow&, const SearchRow&) = default;
  };
  // The window's pinned cells in their order, then every bookmark that is not
  // a folder of the Space it presents, in the store's order, folded ones
  // too (Mac SearchTabsNativeProvider.swift:90-171). A pinned row has the
  // record's title and saved URL, its tab's where the record has none (Mac
  // :216-226). None where the window shows no pinned tabs and bookmarks
  // (Mac :77-80).
  std::vector<SearchRow> SearchRows(phi_framework::ShellId shell);
  // What a press on the pinned cell or the bookmark `guid` does, the record
  // looked up again now: true when it was there and the press ran (Mac
  // SearchTabsActionExecutor.swift:50-57, 76-87).
  bool PressFromSearch(phi_framework::ShellId shell,
                       bool bookmark,
                       const std::string& guid);

  // --- For the menus ---

  // The bookmark tree of the presented Space, for "Add to Folder"; none
  // without a bookmark store.
  std::vector<BookmarkNode> BookmarkNodes(phi_framework::ShellId shell);
  // `tabs` without the ones the pinned grid and the bookmark section take at
  // `where`.
  std::vector<TabItem> LeftAfterViews(const PinnedActions::Where& where,
                                      const std::vector<TabItem>& tabs);
  // The tab menu's Pin row.
  void PinTab(phi_framework::ShellId shell, int32_t tab);
  // `tab` of the Browser `instance`, bound to a pinned record, becomes a
  // normal tab and the record stays a closed cell (PinnedActions::Release;
  // the Peek's Open as Split View).
  void ReleasePinnedTab(int64_t instance, int32_t tab);
  // The split menu's Pin Split row on `tab`, a pane of a split of the
  // presented Browser (PinnedActions::PinSplit).
  void PinSplit(phi_framework::ShellId shell, int32_t tab);
  // The Add to Bookmark / Add to Folder / New Folder choices of the tab menu
  // and the pinned cell's menu, while `browser` was presented: true when
  // `id` was one of them.
  bool OnBookmarkChoice(phi_framework::ShellId shell,
                        int64_t browser,
                        const BookmarkSubject& subject,
                        const std::string& id);

  // A folder at the end of `parent` ("": the top) named Untitled, whose row
  // starts its inline rename (the empty area's menu, a folder's menu).
  void NewFolderWithRename(phi_framework::ShellId shell,
                           const std::string& parent);

  // --- The page's actions and keys ---

  void OnPinAction(phi_framework::ShellId shell, const PageAction& action);
  void OnBookmarkAction(phi_framework::ShellId shell, const PageAction& action);
  // Ctrl+D, the key having come with `window_id` (0: none).
  void BookmarkActiveTab(phi_framework::ShellId shell, int64_t window_id);
  // Ctrl+D with a Peek shown in `shell` (Mac toggleBookmark acts on
  // pageCommandTarget, SpaceSessionController+Actions.swift:283-320): the
  // page `url` titled `title`, once (BookmarkActions::AddPageOnce).
  void BookmarkPage(phi_framework::ShellId shell,
                    const std::string& url,
                    const std::string& title);
  // Ctrl+W on `tab` of the Browser `instance` shown in `shell`: true when it
  // is a pane of a split bound to a pinned split
  // (PinnedActions::CloseSplitSavedInSidebar) or to a bookmark
  // (BookmarkActions::CloseSplitSavedInSidebar) and every pane was closed.
  bool CloseSplitSavedInSidebar(phi_framework::ShellId shell,
                                int64_t instance,
                                int32_t tab);
  // Whether `tab` of the presented Browser of `shell` is a pinned tab in no
  // split, or a pane of a split whose every pane is a pinned tab (a live
  // pinned split). The one open pane of a pinned split is neither.
  bool IsPinnedWhole(phi_framework::ShellId shell, int32_t tab) const;
  // Before a pane is put beside the pinned tab `tab`, or into its live pinned
  // split, in the Browser `instance` shown in `shell`: the tab or the split
  // is made a normal one (PinnedActions::FreeTabForSplit,
  // FreeSplitForNewPane; `top` the first tab of the normal list). True when
  // the pane may be added.
  bool FreeForNewPane(phi_framework::ShellId shell,
                      int64_t instance,
                      int32_t tab,
                      int32_t top);

  // --- The framework ---

  // A favicon the framework was fetching has landed.
  void OnFaviconReady();
  // The favicon database's answer (PinnedActions::OnStoredFavicon), not
  // Valid() for none: every window is sent again when a row changed.
  void OnStoredFavicon(int64_t request, const FaviconBitmap& bitmap);
  // The Browser `browser` is being rebuilt by session restore or the undo
  // stack: its first report with tabs is a restore's (BookmarkActions::View,
  // `restored`).
  void NoteRestoredBrowser(int64_t browser);
  // The Browser `browser` is gone.
  void ForgetBrowser(int64_t browser);
  // Records a change of scope left without a copy: their marks are orphans
  // (PinnedActions::LeaveUnresolved).
  void LeaveUnresolved(const std::set<std::string>& guids) {
    if (pinned_) {
      pinned_->LeaveUnresolved(guids);
    }
  }
  // "<guid>/<revision>.png": a pinned record's own icon.
  void ServeIcon(std::string_view path,
                 phi_framework::PhiStringSink* body,
                 bool* found);

  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

  // --- For the agent's reads of a Space's tabs ---

  // How the sidebar files the tabs of `where`'s Browser, presented or not
  // (Mac agentTabInventory, BrowserState.swift:1312-1338): the tabs whose
  // mark names a pinned record of the Space, and those whose mark names a
  // bookmark of it or that are a pane of a split bound to one. The rest are
  // normal tabs. Reads only: nothing is kept, sent or written.
  struct TabFiling {
    std::set<int32_t> pinned;
    std::set<int32_t> bookmark;
  };
  TabFiling FileTabs(const PinnedActions::Where& where,
                     const std::vector<TabItem>& tabs) const;

 private:
  struct WindowViews {
    std::vector<PinCell> pinned;
    BookmarkSection bookmarks;
    // The pinned cell's icon picker: the cell the menu
    // row asked the page to measure, until the page answers; and the cell
    // whose picker is open in the overlay.
    std::string icon_asked;
    std::string icon_open;
  };
  struct PostedRename {
    PinnedBookmarksUi* module;
    phi_framework::ShellId shell;
    std::string guid;
  };

  // The state of the live window `shell`, made on first need; null when the
  // host has no such window. Never kept across a call out.
  WindowViews* Find(phi_framework::ShellId shell);
  const WindowViews* Peek(phi_framework::ShellId shell) const;
  // The presented Browser and its Space and profile: what the models act on.
  PinnedActions::Where WhereOf(phi_framework::ShellId shell) const;

  // pinned_ui.cc
  // Closes the open tabs of one cell's records, every pane of a pinned split
  // (Mac closeOpenPinnedTab, BrowserState.swift:1514-1523): the menu's Close
  // and a middle press. The records stay; nothing when none is open.
  void CloseOpenTabs(int64_t browser, const std::vector<PinCell>& panes);
  // The layout the menu of `unit` (a pinned split's cells) shows and its
  // Convert turns from, true for stacked: the live split's of the first
  // pane while that pane is in one, else the one the records keep.
  bool ShownLayoutOf(phi_framework::ShellId shell,
                     const std::vector<PinCell>& unit) const;
  void OpenPinnedMenu(phi_framework::ShellId shell,
                      const std::string& guid,
                      int x,
                      int y);
  void OnPinnedMenuResult(phi_framework::ShellId shell,
                          int64_t browser,
                          const std::string& menu_guid,
                          const OverlayResult& result);

  // Edit Pinned Tab > Edit...: the editor with the
  // record's title and saved address; its Save goes to PinnedActions::Edit.
  void OpenPinEditor(phi_framework::ShellId shell,
                     int64_t browser,
                     const PinCell& cell);
  // The cell's Change Icon... row: asks the shell page for
  // the cell's box; its pin_icon_picker answer opens the picker in the
  // overlay under it; the choice or the reset lands on the cell recorded at
  // open, if it is still in the grid.
  void AskIconPicker(phi_framework::ShellId shell, const std::string& guid);
  void OpenIconPicker(phi_framework::ShellId shell, const PageAction& anchor);
  void OnIconPickerResult(phi_framework::ShellId shell,
                          const std::string& guid,
                          const OverlayResult& result);

  // bookmarks_ui.cc
  void OpenBookmarkMenu(phi_framework::ShellId shell,
                        const std::string& guid,
                        int x,
                        int y);
  void OnBookmarkMenuResult(phi_framework::ShellId shell,
                            int64_t browser,
                            const std::string& guid,
                            const OverlayResult& result);
  // Edit Bookmark > Edit...: the editor with the
  // record's title and saved address and this Space's folders, the
  // bookmark's own selected; its Save goes to BookmarkActions::Edit.
  void OpenBookmarkEditor(phi_framework::ShellId shell,
                          int64_t browser,
                          const BookmarkNode& node);
  // `split`: the folder takes the split `subject.tab` is a pane of,
  // resolved when the name comes.
  void AskNewFolderName(phi_framework::ShellId shell,
                        int64_t browser,
                        const BookmarkSubject& subject,
                        bool split = false);
  void AskDeleteFolder(phi_framework::ShellId shell,
                       int64_t browser,
                       const std::string& guid);
  // Gives the page the keyboard and tells it to edit the row's name.
  void StartInlineRename(phi_framework::ShellId shell, const std::string& guid);
  static void RunRenameTask(void* context);

  ShellFeatureHost& host_;
  // The pinned grid's actions; null while there is no pin store.
  std::unique_ptr<PinnedActions> pinned_;
  bool keep_pinned_loaded_ = true;
  // The bookmark section's actions; null while there is no bookmark store.
  std::unique_ptr<BookmarkActions> bookmarks_;
  // Browsers session restore or the undo stack rebuilt whose first report
  // with tabs has not come yet (NoteRestoredBrowser).
  std::set<int64_t> restored_;
  // The bookmark guids of the Space being sent: marks naming one are not
  // orphans (PinnedActions::SetMarkClaim).
  std::set<std::string> bookmark_marks_;
  std::map<phi_framework::ShellId, WindowViews> windows_;
};

}  // namespace phi_client

#endif  // CLIENT_PINNED_BOOKMARKS_UI_H_
