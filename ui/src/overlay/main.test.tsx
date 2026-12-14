// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent } from '@testing-library/react';
import { act } from 'react';
import { expect, test } from 'vitest';

// Choice: the input panel's field and the download toasts showed Chromium's
// menu in the real binary; the client's menus are drawn by Menu.tsx.
test("the entry file keeps Chromium's context menu off the page", async () => {
  const root = document.createElement('div');
  root.id = 'root';
  document.body.append(root);
  await act(async () => {
    await import('./main');
  });
  const field = document.createElement('input');
  document.body.append(field);

  // fireEvent answers false when a listener prevented the default action.
  expect(fireEvent.contextMenu(document.body)).toBe(false);
  expect(fireEvent.contextMenu(field)).toBe(false);
});

// The entry sets the document's language and title from script; the html
// holds no text. Choice: the title overlay.html had, now linux.overlay.documentTitle.
test("the entry file sets the document's language and title", async () => {
  await import('./main');
  expect(document.documentElement.lang).toBe('en');
  expect(document.title).toBe('Phi overlay');
});
