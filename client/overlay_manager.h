// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OVERLAY_MANAGER_H_
#define CLIENT_OVERLAY_MANAGER_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_port.h"

namespace phi_client {

// Who has what open in which Phi window's overlay. Per
// shell: at most one modal item (a menu, a dialog or the input panel) and any
// number of notices. The rest of the client hands it data (overlay_content.h)
// and gets the answer through a callback exactly once; the page that draws it
// is ui/src/overlay/.
//
//  - A menu opened while a menu is open replaces it (the old one is
//    dismissed with kReplaced). A dialog replaces a menu the same way. A menu
//    or a dialog is refused (0) while a dialog is open: it is modal.
//  - A dialog requested from a menu item's callback opens after the menu
//    closed: the menu is gone when the callback runs.
//  - The downloads popup is opened, replaced and closed as a menu,
//    but its overlay is its own box, as the input panel's: a press outside
//    it closes it and reaches what is below (downloads-ui 06; Mac's
//    NSPopover .transient, SidebarBottomBar.swift:274-283).
//  - The extensions popup and the Space icon picker are
//    opened, replaced and closed as the downloads popup is.
//  - The downloads toasts (downloads-ui 02) are one non-modal item like the
//    notices: no keyboard, only their own rectangle takes input, and nothing
//    a menu closes on closes them. The client sets their rows; the page
//    counts their time and says when one ran out (the toast handler); they
//    stay until the client sets other rows. With notices up too, the overlay
//    window is the bounding box of both.
//  - Without a modal item, the fog or the group overview, the page takes the
//    pointer only in each item's own box (the pill, the handoff card, the
//    notices' strip, the toasts' stack; rule 52), never between them.
//  - A menu closes on a click outside it (the page reports it; the overlay
//    covers the whole client area while a menu or a dialog is open, so the
//    click goes nowhere else), Escape, the Phi window losing the activation, a
//    Space switch and a shortcut. A dialog closes only on a button, Escape
//    or its opener's CloseDialog, and while it is open the shortcuts of its
//    Phi window do nothing
//    (DialogOpen; the controller checks).
//  - Whatever is pending when the Phi window closes or the overlay page
//    reloads is dismissed (kWindowClosing, kPageReloaded).
//  - Callbacks run after the manager's state is consistent and may open or
//    close things themselves.
//
// UI thread only. Everything a framework or page message can do is a no-op
// for an unknown shell, id or item.
class OverlayManager {
 public:
  // `port` outlives the manager.
  explicit OverlayManager(OverlayPort* port) : port_(port) {}
  // Where the shows and posts go (the host's, or a test's fake).
  void set_port(OverlayPort* port) { port_ = port; }
  OverlayManager(const OverlayManager&) = delete;
  OverlayManager& operator=(const OverlayManager&) = delete;

  // Open something. The item shows as soon as the shell's overlay page is
  // ready. Returns the item's id (> 0), or 0 when it is refused (a dialog is
  // open, the overlay host refused to show it, an empty menu); `callback` is
  // then not called. A notice's callback, when set, hears how it ended.
  uint32_t OpenMenu(phi_framework::ShellId shell,
                    MenuSpec menu,
                    OverlayCallback callback);
  uint32_t OpenDialog(phi_framework::ShellId shell,
                      DialogSpec dialog,
                      OverlayCallback callback);
  // Closes the dialog `id` if it is the shell's open one (the
  // question nobody waits for any more); its callback hears kClosed. Any
  // other id, or no dialog, is a no-op.
  void CloseDialog(phi_framework::ShellId shell, uint32_t id);
  // What an open item's page says while the item stays open goes to the
  // handlers its opener gave with it (its channel). They live and die with
  // the item: a message of an item that closed or was replaced reaches
  // nobody, and they are gone before its callback runs. A handler may close
  // or replace its own item, or open another.
  //
  // What the open input panel's page asks (a query, its end, a row's
  // removal). The panel stays open.
  using OmniboxHandler =
      std::function<void(phi_framework::ShellId, const OmniboxRequest&)>;
  struct InputPanelChannel {
    OmniboxHandler on_request;
  };
  // The address bar's input panel: a modal item like a menu (it replaces a
  // menu, and a menu or a dialog replaces it), refused while a dialog is open.
  uint32_t OpenInputPanel(phi_framework::ShellId shell,
                          InputPanelSpec panel,
                          OverlayCallback callback,
                          InputPanelChannel channel = {});
  // Closes the input panel `id` if it is the shell's open one (the
  // shown Peek it was opened over went); its callback hears kClosed. Any
  // other id, or no input panel, is a no-op.
  void CloseInputPanel(phi_framework::ShellId shell, uint32_t id);
  // Hands the open input panel one result set of the framework (the JSON as
  // it came). False when the panel is not open and shown.
  bool PostOmniboxResults(phi_framework::ShellId shell,
                          const std::string& json);

