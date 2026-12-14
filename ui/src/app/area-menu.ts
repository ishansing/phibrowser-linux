// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientStore } from '../bridge';

/**
 * Asks the client for the tab area's menu at the pointer, in place of the
 * native menu: for the empty tab area, and for the bottom bar, whose menu is
 * the same one (Mac SidebarViewController.swift:1073).
 */
export function askAreaMenu(
  client: ClientStore,
  event: Pick<MouseEvent, 'clientX' | 'clientY' | 'preventDefault'>,
): void {
  event.preventDefault();
  client.send({
    type: 'area_menu',
    x: Math.max(0, Math.round(event.clientX)),
    y: Math.max(0, Math.round(event.clientY)),
  });
}
