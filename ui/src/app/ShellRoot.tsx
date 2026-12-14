// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell page's root: a Phi window (App) unless the client says this is
// the fresh sign-in's window (window mode sign_in).

import { useSyncExternalStore } from 'react';
import type { ClientStore } from '../bridge';
import { App } from './App';
import { SignInWindow } from './SignInWindow';

interface ShellRootProps {
  readonly client: ClientStore;
}

export function ShellRoot({ client }: ShellRootProps) {
  const mode = useSyncExternalStore(client.subscribe, () => client.getState().window?.mode);
  return mode === 'sign_in' ? <SignInWindow client={client} /> : <App client={client} />;
}
