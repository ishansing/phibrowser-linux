// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_VIEW_H_
#define CLIENT_READER_VIEW_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"

namespace phi_client {

// How long an open request waits for its panel,
// Mac's readerOverlayOpenTTLSeconds (BrowserState.swift:4922-4934, :4965-4968,
// :5076-5078). Kept as the time the request went out and compared when it is
// read; nothing runs when it passes.
inline constexpr int64_t kReaderOpenLimitMs = 30000;

// The refusal notices' timeout (overlay NoticeSpec::timeout_ms):
// Mac's OverlayToastCenter.defaultDuration, 3 s
// (OverlayToastCenter.swift:25; BrowserState.swift:4940-4942,
// ReaderExtensionBridge.swift:137-145). The notice's own timeout: nothing
// of the module runs when it passes.
inline constexpr int kReaderRefusalNoticeMs = 3000;

// What Reader View needs of the framework, the shell host and the overlay
// (LinuxShellController's adapter; a test's fake). UI thread.
class ReaderViewPort {
 public:
  virtual ~ReaderViewPort() = default;
  // A monotonic clock in milliseconds (a change of the
  // system time does not age a request).
  virtual int64_t NowMs() = 0;
  // PhiFramework::BroadcastToExtensions (phi_framework_api.h:1612-1619):
  // false when nobody could receive it.
  virtual bool Broadcast(const std::string& type,
                         const std::string& payload_json) = 0;
  // The overlay's notices (OverlayManager::ShowNotice / CloseNotice): the id
  // of the notice shown in `shell`'s Phi window, 0 for none.
  virtual uint32_t ShowNotice(phi_framework::ShellId shell,
                              const NoticeSpec& notice) = 0;
  virtual void CloseNotice(phi_framework::ShellId shell, uint32_t id) = 0;
  // The shell host's panel calls (phi_linux_shell_api.h rule 57) and
  // FocusPresentedInstance (rule 25).
  virtual bool ShowPanel(phi_framework::ShellId shell,
                         int64_t panel,
                         bool focus) = 0;
  virtual void HidePanel(phi_framework::ShellId shell, int64_t panel) = 0;
  virtual void FocusPresentedInstance(phi_framework::ShellId shell) = 0;
  // Closes a Browser (PhiFramework::CloseBrowserWindow).
  virtual void CloseBrowser(int64_t window_id) = 0;
  // Makes `tab`, the reader page's tab that left the reader page, a normal
  // tab of the origin's Browser `origin_window`: moved out of the panel
  // Browser `panel` (MoveTabToWindowById), the active tab, standing right
  // after `origin_tab`. False when it could
  // not be moved.
  virtual bool AdoptTab(int64_t panel,
                        int32_t tab,
                        int64_t origin_window,
                        int32_t origin_tab) = 0;
  // Makes `tab`, a tab Chromium opened in the panel Browser `panel` that is
  // not its reader page, a tab of the origin's Browser
  // `origin_window` (MoveTabToWindowById), in `origin_tab`'s group, placed
  // as a link the origin opened: right after it, a background one after
  // those of `earlier` (the background tabs this reader joined before)
  // that still follow it. `background`: `origin_tab` is made the active tab
  // again (the move made `tab` the active one). False when it could not be
  // moved.
  virtual bool JoinTab(int64_t panel,
                       int32_t tab,
                       int64_t origin_window,
                       int32_t origin_tab,
                       const std::vector<int32_t>& earlier,
                       bool background) = 0;
  // Opens `url` in a new tab of `window` that pairs with `partner` as a
  // split, the new tab on the right and active (OpenNewTabAsSplit in
  // tab_backend.h, Mac openNewTabAsSplit).
  virtual void OpenLinkAsSplit(int64_t window,
                               int32_t partner,
                               const std::string& url) = 0;
  // Whether `tab` is the focused tab of its Phi window: the active tab of
  // `window`, which that Phi window presents (Mac focusingTab,
  // BrowserState.swift:4899-4905).
  virtual bool HasFocus(int64_t window, int32_t tab) = 0;
};

// The tab a toggle acts on (Mac readerViewTarget,
// BrowserState.swift:4825-4831): the focused tab of a Phi window.
struct ReaderTarget {
  phi_framework::ShellId shell = 0;
  // The Browser that holds the tab.
  int64_t window = 0;
  // Its session tab id (what the extension calls a tab id); 0: none.
  int32_t tab = 0;
  // The Browser is off the record (an incognito Phi window or an Incognito
  // Space).
  bool incognito = false;
};

// Reader View for the user: the toggle, the preparing notice, a broadcast
// nobody received, a refusal, the panel's arrival and the reader's close by
// the toggle and by the reader page itself.
// Per origin tab it keeps the pending open request (a time stamp, at most
// one), the panel, and whether the extension reports Reader as active.
//
// The panel is the Browser the framework moved the extension's reader page
// into (shared ABI WindowKind::kReaderPanel); the client shows, hides and
// closes it (shell header rule 57).
class ReaderView {
 public:
  // `port` outlives the module.
  explicit ReaderView(ReaderViewPort& port);
  ReaderView(const ReaderView&) = delete;
  ReaderView& operator=(const ReaderView&) = delete;

