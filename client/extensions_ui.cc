// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/extensions_ui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/channel.h"
#include "client/extension_list.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/png_encode.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/site_info.h"
#include "client/site_menu.h"
#include "client/tab_backend.h"

namespace phi_client {

namespace {

// The least gap between the popup and the client area's edge (the page's
// placeMenu margin, ui/src/overlay/place.ts EDGE_MARGIN).
constexpr int kEdge = 8;

// A revision for the page's cache: changes with the pixels (and the size).
uint32_t IconRevision(const FaviconBitmap& icon) {
  const uint8_t size[8] = {static_cast<uint8_t>(icon.width),
                           static_cast<uint8_t>(icon.width >> 8),
                           static_cast<uint8_t>(icon.width >> 16),
                           static_cast<uint8_t>(icon.width >> 24),
                           static_cast<uint8_t>(icon.height),
                           static_cast<uint8_t>(icon.height >> 8),
                           static_cast<uint8_t>(icon.height >> 16),
                           static_cast<uint8_t>(icon.height >> 24)};
  return Crc32(size, sizeof(size), Crc32(icon.bgra.data(), icon.bgra.size()));
}

std::string IconPath(phi_framework::ShellId shell,
                     const std::string& id,
                     uint32_t revision) {
  return "/exticon/" + base::NumberToString(shell) + "/" + id + "/" +
         base::NumberToString(revision) + ".png";
}

// Decimal digits, at most `max`; false for anything else.
bool ReadNumber(std::string_view text, uint64_t max, uint64_t* value) {
  if (text.empty() || text.size() > 19) {
    return false;
  }
  uint64_t result = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    result = result * 10 + static_cast<uint64_t>(c - '0');
  }
  if (result > max) {
    return false;
  }
  *value = result;
  return true;
}

// The extension menus asked for and not closed yet, by request id: the
// completion is a plain function (rule 49), so it finds its module here.
// Ids are never reused, so a late completion cannot reach a newer menu.
std::map<uint64_t, ExtensionsUi*>& MenuOwners() {
  static auto* owners = new std::map<uint64_t, ExtensionsUi*>();
  return *owners;
}
uint64_t g_last_menu_request = 0;

// Chromium's popup takes the keyboard when its page has loaded: about 60 ms
// after the action on x64. A deactivation later than this is not the popup's.
constexpr int64_t kPopupShowsWithinMs = 2000;
// The click of the press whose activation closed the popup comes about 60
// ms after it on x64 (the press and the release); one within this is that
// click.
constexpr int64_t kToggleClickWithinMs = 1000;

}  // namespace

ExtensionsUi::ExtensionsUi(ShellFeatureHost& host) : host_(host) {
  // Chromium's popup and menu close before an overlay item of ours opens
  // (CloseChromiumUi says why).
  host_.Overlay().SetModalOpeningHandler(
      [this](phi_framework::ShellId shell) { CloseChromiumUi(shell); });
}

ExtensionsUi::~ExtensionsUi() {
  host_.Overlay().SetModalOpeningHandler({});
  std::erase_if(MenuOwners(),
                [this](const auto& entry) { return entry.second == this; });
}

ExtensionsUi::WindowExtensions* ExtensionsUi::Find(
    phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  return &windows_[shell];
}

const ExtensionsUi::WindowExtensions* ExtensionsUi::Peek(
    phi_framework::ShellId shell) const {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  const auto it = windows_.find(shell);
  return it == windows_.end() ? nullptr : &it->second;
}

void ExtensionsUi::ForgetWindow(phi_framework::ShellId shell) {
  windows_.erase(shell);
}

bool ExtensionsUi::HasList(phi_framework::ShellId shell) const {
  const WindowExtensions* state = Peek(shell);
  return state && state->read;
}

std::vector<ExtensionItem> ExtensionsUi::List(
    phi_framework::ShellId shell) const {
  const WindowExtensions* state = Peek(shell);
  return state ? state->items : std::vector<ExtensionItem>();
}

std::vector<ExtensionItem> ExtensionsUi::ListFor(phi_framework::ShellId shell,
                                                 int64_t browser) const {
  const WindowExtensions* state = Peek(shell);
  return state && state->read_for == browser ? state->items
                                             : std::vector<ExtensionItem>();
}

void ExtensionsUi::OnExtensionsChanged(
    const std::vector<phi_framework::ShellId>& shells) {
  for (const phi_framework::ShellId shell : shells) {
    Sync(shell);
  }
}

