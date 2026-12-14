// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent } from '@testing-library/react';
import { expect, test } from 'vitest';

// The entry file keeps Chromium's own context menu off the page: a right
// press beside the card closes the Peek and opens nothing (Mac
// PeekPanelController.swift:1352-1353 takes the right press). That the page
// says ready is backdrop.test.ts's; how ready reaches the framework is
// page-bridge.test.ts's.
test("the entry file keeps Chromium's context menu off the page", async () => {
  await import('./main');
  expect(fireEvent.contextMenu(document.body)).toBe(false);
});

// The entry sets the document's language and title from script; the html
// holds no text. Choice: the title peek.html had, now linux.peek.documentTitle.
test("the entry file sets the document's language and title", async () => {
  await import('./main');
  expect(document.documentElement.lang).toBe('en');
  expect(document.title).toBe('Peek');
});