  // The menu row and Ctrl+Alt+R (Mac BrowserState+Reader.swift:
  // 100-120): closes the target's reader; else does nothing while a request
  // younger than kReaderOpenLimitMs waits; else asks the extension, or, off
  // the record, says at once that it is unavailable.
  void Toggle(const ReaderTarget& target);

  // The page's own menu row "Open in reading mode" (Mac
  // BrowserState+Reader.swift:68-90 handleOpenReaderView): enters, never
  // toggles. Nothing while the target's reader is open, the extension
  // reports it active, or a request younger than kReaderOpenLimitMs waits;
  // else the toggle's open.
  void Enter(const ReaderTarget& target);

  // The menu row's tick: the extension's last reader.state for `tab` said
  // active (Mac AppController+Menu.swift:3749-3756, ReaderExtensionBridge.
  // swift:120-123).
  bool ReaderActive(int32_t tab) const;

  // A reader.state from Mirage (the channel checked the sender), its payload
  // as sent.
  void OnState(const std::string& payload_json);

  // The framework announced a panel Browser (OnBrowserWindowCreated,
  // kReaderPanel) for `origin_tab` of `origin_window`, held by `shell` (0:
  // the origin's Phi window is unknown). Nothing is shown here: the reader
  // page is moved in after the announcement (shell header rule 57).
  void OnPanelCreated(int64_t panel,
                      phi_framework::ShellId shell,
                      int64_t origin_window,
                      int32_t origin_tab);
  bool IsPanel(int64_t window) const;
  // A tab of a panel Browser's snapshot: its session id, the origin it is
  // the reader page of (its surface is kReader; 0 when it is not), and the
  // address it shows.
  struct PanelTab {
    int32_t id = 0;
    int32_t reader_origin = 0;
    std::string url;
    // The panel Browser's active tab.
    bool active = false;
  };
  // A snapshot of a panel Browser (OnWindowChanged), its tabs in strip
  // order. The first snapshot with the reader page is the arrival.
  // After it, while the reader page's tab is there, every other tab joins
  // the origin's Browser (ReaderViewPort::JoinTab; a background
  // one leaves the reader shown). Then: the reader page's tab showing another
  // page that is not empty and not about:blank is a link the user followed:
  // the tab is adopted (ReaderViewPort::AdoptTab) and the reader no
  // longer counts; the reader page's tab gone (the page's own close and Esc)
  // closes the panel Browser.
  void OnPanelChanged(int64_t panel, const std::vector<PanelTab>& tabs);
  // "Open Link in Split View" on a link in `panel`'s reader page `tab` (the
  // framework's OnOpenLinkAsSplitFromSurface; Mac
  // BrowserState.swift:4657-4706 openOverlaySurfaceAsSplit): the reader no
  // longer counts, the reader page's tab is adopted as a followed link is
  // (ReaderViewPort::AdoptTab), a new tab opens `url` and pairs with it on
  // the right (ReaderViewPort::OpenLinkAsSplit), the panel Browser closes
  // and the keyboard goes to the page in front. False, and nothing happens,
  // when `panel` is no panel whose reader page arrived or `tab` is not that
  // page's tab.
  bool OpenLinkAsSplit(int64_t panel, int32_t tab, const std::string& url);
  // A key that closes the reader pressed with the keyboard in the panel
  // (Ctrl+W, Ctrl+Alt+R, Back, Forward; Mac ReaderPanelController.
  // swift:379-398): its reader closes and the keyboard goes back to the
  // origin's page.
  void CloseFromPanel(int64_t panel);
  // Back or Forward on `focused_tab`, the focused tab of its Phi window
  // (Mac BrowserState.swift:5210-5219): when it has an open reader,
  // the reader closes, the keyboard goes to the origin's page and the answer
  // is true: the caller skips the navigation.
  bool CloseForBackForward(int32_t focused_tab);
  // The address bar is about to navigate `origin_tab` (Mac
  // BrowserState.swift:5197-5208): its open reader closes. A waiting request
  // is not touched.
  void CloseForAddressBarNavigation(int32_t origin_tab);

