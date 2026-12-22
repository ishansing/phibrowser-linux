// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SHELL_JSON_H_
#define CLIENT_SHELL_JSON_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_tabs.h"
#include "client/extension_list.h"
#include "client/footer_buttons.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/peek.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/tab_state.h"

namespace phi_client {

// The messages the shell page and the client exchange are JSON strings the
// framework passes on unread (protocol/README.md describes them; the page's
// side is ui/src/bridge/protocol.ts). This is the least parsing the client
// needs for them; it is not a general JSON library.

// The protocol version every message carries as "v". A message of another
// version is not read.
inline constexpr int32_t kProtocolVersion = 1;

// The sidebar width limits, in DIPs. Mac: MainSplitViewController.swift:9-10.
inline constexpr int32_t kMinSidebarWidth = 193;
inline constexpr int32_t kMaxSidebarWidth = 500;
// Mac keeps the last width the user chose and has no fixed default
// (AccountUserDefaults.swift:391-399); this is the Linux start value: 240, as
// measured on Mac Canary.
inline constexpr int32_t kDefaultSidebarWidth = 240;

// `width` limited to [min_width, kMaxSidebarWidth]; `min_width` is
// kMinSidebarWidth unless window buttons are drawn in the head row.
int32_t ClampSidebarWidth(int32_t width, int32_t min_width = kMinSidebarWidth);

// The width a new Phi window starts with, from the stored one (0: none): below
// kMinSidebarWidth counts as not stored and gives the default, else clamped
// (Mac ShellSplitViewController.swift:489-492, ShellSplitGeometry.swift:30).
int32_t InitialSidebarWidth(int32_t stored);

// The head row's numbers (ui/src/app/shell.css; ui/src/app/shell-css.test.ts
// ties each to its rule). With window buttons drawn in the row, the sidebar's
// narrowest width is what the row needs:
// the sidebar's padding on both sides, the buttons, the gap of 10 after them
// (Mac SidebarHeaderView.swift:750-752: 9 and the row's gap of 1), the
// "..." button, a stretch of the row that moves the window, the row's other
// buttons with its gaps, and the row's end padding.
inline constexpr int32_t kSidebarPadding = 8;
inline constexpr int32_t kWindowButtonWidth = 32;
inline constexpr int32_t kWindowButtonsMargin = 9;
inline constexpr int32_t kHeadRowGap = 1;
inline constexpr int32_t kHeadRowButtonWidth = 24;
// Performance: "...", back, forward, reload.
inline constexpr int32_t kHeadRowButtonsPerformance = 4;
// Balanced: the sidebar toggle and Search Tabs; back, forward
// and reload are in the web header, "..." at its right end (Mac
// SidebarHeaderView.swift:1012-1034).
inline constexpr int32_t kHeadRowButtonsBalanced = 2;
// Linux's own: at the narrowest width at least this much of the row is
// empty, so that there is something to drag the window by.
inline constexpr int32_t kHeadRowDragStretch = 8;
inline constexpr int32_t kHeadRowEndPadding = 1;

// The narrowest sidebar width with `window_buttons` buttons drawn in the head
// row of a window in `mode`: kMinSidebarWidth when that is more than the row
// needs.
int32_t SidebarMinWidth(int32_t window_buttons, LayoutMode mode);

// What the page reports about its content area, in DIPs (CSS px).
struct ContentRect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 0;
  int32_t height = 0;
};

// The largest coordinate or size accepted: far beyond any screen, small
// enough that sums of two never overflow an int32_t.
inline constexpr int32_t kMaxContentRectValue = 100000;

// True, and `*rect` set, when `json` is one well-formed JSON object (RFC 8259
// syntax, nesting at most 32 deep) of version kProtocolVersion and type
// "content_rect" whose top-level members "x", "y", "width" and "height" are
// all present, each an integer written without fraction or exponent, in
// [0, kMaxContentRectValue]. Anything else (malformed, other version,
// missing, fractional, negative, oversized, not a number) is false and leaves
// `*rect` untouched.
bool ParseContentRect(std::string_view json, ContentRect* rect);

// How much of the web content the shell page shows through, from the left, in
// DIPs, and how long the edge of it takes to get there.
struct ContentCover {
  int32_t left = 0;
  int32_t duration_ms = 0;
};

// As ParseContentRect, for type "content_cover" and its members "left" and
// "duration_ms".
bool ParseContentCover(std::string_view json, ContentCover* cover);

// As ParseContentRect, for type "set_sidebar_width" and its member "width"
// (an integer in [0, kMaxContentRectValue]; the caller clamps it).
bool ParseSetSidebarWidth(std::string_view json, int32_t* width);

// The colours of a Phi window's corner island (phi_linux_shell_api.h rule
// 51), each non-premultiplied 0xAARRGGBB.
struct IslandColors {
  uint32_t ground_argb = 0;
  uint32_t glyph_argb = 0;
  uint32_t hover_argb = 0;
};

// As ParseContentRect, for type "island_colors" (protocol/README.md): its
// members "ground", "glyph" and "hover" are each a string "#RRGGBBAA" (8 hex
// digits, either case), read as ARGB.
bool ParseIslandColors(std::string_view json, IslandColors* colors);

// As ParseContentRect, for type "split_style" (protocol/README.md, split
// view): its members "focus", "background", "divider" and "border" are
// each a string "#RRGGBBAA", read as ARGB into SetSplitViewStyle's
// focus_argb, background_argb, divider_ground_argb and border_argb;
// top_inset is 0.
bool ParseSplitStyle(std::string_view json,
                     phi_framework::SplitViewStyle* style);

// Whether two split styles are the same in every field.
bool SameSplitViewStyle(const phi_framework::SplitViewStyle& a,
                        const phi_framework::SplitViewStyle& b);

