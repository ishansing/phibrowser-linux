// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The General pane's Theme section. Expectation sources:
// Mac GeneralSettingView.swift:48-57 (Theme sits before Browsing), :80-99
// (the Color row of the default Space; disabled at opacity 0.4 and a divider
// and the hint row while userSpaces.count > 1), :117-127 (the hint and the
// link to the Spaces pane); the sentence loses "and opacity" (Linux
// Spaces have a colour and no opacity).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { THEMES } from '../app/themes';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string, theme: string): SettingsSpace {
  return {
    id,
    name,
    icon: 'phi:phi-icon-mail',
    theme,
    profileId: 'Default',
    deletable: true,
    profileLocked: false,
  };
}

const HOME = space('default-space', 'Home', 'pure');
const PLAY = space('s2', 'Play', 'coral');
const HINT = 'You have more than one Space, so each Space sets its own color.';
const LINK = 'Edit in Spaces settings\u2026';

function general(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({
    spaces: [HOME],
    defaultSpace: 'default-space',
    profiles: [{ id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 1 }],
    ...state,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'General' }));
  return host;
}

const colourRow = () => screen.getByRole<HTMLButtonElement>('button', { name: /^Color/ });
const popup = () => screen.queryByRole('dialog', { name: 'Color' });
const swatch = (name: string) => within(popup()!).getByRole('button', { name });
const THEME = (id: string) => THEMES.find((t) => t.id === id)!.name;

afterEach(() => {
  cleanup();
});

describe('the General pane, Theme section', () => {
  it('is the first section, before Browsing', () => {
    general();
    const titles = screen.getAllByRole('heading', { level: 2 }).map((h) => h.textContent);
    expect(titles[0]).toBe('Theme');
    expect(titles.indexOf('Theme')).toBeLessThan(titles.indexOf('Browsing'));
  });

  it('with one Space opens the swatches, marks the default Space theme, and writes a press at once', () => {
    const host = general({ spaces: [HOME], defaultSpace: 'default-space' });
    expect(screen.queryByText(HINT)).toBeNull();
    expect(colourRow().disabled).toBe(false);
    fireEvent.click(colourRow());
    expect(swatch(THEME('pure')).getAttribute('aria-pressed')).toBe('true');
    fireEvent.click(swatch(THEME('coral')));
    expect(host.calls).toEqual(['setSpaceTheme:default-space:coral']);
    expect(popup()).toBeNull();
  });

  it('writes the sole Space when the default id names none', () => {
    const host = general({ spaces: [PLAY], defaultSpace: 'nowhere' });
    fireEvent.click(colourRow());
    expect(swatch(THEME('coral')).getAttribute('aria-pressed')).toBe('true');
    fireEvent.click(swatch(THEME('pure')));
    expect(host.calls).toEqual(['setSpaceTheme:s2:pure']);
  });

  it('with more than one Space greys the row, says why, and the link shows the Spaces pane', () => {
    const host = general({ spaces: [HOME, PLAY] });
    expect(colourRow().disabled).toBe(true);
    fireEvent.click(colourRow());
    expect(popup()).toBeNull();
    expect(screen.getByText(HINT)).toBeTruthy();
    expect(screen.getByRole('separator')).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: LINK }));
    expect(screen.getByRole('tab', { name: 'Spaces' }).getAttribute('aria-selected')).toBe('true');
    expect(host.calls).toEqual([]);
  });

  it('follows the state: a second Space closes an open popup and greys the row; back to one it works', () => {
    const host = general();
    fireEvent.click(colourRow());
    expect(popup()).not.toBeNull();
    act(() => {
      host.set({ spaces: [HOME, PLAY] });
    });
    expect(popup()).toBeNull();
    expect(colourRow().disabled).toBe(true);
    expect(screen.getByText(HINT)).toBeTruthy();
    act(() => {
      host.set({ spaces: [HOME] });
    });
    expect(popup()).toBeNull();
    expect(colourRow().disabled).toBe(false);
    expect(screen.queryByText(HINT)).toBeNull();
    fireEvent.click(colourRow());
    expect(popup()).not.toBeNull();
  });
});