void ExtensionsUi::SyncIfStale(phi_framework::ShellId shell) {
  const WindowExtensions* state = Find(shell);
  if (state && state->read_for != host_.PresentedBrowser(shell)) {
    Sync(shell);
  }
}

void ExtensionsUi::Sync(phi_framework::ShellId shell) {
  if (busy_) {
    again_.insert(shell);
    return;
  }
  busy_ = true;
  Read(shell);
  while (!again_.empty()) {
    const phi_framework::ShellId next = *again_.begin();
    again_.erase(again_.begin());
    Read(next);
  }
  busy_ = false;
}

void ExtensionsUi::Read(phi_framework::ShellId shell) {
  if (!host_.Tabs() || !Find(shell)) {
    return;
  }
  // A Space whose Browser has not come yet (or none at all) has none.
  const int64_t browser = host_.PresentedBrowser(shell);
  std::vector<ExtensionItem> items;
  if (browser != 0) {
    items = ShownExtensions(
        ParseExtensionList(host_.Tabs()->ExtensionsJson(browser)),
        kCanaryChannel);
    for (ExtensionItem& item : items) {
      FaviconBitmap icon;
      TabBackend* tabs = host_.Tabs();
      if (tabs && tabs->ExtensionIcon(item.id, &icon) && icon.Valid()) {
        item.icon = IconPath(shell, item.id, IconRevision(icon));
      }
    }
  }
  // The calls may have re-entered: what was read is for the Browser that
  // is presented now, or a newer read follows (SyncTabs).
  WindowExtensions* state = Find(shell);
  if (!state || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  state->read_for = browser;
  state->read = true;
  if (items == state->items) {
    return;
  }
  // Kept before the post, which may re-enter (SendStateSlice).
  state->items = std::move(items);
  // An open popup follows the list (Mac's observes its manager).
  if (host_.Overlay().ExtensionsOpen(shell)) {
    host_.Overlay().PostExtensionsList(shell, ExtensionItemsJson(state->items));
    if (!Find(shell)) {
      return;
    }
    SyncSite(shell);  // The section follows at the same moments.
  }
  host_.SendStateSlice(shell, StateSlices::kExtensions);
}

void ExtensionsUi::OpenPopup(phi_framework::ShellId shell,
                             const PageAction& anchor) {
  WindowExtensions* state = Find(shell);
  if (!state) {
    return;
  }
  if (state->button_toggle) {
    state->button_toggle = false;
    return;  // The click that closed the popup (Mac's button toggles,
             // SideAddressBar.swift:829-832).
  }
  state->button = {anchor.x, anchor.y, anchor.width, anchor.height};
  state->pressed_button = false;
  // Mac reads the list each time the popover appears
  // (ExtensionList.swift:171-173).
  Sync(shell);
  state = Find(shell);
  if (!state) {
    return;
  }
  // Centred under the button as Mac's popover is under its anchor
  // (SideAddressBar.swift:790-796, arrow at the top edge), 2 below it, and
  // kept kEdge inside the client area; the room below is the most it may be
  // high (it scrolls inside).
  ExtensionsPanelSpec panel;
  panel.x = std::max(kEdge, std::min(anchor.x + anchor.width / 2 -
                                         OverlayManager::kExtensionsWidth / 2,
                                     anchor.view_width - kEdge -
                                         OverlayManager::kExtensionsWidth));
  panel.y = std::max(kEdge, anchor.y + anchor.height + 2);
  panel.max_height = std::max(0, anchor.view_height - kEdge - panel.y);
  panel.items_json = ExtensionItemsJson(state->items);
  // The Website section follows the page that is shown now (Mac reads the
  // focusing tab's state when the popover builds, ExtensionList.swift:86-87).
  const SiteInfo site = ReadPopupSite(shell);
  panel.site = site.security;
  panel.certificate = CertificateRow(site);
  panel.content_blocking = ContentBlockingRow(site);
  state = Find(shell);
  if (!state) {
    return;
  }
  state->site = panel.site;
  state->certificate = panel.certificate;
  state->content_blocking = panel.content_blocking;
  const uint32_t id = host_.Overlay().OpenExtensions(
      shell, std::move(panel),
      [this, shell](const OverlayResult& result) {
        OnPopupResult(shell, result);
      },
      {.on_pin = [this](phi_framework::ShellId on_shell,
                        const std::string& extension,
                        bool pinned) { OnPin(on_shell, extension, pinned); },
       .on_press =
           [this](phi_framework::ShellId on_shell, const std::string& extension,
                  int32_t x, int32_t y,
                  bool left) { OnCellPress(on_shell, extension, x, y, left); },
       .on_site_settings = [this](
                               phi_framework::ShellId on_shell, int32_t x,
                               int32_t y) { OnSiteSettings(on_shell, x, y); },
       .on_site_certificate =
           [this](phi_framework::ShellId on_shell) {
             OnSiteCertificate(on_shell);
           },
       .on_site_content_blocking =
           [this](phi_framework::ShellId on_shell) {
             OnSiteContentBlocking(on_shell);
           }});
  if (id != 0) {
    // The row stays shown under an open popup (Mac
    // SidebarViewController.swift:668-672: a pointer over the popover is
    // still inside the sidebar's rectangle; here it leaves the shell page).
    host_.PostToShellPage(shell, MakeExtensionsPopupMessage(true));
  }
}

SiteInfo ExtensionsUi::ReadSite(phi_framework::ShellId shell) {
  TabBackend* tabs = host_.Tabs();
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!tabs || browser == 0) {
    return {};
  }
  return ParseSiteMenu(tabs->SiteMenu(browser));
}