// What the page asks the client to do with tabs and navigation
// (protocol/README.md, "Page -> client actions").
enum class PageActionKind {
  kTabSelect,       // id
  kTabClose,        // id
  kTabDoubleClick,  // id, ctrl, shift, alt, meta: a double click on a tab row
  kTabNew,          //
  kTabSetMuted,     // id, muted (the wanted state)
  kTabReopen,       //
  kNavBack,         //
  kNavForward,      //
  kNavReload,       //
  kNavStop,         //
  kNavigate,        // text
  kAddressPanel,    // text, x, y, width: the address bar wants its panel
  kFocusContent,    // the address field was left
  kReaderToggle,    // the address bar's Reader View button
  kSpaceSelect,     // space_id
  kSpaceCreate,     // name, icon, theme, color, profile
  kTabMenu,         // id, x, y: a right click on a tab row
  kGroupMenu,       // guid (the group's id), x, y: a right click on a tab
                    // group's header
  kGroupCollapse,   // guid, collapsed (the wanted state): a press on the
                    // header's chevron or title
  kGroupClose,      // guid: the header's close button
  kGroupOverview,   // guid: a press on the header but the chevron and the
                    // close button
  kAreaMenu,        // x, y: a right click on the empty tab area
  kSpaceOverflow,   // x, y: the Space strip's "..." button
  kAppMenu,         // x, y: the navigation row's "..." app menu button
  kSiteMenu,        // x, y, width, height: the Balanced address bar's site
                    // menu button's box
  kDownloads,       // x, y, width, height: the "..." button's box, and
                    // view_width, view_height: the client area's size
                    // (the answer to open_downloads; downloads-ui 06);
                    // footer: the box is the sidebar footer's downloads
                    // button's
  kMorePress,       // a press of any button reached the "..." button;
                    // left: it was the left button
  kIconPicker,      // space_id, x, y, width, height, view_width,
                    // view_height: the current Space item's box, its Space
                    // and the client area's size (the answer to
                    // open_icon_picker)
  kThemePicker,     // space_id, x, y, width, height, view_width,
                    // view_height: the current Space item's box (the answer
                    // to open_theme_picker)
  kSpaceCard,       // name, profile, index, accent, dark, x, y: the Space
                    // strip's hover card to show (SpaceCardSpec)
  kSpaceCardHide,   // the strip's hover card is to go
  kPinClick,        // guid: a press on a pinned cell
  kPinReturn,       // guid: a double click, back to the saved URL
  kPinClose,        // guid: a middle press, its open tabs close
  kPinMenu,         // guid, x, y: a right click on a pinned cell
  kPinIconPicker,   // guid, x, y, width, height, view_width, view_height:
                    // the pinned cell's box and the client area's size (the
                    // answer to open_pin_icon_picker)
  kPinMove,         // guid, before_guid: a cell dragged to another place in
                    // the grid
  kBmClick,         // guid: a press on a bookmark or folder row
  kBmRootToggle,    //       a press on the section's header
  kBmMenu,          // guid, x, y: a right click on a bookmark row
  kBmRename,        // guid, text: the end of an inline rename
  kBmEditEnd,       //       the inline rename's field ended, any way
  kGroupOverviewClose,  // Escape in the page while an overview shows
  kWindowMinimize,      //       the page's minimize button
  kWindowMaximize,      //       the page's maximize button
  kWindowRestore,       //       the page's restore button
  kWindowClose,         //       the page's close button
  // The New Space form's Profile row (multi-profile 04).
  kSpaceProfileMenu,    // x, y: the row's pill was pressed
  kSpaceProfileCreate,  // text: Create in its New Profile dialog
  // The head row's Search Tabs button (Balanced).
  kSearchTabs,       // x, y, width, height: it was clicked; its box
  kSearchTabsPress,  // as kMorePress, and x, y, width, height: its box
  // The sidebar toggle of the head row or the web header: no member.
  kToggleSidebar,
  // The address row's extensions menu button (extensions-ui 04).
  kExtensionsMenu,   // x, y, width, height, view_width, view_height: as
                     // kDownloads, for the extensions popup
  kExtensionsPress,  // as kMorePress, for that button
  // A pinned extension's icon (extensions-ui 06).
  kExtensionAction,   // extension, x, y, width, height, menu_x, menu_y: a
                      // left click; the icon's box, and the point of its
                      // context menu for a disabled action
  kExtensionContext,  // extension, x, y: a right press; the menu's point
  kExtensionsButton,  // x, y, width, height: the extensions menu button's
                      // box
  // An agent's notification card.
  kNotificationAccept,    // guid (the card's id): its main button
  kNotificationReject,    // guid: its close box
  kNotificationPrevious,  // its pager's previous button
  kNotificationNext,      // its pager's next button
  kNotificationHide,      // the card head's hide button
  kNotificationShow,      // the bulb at the sidebar's bottom
  kNotificationMenu,      // x, y: the card head's menu button (Pop up / Mute)
  // The sidebar footer's downloads button.
  kDownloadsButton,       // as kDownloads: its click, with its box
  kDownloadsButtonPress,  // as kMorePress, for that button
  // The sidebar footer's profile button.
  kProfileMenu,  // x, y, width, height: its click, with its box
  // The sidebar footer's feedback button.
  kFeedbackButton,
  // id: a split segment's close button pressed with Alt held.
  kTabRemoveFromSplit,
  // id, before: a tab row dragged to another place in the list.
  kTabMove,
};

struct PageAction {
  PageActionKind kind = PageActionKind::kTabNew;
  int32_t id = 0;      // kTabSelect, kTabClose, kTabSetMuted, kTabMove.
  bool muted = false;  // kTabSetMuted.
  // kTabMove: the tab `id` is to stand before, 0 for after the last tab of
  // the list.
  int32_t before = 0;
  // kPinMove: the record whose cell `guid`'s is to stand before, "" for after
  // the last cell.
  std::string before_guid;
  // kTabDoubleClick: the modifier keys held (all four are always sent).
  bool ctrl = false;
  bool shift = false;
  bool alt = false;
  bool meta = false;
  std::string text;      // kNavigate, kBmRename, unescaped.
  std::string space_id;  // kSpaceSelect, unescaped, not empty.
  // kSpaceCreate, unescaped; `name` may be empty (the client then names the
  // Space), the others are not checked here.
  std::string name;
  std::string icon;
  std::string theme;
  std::string color;
  std::string profile;     // kSpaceCreate: the chosen profile's id.
  std::string guid;        // kPin*, kBm*, kGroup*: the record, not empty (not
                           // kBmRootToggle).
  bool collapsed = false;  // kGroupCollapse: the wanted state.
  // kTabMenu, kAreaMenu, kSpaceOverflow: where, in the Phi window's client
  // area (DIPs).
  int32_t x = 0;
  int32_t y = 0;
  // kAddressPanel: 0 means centred (x and y unused), else anchored.
  // kDownloads, kExtensionsMenu, kAppMenu, kSiteMenu, kProfileMenu: the
  // button's width.
  int32_t width = 0;
  // kDownloads, kExtensionsMenu, kAppMenu, kSiteMenu, kProfileMenu: the
  // button's height; the first two, the client area's size.
  int32_t height = 0;
  int32_t view_width = 0;
  int32_t view_height = 0;
  // kMorePress, kExtensionsPress, kDownloadsButtonPress: the left button's
  // (a click may follow).
  bool left = false;
  // kDownloads: the box is the sidebar footer's downloads button's, not the
  // "..." button's.
  bool footer = false;
  // kAppMenu: the button is at the Balanced web header's right end:
  // the menu ends at the button's right edge, not starts at its left.
  bool right = false;
  // kExtensionAction, kExtensionContext: the extension's id, not empty.
  std::string extension;
  // kExtensionAction: where the action's context menu opens when it is
  // disabled.
  int32_t menu_x = 0;
  int32_t menu_y = 0;
  // kSpaceCard (also `name`, `profile`, `x`, `y`): the Space's place in the
  // strip, the accent ("#rrggbb", checked) and the window's appearance.
  int32_t index = 0;
  std::string accent;
  bool dark = false;
};

// The members a type needs are "id" (an integer in [0, INT32_MAX], written
// without sign, fraction or exponent), "muted" (true or false) and "text" (a
// string). True, and `*action` set, when `json` is one well-formed object of
// version kProtocolVersion whose "type" names an action and whose members that
// type needs are all present and of the right kind. Anything else (malformed,
// other version, unknown type, a needed member missing or of the wrong kind)
// is false and leaves `*action` untouched. Members the type does not need are
// only syntax-checked; when a member repeats, the last one decides.
bool ParsePageAction(std::string_view json, PageAction* action);

// The array of the "extensions" slice's items (protocol/README.md), which the
// extensions popup is given too.
std::string ExtensionItemsJson(const std::vector<ExtensionItem>& items);