  // A row's action the open popup's page asks for (`download` is the row's
  // id); the popup stays open.
  using DownloadsHandler =
      std::function<void(phi_framework::ShellId, uint32_t, const std::string&)>;
  struct DownloadsChannel {
    DownloadsHandler on_action;
  };
  // The downloads popup: a modal item like a menu (it replaces a menu or an
  // input panel, and they replace it), refused while a dialog is open.
  uint32_t OpenDownloads(phi_framework::ShellId shell,
                         DownloadsPanelSpec panel,
                         OverlayCallback callback,
                         DownloadsChannel channel = {});
  // Hands the open popup new rows. False when it is not open and shown; the
  // rows are still the ones it shows when it is shown later.
  bool PostDownloadsRows(phi_framework::ShellId shell,
                         const std::string& rows_json);

  // A toast is gone from the page, its time ran out ("timeout") or the user
  // pressed Dismiss ("dismiss"); `download` is its row's id. Any other
  // reason is dropped.
  using ToastHandler = std::function<void(phi_framework::ShellId, uint32_t)>;
  struct ToastsChannel {
    ToastHandler on_closed;
    // A button of a toast (or its double click, "open") in the page:
    // `download` is the row's id, `action` the button's id. The same page
    // message as the popup's, carrying the toasts' item id.
    DownloadsHandler on_action;
  };
  // The downloads toasts of the shell: `rows_json` (DownloadRowsJson), one
  // toast per row (what is no array has none); no row removes them. The same
  // rows again change nothing. `channel` replaces the toasts' one while there
  // are toasts; it goes with the last toast and with the shell.
  void SetToasts(phi_framework::ShellId shell,
                 const std::string& rows_json,
                 ToastsChannel channel = {});
  size_t ToastCount(phi_framework::ShellId shell) const;

  // A cell's pin toggle: the extension's id and the wanted state; the popup
  // stays open.
  using ExtensionPinHandler =
      std::function<void(phi_framework::ShellId, const std::string&, bool)>;
  // A cell's left click (`left`) or right press (extensions-ui 06): the
  // extension's id and the pointer in the client area. The popup stays open;
  // the handler closes it (CloseExtensions) when the press wants that.
  using ExtensionPressHandler = std::function<
      void(phi_framework::ShellId, const std::string&, int32_t, int32_t, bool)>;
  // The Settings row of the popup's Website section: the
  // point its menu opens at in the client area. The popup stays open; the
  // handler opens the menu over it (OpenMenuOverExtensions).
  using SiteSettingsHandler =
      std::function<void(phi_framework::ShellId, int32_t, int32_t)>;
  // The section's certificate row: a press. The popup stays
  // open; the handler closes it.
  using SiteCertificateHandler = std::function<void(phi_framework::ShellId)>;
  // The section's content blocking row: a press. The popup stays open.
  using SiteContentBlockingHandler =
      std::function<void(phi_framework::ShellId)>;
  struct ExtensionsChannel {
    ExtensionPinHandler on_pin;
    ExtensionPressHandler on_press;
    SiteSettingsHandler on_site_settings;
    SiteCertificateHandler on_site_certificate;
    SiteContentBlockingHandler on_site_content_blocking;
  };
  // The extensions popup (extensions-ui 04): a modal item that is opened,
  // replaced and closed as the downloads popup is, so one of the two is open
  // at a time.
  uint32_t OpenExtensions(phi_framework::ShellId shell,
                          ExtensionsPanelSpec panel,
                          OverlayCallback callback,
                          ExtensionsChannel channel = {});
  // As PostDownloadsRows, for the open extensions popup's list.
  bool PostExtensionsList(phi_framework::ShellId shell,
                          const std::string& items_json);
  // As PostExtensionsList, for the Website section's state ("" removes the
  // section), its certificate row and its content blocking row ("" for
  // none); the box grows or shrinks with them.
  bool PostExtensionsSite(phi_framework::ShellId shell,
                          const std::string& site,
                          const std::string& certificate = "",
                          const std::string& content_blocking = "");
  // Closes the open extensions popup (its callback hears kReplaced).
  void CloseExtensions(phi_framework::ShellId shell);
  // A menu over the open extensions popup, which stays as it is under it
  // (the Website section's Settings menu; Mac
  // ExtensionList.swift:664-667). 0 when no popup is open. While it shows,
  // the overlay covers the client area (the menu's backdrop takes every
  // press) and the popup is drawn in its place. An item ends the menu
  // (kChosen; the caller closes the popup), Escape or a press anywhere ends
  // the menu only, and the popup ending by any way ends the menu first with
  // the same reason. A second one replaces the first.
  uint32_t OpenMenuOverExtensions(phi_framework::ShellId shell,
                                  MenuSpec menu,
                                  OverlayCallback callback);

  // The Space icon picker: a modal item that is opened,
  // replaced and closed as the popups are (its own box with the keyboard; a
  // press outside it closes it and reaches what is below). It has no
  // channel: a choice ends it, and the answer is kChosen with the icon value
  // (a Space icon value, IsSpaceIconValue; anything else is dropped and it
  // stays).
  uint32_t OpenIconPicker(phi_framework::ShellId shell,
                          IconPickerSpec picker,
                          OverlayCallback callback);
  // Closes the open icon picker (its callback hears kReplaced).
  void CloseIconPicker(phi_framework::ShellId shell);

  // The Edit Theme strip: a modal item opened,
  // replaced and closed as the icon picker is, with no channel. The answer is
  // kChosen with a built-in theme id (IsBuiltInThemeId); anything else is
  // dropped and it stays.
  uint32_t OpenThemePicker(phi_framework::ShellId shell,
                           ThemePickerSpec picker,
                           OverlayCallback callback);

