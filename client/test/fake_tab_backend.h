// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_TAB_BACKEND_H_
#define CLIENT_TEST_FAKE_TAB_BACKEND_H_

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/tab_backend.h"

namespace phi_client {

// A TabBackend that records every call as text ("activate 7 101") and can
// fail. `on_call` runs inside each call before it returns, so a test can call
// the client back synchronously (header rules 1 and 5-6).
class FakeTabBackend : public TabBackend {
 public:
  // The tab OpenOmniboxMatch adds for a new foreground tab (unset: none).
  std::optional<TabItem> omnibox_opens;
  bool Snapshot(int64_t window, TabsSnapshot* out) override {
    Record("snapshot " + std::to_string(window));
    const auto it = windows.find(window);
    if (it == windows.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }
  bool ActivateTab(int64_t window, int32_t tab) override {
    return Act("activate", window, tab);
  }
  bool CloseTab(int64_t window, int32_t tab) override {
    return Act("close", window, tab);
  }
  int32_t OpenTab(int64_t window, const std::string& url) override {
    Record("open " + std::to_string(window) + " " + url);
    return actions_succeed && opens_succeed ? next_opened++ : 0;
  }
  void OpenTabBypassingRouting(int64_t window,
                               const std::string& url) override {
    Record("open_bypass " + std::to_string(window) + " " + url);
  }
  void NavigateActiveTabBypassingRouting(int64_t window,
                                         const std::string& url) override {
    Record("navigate_bypass " + std::to_string(window) + " " + url);
  }
  bool MoveTabToWindow(int64_t window, int32_t tab, int64_t dest) override {
    Record("move " + std::to_string(window) + " " + std::to_string(tab) + " " +
           std::to_string(dest));
    if (on_move) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::exchange(on_move, nullptr)();
    }
    return actions_succeed && moves_succeed;
  }
  bool SetTabMuted(int64_t window, int32_t tab, bool muted) override {
    return Act(muted ? "mute" : "unmute", window, tab);
  }
  bool SetTabTag(int64_t window, int32_t tab, const std::string& tag) override {
    Record("tag " + std::to_string(window) + " " + std::to_string(tab) + " " +
           tag);
    if (actions_succeed) {
      // The framework's next snapshot carries the mark.
      const auto it = windows.find(window);
      if (it != windows.end()) {
        for (TabItem& item : it->second.items) {
          if (item.id == tab) {
            item.tag = tag;
          }
        }
      }
    }
    return actions_succeed;
  }
  bool NavigateTabInPlace(int64_t window,
                          int32_t tab,
                          const std::string& url) override {
    Record("inplace " + std::to_string(window) + " " + std::to_string(tab) +
           " " + url);
    return actions_succeed;
  }
  int32_t OpenBackgroundTab(int64_t window,
                            const std::string& url,
                            const std::string& title,
                            int32_t after_tab) override {
    (void)title;
    Record("background " + std::to_string(window) + " " + url + " " +
           std::to_string(after_tab));
    return actions_succeed && background_succeeds ? next_opened++ : 0;
  }
  std::vector<int32_t> OpenBackgroundTabs(int64_t window,
                                          const std::vector<PageToOpen>& pages,
                                          int32_t before_tab) override {
    std::string call = "background_batch " + std::to_string(window);
    for (const PageToOpen& page : pages) {
      call += " " + page.url + "|" + page.title;
    }
    Record(call + " before " + std::to_string(before_tab));
    if (!batch_answer.empty()) {
      return batch_answer;
    }
    std::vector<int32_t> ids;
    for (size_t i = 0; i < pages.size(); ++i) {
      ids.push_back(actions_succeed && background_succeeds ? next_opened++ : 0);
    }
    return ids;
  }
  bool MoveTabToEnd(int64_t window, int32_t tab) override {
    Record("toend " + std::to_string(window) + " " + std::to_string(tab));
    return actions_succeed && moves_to_end_succeed;
  }
  bool MoveTabBefore(int64_t window, int32_t tab, int32_t anchor) override {
    Record("before " + std::to_string(window) + " " + std::to_string(tab) +
           " " + std::to_string(anchor));
    return actions_succeed && moves_before_succeed;
  }
  bool PlaceNewTabBefore(int64_t window, int32_t tab, int32_t anchor) override {
    Record("place " + std::to_string(window) + " " + std::to_string(tab) + " " +
           std::to_string(anchor));
    return actions_succeed && places_succeed;
  }
  bool MoveTabAfter(int64_t window,
                    int32_t tab,
                    int32_t anchor,
                    const std::string& group) override {
    Record("after " + std::to_string(window) + " " + std::to_string(tab) + " " +
           std::to_string(anchor) + " " + group);
    return actions_succeed && moves_after_succeed;
  }
  std::string CreateSplit(int64_t window,
                          int32_t primary,
                          int32_t secondary,
                          bool horizontal) override {
    Record("split " + std::to_string(window) + " " + std::to_string(primary) +
           " " + std::to_string(secondary) + (horizontal ? " horizontal" : ""));
    return actions_succeed && splits_succeed
               ? "s" + std::to_string(next_split++)
               : "";
  }
  bool ReverseSplit(int64_t window, const std::string& split) override {
    Record("reverse " + std::to_string(window) + " " + split);
    return actions_succeed;
  }
  bool SetSplitLayout(int64_t window,
                      const std::string& split,
                      bool horizontal) override {
    Record("layout " + std::to_string(window) + " " + split +
           (horizontal ? " horizontal" : " vertical"));
    return actions_succeed;
  }
  bool SetSplitRatio(int64_t window,
                     const std::string& split,
                     double ratio) override {
    char text[32];
    std::snprintf(text, sizeof(text), "%g", ratio);
    Record("ratio " + std::to_string(window) + " " + split + " " + text);
    return actions_succeed;
  }
  bool AddTabToSplit(int64_t window,
                     const std::string& split,
                     int32_t tab,
                     int slot) override {
    Record("join " + std::to_string(window) + " " + split + " " +
           std::to_string(tab) + " " + std::to_string(slot));
    return actions_succeed && joins_succeed;
  }
  bool RemoveTabFromSplit(int64_t window, int32_t tab) override {
    Record("unpane " + std::to_string(window) + " " + std::to_string(tab));
    return actions_succeed && removals_from_split_succeed;
  }
  bool MoveTabInSplit(int64_t window, int32_t tab, int slot) override {
    Record("move_pane " + std::to_string(window) + " " + std::to_string(tab) +
           " " + std::to_string(slot));
    return actions_succeed && moves_in_split_succeed;
  }
  bool RemoveSplit(int64_t window, const std::string& split) override {
    Record("unsplit " + std::to_string(window) + " " + split);
    return actions_succeed;
  }
  void SetSplitViewStyle(int64_t window,
                         const phi_framework::SplitViewStyle& style) override {
    char text[64];
    std::snprintf(text, sizeof(text), "%08X %08X %08X %08X %d",
                  style.focus_argb, style.background_argb,
                  style.divider_ground_argb, style.border_argb,
                  style.top_inset);
    Record("split_style " + std::to_string(window) + " " + text);
  }
  bool CreateTabGroup(int64_t window, int32_t tab) override {
    return Act("group", window, tab);
  }
  std::string CreateTabGroupOf(int64_t window,
                               const std::vector<int32_t>& tabs) override {
    std::string list;
    for (int32_t tab : tabs) {
      list += (list.empty() ? "" : ",") + std::to_string(tab);
    }
    Record("group_of " + std::to_string(window) + " " + list);
    return actions_succeed ? "g" + std::to_string(next_group++) : "";
  }
  bool RenameTabGroup(int64_t window,
                      const std::string& group,
                      const std::string& title) override {
    Record("group_rename " + std::to_string(window) + " " + group + " " +
           title);
    return actions_succeed;
  }
  bool SetTabGroupColor(int64_t window,
                        const std::string& group,
                        const std::string& color) override {
    Record("group_color " + std::to_string(window) + " " + group + " " + color);
    return actions_succeed;
  }
  bool SetTabGroupCollapsed(int64_t window,
                            const std::string& group,
                            bool collapsed) override {
    Record("group_collapse " + std::to_string(window) + " " + group + " " +
           (collapsed ? "1" : "0"));
    return actions_succeed;
  }
  bool UngroupTabGroup(int64_t window, const std::string& group) override {
    Record("group_ungroup " + std::to_string(window) + " " + group);
    return actions_succeed;
  }
  bool CloseTabGroup(int64_t window, const std::string& group) override {
    Record("group_close " + std::to_string(window) + " " + group);
    return actions_succeed;
  }
  bool AddTabToGroup(int64_t window,
                     const std::string& group,
                     int32_t tab) override {
    Record("group_add " + std::to_string(window) + " " + group + " " +
           std::to_string(tab));
    return actions_succeed;
  }
  bool RemoveTabFromGroup(int64_t window, int32_t tab) override {
    Record("group_remove " + std::to_string(window) + " " +
           std::to_string(tab));
    return actions_succeed;
  }
  bool SetTabKeepLoaded(int64_t window, int32_t tab, bool keep) override {
    return Act(keep ? "keep" : "unkeep", window, tab);
  }
  bool GoBack(int64_t window) override { return Act("back", window); }
  bool GoForward(int64_t window) override { return Act("forward", window); }
  bool Reload(int64_t window) override { return Act("reload", window); }
  bool Stop(int64_t window) override { return Act("stop", window); }
  void Navigate(int64_t window, const std::string& text) override {
    Record("navigate " + std::to_string(window) + " " + text);
  }
  void StartOmniboxQuery(int64_t window,
                         const std::string& text,
                         bool prevent_inline) override {
    Record("omnibox_start " + std::to_string(window) + " '" + text + "' " +
           (prevent_inline ? "1" : "0"));
  }
  void StopOmniboxQuery(int64_t window) override {
    Record("omnibox_stop " + std::to_string(window));
  }
  bool OpenOmniboxMatch(int64_t window,
                        int line,
                        OmniboxDisposition disposition) override {
    Record("omnibox_open " + std::to_string(window) + " " +
           std::to_string(line) + " " +
           (disposition == OmniboxDisposition::kCurrentTab ? "current"
            : disposition == OmniboxDisposition::kSwitchToTab
                ? "switch"
                : "new_foreground"));
    // A line opened into a new tab: the framework's strip has it, active.
    if (actions_succeed && omnibox_opens &&
        disposition == OmniboxDisposition::kNewForegroundTab) {
      std::vector<TabItem>& items = windows[window].items;
      for (TabItem& item : items) {
        item.active = false;
      }
      items.push_back(*omnibox_opens);
      items.back().active = true;
    }
    return actions_succeed;
  }
  void DeleteOmniboxMatch(int64_t window, int line) override {
    Record("omnibox_delete " + std::to_string(window) + " " +
           std::to_string(line));
  }
  std::string KeywordSearchUrl(int64_t window,
                               const std::string& keyword,
                               const std::string& query) override {
    Record("keyword_url " + std::to_string(window) + " " + keyword + " '" +
           query + "'");
    const auto it = keyword_urls.find(keyword + "|" + query);
    return it == keyword_urls.end() ? std::string() : it->second;
  }
  bool KeywordSpaceShortcutEnabled(int64_t window) override {
    (void)window;
    ++space_asked;
    return space_shortcut;
  }
  bool FaviconForUrl(int64_t window,
                     const std::string& url,
                     FaviconBitmap* out) override {
    Record("favurl " + std::to_string(window) + " " + url);
    const auto it = url_favicons.find(url);
    if (it == url_favicons.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }
  int64_t QueryStoredFavicon(int64_t window, const std::string& url) override {
    Record("dbfav " + std::to_string(window) + " " + url);
    return answers_stored_favicons ? ++stored_favicon_request : 0;
  }
  std::string SearchTabsJson(int64_t window) override {
    Record("searchtabs " + std::to_string(window));
    const auto it = search_json.find(window);
    return it == search_json.end() ? std::string() : it->second;
  }
  bool OpenRecentlyClosed(int64_t window, int64_t session_id) override {
    Record("openclosed " + std::to_string(window) + " " +
           std::to_string(session_id));
    return actions_succeed;
  }
  bool ActivateSearchTab(int64_t tab) override {
    Record("activatesearch " + std::to_string(tab));
    return actions_succeed;
  }
  std::string NotSecure(int64_t window) override {
    Record("not_secure " + std::to_string(window));
    const auto it = not_secure.find(window);
    return it == not_secure.end() ? "" : it->second;
  }
  std::string SiteMenu(int64_t window) override {
    Record("site_menu " + std::to_string(window));
    const auto it = site_menu_json.find(window);
    return it == site_menu_json.end() ? std::string() : it->second;
  }
  bool ClearSiteData(int64_t window, bool cookies) override {
    Record("clear_site " + std::to_string(window) +
           (cookies ? " cookies" : " cache"));
    return clear_site_succeeds;
  }
  bool SetSiteContentBlocking(int64_t window, bool blocking) override {
    Record("set_content_blocking " + std::to_string(window) +
           (blocking ? " on" : " off"));
    if (on_set_content_blocking) {
      on_set_content_blocking(window, blocking);
    }
    return set_content_blocking_succeeds;
  }
  bool ShowSiteCertificate(int64_t window) override {
    Record("show_certificate " + std::to_string(window));
    if (on_show_certificate) {
      on_show_certificate();
    }
    return show_certificate_succeeds;
  }
  std::string ExtensionsJson(int64_t window) override {
    Record("extensions " + std::to_string(window));
    const auto it = extensions_json.find(window);
    return it == extensions_json.end() ? std::string() : it->second;
  }
  bool ExtensionIcon(const std::string& id, FaviconBitmap* out) override {
    Record("exticon " + id);
    const auto it = extension_icons.find(id);
    if (it == extension_icons.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }
  void SetExtensionPinned(int64_t window,
                          const std::string& id,
                          bool pinned) override {
    Record("pin_extension " + std::to_string(window) + " " + id +
           (pinned ? " true" : " false"));
  }
  // The closing calls go to their own log: they come before every overlay
  // the client opens, which `calls` would otherwise carry everywhere.
  void CloseExtensionPopup(int64_t window) override {
    RecordClosing("close_extension_popup " + std::to_string(window));
  }
  void CancelExtensionContextMenu(int64_t window, uint64_t request) override {
    RecordClosing("cancel_extension_menu " + std::to_string(window) + " " +
                  std::to_string(request));
  }
  void RecordClosing(const std::string& call) {
    closing_calls.push_back(call);
    if (on_closing) {
      on_closing(call);
    }
  }
  int CountClosing(const std::string& call) const {
    return static_cast<int>(
        std::count(closing_calls.begin(), closing_calls.end(), call));
  }
  std::vector<std::string> closing_calls;
  std::function<void(const std::string&)> on_closing;
  bool FaviconBgra(int64_t window, int32_t tab, FaviconBitmap* out) override {
    Record("favicon " + std::to_string(window) + " " + std::to_string(tab));
    ++favicon_reads[tab];
    const auto it = favicons.find(tab);
    if (it == favicons.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }

  bool ThumbnailBgra(int64_t window, int32_t tab, FaviconBitmap* out) override {
    Record("thumbnail " + std::to_string(window) + " " + std::to_string(tab));
    const auto it = thumbnails.find(tab);
    if (it == thumbnails.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }
  // What ThumbnailBgra answers per tab; absent = no picture.
  std::map<int32_t, FaviconBitmap> thumbnails;

  // The state each window answers Snapshot with; absent = unknown window.
  std::map<int64_t, TabsSnapshot> windows;
  // What NotSecure answers per window; absent = "".
  std::map<int64_t, std::string> not_secure;
  // What SiteMenuJson answers per window; absent = "".
  std::map<int64_t, std::string> site_menu_json;
  // What ClearActiveSiteData answers.
  bool clear_site_succeeds = true;
  // What SetActiveSiteContentBlocking answers, and a hook run inside the call
  // (to change what SiteMenuJson says next).
  bool set_content_blocking_succeeds = true;
  std::function<void(int64_t, bool)> on_set_content_blocking;
  // What ShowActiveSiteCertificate answers, and a hook run inside the call
  // (to see the state the call is made in).
  bool show_certificate_succeeds = true;
  std::function<void()> on_show_certificate;
  // What ListExtensionsJson answers per window; absent = "".
  std::map<int64_t, std::string> extensions_json;
  // The icon each extension answers with; absent = none yet.
  std::map<std::string, FaviconBitmap> extension_icons;
  // The favicon each tab answers with; absent = none yet.
  std::map<int32_t, FaviconBitmap> favicons;
  // What KeywordSearchUrl answers for "keyword|query"; absent = "".
  std::map<std::string, std::string> keyword_urls;
  bool space_shortcut = false;
  int space_asked = 0;
  // The SearchTabsDataJson each window answers with; absent = "".
  std::map<int64_t, std::string> search_json;
  // The favicon the history has for a page URL; absent = none yet.
  std::map<std::string, FaviconBitmap> url_favicons;
  // QueryStoredFavicon: the id of the last request; false: nothing is asked.
  int64_t stored_favicon_request = 0;
  bool answers_stored_favicons = true;
  // Whether the action methods report success.
  bool actions_succeed = true;
  bool moves_succeed = true;
  // Runs once inside the next MoveTabToWindow.
  std::function<void()> on_move;
  bool opens_succeed = true;  // OpenTab.
  bool background_succeeds = true;
  // What OpenBackgroundTabs answers when set (else each page opens).
  std::vector<int32_t> batch_answer;
  bool moves_to_end_succeed = true;
  bool moves_before_succeed = true;
  bool places_succeed = true;
  bool moves_after_succeed = true;          // MoveTabAfter.
  bool joins_succeed = true;                // AddTabToSplit.
  bool removals_from_split_succeed = true;  // RemoveTabFromSplit.
  bool moves_in_split_succeed = true;       // MoveTabInSplit.
  bool splits_succeed = true;               // CreateSplit.
  int32_t next_opened = 9000;
  int32_t next_group = 1;  // The id a CreateTabGroupOf gives: "g1", "g2".
  int32_t next_split = 1;  // The id a CreateSplit gives: "s1", "s2".
  std::function<void(const std::string&)> on_call;

  std::vector<std::string> calls;
  std::map<int32_t, int> favicon_reads;  // Per tab.

  int CountCalls(const std::string& prefix) const {
    int count = 0;
    for (const std::string& call : calls) {
      if (call.compare(0, prefix.size(), prefix) == 0) {
        ++count;
      }
    }
    return count;
  }

 private:
  void Record(const std::string& call) {
    calls.push_back(call);
    if (on_call) {
      on_call(call);
    }
  }
  bool Act(const char* verb, int64_t window, int32_t tab = -1) {
    Record(std::string(verb) + " " + std::to_string(window) +
           (tab >= 0 ? " " + std::to_string(tab) : ""));
    return actions_succeed;
  }
};

// A w x h favicon filled with one colour and alpha 255, `seed` picking the
// colour so two seeds are two different images.
inline FaviconBitmap SolidFavicon(int w, int h, uint8_t seed) {
  FaviconBitmap bitmap;
  bitmap.width = w;
  bitmap.height = h;
  for (int i = 0; i < w * h; ++i) {
    bitmap.bgra.insert(bitmap.bgra.end(),
                       {seed, static_cast<uint8_t>(seed + 1),
                        static_cast<uint8_t>(seed + 2), 255});
  }
  return bitmap;
}

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_TAB_BACKEND_H_
