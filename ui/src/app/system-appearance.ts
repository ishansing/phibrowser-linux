// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The system's appearance, as the stylesheet's color-scheme: light dark
// follows it, and its changes while the page runs.

import { useSyncExternalStore } from 'react';
import type { Appearance } from './island-colours';

const QUERY = '(prefers-color-scheme: dark)';

function subscribe(onChange: () => void): () => void {
  if (typeof matchMedia !== 'function') return () => undefined;
  const list = matchMedia(QUERY);
  list.addEventListener('change', onChange);
  return () => {
    list.removeEventListener('change', onChange);
  };
}

function appearance(): Appearance {
  return typeof matchMedia === 'function' && matchMedia(QUERY).matches ? 'dark' : 'light';
}

/** The system's appearance now; the component renders again when it changes. */
export function useSystemAppearance(): Appearance {
  return useSyncExternalStore(subscribe, appearance);
}
