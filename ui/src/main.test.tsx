// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act } from 'react';
import { expect, test, vi } from 'vitest';

// jsdom has no ResizeObserver; the shell measures its areas with one.
class NoResizeObserver {
  observe(): void {
    // Nothing to watch: jsdom has no layout.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

// The entry sets the document's language; the title is
// the shell's window title, "Phi" without a Space (App.tsx windowTitle;
// Mac: retitleShell SpaceManager.swift:10324-10335).
test("the entry file sets the document's language and title", async () => {
  vi.stubGlobal('ResizeObserver', NoResizeObserver);
  const root = document.createElement('div');
  root.id = 'root';
  document.body.append(root);
  await act(async () => {
    await import('./main');
  });
  expect(document.documentElement.lang).toBe('en');
  expect(document.title).toBe('Phi');
});
