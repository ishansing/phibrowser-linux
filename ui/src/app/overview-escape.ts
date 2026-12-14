// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect } from 'react';
import type { ClientStore } from '../bridge';

/**
 * While a group's overview shows, Escape anywhere in the shell page closes it and goes no further:
 * Mac's key monitor of the whole window takes Escape before the first responder, clears the
 * overview and swallows the key (GroupOverviewViewController.swift:35-38, :83-92), so a sidebar
 * field with the keyboard stays open (its next Escape cancels it). As the overview's own Escape
 * (GroupOverview.tsx), Ctrl, Alt or Meta with it and a key of an input method's composition are
 * left alone. Taken on the window in the capture phase,
 * before any element's own handler (the New Space form's is on the document).
 */
export function useOverviewEscape(client: ClientStore): void {
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.ctrlKey || event.altKey || event.metaKey) return;
      if (event.isComposing) return;
      if (client.getState().tabs?.overview === undefined) return;
      event.preventDefault();
      event.stopPropagation();
      client.send({ type: 'group_overview_close' });
    };
    window.addEventListener('keydown', onKey, true);
    return () => {
      window.removeEventListener('keydown', onKey, true);
    };
  }, [client]);
}
