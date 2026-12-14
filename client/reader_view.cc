// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_view.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/i18n.h"
#include "client/json_write.h"
#include "client/overlay_content.h"
#include "client/reader_json.h"

namespace phi_client {

// Mac references (phibrowser-mac f616b194): BR is Sources/States/
// BrowserState+Reader.swift, BS Sources/States/BrowserState.swift, RB
// Sources/States/ReaderExtensionBridge.swift.

ReaderView::ReaderView(ReaderViewPort& port) : port_(port) {}

void ReaderView::Toggle(const ReaderTarget& target) {
  if (target.tab == 0) {
    return;
  }
  // BR:103-106: the target's reader is open: close it.
  const auto reader = readers_.find(target.tab);
  if (reader != readers_.end()) {
    Close(reader->second, /*keyboard_in_panel=*/false);
    return;
  }
  // BR:112-114, BS:4965-4968: a press while the open is under way is
  // swallowed.
  if (RequestWaits(target.tab)) {
    return;
  }
  Open(target);
}

void ReaderView::Enter(const ReaderTarget& target) {
  // BR:68-90 handleOpenReaderView: the right-click row only opens.
  if (target.tab == 0 || readers_.count(target.tab) != 0 ||
      active_.count(target.tab) != 0) {
    return;
  }
  // BR:84, BS:4965-4968: a request under way swallows it.
  if (RequestWaits(target.tab)) {
    return;
  }
  Open(target);
}

bool ReaderView::RequestWaits(int32_t tab) {
  const auto request = requests_.find(tab);
  if (request == requests_.end()) {
    return false;
  }
  if (port_.NowMs() - request->second.at_ms < kReaderOpenLimitMs) {
    return true;
  }
  // A request past the limit is replaced.
  TakeRequest(tab);
  return false;
}

void ReaderView::Open(const ReaderTarget& target) {
  CloseRefusal(target.shell);
  if (target.incognito) {
    // A difference from Mac: the extension runs in
    // the normal profile and would put the off-the-record page into a
    // normal window (measured): it is not asked.
    Notice(target.shell, i18n::T("browser.readerView.unavailable"));
    return;
  }
  // Mac ReaderExtensionBridge.open (RB:329-332): the tab id only.
  if (!port_.Broadcast("reader.open",
                       WriteJson(base::DictValue().Set("tabId", target.tab)))) {
    // Windows phi_reader.cc:417-423: nobody received it; no request
    // is kept.
    Notice(target.shell, i18n::T("browser.readerView.unavailable"));
    return;
  }
  // BS:4910-4934: the request and the notice that covers it, for as long
  // as the request lives (the notice's own timeout).
  Request request;
  request.at_ms = port_.NowMs();
  request.shell = target.shell;
  request.window = target.window;
  NoticeSpec notice;
  notice.text = std::string(i18n::T("browser.readerView.preparing"));
  notice.timeout_ms = static_cast<int>(kReaderOpenLimitMs);
  request.notice = port_.ShowNotice(target.shell, notice);
  requests_[target.tab] = request;
}

bool ReaderView::ReaderActive(int32_t tab) const {
  return active_.count(tab) != 0;
}

void ReaderView::OnState(const std::string& payload_json) {
  // RB:113-146.
  const std::optional<ReaderStateReport> report = ReadReaderState(payload_json);
  if (!report || report->tab_id <= 0 || report->tab_id > INT32_MAX) {
    return;
  }
  const auto tab = static_cast<int32_t>(report->tab_id);
  if (report->active) {
    active_.insert(tab);
  } else {
    active_.erase(tab);
  }
  if (report->active || !report->error) {
    return;
  }
  // A refused open: the request goes with its notice, and the refusal is
  // said in the Phi window the request came from.
  const std::optional<Request> request = TakeRequest(tab);
  if (!request) {
    return;
  }
  const std::string& error = *report->error;
  Notice(request->shell,
         error == "no_article_detected" || error == "below_coverage_floor"
             ? i18n::T("browser.readerView.noArticleFound")
             : i18n::T("browser.readerView.unavailable"));
}

void ReaderView::OnPanelCreated(int64_t panel,
                                phi_framework::ShellId shell,
                                int64_t origin_window,
                                int32_t origin_tab) {
  Panel& record = panels_[panel];
  record.shell = shell;
  record.origin_window = origin_window;
  record.origin_tab = origin_tab;
}

bool ReaderView::IsPanel(int64_t window) const {
  return panels_.count(window) != 0;
}

void ReaderView::OnPanelChanged(int64_t panel,
                                const std::vector<PanelTab>& tabs) {
  const PanelTab* reader_page = nullptr;
  for (const PanelTab& tab : tabs) {
    if (tab.reader_origin != 0) {
      reader_page = &tab;
      break;
    }
  }
  const int32_t reader_origin = reader_page ? reader_page->reader_origin : 0;
  const auto it = panels_.find(panel);
  if (it == panels_.end()) {
    return;
  }
  if (!it->second.arrived) {
    Panel& record = it->second;
    // The reader page is not in it yet: the arrival is a later snapshot.
    if (reader_page && reader_origin == record.origin_tab) {
      record.reader_tab = reader_page->id;
      Arrive(panel, record);
    } else if (reader_origin != 0) {
      // A reader page of another origin: no request of this panel's origin
      // asked for it (BS:5076-5088 closes a reader tab without one).
      panels_.erase(it);
      port_.CloseBrowser(panel);
    }
    return;
  }
  JoinOthers(panel, tabs);
  if (reader_origin != 0) {
    return;
  }
  const auto again = panels_.find(panel);
  if (again == panels_.end()) {
    return;  // Closed meanwhile (a port call called back).
  }
  Panel& record = again->second;
  const auto left = std::find_if(
      tabs.begin(), tabs.end(),
      [&record](const PanelTab& tab) { return tab.id == record.reader_tab; });
  if (left != tabs.end()) {
    // BS:5147-5163: the reader page's tab shows another page. An
    // empty address and about:blank are no destination yet (BS:5151-5154).
    if (left->url.empty() || left->url == "about:blank") {
      return;
    }
    Adopt(panel, left->id, /*split_url=*/nullptr);
    return;
  }
  // The reader page left (its close control, its Esc); the
  // framework hid the panel already (shell header rule 57), and the
  // Browser that is left is the client's to close (Windows
  // phi_reader_panel.h BindSurfaceTab).
  // The keyboard goes back to the page (the user was in
  // the reader page, Mac ReaderPanelController.swift:212-228; on the
  // framework ade9fa22767a6 it was nowhere after the close otherwise).
  const int32_t origin = record.origin_tab;
  const phi_framework::ShellId shell = record.shell;
  panels_.erase(it);
  readers_.erase(origin);
  port_.CloseBrowser(panel);
  port_.FocusPresentedInstance(shell);
}

void ReaderView::JoinOthers(int64_t panel, const std::vector<PanelTab>& tabs) {
  // Mac: the reader page is a tab of the origin's own Browser, kept out of
  // the list, so a tab Chromium opens from it is a new tab of the window
  // (BS:3596-3788 handleNewTabFromChromium), placed by its opener
  // (BS:5434-5530, NativeTabDecisionEngine.swift:371-510). Here Chromium
  // opens it in the panel Browser: it joins the origin's Browser at once
  // and keeps its state. Only while the reader page's tab is in the panel:
  // once it has gone, what is left is Chromium's refill, no tab of the
  // user's.
  const auto it = panels_.find(panel);
  if (it == panels_.end() || !it->second.arrived) {
    return;
  }
  const int32_t reader_tab = it->second.reader_tab;
  const auto page = std::find_if(
      tabs.begin(), tabs.end(),
      [reader_tab](const PanelTab& t) { return t.id == reader_tab; });
  if (page == tabs.end()) {
    return;
  }
  // The reader page's tab followed a link in the same snapshot: it is
  // adopted next and the reader goes; it is not shown again.
  const bool reader_stays = page->reader_origin != 0;
  for (const PanelTab& tab : tabs) {
    if (tab.id == reader_tab) {
      continue;
    }
    // Looked up again each time: a port call may call back.
    const auto record = panels_.find(panel);
    if (record == panels_.end()) {
      return;
    }
    const Panel copy = record->second;
    const bool background = !tab.active;
    if (!port_.JoinTab(panel, tab.id, copy.origin_window, copy.origin_tab,
                       background ? copy.joined : std::vector<int32_t>(),
                       background)) {
      // Refused (the framework's agent gate in MoveTabToWindowById, or the
      // tab already gone): left where it is and tried again at the next
      // snapshot. A tab still in the panel when the reader closes closes
      // with it (a known gap).
      continue;
    }
    const auto after = panels_.find(panel);
    if (after == panels_.end()) {
      return;
    }
    if (!background) {
      // The origin left the screen; the framework hid the panel (shell
      // header rule 57). OnFocus shows it when the origin is back.
      after->second.shown = false;
      continue;
    }
    after->second.joined.push_back(tab.id);
    if (!reader_stays) {
      continue;
    }
    // The origin is the active tab again (JoinTab); the reader stays up and,
    // when its origin has the focus, keeps the keyboard (BS:4899-4905). On a
    // shown panel only the focus does anything (rule 57).
    const bool focus = port_.HasFocus(copy.origin_window, copy.origin_tab);
    const bool shown = port_.ShowPanel(copy.shell, panel, focus);
    const auto now = panels_.find(panel);
    if (now != panels_.end()) {
      now->second.shown = shown;
    }
  }
}

void ReaderView::Adopt(int64_t panel,
                       int32_t tab,
                       const std::string* split_url) {
  // BS:5164-5177 (expandReaderOverlayIntoTab): the record goes first, the
  // origin's reader with it (the menu's tick too: the reader page is gone
  // from the extension's view, whatever it reports later), then the tab
  // joins the origin's strip, active (adoptPeekTabIntoStrip activate: true).
  // For a split (BS:4677-4694) the same, then the link's new tab pairs with
  // it; Mac adopts without activating (:4691), the move here makes the
  // page the active tab until the link's tab takes over, which is also
  // what is left when no split forms (:4694-4702).
  const auto it = panels_.find(panel);
  if (it == panels_.end()) {
    return;
  }
  const Panel record = it->second;
  panels_.erase(it);
  readers_.erase(record.origin_tab);
  active_.erase(record.origin_tab);
  if (!port_.AdoptTab(panel, tab, record.origin_window, record.origin_tab)) {
    // A refused move leaves the page in the panel Browser, still shown: it
    // is hidden and closed with it, as if the reader page had gone (a
    // Linux choice; Mac's adoption cannot fail).
    port_.HidePanel(record.shell, panel);
  } else if (split_url) {
    port_.OpenLinkAsSplit(record.origin_window, tab, *split_url);
  }
  // The panel Browser is empty now (or holds the page that could not move);
  // it is the client's to close (shell header rule 57). The framework hid
  // the panel when the tab left it; the keyboard goes to the page in front:
  // the adopted tab (Mac focuses it, BS:4456-4500), or the link's pane of
  // a split (Mac: "the link's new tab takes focus", BS:4689-4690).
  port_.CloseBrowser(panel);
  port_.FocusPresentedInstance(record.shell);
}

bool ReaderView::OpenLinkAsSplit(int64_t panel,
                                 int32_t tab,
                                 const std::string& url) {
  // BS:4677-4685: only a presented reader's own page; anything else is no
  // surface of Reader View.
  const auto it = panels_.find(panel);
  if (it == panels_.end() || !it->second.arrived ||
      it->second.reader_tab != tab) {
    return false;
  }
  Adopt(panel, tab, &url);
  return true;
}

bool ReaderView::CloseForBackForward(int32_t focused_tab) {
  // BS:5210-5219: only the focused tab's open reader; the caller skips the
  // navigation. The keyboard goes back to the origin's page (the
  // press may come from the shell page's button).
  const auto reader = readers_.find(focused_tab);
  if (focused_tab == 0 || reader == readers_.end()) {
    return false;
  }
  Close(reader->second, /*keyboard_in_panel=*/true);
  return true;
}

void ReaderView::CloseForAddressBarNavigation(int32_t origin_tab) {
  // BS:5197-5208: guarded by the reader record: a waiting request is left.
  const auto reader = readers_.find(origin_tab);
  if (origin_tab != 0 && reader != readers_.end()) {
    Close(reader->second, /*keyboard_in_panel=*/false);
  }
}

void ReaderView::Arrive(int64_t panel, Panel& record) {
  // BS:5060-5091: the reader page of a request under the limit whose origin
  // is still there is shown; any other is closed. The notice goes either
  // way (BS:5076).
  const std::optional<Request> request = TakeRequest(record.origin_tab);
  if (!request || port_.NowMs() - request->at_ms >= kReaderOpenLimitMs ||
      record.shell == 0) {
    panels_.erase(panel);
    port_.CloseBrowser(panel);
    return;
  }
  record.arrived = true;
  readers_[record.origin_tab] = panel;
  // BS:4899-4905: with the keyboard when the origin has the focus.
  // A refusal leaves it hidden but its origin's reader: the framework never
  // shows a panel by itself (rule 57), OnFocus shows it again.
  const bool focus = port_.HasFocus(record.origin_window, record.origin_tab);
  const phi_framework::ShellId shell = record.shell;
  const bool shown = port_.ShowPanel(shell, panel, focus);
  // `record` may be gone: ShowPanel may call back.
  const auto it = panels_.find(panel);
  if (it != panels_.end()) {
    it->second.shown = shown;
  }
}

void ReaderView::CloseFromPanel(int64_t panel) {
  const auto it = panels_.find(panel);
  if (it != panels_.end() && it->second.arrived) {
    Close(panel, /*keyboard_in_panel=*/true);
  }
}

void ReaderView::Close(int64_t panel, bool keyboard_in_panel) {
  const auto it = panels_.find(panel);
  if (it == panels_.end()) {
    return;
  }
  const Panel record = it->second;
  panels_.erase(it);
  readers_.erase(record.origin_tab);
  // Hidden first: the keyboard, if it was in the panel, goes back to the
  // page under it (rule 57), as Mac's dismiss gives it back only when the
  // panel had it (ReaderPanelController.swift:212-228).
  port_.HidePanel(record.shell, panel);
  port_.CloseBrowser(panel);
  if (keyboard_in_panel) {
    port_.FocusPresentedInstance(record.shell);
  }
}

std::optional<ReaderView::Origin> ReaderView::OriginOf(int64_t panel) const {
  const auto it = panels_.find(panel);
  if (it == panels_.end() || !it->second.arrived) {
    return std::nullopt;
  }
  return Origin{it->second.shell, it->second.origin_window,
                it->second.origin_tab};
}

int64_t ReaderView::ReaderOf(int32_t origin_tab) const {
  const auto it = readers_.find(origin_tab);
  return it == readers_.end() ? 0 : it->second;
}

void ReaderView::OnFocus(phi_framework::ShellId shell,
                         int64_t window,
                         int32_t focused_tab,
                         const std::vector<int32_t>& on_screen) {
  Focus now;
  now.window = window;
  now.tab = focused_tab;
  now.on_screen = on_screen;
  Focus& before = focus_[shell];
  const bool changed = !(before == now);
  before = now;
  // Collected first: ShowPanel may call back (a panel closing meanwhile).
  std::vector<int64_t> to_show;
  for (auto& [panel, record] : panels_) {
    if (record.shell != shell || !record.arrived) {
      continue;
    }
    if (changed) {
      // What showed it before may have left the screen since (the framework
      // hides by itself and does not say so, shell header rule 57).
      record.shown = false;
    }
    const bool on = window != 0 && record.origin_window == window &&
                    std::find(on_screen.begin(), on_screen.end(),
                              record.origin_tab) != on_screen.end();
    if (on && !record.shown) {
      to_show.push_back(panel);
    }
  }
  for (const int64_t panel : to_show) {
    const auto it = panels_.find(panel);
    if (it == panels_.end()) {
      continue;
    }
    // Mac readerOverlayTakesFocus (BrowserState.swift:4899-4905).
    const bool focus = it->second.origin_tab == focused_tab;
    const bool shown = port_.ShowPanel(shell, panel, focus);
    const auto again = panels_.find(panel);
    if (again != panels_.end()) {
      again->second.shown = shown;
    }
  }
}

void ReaderView::OnWindowTabs(int64_t window,
                              const std::vector<int32_t>& tabs) {
  const auto gone = [&tabs](int32_t tab) {
    return std::find(tabs.begin(), tabs.end(), tab) == tabs.end();
  };
  DropRequestsOf(window, gone);
  // BS:4771-4792, :6225-6231: a reader goes with its origin when
  // the origin leaves its Browser's tab list for any reason (closed, moved
  // to another Space or Phi window); it does not follow. Collected first:
  // Close calls out.
  std::vector<int64_t> closing;
  for (const auto& [panel, record] : panels_) {
    if (record.arrived && record.origin_window == window &&
        gone(record.origin_tab)) {
      closing.push_back(panel);
    }
  }
  for (const int64_t panel : closing) {
    Close(panel, /*keyboard_in_panel=*/false);
  }
}

void ReaderView::OnBrowserClosing(int64_t window) {
  const auto panel = panels_.find(window);
  if (panel != panels_.end()) {
    readers_.erase(panel->second.origin_tab);
    panels_.erase(panel);
    return;
  }
  DropRequestsOf(window, [](int32_t) { return true; });
  // BS:5223-5231 (teardownReaderOverlayForWindowClose): the origin Browser's
  // readers are forgotten; the framework closes their panel Browsers after
  // this call (shell header rule 57).
  for (auto it = panels_.begin(); it != panels_.end();) {
    if (it->second.origin_window == window) {
      const auto reader = readers_.find(it->second.origin_tab);
      if (reader != readers_.end() && reader->second == it->first) {
        readers_.erase(reader);
      }
      it = panels_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto it = focus_.begin(); it != focus_.end();) {
    it = it->second.window == window ? focus_.erase(it) : std::next(it);
  }
}

void ReaderView::DropRequestsOf(int64_t window,
                                const std::function<bool(int32_t)>& gone) {
  // Collected first: TakeRequest closes a notice, which may call back.
  std::vector<int32_t> tabs;
  for (const auto& [tab, request] : requests_) {
    if (request.window == window && gone(tab)) {
      tabs.push_back(tab);
    }
  }
  for (const int32_t tab : tabs) {
    TakeRequest(tab);
  }
}

std::optional<ReaderView::Request> ReaderView::TakeRequest(int32_t tab) {
  const auto it = requests_.find(tab);
  if (it == requests_.end()) {
    return std::nullopt;
  }
  const Request request = it->second;
  requests_.erase(it);
  if (request.notice != 0) {
    port_.CloseNotice(request.shell, request.notice);
  }
  return request;
}

void ReaderView::Notice(phi_framework::ShellId shell, std::string_view text) {
  CloseRefusal(shell);
  NoticeSpec notice;
  notice.text = std::string(text);
  notice.timeout_ms = kReaderRefusalNoticeMs;
  const uint32_t id = port_.ShowNotice(shell, notice);
  if (id != 0) {
    refusals_[shell] = id;
  }
}

void ReaderView::CloseRefusal(phi_framework::ShellId shell) {
  // The module's own earlier refusal of this Phi window
  // goes before another Reader notice is shown there (the overlay stacks
  // notices; a refusal lasts 3 s). One the user dismissed or that
  // timed out meanwhile is closed again: a no-op (ids are not reused).
  const auto it = refusals_.find(shell);
  if (it == refusals_.end()) {
    return;
  }
  const uint32_t id = it->second;
  refusals_.erase(it);
  port_.CloseNotice(shell, id);
}

}  // namespace phi_client
