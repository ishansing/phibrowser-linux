// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_GROUP_OVERVIEW_UI_H_
#define CLIENT_GROUP_OVERVIEW_UI_H_

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/shell_feature_host.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

// What the overlay is told for the overview of `group` (its id) of a window
// whose normal list is `tabs`, whose groups are `groups` and whose splits are
// `splits`: the header's title (the sidebar header's text) and colour, one
// card per member in strip order, the panes of a split that is one item marked
// with its id. Members are derived here, never kept (Mac
// docs/architecture/group-overview.md:3-6).
GroupOverviewSpec BuildGroupOverview(const std::vector<TabItem>& tabs,
                                     const std::vector<TabGroup>& groups,
                                     const std::vector<TabSplit>& splits,
                                     const std::string& group);

// True when `group` is one of `groups` and has a member in `tabs` (Mac
// BrowserState+GroupOverview.swift showGroupOverview).
bool CanShowGroupOverview(const std::vector<TabItem>& tabs,
                          const std::vector<TabGroup>& groups,
                          const std::string& group);

// The group overview of the Phi windows: which group's
// overview each Browser shows (Mac BrowserState.groupOverviewState, one
// value per Browser, in memory only), drawn in the overlay over the content
// area of the window that presents that Browser. The overlay's answers act
// here: a card's press activates its tab and clears the overview, a card's
// close button closes its tab, the header's close button (and Escape)
// clears it (Mac GroupOverviewViewController.swift:49-66). Every change of
// the shown group resends the shell page's tabs slice, which names it
// (ShownGroup) for the sidebar's selected header.
//
// The header's editor renames and recolours the group (Mac
// GroupOverviewView.swift:155-183) and the "New Tab" card opens a tab as its
// last member. The editor is the overlay page's; the title it holds is kept
// here as a draft, so it is committed also when the overview goes with the
// editor open (Mac .onDisappear, :627, :644-649). The agent's lock refuses
// all three, as it disables the header menu's rows (agent_lock.cc).
//
// It keeps no reference to the host's state across a call out (ADR 0001).
class GroupOverviewUi {
 public:
  // `host` outlives the module.
  explicit GroupOverviewUi(ShellFeatureHost& host) : host_(host) {}
  GroupOverviewUi(const GroupOverviewUi&) = delete;
  GroupOverviewUi& operator=(const GroupOverviewUi&) = delete;

  // A press on the header of `group` in `shell`'s sidebar: shows it for the
  // presented Browser, or clears the overview when the group is unknown or
  // has no member in the normal list.
  void Show(phi_framework::ShellId shell, const std::string& group);
  // Clears the presented Browser's overview (nothing when none is shown).
  void Clear(phi_framework::ShellId shell);
  // The group `shell`'s presented Browser shows, "" for none.
  std::string ShownGroup(phi_framework::ShellId shell) const;
  // A new tab list `tabs` and `groups` of Browser `browser`: clears its
  // overview when the group is gone or has no member left (Mac
  // validateActiveGroupOverview). True when it cleared one.
  bool Validate(int64_t browser,
                const std::vector<TabItem>& tabs,
                const std::vector<TabGroup>& groups);
  // Tells the overlay of `shell` what it shows now: the presented Browser's
  // overview from the host's current tab list, or none.
  void Present(phi_framework::ShellId shell);
  // The Browser is gone (rule 18).
  void ForgetBrowser(int64_t browser) {
    drafts_.erase(browser);
    names_.erase(browser);
    shown_.erase(browser);
    pictures_.erase(browser);
  }
  // The PNG of `tab`'s picture as the shown overview last read it, ""
  // when no shown overview has a picture of that tab. Asks the framework
  // nothing.
  std::string PicturePng(int32_t tab) const;

 private:
  void OnAnswer(phi_framework::ShellId shell,
                int64_t browser,
                OverlayManager::OverviewAnswer answer,
                int32_t tab,
                const std::string& text);
  // Renames the group of `browser`'s draft to it, trimmed, when it differs
  // from the title the group had; the draft is gone either way. Calls out.
  void CommitDraft(int64_t browser);
  void Recolour(phi_framework::ShellId shell, const std::string& color);
  // Sets or clears the presented Browser's group, then the overlay and the
  // page's tabs slice.
  void Set(phi_framework::ShellId shell, const std::string& group);

  // Reads each member's picture (TabThumbnailBgra) into `pictures_` of
  // `browser`, keeping members only, and sets each card's revision.
  void ReadPictures(int64_t browser, GroupOverviewSpec* spec);

  struct Picture {
    FaviconBitmap bitmap;
    uint32_t revision = 0;
  };
  // A Browser's overview as its pictures were last read: the cards they
  // were read for (pictures 0) and each member's picture.
  struct BrowserPictures {
    std::vector<OverviewCard> cards;
    std::map<int32_t, Picture> pictures;
  };

  // The editor's uncommitted title of a Browser's shown group.
  struct Draft {
    phi_framework::ShellId shell = 0;
    std::string group;
    std::string text;
  };

  ShellFeatureHost& host_;
  std::map<int64_t, std::string> shown_;
  std::map<int64_t, Draft> drafts_;
  // Per Browser, the shown group's own title as it was last presented.
  std::map<int64_t, std::string> names_;
  // Per Browser whose overview shows: the members' last pictures, in memory
  // only (dropped with the overview, a member with its leaving).
  std::map<int64_t, BrowserPictures> pictures_;
  // The last revision given; process-wide so an address never names two
  // pictures.
  uint32_t last_revision_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_GROUP_OVERVIEW_UI_H_
