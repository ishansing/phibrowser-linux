// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ADDRESS_PANEL_UI_H_
#define CLIENT_ADDRESS_PANEL_UI_H_

#include <cstdint>
#include <map>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_port.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"

namespace phi_client {

// The address bar's input panel of the Phi windows:
// the panel that opens under the sidebar's address bar, centred for Ctrl+L
// or for a new tab, its suggestion query, and what a submitted text or a
// picked line does. Mac: SideAddressBar.swift:641-644 (click),
// SpaceSessionController+Actions.swift:109-115 (Ctrl+L centred, click
// anchored), OmniBoxContainerViewController.swift:484-519 and :737-785
// (placement), OmniBoxViewModel.swift:483-506 and URLProcessor.swift:21-22
// (submit, phi:// to chrome://).
//
// While the window shows a group's overview the panel opens empty and
// what is submitted, typed or a picked row, opens a new tab as that group's
// first member; the tab behind the overview is not navigated (Mac
// OmniBoxViewModel.swift:95-97, :425-433, :603-607, :708-712).
//
// It owns its state per Phi window (the query and the owed new-tab panel),
// made when a live window first needs it and dropped by ForgetWindow. It
// keeps no reference to that state across a call out (the tab backend, the
// commands, the host, the overlay): after each it looks the window up again
// by its shell id (ADR 0001). Whether a new tab opens this panel or a tab is
// the controller's choice (the "New tab behavior" setting); it then calls
// OpenForNewTab or OpenForEmptiedWindow.
class AddressPanelUi {
 public:
  // `host` outlives the module.
  explicit AddressPanelUi(ShellFeatureHost& host);
  AddressPanelUi(const AddressPanelUi&) = delete;
  AddressPanelUi& operator=(const AddressPanelUi&) = delete;

  // The page's address_panel action: opens the panel for the Browser the
  // window presents, under the bar (`request` has a width) or centred in the
  // page area (Ctrl+L), with the bar's text.
  void Open(phi_framework::ShellId shell, const PageAction& request);
  // A new tab asked for with "New tab behavior" Omnibox: the centred, empty
  // panel whose submission opens a new tab (Mac toggleOmniBox(fromAddressBar:
  // false), Actions.swift:135-206, OmniBoxContainerViewController.swift:
  // 264-285).
  void OpenForNewTab(phi_framework::ShellId shell);
  // The window just emptied and the controller found it still due (Mac
  // openOmniBoxForEmptyWindowIfConfigured, Actions.swift:37-63): nothing
  // while a panel is open; owed while the page has not reported the content
  // area (a window just made, :50-53); else the new-tab panel.
  void OpenForEmptiedWindow(phi_framework::ShellId shell);
  // Whether the new-tab panel was owed; it is no longer (the page reported
  // a content area).
  bool TakeOwedPanel(phi_framework::ShellId shell);
  // Whether the window's panel is open (Ctrl+L with it open closes it, Mac
  // toggleOmniBox, Actions.swift:227-230).
  bool IsOpen(phi_framework::ShellId shell);
  // Ctrl+L: tells the page to focus its address bar, whose answer is the
  // address_panel action; nothing unless `window_id` is the Browser the
  // window presents.
  void FocusAddressBar(phi_framework::ShellId shell, int64_t window_id);

  // What the open panel's page asks about its suggestions (the panel's
  // channel, given when it opens).
  void OnOmniboxRequest(phi_framework::ShellId shell,
                        const OmniboxRequest& request);
  // A result set of the query running in the Browser `browser`
  // (PhiFrameworkDelegate::OnOmniboxResults): to the panel when its query
  // runs there; anything else is dropped. `json` is copied.
  void OnOmniboxResults(int64_t browser, const char* json);

  // The Peek the window shows changed (Peek's notice): a panel opened
  // over a Peek that is no longer the one shown closes (Mac OmniBoxViewModel.
  // swift:330-347); one opened with no Peek stays.
  void OnShownPeekChanged(phi_framework::ShellId shell);

