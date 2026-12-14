// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Navigation pane's Peek section. Expectation source (Mac
// NavigationsSettingsView.swift:101-163): the section "Peek" with its
// description, above "URL Rules"; "Enable Peek View" with its description
// (without Mac's last sentence about the Comfortable layout, which Linux
// does not have); "Automatically peek from pinned tabs and bookmarks" and
// "Also peek links to the same site" with their descriptions (:121-139),
// the first disabled at 0.4 opacity while the switch is off, the second
// while the switch or the automatic one is off (:127-128, :138-139); "Peek
// panel size" with Large, Medium, Small, disabled at 0.4 opacity while the
// switch is off (:160-161).

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';

import { FakeSettingsHost } from './fake-host';
import type { SettingsState } from './host';
import css from './settings.css?raw';
import { SettingsApp } from './SettingsApp';

function openPane(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost(state);
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Navigation' }));
  return host;
}

const pane = () => screen.getByRole('tabpanel', { name: 'Navigation' });
const section = () => within(pane()).getByRole('region', { name: 'Peek' });
const toggle = () => within(section()).getByRole('switch', { name: 'Enable Peek View' });
const autoToggle = () =>
  within(section()).getByRole<HTMLButtonElement>('switch', {
    name: 'Automatically peek from pinned tabs and bookmarks',
  });
const sameSiteToggle = () =>
  within(section()).getByRole<HTMLButtonElement>('switch', {
    name: 'Also peek links to the same site',
  });
const disabledRow = (element: HTMLElement) =>
  element.closest('.row')?.classList.contains('row-disabled');
const size = () =>
  within(section()).getByRole<HTMLSelectElement>('combobox', { name: 'Peek panel size' });

afterEach(() => {
  cleanup();
});

describe('the Peek section of the Navigation pane', () => {
  it('stands above URL Rules', () => {
    openPane();
    expect(
      within(pane())
        .getAllByRole('heading')
        .map((heading) => heading.textContent),
    ).toEqual(['Peek', 'URL Rules']);
  });

  it('has Mac\u2019s texts and the four rows in order', () => {
    openPane();
    expect(section().textContent).toBe(
      'Peek' +
        'Preview a link without opening it in a new tab.' +
        'Enable Peek View' +
        'Shift-click a link, or choose \u201cOpen Link in Peek View\u201d, to preview it in a floating panel over the page.' +
        'Automatically peek from pinned tabs and bookmarks' +
        'Links that leave a pinned tab\u2019s or bookmark\u2019s site open in a Peek panel instead of a new tab.' +
        'Also peek links to the same site' +
        'Links in a pinned tab or bookmark that would open a new tab open in a Peek panel, even when they stay on the same site.' +
        'Peek panel size' +
        'LargeMediumSmall',
    );
    expect(toggle().getAttribute('aria-checked')).toBe('true');
    expect(autoToggle().getAttribute('aria-checked')).toBe('true');
    expect(sameSiteToggle().getAttribute('aria-checked')).toBe('false');
    expect(disabledRow(autoToggle())).toBe(false);
    expect(disabledRow(sameSiteToggle())).toBe(false);
    expect(size().value).toBe('large');
    expect(size().disabled).toBe(false);
  });

  it('shows what the client says', () => {
    const host = openPane({ peekView: true, peekPanelSize: 'small' });
    expect(size().value).toBe('small');
    act(() => {
      host.set({ peekView: false, peekPanelSize: 'medium' });
    });
    expect(toggle().getAttribute('aria-checked')).toBe('false');
    expect(size().value).toBe('medium');
  });

  it('sends the switch and waits for the client to move it', () => {
    const host = openPane();
    fireEvent.click(toggle());
    expect(host.calls).toContain('setPeekView:off');
    expect(toggle().getAttribute('aria-checked')).toBe('true');
    act(() => {
      host.set({ peekView: false });
    });
    fireEvent.click(toggle());
    expect(host.calls).toContain('setPeekView:on');
  });

  it('sends the chosen size and waits for the client to show it', () => {
    const host = openPane();
    fireEvent.change(size(), { target: { value: 'medium' } });
    expect(host.calls).toContain('setPeekPanelSize:medium');
    expect(size().value).toBe('large');
  });

  it('disables the size row while Peek is off', () => {
    const host = openPane({ peekView: false });
    expect(size().disabled).toBe(true);
    expect(size().closest('.row')?.classList.contains('row-disabled')).toBe(true);
    act(() => {
      host.set({ peekView: true });
    });
    expect(size().disabled).toBe(false);
    expect(size().closest('.row')?.classList.contains('row-disabled')).toBe(false);
  });

  it('sends the automatic switches and waits for the client to move them', () => {
    const host = openPane();
    fireEvent.click(autoToggle());
    fireEvent.click(sameSiteToggle());
    expect(host.calls).toEqual(['setAutoPeekView:off', 'setAutoPeekSameSite:on']);
    expect(autoToggle().getAttribute('aria-checked')).toBe('true');
    expect(sameSiteToggle().getAttribute('aria-checked')).toBe('false');
    act(() => {
      host.set({ autoPeekView: false, autoPeekSameSite: true });
    });
    expect(autoToggle().getAttribute('aria-checked')).toBe('false');
    expect(sameSiteToggle().getAttribute('aria-checked')).toBe('true');
  });

  it('disables the automatic row while Peek is off', () => {
    const host = openPane({ peekView: false, autoPeekView: false });
    expect(disabledRow(autoToggle())).toBe(true);
    expect(autoToggle().disabled).toBe(true);
    fireEvent.click(autoToggle());
    expect(host.calls).toEqual([]);
    act(() => {
      host.set({ peekView: true, autoPeekView: true });
    });
    expect(disabledRow(autoToggle())).toBe(false);
    expect(autoToggle().disabled).toBe(false);
  });

  it('disables the same-site row while Peek or the automatic switch is off', () => {
    const host = openPane({ autoPeekView: false });
    expect(disabledRow(sameSiteToggle())).toBe(true);
    fireEvent.click(sameSiteToggle());
    expect(host.calls).toEqual([]);
    act(() => {
      host.set({ peekView: false, autoPeekView: true });
    });
    expect(disabledRow(sameSiteToggle())).toBe(true);
    act(() => {
      host.set({ peekView: true });
    });
    expect(disabledRow(sameSiteToggle())).toBe(false);
  });

  it('shows the automatic row off and disabled after the client turns Peek off', () => {
    const host = openPane();
    fireEvent.click(toggle());
    expect(host.calls).toEqual(['setPeekView:off']);
    // The client stores the automatic switch with the master and sends both
    // back (Mac NavigationsSettingsView.swift:110-116).
    act(() => {
      host.set({ peekView: false, autoPeekView: false });
    });
    expect(autoToggle().getAttribute('aria-checked')).toBe('false');
    expect(disabledRow(autoToggle())).toBe(true);
    expect(disabledRow(sameSiteToggle())).toBe(true);
  });

  it('draws a disabled row at 0.4 opacity', () => {
    expect(css).toMatch(/\.row-disabled\s*\{[^}]*opacity:\s*0\.4;/);
  });
});