  // Tab search (Mac SearchTabsContainerViewController): a
  // modal item opened, replaced and closed as the popups are, over the whole
  // client area with the keyboard. The page places its panel and reports the
  // box (pill_box); from then on the overlay takes the pointer there only, so
  // a press beside it is a press outside (rule 43): it closes it and reaches
  // what is below. It also closes when the focused tab changes. A row's run
  // (the item of the page's choose) goes to `channel` and the item
  // stays: the opener closes it (CloseTabSearch) when the switch worked.
  using TabSearchHandler =
      std::function<void(phi_framework::ShellId, const std::string&)>;
  // A row's close button: the handler says whether it closed the tab;
  // the manager then tells the page, which drops the row, and the item stays.
  using TabSearchCloseHandler =
      std::function<bool(phi_framework::ShellId, const std::string&)>;
  struct TabSearchChannel {
    TabSearchHandler on_run;
    TabSearchCloseHandler on_close;
  };
  uint32_t OpenTabSearch(phi_framework::ShellId shell,
                         TabSearchSpec search,
                         OverlayCallback callback,
                         TabSearchChannel channel = {});
  // Closes the open tab search; its callback hears kClosed.
  void CloseTabSearch(phi_framework::ShellId shell);
  bool TabSearchOpen(phi_framework::ShellId shell) const;

  // The Space chooser of an "ask every time" URL rule (Mac
  // SpaceChooserView.swift): a modal item like a dialog, over the whole client
  // area with the keyboard. While it is open a menu, a dialog, the input
  // panel or a popup is refused and the shortcuts do nothing (DialogOpen);
  // it is refused while a dialog is open and replaces any other modal item.
  // It answers kChosen with a row's id (an id it does not list is dropped and
  // it stays), kEscape, kOutsideClick (a press on the dimmed ground; Mac
  // :66-69), kSpaceSwitch (the Phi window shows another Space: the chooser's
  // Space left it, Mac SpaceSessionController.swift:1302-1306) or the ends
  // every item has (kWindowClosing, kPageReloaded). The Phi window losing
  // the activation, a resize or a shortcut leaves it (Mac's chooser is a
  // child window of its own).
  uint32_t OpenSpaceChooser(phi_framework::ShellId shell,
                            SpaceChooserSpec chooser,
                            OverlayCallback callback);
  bool SpaceChooserOpen(phi_framework::ShellId shell) const;

  // The feedback form: a modal item like a
  // dialog (the whole client area, the keyboard, the shortcuts off; refused
  // while a dialog is open, replaces any other modal item). It ends on
  // Escape (the page's close button says the same), its opener's
  // CloseFeedbackForm (kClosed) and the ends every item has; nothing else
  // ends it. What it says while it stays open (a draft, Send, a link) goes to
  // its channel.
  using FeedbackHandler =
      std::function<void(phi_framework::ShellId, const FeedbackSaid&)>;
  struct FeedbackChannel {
    FeedbackHandler on_message;
  };
  uint32_t OpenFeedbackForm(phi_framework::ShellId shell,
                            FeedbackFormSpec form,
                            OverlayCallback callback,
                            FeedbackChannel channel);
  bool FeedbackFormOpen(phi_framework::ShellId shell) const;
  // Tells the open form `id` whether it is submitting, and the error to
  // show (""). False when it is not the shell's open form.
  bool PostFeedbackState(phi_framework::ShellId shell,
                         uint32_t id,
                         bool submitting,
                         const std::string& error);
  // Tells the open form `id` its attachments and the alert's text ("" for
  // none). False when it is not the shell's open form.
  bool PostFeedbackAttachments(
      phi_framework::ShellId shell,
      uint32_t id,
      const std::vector<FeedbackAttachmentItem>& attachments,
      const std::string& error);
  void CloseFeedbackForm(phi_framework::ShellId shell, uint32_t id);

  // The editor (Mac EditPinnedTabView.swift): a modal item
  // like a dialog (the whole client area, the keyboard, the shortcuts off;
  // refused while a dialog is open, replaces any other modal item). It ends on
  // Save (kButton "save" with one text per pane), Escape (Cancel says the
  // same) and the ends every item has; nothing else ends it.
  uint32_t OpenEditor(phi_framework::ShellId shell,
                      EditorSpec editor,
                      OverlayCallback callback);
  bool EditorOpen(phi_framework::ShellId shell) const;

  // Called by every Open* of a modal item (a menu, a dialog, the input
  // panel, a popup, the icon picker) that is not refused, before it is shown
  // (extensions-ui 06: what Chromium shows over the shell closes first). Not
  // an item's channel but a notice to another feature: the extensions
  // module registers for it while it lives.
  using ModalOpeningHandler = std::function<void(phi_framework::ShellId)>;
  void SetModalOpeningHandler(ModalOpeningHandler handler) {
    modal_opening_handler_ = std::move(handler);
  }

  // Called when a modal item is open over a shell that had none, and when
  // none is left; not when one replaces another, nor for a window that closes.
  // The shell page keeps what it shows over the web content meanwhile.
  using ModalChangedHandler =
      std::function<void(phi_framework::ShellId, bool open)>;
  void SetModalChangedHandler(ModalChangedHandler handler) {
    modal_changed_handler_ = std::move(handler);
  }

