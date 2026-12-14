// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useSyncExternalStore } from 'react';
import type { ClientStore, NotSecure } from '../bridge';
import { displayAddress, displayDomain, displayPath } from '../overlay/addressText';
import { t } from './i18n';

/**
 * The "Not secure" cue: the Windows client's chip, leading the
 * address (phibrowser-win phi_shell_window.cc:11145-11200; strings.json
 * addressBar.notSecure): a rounded chip on its own ground with a warning
 * triangle and "Not secure" in semibold, neutral ink for plain http and red
 * for a certificate error. Mac has no such cue. It is not a control: a press
 * on it is a press on the bar. The label stays only while 120 px are left
 * for the address (:7609-7616), by a container query (shell.css); the
 * triangle alone keeps the words as its tooltip (Windows has none: a
 * Linux choice).
 */
function NotSecureCue({ kind }: { readonly kind: Exclude<NotSecure, ''> }) {
  return (
    <span className="address-cue" data-kind={kind} title={t('linux.app.addressBar.notSecureCue')}>
      <svg width="16" height="16" viewBox="0 0 16 16" fill="none" aria-hidden="true">
        <path
          d="M8 2.2 14.4 13.3H1.6Z"
          stroke="currentColor"
          strokeWidth="1.2"
          strokeLinejoin="round"
        />
        <path d="M8 6.4v3.2" stroke="currentColor" strokeWidth="1.3" strokeLinecap="round" />
        <circle cx="8" cy="11.4" r="0.75" fill="currentColor" />
      </svg>
      <span className="address-cue-label">{t('linux.app.addressBar.notSecureCue')}</span>
    </span>
  );
}

/**
 * Mac OmniBoxContainerViewController.swift:484-519: outside the Balanced layout the panel
 * is at least this wide; in it (navigation at the top, :496-498) it is as wide as the bar.
 */
const MIN_PANEL_WIDTH = 460;

/**
 * Shows the address of the active tab and does not edit it (Mac
 * SideAddressBar.swift:684-685, isEditable and isSelectable false). A click
 * on it (:641-644) and Ctrl+L (IDC_FOCUS_LOCATION) ask the client for the
 * input panel, an overlay item, which starts with the
 * full address (chrome:// as phi://, overlay/addressText.ts). The bar shows
 * only the domain (Mac SideAddressBar.swift:481-491; see
 * displayDomain), clipped at the end with a fade, not an ellipsis (:19,
 * :222-250, :686); the new-tab page shows the placeholder.
 *
 * In the Balanced layout the bar is in the web header: the panel is as wide as the
 * bar, Ctrl+L anchors it there too (Mac SpaceSessionController+Actions.swift:110-118),
 * and the bar shows "Search or Enter URL" only while the window shows no tab, and is
 * empty on the new-tab page and over an overview (WebContentAddressBar.swift:112-120,
 * :378-386).
 */
