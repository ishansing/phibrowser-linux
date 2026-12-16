// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/framework_tab_backend.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/json_write.h"
#include "client/png_encode.h"
#include "client/restore_answer.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

std::vector<int32_t> WidenToSplits(const std::vector<TabSplit>& splits,
                                   const std::vector<int32_t>& tabs) {
  std::vector<int32_t> widened;
  const auto add = [&widened](int32_t tab) {
    if (std::find(widened.begin(), widened.end(), tab) == widened.end()) {
      widened.push_back(tab);
    }
  };
  for (int32_t tab : tabs) {
    if (const TabSplit* split = FindSplitOfTab(splits, tab)) {
      std::for_each(split->tabs.begin(), split->tabs.end(), add);
    } else {
      add(tab);
    }
  }
  return widened;
}

bool FrameworkTabBackend::Snapshot(int64_t window, TabsSnapshot* out) {
  if (!framework_) {
    return false;
  }
  // Framework-owned scratch (rule 5): copied before the next call.
  const phi_framework::WindowSnapshotView* view =
      framework_->Snapshot(phi_framework::WindowId{window});
  if (!view) {
    return false;
  }
  *out = CopyWindowSnapshot(*view);
  return true;
}

bool FrameworkTabBackend::ActivateTab(int64_t window, int32_t tab) {
  return framework_ && framework_->ActivateTabById(window, tab);
}

bool FrameworkTabBackend::CloseTab(int64_t window, int32_t tab) {
  return framework_ && framework_->CloseTabById(window, tab);
}

int32_t FrameworkTabBackend::OpenTab(int64_t window, const std::string& url) {
  if (!framework_) {
    return 0;
  }
  return framework_->OpenTab(phi_framework::WindowId{window}, url.c_str())
      .value;
}

void FrameworkTabBackend::OpenTabBypassingRouting(int64_t window,
                                                  const std::string& url) {
  if (framework_) {
    framework_->OpenTabBypassingSpaceRouting(window, url.c_str());
  }
}

void FrameworkTabBackend::NavigateActiveTabBypassingRouting(
    int64_t window,
    const std::string& url) {
  if (framework_) {
    framework_->NavigateActiveTabBypassingSpaceRouting(window, url.c_str());
  }
}

bool FrameworkTabBackend::MoveTabToWindow(int64_t window,
                                          int32_t tab,
                                          int64_t destination) {
  return framework_ &&
         framework_->MoveTabToWindowById(phi_framework::WindowId{window},
                                         phi_framework::TabId{tab},
                                         phi_framework::WindowId{destination});
}

bool FrameworkTabBackend::SetTabMuted(int64_t window, int32_t tab, bool muted) {
  return framework_ && framework_->SetTabAudioMutedById(window, tab, muted);
}

bool FrameworkTabBackend::SetTabTag(int64_t window,
                                    int32_t tab,
                                    const std::string& tag) {
  return framework_ && framework_->SetTabTagById(window, tab, tag.c_str());
}

bool FrameworkTabBackend::NavigateTabInPlace(int64_t window,
                                             int32_t tab,
                                             const std::string& url) {
  return framework_ && framework_->NavigateTabInPlace(window, tab, url.c_str(),
                                                      /*keep_current=*/false);
}

int32_t FrameworkTabBackend::OpenBackgroundTab(int64_t window,
                                               const std::string& url,
                                               const std::string& title,
                                               int32_t after_tab) {
  if (!framework_) {
    return 0;
  }
  // order: the live tab that anchors the page, then the page to restore
  // (phi_framework_api.h:1541-1552). The key is ours; the answer maps it to
  // the new tab's id.
  base::ListValue order;
  if (after_tab > 0) {
    order.Append(base::DictValue().Set("tabId", after_tab));
  }
  order.Append(
      base::DictValue().Set("key", "k").Set("url", url).Set("title", title));
  const char* answer =
      framework_->RestoreTabs(window, WriteJson(order).c_str(), "[]", "[]");
  // {"k":newTabId}, "{}" when nothing was restored; the text is the
  // framework's scratch, read now.
  const std::string text = answer ? answer : "";
  return RestoredTabId(text, "k").value_or(0);
}