// What the overlay page tells the client (protocol/README.md, "Overlay").
struct OverlayPageMessage {
  enum class Type {
    kChoose,   // name = the menu item's id
    kButton,   // name = the dialog button's id, text if has_text
    kDismiss,  // name = "outside", "page", "escape" or "resize" (not checked
               // here)
    kNoticeClosed,  // name = "timeout", "button" or "action" (unchecked)
    // The input panel's address-bar query: kOmniboxQuery has `text`
    // and `prevent_inline`, kOmniboxStop nothing, kOmniboxDelete a `line`.
    kOmniboxQuery,
    kOmniboxStop,
    kOmniboxDelete,
    // The input panel's box is this high now: `height`.
    kInputSize,
    // The downloads popup asks for a row's action: `download` is the
    // row's id, `name` the action.
    kDownloadAction,
    // A downloads toast's time ran out (downloads-ui 02): `download` is its
    // download's id, `name` the reason ("timeout"; not checked here).
    kToastClosed,
    // The extensions popup's pin toggle (extensions-ui 04): `name` is the
    // extension's id, `pinned` the wanted state.
    kExtensionPin,
    // A cell of the extensions popup (extensions-ui 06): `name` is the
    // extension's id, (`x`, `y`) the pointer in the client area; a left
    // click and a right press.
    kExtensionAction,
    kExtensionContext,
    // The Settings row of the popup's Website section:
    // (`x`, `y`) is where its menu opens, in the client area.
    kSiteSettings,
    // The certificate row of that section: a press.
    kSiteCertificate,
    // The content blocking row of that section: a press.
    kSiteContentBlocking,
    // The page has drawn a picture without the Space card `id` (it was told
    // to close it).
    kSpaceCardGone,
    // The agent pill's box in the client area: `x`, `y`,
    // `width`, `height` (both > 0).
    kPillBox,
    // A card of the group overview: `name` is the action
    // ("select" or "close"; not checked here), `tab` the card's tab.
    kOverviewCard,
    // The overview header's editor: `name` is "draft" (what the field
    // holds now) or "commit" (Enter, or the editor closed; not checked
    // here), `text` the title.
    kOverviewTitle,
    // A colour of that editor: `name` is the colour's name (not checked
    // here).
    kOverviewColor,
    // The feedback form: `name` is the action ("draft", "send",
    // "privacy", "terms"; not checked here), `text` the description and
    // `url` the URL row.
    kFeedback,
    // A row of tab search asks to close its tab: `name` is
    // the row's item, as `choose` names it.
    kTabSearchClose,
  };
  Type type = Type::kDismiss;
  int32_t id = 0;
  std::string name;
  bool has_text = false;
  std::string text;
  // kButton: a dialog's checkbox was on ("checked": true).
  bool checked = false;
  // kInputSize: the height of the panel's box in DIPs (> 0).
  int32_t height = 0;
  // kOmniboxQuery: the user has just deleted text (no inline completion).
  bool prevent_inline = false;
  // A suggestion row: kOmniboxDelete's, or the one a "submit" button opens
  // (-1: none, the text is submitted).
  int32_t line = -1;
  // A "submit" on a row whose page is open in a tab: switch to that tab.
  bool switch_tab = false;
  // A "submit" with an engine chip (`keyword`, the search terms in `text`), or
  // with `site` a picked engine row: open the engine's site.
  std::string keyword;
  bool site = false;
  // kOverviewCard: the card's tab id.
  int32_t tab = 0;
  // kDownloadAction, kToastClosed: the download's id.
  uint32_t download = 0;
  // kExtensionPin: the wanted state.
  bool pinned = false;
  // kExtensionAction, kExtensionContext: the pointer in the client area;
  // kPillBox: the box's top left.
  int32_t x = 0;
  int32_t y = 0;
  // kPillBox: the box's width (`height` is its height).
  int32_t width = 0;
  // kFeedback: the URL row; the attachment a row's button is about and a
  // pasted image's PNG in base64.
  std::string url;
  std::string attachment;
  std::string data;
  // kButton: the editor's "panes", an array of objects each with the
  // strings "name" and "url"; `has_panes` only when
  // every element is such an object.
  bool has_panes = false;
  std::vector<EditorPaneText> panes;
  // kButton: the editor's "folder" string, "" allowed;
  // `has_folder` only when it is a string.
  bool has_folder = false;
  std::string folder;
  // kButton: the new folder page's "new_folder" string.
  bool has_new_folder = false;
  std::string new_folder;
};

// As ParsePageAction, for the overlay page's types. Each needs "id" (an
// integer as for a tab id) and its string member ("item", "button" or
// "reason"); "text" (a string) is optional. Anything else is false and leaves
// `*message` untouched.
bool ParseOverlayPageMessage(std::string_view json,
                             OverlayPageMessage* message);

// What the onboarding page tells the client (protocol/README.md,
// "Onboarding"). Each message is a version-1 object; its "type" and members:
//   onb_sign_in, onb_cancel_sign_in, onb_back,
//   onb_guest_view, onb_close:                  none
//   onb_finish:                                 share_metrics (true or false)
//   onb_guest:                                  share_metrics and consent
//                                               (both true or false)
//   onb_name, onb_link, onb_layout:             text (a string; for onb_layout
//                                               the layout's name)
//   onb_login_area:                             x, y, width, height (the
//                                               area the embedded sign-in is
//                                               placed over, DIPs)
// Anything else (malformed, other version, unknown type, a member missing or
// of the wrong kind) is false and leaves `*message` untouched.
struct OnboardingMessage {
  enum class Type {
    kSignIn,
    kCancelSignIn,
    kGuestView,
    kGuest,
    kName,
    kLayout,
    kFinish,
    kBack,
    kLink,
    kLoginArea,
    // The page's close button: the user's close of rule 10.
    kClose,
  };
  Type type = Type::kBack;
  bool share_metrics = false;
  bool consent = false;  // onb_guest: the legal box was ticked.
  std::string text;
  ContentRect rect;
};
bool ParseOnboardingMessage(std::string_view json, OnboardingMessage* message);

// What the client tells the onboarding page: the page to show and the little
// state the pages read (ui/src/onboarding/host.ts OnboardingState).
struct OnboardingView {
  std::string page;  // "login", "guestPrivacy", "signingIn", "setName",
                     // "layout" or "nextSteps".
  bool sign_in_failed = false;
  // The waiting state has shown for 90 s: the
  // page offers the way back over the sign-in area, which stays (Mac
  // LoginViewController.swift:589-597).
  bool sign_in_timed_out = false;
  std::string prefilled_name;
  // "idle", "saving" or "failed"; the page drops a state with another.
  std::string name_status = "idle";
  bool metrics_default = true;
  bool busy = false;
  // The keyring refused to keep the sign-in: the page says the
  // user will have to sign in again at the next start.
  bool token_save_failed = false;
  // A sign-out could neither remove the saved sign-in nor overwrite it: it
  // may come back at the next start (its own message, not the one above).
  bool session_may_return = false;
  // The login page offers "Continue as guest": not to a guest who opened it
  // to sign in (Mac LoginViewController.swift:26-30).
  bool guest_offered = true;
  // Where the page draws the window's one close button: "leading"
  // or "trailing" (the side of the desktop's layout that has close; trailing
  // when the layout names none), or "none" with the system's frame.
  std::string close_button = "trailing";
};
std::string MakeOnboardingState(const OnboardingView& view);

