// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useCallback,
  useEffect,
  useLayoutEffect,
  useRef,
  useState,
  useSyncExternalStore,
} from 'react';
import { SIDEBAR_MIN_WIDTH, type ClientStore, type ShellState } from '../bridge';
import { swallowContextMenu } from '../context-menu';
import { t } from './i18n';
import { newDraft, type CreateDraft } from './create-draft';
import { usePanelPressKeyboard } from './panel-keyboard';
import { useOverviewEscape } from './overview-escape';
import { useCopyUrl } from './use-copy-url';
import { Sidebar } from './Sidebar';
import { SidebarToggleButton } from './SidebarToggleButton';
import { sidebarMaxWidth, sidebarShownWidth } from './sidebar-fit';
import { AddressRow } from './AddressRow';
import { usePinnedIconsMoved } from './extension-placement';
import { surfaceOverlay } from './header-colour';
import { HeaderTrailing } from './HeaderTrailing';
import { NavigationButtons } from './NavigationButtons';
import { islandColours, type IslandColours } from './island-colours';
import { splitStyle, type SplitStyle } from './split-style';
import { useSystemAppearance } from './system-appearance';
import { useSidebarCover } from './use-sidebar-cover';
import { WebHeader } from './WebHeader';
import { WindowButtons } from './WindowButtons';
import { findTheme, incognitoVariables, themeVariables } from './themes';
import { ForcedDark, useForcedDarkDocument } from '../shared/forced-dark';

interface AppProps {
  readonly client: ClientStore;
}

/** Until the client has told the width (Mac keeps a user default and no fixed one). */
const DEFAULT_SIDEBAR_WIDTH = 240;

/**
 * Tells the client where the web content goes. Read in the callback that
 * sees the change: a ResizeObserver callback runs after layout and before
 * paint, in the frame that moved the area, so the framework moves the Browser
 * with the page (the phi-linux-ui skill, "Frame-synced work").
 */
function useContentRect(
  client: ClientStore,
  content: React.RefObject<HTMLElement | null>,
  webHeader: boolean,
): void {
  const reportNow = useRef<(() => void) | null>(null);
  useEffect(() => {
    const element = content.current;
    if (!element) return;
    let last = '';
    const report = () => {
      const box = element.getBoundingClientRect();
      const x = Math.round(box.left);
      const y = Math.round(box.top);
      const width = Math.round(box.width);
      const height = Math.round(box.height);
      const key = `${String(x)},${String(y)},${String(width)},${String(height)}`;
      if (width <= 0 || height <= 0 || key === last) return;
      last = key;
      client.send({ type: 'content_rect', x, y, width, height });
    };
    reportNow.current = report;
    report();
    const observer = new ResizeObserver(report);
    observer.observe(element);
    window.addEventListener('resize', report);
    return () => {
      reportNow.current = null;
      observer.disconnect();
      window.removeEventListener('resize', report);
    };
  }, [client, content]);
  // The web header moves the area's top: told in the
  // commit that adds or removes it, before paint, not only when its size
  // happens to change.
  useLayoutEffect(() => {
    reportNow.current?.();
  }, [webHeader]);
}

/**
 * Tells the client the corner island's colours, once for
 * each change: the framework paints them on the island over the web page.
 */
function useIslandColours(client: ClientStore, colours: IslandColours): void {
  const { ground, glyph, hover } = colours;
  // The effect runs again for a new client too; the client is told only
  // colours that differ from the last ones sent (protocol/README.md).
  const last = useRef('');
  useEffect(() => {
    const key = `${ground},${glyph},${hover}`;
    if (key === last.current) return;
    last.current = key;
    client.send({ type: 'island_colors', ground, glyph, hover });
  }, [client, ground, glyph, hover]);
}

/**
 * Tells the client the split view's colours, once for each
 * change of the colours or of the current Space `space`: the framework paints
 * a split's ring, divider and corners with them. The client keeps them for
 * the Space that is current as the message arrives, so a Space of the same
 * colours as the one before it (also one the New Space form just made, whose
 * colours were previewed under the old Space) is told them too.
 */
function useSplitStyle(client: ClientStore, space: string | undefined, style: SplitStyle): void {
  const { focus, background, divider, border } = style;
  const last = useRef('');
  useEffect(() => {
    const key = `${space ?? ''},${focus},${background},${divider},${border}`;
    if (key === last.current) return;
    last.current = key;
    client.send({ type: 'split_style', focus, background, divider, border });
  }, [client, space, focus, background, divider, border]);
}

/**
 * The window title, which the framework takes from this document's title: the
 * active tab's title (its address while it has none), the Space name in
 * placeholder mode or while there is no tab, "Phi" without a Space. Mac
 * retitleShell (SpaceManager.swift:10324-10335).
 */