  // The fog over the content area of an agent Space the agent controls
  // (Mac EdgeFogOverlayView.swift:9-17). A non-modal item that
  // stays until ClearFog: while it is there the overlay takes every pointer
  // event over the content area and the keyboard (the page left none), so
  // nothing the user does reaches the page below it; the sidebar is not
  // under it. A modal item opens above it as ever: a menu or a dialog over
  // the whole client area; the input panel and the popups over the bounding
  // box of their box and the content area, where a press outside their box
  // closes them (the page reports it) and reaches nothing else. The same
  // spec again changes nothing.
  void SetFog(phi_framework::ShellId shell, FogSpec fog);
  void ClearFog(phi_framework::ShellId shell);
  bool HasFog(phi_framework::ShellId shell) const;

  // The pill of an agent Space (Mac AgentSpaceOverlayView.swift):
  // a non-modal item above the fog and below every modal item, at most one
  // per shell, that stays until ClearAgentPill. The page places it in the
  // content area and reports its box (pill_box); over the fog it is inside
  // the fog's rectangle, and without the fog the overlay is its box alone
  // (the window grown to whatever else is up), without the keyboard, so the
  // page beside it takes every press. Until the page reports its
  // box, the band at the bottom of the content area it may take. The fog
  // going while the overlay had the keyboard hides the overlay first, which
  // gives the keyboard back (shell rule 31). `handler` hears the page's
  // buttons "take_control", "hand_back" and "finish"; the pill stays.
  // The same spec again changes nothing; a new handler replaces the old.
  using PillHandler =
      std::function<void(phi_framework::ShellId, const std::string&)>;
  void SetAgentPill(phi_framework::ShellId shell,
                    AgentPillSpec pill,
                    PillHandler handler);
  void ClearAgentPill(phi_framework::ShellId shell);
  bool HasAgentPill(phi_framework::ShellId shell) const;

  // The handoff card (Mac presentHandoffPrompt, AgentSpaceManager.
  // swift:1012-1081): a non-modal item, at most one per shell, above the fog
  // and the pill and below every modal item, that stays until
  // ClearHandoffCard. The page centres it in the content area and reports its
  // box (pill_box); the overlay is that box (the window grown to what else
  // is up) and has no keyboard, so the user's typing and the presses
  // beside the card go where they went. `handler` hears the page's buttons
  // "switch" and "later"; the card stays until the client clears it. The same
  // spec again changes nothing; a new handler replaces the old.
  using CardHandler =
      std::function<void(phi_framework::ShellId, const std::string&)>;
  void SetHandoffCard(phi_framework::ShellId shell,
                      HandoffCardSpec card,
                      CardHandler handler);
  void ClearHandoffCard(phi_framework::ShellId shell);
  bool HasHandoffCard(phi_framework::ShellId shell) const;
  // The Space hover card (Mac SpaceHoverTooltipController: a borderless,
  // non-activating panel that ignores the mouse, SpacesStripView.swift:
  // 3104-3116): a non-modal item, at most one per shell, that takes no
  // pointer event and never the keyboard. While it is up (and no modal item
  // is open) the overlay window is the whole client area with no margin, so
  // the page can place the card anywhere in it, and the page takes the
  // pointer only in the boxes of the other non-modal items (the toasts, the
  // notices, the pill, the handoff card): none at all when the card is
  // alone (rule 52). While a modal item is open there is no card: one asked
  // for meanwhile, or one that was up when the item opened, is held and
  // shown again when no modal item is open any more, unless the strip hid it
  // before (Mac: the card of the hovered pip is presented while no picker is
  // open, SpacesStripView.swift:1563-1566, so it is back when the picker
  // closes under a resting pointer). The client's log has a line when a
  // card is shown, held or hidden (no name in it). A card cleared with
  // nothing else up leaves the overlay shown, taking nothing, until the page
  // says it has drawn a picture without it (space_card_gone): hidden before
  // that, the overlay would show the old card for a frame the next time it
  // is shown. The same spec again changes nothing; another one replaces it
  // under a new id.
  void SetSpaceCard(phi_framework::ShellId shell, SpaceCardSpec card);
  void ClearSpaceCard(phi_framework::ShellId shell);
  bool HasSpaceCard(phi_framework::ShellId shell) const;
  // The group overview: over the content area, opaque, with
  // the keyboard, under the fog and every other item. The same spec again
  // changes nothing; another one is told to the page under the same id. The
  // handler gets the page's answers: kSelect or kCloseTab with the card's
  // tab, kClose (the header's close button or Escape) with 0. It stays up
  // until ClearGroupOverview: the owner decides what each answer does.
  // `tab` is a card's (kSelect, kCloseTab), `text` the editor's title
  // (kDraftTitle, kCommitTitle) or its colour (kColor).
  enum class OverviewAnswer {
    kSelect,
    kCloseTab,
    kClose,
    kNewTab,
    kDraftTitle,
    kCommitTitle,
    kColor,
  };
  using OverviewHandler = std::function<void(phi_framework::ShellId,
                                             OverviewAnswer,
                                             int32_t,
                                             const std::string&)>;
  void SetGroupOverview(phi_framework::ShellId shell,
                        GroupOverviewSpec overview,
                        OverviewHandler handler);
  void ClearGroupOverview(phi_framework::ShellId shell);
  bool HasGroupOverview(phi_framework::ShellId shell) const;
  // The agent's cursor and input effects over the fog (Mac
  // AgentSpaceOverlayView.moveCursor, playEffect), points in the page's CSS
  // pixels from the web area's top left. They are drawn inside the fog, above
  // its wash and below the pill, and take no input. The cursor point is kept
  // for as long as the fog is up and sent again whenever the page is told
  // of the fog anew; it goes with ClearFog. Without a presented fog the
  // cursor is only kept and an effect is dropped, never queued.
  void SetAgentCursor(phi_framework::ShellId shell, double x, double y);
  void PlayAgentEffect(phi_framework::ShellId shell,
                       const AgentEffectSpec& effect);

