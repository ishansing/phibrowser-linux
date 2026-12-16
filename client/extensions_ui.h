// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_EXTENSIONS_UI_H_
#define CLIENT_EXTENSIONS_UI_H_

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/extension_list.h"
#include "client/overlay_content.h"
#include "client/overlay_port.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/site_info.h"

namespace phi_client {

// The extensions of the Phi windows:
// the list of each window's presented Browser (read with ListExtensionsJson
// for that Browser, again at every OnExtensionsChanged, and sent to the page
// as the "extensions" slice), the extensions popup and pinning, an icon's
// press and context menu, Chromium's own popup and its toggle, and the icon
// files the page loads (protocol/README.md). Mac: ExtensionList.swift (the
// popover), SideAddressBar.swift (the row); Windows phi_shell_window.cc.
//
// It owns its state per Phi window, made when a live window first needs it
// and dropped by ForgetWindow, and is the one writer of the page's
// "extensions" slice (the controller asks it for the slice when it sends the
// page state). It keeps no reference to its state across a call out (the
// host, the tab backend, the overlay): after each it looks the window up
// again by its shell id (ADR 0001).
class ExtensionsUi {
 public:
  // `host` and its overlay outlive the module. It registers for the
  // overlay's modal-opening notice for as long as it lives.
  explicit ExtensionsUi(ShellFeatureHost& host);
  // Forgets the context menus it asked for: their completions find nothing.
  ~ExtensionsUi();
  ExtensionsUi(const ExtensionsUi&) = delete;
  ExtensionsUi& operator=(const ExtensionsUi&) = delete;

  // Called when a context menu of an extension opened over the window, and
  // when its last one closed; not for a window that went.
  using MenuChangedHandler = std::function<void(phi_framework::ShellId)>;
  void SetMenuChangedHandler(MenuChangedHandler handler) {
    menu_changed_handler_ = std::move(handler);
  }
  // Whether one is open over `shell`.
  bool MenuOpen(phi_framework::ShellId shell) const;

  // --- The list (the page's slice) ---

  // The framework says the lists changed (OnExtensionsChanged): every Phi
  // window in `shells` reads its presented Browser's again.
  void OnExtensionsChanged(const std::vector<phi_framework::ShellId>& shells);
  // The window's tabs were synced: the list is read again when it was read
  // for another Browser than the one presented now (or never).
  void SyncIfStale(phi_framework::ShellId shell);
  // The page's slice as the window has it: whether it was ever read, and the
  // items (none for a window without state).
  bool HasList(phi_framework::ShellId shell) const;
  std::vector<ExtensionItem> List(phi_framework::ShellId shell) const;
  // The items when they were read for the Browser `browser`, else none (the
  // "..." menu's Extensions submenu).
  std::vector<ExtensionItem> ListFor(phi_framework::ShellId shell,
                                     int64_t browser) const;
  // An icon file "<shell>/<id>/<revision>.png" the page asks for.
  void ServeIcon(std::string_view path,
                 phi_framework::PhiStringSink* body,
                 bool* found);

  // --- The extensions menu button and its popup ---

  // The page's extensions menu action: opens the popup under `anchor` (the
  // button), unless this click is the one whose press closed it.
  void OpenPopup(phi_framework::ShellId shell, const PageAction& anchor);
  // The page reported the button's box: from then on it
  // is an anchor.
  void OnButtonReported(phi_framework::ShellId shell, const OverlayRect& box);
  // The button's box as the page last reported it; false before it did.
  bool ReportedButton(phi_framework::ShellId shell, OverlayRect* box) const;
  // A press outside the overlay at (x, y) in the client area: whether it was
  // on the button while the popup was open.
  void NotePress(phi_framework::ShellId shell, int32_t x, int32_t y);
  // The page's report of a press on the button (`left`: the primary button).
  void OnButtonPress(phi_framework::ShellId shell, bool left);
  // The popup's pin of an extension (the popup's channel).
  void OnPin(phi_framework::ShellId shell, const std::string& id, bool pinned);
  // A press on the popup's cell of `id` (the popup's channel).
  void OnCellPress(phi_framework::ShellId shell,
                   const std::string& id,
                   int32_t x,
                   int32_t y,
                   bool left);

  // --- The popup's Website section ---

  // The presented Browser's page changed (the address row learned of it):
  // an open popup gets the new state of its section when it differs from the
  // one it has. Reads nothing while no popup is open.
  void SyncSite(phi_framework::ShellId shell);
  // The Settings row of the popup's section was pressed: the popup closes
  // and the menu of Clear Cookie, Clear Cache and More Settings opens at
  // (x, y) of the client area (the popup's channel).
  void OnSiteSettings(phi_framework::ShellId shell, int32_t x, int32_t y);
  // The certificate row of the section was pressed: the popup
  // closes and Chromium's certificate viewer opens on the presented
  // Browser's page (the popup's channel).
  void OnSiteCertificate(phi_framework::ShellId shell);

  // The content blocking row of the section was pressed: the site's exception
  // is flipped, the page reloads when the framework accepted it, and the
  // popup, which stays open, shows the new state (the popup's channel).
  void OnSiteContentBlocking(phi_framework::ShellId shell);

  // --- The Balanced address bar's site menu ---

  // The bar's site menu button was pressed (`anchor` is its box): the menu of
  // client/site_menu.h opens with its left edge on the box's and 6 below it
  // (Mac WebContentAddressBarMenu.swift:243). Only in Balanced, where the
  // button is. The page is told while it is open (`site_menu_open`).
  void OpenSiteMenu(phi_framework::ShellId shell, const PageAction& anchor);