function windowTitle(state: ShellState): string {
  const spaceName =
    state.spaces?.items.find((space) => space.id === state.spaces?.current)?.name ?? 'Phi';
  if (state.placeholder?.active === true) return spaceName;
  // The nav slice is the active tab's whatever kind it is; the normal list
  // alone misses a pinned or bookmark tab.
  const active = state.nav ?? state.tabs?.items.find((tab) => tab.active);
  if (!active || active.url === '') return spaceName;
  return active.title !== '' ? active.title : active.url;
}

/** The window's width, which the shell page fills; 0 before it is laid out. */
function windowWidth(): number {
  return window.innerWidth;
}

/** The sidebar's shown width for the client's sidebar slice in a window `container` wide. */
function shownWidth(sidebar: ShellState['sidebar'], container: number): number {
  return sidebarShownWidth({
    stored: sidebar?.width ?? DEFAULT_SIDEBAR_WIDTH,
    container,
    minWidth: sidebar?.min_width ?? SIDEBAR_MIN_WIDTH,
  });
}

function prefersReducedMotion(): boolean {
  return (
    typeof window.matchMedia === 'function' &&
    window.matchMedia('(prefers-reduced-motion: reduce)').matches
  );
}

interface SidebarLook {
  readonly hidden: boolean;
  /** Hidden, but shown over the web content: its width does not move when it is docked. */
  readonly revealed: boolean;
  readonly balanced: boolean;
  /** The client has told the sidebar slice. */
  readonly known: boolean;
  readonly fullscreen: boolean;
}

/**
 * Whether the sidebar's width is in a toggle's transition (Mac animates a
 * toggle, PhiSplitView.swift:88-92, and none with reduced motion, ShellSplitViewController.
 * swift:207, :212-213): from the render that hides or shows it, when only that changed in a
 * window that had its slice and shows its sidebar (not the first state of a new or restored
 * window, not a layout switch, not under a fullscreen page), until the width's transition ends
 * or is cancelled (`end`, so that no later drag or key step animates). Derived in the render (the attribute lands with the state it animates to, so that
 * the browser starts the transition); not a timer.
 */
function useSidebarFlight(look: SidebarLook): [boolean, () => void] {
  const [seen, setSeen] = useState(look);
  const [flying, setFlying] = useState(false);
  if (
    seen.hidden !== look.hidden ||
    seen.revealed !== look.revealed ||
    seen.balanced !== look.balanced ||
    seen.known !== look.known ||
    seen.fullscreen !== look.fullscreen
  ) {
    setSeen(look);
    setFlying(
      seen.hidden !== look.hidden &&
        !seen.revealed &&
        seen.balanced === look.balanced &&
        seen.known &&
        look.known &&
        !seen.fullscreen &&
        !look.fullscreen &&
        !prefersReducedMotion(),
    );
  }
  const end = useCallback(() => {
    setFlying(false);
  }, []);
  return [flying, end];
}

function subscribeResize(notify: () => void): () => void {
  window.addEventListener('resize', notify);
  return () => {
    window.removeEventListener('resize', notify);
  };
}

