// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useMemo, useRef, useState, type RefObject } from 'react';
import { AddressRow } from './AddressRow';
import { askAreaMenu } from './area-menu';
import { CreateSpaceForm } from './CreateSpaceForm';
import { ExtensionShelf } from './ExtensionShelf';
import { useFocusRing } from './focus-ring';
import type { CreateDraft } from './create-draft';
import { toggleFits } from './head-row';
import { MenuProfileDialog } from './MenuProfileDialog';
import { NavButtons } from './NavButtons';
import { SearchTabsButton } from './SearchTabsButton';
import { SidebarToggleButton } from './SidebarToggleButton';
import { NotificationCard } from './NotificationCard';
import { PinnedGrid } from './PinnedGrid';
import { keepPageKeyboard } from './press-keyboard';
import { SidebarFooter } from './SidebarFooter';
import { SpaceStrip, type CardLook } from './SpaceStrip';
import { t } from './i18n';
import { TabList } from './TabList';
import { WindowButtons } from './WindowButtons';
import {
  PROTOCOL_VERSION,
  type PlaceholderState,
  type ClientStore,
  type FrameState,
  type Versions,
} from '../bridge';

/** The gap between the header's rows (Mac SidebarHeaderView.swift:47-51). */
const SPACE_ROW_GAP = 8;

/** The step of an arrow key on the edge, in DIPs. */
const KEY_STEP = 16;

function clampWidth(width: number, minWidth: number, maxWidth: number): number {
  return Math.min(Math.max(Math.round(width), minWidth), maxWidth);
}

interface ResizeEdgeProps {
  /** The width a drag gives the sidebar, from its press on; null: the drag ended. */
  readonly onDrag: (width: number | null) => void;
  readonly client: ClientStore;
  readonly root: React.RefObject<HTMLElement | null>;
  readonly width: number;
  /** The narrowest width the client allows (the head row's window buttons). */
  readonly minWidth: number;
  /**
   * The widest the window allows: 500, less where the page area keeps its 200 (Mac
   * ShellSplitGeometry.swift:35-38).
   */
  readonly maxWidth: number;
  /** The create form is open: the edge does not take the keyboard. */
  readonly inert?: boolean;
}

/**
 * The sidebar's draggable edge. A drag moves the sidebar in the pointer's
 * frame (a direct style write: the layout the framework follows must not wait
 * for the client) and tells the client the final width when it ends. The
 * keyboard goes through the client like any other intent.
 */
function ResizeEdge({ client, root, width, minWidth, maxWidth, inert, onDrag }: ResizeEdgeProps) {
  const dragging = useRef(false);

  const onPointerDown = (event: React.PointerEvent) => {
    const shell = root.current;
    if (event.button !== 0 || !shell || dragging.current) return;
    event.preventDefault();
    dragging.current = true;
    // The sidebar's own left edge: revealed over the web content it stands off the window's.
    const left = event.currentTarget.closest('.sidebar')?.getBoundingClientRect().left ?? 0;
    let latest = width;
    onDrag(latest);
    const move = (moved: PointerEvent) => {
      latest = clampWidth(moved.clientX - left, minWidth, maxWidth);
      shell.style.setProperty('--sidebar-width', `${String(latest)}px`);
      onDrag(latest);
    };
    const up = () => {
      document.removeEventListener('pointermove', move);
      document.removeEventListener('pointerup', up);
      dragging.current = false;
      onDrag(null);
      if (latest !== width) client.send({ type: 'set_sidebar_width', width: latest });
    };
    document.addEventListener('pointermove', move);
    document.addEventListener('pointerup', up);
  };

  const onKeyDown = (event: React.KeyboardEvent) => {
    const step = event.key === 'ArrowRight' ? KEY_STEP : event.key === 'ArrowLeft' ? -KEY_STEP : 0;
    if (step === 0) return;
    event.preventDefault();
    const next = clampWidth(width + step, minWidth, maxWidth);
    // A step the window leaves no room for chooses nothing: the stored width stays.
    if (next !== width) client.send({ type: 'set_sidebar_width', width: next });
  };

  return (
    <div
      className="resize-edge"
      role="slider"
      aria-orientation="vertical"
      aria-label={t('linux.app.sidebar.widthSlider')}
      aria-valuemin={minWidth}
      aria-valuemax={maxWidth}
      aria-valuenow={width}
      tabIndex={0}
      inert={inert}
      onPointerDown={onPointerDown}
      onKeyDown={onKeyDown}
    />
  );
}

/**
 * What the client link looks like, for the tools that read the document: not
 * drawn, no room taken, not exposed to assistive technology (Mac
 * has no such line).
 */