  uint32_t ShowNotice(phi_framework::ShellId shell,
                      NoticeSpec notice,
                      OverlayCallback callback = {});
  void CloseNotice(phi_framework::ShellId shell, uint32_t id);

  bool ModalOpen(phi_framework::ShellId shell) const;
  bool MenuOpen(phi_framework::ShellId shell) const;
  // A dialog or the Space chooser is open: modal for the Phi window, its
  // shortcuts do nothing.
  bool DialogOpen(phi_framework::ShellId shell) const;
  bool InputPanelOpen(phi_framework::ShellId shell) const;
  bool DownloadsOpen(phi_framework::ShellId shell) const;
  bool ExtensionsOpen(phi_framework::ShellId shell) const;
  bool IconPickerOpen(phi_framework::ShellId shell) const;
  bool ThemePickerOpen(phi_framework::ShellId shell) const;
  size_t NoticeCount(phi_framework::ShellId shell) const;

  // The page area of the shell (SetShellContentRect's rectangle): where
  // notices sit. A change closes an open downloads popup (kResize).
  void SetContentArea(phi_framework::ShellId shell, const OverlayRect& area);
  // What SetContentArea was given last; empty before.
  OverlayRect ContentArea(phi_framework::ShellId shell) const;

  // What the framework says (the delegate's overlay and shell callbacks).
  void OnOverlayReady(phi_framework::ShellId shell);
  void OnOverlayMessage(phi_framework::ShellId shell, std::string_view json);
  // The framework hid the overlay itself: reason 1 the shell is closing, 2 the
  // page reloaded.
  void OnOverlayDismissed(phi_framework::ShellId shell, int32_t reason);
  void OnShellDeactivated(phi_framework::ShellId shell);
  // The shell became the active window: a modal item gets the keyboard it
  // could not take before (ShowOverlay gives it only to an active shell).
  void OnShellActivated(phi_framework::ShellId shell);
  // The shell page is about to be given the keyboard (FocusShellPage, rule
  // 24) for a field of its own. While the overlay holds it for the fog or
  // the group overview only (no modal item), the framework would refuse
  // (rule 31: nothing takes the keyboard from a shown overlay that has it):
  // the overlay lets it go, in place, until ReturnKeyboard, an item that
  // takes the keyboard or the cover's end. Otherwise nothing.
  void LendKeyboard(phi_framework::ShellId shell);
  // The shell page's field that LendKeyboard was for has ended: the cover
  // takes the keyboard back. Nothing when it was not lent.
  void ReturnKeyboard(phi_framework::ShellId shell);
  // A press of any mouse button outside the overlay's rectangle
  // (PhiLinuxShellDelegate:: OnOverlayOutsidePress, rule 43): the input panel
  // and the downloads popup close. The press is not taken: the page below gets
  // it as any press. A menu and a dialog cover the whole client area, so no
  // press is outside them.
  void OnOutsidePress(phi_framework::ShellId shell);
  // The shell is gone (closed or forced). Dismisses what is left.
  void OnShellGone(phi_framework::ShellId shell);

  // What the client itself does in a Phi window.
  void OnSpaceSwitched(phi_framework::ShellId shell);
  // The focused tab of the Phi window changed: an input panel closes.
  void OnFocusedTabChanged(phi_framework::ShellId shell);
  // A shortcut is about to run: a menu closes first.
  void OnShortcut(phi_framework::ShellId shell);