// What the settings page tells the client (protocol/README.md, "Settings
// window"). Each message is a version-1 object; its "type":
//   set_sign_out:  the user confirmed "Sign out" (the page asked first)
//   set_close:     Escape in the page: close the window
//   set_new_tab:   text "ntp" or "omnibox": the new-tab behaviour chosen
//   set_new_tabs_at_top: text "on" ("At the top") or "off" ("At the
//                  bottom"): "Open new tabs"
//   set_layout_mode: text "performance" or "balanced": a "Layout mode" card
//   set_engine:    profile_id (not empty) and text, the keyword of the
//                  search engine chosen for that profile
//   set_open:      profile_id (not empty) and text, the Chromium settings
//                  page of that profile asked for ("privacy",
//                  "notifications", "clearBrowserData")
//   set_open_settings: no fields: "Additional browser settings" of the
//                  Advanced pane, Chromium's settings root in a tab of the
//                  window used last
//   set_default_browser: no fields: the default-browser card's "Set as
//                  default"
//   set_default_browser_check: no fields: the page shows the card again
//                  (the Account pane shown, the window active again): read
//                  the state again
//   set_folder:    profile_id (not empty), the profile whose Download
//                  Location row was pressed (no text)
//   set_profile_show: profile_id (not empty), the profile whose settings
//                  the page shows now (no text)
//   set_profile_hide: profile_id (not empty), the profile whose settings
//                  card the page took down (no text)
//   set_profile_create: text, the name typed in the create dialog (as typed:
//                  the client trims and checks it)
//   set_profile_rename: profile_id (not empty) and text, the name typed in
//                  the row (as typed)
//   set_profile_delete: profile_id (not empty), the profile whose deletion
//                  the user confirmed (no text)
//   set_space_icon: space_id (not empty) and text, the stored icon value
//                  pressed in the Spaces pane
//   set_space_theme: space_id (not empty) and text, a built-in theme's id
//   set_space_rename: space_id (not empty) and text, the name typed in the
//                  Space's row; as typed
//   set_space_delete: space_id (not empty), the Space whose deletion the user
//                  confirmed in the Spaces pane (no text)
//   set_space_profile: space_id and profile_id (neither empty), the profile
//                  the user confirmed for that Space in its row of the Spaces
//                  pane (no text)
//   set_developer_mode: text "on" or "off"
//   set_double_click_close: text "on" or "off" ("Double-click to close
//                  tabs")
//   set_group_tabs_from_links: text "on" or "off" ("Group tabs opened from
//                  links")
//   set_restore_last_session: text "on" or "off" ("Restore last
//                  session")
//   set_always_show_url_path: text "on" or "off"
//   set_open_tab_indicators, set_unloaded_tab_indicators: text "on" or "off"
//                  ("Show open tab indicators" and "Show unloaded tab
//                  indicators")
//   set_keep_pinned_tabs_loaded: text "on" or "off" ("Keep pinned tabs
//                  loaded")
//   set_auto_picture_in_picture: text "on" or "off" ("Auto
//                  picture-in-picture")
//   set_peek_view: text "on" or "off" ("Enable Peek View")
//   set_auto_peek_view: text "on" or "off" ("Automatically peek from pinned
//                  tabs and bookmarks")
//   set_auto_peek_same_site: text "on" or "off" ("Also peek links to the
//                  same site")
//   set_peek_panel_size: text "large", "medium" or "small" ("Peek panel
//                  size")
//   set_appearance: text "system", "light" or "dark" ("Color
//                  appearance")
//   set_agent_access: text "on" or "off"
//   set_unstyled_operating_page: text "on" or "off" ("Show operated pages
//                  exactly as rendered")
//   set_user_space_operations: text "on" or "off" ("Allow agents to operate
//                  your Spaces")
//   set_agent_profile: profile_id (not empty) and text "on" or "off": whether
//                  agents may use that profile
//   set_skill_install: text, the id of a skill target (skill_installer.h) or
//                  "all": an item of the "Add skill to..." menu
//   set_skill_answer: text "replace" or "cancel": the answer to the open
//                  "Replace the existing skill?" question
//   set_pin_scope: text "space", "profile" or "app" and space_id (not
//                  empty), the Space selected in the Spaces pane: the user
//                  confirmed a change of the pinned tab scope
//   set_archive_after: profile_id (not empty) and text, the minutes of the
//                  "Archive tabs after" choice of that profile's card:
//                  "0" (Off), "720", "1440", "4320",
//                  "10080" or "43200"
//   set_content_blocking_on, set_content_blocking_off: profile_id (not
//                  empty) and text "ads", "cookie_banners" or "trackers":
//                  that switch of the profile's content blocking
//   set_content_blocking_list_on, set_content_blocking_list_off,
//   set_content_blocking_download: profile_id (not empty) and text, the id of
//                  a filter list: its tick, or its download now
//   set_content_blocking_open_source: as set_content_blocking_download: that
//                  list's home page is opened
//   set_content_blocking_add: profile_id (not empty), text (the list's name),
//                  request (1 to 128 bytes) and exactly one of url and rules
//                  as a string that is not empty
//   set_content_blocking_remove: as set_content_blocking_download: that
//                  list is removed
//   set_sync_request_approve: request_id (1 to 128 bytes, the core's
//                  bound) and verification_code (1 to 64 bytes), the code
//                  the row showed
//   set_sync_request_deny: request_id, as set_sync_request_approve's
//   set_sync_start_over_approve: join_request_id (1 to 128 bytes) and
//                  verification_code (1 to 64 bytes), the request and the
//                  code the code step showed; kept in request_id and
//                  verification_code
//   set_sync_start_over_decline: join_request_id, as
//                  set_sync_start_over_approve's
//   set_sync_start_over_answer_seen, set_sync_open_account_page: nothing
//   set_sync_setup_confirm: code, the recovery code typed back (a string of
//                  1 to 4096 bytes, as typed). Every copy the parser made is
//                  wiped.
//   set_sync_setup_join: code, the recovery code typed on the join page,
//                  as set_sync_setup_confirm's.
//   set_sync_setup_choose_profile: profile (not empty) and either
//                  account_profile (not empty) or register_new: true.
//   set_sync_setup_choose_account_profile: account_profile (not empty) and
//                  choice "none", "create" or "adopt"; "adopt" with
//                  adopted_by (not empty).
//   set_sync_setup_choose_space: space (not empty) and either account_space
//                  (not empty) or add_as_new: true.
//   set_shortcut_recording: text "on" or "off": the Shortcuts pane records a
//                  key from now on, or no longer
//   set_shortcut:  command_id and key, {vk, ctrl, shift, alt} (an integer and
//                  three booleans) or null: the command has no key
//   set_shortcut_reset: command_id: the command has its default keys again
// The text's value is checked by the window, not here. Anything else
// (malformed, other version, unknown type, a text missing or not a string)
// is false and leaves `*message` untouched.
struct SettingsMessage {
  enum class Type {
    kSignOut,
    kClose,
    kNewTab,
    kNewTabsAtTop,
    kLayoutMode,
    kEngine,
    kOpenPage,
    kOpenSettings,
    kSetDefaultBrowser,
    kCheckDefaultBrowser,
    kChooseFolder,
    kCreateProfile,
    kRenameProfile,
    kDeleteProfile,
    kRenameSpace,
    kDeleteSpace,
    kSpaceProfile,
    kShowProfile,
    kHideProfile,
    kDeveloperMode,
    kDoubleClickClose,
    kGroupTabsFromLinks,
    kRestoreLastSession,
    kAlwaysShowUrlPath,
    kOpenTabIndicators,
    kUnloadedTabIndicators,
    kKeepPinnedTabsLoaded,
    kAutoPictureInPicture,
    kPeekView,
    kAutoPeekView,
    kAutoPeekSameSite,
    kPeekPanelSize,
    kAppearance,
    kAgentAccess,
    kUnstyledOperatingPage,
    kUserSpaceOperations,
    kAgentProfile,
    kSkillInstall,
    kSkillAnswer,
    kSpaceIcon,
    kSpaceTheme,
    kCreateSpace,
    kPinScope,
    kArchiveAfter,
    kContentBlockingOn,
    kContentBlockingOff,
    kContentBlockingListOn,
    kContentBlockingListOff,
    kContentBlockingDownload,
    kContentBlockingOpenSource,
    kContentBlockingAdd,
    kContentBlockingRemove,
    // The Sync pane: mounted (and the window's
    // focus while it is), unmounted, and its buttons.
    kSyncPaneShow,
    kSyncPaneHide,
    kSyncNow,
    kSyncSetUp,
    kSyncSignIn,
    kSyncKeyRetry,
    // The cleanup's confirmed buttons and "Try again".
    kSyncRemoveThisDevice,
    kSyncReset,
    kSyncSetUpAgain,
    kSyncCleanupRetry,
    // The decision on another device's request to join:
    // request_id, and verification_code
    // with kSyncRequestApprove.
    kSyncRequestApprove,
    kSyncRequestDeny,
    // The answer to another device's request to start sync over:
    // the join row's id in request_id, and
    // verification_code with kSyncStartOverApprove; "Open Account Page".
    kSyncStartOverApprove,
    kSyncStartOverDecline,
    kSyncStartOverAnswerSeen,
    kSyncOpenAccountPage,
    // The setup of sync: the layer's
    // buttons; kSyncSetupConfirm carries `code`.
    kSyncSetupBegin,
    kSyncSetupCodeSaved,
    kSyncSetupShowAgain,
    kSyncSetupConfirm,
    kSyncSetupRetry,
    kSyncSetupCancel,
    kSyncSetupDone,
    // The pairing pages: a row's menu
    // (kSyncSetupChooseProfile: profile_id with account_profile or as_new;
    // kSyncSetupChooseAccountProfile: account_profile, `text` "none",
    // "create" or "adopt" with adopted_by; kSyncSetupChooseSpace: space_id
    // with account_space or as_new), Continue, Back, Finish.
    kSyncSetupChooseProfile,
    kSyncSetupChooseAccountProfile,
    kSyncSetupChooseSpace,
    kSyncSetupPairingContinue,
    kSyncSetupPairingBack,
    kSyncSetupFinish,
    // "Use your account's data", no
    // members.
    kSyncSetupMerge,
    kSyncSetupUseAccount,
    kSyncSetupBackToMethod,
    kSyncSetupReplace,
    kSyncSetupReplaceRetry,
    // The join of this device;
    // kSyncSetupJoin carries `code`.
    kSyncSetupRequestApproval,
    kSyncSetupChooseCode,
    kSyncSetupUseCode,
    kSyncSetupJoin,
    // Starting sync over.
    kSyncSetupStartOver,
    kSyncSetupStartOverBack,
    kSyncSetupStartOverAgain,
    kSyncSetupStartOverContinue,
    kSyncSetupStartOverSignInCancel,
    kSyncSetupStartOverCancelRequest,
    kSyncSetupStartOverFinish,
    // The Shortcuts pane.
    kShortcutRecording,
    kSetShortcut,
    kResetShortcut,
  };
  Type type = Type::kClose;
  std::string text;
  // kEngine, kOpenPage, kChooseFolder, kRenameProfile, kDeleteProfile,
  // kShowProfile, kHideProfile, kAgentProfile, kSpaceProfile, kArchiveAfter,
  // kContentBlocking*.
  std::string profile_id;
  // kSpaceIcon, kSpaceTheme, kRenameSpace, kDeleteSpace, kSpaceProfile,
  // kPinScope.
  std::string space_id;
  // kCreateSpace (with `text`, the name, and `profile_id`): the look as the
  // page sends it, and the page's token that names the answer.
  std::string icon;
  std::string theme;
  std::string color;
  std::string request;
  // kContentBlockingAdd (with `text`, the name, `profile_id` and `request`,
  // the page's token): the list's address or its rules as typed, which may be
  // long; the other is "".
  std::string url;
  std::string rules;
  // kSyncSetupConfirm: a secret; the receiver wipes it (WipeSecret).
  std::string code;
  // kSyncRequestApprove, kSyncRequestDeny: the request's id; with
  // kSyncRequestApprove the code its row showed (no secret). The same for
  // kSyncStartOverApprove, kSyncStartOverDecline (the join row's id).
  std::string request_id;
  std::string verification_code;
  // The pairing intents: the target of a row, the adopter of
  // an account Profile, and "register_new" / "add_as_new".
  std::string account_profile;
  std::string account_space;
  std::string adopted_by;
  bool as_new = false;
  // kSetShortcut, kResetShortcut; and kSetShortcut's key as it came (its
  // range is not checked here), nullopt for null.
  int command_id = 0;
  std::optional<phi_framework::PhiShellChord> shortcut_key;
};
bool ParseSettingsMessage(std::string_view json, SettingsMessage* message);