function ClientLinkStatus({
  versions,
  placeholder,
}: {
  readonly versions: Versions | undefined;
  readonly placeholder: PlaceholderState | undefined;
}) {
  const parts = versions
    ? [
        `framework ABI ${String(versions.framework_abi)}`,
        `shell ABI ${String(versions.shell_abi)}`,
        `protocol ${String(PROTOCOL_VERSION)}`,
        'hello answered',
      ]
    : ['waiting for the client'];
  if (placeholder) parts.push(`placeholder mode: ${placeholder.active ? 'on' : 'off'}`);
  return (
    <div role="status" aria-label={t('linux.app.sidebar.clientLinkStatus')} hidden>
      {parts.join(' / ')}
    </div>
  );
}

interface SidebarProps extends Omit<ResizeEdgeProps, 'onDrag'> {
  readonly versions: Versions | undefined;
  readonly placeholder: PlaceholderState | undefined;
  /** The create form's draft; null while the form is closed. */
  readonly draft: CreateDraft | null;
  readonly onOpenForm: () => void;
  readonly onChangeDraft: (draft: CreateDraft) => void;
  readonly onCloseForm: () => void;
  /** The window's frame; undefined until the client has told it. */
  readonly frame: FrameState | undefined;
  /**
   * The window takes part in Spaces (false for an incognito window): the Space strip, the
   * New Space form and the extension shelf (Mac participatesInSpaces, BrowserState.swift:643-649).
   */
  readonly inSpaces?: boolean;
  /**
   * What it shows keeps profile data (false for an incognito window and an Incognito Space):
   * the pinned grid and the bookmark section (Mac isIncognito, BrowserState.swift:631-636).
   */
  readonly keepsData?: boolean;
  /** The colours of the Space strip's hover card (the window's). */
  readonly cardLook?: CardLook;
  /**
   * The Balanced layout: back, forward and reload are in the web header, the head row
   * has the Search Tabs button at its end instead (Mac SidebarHeaderView.swift:1012-1034).
   */
  readonly balanced?: boolean;
  /**
   * The pinned extension icons do not fit the address bar and are above the pinned tabs, and
   * the bar's row (in this sidebar in Performance, in the web header in Balanced).
   */
  readonly iconsMoved: boolean;
  readonly addressRow: RefObject<HTMLDivElement | null>;
  /**
   * The footer's downloads button: the window's one "..." button (here in Performance, in the
   * web header in Balanced) answers Ctrl+J's popup anchor from it. Owned by the App.
   */
  readonly footerDownloads: RefObject<HTMLButtonElement | null>;
  /**
   * The sidebar is hidden, 0 wide (shell.css). It takes no pointer
   * and no keyboard, has no resize edge, and its leading window buttons and its footer's
   * downloads button are not the window's (the web header has the buttons and "..." the popup).
   */
  readonly hidden?: boolean;
  /** A drag of the sidebar's edge began or ended. */
  readonly onEdgeDrag?: (dragging: boolean) => void;
}

/**
 * The regions of Mac's Performance sidebar, top to bottom (05-mac-ui-baseline
 * section 1): header (navigation row, Space strip 32 high, address bar 32
 * high), the extensions that do not fit the address bar, pinned tabs, tab list,
 * an agent's notification card, and the bottom bar (SidebarFooter).
 */