SiteInfo ExtensionsUi::ReadPopupSite(phi_framework::ShellId shell) {
  // Mac's header popover passes needSettings false, so it has no Website
  // section (HeaderExtensionsView.swift:305, ExtensionList.swift:87, :137);
  // the layout is read at each open and each sync, so an open popup follows a
  // layout change at its next sync.
  if (host_.CurrentLayoutMode() == LayoutMode::kBalanced) {
    return {};
  }
  return ReadSite(shell);
}

void ExtensionsUi::SyncSite(phi_framework::ShellId shell) {
  if (!Find(shell) || !host_.Overlay().ExtensionsOpen(shell)) {
    return;
  }
  const SiteInfo read = ReadPopupSite(shell);
  const std::string& site = read.security;
  const std::string certificate = CertificateRow(read);
  const std::string content_blocking = ContentBlockingRow(read);
  WindowExtensions* state = Find(shell);
  if (!state ||
      (state->site == site && state->certificate == certificate &&
       state->content_blocking == content_blocking) ||
      !host_.Overlay().ExtensionsOpen(shell)) {
    return;
  }
  // Kept before the post, which may re-enter.
  state->site = site;
  state->certificate = certificate;
  state->content_blocking = content_blocking;
  host_.Overlay().PostExtensionsSite(shell, site, certificate,
                                     content_blocking);
}

