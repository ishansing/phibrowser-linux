// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DOWNLOADS_UI_H_
#define CLIENT_DOWNLOADS_UI_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/download_indicator.h"
#include "client/downloads_model.h"
#include "client/living_downloads.h"
#include "client/overlay_content.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"

namespace phi_client {

// The downloads of the Phi windows: the downloads popup (its entries, rows,
// actions and footer), the downloads toasts and the sidebar footer's
// indicator. The rows are those of the Browser the window presents,
// i.e. the profile of its current Space, read at the moment they are
// needed. Mac: DownloadsListView (the popup), LivingDownloadsManager (the
// toasts); Windows keeps the popup's "one at a time, the button's click
// closes it" state in its own module too (phi_downloads_popover.h:20-36).
//
// It owns its state per Phi window, made when a live window first needs it
// and dropped by ForgetWindow. It keeps no reference to that state across a
// call out (the host, the overlay, the commands, the source): after each it
// looks the window up again by its shell id (ADR 0001).
class DownloadsUi {
 public:
  // `host` outlives the module.
  explicit DownloadsUi(ShellFeatureHost& host);
  DownloadsUi(const DownloadsUi&) = delete;
  DownloadsUi& operator=(const DownloadsUi&) = delete;

  // Where the downloads are read and acted on (null: the popup lists none).
  // Outlives the module.
  void set_source(DownloadsSource* source) { source_ = source; }

  // The key command: asks the shell page for the popup's anchor: the
  // sidebar footer's downloads button, or the "..." button without it (the
  // page answers with the downloads page action; Windows
  // phi_shell_window.cc ToggleDownloadsPopover).
  void AskForDownloads(phi_framework::ShellId shell);
  // The page's downloads action: opens the popup at `anchor`, under the
  // "..." button's box or above the footer button's (`anchor.footer`),
  // unless it is open.
  void OpenDownloads(phi_framework::ShellId shell, const PageAction& anchor);
  // A click on the sidebar footer's downloads button (its box in `anchor`):
  // opens the popup above it, unless this click follows the press on it
  // that closed the popup (Mac's button toggles,
  // SidebarBottomBar.swift:210-213).
  void OnFooterButton(phi_framework::ShellId shell, const PageAction& anchor);
  // A press outside the overlay at (x, y) in the client area: whether it was
  // on the button the open popup hangs from.
  void NotePress(phi_framework::ShellId shell, int32_t x, int32_t y);
  // The page's report of a press on the "..." button (`left`: the primary
  // button).
  void OnMorePress(phi_framework::ShellId shell, bool left);
  // As OnMorePress, for the sidebar footer's downloads button.
  void OnFooterPress(phi_framework::ShellId shell, bool left);
  // Whether the "..." button's click is the one whose press closed the popup
  // (so it opens no app menu); true once (Mac's button toggles,
  // SidebarBottomBar.swift:210-213).
  bool TakeMoreToggle(phi_framework::ShellId shell);

  // A row's action in the open popup (the popup's channel).
  void OnDownloadAction(phi_framework::ShellId shell,
                        uint32_t download,
                        const std::string& action);
  // A toast's button (the toasts' channel, given with them): the popup's
  // actions, and cancelling or discarding takes the toast away (Mac
  // LivingDownloadsManager.cancelDownload, discardDownload).
  void OnToastAction(phi_framework::ShellId shell,
                     uint32_t download,
                     const std::string& action);
  // A toast left the page (the toasts' channel).
  void OnToastClosed(phi_framework::ShellId shell, uint32_t download);

  // The window presented a Browser: read for the indicator, whose profile
  // may have changed, and the first time for the toasts too (what is there
  // then is not new).
  void OnBrowserPresented(phi_framework::ShellId shell);
  // The window presents no Browser for now (a Space whose Browser has not
  // come): the indicator shows nothing of the Space left.
  void OnNothingPresented(phi_framework::ShellId shell);
  // The downloads of the window's profile changed (shell rule 44): read
  // again for the toasts, the indicator and an open popup.
  void OnDownloadsChanged(phi_framework::ShellId shell);
  // What the window's footer button shows; none before the first read. The
  // module sends the kDownloadIndicator slice when it changes.
  std::optional<DownloadIndicatorView> Indicator(
      phi_framework::ShellId shell) const;

  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

 private:
  struct WindowDownloads {
    // Which downloads have a toast.
    LivingDownloads living;
    DownloadIndicator indicator;
    // The press outside the popup that closed it was on the button it hung
    // from, "..." (`pressed_more`) or the footer's (`pressed_footer`), and
    // the page has said that press reached the button, so its click opens
    // no app menu, or no popup (`more_toggle`, `footer_toggle`).
    bool pressed_more = false;
    bool more_toggle = false;
    bool pressed_footer = false;
    bool footer_toggle = false;
    // The open popup hangs from the footer's button, whose box is `footer`.
    bool at_footer = false;
    OverlayRect footer;
  };

  // The state of the live window `shell`, made on first need; null when the
  // host has no such window. Never kept across a call out.
  WindowDownloads* Find(phi_framework::ShellId shell);
  // The rows of the Browser `presented` (0: none), read now.
  std::vector<DownloadRow> ReadRows(int64_t presented);
  void OnDownloadsResult(phi_framework::ShellId shell,
                         const OverlayResult& result);
  // Runs `action` on the row `download` of the Browser `shell` presents if
  // `allowed` says the row offers it now: the popup's table (ActionAllowed)
  // or a toast's (ToastActionAllowed).
  bool ActOnDownload(phi_framework::ShellId shell,
                     uint32_t download,
                     const std::string& action,
                     bool (*allowed)(const DownloadRow&, const std::string&));
  void PostToasts(phi_framework::ShellId shell, const WindowDownloads& state);
  // Takes `rows`, read from the Browser `browser`, into the indicator,
  // unless the window presents another by now (the read or a call since may
  // have re-entered).
  void UpdateIndicator(phi_framework::ShellId shell,
                       int64_t browser,
                       const std::vector<DownloadRow>& rows);

  ShellFeatureHost& host_;
  DownloadsSource* source_ = nullptr;
  std::map<phi_framework::ShellId, WindowDownloads> windows_;
};

}  // namespace phi_client

#endif  // CLIENT_DOWNLOADS_UI_H_
