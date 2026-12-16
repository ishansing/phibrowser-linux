// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OVERLAY_CONTENT_H_
#define CLIENT_OVERLAY_CONTENT_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "client/overlay_port.h"

namespace phi_client {

// What the rest of the client asks the overlay to show: data only. The page
// draws it (protocol/README.md, "Overlay"); no callback reaches into the
// page. The shapes follow Windows' PhiMenuSpec (phi_shell_menus.h) and Mac's
// menu items: a stable id, the label as data, the target held by the caller.

struct MenuItem {
  // What the result names; empty ids are refused by the page's reader.
  std::string id;
  std::string label;
  // A Phi icon name, "" for none.
  std::string icon;
  // A hint such as "Ctrl+W"; the menu does not act on it.
  std::string shortcut;
  // Grey text at the right end of the row, before the hint (the "..." list's
  // profile name, Mac SpacesStripView.swift:2497-2501); "" for none.
  std::string detail;
  bool enabled = true;
  bool checked = false;
  // The page draws the row's label in the danger colour.
  bool critical = false;
  bool separator = false;
  // Text the page puts on the clipboard when the item is chosen, in the same
  // click (Copy Link). Empty: nothing is copied.
  std::string copy;
  // A page the row stands for: the page shows that page's favicon in the
  // row's icon place (the /pageicon resource). Empty: no page.
  std::string page_url;
  // The text of the row's tooltip; empty: none.
  std::string tooltip;
  // A tab group colour name (grey, blue, ...): the page draws that colour's
  // swatch in the row's icon place. Empty: none.
  std::string swatch;
  // An agent's brand image the page draws in the row's icon place instead of
  // `icon` (SpaceInfo::agent_image). Empty: none.
  std::string agent_image;
  // The submenu, to any depth; an item with a submenu is not itself
  // chosen.
  std::vector<MenuItem> submenu;
};

struct MenuSpec {
  // Where it opens, in the Phi window's client coordinates (DIPs). The page
  // keeps it inside the window.
  int x = 0;
  int y = 0;
  std::vector<MenuItem> items;
};

struct DialogButton {
  std::string id;
  std::string label;
  // Enter presses it.
  bool is_default = false;
  bool destructive = false;
};

// A single-line text field above the buttons.
struct DialogField {
  std::string value;
  bool select_all = true;
  // Shown while the field is empty; "" for none.
  std::string placeholder;
};

// A checkbox above the buttons, off when the dialog opens (Mac NSAlert's
// suppression button, SpaceManager.swift:8797-8803).
struct DialogCheckbox {
  std::string label;
};

// Escape is Cancel: the caller gets kDismissed with kEscape.
struct DialogSpec {
  std::string title;
  std::string body;
  std::vector<DialogButton> buttons;
  std::optional<DialogField> field;
  std::optional<DialogCheckbox> checkbox;
  // The default non-destructive button takes the accent colour of this theme
  // (the current Space's, as Mac's PhiAlert; the page knows the colours). ""
  // is the default theme, as for a Space with none pinned. Unset: the page's
  // own colour.
  std::optional<std::string> theme;
};

// The editor (Mac EditPinnedTabView.swift): a dialog over
// a scrim on the whole client area, modal for its Phi window like a dialog.
// A header (the favicon of `icon_url`, "" for none; `title`; `subtitle`),
// one name field and one address field per pane, and the buttons `cancel`
// and `save`. The client chooses every text; the page knows no modes. Save
// is disabled while a required field is blank after trimming (Mac
// EV:812-837). It answers kButton "save" with every pane's text, trimmed, in
// the order of `panes`; Cancel and Escape answer kEscape.
struct EditorPane {
  std::string name;
  std::string url;
  std::string name_label;
  std::string url_label;
  std::string name_placeholder;
  std::string url_placeholder;
  bool name_required = true;
  bool url_required = true;
};

// One entry of an editor's folder choice: `id` is what
// Save answers with, `depth` the entry's indentation (0 for the first).
struct EditorFolder {
  std::string id;
  std::string text;
  int depth = 0;
  bool operator==(const EditorFolder&) const = default;
};

// The last entry of the folder choice, "New Folder...", and the page it opens
// in place of the editor's own (Mac EditPinnedTabView.swift:
// 875-946, :1049-1056). The page's Cancel and Save are the editor's.
struct EditorNewFolder {
  std::string entry;
  std::string title;
  std::string subtitle;
  std::string label;
  std::string placeholder;
  bool operator==(const EditorNewFolder&) const = default;
};

struct EditorSpec {
  std::string icon_url;
  std::string title;
  std::string subtitle;
  std::vector<EditorPane> panes;
  std::string cancel;
  std::string save;
  // An optional folder choice under the panes (Mac EditPinnedTabView.swift:
  // 670-690), labelled `folder_label`, with `folder` selected; none when
  // `folders` is empty. Save then answers with the chosen entry's id.
  std::string folder_label;
  std::vector<EditorFolder> folders;
  std::string folder;
  // The "New Folder..." entry; only with `folders`.
  std::optional<EditorNewFolder> new_folder;
};

// What one pane holds when Save is pressed.
struct EditorPaneText {
  std::string name;
  std::string url;
  bool operator==(const EditorPaneText&) const = default;
};

// The address bar's input panel (Mac OmniBoxViewController without
// suggestions): one input row, modal like a menu. `text` is selected when it
// opens. The row sits at (x, y) with `width`, in the Phi window's client
// coordinates (DIPs); the caller decides anchored or centred. A submit
// answers kButton with id "submit" and the row's text.
struct InputPanelSpec {
  std::string text;
  // Shown while the row is empty; "" for none.
  std::string placeholder;
  int x = 0;
  int y = 0;
  int width = 0;
  // Space chooses a keyword-search engine too (Chromium's setting).
  bool keyword_space = false;
};

// What the input panel's page asks of the client while it is open:
// the address-bar query, its end, and the removal of a row.
struct OmniboxRequest {
  enum class Kind { kQuery, kStop, kDelete };
  Kind kind = Kind::kQuery;
  // kQuery: the typed text, as the page trimmed it.
  std::string text;
  // kQuery: the user has just deleted text, so no inline completion.
  bool prevent_inline = false;
  // kDelete: the row (the framework's line number).
  int line = -1;
};

// The downloads popup: a modal item like a menu whose top left
// is at (x, y) in the Phi window's client coordinates (DIPs; the page keeps it
// inside the window). `rows_json` is DownloadRowsJson's (downloads_model.h).
// Its footer answers kButton with id "page"; a row's action goes to the
// downloads handler and the popup stays.
struct DownloadsPanelSpec {
  int x = 0;
  int y = 0;
  std::string rows_json = "[]";
  // The popup: the most its box may be high (the room below (x, y) in the
  // Phi window); 0 for the toasts.
  int max_height = 0;
  // The popup: its box is max_height high whatever its rows (above the
  // sidebar footer's button; Mac's popover is 340 x
  // 317 whatever its rows, SidebarBottomBar.swift:307, :353), so its bottom
  // edge stays on the button while rows come and go.
  bool fill = false;
};

// The extensions popup (extensions-ui 04): the box's top left is at (x, y) in
// the Phi window's client coordinates (DIPs); `items_json` is
// ExtensionItemsJson's (shell_json.h). "Manage Extensions" answers kButton
// with id "manage"; a pin toggle goes to the pin handler and the popup stays.
struct ExtensionsPanelSpec {
  int x = 0;
  int y = 0;
  std::string items_json = "[]";
  // The most the box may be high (the room below (x, y) in the Phi window).
  int max_height = 0;
  // The "Website" section (Mac ExtensionList.swift:136-165):
  // the page's connection state, "secure", "partial", "insecure" or
  // "unknown"; "" for no section (a chrome: or phi: page). The Settings row
  // sends site_settings with the point its menu opens at.
  std::string site;
  // Its certificate row (Mac ExtensionList.swift:146-158):
  // "valid" or "invalid" (CertificateRow), "" for none. Only with a section.
  // The row sends site_certificate.
  std::string certificate;
  // Its "Content blocking on this site" row (Mac ExtensionList.swift:160-164,
  // :566-630): "on" (ticked) or "off" (ContentBlockingRow), "" for none. Only
  // with a section. The row sends site_content_blocking.
  std::string content_blocking;
};

// The Space icon picker: a modal item like the
// downloads popup, of the fixed size OverlayManager::kIconPickerWidth x
// kIconPickerHeight (Mac IconPicker.swift:511-513), its top left at (x, y)
// in the Phi window's client coordinates (DIPs; placed by its owner).
// `selected` is the icon value shown selected ("" for none). A press on an
// icon answers kChosen with the icon's value as `id`.
struct IconPickerSpec {
  int x = 0;
  int y = 0;
  std::string selected;
  // A reset button (the pinned cell's picker, Mac
  // IconPicker.swift:75-81): a press answers kButton with id "reset". The
  // Space's picker has none, and drops a reset message.
  bool reset = false;
};

// The Edit Theme strip: the eight built-in themes
// as swatches in one row, a modal item like the icon picker, of the fixed
// size OverlayManager::kThemePickerWidth x kThemePickerHeight, its top left
// at (x, y) in the Phi window's client coordinates. `selected` is the stored
// theme id of the Space ("" for none: the page shows the default theme
// selected). A press on a swatch answers kChosen with the built-in theme's id.
struct ThemePickerSpec {
  int x = 0;
  int y = 0;
  std::string selected;
};

// The Space chooser of a URL rule marked "ask every time" (Mac
// SpaceChooserView.swift and PhiChromiumCoordinator.swift:2165-2230): a
// list of destinations over a dimmed ground on the whole client area, no
// title. Each row is a destination: `id` a Space id or the generic Incognito
// target, `name`, `icon` (a Phi icon value), `theme` (the Space's theme id,
// "" for the default: the row's colour) and `current` (marked "Current").
// The first row starts selected (Mac :59). `theme` of the spec is the
// current Space's (the box's colour). A row chosen answers kChosen with its
// id; Escape answers kEscape, a press on the dimmed ground kOutsideClick
// (both "keep it here", Mac :66-69, :90).
struct SpaceChooserItem {
  std::string id;
  std::string name;
  std::string icon;
  std::string theme;
  bool current = false;
  bool operator==(const SpaceChooserItem&) const = default;
};

struct SpaceChooserSpec {
  std::vector<SpaceChooserItem> items;
  std::string theme;
  bool operator==(const SpaceChooserSpec&) const = default;
};

// The feedback form (Mac FeedbackView.swift):
// a dialog over a scrim on the whole client area with a multi-line
// description and the URL row; `description` is the text kept from an earlier
// opening, `url` the current tab's address as Linux shows it.
// An attachment's row (Mac FeedbackView.swift:322-360): `id` names it
// in the page's messages, `image` picks the picture icon, `show` whether it
// has a file to show in the file manager (a chosen file; a pasted image has
// none).
struct FeedbackAttachmentItem {
  std::string id;
  std::string name;
  bool image = false;
  bool show = false;
  bool operator==(const FeedbackAttachmentItem&) const = default;
};

// `attachments` are the draft's.
struct FeedbackFormSpec {
  std::string description;
  std::string url;
  std::vector<FeedbackAttachmentItem> attachments;
  bool operator==(const FeedbackFormSpec&) const = default;
};

// What the open form says (protocol/README.md, "feedback"): `action` with
// the description (`text`), the URL row (`url`), the row it is about
// (`attachment`, "remove" and "show") and a pasted image's PNG in base64
// (`data`, "paste").
struct FeedbackSaid {
  std::string action;
  std::string text;
  std::string url;
  std::string attachment;
  std::string data;
};

// A part of the content area as shares of its width and height, each 0 to
// 1 from its left and top edge: the pane of a split a tab draws in. The
// default is the whole area.
struct ContentShare {
  double left = 0;
  double top = 0;
  double right = 1;
  double bottom = 1;
  bool operator==(const ContentShare&) const = default;
};

// The fog over the page of an agent Space while the agent controls it
// (Mac EdgeFogOverlayView.swift): a wash of the theme colour
// and a lit ring over the content area. `theme` is the Space's theme id
// ("" for none: the page uses the default theme's colour). `transparent`
// (Mac EdgeFogOverlayView.swift:133-141): the page draws no wash
// and no edge light; everything else of the fog stays, its input above all.
//
// Over a driven tab of the user's own Space (Mac
// WebContentViewController.swift:4303-4319) the fog lies over that tab's
// pane only (`part`), and takes the keyboard only while the tab is the
// focused one (`keyboard`); an agent Space's fog keeps both defaults.
struct FogSpec {
  std::string theme;
  bool transparent = false;
  ContentShare part = {};
  bool keyboard = true;
  bool operator==(const FogSpec&) const = default;
};

// The pill of an agent Space (Mac AgentSpaceOverlayView.swift):
// the agent's name and mark (its brand image, LabelForAgent's, for an agent
// Mac's table knows, else "terminal"), the caption (in red when `error`), and
// who holds control: the agent (one button, Take control) or the user (`user`:
// Hand back and Finish). The page answers with the button "take_control",
// "hand_back" or "finish". `minimised` is the Developer switch "Show
// operated pages exactly as rendered" (Mac AgentSpaceOverlayView.swift:44-51,
// :72-84): a pill the page makes starts folded when it is set, and the page
// folds or unfolds a shown pill when it changes; between changes the user's own
// fold stays. `part` is the pane the pill sits in (a driven tab of the user's
// own Space); an agent Space's pill sits in the whole area.
struct AgentPillSpec {
  std::string name;
  std::string mark;
  std::string caption;
  bool error = false;
  bool user = false;
  bool minimised = false;
  ContentShare part = {};
  bool operator==(const AgentPillSpec&) const = default;
};

// The card of an agent's handoff (Mac HandoffPromptView,
// AgentSpaceManager.swift:1012-1081, :1593-1634): "The agent needs you",
// `body` (already cleaned, agent_handoff.h) as plain text, and the buttons
// "Switch to Agent Space" and "Later", which the page answers with the
// button "switch" or "later".
struct HandoffCardSpec {
  std::string body;
  bool operator==(const HandoffCardSpec&) const = default;
};

// The Space hover card (the shell page's Space strip; Mac SpaceHoverCard,
// SpacesStripView.swift:2685-2700, :2724-2840): the Space's `name`, its
// profile's name (`profile`, "" for none), its place in the strip (`index`,
// from 0: the page draws Ctrl and index + 1 for the first nine), the window
// theme's accent for the window's appearance (`accent`, "#rrggbb") and that
// appearance (`dark`). (`x`, `y`) is the pointer when the card came up, in
// the client area (DIPs); the page places the card from it.
struct SpaceCardSpec {
  std::string name;
  std::string profile;
  int32_t index = 0;
  std::string accent;
  bool dark = false;
  int32_t x = 0;
  int32_t y = 0;
  bool operator==(const SpaceCardSpec&) const = default;
};

// One input effect of the agent over its watched page (Mac
// AgentSpaceOverlayView.playEffect, :692-851): `kind` is "click", "type" or
// "scroll"; (x, y) the point in the page's CSS pixels from the web area's
// top left, already the task's cursor when the agent gave none; `w` and `h`
// the field's size for "type" (absent: the page's default); `dy` the
// scroll's direction for "scroll" (positive: the page scrolls down).
struct AgentEffectSpec {
  std::string kind;
  double x = 0;
  double y = 0;
  std::optional<double> w;
  std::optional<double> h;
  std::optional<double> dy;
  bool operator==(const AgentEffectSpec&) const = default;
};

// One card of the group overview (Mac GroupOverviewView.swift
// :360-405): a member tab, its title ("" shows the url, :373) and the
// revision of its favicon (0: none yet, the page draws a globe, :405-416).
struct OverviewCard {
  int32_t tab = 0;
  std::string title;
  std::string url;
  uint32_t favicon = 0;
  // The revision of the page's picture (served as
  // thumbnail/<tab>/<picture>.png), 0 = none: the placeholder.
  uint32_t picture = 0;
  // The id of the split view this card is a pane of when the split is one
  // item of the overview: the neighbouring cards of that id are drawn
  // as one. "" for a tab item.
  std::string split;
  bool operator==(const OverviewCard&) const = default;
};

// The group overview over the content area (Mac
// GroupOverviewView.swift:260-357): the header's colour dot and title (the
// sidebar header's text, :85-112) and one card per member in strip order; the
// panes of a split that is one item share OverviewCard::split.
// `color` is a tab group colour name (grey, blue, ...). `group` is the group's
// id and `name` its own title ("" while it has none): what the header's editor
// starts with (:623-626).
struct GroupOverviewSpec {
  std::string group;
  std::string name;
  std::string title;
  std::string color;
  std::vector<OverviewCard> cards;
  bool operator==(const GroupOverviewSpec&) const = default;
};

struct NoticeSpec {
  std::string text;
  // 0: stays until dismissed.
  int timeout_ms = 0;
  // The label of a bordered button; "": none. A press ends the notice and
  // answers its callback with OverlayResult::Kind::kButton and
  // kNoticeActionId (Mac OverlayToastView.swift:60-63, :222-225).
  // The initializer keeps {text, timeout_ms} complete (as bookmark_store.h).
  std::string action{};  // NOLINT(readability-redundant-member-init)
};

inline constexpr char kNoticeActionId[] = "action";

enum class DismissReason {
  kOutsideClick,   // a menu: the click outside it (consumed); the input
                   // panel: a press outside its box (the page gets it too)
  kResize,         // a menu: the Phi window was resized
  kEscape,         // a menu or a dialog
  kDeactivated,    // the Phi window lost the activation (a menu)
  kSpaceSwitch,    // the Phi window switched Space (a menu)
  kKey,            // a shortcut ran while a menu or input panel was open
  kWindowClosing,  // the Phi window is closing
  kReplaced,       // another menu, dialog or input panel took its place
  kPageReloaded,   // the overlay page reloaded
  kTimeout,        // a notice ran out of time
  kCloseButton,    // a notice's dismiss button
  kClosed,         // the caller closed it (a notice, a dialog, an input
                   // panel)
  kTabChanged,     // the focused tab changed (an input panel)
};

// Tab search: the panel over the Phi window, placed by the
// page (Mac's centred presentation). `entries_json` is the open and recently
// closed tabs as TabSearchEntriesJson (tab_search_ui.h) gives them; `hint` the
// command's key shown while the input is empty. `anchor`: the box of
// the button the panel hangs under (Mac's attached presentation,
// SearchTabsContainerViewController.swift:298-326); none: centred.
struct TabSearchSpec {
  std::string hint;
  std::string entries_json;
  std::optional<OverlayRect> anchor;
};

// What a caller gets, exactly once per item.
struct OverlayResult {
  enum class Kind {
    kChosen,     // a menu item: `id`
    kButton,     // a dialog button: `id`, and `text` when it has a field,
                 // `checked` when it has a checkbox; an input panel: id
                 // "submit" and its `text`
    kDismissed,  // `reason`
  };
  Kind kind = Kind::kDismissed;
  std::string id;
  std::string text;
  // A dialog's checkbox was on when the button was pressed.
  bool checked = false;
  DismissReason reason = DismissReason::kEscape;
  // An input panel's submit that picked a suggestion row (-1: none, the
  // text is submitted); `switch_tab` asks to switch to the tab that has the
  // row's page open.
  int line = -1;
  bool switch_tab = false;
  // An input panel's submit with an engine chip: the engine's keyword (the
  // search terms are `text`); with `site` the picked row names the engine and
  // its site is wanted.
  std::string keyword;
  bool site = false;
  // The editor's Save: every pane's text, in the order of its spec.
  std::vector<EditorPaneText> panes;
  // The editor's Save with a folder choice: the chosen entry's id.
  std::string folder;
  // Save from the new folder's page: the folder's name; "" for none.
  std::string new_folder;
};

using OverlayCallback = std::function<void(const OverlayResult&)>;

}  // namespace phi_client

#endif  // CLIENT_OVERLAY_CONTENT_H_