void ExtensionsUi::OnSiteCertificate(phi_framework::ShellId shell) {
  const WindowExtensions* state = Find(shell);
  const int64_t browser = host_.PresentedBrowser(shell);
  // No row, nothing to show.
  if (!state || state->certificate.empty() || browser == 0 || !host_.Tabs()) {
    return;
  }
  // Mac shows the system's panel as a sheet on the Phi window
  // (ExtensionList.swift:516-534) with the popover still there; here the
  // viewer is Chromium's dialog on the page's tab, and the popup goes first
  // (the viewer opens over the page the popup covers).
  host_.Overlay().CloseExtensions(shell);
  TabBackend* tabs = host_.Tabs();
  if (!Find(shell) || !tabs || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  // A false answer (no certificate any more) leaves nothing to do.
  tabs->ShowSiteCertificate(browser);
}

void ExtensionsUi::OnSiteContentBlocking(phi_framework::ShellId shell) {
  const WindowExtensions* state = Find(shell);
  const int64_t browser = host_.PresentedBrowser(shell);
  // No row, nothing to press.
  if (!state || state->content_blocking.empty() || browser == 0) {
    return;
  }
  FlipContentBlocking(browser);
  // The open popup's tick, at once (Mac: nothing closes the popover,
  // ExtensionList.swift:590-596); the reload's navigation syncs it again.
  SyncSite(shell);
}

void ExtensionsUi::OnSiteSettings(phi_framework::ShellId shell,
                                  int32_t x,
                                  int32_t y) {
  const WindowExtensions* state = Find(shell);
  const int64_t browser = host_.PresentedBrowser(shell);
  // No section, no row to press.
  if (!state || state->site.empty() || browser == 0 || !host_.Tabs()) {
    return;
  }
  // Mac's menu opens beside the row with the popover still under it
  // (ExtensionList.swift:664-667).
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  // The popup's Settings menu keeps Mac's order for it: Clear Cookie, Clear
  // Cache, a separator, More Settings (ExtensionList.swift:615-630,
  // :719-733); the address bar's menu has the first two the other way round.
  menu.items = SiteSettingsItems(SiteSettingsOrder::kCookieThenCache);
  host_.Overlay().OpenMenuOverExtensions(
      shell, std::move(menu),
      [this, shell, browser](const OverlayResult& result) {
        OnSiteMenuResult(shell, browser, result);
      });
}

void ExtensionsUi::OnSiteMenuResult(phi_framework::ShellId shell,
                                    int64_t browser,
                                    const OverlayResult& result) {
  // Escape or a press ends the menu only; the popup ended by itself takes the
  // menu with it. An item closes the popup too, before it acts (Mac
  // ExtensionList.swift:634-638 runs the action, then the popover's
  // onRequestDismiss; both land before the overlay is redrawn, so the order
  // shows nowhere).
  if (result.kind != OverlayResult::Kind::kChosen) {
    return;
  }
  host_.Overlay().CloseExtensions(shell);
  RunSiteSettingsRow(shell, browser, result.id);
}

void ExtensionsUi::RunSiteSettingsRow(phi_framework::ShellId shell,
                                      int64_t browser,
                                      const std::string& id) {
  TabBackend* tabs = host_.Tabs();
  // The item acts on the Browser the menu was opened for, and only while it
  // is the one presented.
  if (!Find(shell) || !tabs || host_.PresentedBrowser(shell) != browser ||
      browser == 0) {
    return;
  }
  if (id == site_menu_id::kCookie || id == site_menu_id::kCache) {
    // At once, with no question and no notice (Mac ExtensionList.swift:
    // 615-625; Windows phi_shell_window.cc:6596-6598); a false answer (no
    // page with a host) leaves nothing to do.
    tabs->ClearSiteData(browser, id == site_menu_id::kCookie);
  } else if (id == site_menu_id::kMore) {
    // The page's own address now, not the one the menu opened with.
    // With no address it is the general settings page (Mac
    // WebContentAddressBarMenu.swift:159-162).
    tabs->OpenTab(browser,
                  SiteDetailsUrl(ParseSiteMenu(tabs->SiteMenu(browser)).url));
  }
}

void ExtensionsUi::OpenSiteMenu(phi_framework::ShellId shell,
                                const PageAction& anchor) {
  // The button is drawn in Balanced only (Mac: the Balanced header's bar
  // alone builds this menu); a late message after a layout change is
  // ignored.
  if (!host_.HasWindow(shell) ||
      host_.CurrentLayoutMode() != LayoutMode::kBalanced) {
    return;
  }
  // Read now, as the menu opens (Mac :188-239 reads the tab's state then).
  const SiteInfo site = ReadSite(shell);
  const bool always_path = host_.AlwaysShowUrlPath();
  const int64_t browser = host_.PresentedBrowser(shell);
  // Its left edge on the button's, 6 below the button (Mac :243; the overlay
  // keeps it inside the window).
  MenuSpec menu =
      BuildSiteMenu(site, always_path, anchor.x, anchor.y + anchor.height + 6);
  const uint32_t id = host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, browser, always_path](const OverlayResult& result) {
        OnSiteBarMenuResult(shell, browser, always_path, result);
      });
  if (id != 0) {
    // The bar stays shown and the button filled while it is open (Mac
    // isMenuShown, :241-245).
    host_.PostToShellPage(shell, MakeSiteMenuOpenMessage(true));
  }
}

