// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The messages between the overlay page (chrome://phi-shell/overlay.html) and
// the client library. The written description is protocol/README.md
// ("Overlay"); the samples both sides test against are in
// protocol/fixtures/client-to-overlay and overlay-to-client. The C++ side is
// client/overlay_json.{h,cc} and ParseOverlayPageMessage in client/shell_json.
// Change the three together, in the same commit.

import { isAgentImage } from './agent-images';
import type { AgentImage } from './agent-images';
import { PROTOCOL_VERSION, TAB_GROUP_COLOURS } from './protocol';
import type { TabGroupColour } from './protocol';

/** One entry of a menu: an item, or a separator (`separator`, other members empty). */
export interface MenuEntry {
  readonly id: string;
  readonly label: string;
  /** A Phi icon name, "" for none. */
  readonly icon: string;
  /** A hint such as "Ctrl+W"; "" for none. */
  readonly shortcut: string;
  /** Text the page puts on the clipboard in the click that chooses the item; "" for none. */
  readonly copy: string;
  readonly enabled: boolean;
  readonly checked: boolean;
  /** The row's label is drawn in the danger colour. Absent: false. */
  readonly critical?: boolean;
  readonly separator: boolean;
  /** A page the row stands for: the row shows that page's favicon in its icon place. Absent: none. */
  readonly pageUrl?: string;
  /** Grey text at the right end of the row, before the shortcut. Absent: none. */
  readonly detail?: string;
  /** The row's tooltip. Absent: none. */
  readonly tooltip?: string;
  /** A tab group colour name: the row shows that colour's swatch in its icon place. Absent: none. */
  readonly swatch?: string;
  /** An agent's brand image, drawn in the icon place instead of `icon`. Absent: none. */
  readonly agentImage?: string;
  /** The submenu, which nests; empty for an item without one. */
  readonly items: readonly MenuEntry[];
}

export interface DialogButtonData {
  readonly id: string;
  readonly label: string;
  /** Enter presses it. */
  readonly isDefault: boolean;
  readonly destructive: boolean;
}

export interface OpenMenuMessage {
  readonly type: 'open_menu';
  readonly id: number;
  /** Where it opens, in the Phi window's client coordinates. */
  readonly x: number;
  readonly y: number;
  readonly items: readonly MenuEntry[];
  /**
   * The extensions popup this menu lies over (the Settings
   * menu); the popup stays under it. Absent for a menu of its own.
   */
  readonly over?: number;
}
export interface OpenDialogMessage {
  readonly type: 'open_dialog';
  readonly id: number;
  readonly title: string;
  readonly body: string;
  readonly buttons: readonly DialogButtonData[];
  /**
   * The id of the theme whose accent colour the default non-destructive button takes ("" is the
   * default theme); null: the page's own colour.
   */
  readonly theme: string | null;
  readonly field: {
    readonly value: string;
    readonly selectAll: boolean;
    readonly placeholder?: string;
  } | null;
  /** A checkbox above the buttons, off when it opens; null: none. */
  readonly checkbox: { readonly label: string } | null;
}
/** The address bar's input panel: one input row at (x, y), `width` wide (client coordinates). */
export interface OpenInputMessage {
  readonly type: 'open_input';
  readonly id: number;
  /** Selected when the row appears. */
  readonly text: string;
  readonly placeholder: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  /** Space chooses a keyword-search engine too (Chromium's setting, KeywordSpaceShortcutEnabled). */
  readonly keywordSpace: boolean;
}
/**
 * The downloads popup: its top left at (x, y) in client coordinates, its rows as the
 * client's JSON string (ui/src/overlay/downloads.ts reads it).
 */
export interface OpenDownloadsPanelMessage {
  readonly type: 'open_downloads_panel';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  /** The most the popup may be high: the room the client found below (x, y). */
  readonly maxHeight: number;
  /**
   * The popup is maxHeight high whatever its rows (above the sidebar footer's button, Mac's
   * fixed 340 x 317, SidebarBottomBar.swift:307).
   */
  readonly fill: boolean;
  readonly json: string;
}
/**
 * The extensions popup: its top left at (x, y) in client
 * coordinates, its list as the client's JSON string (parseExtensionItems).
 */
export interface OpenExtensionsPanelMessage {
  readonly type: 'open_extensions_panel';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly maxHeight: number;
  /**
   * The "Website" section's state: "secure", "partial",
   * "insecure" or "unknown"; "" for no section.
   */
  readonly site: string;
  /**
   * Its certificate row: "valid" or "invalid"; "" for none.
   */
  readonly certificate: string;
  readonly contentBlocking: ContentBlockingRow;
  readonly json: string;
}
/**
 * The Space icon picker: its top left at (x, y) in client
 * coordinates, the icon value shown selected ("" for none). `reset` adds the
 * Reset Icon button (the pinned cell's picker).
 */
export interface OpenIconPickerPanelMessage {
  readonly type: 'open_icon_picker_panel';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly selected: string;
  readonly reset: boolean;
}
/**
 * The Edit Theme strip: its top left at (x, y) in client
 * coordinates, the stored theme id of the Space ("" for none: the default
 * theme is shown selected).
 */