std::string BackgroundTabsOrderJson(const std::vector<PageToOpen>& pages,
                                    int32_t before_tab) {
  base::ListValue order;
  for (size_t i = 0; i < pages.size(); ++i) {
    order.Append(base::DictValue()
                     .Set("key", "h" + std::to_string(i))
                     .Set("url", pages[i].url)
                     .Set("title", pages[i].title));
  }
  if (before_tab > 0) {
    order.Append(base::DictValue().Set("tabId", before_tab));
  }
  return WriteJson(order);
}

std::vector<int32_t> BackgroundTabIds(std::string_view answer, size_t count) {
  std::vector<int32_t> ids;
  for (size_t i = 0; i < count; ++i) {
    ids.push_back(RestoredTabId(answer, "h" + std::to_string(i)).value_or(0));
  }
  return ids;
}

std::vector<int32_t> FrameworkTabBackend::OpenBackgroundTabs(
    int64_t window,
    const std::vector<PageToOpen>& pages,
    int32_t before_tab) {
  if (!framework_) {
    return std::vector<int32_t>(pages.size(), 0);
  }
  const char* answer = framework_->RestoreTabs(
      window, BackgroundTabsOrderJson(pages, before_tab).c_str(), "[]", "[]");
  // The framework's scratch, read now.
  return BackgroundTabIds(answer ? answer : "", pages.size());
}

bool FrameworkTabBackend::MoveTabToEnd(int64_t window, int32_t tab) {
  // Anchor 0 is the end of the strip; "" keeps the tab out of any group.
  return framework_ && framework_->MoveTabBefore(window, tab, 0, "");
}

bool FrameworkTabBackend::MoveTabBefore(int64_t window,
                                        int32_t tab,
                                        int32_t anchor) {
  return framework_ && framework_->MoveTabBefore(window, tab, anchor, "");
}

bool FrameworkTabBackend::PlaceNewTabBefore(int64_t window,
                                            int32_t tab,
                                            int32_t anchor) {
  return framework_ && framework_->PlaceNewTabBefore(window, tab, anchor);
}

bool FrameworkTabBackend::MoveTabAfter(int64_t window,
                                       int32_t tab,
                                       int32_t anchor,
                                       const std::string& group) {
  return framework_ &&
         framework_->MoveTabAfter(window, tab, anchor, group.c_str());
}

std::string FrameworkTabBackend::CreateSplit(int64_t window,
                                             int32_t primary,
                                             int32_t secondary,
                                             bool horizontal) {
  if (!framework_) {
    return "";
  }
  const char* split = framework_->CreateSplitViewForTabs(
      window, primary, secondary, horizontal ? "horizontal" : "vertical");
  return split ? split : "";
}

bool FrameworkTabBackend::ReverseSplit(int64_t window,
                                       const std::string& split) {
  return framework_ && framework_->SwapSplitView(window, split.c_str());
}

bool FrameworkTabBackend::SetSplitLayout(int64_t window,
                                         const std::string& split,
                                         bool horizontal) {
  // -1 is outside [0,1]: the current ratio stays (phi_framework_api.h:810-816).
  return framework_ && framework_->UpdateSplitView(
                           window, split.c_str(),
                           horizontal ? "horizontal" : "vertical", -1.0);
}

bool FrameworkTabBackend::SetSplitRatio(int64_t window,
                                        const std::string& split,
                                        double ratio) {
  // An empty layout keeps the current one (phi_framework_api.h:811-816).
  return framework_ &&
         framework_->UpdateSplitView(window, split.c_str(), "", ratio);
}

bool FrameworkTabBackend::AddTabToSplit(int64_t window,
                                        const std::string& split,
                                        int32_t tab,
                                        int slot) {
  return framework_ && framework_->AddTabToSplitById(
                           phi_framework::WindowId{window}, split.c_str(),
                           phi_framework::TabId{tab}, slot);
}

