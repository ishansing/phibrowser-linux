// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, screen } from '@testing-library/react';
import { act } from 'react';
import { expect, test } from 'vitest';

// Mac's All Downloads list is native, with no web context menu
// (phibrowser-mac AllDownloadsListView.swift).
test("the entry file shows the page and keeps Chromium's context menu off it", async () => {
  const root = document.createElement('div');
  root.id = 'root';
  document.body.append(root);
  await act(async () => {
    await import('./main');
  });
  expect(screen.getByRole('heading', { level: 1 }).textContent).toBe('All Downloads');
  expect(fireEvent.contextMenu(document.body)).toBe(false);
});

// The entry sets the document's language and title from script; the html
// holds no text. Mac: downloads.all.windowTitle (AllDownloadsListView.swift), the title downloads.html had.
test("the entry file sets the document's language and title", async () => {
  await import('./main');
  expect(document.documentElement.lang).toBe('en');
  expect(document.title).toBe('All Downloads');
});
