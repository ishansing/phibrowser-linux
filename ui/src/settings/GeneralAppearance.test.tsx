// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The General pane's Appearance section. Expectation
// sources: Mac GeneralSettingView.swift:166 (the section "Appearance"),
// :211-225 (the row "Color appearance": one picture card per choice, pressed:
// ThemeManager.setUserAppearanceChoice), ThemeManager.swift:20-35 (System,
// Light, Dark); the place between Theme and Browsing is Linux's (Mac's
// section also holds rows Linux does not have).
import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

function general(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost(state);
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'General' }));
  return host;
}

const cards = () => [
  ...screen.getByRole('radiogroup', { name: 'Color appearance' }).querySelectorAll('[role=radio]'),
];
const checked = () => cards().map((c) => c.getAttribute('aria-checked'));

afterEach(() => {
  cleanup();
});

describe('the General pane, Appearance section', () => {
  it('sits between Theme and Browsing', () => {
    general();
    const titles = screen.getAllByRole('heading', { level: 2 }).map((h) => h.textContent);
    expect(titles.slice(0, 3)).toEqual(['Theme', 'Appearance', 'Browsing']);
  });

  it('offers System, Light and Dark, System checked by default', () => {
    general();
    expect(cards().map((c) => c.textContent)).toEqual(['System', 'Light', 'Dark']);
    expect(checked()).toEqual(['true', 'false', 'false']);
  });

  it('checks the choice of the client and follows its state', () => {
    const host = general({ appearance: 'dark' });
    expect(checked()).toEqual(['false', 'false', 'true']);
    act(() => {
      host.set({ appearance: 'light' });
    });
    expect(checked()).toEqual(['false', 'true', 'false']);
  });

  it('asks the client for the card pressed', () => {
    const host = general();
    fireEvent.click(screen.getByRole('radio', { name: 'Dark' }));
    fireEvent.click(screen.getByRole('radio', { name: 'Light' }));
    fireEvent.click(screen.getByRole('radio', { name: 'System' }));
    expect(host.calls).toEqual([
      'setAppearance:dark',
      'setAppearance:light',
      'setAppearance:system',
    ]);
  });
});
