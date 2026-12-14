// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_search_ui.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/shell_feature_host.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

// Whether the open tab `tab` of the Browser `window` is in the Browser's tab
// snapshot now and is not a pane of a split view: Mac's isClosableOpenTab
// (SearchTabsModels.swift:134-142) with isPinnedInChromium always false on
// Phi (a pinned cell or a bookmark marks its tab by a value of its own, never
// by Chromium's pin: search_tabs_proxy.cc:354, tabs_proxy.cc:1805-1830).
bool ClosableIn(const TabsSnapshot& snapshot, int32_t tab) {
  for (const TabItem& item : snapshot.items) {
    if (item.id == tab) {
      return item.split_id.empty();
    }
  }
  return false;
}

}  // namespace

TabSearchUi::TabSearchUi(ShellFeatureHost& host, PinnedBookmarksUi& sidebar)
    : host_(host), sidebar_(sidebar) {}

void TabSearchUi::Open(phi_framework::ShellId shell,
                       std::optional<OverlayRect> anchor) {
  const int64_t browser = host_.PresentedBrowser(shell);
  TabBackend* tabs = host_.Tabs();
  if (browser == 0 || !tabs) {
    return;
  }
  TabSearchSpec spec;
  spec.hint = kTabSearchKey;
  spec.anchor = anchor;
  TabSearchRuns given;
  // One snapshot per Browser the rows come from, asked for once.
  std::map<int64_t, TabsSnapshot> snapshots;
  const TabSearchClosable closable = [tabs, &snapshots](int64_t window,
                                                        int32_t tab) {
    auto it = snapshots.find(window);
    if (it == snapshots.end()) {
      TabsSnapshot snapshot;
      if (!tabs->Snapshot(window, &snapshot)) {
        snapshot = {};
      }
      it = snapshots.emplace(window, std::move(snapshot)).first;
    }
    return ClosableIn(it->second, tab);
  };
  spec.entries_json =
      TabSearchEntriesJson(tabs->SearchTabsJson(browser), &given,
                           sidebar_.SearchRows(shell), closable);
  const auto runs = std::make_shared<const TabSearchRuns>(std::move(given));
  host_.Overlay().OpenTabSearch(
      shell, std::move(spec), {},
      {[this, runs](phi_framework::ShellId on_shell, const std::string& item) {
         // Only a row the page was given (a page message is not trusted).
         TabBackend* backend = host_.Tabs();
         const auto run = runs->find(item);
         if (run == runs->end() || !backend) {
           return;
         }
         // Mac SearchTabsActionExecutor.swift:40-50 then
         // SearchTabsViewController.swift:243-251: closed when it worked. For
         // an open tab the framework activates it and its Browser; the
         // client's OnHostedWindowShow switches the Phi window that Browser
         // belongs to to its Space and brings it forward (measured).
         // A closed one is restored into the Browser this
         // window presents, whichever it was closed in (:47-48). Either may
         // have closed the panel already (a Space switch and a change of the
         // active tab close it); closing it again is a no-op.
         bool worked = false;
         switch (run->second.kind) {
           case TabSearchRun::Kind::kOpen:
             worked = backend->ActivateSearchTab(run->second.id);
             break;
           case TabSearchRun::Kind::kClosed: {
             const int64_t presented = host_.PresentedBrowser(on_shell);
             worked = presented != 0 &&
                      backend->OpenRecentlyClosed(presented, run->second.id);
             break;
           }
           case TabSearchRun::Kind::kPin:
           case TabSearchRun::Kind::kBookmark: {
             // The sidebar's press, the record looked up again now
             // (SearchTabsActionExecutor.swift:50-57, 76-87).
             // A copy: the press calls out (ADR 0001).
             const std::string guid = run->second.guid;
             worked = sidebar_.PressFromSearch(
                 on_shell, run->second.kind == TabSearchRun::Kind::kBookmark,
                 guid);
             break;
           }
         }
         if (worked) {
           host_.Overlay().CloseTabSearch(on_shell);
         }
       },
       [this, runs](phi_framework::ShellId, const std::string& item) {
         return CloseRow(*runs, item);
       }});
}

bool TabSearchUi::CloseRow(const TabSearchRuns& given,
                           const std::string& item) {
  // Mac SearchTabsActionExecutor.swift:63-74: only a closable open row the
  // page was given, its tab looked up again now; else nothing happens.
  TabBackend* tabs = host_.Tabs();
  const auto run = given.find(item);
  if (run == given.end() || !tabs ||
      run->second.kind != TabSearchRun::Kind::kOpen || !run->second.closable) {
    return false;
  }
  const int64_t window = run->second.window;
  const int32_t tab = static_cast<int32_t>(run->second.id);
  TabsSnapshot snapshot;
  if (!tabs->Snapshot(window, &snapshot) || !ClosableIn(snapshot, tab)) {
    return false;
  }
  // Mac Tab.swift:765-773: the tabs of an agent Space the agent controls are
  // the agent's (the window that holds the Browser shows it and is locked).
  const phi_framework::ShellId holder = host_.ShellOfBrowser(window);
  if (holder != 0 && host_.AgentLocked(holder) &&
      host_.PresentedBrowser(holder) == window) {
    return false;
  }
  return tabs->CloseTab(window, tab);
}

bool TabSearchUi::IsOpen(phi_framework::ShellId shell) {
  return host_.Overlay().TabSearchOpen(shell);
}

void TabSearchButton::NotePress(bool open, int32_t x, int32_t y) {
  noted_ = open;
  x_ = x;
  y_ = y;
}

void TabSearchButton::OnPress(bool left, const OverlayRect& box) {
  // A right or middle press clicks nothing, so it arms nothing; a press
  // that is let go off the button leaves the toggle armed only until the
  // next press, which sets it again.
  toggle_ = left && noted_ && x_ >= box.x && x_ < box.x + box.width &&
            y_ >= box.y && y_ < box.y + box.height;
  noted_ = false;
}

bool TabSearchButton::OnClick() {
  const bool opens = !toggle_;
  toggle_ = false;
  return opens;
}

}  // namespace phi_client