  // Where a panel's reader stands: its origin tab, that tab's Browser and the
  // Phi window that holds it. Only for a panel whose reader page arrived.
  struct Origin {
    phi_framework::ShellId shell = 0;
    int64_t window = 0;
    int32_t tab = 0;
  };
  std::optional<Origin> OriginOf(int64_t panel) const;
  // The panel of `origin_tab`'s open reader, 0 when it has none.
  int64_t ReaderOf(int32_t origin_tab) const;

  // What `shell`'s Phi window shows now (Mac SpaceSessionController.
  // swift:810-838, :1197-1205): its presented instance `window` (0: none),
  // the focused tab and the tabs on screen with it (the panes of its split,
  // else the focused tab alone). The readers whose origins are on screen are
  // shown, the focused tab's with the keyboard (BrowserState.swift:4877-4905);
  // the framework hid them when they left the screen (shell header rule 57).
  void OnFocus(phi_framework::ShellId shell,
               int64_t window,
               int32_t focused_tab,
               const std::vector<int32_t>& on_screen);

  // The tabs `window` holds now (a snapshot of a presented instance): a
  // request whose origin tab is gone is dropped with its notice.
  void OnWindowTabs(int64_t window, const std::vector<int32_t>& tabs);
  // A Browser is closing (OnBrowserWindowClosing): a panel is forgotten; an
  // origin window's requests are dropped with their notices.
  void OnBrowserClosing(int64_t window);

 private:
  struct Request {
    int64_t at_ms = 0;
    phi_framework::ShellId shell = 0;
    int64_t window = 0;
    uint32_t notice = 0;
  };
  struct Panel {
    phi_framework::ShellId shell = 0;
    int64_t origin_window = 0;
    int32_t origin_tab = 0;
    // The reader page arrived and the panel became its origin's reader.
    bool arrived = false;
    // The tab the reader page arrived in.
    int32_t reader_tab = 0;
    // The last ShowPanel answered true and nothing since may have hidden it.
    bool shown = false;
    // The background tabs joined from this panel, oldest first.
    std::vector<int32_t> joined;
  };
  // What a Phi window showed at the last OnFocus.
  struct Focus {
    int64_t window = 0;
    int32_t tab = 0;
    std::vector<int32_t> on_screen;
    friend bool operator==(const Focus&, const Focus&) = default;
  };

  // Whether a request younger than kReaderOpenLimitMs waits for `tab`; an
  // older one is dropped with its notice.
  bool RequestWaits(int32_t tab);
  void Open(const ReaderTarget& target);
  void Close(int64_t panel, bool keyboard_in_panel);
  // The reader page's tab `tab` followed a link: it becomes a
  // normal tab of the origin's Browser and the panel goes. With
  // `split_url` (OpenLinkAsSplit) a new tab on that address then pairs with
  // it.
  void Adopt(int64_t panel, int32_t tab, const std::string* split_url);
  // Drops `tab`'s request and closes its notice; the request when there was
  // one.
  std::optional<Request> TakeRequest(int32_t tab);
  // Drops the requests of `window` whose tab `gone` says is gone.
  void DropRequestsOf(int64_t window, const std::function<bool(int32_t)>& gone);
  void Arrive(int64_t panel, Panel& record);
  // The tabs of `panel`'s snapshot other than its reader page's join
  // the origin's Browser.
  void JoinOthers(int64_t panel, const std::vector<PanelTab>& tabs);
  // Shows a refusal notice in `shell`'s Phi window (closing the earlier
  // one).
  void Notice(phi_framework::ShellId shell, std::string_view text);
  void CloseRefusal(phi_framework::ShellId shell);

  ReaderViewPort& port_;
  std::map<int32_t, Request> requests_;
  std::map<int64_t, Panel> panels_;
  // Origin tab -> its reader's panel.
  std::map<int32_t, int64_t> readers_;
  std::set<int32_t> active_;
  std::map<phi_framework::ShellId, Focus> focus_;
  // The refusal notice shown last in each Phi window.
  std::map<phi_framework::ShellId, uint32_t> refusals_;
};

}  // namespace phi_client

#endif  // CLIENT_READER_VIEW_H_
