// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/group_overview_ui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/png_encode.h"
#include "client/shell_json.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/trim.h"

namespace phi_client {

namespace {

bool IsMember(const std::vector<TabItem>& tabs,
              const std::string& group,
              int32_t tab) {
  return std::any_of(tabs.begin(), tabs.end(), [&](const TabItem& item) {
    return item.id == tab && item.group_id == group;
  });
}

// Mac GroupOverviewView.swift:113-150 (composeItems, contiguousPanes): a
// split whose every pane is a member and whose panes are one unbroken run of
// the members is one item; any other split's members stay tab items. Mac
// leaves a pinned split out (:122); Linux has none, that condition would be
// here.
void MarkSplitItems(const std::vector<TabSplit>& splits,
                    std::vector<OverviewCard>* cards) {
  for (const TabSplit& split : splits) {
    std::vector<size_t> at;
    for (size_t i = 0; i < cards->size(); ++i) {
      if (std::find(split.tabs.begin(), split.tabs.end(), (*cards)[i].tab) !=
          split.tabs.end()) {
        at.push_back(i);
      }
    }
    if (at.empty() || at.size() != split.tabs.size() ||
        at.back() - at.front() + 1 != at.size()) {
      continue;
    }
    for (size_t i : at) {
      (*cards)[i].split = split.id;
    }
  }
}

}  // namespace

bool CanShowGroupOverview(const std::vector<TabItem>& tabs,
                          const std::vector<TabGroup>& groups,
                          const std::string& group) {
  return !group.empty() &&
         std::any_of(groups.begin(), groups.end(),
                     [&](const TabGroup& g) { return g.id == group; }) &&
         std::any_of(tabs.begin(), tabs.end(), [&](const TabItem& item) {
           return item.group_id == group;
         });
}

GroupOverviewSpec BuildGroupOverview(const std::vector<TabItem>& tabs,
                                     const std::vector<TabGroup>& groups,
                                     const std::vector<TabSplit>& splits,
                                     const std::string& group) {
  GroupOverviewSpec spec;
  for (const TabItem& tab : tabs) {
    if (tab.group_id == group) {
      spec.cards.push_back({tab.id, tab.title, tab.url, tab.favicon,
                            /*picture=*/0, /*split=*/""});
    }
  }
  MarkSplitItems(splits, &spec.cards);
  for (const TabGroup& g : groups) {
    if (g.id == group) {
      // GroupOverviewView.swift:85-112: displayTitle(memberCount:).
      spec.title = g.title.empty()
                       ? GroupAutoName(g, static_cast<int>(spec.cards.size()))
                       : g.title;
      spec.group = g.id;
      spec.name = g.title;
      spec.color = TabGroupColorName(g.color);
    }
  }
  return spec;
}

void GroupOverviewUi::Show(phi_framework::ShellId shell,
                           const std::string& group) {
  Set(shell,
      CanShowGroupOverview(host_.NormalTabs(shell), host_.Groups(shell), group)
          ? group
          : std::string());
}

void GroupOverviewUi::Clear(phi_framework::ShellId shell) {
  Set(shell, std::string());
}

std::string GroupOverviewUi::ShownGroup(phi_framework::ShellId shell) const {
  const auto it = shown_.find(host_.PresentedBrowser(shell));
  return it == shown_.end() ? std::string() : it->second;
}

bool GroupOverviewUi::Validate(int64_t browser,
                               const std::vector<TabItem>& tabs,
                               const std::vector<TabGroup>& groups) {
  const auto it = shown_.find(browser);
  if (it == shown_.end() || CanShowGroupOverview(tabs, groups, it->second)) {
    return false;
  }
  shown_.erase(it);
  pictures_.erase(browser);
  // The group is gone: there is nothing to rename.
  drafts_.erase(browser);
  names_.erase(browser);
  return true;
}

void GroupOverviewUi::Set(phi_framework::ShellId shell,
                          const std::string& group) {
  const int64_t browser = host_.PresentedBrowser(shell);
  if (browser == 0 || ShownGroup(shell) == group) {
    return;
  }
  // The editor goes with the overview it belongs to. A call out: whether the
  // window still presents this Browser is asked again.
  CommitDraft(browser);
  if (host_.PresentedBrowser(shell) != browser) {
    return;
  }
  if (group.empty()) {
    shown_.erase(browser);
  } else {
    shown_[browser] = group;
  }
  Present(shell);
  host_.SendStateSlice(shell, StateSlices::kTabs);
}

void GroupOverviewUi::CommitDraft(int64_t browser) {
  const auto it = drafts_.find(browser);
  if (it == drafts_.end()) {
    return;
  }
  const Draft draft = it->second;
  drafts_.erase(it);
  // Mac updateGroupTitle (GroupOverviewView.swift:155-167): trimmed, nothing
  // when unchanged; an empty title is the automatic name.
  const std::string title = TrimSpaces(draft.text);
  const auto name = names_.find(browser);
  if (name == names_.end() || name->second == title ||
      (host_.PresentedBrowser(draft.shell) == browser &&
       host_.AgentLocked(draft.shell))) {
    return;
  }
  name->second = title;
  if (TabBackend* tabs = host_.Tabs()) {
    tabs->RenameTabGroup(browser, draft.group, title);
  }
}

void GroupOverviewUi::Recolour(phi_framework::ShellId shell,
                               const std::string& color) {
  const int64_t browser = host_.PresentedBrowser(shell);
  const std::string group = ShownGroup(shell);
  TabBackend* tabs = host_.Tabs();
  if (!tabs || !IsGroupColorName(color)) {
    return;
  }
  // Mac updateGroupColor (:171-183): nothing for the colour it has.
  for (const TabGroup& g : host_.Groups(shell)) {
    if (g.id == group && color != TabGroupColorName(g.color)) {
      tabs->SetTabGroupColor(browser, group, color);
      return;
    }
  }
}

void GroupOverviewUi::Present(phi_framework::ShellId shell) {
  const int64_t browser = host_.PresentedBrowser(shell);
  // The window shows another Space: the editor of the one left went with its
  // view (Mac .onDisappear). One draft at a time: the commit calls out.
  const auto left =
      std::find_if(drafts_.begin(), drafts_.end(), [&](const auto& entry) {
        return entry.second.shell == shell && entry.first != browser;
      });
  if (left != drafts_.end()) {
    CommitDraft(left->first);
    if (host_.PresentedBrowser(shell) != browser) {
      return;
    }
  }
  const std::string group = ShownGroup(shell);
  if (group.empty()) {
    pictures_.erase(browser);
    host_.Overlay().ClearGroupOverview(shell);
    return;
  }
  GroupOverviewSpec spec = BuildGroupOverview(
      host_.NormalTabs(shell), host_.Groups(shell), host_.Splits(shell), group);
  names_[browser] = spec.name;
  ReadPictures(browser, &spec);
  host_.Overlay().SetGroupOverview(
      shell, std::move(spec),
      [this, browser](phi_framework::ShellId answered,
                      OverlayManager::OverviewAnswer answer, int32_t tab,
                      const std::string& text) {
        OnAnswer(answered, browser, answer, tab, text);
      });
}

void GroupOverviewUi::ReadPictures(int64_t browser, GroupOverviewSpec* spec) {
  // Mac GroupOverviewView.swift:186-203: each member's picture is Chromium's
  // cached thumbnail, made again when a member or its title, url or favicon
  // changes (:62-84, :214-245); a member left drops its picture.
  const auto known = pictures_.find(browser);
  if (known != pictures_.end() && known->second.cards == spec->cards) {
    for (OverviewCard& card : spec->cards) {
      const auto it = known->second.pictures.find(card.tab);
      card.picture =
          it == known->second.pictures.end() ? 0 : it->second.revision;
    }
    return;
  }
  // Every read calls out (ADR 0001): the pixels are gathered first, the
  // module's state is looked up only after the last call.
  std::map<int32_t, FaviconBitmap> read;
  for (const OverviewCard& card : spec->cards) {
    FaviconBitmap bitmap;
    TabBackend* tabs = host_.Tabs();
    if (tabs && tabs->ThumbnailBgra(browser, card.tab, &bitmap) &&
        bitmap.Valid()) {
      read[card.tab] = std::move(bitmap);
    }
  }
  BrowserPictures& last = pictures_[browser];
  last.cards = spec->cards;
  std::map<int32_t, Picture> kept;
  for (OverviewCard& card : spec->cards) {
    const auto got = read.find(card.tab);
    if (got == read.end()) {
      continue;
    }
    Picture& picture = kept[card.tab];
    const auto it = last.pictures.find(card.tab);
    if (it != last.pictures.end() &&
        it->second.bitmap.width == got->second.width &&
        it->second.bitmap.height == got->second.height &&
        it->second.bitmap.bgra == got->second.bgra) {
      picture = std::move(it->second);
    } else {
      picture.bitmap = std::move(got->second);
      picture.revision = ++last_revision_;
    }
    card.picture = picture.revision;
  }
  last.pictures = std::move(kept);
}

std::string GroupOverviewUi::PicturePng(int32_t tab) const {
  for (const auto& [browser, last] : pictures_) {
    const auto it = last.pictures.find(tab);
    if (it != last.pictures.end()) {
      const FaviconBitmap& bitmap = it->second.bitmap;
      return EncodePngFromBgra(bitmap.bgra.data(), bitmap.width, bitmap.height);
    }
  }
  return std::string();
}

void GroupOverviewUi::OnAnswer(phi_framework::ShellId shell,
                               int64_t browser,
                               OverlayManager::OverviewAnswer answer,
                               int32_t tab,
                               const std::string& text) {
  using Answer = OverlayManager::OverviewAnswer;
  // An answer for a Browser the window no longer presents is dropped.
  if (host_.PresentedBrowser(shell) != browser) {
    return;
  }
  if (answer == Answer::kClose) {
    Clear(shell);
    return;
  }
  const std::string group = ShownGroup(shell);
  if (answer == Answer::kDraftTitle || answer == Answer::kCommitTitle ||
      answer == Answer::kColor || answer == Answer::kNewTab) {
    if (group.empty() || host_.AgentLocked(shell)) {
      return;
    }
    if (answer == Answer::kColor) {
      Recolour(shell, text);
    } else if (answer == Answer::kNewTab) {
      // Mac createNewTabAtEndOfCurrentOverviewGroup: cleared, then the tab.
      Clear(shell);
      // The clear calls out (ADR 0001).
      if (host_.PresentedBrowser(shell) == browser) {
        host_.NewTabInGroup(browser, group);
      }
    } else {
      drafts_[browser] = {shell, group, text};
      if (answer == Answer::kCommitTitle) {
        CommitDraft(browser);
      }
    }
    return;
  }
  if (group.empty() || !IsMember(host_.NormalTabs(shell), group, tab)) {
    return;
  }
  if (answer == Answer::kSelect) {
    // GroupOverviewViewController.swift:52-56: cleared first, then the tab.
    // The backend is looked up after that call out (ADR 0001).
    Clear(shell);
    if (TabBackend* tabs = host_.Tabs()) {
      tabs->ActivateTab(browser, tab);
    }
  } else if (!host_.AgentLocked(shell)) {
    // :58-60: tab.close(), the close button's path; the overview stays and
    // the next snapshot takes the card away. The watched agent Space's
    // tabs are the agent's (as tab_close, agent_lock.cc).
    host_.CloseTabs(browser, {tab});
  }
}

}  // namespace phi_client
