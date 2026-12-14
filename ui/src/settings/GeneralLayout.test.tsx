// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The General pane's "Layout mode" row (Balanced layout). Expectation
// sources: Mac GeneralSettingView.swift:160-173 (the section "Appearance"
// opens with the row "Layout mode", one picture card per mode in
// LayoutMode.allCases order, pressed: saveLayoutMode), :175 (a divider, then
// "Color appearance"); PhiPreferences.swift:30-45 (balanced, performance,
// comfortable; the texts "Balanced" and "Performance"). Comfortable is not
// built on Linux, so it has no card.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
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

const group = () => screen.getByRole('radiogroup', { name: 'Layout mode' });
const cards = () => [...group().querySelectorAll('[role=radio]')];
const checked = () => cards().map((c) => c.getAttribute('aria-checked'));

afterEach(() => {
  cleanup();
});

describe('the General pane, Layout mode row', () => {
  it('is the first row of the Appearance section, before Color appearance', () => {
    general();
    const section = screen.getByRole('heading', { name: 'Appearance', level: 2 }).parentElement!;
    const rows = within(section).getAllByRole('radiogroup');
    expect(rows.map((row) => row.getAttribute('aria-label'))).toEqual([
      'Layout mode',
      'Color appearance',
    ]);
  });

  it('offers Balanced and Performance, Performance checked by default', () => {
    general();
    expect(cards().map((c) => c.textContent)).toEqual(['Balanced', 'Performance']);
    expect(checked()).toEqual(['false', 'true']);
  });

  it('checks the mode of the client and follows its state', () => {
    const host = general({ layoutMode: 'balanced' });
    expect(checked()).toEqual(['true', 'false']);
    act(() => {
      host.set({ layoutMode: 'performance' });
    });
    expect(checked()).toEqual(['false', 'true']);
  });

  it('asks the client for the card pressed', () => {
    const host = general();
    fireEvent.click(within(group()).getByRole('radio', { name: 'Balanced' }));
    fireEvent.click(within(group()).getByRole('radio', { name: 'Performance' }));
    expect(host.calls).toEqual(['setLayoutMode:balanced', 'setLayoutMode:performance']);
  });
});