// Overwrites |text| and empties it: a secret's copy the client made (the
// recovery code of a sync setup).
// Best effort: a copy that an earlier growth of the string left behind, and
// the copies inside base::Value and the framework's message path, are not
// reached.
void WipeSecret(std::string* text);

// What the client tells the settings page (ui/src/settings/host.ts
// SettingsState).
struct SettingsSearchEngine {
  std::string keyword;
  std::string name;
};
// A row of "Profiles agents can use".
struct SettingsAgentProfile {
  std::string id;
  std::string name;
  bool allowed = true;
};
// An item of the "Add skill to..." menu.
struct SettingsSkillTarget {
  std::string id;
  std::string name;
  std::string folder;  // As shown: "~/.claude/skills".
  bool installed = false;
  std::string image;  // SkillTarget::image; "" is left out.
};
// A stored Space for the Spaces pane: what the pane reads of
// it. Incognito and agent Spaces are never listed.
struct SettingsSpace {
  std::string id;
  std::string name;
  std::string icon;   // The stored value ("phi:phi-icon-<n>", "emoji:...").
  std::string theme;  // The id of its theme, "" when none is pinned.
  std::string profile_id;
  bool deletable = false;  // The strip's Delete rule: not the only stored one.
  // Its profile cannot change: the literal default Space id, as the client's
  // refusal decides (Mac SpacesSettingsView.swift:
  // 239-242).
  bool profile_locked = false;
};
// The open setup of sync, member "setup" of "sync".
struct SettingsSyncSetup {
  // Never "closed" (a closed setup is left out).
  SyncSetupSnapshot snapshot;
  // With page "recovery_code" only: the code as the core gave it.
  std::string recovery_code;

  bool operator==(const SettingsSyncSetup&) const = default;
};
// The cleanup's member "cleanup" of "sync": flags left out while false, the
// message left out while empty.
struct SettingsSyncCleanup {
  bool remove_and_reset = false;
  bool set_up_again = false;
  bool pending = false;
  bool running = false;
  std::string message;

  bool operator==(const SettingsSyncCleanup&) const = default;
};
// The Sync pane's member "sync" of the settings state
// (protocol/README.md "Settings window").
struct SettingsSync {
  // The open source's snapshot; without one: "not_started", and the devices
  // "unavailable" for a signed-in account, "loading" for the guest.
  SyncPaneSnapshot pane;
  // "hidden", "disabled", "enabled".
  std::string set_up = "hidden";
  // "checking", "usable", "unusable".
  std::string keyring = "checking";
  // The open setup; nullopt while none is open.
  std::optional<SettingsSyncSetup> setup;
  // The cleanup; nullopt without a source.
  std::optional<SettingsSyncCleanup> cleanup;

  bool operator==(const SettingsSync&) const = default;
};
// A filter list of the profile's content blocking.
struct SettingsContentBlockingList {
  std::string id;
  std::string category;
  std::string name;  // "" for a catalog list: the page names it by its id.
  bool custom = false;
  bool checked = false;
  bool available = false;  // On disk.
  bool downloading = false;
  std::string last_error;  // "" for none.
  std::string source_url;  // A custom list's address, "" for none.
  std::string homepage;    // A catalog list's home page, "" for none.
  std::string license;     // The catalog's licence text, "" for none.
  int64_t downloaded_bytes = 0;
  int64_t total_bytes = -1;   // -1: the server gave no size.
  int64_t fetched_at_ms = 0;  // ms since 1970; 0: never.
};
// Member "content_blocking_add": `request` is the page's token of the ask,
// `error` why it was not added (the framework's text or the client's, in
// English), "" when `ok`.
struct SettingsContentBlockingAdd {
  std::string request;
  bool ok = false;
  std::string error;
};
// Member "content_blocking": the three switches and the lists as the
// framework has them (phi_framework_api.h RequestContentBlockingSettings).
struct SettingsContentBlocking {
  bool block_ads = false;
  bool block_cookie_banners = false;
  bool block_trackers = false;
  std::string status;  // The framework's word.
  std::string status_detail;
  std::vector<SettingsContentBlockingList> lists;
};
// A key as the Shortcuts pane shows it: the Windows virtual key code, the
// modifiers held and the key's name as the Linux menus write it.
struct SettingsKeycap {
  int vk = 0;
  bool ctrl = false;
  bool shift = false;
  bool alt = false;
  std::string key;

