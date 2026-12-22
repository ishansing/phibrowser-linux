// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The messages between the shell page and the client library. The written
// description is protocol/README.md; the samples both sides test against are
// in protocol/fixtures/. The C++ side is client/shell_json.{h,cc}. Change
// the three together, in the same commit.

/** Bumped only by an incompatible change; a message of another version is dropped. */
export const PROTOCOL_VERSION = 1;

// Mac: MainSplitViewController.swift:9-10 (leftItemMinWidth / leftItemMaxWidth).
export const SIDEBAR_MIN_WIDTH = 193;
export const SIDEBAR_MAX_WIDTH = 500;

export interface Versions {
  readonly framework_abi: number;
  readonly shell_abi: number;
}

export interface SidebarState {
  /** The width the sidebar has (the client already raised it to `min_width`). */
  readonly width: number;
  /**
   * The narrowest width the sidebar may be dragged to: what the head row needs
   * while it holds window buttons. Absent means
   * SIDEBAR_MIN_WIDTH.
   */
  readonly min_width?: number;
  /**
   * True while the window's sidebar is hidden; absent while it is shown.
   * The page hides it in the Balanced layout only.
   */
  readonly hidden?: true;
}

/**
 * The presented instance has no tab: the framework shows its placeholder page
 * (chrome://dino) in the content area, in the same rectangle (Mac:
 * windowDidEnterPlaceholderMode).
 */
export interface PlaceholderState {
  readonly active: boolean;
}

/**
 * What kind of Phi window this page is: an incognito
 * window holds one standalone Incognito Browser and belongs to no Space, so
 * the page draws no Space strip, pinned grid or bookmark section. Absent
 * means normal; it never changes for a window. `sign_in`: the fresh sign-in's
 * window, which shows only the login Browser below a
 * drag strip and reports where it goes as sign_in_area.
 */
export interface WindowState {
  readonly mode: 'normal' | 'incognito' | 'sign_in';
}

/**
 * A page of the presented instance is fullscreen (README "Slice
 * content_fullscreen"): the web content covers the sidebar.
 */
export interface ContentFullscreenState {
  readonly active: boolean;
}

/** The window buttons the desktop's layout can name. */
export type CaptionButtonName = 'minimize' | 'maximize' | 'close';

/**
 * What the page draws the window frame from (README "Slice frame"): the
 * window's state and the buttons of each side in drawing order.
 */
export interface FrameState {
  readonly maximized: boolean;
  readonly fullscreen: boolean;
  readonly active: boolean;
  readonly tiled: boolean;
  /** The window has the system's frame (--phi-system-frame; the page-drawn one is the default): draw no buttons and no drag area. */
  readonly system: boolean;
  readonly leading: readonly CaptionButtonName[];
  readonly trailing: readonly CaptionButtonName[];
}

/** One row of the tab list; the framework's order, ids stable (README "Slices tabs and nav"). */
export interface Tab {
  readonly id: number;
  readonly title: string;
  /** The committed address. */
  readonly url: string;
  /** The address the tab is showing: it has the one being loaded before the server answers. */
  readonly visible_url: string;
  readonly active: boolean;
  readonly loading: boolean;
  readonly unloaded: boolean;
  readonly audible: boolean;
  readonly muted: boolean;
  /** Revision of the favicon pixels; 0 = none yet. */
  readonly favicon: number;
  /** The id of the tab group the tab is in; absent for an ungrouped tab (README "Slices tabs and nav"). */
  readonly group?: string;
  /** The id of the split view the tab is a pane of; absent when it is in none. */
  readonly split?: string;
  /** An agent drives the tab: its row shows the agent badge; absent otherwise. */
  readonly agent?: true;
}

/** The most panes a split holds (phi_framework_api.h SplitSnapshotView: two to four). */
export const MAX_SPLIT_PANES = 4;

/** One split view of the window: its panes' tab ids in slot order (two to four). */
export interface TabSplitInfo {
  readonly id: string;
  /** "vertical": side by side; "horizontal": stacked. */
  readonly layout: 'vertical' | 'horizontal';
  readonly tabs: readonly number[];
}

/** Chromium's tab group colours (tab_groups::TabGroupColorId), in the framework's order. */
export const TAB_GROUP_COLOURS = [
  'grey',
  'blue',
  'red',
  'yellow',
  'green',
  'pink',
  'purple',
  'cyan',
  'orange',
] as const;
export type TabGroupColour = (typeof TAB_GROUP_COLOURS)[number];
/** The colours' names as shown (Mac GroupColor.localizedName, GroupColor.swift:23-56). */
export const TAB_GROUP_COLOUR_NAMES: Readonly<Record<TabGroupColour, string>> = {
  grey: 'Grey',
  blue: 'Blue',
  red: 'Red',
  yellow: 'Yellow',
  green: 'Green',
  pink: 'Pink',
  purple: 'Purple',
  cyan: 'Cyan',
  orange: 'Orange',
};

/** One tab group of the window; `title` is "" until the user names it. */
export interface TabGroupInfo {
  readonly id: string;
  readonly title: string;
  readonly color: TabGroupColour;
  readonly collapsed: boolean;
}

/**
 * One cell of the pinned grid (README "Slice pinned"): a record of the store
 * and, when the presented Browser has a tab bound to it, that tab's state.
 * `title` and `url` are the open tab's while it is open, else the record's.
 * `icon` is the stored custom icon ("phi:..."), "" for the favicon.
 */
export interface PinnedCell {
  readonly guid: string;
  readonly title: string;
  readonly url: string;
  readonly icon: string;
  /** The bound tab's id in this Browser; 0 = not open here. */
  readonly tab: number;
  readonly active: boolean;
  readonly unloaded: boolean;
  /** Revision of the bound tab's favicon; 0 = none (or not open). */
  readonly favicon: number;
  /**
   * Revision of the record's own icon (stored with it, else fetched by its
   * URL), served as `/pinfavicon/<guid>/<stored>.png`; 0 = none.
   */
  readonly stored: number;
  /** An agent drives the bound tab: its row shows the agent badge; absent otherwise. */
  readonly agent?: true;
  /**
   * A pinned split of two to four: the records of its panes after the first,
   * in order, each a cell of its own fields; absent for a single pinned tab.
   */
  readonly panes?: readonly PinnedCell[];
}

export interface PinnedState {
  readonly items: readonly PinnedCell[];
}

/**
 * One extension of the presented instance's profile (README "Slice
 * extensions"): the framework's row with the action's
 * state on the active tab. Colours are "#AARRGGBB" or "".
 */
export interface ExtensionItem {
  readonly id: string;
  readonly name: string;
  readonly pinned: boolean;
  /** The place among the pinned ones; -1 when not pinned. */
  readonly pinned_index: number;
  readonly badge_text: string;
  readonly badge_background: string;
  readonly badge_text_color: string;
  /** False for a page action hidden on the active tab: not laid out. */
  readonly visible: boolean;
  readonly enabled: boolean;
  /** The icon is shown desaturated. */
  readonly grayscale: boolean;
  /** The client's `/exticon/...` resource, "" for none yet. */
  readonly icon: string;
}

export interface ExtensionsState {
  readonly items: readonly ExtensionItem[];
}

/**
 * One visible row of the bookmark section (README "Slice bookmarks"): a
 * bookmark or a folder, with the state of the tab bound to it in the
 * presented Browser. `title` and `url` are the saved ones, never the page's.
 */
export interface BookmarkRowState {
  readonly guid: string;
  readonly title: string;
  readonly url: string;
  readonly folder: boolean;
  /** 1 for the top level; the indent is level * 10. */
  readonly level: number;
  /** A folder's open state. */
  readonly expanded: boolean;
  /** The bound tab's id in this Browser; 0 = not open here. */
  readonly tab: number;
  readonly active: boolean;
  readonly unloaded: boolean;
  readonly audible: boolean;
  readonly muted: boolean;
  /** Revision of the bound tab's favicon; 0 = none (or not open). */
  readonly favicon: number;
  /** Revision of the row's own icon, served as `/pinfavicon/<guid>/<stored>.png`; 0 = none. */
  readonly stored: number;
  /** An agent drives the bound tab: its row shows the agent badge; absent otherwise. */
  readonly agent?: true;
  /**
   * A split bookmark: the panes after the first, one to
   * three, in slot order; absent for a single page.
   */
  readonly panes?: readonly BookmarkPaneState[];
}

/** A pane of a split bookmark after the first. */
export interface BookmarkPaneState {
  readonly url: string;
  /** The saved title, "" when none was kept. */
  readonly title: string;
  /** Revision of the pane's icon, served as `/pinfavicon/<guid>~<slot>/<stored>.png`
   * (slot 1 is the second pane); 0 = none. */
  readonly stored: number;
  /** Its tab while the split is open; absent otherwise. */
  readonly live?: BookmarkPaneLive;
}