void ExtensionsUi::OnSiteBarMenuResult(phi_framework::ShellId shell,
                                       int64_t browser,
                                       bool always_path,
                                       const OverlayResult& result) {
  if (host_.HasWindow(shell)) {
    host_.PostToShellPage(shell, MakeSiteMenuOpenMessage(false));
  }
  if (result.kind != OverlayResult::Kind::kChosen) {
    return;
  }
  if (result.id == site_menu_id::kShowPath) {
    // The opposite of what the menu showed (Mac :212-215).
    host_.SetAlwaysShowUrlPath(!always_path);
  } else if (result.id == site_menu_id::kSecurity) {
    // Chromium's viewer on the page's tab, when it has a certificate (Mac
    // :224, :232-234); with none the row is chosen and nothing happens.
    TabBackend* tabs = host_.Tabs();
    if (Find(shell) && tabs && browser != 0 &&
        host_.PresentedBrowser(shell) == browser &&
        ParseSiteMenu(tabs->SiteMenu(browser)).has_certificate) {
      tabs->ShowSiteCertificate(browser);
    }
  } else if (result.id == site_menu_id::kContentBlocking) {
    if (Find(shell) && browser != 0 &&
        host_.PresentedBrowser(shell) == browser) {
      FlipContentBlocking(browser);
    }
  } else {
    RunSiteSettingsRow(shell, browser, result.id);
  }
}

void ExtensionsUi::FlipContentBlocking(int64_t browser) {
  TabBackend* tabs = host_.Tabs();
  if (!tabs) {
    return;
  }
  // What is true now, not what the row showed: it may have changed since.
  const std::optional<bool> blocking =
      ParseSiteMenu(tabs->SiteMenu(browser)).content_blocking;
  // The page picks up the new rule set on its next load; a refused change
  // reloads nothing (Mac WebContentAddressBarMenu.swift:194-199).
  if (blocking && tabs->SetSiteContentBlocking(browser, !*blocking)) {
    tabs->Reload(browser);
  }
}

void ExtensionsUi::OnButtonReported(phi_framework::ShellId shell,
                                    const OverlayRect& box) {
  if (WindowExtensions* state = Find(shell)) {
    state->button_reported = true;
    state->button = box;
  }
}

bool ExtensionsUi::ReportedButton(phi_framework::ShellId shell,
                                  OverlayRect* box) const {
  const WindowExtensions* state = Peek(shell);
  if (!state || !state->button_reported) {
    return false;
  }
  *box = state->button;
  return true;
}

void ExtensionsUi::NotePress(phi_framework::ShellId shell,
                             int32_t x,
                             int32_t y) {
  WindowExtensions* state = Find(shell);
  if (!state) {
    return;
  }
  const OverlayRect& box = state->button;
  state->pressed_button = host_.Overlay().ExtensionsOpen(shell) && x >= box.x &&
                          x < box.x + box.width && y >= box.y &&
                          y < box.y + box.height;
}

void ExtensionsUi::OnButtonPress(phi_framework::ShellId shell, bool left) {
  WindowExtensions* state = Find(shell);
  if (!state) {
    return;
  }
  // As DownloadsUi::OnMorePress: the framework's report of the press came
  // first.
  state->button_toggle = state->pressed_button && left;
  state->pressed_button = false;
}

void ExtensionsUi::OnPopupResult(phi_framework::ShellId shell,
                                 const OverlayResult& result) {
  if (!Find(shell)) {
    return;
  }
  host_.PostToShellPage(shell, MakeExtensionsPopupMessage(false));
  TabBackend* tabs = host_.Tabs();
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!Find(shell) || result.kind != OverlayResult::Kind::kButton ||
      result.id != "manage" || !tabs || browser == 0) {
    return;
  }
  // Mac opens phi://extensions in a new tab (ExtensionList.swift:124-128);
  // the framework knows it as chrome:// (URLProcessor.swift:21-22).
  tabs->OpenTab(browser, "chrome://extensions");
}

void ExtensionsUi::OnPin(phi_framework::ShellId shell,
                         const std::string& id,
                         bool pinned) {
  // Only an extension of the list this window was given. No state changes
  // here: the new one comes with OnExtensionsChanged.
  if (PresentedItem(shell, id)) {
    host_.Tabs()->SetExtensionPinned(host_.PresentedBrowser(shell), id, pinned);
  }
}

const ExtensionItem* ExtensionsUi::PresentedItem(phi_framework::ShellId shell,
                                                 const std::string& id) {
  const WindowExtensions* state = Find(shell);
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!state || !host_.Tabs() || browser == 0 || state->read_for != browser) {
    return nullptr;
  }
  for (const ExtensionItem& item : state->items) {
    if (item.id == id) {
      return &item;
    }
  }
  return nullptr;
}