  // The size of the strip the overlay takes for notices, in DIPs (the page
  // lays them out inside it).
  static constexpr int kNoticeWidth = 380;
  static constexpr int kNoticeHeight = 160;
  static constexpr int kNoticeMargin = 12;
  // The toasts: 320 wide (Mac LivingDownloadsListView.swift:252), each 64
  // high (padding 12 around a 40 icon, :335-337,360-361), 8 apart (:252),
  // 16 from the content area's bottom right (OverlayToastContainer.swift:82,
  // 146-158).
  static constexpr int kToastWidth = 320;
  static constexpr int kToastHeight = 64;
  static constexpr int kToastSpacing = 8;
  static constexpr int kToastEdge = 16;
  // What a toast's shadow needs around the stack (rule 45).
  static const OverlayMargin kToastMargin;
  // The downloads popup's box (downloads.css; Mac DownloadsListView.swift:
  // 12-15,27; Windows' popover at most 317 high) and its shadow's margin.
  static constexpr int kDownloadsWidth = 340;
  static constexpr int kDownloadsRowHeight = 56;
  static constexpr int kDownloadsEmptyHeight = 120;
  static constexpr int kDownloadsFooterHeight = 33;
  static constexpr int kDownloadsMaxHeight = 317;
  // The shadow's margin of both popups.
  static const OverlayMargin kPopupMargin;
  // The extensions popup's box (extensions-menu.css; Mac ExtensionList.swift:
  // 50-56, :91-133): 242 wide; cells 32 high, 6 apart, four columns, four
  // rows at most; the empty text 100 high. kExtensionsChromeHeight is all
  // but the grid: padding 12 and 12, the two section titles 20 each, gaps 8,
  // 8 and 4, the Manage Extensions row 22.
  static constexpr int kExtensionsWidth = 242;
  static constexpr int kExtensionsColumns = 4;
  static constexpr int kExtensionsMaxRows = 4;
  static constexpr int kExtensionsCellHeight = 32;
  static constexpr int kExtensionsCellGap = 6;
  static constexpr int kExtensionsEmptyHeight = 100;
  static constexpr int kExtensionsChromeHeight = 106;
  // The Website section (Mac ExtensionList.swift:136-165): the gap of 8, the
  // title 20, a gap of 4, the status row 22, a gap of 4 and the Settings row
  // 22.
  static constexpr int kExtensionsSiteHeight = 80;
  // Its certificate row (Mac ExtensionList.swift:146-158, :500): a gap of 4
  // and the row 22.
  static constexpr int kExtensionsCertificateHeight = 26;
  // Its content blocking row (Mac ExtensionList.swift:160-164, :615): a gap
  // of 4 and the row 22.
  static constexpr int kExtensionsContentBlockingHeight = 26;
  // The icon picker's fixed box (Mac IconPicker.swift:511-513).
  static constexpr int kIconPickerWidth = 262;
  static constexpr int kIconPickerHeight = 280;
  // The Edit Theme strip's fixed box: ui/src/overlay/theme-picker.css (a test
  // reads these two numbers and holds the page's size to them).
  static constexpr int kThemePickerWidth = 232;
  static constexpr int kThemePickerHeight = 40;
  // The pill (Mac PILL :316-326): 40 high, 24 above the bottom of the
  // content area, at least 16 from either side.
  static constexpr int kPillHeight = 40;
  static constexpr int kPillBottom = 24;
  static constexpr int kPillSide = 16;
  // The card's width (Mac HandoffPromptView, AgentSpaceManager.swift:1593)
  // and the height guessed until the page reports its box.
  static constexpr int kCardWidth = 320;
  static constexpr int kCardGuessHeight = 180;
  // The input panel's row before the page says how high its box is (Mac
  // OmniBoxViewController.swift:89).
  static constexpr int kInputRowHeight = 57;
  // What the input panel's shadow needs around its box.
  static const OverlayMargin kInputMargin;

