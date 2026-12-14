// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The switch row's disabled state, for Mac's Peek rows that are disabled and
// drawn at 0.4 opacity while the switch above them is off
// (NavigationsSettingsView.swift:127-128, :138-139): it takes no press and
// no key, and the row carries the look of a disabled row.

import { cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';

import { ToggleRow } from './ToggleRow';

afterEach(() => {
  cleanup();
});

function renderRow(disabled?: boolean) {
  const calls: boolean[] = [];
  const onChange = (on: boolean) => {
    calls.push(on);
  };
  render(
    disabled === undefined ? (
      <ToggleRow title="A switch" on={false} onChange={onChange} />
    ) : (
      <ToggleRow title="A switch" on={false} disabled={disabled} onChange={onChange} />
    ),
  );
  return { calls, toggle: screen.getByRole<HTMLButtonElement>('switch', { name: 'A switch' }) };
}

describe('ToggleRow', () => {
  it('is enabled unless told otherwise', () => {
    const { calls, toggle } = renderRow();
    expect(toggle.closest('.row')?.classList.contains('row-disabled')).toBe(false);
    fireEvent.click(toggle);
    expect(calls).toEqual([true]);
  });

  it('takes no press while disabled', () => {
    const { calls, toggle } = renderRow(true);
    expect(toggle.closest('.row')?.classList.contains('row-disabled')).toBe(true);
    fireEvent.click(toggle);
    expect(calls).toEqual([]);
  });

  it('takes no key while disabled: it cannot be focused', () => {
    const { calls, toggle } = renderRow(true);
    expect(toggle.disabled).toBe(true);
    toggle.focus();
    expect(document.activeElement).not.toBe(toggle);
    expect(calls).toEqual([]);
  });

  it('can be focused while enabled', () => {
    const { toggle } = renderRow(false);
    expect(toggle.disabled).toBe(false);
    toggle.focus();
    expect(document.activeElement).toBe(toggle);
  });
});