void ExtensionsUi::OnAction(phi_framework::ShellId shell,
                            const PageAction& action) {
  const ExtensionItem* item = PresentedItem(shell, action.extension);
  if (!item) {
    return;
  }
  // A disabled action does not run: its context menu opens instead, as
  // Chrome's ExecuteUserAction does (Mac SideAddressBar.swift:621-631,
  // PinnedTabViewController.swift:1110-1115). The list's `enabled` decides,
  // not the greyed look.
  if (!item->enabled) {
    ShowMenu(shell, action.extension, action.menu_x, action.menu_y);
    return;
  }
  // The click of the press that closed this icon's popup opens none, as
  // Chromium's toolbar button (toolbar_action_view.cc:267-302): the framework
  // closes the popup when the press activates the shell, so the client knows
  // it from the activation that came just before.
  PopupToggle& toggle = Find(shell)->popup_toggle;
  const bool toggled =
      toggle.closed_id == action.extension &&
      host_.SteadyNowMs() - toggle.closed_at <= kToggleClickWithinMs;
  toggle.closed_id.clear();
  if (toggled) {
    return;
  }
  // The clicked icon is the anchor (Mac SideAddressBar.swift:636-640,
  // PinnedTabViewController.swift:1118-1122).
  Trigger(shell, action.extension,
          {action.x, action.y, action.width, action.height});
}

void ExtensionsUi::OnContext(phi_framework::ShellId shell,
                             const std::string& id,
                             int32_t x,
                             int32_t y) {
  if (PresentedItem(shell, id)) {
    ShowMenu(shell, id, x, y);
  }
}

void ExtensionsUi::OnCellPress(phi_framework::ShellId shell,
                               const std::string& id,
                               int32_t x,
                               int32_t y,
                               bool left) {
  const ExtensionItem* item = PresentedItem(shell, id);
  if (!item) {
    return;
  }
  // A right press, and a left click on a disabled action, open the menu at
  // the pointer and leave the popup open (Mac ExtensionList.swift:244-249,
  // :271-277).
  if (!left || !item->enabled) {
    ShowMenu(shell, id, x, y);
    return;
  }
  // The popup closes first and the action anchors at the extensions menu
  // button, which opened it: the cell goes with the popup (Mac
  // ExtensionList.swift:234-262). Copied before the close, which re-enters.
  const OverlayRect button = Find(shell)->button;
  host_.Overlay().CloseExtensions(shell);
  Trigger(shell, id, button);
}

void ExtensionsUi::RunFromMenu(phi_framework::ShellId shell,
                               int64_t browser,
                               const std::string& id) {
  if (!PresentedItem(shell, id) || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  // Windows phi_shell_window.cc:2603-2620: anchored at the "..." button the
  // row was picked from. Its menu has no fallback to the context menu.
  Trigger(shell, id, host_.MoreButton(shell));
}

void ExtensionsUi::Trigger(phi_framework::ShellId shell,
                           const std::string& id,
                           const OverlayRect& anchor) {
  WindowExtensions* state = Find(shell);
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!state || browser == 0) {
    return;
  }
  state->popup_toggle.ran_id = id;
  state->popup_toggle.ran_at = host_.SteadyNowMs();
  state->popup_toggle.shown_id.clear();
  host_.TriggerExtensionAction(shell, browser, id, anchor);
}

void ExtensionsUi::ShowMenu(phi_framework::ShellId shell,
                            const std::string& id,
                            int32_t x,
                            int32_t y) {
  TabBackend* tabs = host_.Tabs();
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!Find(shell) || browser == 0 || !tabs) {
    return;
  }
  // Chromium's popup closes before the menu opens; the call may re-enter.
  tabs->CloseExtensionPopup(browser);
  WindowExtensions* state = Find(shell);
  if (!state || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  // One request per menu; the framework replaces this window's older menu
  // and completes it, which finds it no longer kept.
  const uint64_t request = ++g_last_menu_request;
  MenuOwners()[request] = this;
  state->menu = request;
  state->menu_browser = browser;
  if (menu_changed_handler_) {
    menu_changed_handler_(shell);
  }
  host_.ShowExtensionContextMenu(shell, browser, id, x, y, request);
}