export interface OpenThemePickerPanelMessage {
  readonly type: 'open_theme_picker_panel';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly selected: string;
}
/** A button's box in the client area (whole pixels, never below 0). */
export interface AnchorBox {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * Tab search: the panel over the client area, placed by the
 * page (Mac's centred presentation), its open tabs as the client's JSON text
 * (readEntries in overlay/tab-search.ts) and the command's key as text. With
 * `anchor` the panel hangs under that button (Mac's attached
 * presentation, SearchTabsContainerViewController.swift:298-326).
 */
export interface OpenTabSearchMessage {
  readonly type: 'open_tab_search';
  readonly id: number;
  readonly hint: string;
  readonly json: string;
  readonly anchor?: AnchorBox;
}
/** One destination of the Space chooser. */
export interface SpaceChooserRow {
  /** A Space id or the generic Incognito target. */
  readonly id: string;
  readonly name: string;
  /** A Phi icon value; "" for none. */
  readonly icon: string;
  /** The Space's theme id; "" for the default theme. */
  readonly theme: string;
  /** Marked "Current". */
  readonly current: boolean;
}
/**
 * The Space chooser of an "ask every time" URL rule (Mac
 * SpaceChooserView.swift): the destinations, the first selected; `theme` is
 * the current Space's (the box).
 */
export interface OpenSpaceChooserMessage {
  readonly type: 'open_space_chooser';
  readonly id: number;
  readonly theme: string;
  readonly items: readonly SpaceChooserRow[];
}
/**
 * An attachment's row of the feedback form (Mac FeedbackView.swift:322-360): `image` picks
 * the picture icon, `show` whether it has a file to show in the file manager.
 */
export interface FeedbackAttachmentRow {
  readonly id: string;
  readonly name: string;
  readonly image: boolean;
  readonly show: boolean;
}
/** One pane of the editor: a name field and an address field. */
export interface EditorPaneData {
  readonly name: string;
  readonly url: string;
  readonly nameLabel: string;
  readonly urlLabel: string;
  readonly namePlaceholder: string;
  readonly urlPlaceholder: string;
  /** Save stays disabled while this field is blank after trimming (Mac EV:812-837). */
  readonly nameRequired: boolean;
  readonly urlRequired: boolean;
}
/**
 * The editor (Mac EditPinnedTabView.swift): a header (the favicon of `iconUrl`,
 * "" for none; the title; the subtitle), one or more panes, and Cancel and Save. The client chooses
 * every text; the page knows no modes.
 */
export interface OpenEditorMessage {
  readonly type: 'open_editor';
  readonly id: number;
  readonly iconUrl: string;
  readonly title: string;
  readonly subtitle: string;
  readonly panes: readonly EditorPaneData[];
  readonly cancel: string;
  readonly save: string;
  /**
   * An optional folder choice under the panes (Mac EV:670-690, :1029-1063):
   * its label, its entries (indented by `depth`, the first at 0) and the selected entry's id.
   * Absent: the editor has none.
   */
  readonly folderLabel?: string;
  readonly folders?: readonly EditorFolderData[];
  readonly folder?: string;
  /**
   * With a folder choice, its last entry "New Folder..." and the texts of the page it opens in
   * place of the editor's own (Mac EV:875-946, :1049-1056). Absent: no entry.
   */
  readonly newFolder?: EditorNewFolderData;
}
/** The "New Folder..." entry's text and its page's title, subtitle, field label and placeholder. */
export interface EditorNewFolderData {
  readonly entry: string;
  readonly title: string;
  readonly subtitle: string;
  readonly label: string;
  readonly placeholder: string;
}
/** One entry of the editor's folder choice; `id` is what Save answers with. */
export interface EditorFolderData {
  readonly id: string;
  readonly text: string;
  readonly depth: number;
}
/**
 * The feedback form (Mac FeedbackView.swift, a dialog in the Phi window):
 * the text and the attachments kept from an earlier opening and the current tab's address.
 */
export interface OpenFeedbackMessage {
  readonly type: 'open_feedback';
  readonly id: number;
  readonly description: string;
  readonly url: string;
  readonly attachments: readonly FeedbackAttachmentRow[];
}
/**
 * The open feedback form's attachments; a non-empty error shows the alert "Could Not Add
 * Attachment" with it.
 */
export interface FeedbackAttachmentsMessage {
  readonly type: 'feedback_attachments';
  readonly id: number;
  readonly attachments: readonly FeedbackAttachmentRow[];
  readonly error: string;
}
/** The open feedback form is submitting (no input), or not; a non-empty error shows its alert. */
export interface FeedbackStateMessage {
  readonly type: 'feedback_state';
  readonly id: number;
  readonly submitting: boolean;
  readonly error: string;
}
/** The open extensions popup's new list. */
export interface ExtensionsListMessage {
  readonly type: 'extensions_list';
  readonly id: number;
  readonly json: string;
}
/**
 * The Website section's content blocking row: ticked while blocking applies to
 * the page's site ("on"), not ticked while the site is excepted ("off"), "" for
 * no row.
 */
export type ContentBlockingRow = 'on' | 'off' | '';
/**
 * The open extensions popup's new Website state ("" removes the section), its
 * certificate row ("" for none) and its content blocking row.
 */
export interface ExtensionsSiteMessage {
  readonly type: 'extensions_site';
  readonly id: number;
  readonly site: string;
  readonly certificate: string;
  readonly contentBlocking: ContentBlockingRow;
}
/** The client closed the open tab of the row `item` of tab search: drop that row. */
export interface TabSearchClosedMessage {
  readonly type: 'tab_search_closed';
  readonly id: number;
  readonly item: string;
}
/** New rows of the open downloads popup, as a JSON string. */
export interface DownloadsRowsMessage {
  readonly type: 'downloads_rows';
  readonly id: number;
  readonly json: string;
}
/**
 * The downloads toasts: the stack's top left at (x, y) in client coordinates,
 * its rows as the client's JSON string, oldest toast first. The same id again replaces the rows.
 */
export interface OpenToastsMessage {
  readonly type: 'open_toasts';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly json: string;
}
/**
 * The fog over the page of an agent Space while the agent controls it (Mac
 * EdgeFogOverlayView.swift): the content area at (x, y) in client coordinates, its size, and the
 * Space's theme id ('' for the default theme). `transparent` (Mac
 * EdgeFogOverlayView.swift:133-141): no wash and no edge light are drawn; the fog still takes
 * every input.
 */
export interface OpenFogMessage {
  readonly type: 'open_fog';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly theme: string;
  readonly transparent: boolean;
}
/**
 * The pill of an agent Space (Mac AgentSpaceOverlayView.swift): the content area at
 * (x, y) in client coordinates and its size, which the page places the pill in; the agent's
 * name and mark (its brand image for an agent Mac's table knows, else 'terminal'); the caption (red when
 * `error`); and who holds control (`user`: Hand back and Finish, else Take control).
 * `minimised` is the Developer switch (Mac AgentSpaceOverlayView.swift:44-51,
 * :72-84): the fold a new pill starts with; a change folds or unfolds the shown pill.
 */
export interface OpenAgentPillMessage {
  readonly type: 'open_agent_pill';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly name: string;
  readonly mark: AgentImage | 'terminal';
  readonly caption: string;
  readonly error: boolean;
  readonly user: boolean;
  readonly minimised: boolean;
}
/**
 * The card of an agent's handoff (Mac HandoffPromptView): the content area at (x, y)
 * in client coordinates and its size, which the page centres the card in; `body` is plain text.
 */
export interface OpenHandoffCardMessage {
  readonly type: 'open_handoff_card';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly body: string;
}
/**
 * The Space strip's hover card (Mac SpaceHoverCard, SpacesStripView.swift:2724-2840): (x, y) is
 * the pointer in the client area when it came up, which the page places the card from; the
 * Space's name, its profile's name ('' for none), its place in the strip (the keycaps), the
 * window theme's accent ("#rrggbb") and the window's appearance. It takes no pointer event.
 */
export interface OpenSpaceCardMessage {
  readonly type: 'open_space_card';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly name: string;
  readonly profile: string;
  readonly index: number;
  readonly accent: string;
  readonly dark: boolean;
}
/**
 * One card of the group overview: a member tab, its title ('' shows the url), favicon
 * revision (0: none) and the revision of the page's picture (0: none, the placeholder).
 */
export interface OverviewCard {
  readonly tab: number;
  readonly title: string;
  readonly url: string;
  readonly favicon: number;
  readonly picture: number;
  /** The split's id when its panes are one item of the overview, '' for a tab item. */
  readonly split: string;
}
/**
 * The group overview (Mac GroupOverviewView.swift): the content area at (x, y) in
 * client coordinates and its size, the header's title and colour, one card per member.
 */
export interface OpenGroupOverviewMessage {
  readonly type: 'open_group_overview';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  /** The group's id and its own title ('' while it has none), for the header's editor. */
  readonly group: string;
  readonly name: string;
  readonly title: string;
  readonly color: TabGroupColour;
  readonly cards: readonly OverviewCard[];
}
export interface OpenNoticeMessage {
  readonly type: 'open_notice';
  readonly id: number;
  readonly text: string;
  /** The label of the notice's button; left out when it has none. */
  readonly action?: string;
  /** 0: until dismissed. */
  readonly timeoutMs: number;
  /** Where the notice's top left goes, in the client area. */
  readonly x: number;
  readonly y: number;
}
export interface CloseMessage {
  readonly type: 'close';
  readonly id: number;
}
/**
 * The Phi window the page belongs to; the page names it in its /pageicon paths.
 * `mode` is there for an incognito window, whose overlay is dark; `space` for
 * a window whose current Space is an Incognito Space,
 * dark the same way. The client sends the message again when that changes.
 */
export interface ShellMessage {
  readonly type: 'shell';
  readonly shell: number;
  readonly mode?: 'incognito';
  readonly space?: 'incognito';
}
/** Where this page's own top left is in the client area. */
export interface LayoutMessage {
  readonly type: 'layout';
  readonly x: number;
  readonly y: number;
}
/**
 * One result set of the open input panel's query, the framework's JSON as the
 * string it came as (omnibox.ts reads it).
 */
export interface OmniboxResultsMessage {
  readonly type: 'omnibox_results';
  readonly id: number;
  readonly json: string;
}
/**
 * The agent's cursor over the open fog (Mac AgentSpaceOverlayView.moveCursor): the
 * point in CSS pixels from the web area's top left. Not an item: it has no id and lives with the
 * fog.
 */
export interface AgentCursorMessage {
  readonly type: 'agent_cursor';
  readonly x: number;
  readonly y: number;
}
export type AgentEffectKind = 'click' | 'type' | 'scroll';
/**
 * One input effect of the agent over the open fog (Mac AgentSpaceOverlayView.
 * playEffect): at the point; `w` and `h` the field's size for a type effect, `dy` the direction
 * of a scroll (positive: the page scrolls down).
 */
export interface AgentEffectMessage {
  readonly type: 'agent_effect';
  readonly kind: AgentEffectKind;
  readonly x: number;
  readonly y: number;
  readonly w?: number;
  readonly h?: number;
  readonly dy?: number;
}
/** Client -> overlay page. */
export type OverlayClientMessage =
  | OpenMenuMessage
  | OpenDialogMessage
  | OpenInputMessage
  | OpenDownloadsPanelMessage
  | OpenExtensionsPanelMessage
  | OpenIconPickerPanelMessage
  | OpenThemePickerPanelMessage
  | OpenSpaceChooserMessage
  | OpenTabSearchMessage
  | OpenFeedbackMessage
  | OpenEditorMessage
  | FeedbackStateMessage
  | FeedbackAttachmentsMessage
  | ExtensionsListMessage
  | ExtensionsSiteMessage
  | OpenNoticeMessage
  | OpenToastsMessage
  | OpenFogMessage
  | OpenAgentPillMessage
  | OpenHandoffCardMessage
  | OpenSpaceCardMessage
  | OpenGroupOverviewMessage
  | AgentCursorMessage
  | AgentEffectMessage
  | DownloadsRowsMessage
  | TabSearchClosedMessage
  | CloseMessage
  | LayoutMessage
  | ShellMessage
  | OmniboxResultsMessage;

/** Overlay page -> client. */
export interface ChooseMessage {
  readonly type: 'choose';
  readonly id: number;
  readonly item: string;
}
export interface ButtonMessage {
  readonly type: 'button';
  readonly id: number;
  readonly button: string;
  /** The field's text; only for a dialog that has a field, or the input panel's "submit". */
  readonly text?: string;
  /** The checkbox's state; only for a dialog that has one. */
  readonly checked?: boolean;
  /** The input panel's "submit" of a suggestion row: its line (omitted: the text is submitted). */
  readonly line?: number;
  /** The row's page is open in a tab and Ctrl was held: switch to that tab. */
  readonly switch_tab?: boolean;
  /** The input panel's "submit" with an engine chip: its keyword; `text` is the search terms. */
  readonly keyword?: string;
  /** With `keyword` and no chip: open the engine's site (an engine row was picked). */
  readonly site?: boolean;
  /** The editor's "save": every pane's text, trimmed, in the order of its panes. */
  readonly panes?: readonly { readonly name: string; readonly url: string }[];
  /** The editor's "save" with a folder choice: the chosen entry's id. */
  readonly folder?: string;
  /** The new folder page's "save": the folder's name, trimmed. */
  readonly new_folder?: string;
}
/** The input panel asks for suggestions for `text` (trimmed, not blank). */
export interface OmniboxQueryMessage {
  readonly type: 'omnibox_query';
  readonly id: number;
  readonly text: string;
  /** The user has just deleted text: no inline completion. */
  readonly prevent_inline: boolean;
}
/** The input panel's text is blank: the query ends. */
export interface OmniboxStopMessage {
  readonly type: 'omnibox_stop';
  readonly id: number;
}
/** The input panel removes a row from where it came from (history). */
export interface OmniboxDeleteMessage {
  readonly type: 'omnibox_delete';
  readonly id: number;
  readonly line: number;
}
/** The downloads popup asks for an action on the row `download` (its download id). */
export interface DownloadActionMessage {
  readonly type: 'download_action';
  readonly id: number;
  readonly download: number;
  readonly action: string;
}
export interface DismissMessage {
  readonly type: 'dismiss';
  readonly id: number;
  readonly reason: 'outside' | 'page' | 'escape' | 'resize' | 'key';
}
/** The input panel's box is `height` high now: the client shows the overlay in that box. */
export interface InputSizeMessage {
  readonly type: 'input_size';
  readonly id: number;
  readonly height: number;
}
/**
 * The agent pill's box in the client area: without the fog the client shows the
 * overlay in that box only. Sent when it changes.
 */
export interface PillBoxMessage {
  readonly type: 'pill_box';
  readonly id: number;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}
/**
 * The page has drawn a picture without the Space card `id`, which the client closed: it may hide
 * the overlay now without the card showing again when it is next shown.
 */
export interface SpaceCardGoneMessage {
  readonly type: 'space_card_gone';
  readonly id: number;
}
/** A tab search row's close button: `item` is the row's, as `choose` names it. */
export interface TabSearchCloseMessage {
  readonly type: 'tab_search_close';
  readonly id: number;
  readonly item: string;
}
/** A card of the group overview: its press (`select`) or its close button (`close`). */
export interface OverviewCardMessage {
  readonly type: 'overview_card';
  readonly id: number;
  readonly action: 'select' | 'close';
  readonly tab: number;
}
/** What the feedback form asks of the client besides its text. */
export type FeedbackFormAction =
  | 'draft'
  | 'send'
  | 'privacy'
  | 'terms'
  | 'choose'
  | 'paste'
  | 'paste_too_large'
  | 'remove'
  | 'show';
/**
 * The feedback form: the description as typed (`draft`), Send with the description and the
 * URL row, or one of the legal text's links (`privacy`, `terms`). `choose` (the file
 * dialog), `paste` with a pasted image's PNG in base64 (`data`), `paste_too_large` (one over
 * 10 MB, not sent), `remove` and `show` (in the file manager) of the row `attachment`.
 */
export interface FeedbackFormMessage {
  readonly type: 'feedback';
  readonly id: number;
  readonly action: FeedbackFormAction;
  readonly text: string;
  readonly url: string;
  readonly attachment?: string;
  readonly data?: string;
}
/** The overview's editor: the field's text, as typed (`draft`) or committed. */
export interface OverviewTitleMessage {
  readonly type: 'overview_title';
  readonly id: number;
  readonly action: 'draft' | 'commit';
  readonly text: string;
}
/** A colour of the overview's editor. */
export interface OverviewColorMessage {
  readonly type: 'overview_color';
  readonly id: number;
  readonly value: TabGroupColour;
}
export interface NoticeClosedMessage {
  readonly type: 'notice_closed';
  readonly id: number;
  /** "button": the dismiss cross; "action": the notice's own button. */
  readonly reason: 'timeout' | 'button' | 'action';
}
/** The toast of the row `download` ran out of time or was dismissed (the download stays). */
export interface ToastClosedMessage {
  readonly type: 'toast_closed';
  readonly id: number;
  readonly download: number;
  readonly reason: 'timeout' | 'dismiss';
}
/** A cell's pin toggle: the wanted state of the extension `extension`; the popup stays. */
export interface ExtensionPinMessage {
  readonly type: 'extension_pin';
  readonly id: number;
  readonly extension: string;
  readonly pinned: boolean;
}
/**
 * A cell's left click (`extension_action`) or right press (`extension_context`):
 * the pointer in the client area (this page's point plus its origin there).
 */
export interface ExtensionPressMessage {
  readonly type: 'extension_action' | 'extension_context';
  readonly id: number;
  readonly extension: string;
  readonly x: number;
  readonly y: number;
}
/**
 * The Settings row of the Website section was pressed: where
 * its menu opens, in the client area.
 */
export interface SiteSettingsMessage {
  readonly type: 'site_settings';
  readonly id: number;
  readonly x: number;
  readonly y: number;
}
/** The certificate row of the Website section was pressed. */
export interface SiteCertificateMessage {
  readonly type: 'site_certificate';
  readonly id: number;
}
/** The content blocking row of the Website section was pressed. */
export interface SiteContentBlockingMessage {
  readonly type: 'site_content_blocking';
  readonly id: number;
}
export type OverlayPageMessage =
  | SiteSettingsMessage
  | SiteCertificateMessage
  | SiteContentBlockingMessage
  | ExtensionPressMessage
  | ExtensionPinMessage
  | ToastClosedMessage
  | ChooseMessage
  | ButtonMessage
  | DismissMessage
  | NoticeClosedMessage
  | InputSizeMessage
  | PillBoxMessage
  | SpaceCardGoneMessage
  | OverviewCardMessage
  | TabSearchCloseMessage
  | OverviewTitleMessage
  | OverviewColorMessage
  | FeedbackFormMessage
  | OmniboxQueryMessage
  | OmniboxStopMessage
  | OmniboxDeleteMessage
  | DownloadActionMessage;

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}
function isId(value: unknown): value is number {
  return typeof value === 'number' && Number.isInteger(value) && value > 0;
}
function isCount(value: unknown): value is number {
  return typeof value === 'number' && Number.isInteger(value) && value >= 0;
}
function isInt(value: unknown): value is number {
  return typeof value === 'number' && Number.isInteger(value);
}
/** Anything but "on" and "off" is no row. */
function contentBlockingRow(value: unknown): ContentBlockingRow {
  return value === 'on' || value === 'off' ? value : '';
}
function isNumber(value: unknown): value is number {
  return typeof value === 'number' && Number.isFinite(value);
}

/** A box of four whole numbers, none below 0; anything else is null. */
function parseAnchorBox(value: unknown): AnchorBox | null {
  if (!isRecord(value)) return null;
  const { x, y, width, height } = value;
  if (!isCount(x) || !isCount(y) || !isCount(width) || !isCount(height)) return null;
  return { x, y, width, height };
}

/** A member that is absent is `fallback`; one of the wrong kind drops the message. */
function optionalString(value: unknown, fallback: string): string | null {
  if (value === undefined) return fallback;
  return typeof value === 'string' ? value : null;
}
function optionalBool(value: unknown, fallback: boolean): boolean | null {
  if (value === undefined) return fallback;
  return typeof value === 'boolean' ? value : null;
}

/** Far deeper than any menu; keeps a hostile message from recursing without end. */
const MAX_MENU_DEPTH = 16;

function parseEntry(value: unknown, depth: number): MenuEntry | null {
  if (!isRecord(value)) return null;
  if (value['separator'] === true) {
    return {
      id: '',
      label: '',
      icon: '',
      shortcut: '',
      copy: '',
      enabled: false,
      checked: false,
      separator: true,
      items: [],
    };
  }
  const { id, label } = value;
  const icon = optionalString(value['icon'], '');
  const shortcut = optionalString(value['shortcut'], '');
  const copy = optionalString(value['copy'], '');
  const enabled = optionalBool(value['enabled'], true);
  const checked = optionalBool(value['checked'], false);
  const critical = optionalBool(value['critical'], false);
  const pageUrl = optionalString(value['page_url'], '');
  const tooltip = optionalString(value['tooltip'], '');
  const swatch = optionalString(value['swatch'], '');
  const detail = optionalString(value['detail'], '');
  const agentImage = optionalString(value['agent_image'], '');
  if (
    agentImage === null ||
    pageUrl === null ||
    swatch === null ||
    detail === null ||
    tooltip === null ||
    typeof id !== 'string' ||
    typeof label !== 'string' ||
    icon === null ||
    shortcut === null ||
    copy === null ||
    enabled === null ||
    checked === null ||
    critical === null
  ) {
    return null;
  }
  let items: MenuEntry[] = [];
  if (value['items'] !== undefined) {
    // Submenus nest to any depth, as deep as MAX_MENU_DEPTH.
    if (depth >= MAX_MENU_DEPTH || !Array.isArray(value['items'])) return null;
    const parsed = parseEntries(value['items'] as unknown[], depth + 1);
    if (!parsed) return null;
    items = parsed;
  }
  return {
    id,
    label,
    icon,
    shortcut,
    copy,
    enabled,
    checked,
    separator: false,
    items,
    ...(critical ? { critical } : {}),
    ...(pageUrl === '' ? {} : { pageUrl }),
    ...(tooltip === '' ? {} : { tooltip }),
    ...(swatch === '' ? {} : { swatch }),
    ...(detail === '' ? {} : { detail }),
    ...(agentImage === '' ? {} : { agentImage }),
  };
}

function parseEntries(raw: readonly unknown[], depth: number): MenuEntry[] | null {
  const entries: MenuEntry[] = [];
  for (const item of raw) {
    const entry = parseEntry(item, depth);
    if (!entry) return null;
    entries.push(entry);
  }
  return entries;
}

function parseButtons(raw: unknown): DialogButtonData[] | null {
  if (!Array.isArray(raw)) return null;
  const buttons: DialogButtonData[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { id, label } = item;
    const isDefault = optionalBool(item['default'], false);
    const destructive = optionalBool(item['destructive'], false);
    if (
      typeof id !== 'string' ||
      typeof label !== 'string' ||
      isDefault === null ||
      destructive === null
    ) {
      return null;
    }
    buttons.push({ id, label, isDefault, destructive });
  }
  return buttons;
}

function parseChooserRows(raw: unknown): SpaceChooserRow[] | null {
  if (!Array.isArray(raw) || raw.length === 0) return null;
  const rows: SpaceChooserRow[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { id, name, icon, theme, current } = item;
    if (
      typeof id !== 'string' ||
      id === '' ||
      rows.some((row) => row.id === id) ||
      typeof name !== 'string' ||
      typeof icon !== 'string' ||
      typeof theme !== 'string' ||
      typeof current !== 'boolean'
    ) {
      return null;
    }
    rows.push({ id, name, icon, theme, current });
  }
  return rows;
}

function parseFeedbackRows(raw: unknown): FeedbackAttachmentRow[] | null {
  if (!Array.isArray(raw)) return null;
  const rows: FeedbackAttachmentRow[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { id, name, image, show } = item;
    if (
      typeof id !== 'string' ||
      id === '' ||
      typeof name !== 'string' ||
      typeof image !== 'boolean' ||
      typeof show !== 'boolean'
    ) {
      return null;
    }
    rows.push({ id, name, image, show });
  }
  return rows;
}

function parseEditorFolders(raw: unknown): EditorFolderData[] | null {
  if (!Array.isArray(raw) || raw.length === 0) return null;
  const folders: EditorFolderData[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { id, text, depth } = item;
    if (
      typeof id !== 'string' ||
      typeof text !== 'string' ||
      typeof depth !== 'number' ||
      !Number.isInteger(depth) ||
      depth < 0
    ) {
      return null;
    }
    folders.push({ id, text, depth });
  }
  return folders;
}

function parseEditorPanes(raw: unknown): EditorPaneData[] | null {
  if (!Array.isArray(raw) || raw.length === 0) return null;
  const panes: EditorPaneData[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { name, url } = item;
    const nameLabel = item['name_label'];
    const urlLabel = item['url_label'];
    const namePlaceholder = item['name_placeholder'];
    const urlPlaceholder = item['url_placeholder'];
    const nameRequired = item['name_required'];
    const urlRequired = item['url_required'];
    if (
      typeof name !== 'string' ||
      typeof url !== 'string' ||
      typeof nameLabel !== 'string' ||
      typeof urlLabel !== 'string' ||
      typeof namePlaceholder !== 'string' ||
      typeof urlPlaceholder !== 'string' ||
      typeof nameRequired !== 'boolean' ||
      typeof urlRequired !== 'boolean'
    ) {
      return null;
    }
    panes.push({
      name,
      url,
      nameLabel,
      urlLabel,
      namePlaceholder,
      urlPlaceholder,
      nameRequired,
      urlRequired,
    });
  }
  return panes;
}

function parseOpen(value: Record<string, unknown>): OverlayClientMessage | null {
  const { id, kind } = value;
  if (!isId(id)) return null;
  if (kind === 'menu') {
    const { x, y } = value;
    if (!isInt(x) || !isInt(y) || !Array.isArray(value['items'])) return null;
    const items = parseEntries(value['items'] as unknown[], 0);
    const { over } = value;
    if (!items || (over !== undefined && !isId(over))) return null;
    return over === undefined
      ? { type: 'open_menu', id, x, y, items }
      : { type: 'open_menu', id, x, y, items, over };
  }
  if (kind === 'dialog') {
    const { title, body } = value;
    const buttons = parseButtons(value['buttons']);
    if (typeof title !== 'string' || typeof body !== 'string' || !buttons) return null;
    let field: OpenDialogMessage['field'] = null;
    if (value['field'] !== undefined) {
      const raw = value['field'];
      if (!isRecord(raw) || typeof raw['value'] !== 'string') return null;
      const selectAll = optionalBool(raw['select_all'], true);
      if (selectAll === null) return null;
      const placeholder = optionalString(raw['placeholder'], '');
      if (placeholder === null) return null;
      field = { value: raw['value'], selectAll, placeholder };
    }
    let checkbox: OpenDialogMessage['checkbox'] = null;
    if (value['checkbox'] !== undefined) {
      const raw = value['checkbox'];
      if (!isRecord(raw) || typeof raw['label'] !== 'string') return null;
      checkbox = { label: raw['label'] };
    }
    const theme = value['theme'];
    if (theme !== undefined && typeof theme !== 'string') return null;
    return {
      type: 'open_dialog',
      id,
      title,
      body,
      buttons,
      theme: theme ?? null,
      field,
      checkbox,
    };
  }
  if (kind === 'input') {
    const { text, x, y, width } = value;
    const placeholder = optionalString(value['placeholder'], '');
    const keywordSpace = optionalBool(value['keyword_space'], false);
    if (
      typeof text !== 'string' ||
      placeholder === null ||
      keywordSpace === null ||
      !isInt(x) ||
      !isInt(y) ||
      !isCount(width)
    ) {
      return null;
    }
    return { type: 'open_input', id, text, placeholder, x, y, width, keywordSpace };
  }
  if (kind === 'downloads') {
    const { x, y, max_height, json } = value;
    const fill = optionalBool(value['fill'], false);
    if (
      !isInt(x) ||
      !isInt(y) ||
      !isCount(max_height) ||
      typeof json !== 'string' ||
      fill === null
    ) {
      return null;
    }
    return { type: 'open_downloads_panel', id, x, y, maxHeight: max_height, fill, json };
  }
  if (kind === 'extensions') {
    const { x, y, max_height, json, site, certificate, content_blocking } = value;
    if (!isInt(x) || !isInt(y) || !isCount(max_height) || typeof json !== 'string') return null;
    if (site !== undefined && typeof site !== 'string') return null;
    if (certificate !== undefined && typeof certificate !== 'string') return null;
    return {
      type: 'open_extensions_panel',
      id,
      x,
      y,
      maxHeight: max_height,
      site: site ?? '',
      certificate: certificate ?? '',
      contentBlocking: contentBlockingRow(content_blocking),
      json,
    };
  }
  if (kind === 'icon_picker') {
    const { x, y, selected, reset } = value;
    if (!isInt(x) || !isInt(y) || typeof selected !== 'string') return null;
    if (reset !== undefined && typeof reset !== 'boolean') return null;
    return { type: 'open_icon_picker_panel', id, x, y, selected, reset: reset === true };
  }
  if (kind === 'theme_picker') {
    const { x, y, selected } = value;
    if (!isInt(x) || !isInt(y) || typeof selected !== 'string') return null;
    return { type: 'open_theme_picker_panel', id, x, y, selected };
  }
  if (kind === 'tab_search') {
    const { hint, json, anchor } = value;
    if (typeof hint !== 'string' || typeof json !== 'string') return null;
    if (anchor === undefined) return { type: 'open_tab_search', id, hint, json };
    const box = parseAnchorBox(anchor);
    return box ? { type: 'open_tab_search', id, hint, json, anchor: box } : null;
  }
  if (kind === 'space_chooser') {
    const { theme } = value;
    const items = parseChooserRows(value['items']);
    if (typeof theme !== 'string' || !items) return null;
    return { type: 'open_space_chooser', id, theme, items };
  }
  if (kind === 'editor') {
    const { title, subtitle, cancel, save } = value;
    const iconUrl = value['icon_url'];
    const panes = parseEditorPanes(value['panes']);
    if (
      typeof iconUrl !== 'string' ||
      typeof title !== 'string' ||
      typeof subtitle !== 'string' ||
      typeof cancel !== 'string' ||
      typeof save !== 'string' ||
      !panes
    ) {
      return null;
    }
    const editor = {
      type: 'open_editor',
      id,
      iconUrl,
      title,
      subtitle,
      panes,
      cancel,
      save,
    } as const;
    if (!('folders' in value)) return editor;
    // A folder choice is whole or the message is dropped.
    const folderLabel = value['folder_label'];
    const folders = parseEditorFolders(value['folders']);
    const { folder } = value;
    if (
      typeof folderLabel !== 'string' ||
      !folders ||
      typeof folder !== 'string' ||
      !folders.some((entry) => entry.id === folder)
    ) {
      return null;
    }
    const base = { ...editor, folderLabel, folders, folder };
    if (!('new_folder' in value)) return base;
    // The new folder entry is whole too.
    const page = value['new_folder'];
    if (!isRecord(page)) return null;
    const { entry, title: pageTitle, subtitle: pageSubtitle, label, placeholder } = page;
    if (
      typeof entry !== 'string' ||
      typeof pageTitle !== 'string' ||
      typeof pageSubtitle !== 'string' ||
      typeof label !== 'string' ||
      typeof placeholder !== 'string'
    ) {
      return null;
    }
    return {
      ...base,
      newFolder: { entry, title: pageTitle, subtitle: pageSubtitle, label, placeholder },
    };
  }
  if (kind === 'feedback') {
    const { description, url } = value;
    const attachments = parseFeedbackRows(value['attachments']);
    if (typeof description !== 'string' || typeof url !== 'string' || !attachments) return null;
    return { type: 'open_feedback', id, description, url, attachments };
  }
  if (kind === 'toasts') {
    const { x, y, json } = value;
    if (!isInt(x) || !isInt(y) || typeof json !== 'string') return null;
    return { type: 'open_toasts', id, x, y, json };
  }
  if (kind === 'fog') {
    const { x, y, width, height, theme, transparent } = value;
    if (!isInt(x) || !isInt(y) || !isCount(width) || !isCount(height)) return null;
    if (typeof theme !== 'string' || typeof transparent !== 'boolean') return null;
    return { type: 'open_fog', id, x, y, width, height, theme, transparent };
  }
  if (kind === 'agent_pill') {
    const { x, y, width, height, name, mark, caption, error, user, minimised } = value;
    if (!isInt(x) || !isInt(y) || !isCount(width) || !isCount(height)) return null;
    if (typeof name !== 'string' || typeof caption !== 'string') return null;
    if (mark !== 'terminal' && !isAgentImage(mark)) return null;
    if (typeof error !== 'boolean' || typeof user !== 'boolean') return null;
    if (typeof minimised !== 'boolean') return null;
    return {
      type: 'open_agent_pill',
      id,
      x,
      y,
      width,
      height,
      name,
      mark,
      caption,
      error,
      user,
      minimised,
    };
  }
  if (kind === 'handoff_card') {
    const { x, y, width, height, body } = value;
    if (!isInt(x) || !isInt(y) || !isCount(width) || !isCount(height)) return null;
    if (typeof body !== 'string') return null;
    return { type: 'open_handoff_card', id, x, y, width, height, body };
  }
  if (kind === 'space_card') {
    const { x, y, name, profile, index, accent, dark } = value;
    if (!isInt(x) || !isInt(y) || !isCount(index)) return null;
    if (typeof name !== 'string' || typeof profile !== 'string') return null;
    if (typeof accent !== 'string' || !/^#[0-9a-fA-F]{6}$/.test(accent)) return null;
    if (typeof dark !== 'boolean') return null;
    return { type: 'open_space_card', id, x, y, name, profile, index, accent, dark };
  }
  if (kind === 'group_overview') {
    const { x, y, width, height, group, name, title, color, cards } = value;
    if (!isInt(x) || !isInt(y) || !isCount(width) || !isCount(height)) return null;
    if (typeof group !== 'string' || group === '' || typeof name !== 'string') return null;
    if (typeof title !== 'string' || !(TAB_GROUP_COLOURS as readonly unknown[]).includes(color)) {
      return null;
    }
    if (!Array.isArray(cards)) return null;
    const read: OverviewCard[] = [];
    for (const card of cards as unknown[]) {
      if (!isRecord(card)) return null;
      const { tab, title: cardTitle, url, favicon, picture, split = '' } = card;
      if (!isId(tab) || typeof cardTitle !== 'string' || typeof url !== 'string') return null;
      if (!isCount(favicon) || !isCount(picture) || typeof split !== 'string') return null;
      read.push({ tab, title: cardTitle, url, favicon, picture, split });
    }
    return {
      type: 'open_group_overview',
      id,
      x,
      y,
      width,
      height,
      group,
      name,
      title,
      color: color as TabGroupColour,
      cards: read,
    };
  }
  if (kind === 'notice') {
    const { text, action, timeout_ms, x, y } = value;
    if (typeof text !== 'string' || !isCount(timeout_ms) || !isInt(x) || !isInt(y)) return null;
    if (action !== undefined && (typeof action !== 'string' || action === '')) return null;
    const label = action === undefined ? {} : { action };
    return { type: 'open_notice', id, text, ...label, timeoutMs: timeout_ms, x, y };
  }
  return null;
}

/**
 * Reads one message from the client. Everything arrives as `unknown`; null
 * means the message was dropped (not a string, not JSON, wrong version,
 * unknown type or kind, a known member malformed).
 */
export function parseOverlayClientMessage(raw: unknown): OverlayClientMessage | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== PROTOCOL_VERSION) return null;
  switch (value['type']) {
    case 'open':
      return parseOpen(value);
    case 'close':
      return isId(value['id']) ? { type: 'close', id: value['id'] } : null;
    case 'omnibox_results': {
      const { id, json } = value;
      return isId(id) && typeof json === 'string' ? { type: 'omnibox_results', id, json } : null;
    }
    case 'feedback_state': {
      const { id, submitting, error } = value;
      return isId(id) && typeof submitting === 'boolean' && typeof error === 'string'
        ? { type: 'feedback_state', id, submitting, error }
        : null;
    }
    case 'feedback_attachments': {
      const { id, error } = value;
      const attachments = parseFeedbackRows(value['attachments']);
      return isId(id) && attachments && typeof error === 'string'
        ? { type: 'feedback_attachments', id, attachments, error }
        : null;
    }
    case 'tab_search_closed': {
      const { id, item } = value;
      return isId(id) && typeof item === 'string' ? { type: 'tab_search_closed', id, item } : null;
    }
    case 'downloads_rows': {
      const { id, json } = value;
      return isId(id) && typeof json === 'string' ? { type: 'downloads_rows', id, json } : null;
    }
    case 'extensions_list': {
      const { id, json } = value;
      return isId(id) && typeof json === 'string' ? { type: 'extensions_list', id, json } : null;
    }
    case 'extensions_site': {
      const { id, site, certificate, content_blocking } = value;
      if (!isId(id) || typeof site !== 'string') return null;
      if (certificate !== undefined && typeof certificate !== 'string') return null;
      return {
        type: 'extensions_site',
        id,
        site,
        certificate: certificate ?? '',
        contentBlocking: contentBlockingRow(content_blocking),
      };
    }
    case 'agent_cursor': {
      const { x, y } = value;
      return isNumber(x) && isNumber(y) ? { type: 'agent_cursor', x, y } : null;
    }
    case 'agent_effect': {
      const { kind, x, y, w, h, dy } = value;
      if (kind !== 'click' && kind !== 'type' && kind !== 'scroll') return null;
      if (!isNumber(x) || !isNumber(y)) return null;
      if ((w === undefined) !== (h === undefined)) return null;
      if (w !== undefined && (!isNumber(w) || !isNumber(h))) return null;
      if (dy !== undefined && !isNumber(dy)) return null;
      return {
        type: 'agent_effect',
        kind,
        x,
        y,
        ...(w !== undefined && isNumber(h) ? { w, h } : {}),
        ...(dy !== undefined ? { dy } : {}),
      };
    }
    case 'layout': {
      const { x, y } = value;
      return isInt(x) && isInt(y) ? { type: 'layout', x, y } : null;
    }
    case 'shell': {
      const { shell, mode, space } = value;
      if (!isId(shell) || (mode !== undefined && mode !== 'incognito')) return null;
      if (space !== undefined && space !== 'incognito') return null;
      return { type: 'shell', shell, ...(mode ? { mode } : {}), ...(space ? { space } : {}) };
    }
    default:
      return null;
  }
}

/** The JSON text of an overlay page -> client message, version first. */
export function encodeOverlayMessage(message: OverlayPageMessage): string {
  return JSON.stringify({ v: PROTOCOL_VERSION, ...message });
}
