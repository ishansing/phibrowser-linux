// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useSyncExternalStore, type RefObject } from 'react';
import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { AddressBar } from './AddressBar';
import { AddressControls } from './AddressControls';
import { progressLook, progressShown } from './header-colour';

/**
 * The Balanced bar's load progress (Mac WebContentAddressBar.swift:280-286, :299, :347-376,
 * :761-805): a glow behind the bar's content, `min(bar, progress + 100)` wide, and a line 1 high
 * at its bottom edge, `bar x progress` wide, both clipped to the capsule. Shown only while
 * progressShown; removed at once otherwise (no fade: Mac removes the views inside the width
 * animation; a Linux choice).
 */
function AddressProgress({ client }: { readonly client: ClientStore }) {
  const nav = useSyncExternalStore(client.subscribe, () => client.getState().nav);
  if (!nav || !progressShown(nav)) return null;
  const progress = nav.progress ?? 1;
  const percent = `${String(progress * 100)}%`;
  const look = progressLook(progress);
  return (
    <>
      <div className="address-progress behind" aria-hidden="true">
        <div className="address-progress-glow" style={{ width: `min(100%, ${percent} + 100px)` }} />
      </div>
      <div className="address-progress" aria-hidden="true">
        <div className="address-progress-line" style={{ width: percent }}>
          <div className="address-progress-solid" style={{ opacity: look.solid }} />
          <div className="address-progress-gradient" style={{ opacity: look.gradient }} />
        </div>
      </div>
    </>
  );
}

/**
 * The address bar and its controls: a row of the sidebar's header in Performance, and in
 * the Balanced layout the bar of the web header, right of Reload (Mac
 * WebContentHeaderView.swift:97-117). The same components either way, so the same
 * messages, the domain-only text and the "Not secure" cue.
 */
export function AddressRow({
  client,
  rowRef,
  moved,
  balanced = false,
  inactive = false,
}: {
  readonly client: ClientStore;
  /** The row's element: the pinned icons' "do they fit" measure reads it. */
  readonly rowRef: RefObject<HTMLDivElement | null>;
  /** The pinned icons are in the row above the pinned tabs. */
  readonly moved: boolean;
  /** The bar is in the web header. */
  readonly balanced?: boolean;
  /** The create form covers it. */
  readonly inactive?: boolean;
}) {
  return (
    <div
      ref={rowRef}
      className={balanced ? 'row address web-address' : 'row address'}
      role="group"
      aria-label={t('linux.app.addressRow.name')}
      inert={inactive}
    >
      <AddressBar client={client} inactive={inactive} balanced={balanced} />
      <AddressControls client={client} moved={moved} balanced={balanced} />
      {balanced && <AddressProgress client={client} />}
    </div>
  );
}