 private:
  // Tells the modal-opening handler, if any.
  void NotifyModalOpening(phi_framework::ShellId shell);
  // After the overlay was brought in line: tells a change of has_modal.
  void NotifyModalChanged(phi_framework::ShellId shell);
  struct Modal {
    uint32_t id = 0;
    enum class Kind {
      kMenu,
      kDialog,
      kInput,
      kDownloads,
      kExtensions,
      kIconPicker,
      kThemePicker,
      kSpaceChooser,
      kTabSearch,
      kFeedbackForm,
      kEditor
    } kind = Kind::kMenu;
    MenuSpec menu;
    DialogSpec dialog;
    OverlayCallback callback;
    InputPanelSpec input;
    DownloadsPanelSpec downloads;
    ExtensionsPanelSpec extensions;
    IconPickerSpec icon_picker;
    ThemePickerSpec theme_picker;
    SpaceChooserSpec space_chooser;
    TabSearchSpec tab_search;
    // Tab search's panel as the page reported it; empty: not yet.
    OverlayRect tab_search_box;
    FeedbackFormSpec feedback;
    EditorSpec editor;
    // The item's channel (the one of its kind); dropped with the item.
    InputPanelChannel input_channel;
    DownloadsChannel downloads_channel;
    ExtensionsChannel extensions_channel;
    TabSearchChannel tab_search_channel;
    FeedbackChannel feedback_channel;
  };
  struct Notice {
    uint32_t id = 0;
    NoticeSpec spec;
    OverlayCallback callback;
  };
  struct Delivery {
    OverlayCallback callback;
    OverlayResult result;
  };
  struct Shell {
    bool ready = false;
    // has_modal as the modal changed handler was last told it.
    bool modal_told = false;
    // The overlay is shown as far as the manager knows, as asked with this.
    bool shown = false;
    OverlayRect shown_rect;
    bool shown_focus = false;
    // The cover let the keyboard go to the shell page (LendKeyboard).
    bool keyboard_lent = false;
    // The margin the host was last given (rules 45, 52).
    OverlayMargin margin;
    // Where the shown overlay takes the pointer (rule 52).
    std::vector<OverlayRect> shown_regions;
    // The window of the last idle Show (toasts, notices): while it is the
    // window shown, a smaller idle strip stays in it.
    OverlayRect idle_rect;
    OverlayMargin idle_margin;
    OverlayRect content_area;
    bool has_modal = false;
    Modal modal;
    // The menu over the extensions popup (OpenMenuOverExtensions); id 0 for
    // none. Only while the modal item is that popup.
    uint32_t over_id = 0;
    MenuSpec over_menu;
    OverlayCallback over_callback;
    // The input panel's box height as the page reported it.
    int input_height = 0;
    std::vector<Notice> notices;
    // The toasts: their item id (0 while there are none), rows, count and
    // channel.
    uint32_t toasts_id = 0;
    std::string toasts_json;
    size_t toast_count = 0;
    ToastsChannel toasts_channel;
    // What the page has been told, to send only the difference.
    uint32_t presented_modal = 0;
    uint32_t presented_over = 0;
    // id -> where the page was told the notice goes.
    std::map<uint32_t, OverlayRect> presented_notices;
    // The toasts' rows and place as the page was told; empty: not told.
    std::string presented_toasts;
    OverlayRect presented_toasts_rect;
    uint32_t presented_toasts_id = 0;
    bool has_layout = false;
    int layout_x = 0;
    int layout_y = 0;
    // The fog: its item id (0: none) and spec, and what the page was told.
    uint32_t fog_id = 0;
    FogSpec fog;
    // The agent's cursor over the fog (SetAgentCursor), none before the
    // first point.
    std::optional<std::pair<double, double>> agent_cursor;
    uint32_t presented_fog = 0;
    FogSpec presented_fog_spec;
    OverlayRect presented_fog_rect;
    // The pill: its item id (0: none), spec, handler and the box the page
    // reported (empty: none yet), and what the page was told.
    uint32_t pill_id = 0;
    AgentPillSpec pill;
    PillHandler pill_handler;
    OverlayRect pill_box;
    uint32_t presented_pill = 0;
    AgentPillSpec presented_pill_spec;
    OverlayRect presented_pill_rect;
    // The group overview, as the fog: item id (0: none), spec,
    // handler, and what the page was told.
    uint32_t overview_id = 0;
    GroupOverviewSpec overview;
    OverviewHandler overview_handler;
    uint32_t presented_overview = 0;
    GroupOverviewSpec presented_overview_spec;
    OverlayRect presented_overview_rect;
    // The handoff card, as the pill: item id (0: none), spec,
    // handler, the box the page reported, and what the page was told.
    uint32_t card_id = 0;
    HandoffCardSpec card;
    CardHandler card_handler;
    OverlayRect card_box;
    uint32_t presented_card = 0;
    HandoffCardSpec presented_card_spec;
    OverlayRect presented_card_rect;
    // The Space hover card: its item id (0: none) and spec, the id the page was
    // told, and the id of a card the page was told to close and has not yet
    // said it drew without (0: none).
    uint32_t space_card_id = 0;
    SpaceCardSpec space_card;
    uint32_t presented_space_card = 0;
    uint32_t space_card_fading = 0;
    // The card the strip still asks for while a modal item is open: shown
    // under a new id once no modal item is open, unless the strip hid it.
    std::optional<SpaceCardSpec> held_space_card;
  };

