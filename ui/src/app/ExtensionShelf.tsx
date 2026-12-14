// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useMemo, useState, useSyncExternalStore } from 'react';
import type { ClientStore, ExtensionItem } from '../bridge';
import { ExtensionButton } from './AddressControls';
import { SIDEBAR_PADDING, useShownPinned, widthWatcher } from './extension-placement';
import { extensionShelfLayout } from './extension-shelf-layout';
import { keepPageKeyboard } from './press-keyboard';
import { t } from './i18n';

/** The sidebar's default width (shell.css --sidebar-width). */
const DEFAULT_SIDEBAR_WIDTH = 240;

interface ShelfProps {
  readonly client: ClientStore;
  /** The create form covers the sidebar. */
  readonly inert?: boolean | undefined;
}

function Cells({
  client,
  items,
  inert,
}: ShelfProps & { readonly items: readonly ExtensionItem[] }) {
  const sidebarWidth = useSyncExternalStore(
    client.subscribe,
    () => client.getState().sidebar?.width ?? 0,
  );
  // The element, by a callback ref: the watcher starts once it is there.
  const [shelf, setShelf] = useState<HTMLDivElement | null>(null);
  const watch = useMemo(() => widthWatcher({ current: shelf }), [shelf]);
  // Live while the sidebar is dragged, and in the same frame (a store, as the
  // placement's). This row sits inside the sidebar's padding.
  const measured = useSyncExternalStore(watch, () => shelf?.clientWidth ?? 0);
  // Mac's content width is the sidebar's; before the row has been measured,
  // the client's, or the sidebar's default.
  const width =
    measured > 0 ? measured + 2 * SIDEBAR_PADDING : sidebarWidth || DEFAULT_SIDEBAR_WIDTH;
  const layout = extensionShelfLayout(width, items.length);
  return (
    <div
      ref={setShelf}
      className="extension-shelf"
      role="group"
      aria-label={t('linux.app.extensionShelf.regionName')}
      inert={inert}
      style={{
        height: layout.height,
        gridTemplateColumns: `repeat(${String(layout.columns)}, minmax(0, 1fr))`,
      }}
    >
      {items.map((item) => (
        <ExtensionButton
          key={item.id}
          client={client}
          item={item}
          className="extension-cell"
          menuAt="pointer"
          // As the address row's buttons: no focus from a press, and a right
          // or middle one leaves the web page the keyboard; the left
          // one is the button's own.
          onMouseDown={(event) => {
            event.preventDefault();
            keepPageKeyboard(client, event.nativeEvent);
          }}
        />
      ))}
    </div>
  );
}

/**
 * The pinned extensions that do not fit the address row, at the top of the
 * pinned-tab area (Mac PinnedTabViewController.swift:488-499, :624-631; the
 * extensions section comes before the tabs, PinnedTabLayout.swift:157-168).
 * Always shown, not tied to the pointer. It takes no drop: Mac sends one over
 * it to the pinned tabs (PinnedTabViewController.swift:1447-1460), and Linux
 * has no drag of a tab yet.
 */
export function ExtensionShelf({ client, moved, inert }: ShelfProps & { readonly moved: boolean }) {
  const items = useShownPinned(client);
  if (!moved || items.length === 0) return null;
  return <Cells client={client} items={items} inert={inert} />;
}
