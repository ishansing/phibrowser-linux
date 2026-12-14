// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useMemo, useRef, useState, useSyncExternalStore } from 'react';
import type { ClientStore } from '../bridge';
import { ProfileNameDialog } from '../shared/ProfileNameDialog';
import { useFocusRing } from './focus-ring';

/**
 * The New Profile dialog the app menu asks for, while the
 * create form is closed (the form shows its own). The profile is made and
 * nothing else happens (Mac newProfile, AppController+Menu.swift:1144-1147):
 * the id the client answers with is nobody's choice here.
 */
export function MenuProfileDialog({ client }: { readonly client: ClientStore }) {
  const spaces = useSyncExternalStore(client.subscribe, client.getState).spaces;
  // The Space it was asked in, null while closed. A switch closes it: the
  // keyboard goes to the new Space's web page then (as the form).
  const [askedIn, setAskedIn] = useState<string | null>(null);
  const current = spaces?.current ?? '';
  const open = askedIn === current;
  if (askedIn !== null && !open) setAskedIn(null);
  const layer = useRef<HTMLDivElement>(null);
  // Tab stays in the dialog.
  const ring = useMemo(() => [layer], []);
  useFocusRing(open, ring);

  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type !== 'open_profile_dialog') return;
        setAskedIn(client.getState().spaces?.current ?? '');
      }),
    [client],
  );

  // Answered or cancelled: the keyboard goes back to the web page.
  const close = useMemo(
    () => () => {
      setAskedIn(null);
      client.send({ type: 'focus_content' });
    },
    [client],
  );

  if (!open) return null;
  return (
    <div ref={layer} data-keeps-keyboard="">
      <ProfileNameDialog
        profiles={spaces?.profiles ?? []}
        onCreate={(name) => {
          close();
          client.send({ type: 'space_profile_create', text: name });
        }}
        onCancel={close}
      />
    </div>
  );
}