void ExtensionsUi::OnShellActivation(phi_framework::ShellId shell,
                                     bool activated) {
  WindowExtensions* state = Find(shell);
  if (!state) {
    return;
  }
  PopupToggle& toggle = state->popup_toggle;
  if (!activated) {
    // Chromium's popup of the action that just ran took the keyboard.
    if (!toggle.ran_id.empty() &&
        host_.SteadyNowMs() - toggle.ran_at <= kPopupShowsWithinMs) {
      toggle.shown_id = toggle.ran_id;
    }
    toggle.ran_id.clear();
    return;
  }
  // The shell has the keyboard again: the popup closed (Escape, or a press,
  // which may be on its icon).
  toggle.ran_id.clear();
  toggle.closed_id = toggle.shown_id;
  toggle.closed_at = host_.SteadyNowMs();
  toggle.shown_id.clear();
}

void ExtensionsUi::OnMenuClosed(uint64_t request) {
  const auto owner = MenuOwners().find(request);
  if (owner == MenuOwners().end()) {
    return;
  }
  ExtensionsUi* module = owner->second;
  MenuOwners().erase(owner);
  module->ForgetMenu(request);
}

void ExtensionsUi::ForgetMenu(uint64_t request) {
  // Nothing else to undo: the menu takes no activation, so the keyboard is
  // where it was.
  for (auto& [shell, state] : windows_) {
    if (state.menu == request) {
      state.menu = 0;
      state.menu_browser = 0;
      if (menu_changed_handler_) {
        menu_changed_handler_(shell);
      }
      return;
    }
  }
}

bool ExtensionsUi::MenuOpen(phi_framework::ShellId shell) const {
  const WindowExtensions* state = Peek(shell);
  return state && state->menu != 0;
}

void ExtensionsUi::CloseChromiumUi(phi_framework::ShellId shell) {
  TabBackend* tabs = host_.Tabs();
  const WindowExtensions* state = Find(shell);
  if (!state || !tabs) {
    return;
  }
  // Windows closes the popup before its own overlays open and at a Space
  // switch (phi_shell_window.cc:4621-4623, :6860-6874; phi_browser_host.cc:
  // 687, :768); X11 puts the popup above the shell's overlay. Copied first:
  // the calls may re-enter.
  const int64_t browser = host_.PresentedBrowser(shell);
  const uint64_t menu = state->menu;
  const int64_t menu_browser = state->menu_browser;
  if (browser != 0) {
    tabs->CloseExtensionPopup(browser);
  }
  TabBackend* const tabs_now = host_.Tabs();
  if (menu != 0 && tabs_now) {
    // Its completion still comes and forgets it.
    tabs_now->CancelExtensionContextMenu(menu_browser, menu);
  }
  // The popup closed here was not closed by a press on its icon: the next
  // click opens it (the framework may have activated the shell inside).
  if (WindowExtensions* now = Find(shell)) {
    now->popup_toggle = PopupToggle();
  }
}

void ExtensionsUi::ServeIcon(std::string_view path,
                             phi_framework::PhiStringSink* body,
                             bool* found) {
  // "<shell>/<id>/<revision>.png": the shell is the Phi window whose page
  // asks; only an extension of that window's list and only the revision of
  // the pixels the framework has now are answered, so an old name never
  // gets newer pixels.
  constexpr std::string_view kSuffix = ".png";
  TabBackend* tabs = host_.Tabs();
  const size_t first = path.find('/');
  const size_t second =
      first == std::string_view::npos ? first : path.find('/', first + 1);
  uint64_t shell = 0;
  uint64_t revision = 0;
  if (!tabs || second == std::string_view::npos ||
      path.size() <= second + 1 + kSuffix.size() ||
      path.substr(path.size() - kSuffix.size()) != kSuffix ||
      !ReadNumber(path.substr(0, first), INT64_MAX, &shell) || shell == 0 ||
      !ReadNumber(
          path.substr(second + 1, path.size() - second - 1 - kSuffix.size()),
          UINT32_MAX, &revision)) {
    return;
  }
  const std::string id(path.substr(first + 1, second - first - 1));
  const WindowExtensions* state =
      Find(static_cast<phi_framework::ShellId>(shell));
  if (!state) {
    return;
  }
  bool listed = false;
  for (const ExtensionItem& item : state->items) {
    listed = listed || item.id == id;
  }
  FaviconBitmap icon;
  if (!listed || !tabs->ExtensionIcon(id, &icon) || !icon.Valid() ||
      IconRevision(icon) != revision) {
    return;
  }
  const std::string png =
      EncodePngFromBgra(icon.bgra.data(), icon.width, icon.height);
  if (png.empty()) {
    return;
  }
  body->Append(png.data(), png.size());
  *found = true;
}

}  // namespace phi_client
