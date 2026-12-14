// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useMemo, useSyncExternalStore, type RefObject } from 'react';
import type { ClientStore } from '../bridge';
import { ExtensionButton } from './AddressControls';
import { ExtensionsMenuButton } from './ExtensionsMenuButton';
import { useShownPinned, widthWatcher } from './extension-placement';
import { headerTrailingFit } from './header-trailing-fit';
import { MoreButton } from './MoreButton';
import { HeaderExtensionsIcon } from './icons';

/** The room the window's placeholder mode leaves left of the bar (Mac WebContentHeaderView.swift:182-184). */
const PLACEHOLDER_EDGE = 8;

/**
 * How many pinned icons fit the header's right end, read from the laid-out header (the numbers
 * are header-trailing-fit.ts's). Live while the window is resized: the answer is a number, so a
 * resize that keeps it renders nothing.
 */
function useFittingCount(header: RefObject<HTMLElement | null>, pinned: number): number {
  const watch = useMemo(() => widthWatcher(header), [header]);
  return useSyncExternalStore(
    watch,
    () => {
      const head = header.current;
      if (!head) return 0;
      const box = head.getBoundingClientRect();
      const navigation = head.querySelector('.web-navigation')?.getBoundingClientRect();
      const trailing = head.querySelector('.web-trailing')?.getBoundingClientRect();
      const headerWidth = head.clientWidth;
      return headerTrailingFit({
        headerWidth,
        leadingWidth: navigation ? navigation.right - box.left : PLACEHOLDER_EDGE,
        // What is right of the trailing area: the header's window buttons; nothing before it.
        rightWidth: trailing ? Math.max(0, box.right - trailing.right) : 0,
        pinned,
      });
    },
    () => 0,
  );
}

/**
 * The Balanced web header's right end (Mac HeaderTrailingArea.swift:106-121, :323-337):
 * the pinned icons and the Extensions button in one capsule group, then the "..." app menu
 * button (Windows phi_shell_layout.cc:112-157 has it right of Extensions). Always shown; no
 * icon and no Extensions button while the window shows no tab (Mac :248-251), "..." stays
 * (Linux's own: the app menu is the only way to its rows there).
 */
export function HeaderTrailing({
  client,
  header,
  placeholder,
  footerDownloads,
}: {
  readonly client: ClientStore;
  readonly header: RefObject<HTMLElement | null>;
  readonly placeholder: boolean;
  readonly footerDownloads: RefObject<HTMLButtonElement | null>;
}) {
  const pinned = useShownPinned(client);
  const fitting = useFittingCount(header, pinned.length);
  const icons = pinned.slice(0, fitting);
  return (
    <>
      {!placeholder && (
        <div className="header-extensions" role="group" data-capsule={icons.length > 0}>
          {icons.map((item) => (
            <ExtensionButton key={item.id} client={client} item={item} className="header-control" />
          ))}
          <ExtensionsMenuButton
            client={client}
            shown
            className="header-control"
            icon={<HeaderExtensionsIcon />}
          />
        </div>
      )}
      <MoreButton client={client} footerDownloads={footerDownloads} inHeader />
    </>
  );
}