bool FrameworkTabBackend::RemoveTabFromSplit(int64_t window, int32_t tab) {
  return framework_ &&
         framework_->RemoveTabFromSplitById(phi_framework::WindowId{window},
                                            phi_framework::TabId{tab});
}

bool FrameworkTabBackend::MoveTabInSplit(int64_t window,
                                         int32_t tab,
                                         int slot) {
  return framework_ &&
         framework_->MoveTabInSplitById(phi_framework::WindowId{window},
                                        phi_framework::TabId{tab}, slot);
}

bool FrameworkTabBackend::RemoveSplit(int64_t window,
                                      const std::string& split) {
  return framework_ && framework_->RemoveSplitById(window, split.c_str());
}

void FrameworkTabBackend::SetSplitViewStyle(
    int64_t window,
    const phi_framework::SplitViewStyle& style) {
  if (framework_) {
    framework_->SetSplitViewStyle(window, style);
  }
}

std::string FrameworkTabBackend::GroupCallIds(
    int64_t window,
    const std::vector<int32_t>& tabs) {
  TabsSnapshot snapshot;
  Snapshot(window, &snapshot);  // No such window: no splits, `tabs` as it is.
  std::string ids = "[";
  for (int32_t tab : WidenToSplits(snapshot.splits, tabs)) {
    ids += (ids.size() > 1 ? "," : "") + std::to_string(tab);
  }
  return ids + "]";
}

bool FrameworkTabBackend::CreateTabGroup(int64_t window, int32_t tab) {
  return !CreateTabGroupOf(window, {tab}).empty();
}

std::string FrameworkTabBackend::CreateTabGroupOf(
    int64_t window,
    const std::vector<int32_t>& tabs) {
  if (!framework_ || tabs.empty()) {
    return "";
  }
  const std::string ids = GroupCallIds(window, tabs);
  // Valid until the next call on the framework: copied at once.
  const char* group = framework_->CreateTabGroupForTabs(window, ids.c_str());
  return group ? group : "";
}

bool FrameworkTabBackend::RenameTabGroup(int64_t window,
                                         const std::string& group,
                                         const std::string& title) {
  return framework_ &&
         framework_->RenameTabGroup(window, group.c_str(), title.c_str());
}

bool FrameworkTabBackend::SetTabGroupColor(int64_t window,
                                           const std::string& group,
                                           const std::string& color) {
  return framework_ &&
         framework_->SetTabGroupColor(window, group.c_str(), color.c_str());
}

bool FrameworkTabBackend::SetTabGroupCollapsed(int64_t window,
                                               const std::string& group,
                                               bool collapsed) {
  return framework_ &&
         framework_->SetTabGroupCollapsed(window, group.c_str(), collapsed);
}

bool FrameworkTabBackend::UngroupTabGroup(int64_t window,
                                          const std::string& group) {
  return framework_ && framework_->UngroupTabGroup(window, group.c_str());
}

bool FrameworkTabBackend::CloseTabGroup(int64_t window,
                                        const std::string& group) {
  return framework_ && framework_->CloseTabGroup(window, group.c_str());
}

bool FrameworkTabBackend::AddTabToGroup(int64_t window,
                                        const std::string& group,
                                        int32_t tab) {
  if (!framework_) {
    return false;
  }
  const std::string ids = GroupCallIds(window, {tab});
  return framework_->AddTabsToGroup(window, group.c_str(), ids.c_str());
}

bool FrameworkTabBackend::RemoveTabFromGroup(int64_t window, int32_t tab) {
  if (!framework_) {
    return false;
  }
  const std::string ids = GroupCallIds(window, {tab});
  return framework_->RemoveTabsFromGroupByIds(window, ids.c_str());
}

bool FrameworkTabBackend::SetTabKeepLoaded(int64_t window,
                                           int32_t tab,
                                           bool keep) {
  return framework_ && framework_->SetTabKeepLoaded(window, tab, keep);
}

bool FrameworkTabBackend::GoBack(int64_t window) {
  return framework_ && framework_->GoBack(window);
}