export function AddressBar({
  client,
  inactive = false,
  balanced = false,
}: {
  readonly client: ClientStore;
  /** The create form covers it: a click and Ctrl+L do nothing. */
  readonly inactive?: boolean;
  /** The bar is in the Balanced layout's web header. */
  readonly balanced?: boolean;
}) {
  const url = useSyncExternalStore(client.subscribe, () => client.getState().nav?.url ?? '');
  const notSecure = useSyncExternalStore(
    client.subscribe,
    () => client.getState().nav?.not_secure ?? '',
  );
  // "Always Show URL Path": the Balanced bar's text is the path form (Mac WebContentAddressBar.
  // swift:112-157; only this bar reads the setting).
  const alwaysPath = useSyncExternalStore(
    client.subscribe,
    () => client.getState().always_show_url_path === true,
  );
  // Over a group's overview no tab is shown: the bar shows its placeholder (Mac
  // SideAddressBar.swift:300-306, :481-487).
  const overview = useSyncExternalStore(
    client.subscribe,
    () => client.getState().tabs?.overview !== undefined,
  );
  // The window shows no tab: Balanced's bar says "Search or Enter URL" then and only then.
  const placeholderMode = useSyncExternalStore(
    client.subscribe,
    () => client.getState().placeholder?.active === true,
  );
  const bar = useRef<HTMLButtonElement>(null);
  // The panel's anchor in Balanced is the whole bar, Mac's address view (WebContentAddressBar.
  // swift:323), not the button inside its padding.
  const capsule = () => bar.current?.closest('.row.address') ?? bar.current;
  // The client's panel is open: the press on the bar that finds it open is
  // the one that closes it (the panel's overlay is its box only, so the press
  // outside reaches the bar as a real one); the click that follows is not a
  // request to open it again (Mac: the bar toggles it closed).
  const panelOpen = useRef(false);
  const pressedOnOpenPanel = useRef(false);
  // Read by the listeners below, which are not set up again when it changes.
  const covered = useRef(inactive);
  useEffect(() => {
    covered.current = inactive;
  }, [inactive]);
  const inHeader = useRef(balanced);
  useEffect(() => {
    inHeader.current = balanced;
  }, [balanced]);

  useEffect(() => {
    const text = () => displayAddress(client.getState().nav?.url ?? '');
    // Ctrl+L, from the client's event when the web content or the window had the
    // keyboard, and from the page's own keydown when the page has it: centred (width 0)
    // in Performance; at the bar in Balanced (Mac SpaceSessionController+Actions.swift:
    // 110-118). A bar that is not laid out has no width: the client centres then.
    const openCentred = () => {
      if (covered.current) return;
      const rect = inHeader.current ? capsule()?.getBoundingClientRect() : undefined;
      if (rect && rect.width > 0) {
        client.send({
          type: 'address_panel',
          text: text(),
          x: Math.round(rect.left),
          y: Math.round(rect.bottom),
          width: Math.round(rect.width),
        });
        return;
      }
      client.send({ type: 'address_panel', text: text(), x: 0, y: 0, width: 0 });
    };
    const onKeyDown = (event: KeyboardEvent) => {
      if (
        !covered.current &&
        event.ctrlKey &&
        !event.shiftKey &&
        !event.altKey &&
        !event.metaKey &&
        event.key.toLowerCase() === 'l'
      ) {
        event.preventDefault();
        openCentred();
      }
    };
    document.addEventListener('keydown', onKeyDown);
    // Only the client's Ctrl+L event: every other event (a picker, a rename)
    // has its own business.
    const off = client.subscribeEvents((event) => {
      if (event.type === 'focus_address_bar') openCentred();
      if (event.type === 'address_panel_state') panelOpen.current = event.open;
    });
    return () => {
      document.removeEventListener('keydown', onKeyDown);
      off();
    };
  }, [client]);

  const shown = overview ? '' : balanced && alwaysPath ? displayPath(url) : displayDomain(url);
  const showsPlaceholder = balanced ? placeholderMode : shown === '';
  return (
    <button
      ref={bar}
      type="button"
      className="address-input"
      aria-label={t('linux.app.addressBar.buttonName')}
      onPointerDown={(event) => {
        if (event.button === 0) pressedOnOpenPanel.current = panelOpen.current;
      }}
      onClick={() => {
        const element = bar.current;
        if (pressedOnOpenPanel.current) {
          pressedOnOpenPanel.current = false;
          return;
        }
        if (!element || covered.current) return;
        // Anchored under the bar, as wide as it, at least 460 (not in Balanced).
        const rect =
          (balanced ? capsule() : element)?.getBoundingClientRect() ??
          element.getBoundingClientRect();
        client.send({
          type: 'address_panel',
          text: displayAddress(client.getState().nav?.url ?? ''),
          x: Math.round(rect.left),
          y: Math.round(rect.bottom),
          width: balanced
            ? Math.round(rect.width)
            : Math.max(MIN_PANEL_WIDTH, Math.round(rect.width)),
        });
      }}
    >
      {notSecure === '' || overview ? null : <NotSecureCue kind={notSecure} />}
      <span className="address-text">
        {showsPlaceholder ? (
          // Mac SideAddressBar.swift:672; Balanced: WebContentAddressBar.swift:378-386.
          <span className="address-placeholder">
            {t(
              balanced
                ? 'browser.webContentAddressBar.emptyWindowPlaceholder'
                : 'sidebar.addressBar.placeholder',
            )}
          </span>
        ) : (
          shown
        )}
      </span>
    </button>
  );
}
