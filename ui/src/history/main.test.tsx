// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent } from '@testing-library/react';
import { act } from 'react';
import { expect, test, vi } from 'vitest';

// Mac's History view is native, with no web context menu
// (phibrowser-mac NativeHistoryView.swift); rows bring their own menu.
test("the entry file keeps Chromium's context menu off the page", async () => {
  const root = document.createElement('div');
  root.id = 'root';
  document.body.append(root);
  // The page starts timers as it mounts. On the real clock they can fire
  // after Vitest has taken the environment away, so they run on a
  // fake one here and none is left behind.
  vi.useFakeTimers();
  await act(async () => {
    await import('./main');
  });
  expect(fireEvent.contextMenu(document.body)).toBe(false);
  vi.clearAllTimers();
  expect(vi.getTimerCount()).toBe(0);
  vi.useRealTimers();
});

// The entry sets the document's language and title from script; the html
// holds no text. Mac: history.tab.title (HistoryRoute.swift:16-20), the title history.html had.
test("the entry file sets the document's language and title", async () => {
  await import('./main');
  expect(document.documentElement.lang).toBe('en');
  expect(document.title).toBe('History');
});
