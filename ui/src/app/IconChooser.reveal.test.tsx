// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// When the icon chooser centres the selected cell (Mac IconPicker.swift:
// 28-31, :201-208): when its tab shows and when the selection changes from
// outside, not for the selection a press in the grid made.
import { cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import { loadEmojiCatalog } from './emoji-catalog';
import { IconChooser } from './IconChooser';

const centreIn = vi.hoisted(() => vi.fn());
vi.mock('../settings/reveal', () => ({ centreIn }));

// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});
afterEach(() => {
  cleanup();
  centreIn.mockClear();
});

/** The labels of the cells centred so far. */
const centred = () =>
  centreIn.mock.calls.map(([, cell]) => (cell as Element).getAttribute('aria-label'));

describe('the reveal', () => {
  it('centres the selected cell when the chooser shows', () => {
    render(<IconChooser selected="phi:phi-icon-bell" onSelect={vi.fn()} />);
    expect(centred()).toEqual(['bell']);
  });

  it('does not move the grid for the selection a press made', () => {
    const onSelect = vi.fn();
    const { rerender } = render(<IconChooser selected="phi:phi-icon-bell" onSelect={onSelect} />);
    fireEvent.click(screen.getByRole('button', { name: 'mail' }));
    rerender(<IconChooser selected="phi:phi-icon-mail" onSelect={onSelect} />);
    expect(centred()).toEqual(['bell']);
  });

  it('centres a selection changed from outside, also back to one pressed before', () => {
    const onSelect = vi.fn();
    const { rerender } = render(<IconChooser selected="phi:phi-icon-bell" onSelect={onSelect} />);
    fireEvent.click(screen.getByRole('button', { name: 'mail' }));
    rerender(<IconChooser selected="phi:phi-icon-mail" onSelect={onSelect} />);
    rerender(<IconChooser selected="phi:phi-icon-cake" onSelect={onSelect} />);
    rerender(<IconChooser selected="phi:phi-icon-mail" onSelect={onSelect} />);
    expect(centred()).toEqual(['bell', 'cake', 'mail']);
  });
});