/** The tab of an open split bookmark's pane (README "Slice bookmarks"). */
export interface BookmarkPaneLive {
  readonly tab: number;
  /** Revision of the tab's favicon, `/favicon/<tab>/<favicon>.png`; 0 = none. */
  readonly favicon: number;
  readonly unloaded: boolean;
  readonly audible: boolean;
  readonly muted: boolean;
  /** An agent drives the tab: its row shows the agent badge; absent otherwise. */
  readonly agent?: true;
}

/** The Space's bookmark section: nothing at all when `shown` is false. */
export interface BookmarksState {
  readonly shown: boolean;
  /** The Space's name, on the header row. */
  readonly title: string;
  /** False while the header is folded: no rows are listed then. */
  readonly expanded: boolean;
  readonly items: readonly BookmarkRowState[];
}

export interface TabsState {
  readonly items: readonly Tab[];
  /** The window's tab groups; absent while it has none. */
  readonly groups?: readonly TabGroupInfo[];
  /** The window's split views; absent while it has none. */
  readonly splits?: readonly TabSplitInfo[];
  /** The group whose overview is shown; absent while none is. */
  readonly overview?: string;
}

export type NotSecure = '' | 'http' | 'cert';

/** The active tab's navigation state; `url` is "" when there is no tab. */
export interface NavState {
  readonly url: string;
  /** What the address row's Copy Link puts on the clipboard; "" for nothing. */
  readonly copy_url: string;
  /** The active page's title, whatever kind of tab it is (pinned and bookmark tabs are not in `tabs`). */
  readonly title: string;
  /** The "Not secure" cue: "http" for plain http off this machine, "cert" for an https page with a certificate error, "" for none. */
  readonly not_secure: NotSecure;
  readonly can_go_back: boolean;
  readonly can_go_forward: boolean;
  readonly loading: boolean;
  /** Whether the address row offers its Reader View button for the active tab (the client's judgement). */
  readonly reader: boolean;
  /**
   * The colour the Balanced web header takes for the active tab, "#rrggbb", "" for none
   * (README "Slices tabs and nav"); absent from an older client, read as "".
   */
  readonly page_color?: string;
  /** The active tab's load progress, 0 to 1; absent from an older client, read as 1. */
  readonly progress?: number;
}

/** One Space of the strip (README "Slice spaces"). */
export interface SpaceItem {
  readonly id: string;
  readonly name: string;
  readonly color: string;
  readonly icon: string;
  /** The id of the Space's theme; "" when none is pinned (the page then shows its default). */
  readonly theme: string;
  /**
   * The display name of the Space's profile, as the client's one profile list has it; "" when
   * the client has none to show (an Incognito Space, an unlisted profile): the page then shows
   * nothing, never an id.
   */
  readonly profile: string;
  /** The id of the Space's profile: matched against `profiles`, never shown. */
  readonly profile_id: string;
  /**
   * What kind of Space it is when it is not one of the store: `incognito`
   * for an Incognito Space, `agent` for an agent task's Space. Absent for a stored
   * Space; a value the page does not know is kept and means neither.
   */
  readonly kind?: string;
  /**
   * An agent Space's corner badge (Mac SpacesStripView.swift:1336-1368): `working`,
   * `idle`, `error`, `completed` or `user`. Absent for none.
   */
  readonly badge?: string;
  /**
   * The brand image of an agent Space's agent while its task is live (Mac
   * SpacesStripView.swift:1377-1392), drawn instead of `icon`. Absent for none; a name the page
   * does not know (agent-images.ts) is kept and means none.
   */
  readonly agent_image?: string;
}

/** A profile the New Space form offers. */
export interface ProfileItem {
  readonly id: string;
  readonly name: string;
}

/**
 * The Space list, in order, and the Space this window shows; `profiles` are
 * the ones the New Space form's Profile row offers, in the client's order.
 */
export interface SpacesState {
  readonly items: readonly SpaceItem[];
  readonly current: string;
  readonly profiles: readonly ProfileItem[];
}

/**
 * The two tab-indicator switches of the Advanced pane (README "Slice
 * tab_indicators"; Mac PhiPreferences showOpenTabIndicators, default off, and
 * showUnloadedTabIndicators, default on, PhiPreferences.swift:229-234).
 */
export interface TabIndicatorsState {
  /** A dot on an open pinned tab or bookmark that is not the active one. */
  readonly open: boolean;
  /** The dashed ring and the 0.8 scale of an unloaded tab's icon (and the dot's 0.3). */
  readonly unloaded: boolean;
}

/** What the page assumes before the client has sent the slice: Mac's defaults. */
export const DEFAULT_TAB_INDICATORS: TabIndicatorsState = { open: false, unloaded: true };

/**
 * Which buttons the sidebar's bottom bar draws (README "Slice
 * footer_buttons"; Mac PhiPreferences
 * sidebarBottomBarShowsProfile and ...Downloads).
 */
export interface FooterButtonsState {
  readonly profile: boolean;
  readonly downloads: boolean;
  /** Mac's sidebarBottomBarShowsFeedback. */
  readonly feedback: boolean;
  /** The windows show a signed-in account ("account": "signed_in"), not the guest's. */
  readonly signedIn: boolean;
  /**
   * The number of the signed-in account's picture, served as /avatar/<n>.png;
   * 0 while the avatar button draws the placeholder.
   */
  readonly avatar: number;
}

/** What the page assumes before the client has sent the slice: Mac's defaults. */
export const DEFAULT_FOOTER_BUTTONS: FooterButtonsState = {
  profile: true,
  downloads: true,
  feedback: true,
  signedIn: false,
  avatar: 0,
};

/**
 * What the sidebar footer's downloads button shows (README "Slice
 * download_indicator"): whether a download of
 * the window's profile runs, their total progress in thousandths, and a
 * count that goes up by one for each new download.
 */
export interface DownloadIndicatorState {
  readonly active: boolean;
  readonly permille: number;
  readonly started: number;
}

/**
 * One agent's notification card (README "Slice agent_notifications";
 * Mac NotificationCardManager.Card). Every text is drawn as plain text.
 */
export interface AgentNotificationCard {
  /** "agent-notification:<UUID>": what the presses name. */
  readonly id: string;
  readonly title: string;
  readonly message: string;
  /** The main button's text ("Run" unless the agent named one). */
  readonly button: string;
}

/**
 * The agents' notification cards, newest first, and the index of the one shown; whether the
 * sidebars draw the card.
 */
export interface AgentNotificationsState {
  readonly cards: readonly AgentNotificationCard[];
  readonly current: number;
  /** The card is drawn: not hidden, and "Pop up" or asked for with the bulb. */
  readonly shown: boolean;
}

/**
 * The Phi window's layout (README "Slice layout_mode"; Mac LayoutMode,
 * PhiPreferences.swift:30-33): the two of Mac's raw values Linux builds
 * (Comfortable is not built).
 */
export type LayoutMode = 'performance' | 'balanced';
export const LAYOUT_MODES: readonly LayoutMode[] = ['performance', 'balanced'];

/**
 * The client's state, one optional member per slice. A `state` message
 * carries the slices that changed, each one whole; the page keeps the latest
 * of each. A slice (tabs, spaces, pinned, bookmarks) is added by
 * adding a member here, not by changing the message.
 */
export interface ShellState {
  readonly agent_notifications?: AgentNotificationsState;
  readonly download_indicator?: DownloadIndicatorState;
  readonly footer_buttons?: FooterButtonsState;
  readonly tab_indicators?: TabIndicatorsState;
  /**
   * "Open new tabs" (README "Slice new_tabs_at_top"; Mac PhiPreferences
   * newTabsAtTop, default false): the New Tab row above the tab rows when
   * true, after them when false or not sent yet.
   */
  readonly new_tabs_at_top?: boolean;
  /**
   * The layout mode (README "Slice layout_mode"): Balanced draws the web
   * header; Performance, or not sent yet, draws none.
   */
  readonly layout_mode?: LayoutMode;
  /**
   * "Always Show URL Path" (README "Slice always_show_url_path"; Mac PhiPreferences
   * alwaysShowURLPath, default false): the Balanced bar shows the address's path form. Not sent
   * while false.
   */
  readonly always_show_url_path?: boolean;
  readonly versions?: Versions;
  readonly window?: WindowState;
  readonly sidebar?: SidebarState;
  readonly placeholder?: PlaceholderState;
  readonly content_fullscreen?: ContentFullscreenState;
  readonly tabs?: TabsState;
  readonly nav?: NavState;
  readonly pinned?: PinnedState;
  readonly extensions?: ExtensionsState;
  readonly bookmarks?: BookmarksState;
  readonly spaces?: SpacesState;
  readonly frame?: FrameState;
}