  bool operator==(const SettingsKeycap&) const = default;
};
// A command's row in the Shortcuts pane: its Mac command id, its main key
// (none when it has no key), the other keys, whether the user changed it
// and, on a "Go to Space" row, the Space's name.
struct SettingsShortcutRow {
  int command_id = 0;
  std::optional<SettingsKeycap> key;
  std::vector<SettingsKeycap> aliases;
  bool overridden = false;
  std::string space_name;

  bool operator==(const SettingsShortcutRow&) const = default;
};
// A group of rows: Mac's group, by its lower-case name.
struct SettingsShortcutGroup {
  std::string id;
  std::vector<SettingsShortcutRow> rows;

  bool operator==(const SettingsShortcutGroup&) const = default;
};
struct SettingsView {
  bool signed_in = false;  // "account": "signedIn" or "guest"
  // "sign_in_supported": false, left out while the build can sign in.
  bool sign_in_supported = true;
  bool new_tab_omnibox = false;  // "new_tab": "omnibox" or "ntp"
  // "new_tabs_at_top": "Open new tabs" is "At the top" (left out while
  // false, Mac's default).
  bool new_tabs_at_top = false;
  // "layout_mode": "balanced", left out while Performance.
  LayoutMode layout_mode = LayoutMode::kPerformance;
  // "settings_profile": the profile whose settings `engines`, `engine` and
  // `download_dir` are.
  std::string settings_profile;
  // "settings_loading": that profile is not loaded yet, there is nothing of
  // it to show; left out unless true.
  bool settings_loading = false;
  // "engines": the profile's search engines; empty when the framework has
  // none to give (the page says "Unavailable").
  std::vector<SettingsSearchEngine> engines;
  std::string engine;  // "engine": the default's keyword, "" for none
  // "download_dir": the profile's download folder (absolute), "" for none.
  std::string download_dir;
  // "archive_after": the profile's "Archive tabs after" in minutes, 0 for
  // Off; left out while the archive store cannot be used.
  // "archive_error": true (left out otherwise) while it cannot be used
  // or the last choice of this profile was not saved (Mac
  // TabArchiveSettingsView.swift:44, :95-97).
  std::optional<int> archive_after;
  bool archive_error = false;
  // "content_blocking": the profile's; left out until it was read.
  std::optional<SettingsContentBlocking> content_blocking;
  // "shortcuts": the Shortcuts pane's groups and rows; left out while empty.
  std::vector<SettingsShortcutGroup> shortcuts;
  // "shortcut_key": a chord the window's shell took while the page records a
  // key; left out otherwise (only one state carries it).
  std::optional<phi_framework::PhiShellChord> shortcut_key;
  // "shortcut_save_failed": the shortcut change just asked for was not
  // written; left out unless true (only one state says so).
  bool shortcut_save_failed = false;
  // "content_blocking_add": the answer to the last custom list the page asked
  // to add; left out before the first.
  std::optional<SettingsContentBlockingAdd> content_blocking_add;
  // "profiles": every profile the framework lists, with the number of Spaces
  // bound to it and the default's flag; the page shows them as they are.
  std::vector<ProfileEntry> profiles;
  // "created": the id of the profile that has just been made for the user,
  // which the page selects; left out when empty (only one state names it).
  std::string created;
  // "space_create": the answer to the last new Space the page asked for,
  // {"request": the page's token, "ok"}; it stays in every state after it
  // until the next ask replaces it; left out while `space_create_request` is
  // empty.
  std::string space_create_request;
  bool space_create_ok = false;
  // "rename_failed": the framework did not take the rename just asked for;
  // left out unless true (only one state says so).
  bool rename_failed = false;
  // "delete_failed": why the deletion just asked for did not happen,
  // "in_use" (a Space uses the profile) or "unknown"; left out when kNone
  // (only one state says so).
  enum class DeleteFailure { kNone, kInUse, kUnknown };
  DeleteFailure delete_failed = DeleteFailure::kNone;
  // "developer_mode" and "agent_access": the two switches, left out when off.
  bool developer_mode = false;
  // "double_click_close": "Double-click to close tabs", left out when off.
  bool double_click_close = false;
  // "group_tabs_from_links": "Group tabs opened from links", left out when
  // off.
  bool group_tabs_from_links = false;
  // "restore_last_session": "Restore last session", default on, so
  // sent as false only while off.
  bool restore_last_session = true;
  // "open_tab_indicators" (default off, left out while off) and
  // "unloaded_tab_indicators" (default on, left out while on).
  bool open_tab_indicators = false;
  bool unloaded_tab_indicators = true;
  // "always_show_url_path", left out while off.
  bool always_show_url_path = false;
  // "peek_view": "Enable Peek View" (default on, left out while on).
  // "peek_panel_size": "medium" or "small", left out while Large.
  bool peek_view = true;
  PeekSize peek_panel_size = PeekSize::kLarge;
  // "auto_peek_view": "Automatically peek from pinned tabs and bookmarks"
  // (default on, left out while on). "auto_peek_same_site": "Also peek links
  // to the same site" (default off, left out while off).
  bool auto_peek_view = true;
  bool auto_peek_same_site = false;
  // "keep_pinned_tabs_loaded": "Keep pinned tabs loaded" (default on, left out
  // while on).
  bool keep_pinned_tabs_loaded = true;
  // "auto_picture_in_picture": "Auto picture-in-picture" (default on, left out
  // while on).
  bool auto_picture_in_picture = true;
  // "appearance": "light" (1) or "dark" (2), left out at System (0).
  int appearance = 0;
  bool agent_access = false;
  // "unstyled_operating_page": "Show operated pages exactly as rendered",
  // left out when off.
  bool unstyled_operating_page = false;
  // "user_space_operations": "Allow agents to operate your Spaces",
  // left out when off.
  bool user_space_operations = false;
  // "default_browser": the default-browser card, "default",
  // "not_default" or "cannot_set"; left out while empty (not read yet).
  std::string default_browser;
  // "spaces": the stored Spaces in the strip's order, always sent; and
  // "default_space": the id of the Space holding the default role ("" when
  // there is none).
  std::vector<SettingsSpace> spaces;
  std::string default_space;
  // "pin_scope": the store's pinned tab scope, "space", "profile" or "app";
  // always sent.
  std::string pin_scope = "profile";
  // "pin_scope_result": what came of the change just asked for, "changed",
  // "unchanged", "unavailable", "failed" or "blocked" (the core held it
  // back; nothing changed); left out when empty (only one state says so).
  std::string pin_scope_result;
  // "agent_profiles": every profile of `profiles` with whether agents may
  // use it; always sent.
  std::vector<SettingsAgentProfile> agent_profiles;
  // "skill_targets": every agent the skill can be linked into, in Mac's
  // order, ticked when installed; always sent.
  std::vector<SettingsSkillTarget> skill_targets;
  // "skill_question": the path of what is in the way while the client waits
  // for "Replace" or "Cancel"; left out when no question is open.
  std::string skill_question;
  // "skill_notice": the result of the install that has just ended, either
  // {"installed": [names]} or {"failed": [lines]}; left out when both are
  // empty (only one state carries it). `skill_installed` wins when both are
  // set.
  std::vector<std::string> skill_installed;
  std::vector<std::string> skill_failed;
  // "sync": the Sync pane; left out while sync
  // is not offered in this process, and the page then shows
  // no Sync pane.
  std::optional<SettingsSync> sync;
};
std::string MakeSettingsState(const SettingsView& view);

