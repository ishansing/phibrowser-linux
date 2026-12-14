// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Spaces pane's "Pinned tab scope" row.
// Expectation sources, Mac Spaces/SpacesSettingsView.swift: :51-62 (a card
// under the two columns), :479-531 (the row: title, sentence, picker 120
// wide, disabled while a change runs), :539-565 (the sentences and the
// three values), :567-599 (the confirmation, its body by direction against
// the store's scope, Cancel puts the picker back), :655-703 (a failure puts
// it back and shows the critical alert); LocalStore+PinnedTabScope.swift:
// 41-44 (the unavailable sentence). "on this Mac" is "on this device"
// on Linux; a store that is not open shows the failure (Linux's
// choice).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState } from './host';
import css from './settings.css?raw';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string): SettingsSpace {
  return {
    id,
    name,
    icon: 'phi:phi-icon-1',
    theme: 'pure',
    profileId: 'Default',
    deletable: true,
    profileLocked: id === 'default-space',
  };
}

const PROFILES = [{ id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 }];

function open(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({
    spaces: [space('default-space', 'Home'), space('s2', 'Play')],
    defaultSpace: 'default-space',
    profiles: PROFILES,
    ...state,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
  return host;
}

const picker = () => screen.getByRole<HTMLSelectElement>('combobox', { name: 'Pinned tab scope' });
const pick = (scope: string) => {
  fireEvent.change(picker(), { target: { value: scope } });
};
const dialog = () => screen.queryByRole('alertdialog');
const button = (name: string) =>
  within(screen.getByRole('alertdialog')).getByRole('button', { name });
const NARROWING =
  'Your current pinned tabs will be copied into each existing destination. The copies can ' +
  'then be changed independently.';
const BROADENING =
  'Pinned tabs from the existing destinations will be merged. Unchanged copies will be ' +
  'combined, while different versions will be kept.';

afterEach(() => {
  cleanup();
});

describe('the "Pinned tab scope" row', () => {
  it('is in a card under the pane\u2019s two columns', () => {
    open();
    const card = picker().closest('.spaces-card');
    expect(card).not.toBeNull();
    const columns = document.querySelector('.spaces')!;
    expect(columns.contains(card)).toBe(false);
    expect(columns.compareDocumentPosition(card!) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(card!.textContent).toContain('Pinned tab scope');
  });

  it('offers Space, Profile and App, showing the store\u2019s scope (Profile by default)', () => {
    open();
    expect(Array.from(picker().options).map((o) => [o.value, o.textContent])).toEqual([
      ['space', 'Space'],
      ['profile', 'Profile'],
      ['app', 'App'],
    ]);
    expect(picker().value).toBe('profile');
    expect(picker().disabled).toBe(false);
  });

  it('says under its title what the scope shown means', () => {
    const host = open();
    const card = () => picker().closest('.spaces-card')!.textContent;
    expect(card()).toContain('Spaces using the same profile share pinned tabs.');
    act(() => {
      host.set({ pinScope: 'space' });
    });
    expect(picker().value).toBe('space');
    expect(card()).toContain('Each Space has its own pinned tabs.');
    act(() => {
      host.set({ pinScope: 'app' });
    });
    expect(card()).toContain('Pinned tabs are shared across all profiles and Spaces.');
  });

  it('is 120 wide', () => {
    expect(css).toMatch(/\.pin-scope-picker \{[^}]*width: 120px;/);
  });
});

describe('changing the pinned tab scope', () => {
  it('shows the new value at once and asks first, with the narrowing body for a narrower scope', () => {
    const host = open();
    pick('space');
    expect(picker().value).toBe('space');
    const box = screen.getByRole('alertdialog', { name: 'Change Pinned Tab Scope?' });
    expect(box.textContent).toContain(NARROWING);
    expect(
      within(box)
        .getAllByRole('button')
        .map((b) => b.textContent),
    ).toEqual(['Cancel', 'Change Scope']);
    // Change Scope is Mac's first button, the default one; it deletes nothing.
    expect(document.activeElement).toBe(button('Change Scope'));
    expect(button('Change Scope').classList.contains('danger')).toBe(false);
    expect(host.calls).toEqual([]);
  });

  it('uses the broadening body for a wider scope, against the store\u2019s scope', () => {
    const host = open({ pinScope: 'space' });
    pick('profile');
    expect(dialog()!.textContent).toContain(BROADENING);
    fireEvent.click(button('Cancel'));
    act(() => {
      host.set({ pinScope: 'app' });
    });
    pick('profile');
    expect(dialog()!.textContent).toContain(NARROWING);
  });

  it('puts the picker back on Cancel and on Escape, with no call', () => {
    const host = open();
    pick('app');
    fireEvent.click(button('Cancel'));
    expect(dialog()).toBeNull();
    expect(picker().value).toBe('profile');
    pick('app');
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(picker().value).toBe('profile');
    expect(host.calls).toEqual([]);
    // Escape closed the confirmation only, not the window.
    expect(screen.getAllByRole('tab').length).toBeGreaterThan(0);
  });

  it('sends the change with the Space selected in the pane on Change Scope', () => {
    const host = open();
    fireEvent.click(screen.getByText('Play'));
    pick('space');
    fireEvent.click(button('Change Scope'));
    expect(dialog()).toBeNull();
    expect(host.calls).toEqual(['setPinScope:space:s2']);
  });

  it('is disabled, showing the new value, until the client answers', () => {
    const host = open();
    pick('space');
    fireEvent.click(button('Change Scope'));
    expect(picker().disabled).toBe(true);
    expect(picker().value).toBe('space');
    // A state that is not the answer changes nothing.
    act(() => {
      host.set({ spaces: [space('default-space', 'Home'), space('s2', 'Play')] });
    });
    expect(picker().disabled).toBe(true);
    act(() => {
      host.set({ pinScope: 'space', pinScopeResult: 'changed' });
    });
    expect(picker().disabled).toBe(false);
    expect(picker().value).toBe('space');
    expect(dialog()).toBeNull();
  });

  it('says nothing when the store already had that scope', () => {
    const host = open();
    pick('app');
    fireEvent.click(button('Change Scope'));
    act(() => {
      host.set({ pinScopeResult: 'unchanged' });
    });
    expect(dialog()).toBeNull();
    expect(picker().disabled).toBe(false);
    expect(picker().value).toBe('profile');
  });

  it('puts the picker back and says so when the write failed', () => {
    const host = open();
    pick('space');
    fireEvent.click(button('Change Scope'));
    act(() => {
      host.set({ pinScopeResult: 'failed' });
    });
    expect(picker().value).toBe('profile');
    expect(picker().disabled).toBe(false);
    const box = screen.getByRole('alertdialog', { name: 'Pinned Tab Scope Wasn\u2019t Changed' });
    expect(box.textContent).toContain(
      'Your pinned tabs couldn\u2019t be rearranged on this device. Try again.',
    );
    expect(document.activeElement).toBe(button('OK'));
    fireEvent.click(button('OK'));
    expect(dialog()).toBeNull();
    // The next state does not bring it back.
    act(() => {
      host.set({ pinScopeResult: null });
    });
    expect(dialog()).toBeNull();
  });

  // The core held the change back; Linux cancels it
  // at once and says so without "Try again" (Mac keeps it pending instead,
  // SpacesSettingsView.swift:477-488).
  it('puts the picker back and says the change is held back when the core blocked it', () => {
    const host = open();
    pick('app');
    fireEvent.click(button('Change Scope'));
    act(() => {
      host.set({ pinScopeResult: 'blocked' });
    });
    expect(picker().value).toBe('profile');
    expect(picker().disabled).toBe(false);
    const box = screen.getByRole('alertdialog', { name: 'Pinned Tab Scope Wasn\u2019t Changed' });
    expect(box.textContent).toContain(
      'The pinned tab scope can\u2019t be changed right now. This can last up to 30 days after a Space is deleted. Your pinned tabs were not changed.',
    );
    expect(box.textContent).not.toContain('Try again');
    fireEvent.click(button('OK'));
    expect(dialog()).toBeNull();
  });

  it('says the local data is unavailable when the store is not open; Escape closes it alone', () => {
    const host = open();
    pick('app');
    fireEvent.click(button('Change Scope'));
    act(() => {
      host.set({ pinScopeResult: 'unavailable' });
    });
    const box = screen.getByRole('alertdialog', { name: 'Pinned Tab Scope Wasn\u2019t Changed' });
    expect(box.textContent).toContain('Local browser data is unavailable.');
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(screen.getAllByRole('tab').length).toBeGreaterThan(0);
  });
});