/** Client -> page. */
export interface StateMessage {
  readonly type: 'state';
  readonly state: ShellState;
}
/**
 * Client -> page: the user pressed Ctrl+L; the page focuses its address bar.
 * An event, not a state slice: the page acts on every message.
 */
export interface FocusAddressBarMessage {
  readonly type: 'focus_address_bar';
}
/**
 * Client -> page: the Copy URL shortcut ran; the page writes `text` (the
 * address of the page in front) to the clipboard. An event.
 */
export interface CopyUrlMessage {
  readonly type: 'copy_url';
  readonly text: string;
}
/**
 * Client -> page: open the downloads popup (Ctrl+J, the menu's Downloads
 * row); the page answers with a `downloads` message carrying the anchor: the
 * sidebar footer's downloads button, or the "..." button without it. An event.
 */
export interface OpenDownloadsMessage {
  readonly type: 'open_downloads';
}
/**
 * Client -> page: the extensions popup opened or closed: the address row stays
 * shown while it is open. An event.
 */
export interface ExtensionsPopupMessage {
  readonly type: 'extensions_popup';
  readonly open: boolean;
}
/**
 * Client -> page: the Balanced address bar's site menu opened or closed, for any reason: the
 * bar's controls stay shown and the button keeps its fill while it is open. An event.
 */
export interface SiteMenuOpenMessage {
  readonly type: 'site_menu_open';
  readonly open: boolean;
}
/**
 * Client -> page: the address bar's input panel opened or closed. The bar
 * uses it to tell a press that closed the panel (the press outside the
 * panel's box reaches the bar as a real press) from one that opens it: Mac's
 * bar toggles an open panel closed (SpaceSessionController+Actions.swift:
 * 227-230). An event.
 */
export interface AddressPanelStateMessage {
  readonly type: 'address_panel_state';
  readonly open: boolean;
}
/**
 * Client -> page: a press in the page area (the web page, or the corner
 * island over it) closed the address bar's input panel, and the overlay has
 * hidden. If this page has the keyboard now, the hide gave it back
 * (interface rule 31): the press took none, and the page sends
 * `focus_content`, as Escape leaves the keyboard in the web content. An
 * event.
 */
export interface AddressPanelClosedByPressMessage {
  readonly type: 'address_panel_closed_by_press';
}
/**
 * Client -> page: the answer to a space_create. `ok` is false when the store
 * did not take it (the form then says so and stays open). An event, not a
 * state slice.
 */
export interface SpaceCreateResultMessage {
  readonly type: 'space_create_result';
  readonly ok: boolean;
}
/**
 * Client -> page: the menu's Change Icon... asks for the current Space item's
 * box; the page answers with icon_picker and the client opens the picker in
 * the overlay. An event.
 */
export interface OpenIconPickerMessage {
  readonly type: 'open_icon_picker';
}
/**
 * Client -> page: the Space icon picker or the Edit Theme strip opened or
 * closed in the overlay; the strip holds back its hover card while it is open
 * (Mac SpacesStripView.swift:1562-1564). An event.
 */
export interface IconPickerStateMessage {
  readonly type: 'icon_picker_state';
  readonly open: boolean;
}
/**
 * Client -> page: the menu's Edit Theme asks for the current Space item's box;
 * the page answers with theme_picker and the client opens the strip of
 * swatches in the overlay. An event, not state.
 */
export interface OpenThemePickerMessage {
  readonly type: 'open_theme_picker';
}
/**
 * Client -> page: the New Space form's Profile row takes `profile` (a row of
 * its menu, or the profile its New Profile dialog made). An event.
 */
export interface SpaceProfileMessage {
  readonly type: 'space_profile';
  readonly profile: string;
}
/** Client -> page: the form's menu chose New Profile...: open its dialog. */
export interface OpenProfileDialogMessage {
  readonly type: 'open_profile_dialog';
}
/** Client -> page: the menu's New Space...: the page opens its create form. */
export interface OpenCreateFormMessage {
  readonly type: 'open_create_form';
}
/**
 * Client -> page: the pinned cell's Change Icon... asks for that cell's box;
 * the page answers with pin_icon_picker and the client opens the picker in the
 * overlay. An event.
 */
export interface OpenPinIconPickerMessage {
  readonly type: 'open_pin_icon_picker';
  readonly guid: string;
}
/**
 * Client -> page: the pinned cell `guid`'s icon picker opened or closed in the
 * overlay; the cell stays highlighted while it is open and the strip holds
 * back its hover card (Mac PinnedTabItem.swift:407-424). An event.
 */
export interface PinIconPickerStateMessage {
  readonly type: 'pin_icon_picker_state';
  readonly open: boolean;
  readonly guid: string;
}
/**
 * Client -> page: a folder was just made (New Folder, New Nested Folder): the
 * page puts the row into inline rename. An event.
 */
export interface BookmarkEditMessage {
  readonly type: 'bookmark_edit';
  readonly guid: string;
}
/**
 * Where the pointer is while it is over the web content or past the window's left edge, which
 * the page cannot see itself: at the window's left edge, just right of the covered strip, out
 * of the window past its left edge, or none of them (also while it is over the page).
 */
export const POINTER_ZONES = ['elsewhere', 'left_edge', 'beside_cover', 'past_left'] as const;
export type PointerZone = (typeof POINTER_ZONES)[number];
/** Client -> page: the pointer's zone changed. An event. */
export interface PointerZoneMessage {
  readonly type: 'pointer_zone';
  readonly zone: PointerZone;
}
/**
 * Client -> page: a menu, a panel or a dialog of the overlay opened over the window, or the
 * last one closed: the sidebar shown over the web content stays while one is open. An event.
 */
export interface OverlayOpenMessage {
  readonly type: 'overlay_open';
  readonly open: boolean;
}
export type ClientMessage =
  | StateMessage
  | PointerZoneMessage
  | OverlayOpenMessage
  | FocusAddressBarMessage
  | CopyUrlMessage
  | OpenDownloadsMessage
  | AddressPanelStateMessage
  | AddressPanelClosedByPressMessage
  | IconPickerStateMessage
  | PinIconPickerStateMessage
  | ExtensionsPopupMessage
  | SiteMenuOpenMessage
  | SpaceCreateResultMessage
  | OpenIconPickerMessage
  | OpenThemePickerMessage
  | OpenCreateFormMessage
  | OpenPinIconPickerMessage
  | BookmarkEditMessage
  | SpaceProfileMessage
  | OpenProfileDialogMessage;