// What the About page tells the client (protocol/README.md, "About window").
// Each message is a version-1 object; its "type":
//   about_close:  Escape in the page: close the window
//   about_open:   text, the link asked for ("chromium", "source", "credits")
// The text's value is checked by the window, not here. Anything else is
// false and leaves `*message` untouched.
struct AboutMessage {
  enum class Type {
    kClose,
    kOpenLink,
  };
  Type type = Type::kClose;
  std::string text;
};
bool ParseAboutMessage(std::string_view json, AboutMessage* message);

// What the Peek backdrop page tells the client (protocol/README.md, "Peek
// backdrop"). Each message is a version-1 object with no
// other member; its "type":
//   peek_outside:     a press beside the card (Mac PeekPanelController.
//                     swift:1350-1444): close the Peek
//   peek_close:       the strip's close button
//   peek_open_tab:    the strip's Open as Tab
//   peek_open_split:  the strip's Open as Split View
//   peek_focus_card:  a press that does not act gave the backdrop page the
//                     keyboard: the card's page is to have it back
// Anything else is false and leaves `*message` untouched.
struct PeekPageMessage {
  enum class Type {
    kOutside,
    kClose,
    kOpenAsTab,
    kOpenAsSplit,
    kFocusCard,
  };
  Type type = Type::kOutside;
  // Not used by any type (the table parser's shape).
  std::string text;
};
bool ParsePeekPageMessage(std::string_view json, PeekPageMessage* message);

// What the client tells the Peek backdrop page: where the card and the
// control strip are, in the backdrop's own coordinates (its top left corner
// is the content area's), the size setting ("large", "medium",
// "small") and the id of the theme of the Space shown ("" when none is
// pinned), which the strip is drawn in.
std::string MakePeekLayoutMessage(const PeekLayout& layout,
                                  PeekSize size,
                                  const std::string& theme);

// What the client tells the About page (ui/src/about/host.ts AboutState):
// the application's name and Phi's version and build. The engine's version
// is read by the page itself.
struct AboutView {
  std::string name;
  std::string version;
  std::string build;
};
std::string MakeAboutState(const AboutView& view);

// What the page draws the window frame from (protocol/README.md, slice
// `frame`): the window's state and which caption buttons go on which side, in
// order, as the desktop's layout names them.
struct WindowFrame {
  bool maximized = false;
  bool fullscreen = false;
  bool active = false;
  bool tiled = false;
  // The window has the system's frame (--phi-system-frame; the page-drawn
  // frame is the default): the page draws no buttons and declares no drag
  // area.
  bool system = false;
  std::vector<std::string> leading;
  std::vector<std::string> trailing;
  bool operator==(const WindowFrame&) const = default;
};

// `state` (phi_framework kShellFrame* bits) and `layout` (the shell interface's
// "<leading>:<trailing>") as a WindowFrame. A name that is not minimize,
// maximize or close, and a name that came before on either side, is dropped.
WindowFrame MakeWindowFrame(uint32_t state, std::string_view layout);

// The two tab-indicator switches of the Advanced pane (protocol/README.md,
// slice `tab_indicators`; Mac's defaults, PhiPreferences.swift:229-234).
struct TabIndicators {
  // "Show open tab indicators": a dot on an open pinned tab or bookmark that
  // is not the active one.
  bool open = false;
  // "Show unloaded tab indicators": the dashed ring and the 0.8 scale of an
  // unloaded tab's icon, and the dot's 0.3.
  bool unloaded = true;
  bool operator==(const TabIndicators&) const = default;
};

// The agents' notification cards the sidebar draws (protocol/README.md,
// slice `agent_notifications`): newest first, and the index of
// the one shown (Mac NotificationCardManager allCards, currentIndex).
struct AgentNotificationsView {
  struct Card {
    std::string id;
    std::string title;
    std::string message;
    std::string button;
    bool operator==(const Card&) const = default;
  };
  std::vector<Card> cards;
  size_t current = 0;
  // Whether the sidebars draw the card (Mac
  // shouldShowInSidebar).
  bool shown = false;
  bool operator==(const AgentNotificationsView&) const = default;
};

// What the sidebar footer's downloads button shows (protocol/README.md, slice
// `download_indicator`; Mac
// DownloadButtonViewModel, DownloadButton.swift:16-19).
struct DownloadIndicatorView {
  // A download of the window's profile is running.
  bool active = false;
  // The total progress of the running ones, in thousandths (0 for none).
  int permille = 0;
  // Goes up by one for each new download.
  uint32_t started = 0;
  bool operator==(const DownloadIndicatorView&) const = default;
};

// What kind of Phi window a shell page draws (incognito-window 02). An
// incognito window holds one standalone Incognito Browser (shell header rule
// 50) and belongs to no Space (Mac PhiChromiumCoordinator.swift:2847-2851,
// BrowserState.swift:636-650): it has no Space list, no pinned tabs and no
// bookmarks.
enum class WindowMode { kNormal, kIncognito };

// The state the client keeps for the page.
struct ShellState {
  uint32_t framework_abi = 0;
  uint32_t shell_abi = 0;
  // "window": {"mode": "incognito"} in the full state of an incognito window;
  // left out for a normal one. It never changes for a window.
  WindowMode mode = WindowMode::kNormal;
  int32_t sidebar_width = kDefaultSidebarWidth;
  // "sidebar": {"hidden": true} while the window's sidebar is hidden;
  // left out while it is shown. The layouts share it.
  bool sidebar_hidden = false;
  // The presented instance is in placeholder mode: the framework shows its
  // placeholder page in the content area (Mac: windowDidEnterPlaceholderMode).
  bool placeholder_active = false;
  // The presented instance has a tab in fullscreen (a page asked for it): the
  // page shows no sidebar and the web content fills the window.
  bool content_fullscreen = false;
  // The presented instance's tab list and the active tab's navigation state.
  // They are in a state message only when `has_tabs` (a tab backend is set).
  bool has_tabs = false;
  std::vector<TabItem> tabs;
  // The window's tab groups; the `tabs` slice lists them after the rows.
  std::vector<TabGroup> groups;
  // The window's split views; the `tabs` slice lists them after the groups.
  std::vector<TabSplit> splits;
  // The group whose overview the presented instance shows,
  // "" for none; the `tabs` slice names it as "overview".
  std::string overview_group;
  NavState nav;
  // The pinned grid of the presented instance; in a state message only
  // when `has_pinned`. `tabs` then holds the normal tabs only.
  bool has_pinned = false;
  std::vector<PinCell> pinned;
  // The Space's bookmark section of the presented instance; in a state
  // message only when `has_bookmarks`. `tabs` then holds the tabs that are
  // neither pinned nor bound to a bookmark.
  bool has_bookmarks = false;
  BookmarkSection bookmarks;
  // The Space list and this window's current Space (the strip shows them),
  // with the profiles the New Space form offers (the client's list, in its
  // order). In a state message only when `has_spaces`. A SpaceInfo's
  // `profile_name` is what the page shows; its `profile_id` is only matched
  // against `profiles` (the form's first choice).
  // The window's frame; in a state message only when `has_frame`.
  bool has_frame = false;
  WindowFrame frame;
  // The two tab-indicator switches; in a state message only when
  // `has_tab_indicators` (the client has told them).
  bool has_tab_indicators = false;
  TabIndicators tab_indicators;
  // Which buttons the bottom bar draws: in a state
  // message only when `has_footer_buttons` (the client has told them).
  bool has_footer_buttons = false;
  FooterButtons footer_buttons;
  // "Open new tabs": the New Tab row above the tab
  // rows when true, after them when false; in a state message only when
  // `has_new_tabs_at_top` (the client has told it).
  bool has_new_tabs_at_top = false;
  bool new_tabs_at_top = false;
  // The Phi window's layout: "layout_mode", the mode's name; in
  // a state message only when `has_layout_mode` (the client has told it).
  bool has_layout_mode = false;
  LayoutMode layout_mode = LayoutMode::kPerformance;
  // "Always Show URL Path": "always_show_url_path", true while on;
  // in a state message only when `has_always_show_url_path` (the client has
  // told it) and, in the full state, only while true.
  bool has_always_show_url_path = false;
  bool always_show_url_path = false;
  // The agents' notification cards; in a state message only
  // when `has_agent_notifications` (there has been a card).
  bool has_agent_notifications = false;
  AgentNotificationsView agent_notifications;
  bool has_spaces = false;
  std::vector<SpaceInfo> spaces;
  std::string current_space;
  std::vector<ProfileInfo> profiles;
  // The sidebar footer's downloads button; in
  // a state message only when `has_download_indicator` (the window's
  // downloads have been read).
  bool has_download_indicator = false;
  DownloadIndicatorView download_indicator;
  // The extensions of the presented instance's profile with their action
  // state on its active tab (extensions-ui 03), in the order the page shows
  // them; empty while nothing is presented. In a state message only when
  // `has_extensions`.
  bool has_extensions = false;
  std::vector<ExtensionItem> extensions;
};