  Shell& State(phi_framework::ShellId shell) { return shells_[shell]; }
  // A dialog or the Space chooser is open: no other modal item opens.
  static bool Blocks(const Shell& state);
  // The downloads popup, the extensions popup, the icon picker, the theme
  // strip or tab search is open:
  // each is its own box, closed by a press outside it and a change of the
  // content area.
  bool PopupOpen(phi_framework::ShellId shell) const {
    return DownloadsOpen(shell) || ExtensionsOpen(shell) ||
           IconPickerOpen(shell) || ThemePickerOpen(shell) ||
           TabSearchOpen(shell);
  }
  // A menu, the input panel or the downloads popup is open: what closes on
  // deactivation, a Space switch and a shortcut.
  bool ClosesLikeMenu(phi_framework::ShellId shell) const;
  // Ends the modal item and queues its answer (the menu over it first).
  void EndModal(Shell& state,
                const OverlayResult& result,
                std::vector<Delivery>* out);
  // Ends the menu over the extensions popup, if any, and queues its answer.
  static void EndOverMenu(Shell& state,
                          const OverlayResult& result,
                          std::vector<Delivery>* out);
  // Tells the page of the menu over the popup: opened, replaced or gone.
  void PresentOverMenu(phi_framework::ShellId shell, Shell& state);
  void EndAll(Shell& state, DismissReason reason, std::vector<Delivery>* out);
  void EndNotice(Shell& state,
                 size_t index,
                 OverlayResult result,
                 std::vector<Delivery>* out);
  // Marks `shell` changed and runs the callbacks; once the outermost call is
  // done, every changed shell's overlay is brought in line with its state.
  void Finish(phi_framework::ShellId shell,
              const std::vector<Delivery>& deliveries);
  void Present(phi_framework::ShellId shell);
  // Tells the page the toasts it shows are gone, if it shows any.
  void ClosePresentedToasts(phi_framework::ShellId shell, Shell& state);
  void Run(const std::vector<Delivery>& deliveries);
  // Shows the overlay as asked (once: the same call again is not sent). The
  // page takes the pointer in `regions`; none given: in all of `rect`; an
  // empty list: nowhere (rule 52, count 0). False when the host refuses.
  bool ShowAs(phi_framework::ShellId shell,
              Shell& state,
              const OverlayRect& rect,
              bool focus,
              const OverlayMargin& margin,
              std::optional<std::vector<OverlayRect>> regions = {});
  OverlayRect NoticeRect(const Shell& state) const;
  OverlayRect ToastRect(const Shell& state) const;
  // Where the overlay is with no modal item: the notices' strip, the toasts'
  // stack or the bounding box of both.
  OverlayRect IdleRect(const Shell& state, bool notices, bool toasts) const;
  // The box of each item that is up without being modal or a cover: the pill,
  // the card, the notices' strip and the toasts' stack.
  std::vector<OverlayRect> ItemRegions(const Shell& state) const;
  static OverlayRect FullArea();
  // The fog is set and has a content area to cover.
  static bool FogUp(const Shell& state);
  // Where the overlay is while the fog is up: the content area, grown to a
  // box modal item (the input panel, a popup) that reaches past it, with
  // `margin` set for that item's shadow and the toasts. Without such an item
  // the margin is 0: the toasts sit inside the content area and their
  // shadow is cut at its edge.
  OverlayRect FogRect(const Shell& state, OverlayMargin* margin) const {
    return CoverRect(state, FogArea(state), margin);
  }
  // The part of the content area the fog covers and the pill sits in
  // (one pane of a split, else all of it).
  static OverlayRect FogArea(const Shell& state);
  static OverlayRect PillArea(const Shell& state);
  // A cover that takes the keyboard: the group overview, or a fog over the
  // focused tab (FogSpec::keyboard).
  static bool CoverTakesKeyboard(const Shell& state);
  // `area` grown to the open modal item's box when it reaches past it (a
  // menu or a dialog: the whole client area), with the box's shadow there.
  OverlayRect CoverRect(const Shell& state,
                        const OverlayRect& area,
                        OverlayMargin* margin) const;
  // The pill is set and has a content area to sit in.
  static bool OverviewUp(const Shell& state);
  // The fog or the group overview covers the content area: the overlay
  // window is then the client area whatever opens over it (ShowAs).
  static bool Covered(const Shell& state);
  void PresentOverview(phi_framework::ShellId shell, Shell& state);
  static bool PillUp(const Shell& state);
  static bool CardUp(const Shell& state);
  // Where the card is: the box the page reported, else a guess centred in
  // the content area.
  static OverlayRect CardRect(const Shell& state);
  // The overlay's rectangle with the card up and no fog or pill: the card's
  // box with the notices or toasts that are up.
  OverlayRect CardCoverRect(const Shell& state, OverlayMargin* margin) const;
  void PresentCard(phi_framework::ShellId shell, Shell& state);
  // Tells the page the Space card it shows is gone (when it is not the one
  // up), or of the card that is up.
  // Holds |card| while a modal item is open, in place of any card that was
  // up (one log line when the held card changes).
  void HoldSpaceCard(Shell& state, SpaceCardSpec card);
  void CloseSpaceCard(phi_framework::ShellId shell, Shell& state);
  void OpenSpaceCard(phi_framework::ShellId shell, Shell& state);
  // Where the pill is: the box the page reported, or the band it may take.
  static OverlayRect PillRect(const Shell& state);
  // Tells the page where the pill is, or that it is gone.
  void PresentPill(phi_framework::ShellId shell, Shell& state);
  // Where the overlay is with the pill up and no fog: the pill's box grown
  // to what else is up (a modal item's box, the notices, the toasts), with
  // the margin their shadows need.
  OverlayRect PillCoverRect(const Shell& state, OverlayMargin* margin) const;
  // Gives the keyboard to the shown overlay while the fog or a modal item is
  // up (a shell that was not active could not take it, rule 30).
  void TakeKeyboard(phi_framework::ShellId shell);
  // Tells the page where the fog is, or that it is gone.
  void PresentFog(phi_framework::ShellId shell, Shell& state);
  // Where the open modal item is shown.
  OverlayRect ModalRect(const Shell& state) const;
  static OverlayRect InputRect(const InputPanelSpec& panel, int height);
  static OverlayRect DownloadsRect(const DownloadsPanelSpec& panel);
  static OverlayRect ExtensionsRect(const ExtensionsPanelSpec& panel);
  static OverlayRect IconPickerRect(const IconPickerSpec& picker);
  static OverlayRect ThemePickerRect(const ThemePickerSpec& picker);
  // The margin around the box of the input panel or the downloads popup:
  // its `shadow`, grown to hold the toasts and their shadow and the notices
  // while there are any (story 28). Only the box takes input, so a press on a
  // toast reaches what is below it (rules 43, 45).
  OverlayMargin ModalMargin(const Shell& state,
                            const OverlayRect& box,
                            const OverlayMargin& shadow) const;
  // True while a callback runs: a nested change waits for the outer Finish.
  int depth_ = 0;
  std::set<phi_framework::ShellId> dirty_;
  uint32_t next_id_ = 1;
  ModalOpeningHandler modal_opening_handler_;
  ModalChangedHandler modal_changed_handler_;
  OverlayPort* port_;
  std::map<phi_framework::ShellId, Shell> shells_;
};

}  // namespace phi_client

#endif  // CLIENT_OVERLAY_MANAGER_H_
