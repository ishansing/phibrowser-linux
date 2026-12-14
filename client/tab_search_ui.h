// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TAB_SEARCH_UI_H_
#define CLIENT_TAB_SEARCH_UI_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_port.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/shell_feature_host.h"

namespace phi_client {

// The command's key as the panel shows it while its input is empty (Windows'
// chord, phi_preferences.cc:153-154; Mac Shift+Cmd+A, Shortcuts.swift:107);
// the "..." menu's row writes it as its other rows do, and app_menu_unittest
// holds that text to the key table.
inline constexpr char kTabSearchKey[] = "Ctrl+Shift+A";

// What a row's run does: switch to the open tab `id`, reopen the recently
// closed entry of the session id `id`, or press the pinned cell or the
// bookmark `guid`.
struct TabSearchRun {
  enum class Kind { kOpen, kClosed, kPin, kBookmark };
  Kind kind = Kind::kOpen;
  int64_t id = 0;
  std::string guid;
  // An open tab's Browser, and whether its row was sent as closable.
  int64_t window = 0;
  bool closable = false;
  friend bool operator==(const TabSearchRun&, const TabSearchRun&) = default;
};

// The runs of the rows by the item the page's `choose` names them with: an
// open tab's id in decimal, "closed:" and a closed entry's session id, "pin:"
// or "bookmark:" and the record's guid.
using TabSearchRuns = std::map<std::string, TabSearchRun, std::less<>>;

// The framework's SearchTabsDataJson document as the rows the overlay page
// reads (ui/src/overlay/tab-search.ts readEntries): the open tabs as
// {"kind":"open","tabId","windowId","index","title","url","active",
// "hostWindow","lastActiveText"}, then the recently closed entries as
// {"kind":"closed","sessionId","title","url","lastActiveText"}, each in the
// framework's order. A tab without a whole tab id and window id, or an entry
// without a whole session id, from 1 to the largest int (SessionID values) is
// left out; a missing member takes Mac's default
// (SearchTabsChromiumProvider.swift:71-109). Text that is not that document
// gives no rows of its own. `sidebar` follows: each as
// {"kind":"pin"|"bookmark","guid","title","url","open","active","tab",
// "favicon","stored"}, in its order. `runs`, when given, gets the runs of the
// rows. `closable`, when given, says for an open tab's (window, tab)
// whether its row has a close button: the row then carries "closable":true
// (left out otherwise) and its run says so.
using TabSearchClosable = std::function<bool(int64_t window, int32_t tab)>;
std::string TabSearchEntriesJson(
    std::string_view framework_json,
    TabSearchRuns* runs = nullptr,
    const std::vector<PinnedBookmarksUi::SearchRow>& sidebar = {},
    const TabSearchClosable& closable = {});

// The head row's Search Tabs button of one Phi window (Balanced): its
// click toggles tab search (Mac SidebarHeaderView.swift:959-961). A press on
// it while tab search is open is a press outside the overlay, which closes
// tab search before the page's click arrives (rule 43); the button's toggle
// keeps that click from opening it again, as the "..." button does for the
// downloads popup (downloads_ui.cc NotePress, OnMorePress): the framework's
// press comes first, then the page's word that a press reached the button
// (with the button's box as it is then, whatever opened tab search), then
// its click. Nothing is timed.
class TabSearchButton {
 public:
  // The framework reported a press at (x, y) outside the overlay; `open`:
  // tab search was open then.
  void NotePress(bool open, int32_t x, int32_t y);
  // The page says a press reached the button, whose box is `box`; `left`:
  // its left button.
  void OnPress(bool left, const OverlayRect& box);
  // The button's click: whether it opens tab search (false: its press
  // closed it).
  bool OnClick();

 private:
  // The last press the framework reported while tab search was open.
  bool noted_ = false;
  int32_t x_ = 0;
  int32_t y_ = 0;
  bool toggle_ = false;
};

// Tab search of the Phi windows (Mac SearchTabs,
// SpaceSessionController+Actions.swift:232-275): opening it for the Browser
// the window presents and what a row's run does. The overlay item, its
// placement and its closing are the overlay manager's (OpenTabSearch); the
// key's toggle is the controller's. It keeps no state of its own: what a run
// needs travels with the item.
class TabSearchUi {
 public:
  // `host` and `sidebar` (the pinned tabs and bookmarks) outlive the module.
  TabSearchUi(ShellFeatureHost& host, PinnedBookmarksUi& sidebar);
  TabSearchUi(const TabSearchUi&) = delete;
  TabSearchUi& operator=(const TabSearchUi&) = delete;

  // Opens tab search over `shell` with the open tabs and recently closed
  // entries of the profile of the Browser it presents, asked of the framework
  // once (Mac asks at every keystroke). Nothing
  // without such a Browser. `anchor`: the box of the head row's Search
  // Tabs button, which the panel hangs under (Mac
  // toggleSearchTabs(attachedTo:), SpaceSessionController+Actions.swift:
  // 239-241); none (the key, the "..." menu's row): centred (:235-237).
  void Open(phi_framework::ShellId shell,
            std::optional<OverlayRect> anchor = std::nullopt);
  bool IsOpen(phi_framework::ShellId shell);

 private:
  // The close button of the row `item`; whether it closed the tab.
  bool CloseRow(const TabSearchRuns& given, const std::string& item);

  ShellFeatureHost& host_;
  PinnedBookmarksUi& sidebar_;
};

}  // namespace phi_client

#endif  // CLIENT_TAB_SEARCH_UI_H_