bool FrameworkTabBackend::GoForward(int64_t window) {
  return framework_ && framework_->GoForward(window);
}

bool FrameworkTabBackend::Reload(int64_t window) {
  return framework_ && framework_->Reload(window, /*bypass_cache=*/false);
}

bool FrameworkTabBackend::Stop(int64_t window) {
  return framework_ && framework_->StopLoading(window);
}

void FrameworkTabBackend::Navigate(int64_t window, const std::string& text) {
  if (framework_) {
    // The framework decides address or search (ResolveTypedText).
    framework_->Navigate(window, text.c_str());
  }
}

void FrameworkTabBackend::StartOmniboxQuery(int64_t window,
                                            const std::string& text,
                                            bool prevent_inline) {
  if (framework_) {
    framework_->StartOmniboxQuery(window, text.c_str(), prevent_inline);
  }
}

void FrameworkTabBackend::StopOmniboxQuery(int64_t window) {
  if (framework_) {
    framework_->StopOmniboxQuery(window);
  }
}

bool FrameworkTabBackend::OpenOmniboxMatch(int64_t window,
                                           int line,
                                           OmniboxDisposition disposition) {
  using Framework = phi_framework::PhiFramework;
  if (!framework_) {
    return false;
  }
  Framework::OmniboxDisposition mapped =
      Framework::OmniboxDisposition::kCurrentTab;
  switch (disposition) {
    case OmniboxDisposition::kCurrentTab:
      break;
    case OmniboxDisposition::kNewForegroundTab:
      mapped = Framework::OmniboxDisposition::kNewForegroundTab;
      break;
    case OmniboxDisposition::kSwitchToTab:
      mapped = Framework::OmniboxDisposition::kSwitchToTab;
      break;
  }
  return framework_->OpenOmniboxMatch(window, line, mapped);
}

void FrameworkTabBackend::DeleteOmniboxMatch(int64_t window, int line) {
  if (framework_) {
    framework_->DeleteOmniboxMatch(window, line);
  }
}

std::string FrameworkTabBackend::KeywordSearchUrl(int64_t window,
                                                  const std::string& keyword,
                                                  const std::string& query) {
  if (!framework_) {
    return std::string();
  }
  const char* url =
      framework_->KeywordSearchUrl(window, keyword.c_str(), query.c_str());
  return url ? url : std::string();
}

bool FrameworkTabBackend::KeywordSpaceShortcutEnabled(int64_t window) {
  return framework_ && framework_->KeywordSpaceShortcutEnabled(window);
}

bool FrameworkTabBackend::FaviconForUrl(int64_t window,
                                        const std::string& url,
                                        FaviconBitmap* out) {
  if (!framework_) {
    return false;
  }
  int width = 0;
  int height = 0;
  const unsigned char* pixels =
      framework_->FaviconForUrlBgra(window, url.c_str(), &width, &height);
  if (!pixels || width < 1 || height < 1 || width > kMaxPngSide ||
      height > kMaxPngSide) {
    return false;
  }
  out->width = width;
  out->height = height;
  out->bgra.assign(pixels, pixels + static_cast<size_t>(width) *
                                        static_cast<size_t>(height) * 4);
  return true;
}

int64_t FrameworkTabBackend::QueryStoredFavicon(int64_t window,
                                                const std::string& url) {
  return host_ ? host_->QueryStoredFavicon(window, url.c_str()) : 0;
}

std::string FrameworkTabBackend::SearchTabsJson(int64_t window) {
  if (!framework_) {
    return std::string();
  }
  // Valid until the next call on the interface: copied now.
  const char* json = framework_->SearchTabsDataJson(window);
  return json ? std::string(json) : std::string();
}

bool FrameworkTabBackend::OpenRecentlyClosed(int64_t window,
                                             int64_t session_id) {
  return framework_ && framework_->OpenRecentlyClosedEntry(window, session_id);
}

bool FrameworkTabBackend::ActivateSearchTab(int64_t tab) {
  return framework_ && framework_->ActivateSearchTab(tab);
}