  // The framework reported a press outside the overlay at (`x`, `y`) in the
  // client area (rule 43), before the overlay hears of it: whether it was in
  // the page area while the panel is open.
  void NotePress(phi_framework::ShellId shell, int32_t x, int32_t y);
  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

 private:
  struct WindowPanel {
    // The suggestion query: the Browser it runs in (0: none runs)
    // and the last result set handed to the panel (the framework says each
    // set twice).
    int64_t query_browser = 0;
    std::string last_results;
    // The new-tab panel is due over an emptied window whose content area the
    // page has not reported yet; it opens with the first content_rect.
    bool new_tab_panel_owed = false;
    // The open panel's subject when it is a Peek (0: none) and that
    // panel's overlay id, to close it when the Peek goes.
    int64_t peek = 0;
    uint32_t panel = 0;
    // The press NotePress saw last was in the page area with the panel open:
    // if it closes the panel, the shell page is asked after the hide.
    bool pressed_page_area = false;
  };
  // The tasks the panel's end posts, run after the overlay hid (the hide
  // gives the keyboard to where it was before the panel opened): the
  // keyboard goes back to the web content, or the shell page is asked
  // (RunClosedByPressTask).
  struct PostedAfterHide {
    AddressPanelUi* panel;
    phi_framework::ShellId shell;
    int64_t browser;
  };

  // The state of the live window `shell`, made on first need; null when the
  // host has no such window. Never kept across a call out.
  WindowPanel* Find(phi_framework::ShellId shell);
  // `new_tab`: opened for a new tab: what is submitted opens in a new tab,
  // whatever the active tab is.
  void OpenPanel(phi_framework::ShellId shell,
                 const PageAction& request,
                 bool new_tab);
  // `peek`: the Peek shown over `browser` when the panel opened (0: none),
  // which a submission navigates.
  void OnResult(phi_framework::ShellId shell,
                int64_t browser,
                int64_t peek,
                const OverlayResult& result,
                bool new_tab,
                bool over_overview);
  // The address a new tab asked for with `text` is opened at, instead of
  // blank with the text navigated in it: a browser page in a window that is
  // off the record, "" otherwise. Chromium opens some of those pages (history,
  // settings) only in a window of the original profile: opened at the address,
  // the tab is made there (as Mac's createOrdinaryTab, BrowserState.swift:6880,
  // with the framework's tabs_proxy.cc:1107-1133) and no blank one stays here.
  // Which pages those are is the framework's to know.
  std::string PageForNewTab(phi_framework::ShellId shell,
                            const std::string& text) const;
  // A submission over a group's overview: clears it and opens the picked row
  // (`result.line`) or `text` as the first member of `group` of the Browser
  // `browser`.
  void OpenInGroup(phi_framework::ShellId shell,
                   int64_t browser,
                   const std::string& group,
                   const OverlayResult& result,
                   bool picked,
                   const std::string& text);
  // A submission aimed at the Peek `peek` shown over `browser` (Mac
  // OmniBoxViewModel.swift:641-658, :770-779): navigates it in place to the
  // picked row's url (`result.line`, read from the held result set; an
  // empty url: the typed text) or to `text`; dropped when `peek` is no
  // longer the Peek the window shows.
  void NavigatePeek(phi_framework::ShellId shell,
                    int64_t browser,
                    int64_t peek,
                    const OverlayResult& result,
                    bool picked,
                    const std::string& text);
  // Ends the window's running suggestion query, if any.
  void StopQuery(phi_framework::ShellId shell);
  static void RunFocusTask(void* context);
  // Posts address_panel_closed_by_press to the shell page.
  static void RunClosedByPressTask(void* context);

  ShellFeatureHost& host_;
  std::map<phi_framework::ShellId, WindowPanel> windows_;
};

}  // namespace phi_client

#endif  // CLIENT_ADDRESS_PANEL_UI_H_