// How many window buttons the page draws in the head row of this window: the
// leading ones of the desktop's layout, none with the system's frame, in a
// fullscreen window or before the frame slice has arrived.
int32_t WindowButtonsInHeadRow(const ShellState& state);

// The narrowest sidebar width of this window (SidebarMinWidth of its buttons
// and its layout mode).
int32_t SidebarMinWidth(const ShellState& state);

// The width the sidebar has: the width the user chose, raised to the narrowest
// one. The chosen width itself is not replaced (it comes back when the
// buttons are on the right again).
int32_t SidebarWidthShown(const ShellState& state);

// Which slices of ShellState a "state" message carries.
enum class StateSlices {
  kAll,                 // "versions", "window" (incognito only), "sidebar",
                        // "placeholder" and, when has_tabs, "tabs" and
                        // "nav" and, when has_spaces, "spaces"
  kSidebar,             // "sidebar" only
  kPlaceholder,         // "placeholder" only
  kTabs,                // "tabs" only
  kNav,                 // "nav" only
  kTabsAndNav,          // "tabs" and "nav"
  kSpaces,              // "spaces" only
  kPinned,              // "pinned" only
  kBookmarks,           // "bookmarks" only
  kFrame,               // "frame" only
  kTabIndicators,       // "tab_indicators" only
  kFooterButtons,       // "footer_buttons" only
  kNewTabsAtTop,        // "new_tabs_at_top" only
  kLayoutMode,          // "layout_mode" only
  kAlwaysShowUrlPath,   // "always_show_url_path" only
  kAgentNotifications,  // "agent_notifications" only
  kContentFullscreen,   // "content_fullscreen" only
  kExtensions,          // "extensions" only
  kDownloadIndicator,   // "download_indicator" only
};

// {"v":1,"type":"state","state":{...}} with the slices asked for.
std::string MakeStateMessage(const ShellState& state, StateSlices slices);

// {"v":1,"type":"focus_address_bar"}: an event, not a state slice. The page
// acts on every message it gets (protocol/README.md).
std::string MakeFocusAddressBarMessage();
// {"v":1,"type":"copy_url","text":"<address>"}: an event; the page writes
// `text` to the clipboard (the Copy URL shortcut).
std::string MakeCopyUrlMessage(const std::string& text);
// {"v":1,"type":"address_panel_state","open":true|false}: an event; the input
// panel opened or closed. The page tells a press on the address bar that
// closed the panel from one that opens it (Mac: the bar toggles it closed).
std::string MakeAddressPanelStateMessage(bool open);

// {"v":1,"type":"address_panel_closed_by_press"}: an event, posted after the
// overlay hid, when a press in the page area (the web page, or the corner
// island over it) closed the input panel. The page then has the
// keyboard only if the hide gave it back (rule 31): the press took none, and
// the page asks for the web content with focus_content.
std::string MakeAddressPanelClosedByPressMessage();
// {"v":1,"type":"extensions_popup","open":..}: an event: the extensions
// popup of the Phi window opened or closed (extensions-ui 04).
std::string MakeExtensionsPopupMessage(bool open);
// {"v":1,"type":"site_menu_open","open":...}: an event, the Balanced
// address bar's site menu opened or closed.
std::string MakeSiteMenuOpenMessage(bool open);
// {"v":1,"type":"overlay_open","open":...}: an event: a menu, panel or dialog
// of the overlay or an extension's context menu is open over the window, or the
// last one closed.
std::string MakeOverlayOpenMessage(bool open);
// {"v":1,"type":"pointer_zone","zone":...}: an event: where the pointer is
// now, for a kShellPointer... constant: "left_edge", "beside_cover",
// "past_left", and "elsewhere" for any other.
std::string MakePointerZoneMessage(int32_t zone);
// {"v":1,"type":"open_downloads"}: an event; the page answers with the
// `downloads` action carrying the "..." button's anchor.
std::string MakeOpenDownloadsMessage();

// {"v":1,"type":"open_icon_picker"}: an event, the menu's Change Icon...
// asks for the current Space item's box; the page answers with the action
// icon_picker (protocol/README.md).
std::string MakeOpenIconPickerMessage();
// {"v":1,"type":"icon_picker_state","open":true|false}: an event; the Space
// icon picker or the theme strip opened or closed in the overlay (the strip
// holds back its hover card while it is open, Mac
// SpacesStripView.swift:1562-1564).
std::string MakeIconPickerStateMessage(bool open);
// {"v":1,"type":"open_theme_picker"}: an event, the menu's Edit Theme asks
// for the current Space item's box; the page answers with the action
// theme_picker (protocol/README.md).
std::string MakeOpenThemePickerMessage();
// {"v":1,"type":"open_create_form"}: the menu's New Space... opens the
// sidebar's create form in that window.
std::string MakeOpenCreateFormMessage();
// {"v":1,"type":"open_pin_icon_picker","guid":...}: the pinned cell's
// Change Icon... opens the picker under that cell.
std::string MakeOpenPinIconPickerMessage(const std::string& guid);
// {"v":1,"type":"pin_icon_picker_state","open":...,"guid":...}: an event; the
// pinned cell `guid`'s icon picker opened (`true`) or closed.
std::string MakePinIconPickerStateMessage(const std::string& guid, bool open);

// {"v":1,"type":"bookmark_edit","guid":...}: a folder was just made, its row
// goes into inline rename.
std::string MakeBookmarkEditMessage(const std::string& guid);

// {"v":1,"type":"space_create_result","ok":...}: an event, the answer to a
// space_create (protocol/README.md).
std::string MakeSpaceCreateResultMessage(bool ok);

// {"v":1,"type":"space_profile","profile":...}: an event, the New Space
// form's Profile row takes this profile (a menu choice, or the profile its
// New Profile dialog made).
std::string MakeSpaceProfileMessage(const std::string& profile_id);

// {"v":1,"type":"open_profile_dialog"}: an event, the form's menu chose
// "New Profile...": the page opens its New Profile dialog.
std::string MakeOpenProfileDialogMessage();

// The page's name of a tab group colour ("grey", "blue", ...; Mac
// GroupColor.swift).
std::string TabGroupColorName(phi_framework::TabGroupColor color);

}  // namespace phi_client

#endif  // CLIENT_SHELL_JSON_H_