std::string FrameworkTabBackend::NotSecure(int64_t window) {
  return framework_ ? NotSecureFromSiteMenu(framework_->SiteMenuJson(window))
                    : std::string();
}

std::string FrameworkTabBackend::SiteMenu(int64_t window) {
  if (!framework_) {
    return std::string();
  }
  // Valid until the next call on the interface: copied now.
  const char* json = framework_->SiteMenuJson(window);
  return json ? std::string(json) : std::string();
}

bool FrameworkTabBackend::ClearSiteData(int64_t window, bool cookies) {
  return framework_ && framework_->ClearActiveSiteData(window, cookies);
}

bool FrameworkTabBackend::SetSiteContentBlocking(int64_t window,
                                                 bool blocking) {
  return framework_ &&
         framework_->SetActiveSiteContentBlocking(window, blocking);
}

bool FrameworkTabBackend::ShowSiteCertificate(int64_t window) {
  return framework_ && framework_->ShowActiveSiteCertificate(window);
}

std::string FrameworkTabBackend::ExtensionsJson(int64_t window) {
  if (!framework_) {
    return std::string();
  }
  // Valid until the next call on the interface: copied now.
  const char* json = framework_->ListExtensionsJson(window);
  return json ? std::string(json) : std::string();
}

void FrameworkTabBackend::SetExtensionPinned(int64_t window,
                                             const std::string& id,
                                             bool pinned) {
  if (framework_) {
    framework_->SetExtensionPinned(window, id.c_str(), pinned);
  }
}

void FrameworkTabBackend::CloseExtensionPopup(int64_t window) {
  if (framework_) {
    framework_->CloseExtensionPopup(window);
  }
}

void FrameworkTabBackend::CancelExtensionContextMenu(int64_t window,
                                                     uint64_t request) {
  if (framework_) {
    framework_->CancelExtensionContextMenu(window, request);
  }
}

bool FrameworkTabBackend::ExtensionIcon(const std::string& id,
                                        FaviconBitmap* out) {
  if (!framework_) {
    return false;
  }
  int width = 0;
  int height = 0;
  const unsigned char* pixels =
      framework_->ExtensionIconBgra(id.c_str(), &width, &height);
  if (!pixels || width < 1 || height < 1 || width > kMaxPngSide ||
      height > kMaxPngSide) {
    return false;
  }
  // Scratch until the next framework call (rule 5): copied now.
  out->width = width;
  out->height = height;
  out->bgra.assign(pixels, pixels + static_cast<size_t>(width) *
                                        static_cast<size_t>(height) * 4);
  return true;
}

bool FrameworkTabBackend::FaviconBgra(int64_t window,
                                      int32_t tab,
                                      FaviconBitmap* out) {
  if (!framework_) {
    return false;
  }
  int width = 0;
  int height = 0;
  const unsigned char* pixels =
      framework_->TabFaviconBgraById(window, tab, &width, &height);
  if (!pixels || width < 1 || height < 1 || width > kMaxPngSide ||
      height > kMaxPngSide) {
    return false;
  }
  // Scratch until the next framework call (rule 5): copied now.
  out->width = width;
  out->height = height;
  out->bgra.assign(pixels, pixels + static_cast<size_t>(width) *
                                        static_cast<size_t>(height) * 4);
  return true;
}

bool FrameworkTabBackend::ThumbnailBgra(int64_t window,
                                        int32_t tab,
                                        FaviconBitmap* out) {
  if (!framework_) {
    return false;
  }
  int width = 0;
  int height = 0;
  const unsigned char* pixels =
      framework_->TabThumbnailBgra(window, tab, &width, &height);
  if (!pixels || width < 1 || height < 1 || width > kMaxPngSide ||
      height > kMaxPngSide) {
    return false;
  }
  // Scratch until the next framework call (rule 5): copied now.
  out->width = width;
  out->height = height;
  out->bgra.assign(pixels, pixels + static_cast<size_t>(width) *
                                        static_cast<size_t>(height) * 4);
  return true;
}

}  // namespace phi_client