export function App({ client }: AppProps) {
  const root = useRef<HTMLDivElement>(null);
  const content = useRef<HTMLElement>(null);
  const state = useSyncExternalStore(client.subscribe, client.getState);
  const minWidth = state.sidebar?.min_width ?? SIDEBAR_MIN_WIDTH;
  // The client's width is the stored one; the sidebar shows what the window leaves after
  // the page area's minimum (Mac ShellSplitGeometry.swift:8-15). The page fills the window.
  const shellWidth = useSyncExternalStore(subscribeResize, windowWidth);
  const width = shownWidth(state.sidebar, shellWidth);
  const maxWidth = sidebarMaxWidth(shellWidth, minWidth);
  // An incognito window belongs to no Space and is dark.
  const incognito = state.window?.mode === 'incognito';

  // The create form's draft while the form is open. The window shows its
  // theme while it is (Mac previews the selection on the sidebar,
  // CreateSpacePanel.swift:98-103) and the Space's own after.
  const [draft, setDraft] = useState<CreateDraft | null>(null);
  const currentSpace = state.spaces?.items.find((space) => space.id === state.spaces?.current);
  // The window's two questions (client window_answers.h): an incognito window
  // takes part in no Space and keeps nothing; an Incognito Space as the
  // current Space takes part in Spaces and keeps nothing,
  // and so does an agent task's Space (Mac BrowserState.swift:
  // 896-905).
  const inSpaces = !incognito;
  const inIncognitoSpace = currentSpace?.kind === 'incognito';
  const keepsData = inSpaces && !inIncognitoSpace && currentSpace?.kind !== 'agent';
  // The third: Phi's own UI is dark, whatever the system says, for an
  // incognito window and for an Incognito Space (Mac BrowserThemeContext.swift:
  // 39-49, theme .incognito with the dark appearance;
  // what Chromium draws follows the system).
  const dark = incognito || inIncognitoSpace;
  useForcedDarkDocument(dark);
  const colours = findTheme(draft?.theme ?? currentSpace?.theme ?? '');
  // Mac's form previews the chosen theme in an Incognito Space too (setTheme is
  // refused only for a kiosk window, BrowserThemeContext.swift:187), in the
  // dark appearance the context keeps.
  const previewsTheme = inIncognitoSpace && draft !== null;
  const incognitoLook = incognito || (inIncognitoSpace && !previewsTheme);
  const variables = incognitoLook ? incognitoVariables() : themeVariables(colours);
  const systemAppearance = useSystemAppearance();
  const appearance = dark ? 'dark' : systemAppearance;
  // The Space hover card is drawn by the overlay, whose page knows neither: the window theme's
  // accent for the window's appearance, its brighter hover variant in dark (Mac
  // SpacesStripView.swift:2697-2700).
  const cardLook = {
    accent:
      (appearance === 'dark'
        ? variables['--space-accent-hover-dark']
        : variables['--space-accent-light']) ?? (appearance === 'dark' ? '#368cb7' : '#3aa4d5'),
    dark: appearance === 'dark',
  };
  useIslandColours(client, islandColours(variables, appearance));
  useSplitStyle(client, state.spaces?.current, splitStyle(variables, appearance));
  // Stable: the form's listeners depend on it and must not be torn down and set
  // up again by every state message.
  const closeForm = useCallback(() => {
    setDraft(null);
  }, []);

  // The form belongs to the Space it was opened on. A switch that is not the
  // form's own (Ctrl+digit from the client) leaves it: the keyboard then goes
  // to the new Space's web page and Escape could no longer close it.
  const currentId = state.spaces?.current;
  const formSpace = useRef(currentId);
  useEffect(() => {
    if (formSpace.current === currentId) return;
    formSpace.current = currentId;
    setDraft(null);
  }, [currentId]);

  // Written to the element from the store's notification and from the window's resize, not from
  // a render, so the client's width lands in the frame the message arrived in and a narrowed
  // window in the frame of its resize (a drag writes the same property from its pointer handler).
  useEffect(() => {
    const apply = () => {
      const current = shownWidth(client.getState().sidebar, windowWidth());
      root.current?.style.setProperty('--sidebar-width', `${String(current)}px`);
    };
    apply();
    const unsubscribe = client.subscribe(apply);
    window.addEventListener('resize', apply);
    return () => {
      unsubscribe();
      window.removeEventListener('resize', apply);
    };
  }, [client]);

  const contentFullscreen = state.content_fullscreen?.active === true;
  const balanced = state.layout_mode === 'balanced';
  const sidebarHidden = state.sidebar?.hidden === true;
  const [edgeDragged, setEdgeDragged] = useState(false);
  // The hidden sidebar over the web content, not under a fullscreen page.
  const sidebarRevealed = useSidebarCover({
    client,
    root,
    possible: sidebarHidden && !contentFullscreen,
    layout: balanced ? 'balanced' : 'performance',
    busy: draft !== null || edgeDragged,
  });
  const sidebarAway = sidebarHidden && !sidebarRevealed;
  const [sidebarFlying, endSidebarFlight] = useSidebarFlight({
    hidden: sidebarHidden,
    revealed: sidebarRevealed,
    balanced,
    known: state.sidebar !== undefined,
    fullscreen: contentFullscreen,
  });
  // The flight ends with the sidebar width's transition, run to its end or cancelled.
  useEffect(() => {
    const shell = root.current;
    if (!shell) return;
    const ended = (event: Event) => {
      const target = event.target;
      if (
        target instanceof Element &&
        target.classList.contains('sidebar') &&
        (event as TransitionEvent).propertyName === 'width'
      ) {
        endSidebarFlight();
      }
    };
    shell.addEventListener('transitionend', ended);
    shell.addEventListener('transitioncancel', ended);
    return () => {
      shell.removeEventListener('transitionend', ended);
      shell.removeEventListener('transitioncancel', ended);
    };
  }, [endSidebarFlight]);
  // What had the keyboard inside the sidebar goes back to the web page as it hides (the
  // sidebar is inert then). Read before the browser's focus fixup.
  useLayoutEffect(() => {
    if (!sidebarAway) return;
    const aside = root.current?.querySelector('.sidebar');
    if (aside?.contains(document.activeElement)) client.send({ type: 'focus_content' });
  }, [client, sidebarAway]);
  // An empty bar above the web content (Mac
  // WebContentHeader), not while a page is fullscreen (like the sidebar).
  const webHeader = state.layout_mode === 'balanced' && !contentFullscreen;
  // The address bar's row: in the sidebar, or in the web header in Balanced; the pinned
  // icons' "do they fit" measure reads whichever it is in (the sidebar's shelf needs the answer).
  const addressRow = useRef<HTMLDivElement>(null);
  const measuredMoved = usePinnedIconsMoved(client, addressRow, webHeader ? 'header' : 'sidebar');
  // Balanced: the icons are at the header's right end and the sidebar has no shelf (Mac
  // SideAddressBar.swift:385, :406); the shelf rule is Performance's.
  const iconsMoved = measuredMoved && state.layout_mode !== 'balanced';
  const webHeaderRef = useRef<HTMLDivElement>(null);
  // The sidebar footer's downloads button: Ctrl+J's popup hangs from it, else from "...".
  const footerDownloads = useRef<HTMLButtonElement>(null);
  useContentRect(client, content, webHeader);
  usePanelPressKeyboard(client);
  useOverviewEscape(client);
  useCopyUrl(client);

  useEffect(swallowContextMenu, []);

  // The menus' New Space... opens the form like the + does.
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type !== 'open_create_form') return;
        if (client.getState().window?.mode === 'incognito') return;
        const spaces = client.getState().spaces;
        const theme = spaces?.items.find((space) => space.id === spaces.current)?.theme ?? '';
        setDraft((open) => open ?? newDraft(theme));
      }),
    [client],
  );

  const title = windowTitle(state);
  useEffect(() => {
    document.title = title;
  }, [title]);

  return (
    <ForcedDark.Provider value={dark}>
      <div
        className="shell"
        data-window-mode={dark ? 'incognito' : 'normal'}
        ref={root}
        style={variables}
        data-placeholder={state.placeholder?.active === true ? 'on' : 'off'}
        data-content-fullscreen={contentFullscreen ? 'on' : 'off'}
        data-page-frame={state.frame !== undefined && !state.frame.system ? 'true' : 'false'}
        data-sidebar-hidden={sidebarAway ? '' : undefined}
        data-sidebar-revealed={sidebarRevealed ? '' : undefined}
        data-sidebar-toggling={sidebarFlying ? '' : undefined}
      >
        <Sidebar
          client={client}
          root={root}
          width={width}
          minWidth={minWidth}
          maxWidth={maxWidth}
          versions={state.versions}
          placeholder={state.placeholder}
          draft={draft}
          onOpenForm={() => {
            setDraft((open) => open ?? newDraft(currentSpace?.theme ?? ''));
          }}
          onChangeDraft={setDraft}
          onCloseForm={closeForm}
          frame={state.frame}
          inSpaces={inSpaces}
          keepsData={keepsData}
          cardLook={cardLook}
          balanced={state.layout_mode === 'balanced'}
          iconsMoved={iconsMoved}
          addressRow={addressRow}
          footerDownloads={footerDownloads}
          hidden={sidebarAway}
          onEdgeDrag={setEdgeDragged}
        />
        <div className="main">
          {webHeader && (
            <WebHeader
              client={client}
              headerRef={webHeaderRef}
              appearance={appearance}
              overlay={surfaceOverlay(incognitoLook ? null : colours)}
            >
              {/* With the sidebar hidden, its leading window buttons and the toggle lead
                  the header (Mac WebContentHeaderView.swift:233-237); nothing else
                  of the sidebar. */}
              {sidebarHidden && (
                <div className="web-leading">
                  {state.frame && (
                    <WindowButtons client={client} frame={state.frame} side="leading" />
                  )}
                  <SidebarToggleButton client={client} />
                </div>
              )}
              {/* No navigation buttons while the window shows no tab (Mac
                  WebContentHeader.swift:536). */}
              {state.placeholder?.active !== true && (
                <div
                  className="web-navigation"
                  role="group"
                  aria-label={t('linux.app.pageNavigation.regionName')}
                >
                  <NavigationButtons client={client} />
                </div>
              )}
              <AddressRow client={client} rowRef={addressRow} moved={iconsMoved} balanced />
              {/* The header's right end: the pinned icons, the Extensions button and the "..."
                  button; the window buttons come after them. */}
              <div className="web-trailing">
                <HeaderTrailing
                  client={client}
                  header={webHeaderRef}
                  placeholder={state.placeholder?.active === true}
                  footerDownloads={footerDownloads}
                />
              </div>
              {/* The layout's trailing window buttons, always shown here; the framework's
                  corner island is off under Balanced (shell interface rule 62). Windows
                  phi_shell_layout.cc:386-418 has them right of the cluster. */}
              {state.frame && <WindowButtons client={client} frame={state.frame} side="trailing" />}
            </WebHeader>
          )}
          <main className="content" aria-label={t('linux.app.content.regionName')} ref={content} />
        </div>
      </div>
    </ForcedDark.Provider>
  );
}
