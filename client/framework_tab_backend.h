// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FRAMEWORK_TAB_BACKEND_H_
#define CLIENT_FRAMEWORK_TAB_BACKEND_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/tab_backend.h"

namespace phi_client {

// `tabs` with every pane of each split of `splits` that one of them is in: the
// panes in slot order where the first of them was named, no tab twice, a tab
// in no split as it is. Mac's bridge widens every tab group call this way
// (framework tab_groups_proxy.cc ExpandIndicesToCoverSplits), because a group
// change that reaches one pane of a split ends the split.
std::vector<int32_t> WidenToSplits(const std::vector<TabSplit>& splits,
                                   const std::vector<int32_t>& tabs);

// RestoreTabs' order for OpenBackgroundTabs: each page under the key "h<i>"
// (no all-digit key: the framework looks one up as a closed tab's id), then
// `before_tab` as the anchor when it is above 0. TabsProxy::RestoreTabs puts
// leading pages before the first live tab that follows them
// (tabs_proxy.cc:2837-2866).
std::string BackgroundTabsOrderJson(const std::vector<PageToOpen>& pages,
                                    int32_t before_tab);
// Each of `count` pages' new tab id from RestoreTabs' `answer` to that order:
// 0 where the answer names none, every one 0 for an answer it cannot read.
std::vector<int32_t> BackgroundTabIds(std::string_view answer, size_t count);

// TabBackend over PhiFramework: one framework call per method, no logic. The
// group calls that name tabs are the one exception: they read the window's
// splits first and name whole splits (WidenToSplits).
// The framework arrives in OnFrameworkReady, after this object exists; until
// SetFramework every method fails (false, nothing, or no favicon).
class FrameworkTabBackend final : public TabBackend {
 public:
  void SetFramework(phi_framework::PhiFramework* framework) {
    framework_ = framework;
  }
  // The Linux shell interface, there from the start; null: no database answer.
  void SetShellHost(phi_framework::PhiLinuxShellHost* host) { host_ = host; }

  bool Snapshot(int64_t window, TabsSnapshot* out) override;
  bool ActivateTab(int64_t window, int32_t tab) override;
  bool CloseTab(int64_t window, int32_t tab) override;
  int32_t OpenTab(int64_t window, const std::string& url) override;
  void OpenTabBypassingRouting(int64_t window, const std::string& url) override;
  void NavigateActiveTabBypassingRouting(int64_t window,
                                         const std::string& url) override;
  bool MoveTabToWindow(int64_t window,
                       int32_t tab,
                       int64_t destination) override;
  bool SetTabMuted(int64_t window, int32_t tab, bool muted) override;
  bool SetTabTag(int64_t window, int32_t tab, const std::string& tag) override;
  bool NavigateTabInPlace(int64_t window,
                          int32_t tab,
                          const std::string& url) override;
  int32_t OpenBackgroundTab(int64_t window,
                            const std::string& url,
                            const std::string& title,
                            int32_t after_tab) override;
  std::vector<int32_t> OpenBackgroundTabs(int64_t window,
                                          const std::vector<PageToOpen>& pages,
                                          int32_t before_tab) override;
  bool MoveTabToEnd(int64_t window, int32_t tab) override;
  bool MoveTabBefore(int64_t window, int32_t tab, int32_t anchor) override;
  bool PlaceNewTabBefore(int64_t window, int32_t tab, int32_t anchor) override;
  bool MoveTabAfter(int64_t window,
                    int32_t tab,
                    int32_t anchor,
                    const std::string& group) override;
  std::string CreateSplit(int64_t window,
                          int32_t primary,
                          int32_t secondary,
                          bool horizontal) override;
  bool ReverseSplit(int64_t window, const std::string& split) override;
  bool SetSplitLayout(int64_t window,
                      const std::string& split,
                      bool horizontal) override;
  bool SetSplitRatio(int64_t window,
                     const std::string& split,
                     double ratio) override;
  bool AddTabToSplit(int64_t window,
                     const std::string& split,
                     int32_t tab,
                     int slot) override;
  bool RemoveTabFromSplit(int64_t window, int32_t tab) override;
  bool MoveTabInSplit(int64_t window, int32_t tab, int slot) override;
  bool RemoveSplit(int64_t window, const std::string& split) override;
  void SetSplitViewStyle(int64_t window,
                         const phi_framework::SplitViewStyle& style) override;
  bool CreateTabGroup(int64_t window, int32_t tab) override;
  std::string CreateTabGroupOf(int64_t window,
                               const std::vector<int32_t>& tabs) override;
  bool RenameTabGroup(int64_t window,
                      const std::string& group,
                      const std::string& title) override;
  bool SetTabGroupColor(int64_t window,
                        const std::string& group,
                        const std::string& color) override;
  bool SetTabGroupCollapsed(int64_t window,
                            const std::string& group,
                            bool collapsed) override;
  bool UngroupTabGroup(int64_t window, const std::string& group) override;
  bool CloseTabGroup(int64_t window, const std::string& group) override;
  bool AddTabToGroup(int64_t window,
                     const std::string& group,
                     int32_t tab) override;
  bool RemoveTabFromGroup(int64_t window, int32_t tab) override;
  bool SetTabKeepLoaded(int64_t window, int32_t tab, bool keep) override;
  bool GoBack(int64_t window) override;
  bool GoForward(int64_t window) override;
  bool Reload(int64_t window) override;
  bool Stop(int64_t window) override;
  void Navigate(int64_t window, const std::string& text) override;
  void StartOmniboxQuery(int64_t window,
                         const std::string& text,
                         bool prevent_inline) override;
  void StopOmniboxQuery(int64_t window) override;
  bool OpenOmniboxMatch(int64_t window,
                        int line,
                        OmniboxDisposition disposition) override;
  void DeleteOmniboxMatch(int64_t window, int line) override;
  std::string KeywordSearchUrl(int64_t window,
                               const std::string& keyword,
                               const std::string& query) override;
  bool KeywordSpaceShortcutEnabled(int64_t window) override;
  bool FaviconBgra(int64_t window, int32_t tab, FaviconBitmap* out) override;
  bool ThumbnailBgra(int64_t window, int32_t tab, FaviconBitmap* out) override;
  std::string NotSecure(int64_t window) override;
  std::string SiteMenu(int64_t window) override;
  bool ClearSiteData(int64_t window, bool cookies) override;
  bool SetSiteContentBlocking(int64_t window, bool blocking) override;
  bool ShowSiteCertificate(int64_t window) override;
  std::string ExtensionsJson(int64_t window) override;
  bool ExtensionIcon(const std::string& id, FaviconBitmap* out) override;
  void SetExtensionPinned(int64_t window,
                          const std::string& id,
                          bool pinned) override;
  void CloseExtensionPopup(int64_t window) override;
  void CancelExtensionContextMenu(int64_t window, uint64_t request) override;
  std::string SearchTabsJson(int64_t window) override;
  bool OpenRecentlyClosed(int64_t window, int64_t session_id) override;
  bool ActivateSearchTab(int64_t tab) override;
  bool FaviconForUrl(int64_t window,
                     const std::string& url,
                     FaviconBitmap* out) override;
  int64_t QueryStoredFavicon(int64_t window, const std::string& url) override;

 private:
  // The JSON id list of a group call on `tabs`, widened to whole splits.
  std::string GroupCallIds(int64_t window, const std::vector<int32_t>& tabs);

  phi_framework::PhiFramework* framework_ = nullptr;
  phi_framework::PhiLinuxShellHost* host_ = nullptr;
};

}  // namespace phi_client

#endif  // CLIENT_FRAMEWORK_TAB_BACKEND_H_