export function Sidebar({
  client,
  root,
  width,
  minWidth,
  maxWidth,
  versions,
  placeholder,
  draft,
  onOpenForm,
  onChangeDraft,
  onCloseForm,
  frame,
  inSpaces = true,
  keepsData = true,
  cardLook,
  balanced = false,
  iconsMoved,
  addressRow,
  footerDownloads,
  hidden = false,
  onEdgeDrag,
}: SidebarProps) {
  // The form covers the sidebar from just under the Space strip.
  const spacesRow = useRef<HTMLDivElement>(null);
  const formLayer = useRef<HTMLDivElement>(null);
  const [formTop, setFormTop] = useState(0);
  const open = draft !== null;
  // The menu of the empty tab area: a tab row has its own menu, so
  // what this takes is the empty area. A listener, not a React prop:
  // the region is a landmark, not a control.
  const tabsArea = useRef<HTMLElement>(null);
  useEffect(() => {
    const region = tabsArea.current;
    if (!region) return;
    // A row has its own menu and its own hand-back (React handles it above
    // this listener).
    const onRow = (event: MouseEvent) =>
      event.target instanceof Element &&
      event.target.closest('[role="tab"], [role="treeitem"]') !== null;
    // Mac's outline returns its menu for a right press anywhere in it
    // and makes nothing first responder (SideBarOutlineView.swift:403-408;
    // the middle press does not call super, :557-571). Mouse down comes
    // before contextmenu, so the keyboard is handed back before area_menu.
    const onDown = (event: MouseEvent) => {
      if (!onRow(event)) keepPageKeyboard(client, event);
    };
    const onMenu = (event: MouseEvent) => {
      if (!onRow(event)) askAreaMenu(client, event);
    };
    region.addEventListener('mousedown', onDown);
    region.addEventListener('contextmenu', onMenu);
    return () => {
      region.removeEventListener('mousedown', onDown);
      region.removeEventListener('contextmenu', onMenu);
    };
  }, [client]);
  // What the form covers does not take the keyboard, and Tab stays in
  // the Space strip and the form (the navigation row above stays usable with
  // the pointer).
  const ring = useMemo(() => [spacesRow, formLayer], []);
  useFocusRing(open, ring);
  useLayoutEffect(() => {
    const row = spacesRow.current;
    if (open && row) setFormTop(row.offsetTop + row.offsetHeight + SPACE_ROW_GAP);
  }, [open, width]);
  // While its edge is dragged the sidebar's width is not in `width` yet.
  const windowButtons = frame && !frame.system && !frame.fullscreen ? frame.leading.length : 0;
  const [dragFits, setDragFits] = useState<boolean | null>(null);
  const toggleShown = dragFits ?? toggleFits(width, windowButtons);
  const onDrag = (dragged: number | null) => {
    setDragFits(dragged === null ? null : toggleFits(dragged, windowButtons));
    onEdgeDrag?.(dragged !== null);
  };
  return (
    <aside className="sidebar" aria-label={t('linux.app.sidebar.regionName')} inert={hidden}>
      <section
        className="header"
        aria-label={t('linux.app.sidebar.headerRegionName')}
        data-layout={balanced ? 'balanced' : 'performance'}
      >
        <div
          className="row navigation"
          role="group"
          aria-label={t('linux.app.sidebar.navigationRegionName')}
        >
          {frame && !(hidden && balanced) && (
            <WindowButtons client={client} frame={frame} side="leading" />
          )}
          {balanced ? (
            // "..." is at the web header's right end in Balanced; the sidebar toggle
            // leads the row.
            <>
              <SidebarToggleButton client={client} />
              <SearchTabsButton client={client} />
            </>
          ) : (
            <>
              {toggleShown && <SidebarToggleButton client={client} />}
              <NavButtons client={client} footerDownloads={footerDownloads} />
            </>
          )}
        </div>
        {inSpaces && (
          <div
            className="row spaces"
            role="group"
            aria-label={t('linux.app.spaces.regionName')}
            ref={spacesRow}
          >
            <SpaceStrip
              client={client}
              draft={draft}
              onAdd={onOpenForm}
              {...(cardLook ? { cardLook } : {})}
            />
          </div>
        )}
        {/* Balanced: the bar is in the web header. */}
        {!balanced && (
          <AddressRow client={client} rowRef={addressRow} moved={iconsMoved} inactive={open} />
        )}
      </section>
      {inSpaces && <ExtensionShelf client={client} moved={iconsMoved} inert={open} />}
      {keepsData && <PinnedGrid client={client} inert={open} />}
      <section
        className="tabs"
        aria-label={t('linux.app.sidebar.tabsRegionName')}
        inert={open}
        ref={tabsArea}
      >
        <TabList client={client} showBookmarks={keepsData} />
      </section>
      {/* Under the tab list, which gives up the height (Mac SidebarViewController.swift:1050-1075). */}
      <NotificationCard client={client} covered={open} />
      {/* The bottom bar, 8 above the sidebar's end (Mac SidebarViewController.swift:1072-1084). */}
      <SidebarFooter
        client={client}
        covered={open}
        {...(hidden ? {} : { downloadsRef: footerDownloads })}
      />
      {draft && inSpaces && (
        <div
          ref={formLayer}
          className="create-space-overlay"
          style={{ top: formTop }}
          data-keeps-keyboard=""
        >
          <CreateSpaceForm
            client={client}
            draft={draft}
            onChange={onChangeDraft}
            onClose={onCloseForm}
          />
        </div>
      )}
      {!draft && inSpaces && <MenuProfileDialog client={client} />}
      <ClientLinkStatus versions={versions} placeholder={placeholder} />
      {!hidden && (
        <ResizeEdge
          client={client}
          root={root}
          width={width}
          minWidth={minWidth}
          maxWidth={maxWidth}
          inert={open}
          onDrag={onDrag}
        />
      )}
    </aside>
  );
}