  // --- An extension's action and menu ---

  // A click on an icon of the row.
  void OnAction(phi_framework::ShellId shell, const PageAction& action);
  // A context click on an icon of the row.
  void OnContext(phi_framework::ShellId shell,
                 const std::string& id,
                 int32_t x,
                 int32_t y);
  // The "..." menu's row of `id`, picked while `browser` was presented.
  void RunFromMenu(phi_framework::ShellId shell,
                   int64_t browser,
                   const std::string& id);
  // The completion of the context menu `request` (shell rule 49): a plain
  // function, so it finds its module by the request.
  static void OnMenuClosed(uint64_t request);

  // --- Chromium's own extension UI ---

  // The shell's activation changed: what the toggle of an icon knows of
  // Chromium's popup.
  void OnShellActivation(phi_framework::ShellId shell, bool activated);
  // Closes Chromium's popup and context menu of the window (before an
  // overlay item of ours opens: the overlay's modal-opening notice; at a
  // Space switch).
  void CloseChromiumUi(phi_framework::ShellId shell);

  // The window is gone: its state goes with it.
  void ForgetWindow(phi_framework::ShellId shell);

 private:
  // Extension ids, the times in SteadyNowMs().
  struct PopupToggle {
    std::string ran_id;  // The action that ran last,
    int64_t ran_at = 0;
    std::string shown_id;   // whose popup then took the keyboard;
    std::string closed_id;  // the popup the shell's activation closed.
    int64_t closed_at = 0;
  };
  struct WindowExtensions {
    // The page's slice: the list was read at least once (`read`), for the
    // Browser `read_for` (-1: never read).
    std::vector<ExtensionItem> items;
    bool read = false;
    int64_t read_for = -1;
    // The extensions menu button's box as the page last gave it,
    // whether the page reported it,
    // and its toggle: the press outside the popup that closed it was on the
    // button (`pressed_button`), and the page has said that press reached
    // the button, so its click opens no popup (`button_toggle`).
    OverlayRect button;
    bool button_reported = false;
    bool pressed_button = false;
    bool button_toggle = false;
    // The extension context menu asked for and not closed yet (0: none), and
    // the Browser it was asked on.
    uint64_t menu = 0;
    int64_t menu_browser = 0;
    // What the toggle of an icon knows of Chromium's popup.
    PopupToggle popup_toggle;
    // The Website state the open popup has ("" none); meaningful while the
    // popup is open.
    std::string site;
    // Its certificate row ("valid", "invalid", "" none; CertificateRow).
    std::string certificate;
    // Its content blocking row ("on", "off", "" none; ContentBlockingRow).
    std::string content_blocking;
  };

  // The state of the live window `shell`, made on first need; null when the
  // host has no such window. Never kept across a call out.
  WindowExtensions* Find(phi_framework::ShellId shell);
  // The same without making it; for the answers that change nothing.
  const WindowExtensions* Peek(phi_framework::ShellId shell) const;
  // Reads `shell`'s list now, or after the read under way.
  void Sync(phi_framework::ShellId shell);
  void Read(phi_framework::ShellId shell);
  // The presented Browser's page state ("" for none), read from the
  // framework now.
  SiteInfo ReadSite(phi_framework::ShellId shell);
  // What the popup's Website section shows: the page's state, none in
  // Balanced (Mac HeaderExtensionsView.swift:305).
  SiteInfo ReadPopupSite(phi_framework::ShellId shell);
  // The chosen row of the Settings menu, opened for `browser`.
  void OnSiteMenuResult(phi_framework::ShellId shell,
                        int64_t browser,
                        const OverlayResult& result);
  // A row of a Site Settings menu (Clear Cache, Clear Cookie, More Settings)
  // acts on `browser` while it is the one `shell` presents.
  void RunSiteSettingsRow(phi_framework::ShellId shell,
                          int64_t browser,
                          const std::string& id);
  // "Content blocking on this site" was pressed, in either menu: the
  // exception of the site of `browser`'s page is flipped and the page reloads
  // when the framework accepted it (Mac SiteContentBlockingToggle.swift:
  // 51-57). Nothing when the page has no such row any more.
  void FlipContentBlocking(int64_t browser);
  // The end of the bar's site menu, opened for `browser` with the setting at
  // `always_path`.
  void OnSiteBarMenuResult(phi_framework::ShellId shell,
                           int64_t browser,
                           bool always_path,
                           const OverlayResult& result);
  void OnPopupResult(phi_framework::ShellId shell, const OverlayResult& result);
  // The item `id` of the list read for the Browser the window presents now;
  // null when there is none (or no tab backend). Used before any call out.
  const ExtensionItem* PresentedItem(phi_framework::ShellId shell,
                                     const std::string& id);
  void Trigger(phi_framework::ShellId shell,
               const std::string& id,
               const OverlayRect& anchor);
  void ShowMenu(phi_framework::ShellId shell,
                const std::string& id,
                int32_t x,
                int32_t y);
  void ForgetMenu(uint64_t request);

  ShellFeatureHost& host_;
  std::map<phi_framework::ShellId, WindowExtensions> windows_;
  MenuChangedHandler menu_changed_handler_;
  // Sync is running; the shells to read again after it.
  bool busy_ = false;
  std::set<phi_framework::ShellId> again_;
};

}  // namespace phi_client

#endif  // CLIENT_EXTENSIONS_UI_H_