/** Page -> client: where the web content goes, in DIPs (CSS px). */
export interface ContentRectMessage {
  readonly type: 'content_rect';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/**
 * Page -> client: where the login Browser of the fresh sign-in's window goes,
 * in DIPs (window mode sign_in); content_rect's rules.
 */
export interface SignInAreaMessage {
  readonly type: 'sign_in_area';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** Page -> client: the user dragged the sidebar edge to this width. */
export interface SetSidebarWidthMessage {
  readonly type: 'set_sidebar_width';
  readonly width: number;
}

/**
 * Page -> client: the colours of this window's corner island, each #RRGGBBAA
 * (the sidebar's ground, the window buttons' glyph and hover circle); sent
 * whenever they change (protocol/README.md; phi_linux_shell_api.h rule 51).
 */
export interface IslandColorsMessage {
  readonly type: 'island_colors';
  readonly ground: string;
  readonly glyph: string;
  readonly hover: string;
}

/**
 * Page -> client: the colours of a split view's chrome, each
 * #RRGGBBAA, sent as the page starts and whenever they change
 * (protocol/README.md; the framework's SetSplitViewStyle).
 */
export interface SplitStyleMessage {
  readonly type: 'split_style';
  readonly focus: string;
  readonly background: string;
  readonly divider: string;
  readonly border: string;
}

/** Page -> client: tab actions (tab_set_muted carries the wanted state). */
export interface TabSelectMessage {
  readonly type: 'tab_select';
  readonly id: number;
}
export interface TabCloseMessage {
  readonly type: 'tab_close';
  readonly id: number;
}
/**
 * A split segment's close button pressed with Alt held: the pane leaves its
 * split and stays open (Mac removeTabFromSplit).
 */
export interface TabRemoveFromSplitMessage {
  readonly type: 'tab_remove_from_split';
  readonly id: number;
}
/**
 * A double click on a normal tab's row, with the modifier keys held (Mac
 * Tab.swift:753-762 closeOnDoubleClick). The client owns the setting and the
 * rule; the page only reports.
 */
export interface TabDoubleClickMessage {
  readonly type: 'tab_double_click';
  readonly id: number;
  readonly ctrl: boolean;
  readonly shift: boolean;
  readonly alt: boolean;
  readonly meta: boolean;
}
/** The page's window buttons; the client acts on the window the message came from. */
export interface WindowMinimizeMessage {
  readonly type: 'window_minimize';
}
export interface WindowMaximizeMessage {
  readonly type: 'window_maximize';
}
export interface WindowRestoreMessage {
  readonly type: 'window_restore';
}
export interface WindowCloseMessage {
  readonly type: 'window_close';
}
export interface TabNewMessage {
  readonly type: 'tab_new';
}
export interface TabSetMutedMessage {
  readonly type: 'tab_set_muted';
  readonly id: number;
  readonly muted: boolean;
}
export interface TabReopenMessage {
  readonly type: 'tab_reopen';
}
/**
 * A tab row dragged to another place in the list: `id` is to stand before
 * the tab `before`, or after the last tab of the list when `before` is 0.
 * The page does not reorder its rows: the client's next tabs slice does.
 */
export interface TabMoveMessage {
  readonly type: 'tab_move';
  readonly id: number;
  readonly before: number;
}

/** Page -> client: show this Space; an unknown or current id is ignored by the client. */
export interface SpaceSelectMessage {
  readonly type: 'space_select';
  readonly space_id: string;
}

/**
 * Page -> client: make a Space after the one this window shows and show it
 * here. `name` may be "" (the client names it); `color` is the
 * theme's overlay colour as #RRGGBB for the appearance now (Mac
 * resolvedColorHex, CreateSpacePanel.swift:386-388).
 */
export interface SpaceCreateMessage {
  readonly type: 'space_create';
  readonly name: string;
  readonly icon: string;
  readonly theme: string;
  readonly color: string;
  /** The id of the profile the Profile row chose. */
  readonly profile: string;
}

/**
 * Page -> client: the New Space form's Profile pill was pressed; `x`, `y`
 * (under the pill, client-area DIPs) are where the client opens its menu.
 */
export interface SpaceProfileMenuMessage {
  readonly type: 'space_profile_menu';
  readonly x: number;
  readonly y: number;
}

/** Page -> client: Create in the form's New Profile dialog, the trimmed name. */
export interface SpaceProfileCreateMessage {
  readonly type: 'space_profile_create';
  readonly text: string;
}

/**
 * Page -> client: a right click. `x` and `y` are the pointer's position in the
 * Phi window's client area (the page fills it), integers >= 0. `tab_menu` is a
 * click on the tab row `id`, `area_menu` one on the sidebar's empty area,
 * `space_overflow` the strip's "..." button (the menu opens under it).
 */
export interface TabMenuMessage {
  readonly type: 'tab_menu';
  readonly id: number;
  readonly x: number;
  readonly y: number;
}
/**
 * Page -> client, tab group header: `group_menu` a right click (x, y as for tab_menu),
 * `group_collapse` a press on the chevron or the title (or Enter or Space on the header) with
 * the wanted state, `group_close` the hover close button. `guid` is the group's id.
 */
export interface GroupMenuMessage {
  readonly type: 'group_menu';
  readonly guid: string;
  readonly x: number;
  readonly y: number;
}
export interface GroupCollapseMessage {
  readonly type: 'group_collapse';
  readonly guid: string;
  readonly collapsed: boolean;
}
export interface GroupCloseMessage {
  readonly type: 'group_close';
  readonly guid: string;
}
/**
 * Page -> client: a press on a group's header anywhere but the chevron and the close button
 * asks for the group's overview.
 */
export interface GroupOverviewMessage {
  readonly type: 'group_overview';
  readonly guid: string;
}
/**
 * Page -> client: Escape in the page while a group's overview shows; the client clears
 * it (Mac's window-wide key monitor, GroupOverviewViewController.swift:83-92).
 */
export interface GroupOverviewCloseMessage {
  readonly type: 'group_overview_close';
}
export interface AreaMenuMessage {
  readonly type: 'area_menu';
  readonly x: number;
  readonly y: number;
}
export interface SpaceOverflowMessage {
  readonly type: 'space_overflow';
  readonly x: number;
  readonly y: number;
}
/**
 * Page -> client: the Balanced address bar's last button (the site menu) was clicked: its box. The
 * client opens the menu with its left edge on the box's and 6 below it (Mac
 * WebContentAddressBarMenu.swift:243).
 */
export interface SiteMenuMessage {
  readonly type: 'site_menu';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Page -> client: the "..." button (the head row's, or the Balanced header's right end) was clicked: its box. The app menu opens 2
 * below it, its left edge on the button's, or its right edge with `right`; an extension that menu runs anchors at the box.
 */
export interface AppMenuMessage {
  readonly type: 'app_menu';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  /**
   * The button is in the Balanced web header: the menu opens with its RIGHT edge on the
   * button's (Windows phi_shell_window.cc:2980-2991), not its left. Absent in Performance.
   */
  readonly right?: boolean;
}
/**
 * Page -> client: the answer to open_downloads: the anchor's box, under the
 * "..." button or above the sidebar footer's downloads button (`footer`;
 * Windows phi_shell_window.cc ToggleDownloadsPopover), where the client opens the popup, and the
 * client area's size it keeps the popup inside.
 */
export interface DownloadsMessage {
  readonly type: 'downloads';
  readonly footer: boolean;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}
/**
 * Page -> client: the extensions menu button was clicked: its box, under which
 * the client opens the popup (or leaves it closed, the click that closed it), and the client area's
 * size.
 */
export interface ExtensionsMenuMessage {
  readonly type: 'extensions_menu';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}
/** Page -> client: a press of any button reached the extensions menu button (as more_press). */
export interface ExtensionsPressMessage {
  readonly type: 'extensions_press';
  readonly left: boolean;
}
/**
 * Page -> client: a left click on a pinned extension's icon: the icon's box,
 * under which Chromium's popup hangs, and where the action's context menu opens instead when the
 * action is disabled (`menu_x`, `menu_y`).
 */
export interface ExtensionActionMessage {
  readonly type: 'extension_action';
  readonly extension: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly menu_x: number;
  readonly menu_y: number;
}
/** Page -> client: a right press on a pinned extension's icon: where its context menu opens. */
export interface ExtensionContextMessage {
  readonly type: 'extension_context';
  readonly extension: string;
  readonly x: number;
  readonly y: number;
}
/**
 * Page -> client: the extensions menu button's box, sent when it changes and is not empty; the
 * anchor of Chromium's bubbles that hang off its toolbar (rule 49), also while the row is faded.
 */
export interface ExtensionsButtonMessage {
  readonly type: 'extensions_button';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Page -> client: a press of any button reached the "..." button. The press that closes the
 * downloads popup hung from it closes it only (Mac's button toggles, SidebarBottomBar.swift:
 * 210-213).
 */
export interface MorePressMessage {
  readonly type: 'more_press';
  /** The left button's press: its click may follow. */
  readonly left: boolean;
}
/**
 * Page -> client: the head row's Search Tabs button was clicked (Balanced; Mac
 * SidebarHeaderView.swift:959-961), with the button's box. The client opens tab search hung
 * under that box (Mac's toggleSearchTabs(attachedTo:)), or leaves it closed when this
 * click's press closed it (Mac toggles; the press is search_tabs_press).
 */
export interface SearchTabsMessage {
  readonly type: 'search_tabs';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Page -> client: a press of any button reached the Search Tabs button (as more_press), and the
 * button's box then: by it the client knows the press it was told of was this button's.
 */
export interface SearchTabsPressMessage {
  readonly type: 'search_tabs_press';
  /** The left button's press: its click may follow. */
  readonly left: boolean;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Page -> client: the sidebar footer's downloads button was clicked: its
 * box, above which the client opens the downloads popup (or leaves it closed: the click whose
 * press closed it, Mac's toggle, SidebarBottomBar.swift:210-213), and the client area's size.
 */
export interface DownloadsButtonMessage {
  readonly type: 'downloads_button';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}
/**
 * Page -> client: the sidebar footer's profile button was clicked: its
 * box. The client opens the profile menu above it, its left edge on the button's, 5 away (Mac
 * ProfileButton.swift:105-107).
 */
export interface ProfileMenuMessage {
  readonly type: 'profile_menu';
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Page -> client: the sidebar footer's feedback button was pressed: the
 * client shows the feedback form (Mac SidebarViewController.swift:366-368).
 */
export interface FeedbackButtonMessage {
  readonly type: 'feedback_button';
}
/** Page -> client: a press of any button reached the footer's downloads button (as more_press). */
export interface DownloadsButtonPressMessage {
  readonly type: 'downloads_button_press';
  readonly left: boolean;
}
/**
 * Page -> client: the answer to open_icon_picker: the
 * current Space item's box and its Space, under which the client opens the
 * picker, and the client area's size it keeps the picker inside.
 */
export interface IconPickerAnchorMessage {
  readonly type: 'icon_picker';
  readonly space_id: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}
/**
 * Page -> client: the answer to open_theme_picker: the
 * same box and Space as icon_picker's, under which the client opens the Edit
 * Theme strip.
 */
export interface ThemePickerAnchorMessage {
  readonly type: 'theme_picker';
  readonly space_id: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}

/**
 * Page -> client: the Space strip's hover card is to show (Mac SpaceHoverCard,
 * SpacesStripView.swift:2685-2700): the Space's name, its profile's name ("" for
 * none), its place in the strip (the keycaps), the window theme's accent for the
 * window's appearance ("#rrggbb") and that appearance, and the pointer in the
 * client area when it came up. The client draws it in the overlay, taking no
 * pointer event and no keyboard.
 */
export interface SpaceCardMessage {
  readonly type: 'space_card';
  readonly name: string;
  readonly profile: string;
  readonly index: number;
  readonly accent: string;
  readonly dark: boolean;
  readonly x: number;
  readonly y: number;
}
/** Page -> client: the strip's hover card is to go. */
export interface SpaceCardHideMessage {
  readonly type: 'space_card_hide';
}
/**
 * Page -> client: an agent's notification card. `guid` is the
 * card's id: its main button accepts, its close box rejects; the pager moves
 * the card shown in every window.
 */
export interface NotificationAcceptMessage {
  readonly type: 'notification_accept';
  readonly guid: string;
}
export interface NotificationRejectMessage {
  readonly type: 'notification_reject';
  readonly guid: string;
}
export interface NotificationPreviousMessage {
  readonly type: 'notification_previous';
}
export interface NotificationNextMessage {
  readonly type: 'notification_next';
}
/**
 * Page -> client: the card head's hide button, the bulb at the sidebar's bottom, and
 * the head's menu button (x, y as for tab_menu: where the menu opens).
 */
export interface NotificationHideMessage {
  readonly type: 'notification_hide';
}
export interface NotificationShowMessage {
  readonly type: 'notification_show';
}
export interface NotificationMenuMessage {
  readonly type: 'notification_menu';
  readonly x: number;
  readonly y: number;
}

/**
 * Page -> client: the pinned grid. `pin_click` is a press on a cell,
 * `pin_return` a double click (back to the saved URL), `pin_close` a middle
 * press (closes the cell's open tabs, the record stays), `pin_menu` a right
 * click (x, y as for tab_menu), `pin_move` a cell dropped at another place in
 * the grid: before the cell of `before_guid`, or last when that is "".
 */
export interface PinClickMessage {
  readonly type: 'pin_click';
  readonly guid: string;
}
export interface PinReturnMessage {
  readonly type: 'pin_return';
  readonly guid: string;
}
export interface PinCloseMessage {
  readonly type: 'pin_close';
  readonly guid: string;
}
export interface PinMenuMessage {
  readonly type: 'pin_menu';
  readonly guid: string;
  readonly x: number;
  readonly y: number;
}
export interface PinMoveMessage {
  readonly type: 'pin_move';
  readonly guid: string;
  readonly before_guid: string;
}
/**
 * Page -> client: the answer to open_pin_icon_picker: the
 * cell's box under which the client opens the picker, and the client area's
 * size it keeps the picker inside.
 */
export interface PinIconPickerAnchorMessage {
  readonly type: 'pin_icon_picker';
  readonly guid: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly view_width: number;
  readonly view_height: number;
}

/**
 * Page -> client: the bookmark section. `bm_click` is a press on a row (a
 * folder opens or closes, a bookmark opens or switches), `bm_root_toggle` a
 * press on the header, `bm_menu` a right click (x, y as for tab_menu),
 * `bm_rename` the end of an inline rename with what the field holds,
 * `bm_edit_end` that the field ended, any way (after its `bm_rename`).
 */
export interface BmClickMessage {
  readonly type: 'bm_click';
  readonly guid: string;
}
export interface BmRootToggleMessage {
  readonly type: 'bm_root_toggle';
}
export interface BmMenuMessage {
  readonly type: 'bm_menu';
  readonly guid: string;
  readonly x: number;
  readonly y: number;
}
export interface BmRenameMessage {
  readonly type: 'bm_rename';
  readonly guid: string;
  readonly text: string;
}
export interface BmEditEndMessage {
  readonly type: 'bm_edit_end';
}

/**
 * Page -> client: the shell page shows through the leftmost `left` DIPs of the web content,
 * which is not laid out again; 0: none. The strip's edge moves there in `duration_ms`.
 */
export interface ContentCoverMessage {
  readonly type: 'content_cover';
  readonly left: number;
  readonly duration_ms: number;
}

/** Page -> client: the sidebar toggle of the head row or the web header. */
export interface ToggleSidebarMessage {
  readonly type: 'toggle_sidebar';
}

/** Page -> client: navigation of the active tab. */
export interface NavBackMessage {
  readonly type: 'nav_back';
}
export interface NavForwardMessage {
  readonly type: 'nav_forward';
}
export interface NavReloadMessage {
  readonly type: 'nav_reload';
}
export interface NavStopMessage {
  readonly type: 'nav_stop';
}
/** The address row's Reader View button: toggle Reader View for the active tab. */
export interface ReaderToggleMessage {
  readonly type: 'reader_toggle';
}
/** The text the user typed, unread: the framework decides URL or search. */
export interface NavigateMessage {
  readonly type: 'navigate';
  readonly text: string;
}

/**
 * Page -> client: the address bar asks for its input panel (Mac
 * SideAddressBar.swift:641-644, IDC_FOCUS_LOCATION). `text` is the row's
 * prefill. `width` > 0: anchored, the row's top left at (x, y) and that wide
 * (a click on the bar, Mac OmniBoxContainerViewController.swift:484-519);
 * `width` 0: centred by the client (Ctrl+L, :737-785); x and y are ignored.
 */
export interface AddressPanelMessage {
  readonly type: 'address_panel';
  readonly text: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
}

/**
 * Page -> client: the address field was left (Esc, navigate, blur). The client
 * gives the keyboard back to the presented instance's web content (shell ABI 5
 * FocusPresentedInstance).
 */
export interface FocusContentMessage {
  readonly type: 'focus_content';
}

export type PageMessage =
  | ContentRectMessage
  | SignInAreaMessage
  | SetSidebarWidthMessage
  | IslandColorsMessage
  | SplitStyleMessage
  | TabSelectMessage
  | TabCloseMessage
  | TabRemoveFromSplitMessage
  | TabDoubleClickMessage
  | TabNewMessage
  | TabSetMutedMessage
  | TabReopenMessage
  | TabMoveMessage
  | NavBackMessage
  | ToggleSidebarMessage
  | ContentCoverMessage
  | NavForwardMessage
  | NavReloadMessage
  | ReaderToggleMessage
  | NavStopMessage
  | NavigateMessage
  | AddressPanelMessage
  | FocusContentMessage
  | SpaceSelectMessage
  | SpaceCreateMessage
  | SpaceProfileMenuMessage
  | SpaceProfileCreateMessage
  | TabMenuMessage
  | GroupMenuMessage
  | GroupCollapseMessage
  | GroupCloseMessage
  | GroupOverviewMessage
  | GroupOverviewCloseMessage
  | AreaMenuMessage
  | SpaceOverflowMessage
  | AppMenuMessage
  | SiteMenuMessage
  | DownloadsMessage
  | MorePressMessage
  | SearchTabsMessage
  | SearchTabsPressMessage
  | DownloadsButtonMessage
  | DownloadsButtonPressMessage
  | ProfileMenuMessage
  | FeedbackButtonMessage
  | ExtensionsMenuMessage
  | ExtensionsPressMessage
  | ExtensionActionMessage
  | ExtensionContextMessage
  | ExtensionsButtonMessage
  | IconPickerAnchorMessage
  | ThemePickerAnchorMessage
  | SpaceCardMessage
  | SpaceCardHideMessage
  | PinClickMessage
  | PinReturnMessage
  | PinCloseMessage
  | PinMenuMessage
  | PinMoveMessage
  | PinIconPickerAnchorMessage
  | BmClickMessage
  | BmRootToggleMessage
  | BmMenuMessage
  | BmRenameMessage
  | BmEditEndMessage
  | WindowMinimizeMessage
  | WindowMaximizeMessage
  | WindowRestoreMessage
  | WindowCloseMessage
  | NotificationAcceptMessage
  | NotificationRejectMessage
  | NotificationPreviousMessage
  | NotificationNextMessage
  | NotificationHideMessage
  | NotificationShowMessage
  | NotificationMenuMessage;

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function isCount(value: unknown): value is number {
  return typeof value === 'number' && Number.isInteger(value) && value >= 0;
}

function parseVersions(value: unknown): Versions | null {
  if (!isRecord(value)) return null;
  const { framework_abi, shell_abi } = value;
  if (!isCount(framework_abi) || !isCount(shell_abi)) return null;
  return { framework_abi, shell_abi };
}

function parseSidebar(value: unknown): SidebarState | null {
  if (!isRecord(value) || !isCount(value['width'])) return null;
  const minWidth = value['min_width'];
  // Anything but true reads shown.
  const hidden = value['hidden'] === true ? ({ hidden: true } as const) : {};
  if (minWidth === undefined) return { width: value['width'], ...hidden };
  if (!isCount(minWidth)) return null;
  return { width: value['width'], min_width: minWidth, ...hidden };
}

function parsePlaceholder(value: unknown): PlaceholderState | null {
  if (!isRecord(value) || typeof value['active'] !== 'boolean') return null;
  return { active: value['active'] };
}

function parseWindow(value: unknown): WindowState | null {
  if (!isRecord(value)) return null;
  const mode = value['mode'];
  if (mode !== 'normal' && mode !== 'incognito' && mode !== 'sign_in') return null;
  return { mode };
}

function parseContentFullscreen(value: unknown): ContentFullscreenState | null {
  if (!isRecord(value) || typeof value['active'] !== 'boolean') return null;
  return { active: value['active'] };
}

const CAPTION_BUTTONS: readonly string[] = ['minimize', 'maximize', 'close'];

function isCaptionButtons(value: unknown): value is CaptionButtonName[] {
  return (
    Array.isArray(value) &&
    value.every((name): boolean => typeof name === 'string' && CAPTION_BUTTONS.includes(name))
  );
}

function parseNotificationCard(value: unknown): AgentNotificationCard | null {
  if (!isRecord(value)) return null;
  const { id, title, message, button } = value;
  if (typeof id !== 'string' || id === '') return null;
  if (typeof title !== 'string' || typeof message !== 'string') return null;
  if (typeof button !== 'string') return null;
  return { id, title, message, button };
}

function parseAgentNotifications(value: unknown): AgentNotificationsState | null {
  if (!isRecord(value)) return null;
  const { cards, current, shown } = value;
  if (!Array.isArray(cards) || !isCount(current)) return null;
  if (typeof shown !== 'boolean') return null;
  if (cards.length > 0 ? current >= cards.length : current !== 0) return null;
  const parsed: AgentNotificationCard[] = [];
  for (const card of cards) {
    const one = parseNotificationCard(card);
    if (!one) return null;
    parsed.push(one);
  }
  return { cards: parsed, current, shown };
}

function parseTabIndicators(value: unknown): TabIndicatorsState | null {
  if (!isRecord(value)) return null;
  const { open, unloaded } = value;
  if (typeof open !== 'boolean' || typeof unloaded !== 'boolean') return null;
  return { open, unloaded };
}

function parseFooterButtons(value: unknown): FooterButtonsState | null {
  if (!isRecord(value)) return null;
  const { profile, downloads, feedback, account, avatar } = value;
  if (
    typeof profile !== 'boolean' ||
    typeof downloads !== 'boolean' ||
    typeof feedback !== 'boolean' ||
    (account !== 'guest' && account !== 'signed_in') ||
    typeof avatar !== 'number' ||
    !Number.isInteger(avatar) ||
    avatar < 0
  ) {
    return null;
  }
  return { profile, downloads, feedback, signedIn: account === 'signed_in', avatar };
}

function parseDownloadIndicator(value: unknown): DownloadIndicatorState | null {
  if (!isRecord(value)) return null;
  const { active, permille, started } = value;
  const count = (n: unknown): n is number => Number.isInteger(n) && (n as number) >= 0;
  if (typeof active !== 'boolean' || !count(permille) || permille > 1000 || !count(started)) {
    return null;
  }
  return { active, permille, started };
}

function parseFrame(value: unknown): FrameState | null {
  if (!isRecord(value)) return null;
  const { maximized, fullscreen, active, tiled, system, leading, trailing } = value;
  if (
    typeof maximized !== 'boolean' ||
    typeof fullscreen !== 'boolean' ||
    typeof active !== 'boolean' ||
    typeof tiled !== 'boolean' ||
    typeof system !== 'boolean' ||
    !isCaptionButtons(leading) ||
    !isCaptionButtons(trailing)
  ) {
    return null;
  }
  // A button is on one side, once: the client never sends otherwise.
  const all = [...leading, ...trailing];
  if (new Set(all).size !== all.length) return null;
  return { maximized, fullscreen, active, tiled, system, leading, trailing };
}

/**
 * The optional agent mark: `{}` when absent, `{ agent: true }`
 * when true, null (drop the message) when it is not a boolean.
 */
function parseAgentMark(value: unknown): { readonly agent?: true } | null {
  if (value === undefined || value === false) return {};
  return value === true ? { agent: true } : null;
}

function parseTab(value: unknown): Tab | null {
  if (!isRecord(value)) return null;
  const {
    id,
    title,
    url,
    visible_url,
    active,
    loading,
    unloaded,
    audible,
    muted,
    favicon,
    group,
    split,
    agent,
  } = value;
  const mark = parseAgentMark(agent);
  if (
    !mark ||
    !isCount(id) ||
    typeof title !== 'string' ||
    typeof url !== 'string' ||
    typeof visible_url !== 'string' ||
    typeof active !== 'boolean' ||
    typeof loading !== 'boolean' ||
    typeof unloaded !== 'boolean' ||
    typeof audible !== 'boolean' ||
    typeof muted !== 'boolean' ||
    !isCount(favicon) ||
    (group !== undefined && (typeof group !== 'string' || group === '')) ||
    (split !== undefined && (typeof split !== 'string' || split === ''))
  ) {
    return null;
  }
  const tab: Tab = {
    id,
    title,
    url,
    visible_url,
    active,
    loading,
    unloaded,
    audible,
    muted,
    favicon,
  };
  return {
    ...tab,
    ...(group === undefined ? {} : { group }),
    ...(split === undefined ? {} : { split }),
    ...mark,
  };
}

function parseSplits(value: unknown): TabSplitInfo[] | null {
  if (!Array.isArray(value)) return null;
  const splits: TabSplitInfo[] = [];
  for (const raw of value as unknown[]) {
    if (!isRecord(raw)) return null;
    const { id, layout, tabs } = raw;
    if (
      typeof id !== 'string' ||
      id === '' ||
      (layout !== 'vertical' && layout !== 'horizontal') ||
      !Array.isArray(tabs) ||
      tabs.length < 2 ||
      tabs.length > MAX_SPLIT_PANES ||
      !(tabs as unknown[]).every(isCount)
    ) {
      return null;
    }
    splits.push({ id, layout, tabs: tabs as number[] });
  }
  return splits;
}

function parseGroups(value: unknown): TabGroupInfo[] | null {
  if (!Array.isArray(value)) return null;
  const groups: TabGroupInfo[] = [];
  for (const raw of value as unknown[]) {
    if (!isRecord(raw)) return null;
    const { id, title, color, collapsed } = raw;
    if (
      typeof id !== 'string' ||
      id === '' ||
      typeof title !== 'string' ||
      !(TAB_GROUP_COLOURS as readonly unknown[]).includes(color) ||
      typeof collapsed !== 'boolean'
    ) {
      return null;
    }
    groups.push({ id, title, color: color as TabGroupColour, collapsed });
  }
  return groups;
}

function parseTabs(value: unknown): TabsState | null {
  if (!isRecord(value) || !Array.isArray(value['items'])) return null;
  const items: Tab[] = [];
  for (const raw of value['items'] as unknown[]) {
    const tab = parseTab(raw);
    if (!tab) return null;
    items.push(tab);
  }
  const overview = value['overview'];
  if (overview !== undefined && (typeof overview !== 'string' || overview === '')) return null;
  const extra = overview === undefined ? {} : { overview };
  let groups: TabGroupInfo[] | undefined;
  if (value['groups'] !== undefined) {
    const parsed = parseGroups(value['groups']);
    if (!parsed) return null;
    groups = parsed;
  }
  let splits: TabSplitInfo[] | undefined;
  if (value['splits'] !== undefined) {
    const parsed = parseSplits(value['splits']);
    if (!parsed) return null;
    splits = parsed;
  }
  return {
    items,
    ...(groups ? { groups } : {}),
    ...(splits ? { splits } : {}),
    ...extra,
  };
}

/** One pinned cell's own fields (a pinned split's pane has them too). */
function parsePinnedCellFields(raw: unknown): PinnedCell | null {
  if (!isRecord(raw)) return null;
  const { guid, title, url, icon, tab, active, unloaded, favicon, stored } = raw;
  const mark = parseAgentMark(raw['agent']);
  if (
    !mark ||
    typeof guid !== 'string' ||
    guid === '' ||
    typeof title !== 'string' ||
    typeof url !== 'string' ||
    typeof icon !== 'string' ||
    !isCount(tab) ||
    typeof active !== 'boolean' ||
    typeof unloaded !== 'boolean' ||
    !isCount(favicon) ||
    !isCount(stored)
  ) {
    return null;
  }
  return { guid, title, url, icon, tab, active, unloaded, favicon, stored, ...mark };
}

function parsePinned(value: unknown): PinnedState | null {
  if (!isRecord(value) || !Array.isArray(value['items'])) return null;
  const items: PinnedCell[] = [];
  for (const raw of value['items'] as unknown[]) {
    const cell = parsePinnedCellFields(raw);
    if (!cell || !isRecord(raw)) return null;
    // A pinned split of two to four: its other panes, one to three, none
    // with panes of its own.
    const panes = raw['panes'];
    if (panes === undefined) {
      items.push(cell);
      continue;
    }
    if (!Array.isArray(panes) || panes.length < 1 || panes.length > 3) return null;
    const others: PinnedCell[] = [];
    for (const rawPane of panes as unknown[]) {
      const pane = parsePinnedCellFields(rawPane);
      if (!pane || (isRecord(rawPane) && 'panes' in rawPane)) return null;
      others.push(pane);
    }
    items.push({ ...cell, panes: others });
  }
  return { items };
}

const EXTENSION_ID = /^[a-p]{32}$/;
const BADGE_COLOUR = /^(#[0-9a-fA-F]{8})?$/;

function isBadgeColour(value: unknown): value is string {
  return typeof value === 'string' && BADGE_COLOUR.test(value);
}

function parseExtensionItem(raw: unknown): ExtensionItem | null {
  if (!isRecord(raw)) return null;
  const {
    id,
    name,
    pinned,
    pinned_index,
    badge_text,
    badge_background,
    badge_text_color,
    visible,
    enabled,
    grayscale,
    icon,
  } = raw;
  if (
    typeof id !== 'string' ||
    !EXTENSION_ID.test(id) ||
    typeof name !== 'string' ||
    typeof pinned !== 'boolean' ||
    typeof pinned_index !== 'number' ||
    !Number.isInteger(pinned_index) ||
    pinned_index < -1 ||
    typeof badge_text !== 'string' ||
    !isBadgeColour(badge_background) ||
    !isBadgeColour(badge_text_color) ||
    typeof visible !== 'boolean' ||
    typeof enabled !== 'boolean' ||
    typeof grayscale !== 'boolean' ||
    typeof icon !== 'string' ||
    (icon !== '' && !icon.startsWith('/exticon/'))
  ) {
    return null;
  }
  return {
    id,
    name,
    pinned,
    pinned_index,
    badge_text,
    badge_background,
    badge_text_color,
    visible,
    enabled,
    grayscale,
    icon,
  };
}

/** The extensions popup's list: the slice's items as a JSON string; [] if malformed. */
export function parseExtensionItems(json: string): readonly ExtensionItem[] {
  let items: unknown;
  try {
    items = JSON.parse(json);
  } catch {
    return [];
  }
  return parseExtensions({ items })?.items ?? [];
}

function parseExtensions(value: unknown): ExtensionsState | null {
  if (!isRecord(value) || !Array.isArray(value['items'])) return null;
  const items: ExtensionItem[] = [];
  for (const raw of value['items'] as unknown[]) {
    const item = parseExtensionItem(raw);
    if (!item) return null;
    items.push(item);
  }
  return { items };
}

function parseBookmarks(value: unknown): BookmarksState | null {
  if (
    !isRecord(value) ||
    typeof value['shown'] !== 'boolean' ||
    typeof value['title'] !== 'string' ||
    typeof value['expanded'] !== 'boolean' ||
    !Array.isArray(value['items'])
  ) {
    return null;
  }
  const items: BookmarkRowState[] = [];
  for (const raw of value['items'] as unknown[]) {
    if (!isRecord(raw)) return null;
    const { guid, title, url, folder, level, expanded, tab, active, unloaded } = raw;
    const { audible, muted, favicon, stored } = raw;
    const mark = parseAgentMark(raw['agent']);
    if (
      !mark ||
      typeof guid !== 'string' ||
      guid === '' ||
      typeof title !== 'string' ||
      typeof url !== 'string' ||
      typeof folder !== 'boolean' ||
      !isCount(level) ||
      level < 1 ||
      typeof expanded !== 'boolean' ||
      !isCount(tab) ||
      typeof active !== 'boolean' ||
      typeof unloaded !== 'boolean' ||
      typeof audible !== 'boolean' ||
      typeof muted !== 'boolean' ||
      !isCount(favicon) ||
      !isCount(stored)
    ) {
      return null;
    }
    const panes = parseBookmarkPanes(raw['panes']);
    if (panes === null) return null;
    items.push({
      guid,
      title,
      url,
      folder,
      level,
      expanded,
      tab,
      active,
      unloaded,
      audible,
      muted,
      favicon,
      stored,
      ...mark,
      ...(panes === undefined ? {} : { panes }),
    });
  }
  return { shown: value['shown'], title: value['title'], expanded: value['expanded'], items };
}

/** A split bookmark's other panes: undefined when absent, null when malformed. */
function parseBookmarkPanes(value: unknown): readonly BookmarkPaneState[] | undefined | null {
  if (value === undefined) return undefined;
  if (!Array.isArray(value) || value.length < 1 || value.length > 3) return null;
  const panes: BookmarkPaneState[] = [];
  for (const raw of value as unknown[]) {
    if (!isRecord(raw)) return null;
    const { url, title, stored } = raw;
    if (typeof url !== 'string' || url === '' || typeof title !== 'string' || !isCount(stored)) {
      return null;
    }
    if (raw['tab'] === undefined) {
      panes.push({ url, title, stored });
      continue;
    }
    const live = parseBookmarkPaneLive(raw);
    if (live === null) return null;
    panes.push({ url, title, stored, live });
  }
  return panes;
}

/** An open split bookmark's pane's tab: null when malformed. */
function parseBookmarkPaneLive(raw: Record<string, unknown>): BookmarkPaneLive | null {
  const { tab, favicon, unloaded, audible, muted } = raw;
  const mark = parseAgentMark(raw['agent']);
  if (
    !mark ||
    !isCount(tab) ||
    tab === 0 ||
    !isCount(favicon) ||
    typeof unloaded !== 'boolean' ||
    typeof audible !== 'boolean' ||
    typeof muted !== 'boolean'
  ) {
    return null;
  }
  return { tab, favicon, unloaded, audible, muted, ...mark };
}

function parseNav(value: unknown): NavState | null {
  if (!isRecord(value)) return null;
  const { url, copy_url, title, not_secure, can_go_back, can_go_forward, loading, reader } = value;
  const pageColor = value['page_color'];
  const progress = value['progress'];
  if (
    (pageColor !== undefined &&
      (typeof pageColor !== 'string' ||
        (pageColor !== '' && !/^#[0-9a-fA-F]{6}$/.test(pageColor)))) ||
    (progress !== undefined && (typeof progress !== 'number' || !Number.isFinite(progress))) ||
    typeof url !== 'string' ||
    typeof copy_url !== 'string' ||
    typeof title !== 'string' ||
    (not_secure !== '' && not_secure !== 'http' && not_secure !== 'cert') ||
    typeof can_go_back !== 'boolean' ||
    typeof can_go_forward !== 'boolean' ||
    typeof loading !== 'boolean' ||
    typeof reader !== 'boolean'
  ) {
    return null;
  }
  return {
    url,
    copy_url,
    title,
    not_secure,
    can_go_back,
    can_go_forward,
    loading,
    reader,
    ...(pageColor !== undefined ? { page_color: pageColor } : {}),
    ...(progress !== undefined ? { progress } : {}),
  };
}

function parseProfiles(value: unknown): ProfileItem[] | null {
  if (!Array.isArray(value)) return null;
  const profiles: ProfileItem[] = [];
  for (const raw of value as unknown[]) {
    if (!isRecord(raw)) return null;
    const { id, name } = raw;
    if (typeof id !== 'string' || typeof name !== 'string') return null;
    profiles.push({ id, name });
  }
  return profiles;
}

function parseSpaces(value: unknown): SpacesState | null {
  if (!isRecord(value) || !Array.isArray(value['items']) || typeof value['current'] !== 'string') {
    return null;
  }
  const profiles = parseProfiles(value['profiles']);
  if (!profiles) return null;
  const items: SpaceItem[] = [];
  for (const raw of value['items'] as unknown[]) {
    if (!isRecord(raw)) return null;
    const { id, name, color, icon, theme, profile, profile_id: profileId, kind, badge } = raw;
    const agentImage = raw['agent_image'];
    if (
      typeof id !== 'string' ||
      typeof name !== 'string' ||
      typeof color !== 'string' ||
      typeof icon !== 'string' ||
      typeof theme !== 'string' ||
      typeof profile !== 'string' ||
      typeof profileId !== 'string' ||
      (kind !== undefined && typeof kind !== 'string') ||
      (badge !== undefined && typeof badge !== 'string') ||
      (agentImage !== undefined && typeof agentImage !== 'string')
    ) {
      return null;
    }
    const item: SpaceItem = {
      id,
      name,
      color,
      icon,
      theme,
      profile,
      profile_id: profileId,
      ...(kind === undefined ? {} : { kind }),
      ...(badge === undefined ? {} : { badge }),
      ...(agentImage === undefined ? {} : { agent_image: agentImage }),
    };
    items.push(item);
  }
  return { items, current: value['current'], profiles };
}

function parseState(value: unknown): ShellState | null {
  if (!isRecord(value)) return null;
  let state: ShellState = {};
  if ('versions' in value) {
    const versions = parseVersions(value['versions']);
    if (!versions) return null;
    state = { ...state, versions };
  }
  if ('window' in value) {
    const window = parseWindow(value['window']);
    if (!window) return null;
    state = { ...state, window };
  }
  if ('sidebar' in value) {
    const sidebar = parseSidebar(value['sidebar']);
    if (!sidebar) return null;
    state = { ...state, sidebar };
  }
  if ('placeholder' in value) {
    const placeholder = parsePlaceholder(value['placeholder']);
    if (!placeholder) return null;
    state = { ...state, placeholder };
  }
  if ('content_fullscreen' in value) {
    const contentFullscreen = parseContentFullscreen(value['content_fullscreen']);
    if (!contentFullscreen) return null;
    state = { ...state, content_fullscreen: contentFullscreen };
  }
  if ('frame' in value) {
    const frame = parseFrame(value['frame']);
    if (!frame) return null;
    state = { ...state, frame };
  }
  if ('new_tabs_at_top' in value) {
    const atTop = value['new_tabs_at_top'];
    if (typeof atTop !== 'boolean') return null;
    state = { ...state, new_tabs_at_top: atTop };
  }
  if ('layout_mode' in value) {
    const mode = LAYOUT_MODES.find((known) => known === value['layout_mode']);
    if (!mode) return null;
    state = { ...state, layout_mode: mode };
  }
  if ('always_show_url_path' in value) {
    const always = value['always_show_url_path'];
    if (typeof always !== 'boolean') return null;
    state = { ...state, always_show_url_path: always };
  }
  if ('agent_notifications' in value) {
    const notifications = parseAgentNotifications(value['agent_notifications']);
    if (!notifications) return null;
    state = { ...state, agent_notifications: notifications };
  }
  if ('download_indicator' in value) {
    const indicator = parseDownloadIndicator(value['download_indicator']);
    if (!indicator) return null;
    state = { ...state, download_indicator: indicator };
  }
  if ('footer_buttons' in value) {
    const footerButtons = parseFooterButtons(value['footer_buttons']);
    if (!footerButtons) return null;
    state = { ...state, footer_buttons: footerButtons };
  }
  if ('tab_indicators' in value) {
    const tabIndicators = parseTabIndicators(value['tab_indicators']);
    if (!tabIndicators) return null;
    state = { ...state, tab_indicators: tabIndicators };
  }
  if ('tabs' in value) {
    const tabs = parseTabs(value['tabs']);
    if (!tabs) return null;
    state = { ...state, tabs };
  }
  if ('nav' in value) {
    const nav = parseNav(value['nav']);
    if (!nav) return null;
    state = { ...state, nav };
  }
  if ('pinned' in value) {
    const pinned = parsePinned(value['pinned']);
    if (!pinned) return null;
    state = { ...state, pinned };
  }
  if ('extensions' in value) {
    const extensions = parseExtensions(value['extensions']);
    if (!extensions) return null;
    state = { ...state, extensions };
  }
  if ('bookmarks' in value) {
    const bookmarks = parseBookmarks(value['bookmarks']);
    if (!bookmarks) return null;
    state = { ...state, bookmarks };
  }
  if ('spaces' in value) {
    const spaces = parseSpaces(value['spaces']);
    if (!spaces) return null;
    state = { ...state, spaces };
  }
  // Any other member is a slice from a later client: ignored.
  return state;
}

/**
 * Reads one message from the client. Everything arrives as `unknown`; null
 * means the message was dropped (not a string, not JSON, wrong version,
 * unknown type, a known slice malformed).
 */
export function parseClientMessage(raw: unknown): ClientMessage | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== PROTOCOL_VERSION) return null;
  if (value['type'] === 'focus_address_bar') return { type: 'focus_address_bar' };
  if (value['type'] === 'copy_url') {
    const text = value['text'];
    return typeof text === 'string' && text !== '' ? { type: 'copy_url', text } : null;
  }
  if (value['type'] === 'open_downloads') return { type: 'open_downloads' };
  if (value['type'] === 'address_panel_closed_by_press') {
    return { type: 'address_panel_closed_by_press' };
  }
  if (value['type'] === 'site_menu_open') {
    const open = value['open'];
    return typeof open === 'boolean' ? { type: 'site_menu_open', open } : null;
  }
  if (value['type'] === 'overlay_open') {
    const open = value['open'];
    return typeof open === 'boolean' ? { type: 'overlay_open', open } : null;
  }
  if (value['type'] === 'pointer_zone') {
    const zone = POINTER_ZONES.find((known) => known === value['zone']);
    return zone ? { type: 'pointer_zone', zone } : null;
  }
  if (value['type'] === 'extensions_popup') {
    const open = value['open'];
    return typeof open === 'boolean' ? { type: 'extensions_popup', open } : null;
  }
  if (
    value['type'] === 'open_icon_picker' ||
    value['type'] === 'open_theme_picker' ||
    value['type'] === 'open_create_form' ||
    value['type'] === 'open_profile_dialog'
  ) {
    return { type: value['type'] };
  }
  if (value['type'] === 'open_pin_icon_picker') {
    const guid = value['guid'];
    return typeof guid === 'string' && guid !== '' ? { type: 'open_pin_icon_picker', guid } : null;
  }
  if (value['type'] === 'pin_icon_picker_state') {
    const open = value['open'];
    const guid = value['guid'];
    return typeof open === 'boolean' && typeof guid === 'string' && guid !== ''
      ? { type: 'pin_icon_picker_state', open, guid }
      : null;
  }
  if (value['type'] === 'icon_picker_state') {
    const open = value['open'];
    return typeof open === 'boolean' ? { type: 'icon_picker_state', open } : null;
  }
  if (value['type'] === 'address_panel_state') {
    const open = value['open'];
    return typeof open === 'boolean' ? { type: 'address_panel_state', open } : null;
  }
  if (value['type'] === 'bookmark_edit') {
    const guid = value['guid'];
    return typeof guid === 'string' && guid !== '' ? { type: 'bookmark_edit', guid } : null;
  }
  if (value['type'] === 'space_profile') {
    const profile = value['profile'];
    return typeof profile === 'string' && profile !== ''
      ? { type: 'space_profile', profile }
      : null;
  }
  if (value['type'] === 'space_create_result') {
    const ok = value['ok'];
    return typeof ok === 'boolean' ? { type: 'space_create_result', ok } : null;
  }
  if (value['type'] !== 'state') return null;
  const state = parseState(value['state']);
  return state ? { type: 'state', state } : null;
}

/** The JSON text of a page -> client message, version first. */
export function encodePageMessage(message: PageMessage): string {
  return JSON.stringify({ v: PROTOCOL_VERSION, ...message });
}
