// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The address bar's input panel. The sidebar
// bar only shows the address; a click on it or Ctrl+L makes the page send
// `address_panel`, and the panel is a modal overlay item. Mac: see
// address_panel_ui.h.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/address_panel_ui.h"
#include "client/i18n.h"
#include "client/omnibox_match.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/pinned_tabs.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/trim.h"

namespace phi_client {

namespace {

// Mac OmniBoxViewController.swift:18 (box width) and :89 (row height).
constexpr int kPanelWidth = 680;
constexpr int kPanelHeight = 57;
constexpr int kPanelMargin = 16;

// URLProcessor.swift:21-22: phi://x goes to the framework as chrome://x.
std::string ForFramework(const std::string& text) {
  constexpr char kPhi[] = "phi://";
  constexpr size_t kLength = sizeof(kPhi) - 1;
  if (text.size() < kLength) {
    return text;
  }
  for (size_t i = 0; i < kLength; ++i) {
    char c = text[i];
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
    if (c != kPhi[i]) {
      return text;
    }
  }
  return "chrome://" + text.substr(kLength);
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// The URL of the browser page `text` names: "chrome://x" for a text with the
// scheme chrome, phi or about (Chromium's spellings of one page, components/
// url_formatter/url_fixer.cc FixupURLInternal), a leading "view-source:" kept.
// "" for any other text, which the framework reads: also the blank page, a
// host with a port ("chrome:80") and words to search ("about: me").
std::string BrowserPageUrl(const std::string& text) {
  constexpr char kViewSource[] = "view-source:";
  constexpr size_t kViewSourceLength = sizeof(kViewSource) - 1;
  std::string page = TrimSpaces(text);
  std::string prefix;
  if (LowerAscii(page.substr(0, kViewSourceLength)) == kViewSource) {
    prefix = kViewSource;
    page.erase(0, kViewSourceLength);
  }
  const size_t colon = page.find(':');
  const std::string scheme = LowerAscii(page.substr(0, colon));
  if (colon == std::string::npos ||
      (scheme != "chrome" && scheme != "phi" && scheme != "about")) {
    return std::string();
  }
  page.erase(0, page.find_first_not_of('/', colon + 1));
  const std::string host =
      LowerAscii(page.substr(0, page.find_first_of("/?#")));
  if (host.empty() || host[0] < 'a' || host[0] > 'z' ||
      host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") !=
          std::string::npos ||
      host == "blank" || host == "srcdoc") {
    return std::string();
  }
  return prefix + "chrome://" + page;
}

// The active tab carries a mark naming a pinned record or a bookmark (a Peek
// is not a binding).
bool ActiveTabIsBound(const std::vector<TabItem>& tabs) {
  for (const TabItem& tab : tabs) {
    if (tab.active) {
      return !tab.tag.empty() && tab.tag.rfind(kPeekMarkerPrefix, 0) != 0;
    }
  }
  return false;
}

const char kBlankPage[] = "about:blank";

// "https://host:port/path?q#f" -> "https://host:port/": where an engine row
// goes (Mac OmniBoxViewModel.swift:581-598: the scheme and host kept, the
// path "/", no query, no fragment). Empty for a URL that is not http(s).
std::string SiteRoot(const std::string& url) {
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) {
    return std::string();
  }
  std::string scheme = url.substr(0, scheme_end);
  for (char& c : scheme) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  if (scheme != "http" && scheme != "https") {
    return std::string();
  }
  const size_t authority = scheme_end + 3;
  const size_t end = url.find_first_of("/?#", authority);
  const std::string host =
      url.substr(authority, end == std::string::npos ? end : end - authority);
  return host.empty() ? std::string() : scheme + "://" + host + "/";
}

}  // namespace

AddressPanelUi::AddressPanelUi(ShellFeatureHost& host) : host_(host) {}

AddressPanelUi::WindowPanel* AddressPanelUi::Find(
    phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  return &windows_[shell];
}

void AddressPanelUi::Open(phi_framework::ShellId shell,
                          const PageAction& request) {
  OpenPanel(shell, request, /*new_tab=*/false);
}

void AddressPanelUi::OpenForNewTab(phi_framework::ShellId shell) {
  // Mac toggleOmniBox(fromAddressBar: false): centred, empty (Actions.swift:
  // 135-206, OmniBoxContainerViewController.swift:264-285).
  PageAction request;
  request.width = 0;
  OpenPanel(shell, request, /*new_tab=*/true);
}

void AddressPanelUi::OpenForEmptiedWindow(phi_framework::ShellId shell) {
  // No panel up (Mac checks the same before it opens, Actions.swift:55-62).
  if (host_.Overlay().InputPanelOpen(shell)) {
    return;
  }
  if (host_.Overlay().ContentArea(shell).width <= 0) {
    // A window just made: not laid out yet (Mac: a window not on screen owes
    // the open, Actions.swift:50-53).
    if (WindowPanel* state = Find(shell)) {
      state->new_tab_panel_owed = true;
    }
    return;
  }
  OpenForNewTab(shell);
}

bool AddressPanelUi::TakeOwedPanel(phi_framework::ShellId shell) {
  WindowPanel* state = Find(shell);
  if (!state || !state->new_tab_panel_owed) {
    return false;
  }
  state->new_tab_panel_owed = false;
  return true;
}

bool AddressPanelUi::IsOpen(phi_framework::ShellId shell) {
  return host_.Overlay().InputPanelOpen(shell);
}

void AddressPanelUi::FocusAddressBar(phi_framework::ShellId shell,
                                     int64_t window_id) {
  // Mac: IDC_FOCUS_LOCATION -> windowController.openLocationBar
  // (CommandDispatcher.swift). The address bar is the page's: it is told, and
  // a dropped post (page not ready) is fine, there is nothing to focus yet.
  if (window_id == 0 || window_id != host_.PresentedBrowser(shell)) {
    return;
  }
  // Web content is a separate child window: the page cannot take the keyboard
  // from it, so the shell page gets it first (shell ABI 5, rule 24; Windows
  // moves the focus to the shell window the same way, F6 in
  // phi_keyboard_accelerators.cc:306-313).
  host_.FocusShellPage(shell);
  host_.PostToShellPage(shell, MakeFocusAddressBarMessage());
}

void AddressPanelUi::OpenPanel(phi_framework::ShellId shell,
                               const PageAction& request,
                               bool new_tab) {
  const int64_t presented = host_.PresentedBrowser(shell);
  TabBackend* tabs = host_.Tabs();
  if (presented == 0 || !tabs) {
    return;
  }
  InputPanelSpec panel;
  // Over a group's overview no tab is the panel's subject (:425-433).
  const bool over_overview = !host_.OverviewGroup(shell).empty();
  panel.text = over_overview ? std::string() : request.text;
  panel.placeholder = i18n::T("sidebar.addressBar.placeholder");
  panel.keyword_space = tabs->KeywordSpaceShortcutEnabled(presented);
  if (request.width > 0) {
    // A click on the bar: under it, as wide as it (Mac :484-519).
    panel.x = request.x;
    panel.y = request.y;
    panel.width = request.width;
  } else {
    // Ctrl+L: centred in the page area (Mac :737-785).
    const OverlayRect area = host_.Overlay().ContentArea(shell);
    const int available = area.width > 0 ? area.width : kPanelWidth;
    panel.width =
        std::min(kPanelWidth, std::max(1, available - 2 * kPanelMargin));
    panel.x = area.x + (available - panel.width) / 2;
    panel.y = area.height > 0 ? area.y + (area.height - kPanelHeight) / 2
                              : kPanelMargin;
  }
  // Asked after the call above, which may have called the client back: 0
  // when the window went inside it, and the panel is still asked for then,
  // as before the module (which read the gone window's record, presented
  // cleared to 0).
  const int64_t browser = host_.PresentedBrowser(shell);
  // The page in front of the user is the subject: a Peek shown over the
  // presented Browser (Mac SpaceSessionController+Actions.swift:195-207,
  // OmniBoxViewModel.swift:52-61, pageCommandTarget); never for a new tab or
  // over an overview. The page sent its address as the text (the nav slice
  // carries the Peek's).
  const int64_t peek =
      new_tab || over_overview || browser == 0 ? 0 : host_.ShownPeek(shell);
  const uint32_t id = host_.Overlay().OpenInputPanel(
      shell, std::move(panel),
      [this, shell, browser, peek, new_tab,
       over_overview](const OverlayResult& result) {
        OnResult(shell, browser, peek, result, new_tab, over_overview);
      },
      {[this](phi_framework::ShellId on_shell, const OmniboxRequest& request) {
        OnOmniboxRequest(on_shell, request);
      }});
  if (id != 0) {
    // Kept after the open: a panel it replaced heard of its end inside it.
    if (WindowPanel* state = Find(shell)) {
      state->peek = peek;
      state->panel = peek != 0 ? id : 0;
    }
    host_.PostToShellPage(shell, MakeAddressPanelStateMessage(true));
  }
}

void AddressPanelUi::OnResult(phi_framework::ShellId shell,
                              int64_t browser,
                              int64_t peek,
                              const OverlayResult& result,
                              bool new_tab,
                              bool over_overview) {
  if (!host_.HasWindow(shell)) {
    return;
  }
  // The panel is closed: its Peek no longer closes it.
  if (WindowPanel* state = Find(shell)) {
    state->peek = 0;
    state->panel = 0;
  }
  const bool submitted = result.kind == OverlayResult::Kind::kButton;
  // An engine chip: what is typed is search terms, which the engine turns
  // into its search URL (Mac handleEnterPressed, :484-495); a picked engine
  // row opens the engine's site (:582-598). The text path takes it from here.
  std::string text = result.text;
  if (submitted && !result.keyword.empty() && result.line < 0 && host_.Tabs() &&
      host_.PresentedBrowser(shell) == browser) {
    text.clear();
    if (!TrimSpaces(result.text).empty()) {
      text = host_.Tabs()->KeywordSearchUrl(browser, result.keyword,
                                            TrimSpaces(result.text));
      if (result.site) {
        text = SiteRoot(text);
      }
    }
  }
  // Asked again: the engine's call may have called the client back.
  const int64_t presented = host_.PresentedBrowser(shell);
  const WindowPanel* state = Find(shell);
  const int64_t query_browser = state ? state->query_browser : 0;
  const bool picked = submitted && result.line >= 0 && query_browser == browser;
  const std::string group = host_.OverviewGroup(shell);
  if (submitted && peek != 0 && !(picked && result.switch_tab)) {
    // Over a Peek (Ctrl on a row whose page is open keeps the path below:
    // it switches to that tab).
    NavigatePeek(shell, browser, peek, result, picked, text);
  } else if (submitted && (over_overview || !group.empty())) {
    // Mac createTabInCurrentOverviewGroup: with the overview gone, or under
    // the agent's lock (the header menu's "New Tab in Group"), nothing.
    if (!group.empty() && presented == browser && !host_.AgentLocked(shell) &&
        (picked || !TrimSpaces(text).empty())) {
      OpenInGroup(shell, browser, group, result, picked, text);
    }
  } else if (picked && presented == browser && host_.Tabs()) {
    // A suggestion row (Mac OmniBoxViewModel.swift:687-700, 606-611): Ctrl on
    // a row whose page is open switches to it; otherwise the current tab, or
    // a new foreground one from a bound tab. Before the query stops:
    // the framework opens a line of the live result set.
    const OmniboxDisposition disposition =
        result.switch_tab ? OmniboxDisposition::kSwitchToTab
        : new_tab || ActiveTabIsBound(host_.RawTabs(shell))
            ? OmniboxDisposition::kNewForegroundTab
            : OmniboxDisposition::kCurrentTab;
    // The tabs before the call tell the one it opens ("Open new tabs":
    // a typedNavigation on Mac, BrowserState.swift:5452-5466).
    const std::vector<TabItem> before =
        disposition == OmniboxDisposition::kNewForegroundTab
            ? host_.RawTabs(shell)
            : std::vector<TabItem>();
    bool still_there = true;
    if (disposition == OmniboxDisposition::kCurrentTab) {
      // Reader View rule 11 (Mac OmniBoxViewModel.swift:657): the row
      // replaces the origin's page; its reader closes first. Asked again
      // after it: the close may have called back.
      host_.CloseReaderForAddressBarNavigation(shell);
      still_there = host_.Tabs() && host_.PresentedBrowser(shell) == browser;
    }
    if (still_there &&
        host_.Tabs()->OpenOmniboxMatch(browser, result.line, disposition) &&
        disposition == OmniboxDisposition::kNewForegroundTab) {
      host_.PlaceUserNewTabSince(browser, before);
    }
  } else if (submitted && presented == browser && host_.Tabs()) {
    // Empty text closes the panel and does nothing (OmniBoxViewModel.swift:
    // 483-506). The framework classifies the rest.
    if (!TrimSpaces(text).empty()) {
      // A panel opened for a new tab (Mac OmniBoxViewModel.swift:702-735:
      // an omnibox opened outside the address bar submits into a new tab)
      // takes the same path.
      if (new_tab || ActiveTabIsBound(host_.RawTabs(shell))) {
        // As Mac (addressBarNavigationOpensNewTab, BrowserState.swift:
        // 4223-4228, openURL :719-735): the bound tab stays; the text opens
        // in a new foreground tab of this Space, where Ctrl+T's goes
        // (NewTabIn: "Open new tabs"). The shared ABI has no "open typed
        // text" call, so the tab starts blank and the text is navigated in
        // it. A page that may leave the window is opened at its address
        // instead (PageForNewTab).
        const std::string page = PageForNewTab(shell, text);
        host_.OpenUserNewTab(browser, page.empty() ? kBlankPage : page);
        if (page.empty()) {
          host_.Tabs()->Navigate(browser, ForFramework(text));
        }
      } else {
        // Reader View rule 11 (Mac OmniBoxViewModel.swift:767,
        // navigateCurrentTab): the typed address replaces the origin's
        // page; its reader closes first. Asked again after it: the close
        // may have called back.
        host_.CloseReaderForAddressBarNavigation(shell);
        if (host_.Tabs() && host_.PresentedBrowser(shell) == browser) {
          host_.Tabs()->Navigate(browser, ForFramework(text));
        }
      }
    }
  }
  // The calls above may have called the client back.
  if (!host_.HasWindow(shell)) {
    return;
  }
  StopQuery(shell);
  // The shell page's bar learns it is closed: a press on the bar that closed
  // the panel is then not a request to open it again (Mac: the bar toggles
  // an open panel closed, SpaceSessionController+Actions.swift:227-230).
  host_.PostToShellPage(shell, MakeAddressPanelStateMessage(false));
  if (!submitted && result.reason == DismissReason::kOutsideClick) {
    // As Mac (SpaceSessionController+Actions.swift:150-162,
    // OmniBoxContainerViewController.swift:190-262): the press that closed
    // the panel is the page's own real press (the overlay is the panel's box
    // only, rule 43). What it hit takes the keyboard as a click does. One
    // that takes none leaves it to the web content, as Escape does
    // (Mac hides both ways through hideOmniBox, :353-365). The client cannot
    // see where the press put it: the shell page decides. A press on the
    // shell page it saw itself; one in the page area (the web page, the
    // corner island over it) it is asked about after the hide, which gives
    // it the keyboard only if the press took none (rule 31).
    WindowPanel* state = Find(shell);
    if (state && state->pressed_page_area) {
      state->pressed_page_area = false;
      host_.PostTask(&AddressPanelUi::RunClosedByPressTask,
                     new PostedAfterHide{this, shell, browser}, 0);
    }
    return;
  }
  // An overview still shown covers the web content and its overlay keeps the
  // keyboard: Escape is then the overview's.
  if (!host_.OverviewGroup(shell).empty()) {
    return;
  }
  // The keyboard goes back to the web content (Mac focusWebContent), unless
  // the panel was closed by something that moves it anyway.
  if (!submitted) {
    switch (result.reason) {
      case DismissReason::kReplaced:
      case DismissReason::kWindowClosing:
      case DismissReason::kPageReloaded:
      case DismissReason::kDeactivated:
      case DismissReason::kSpaceSwitch:
        return;
      default:
        break;
    }
  }
  // From a later task: the manager hides the overlay after this callback, and
  // the hide would take the keyboard back to where it was.
  host_.PostTask(&AddressPanelUi::RunFocusTask,
                 new PostedAfterHide{this, shell, browser}, 0);
}

void AddressPanelUi::NavigatePeek(phi_framework::ShellId shell,
                                  int64_t browser,
                                  int64_t peek,
                                  const OverlayResult& result,
                                  bool picked,
                                  const std::string& text) {
  // Asked now: the engine's call above may have called the client back. A
  // Peek closed, replaced or no longer shown drops what was aimed at it,
  // never handing it to the opener or to another Peek (Mac
  // OmniBoxViewModel.swift:770-779).
  if (host_.ShownPeek(shell) != peek ||
      host_.PresentedBrowser(shell) != browser || !host_.Tabs()) {
    std::fprintf(stderr,
                 "[PhiClient] address panel: a submission for a Peek no "
                 "longer shown is dropped\n");
    return;
  }
  std::string target = text;
  if (picked) {
    // Chromium opens a line in the opener's active tab: the row's url is
    // navigated in the Peek instead (Mac :641-658), from the set the panel
    // showed; a row with no url is the typed text.
    const WindowPanel* state = Find(shell);
    const std::optional<std::string> url =
        state ? OmniboxMatchUrl(state->last_results, result.line)
              : std::nullopt;
    if (!url) {
      std::fprintf(stderr,
                   "[PhiClient] address panel: row %d is not in the held "
                   "results\n",
                   result.line);
      return;
    }
    target = url->empty() ? result.text : *url;
  }
  // Empty text does nothing (OmniBoxViewModel.swift:483-506).
  if (!TrimSpaces(target).empty()) {
    host_.Tabs()->Navigate(peek, ForFramework(target));
  }
}

std::string AddressPanelUi::PageForNewTab(phi_framework::ShellId shell,
                                          const std::string& text) const {
  return host_.KeepsProfileData(shell) ? std::string() : BrowserPageUrl(text);
}

void AddressPanelUi::OpenInGroup(phi_framework::ShellId shell,
                                 int64_t browser,
                                 const std::string& group,
                                 const OverlayResult& result,
                                 bool picked,
                                 const std::string& text) {
  const std::vector<TabItem> before = host_.RawTabs(shell);
  // Cleared first, as Mac does. That calls out (ADR 0001): the window and the
  // backend are asked again.
  host_.CloseOverview(shell);
  TabBackend* tabs = host_.Tabs();
  if (!tabs || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  // The framework delivers the strip's changes after this whole task, so the
  // page never sees the tab outside the group.
  int32_t opened = 0;
  if (picked) {
    // A picked row opens in a new tab, also one asking to switch to its open
    // tab (:603-607). The tab it made is the new active one.
    TabsSnapshot now;
    if (tabs->OpenOmniboxMatch(browser, result.line,
                               OmniboxDisposition::kNewForegroundTab) &&
        tabs->Snapshot(browser, &now)) {
      for (const TabItem& item : now.items) {
        if (item.active && std::none_of(before.begin(), before.end(),
                                        [&item](const TabItem& old) {
                                          return old.id == item.id;
                                        })) {
          opened = item.id;
        }
      }
    }
  } else if (const std::string page = PageForNewTab(shell, text);
             !page.empty()) {
    // Not the group's when the page opened in another window.
    const int32_t tab = tabs->OpenTab(browser, page);
    TabsSnapshot now;
    if (tabs->Snapshot(browser, &now) &&
        std::any_of(now.items.begin(), now.items.end(),
                    [tab](const TabItem& item) { return item.id == tab; })) {
      opened = tab;
    }
  } else {
    // As a bound tab's submission: a blank tab, then the text in it.
    opened = tabs->OpenTab(browser, kBlankPage);
    if (opened != 0) {
      tabs->Navigate(browser, ForFramework(text));
    }
  }
  if (opened != 0) {
    host_.PutTabFirstInGroup(browser, group, opened);
  }
}

void AddressPanelUi::OnOmniboxRequest(phi_framework::ShellId shell,
                                      const OmniboxRequest& request) {
  WindowPanel* state = Find(shell);
  TabBackend* tabs = host_.Tabs();
  if (!state || !tabs) {
    return;
  }
  switch (request.kind) {
    case OmniboxRequest::Kind::kQuery: {
      // The Browser of the Space the window shows now (the one a Space switch
      // would have closed the panel for).
      const int64_t presented = host_.PresentedBrowser(shell);
      if (presented == 0) {
        return;
      }
      // Before the call: a result set may come back inside it.
      state->query_browser = presented;
      state->last_results.clear();
      tabs->StartOmniboxQuery(presented, request.text, request.prevent_inline);
      break;
    }
    case OmniboxRequest::Kind::kStop:
      StopQuery(shell);
      break;
    case OmniboxRequest::Kind::kDelete:
      if (state->query_browser != 0) {
        tabs->DeleteOmniboxMatch(state->query_browser, request.line);
      }
      break;
  }
}

void AddressPanelUi::StopQuery(phi_framework::ShellId shell) {
  WindowPanel* state = Find(shell);
  if (!state || state->query_browser == 0) {
    return;
  }
  const int64_t browser = state->query_browser;
  state->query_browser = 0;
  state->last_results.clear();
  if (TabBackend* tabs = host_.Tabs()) {
    tabs->StopOmniboxQuery(browser);
  }
}

void AddressPanelUi::OnOmniboxResults(int64_t browser, const char* json) {
  const phi_framework::ShellId shell = host_.ShellOfBrowser(browser);
  const WindowPanel* state = shell == 0 ? nullptr : Find(shell);
  if (!state || !json || state->query_browser != browser) {
    return;
  }
  // The framework answers each query twice with the same set; once is enough
  // (and nothing flickers).
  if (state->last_results == json) {
    return;
  }
  if (host_.Overlay().PostOmniboxResults(shell, json)) {
    // Looked up again: the post may have called the client back.
    if (WindowPanel* still = Find(shell)) {
      still->last_results = json;
    }
  }
}

void AddressPanelUi::OnShownPeekChanged(phi_framework::ShellId shell) {
  const WindowPanel* state = Find(shell);
  if (!state || state->peek == 0) {
    // No panel, or one opened with no Peek: it stays, as Mac's stays when
    // another opener's Peek changes (OmniBoxViewModel.swift:330-347).
    return;
  }
  const int64_t peek = state->peek;
  const uint32_t panel = state->panel;
  // Asked before any write, and the record looked up again after (ADR
  // 0001): either answer may call back.
  const bool open = host_.Overlay().InputPanelOpen(shell);
  const bool still_shown = open && host_.ShownPeek(shell) == peek;
  WindowPanel* again = Find(shell);
  if (still_shown || !again || again->peek != peek) {
    return;
  }
  // Mac OmniBoxViewModel.swift:330-347: the Peek closed, was replaced or
  // left the screen under the panel; a submission must not fall through to
  // the opener. Cleared before the call, whose callback runs inside it.
  again->peek = 0;
  again->panel = 0;
  if (open) {
    std::fprintf(
        stderr, "[PhiClient] address panel: its Peek went, the panel closes\n");
    host_.Overlay().CloseInputPanel(shell, panel);
  }
}

void AddressPanelUi::NotePress(phi_framework::ShellId shell,
                               int32_t x,
                               int32_t y) {
  WindowPanel* state = Find(shell);
  if (!state) {
    return;
  }
  const OverlayRect area = host_.Overlay().ContentArea(shell);
  state->pressed_page_area = host_.Overlay().InputPanelOpen(shell) &&
                             x >= area.x && x < area.x + area.width &&
                             y >= area.y && y < area.y + area.height;
}

void AddressPanelUi::ForgetWindow(phi_framework::ShellId shell) {
  windows_.erase(shell);
}

void AddressPanelUi::RunFocusTask(void* context) {
  std::unique_ptr<PostedAfterHide> posted(
      static_cast<PostedAfterHide*>(context));
  ShellFeatureHost& host = posted->panel->host_;
  if (host.HasWindow(posted->shell) &&
      host.PresentedBrowser(posted->shell) == posted->browser) {
    host.FocusPresentedInstance(posted->shell);
  }
}

void AddressPanelUi::RunClosedByPressTask(void* context) {
  std::unique_ptr<PostedAfterHide> posted(
      static_cast<PostedAfterHide*>(context));
  ShellFeatureHost& host = posted->panel->host_;
  if (host.HasWindow(posted->shell) &&
      host.PresentedBrowser(posted->shell) == posted->browser) {
    host.PostToShellPage(posted->shell, MakeAddressPanelClosedByPressMessage());
  }
}

}  // namespace phi_client
