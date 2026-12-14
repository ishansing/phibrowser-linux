// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Incognito 03: an incognito Phi window is dark whatever the system says
// (Mac BrowserThemeContext.swift:41-50: theme .incognito, appearance dark,
// following neither shared one), with the incognito theme's one colour of its
// own, the window overlay background #383838 at 0.8 (ThemedColors.swift:
// 143-151); every other colour is the dark appearance's. A normal window
// follows the system as before. Read from the stylesheet the page ships, for
// the document the App really sets up.
import { act, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { parseClientMessage } from '../bridge';
import { rootTokens, styleValue, usedAppearance } from '../shared/appearance-test-helpers';
import { App } from './App';
import { makeClient, makeTab } from './test-helpers';
import css from './shell.css?raw';

import spacesFixture from '../../../protocol/fixtures/client-to-page/state-spaces.json?raw';

class FakeResizeObserver {
  observe(): void {
    // Not needed here.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
});
afterEach(() => {
  vi.unstubAllGlobals();
});

function setup(mode: 'incognito' | 'normal') {
  const { bridge, client, emit } = makeClient();
  const view = render(<App client={client} />);
  if (mode === 'incognito') emit({ window: { mode: 'incognito' } });
  emit({ tabs: { items: [makeTab(1, { active: true })] } });
  const shell = view.container.querySelector('.shell');
  if (!shell) throw new Error('no shell');
  return { view, shell, bridge };
}

/** #383838 at 0.8 over the page's stand-in for Mac's dark window material, #2D2D2D. */
const INCOGNITO_SIDEBAR = '#363636';

describe('an incognito window while the system is light', () => {
  it('draws the document in the dark appearance', () => {
    const { shell } = setup('incognito');
    expect(usedAppearance(css, document.documentElement, 'light')).toBe('dark');
    expect(usedAppearance(css, shell, 'light')).toBe('dark');
  });

  it("takes the dark appearance's colours", () => {
    const { shell } = setup('incognito');
    const value = (property: string) => styleValue(css, shell, property, 'light');
    // Mac DefaultColors.swift:24-42 (text), the sidebar-tab colour sets.
    expect(value('--fg')).toBe('rgb(255 255 255 / 80%)');
    expect(value('--muted')).toBe('#b3b3b3');
    expect(value('--tertiary')).toBe('rgb(255 255 255 / 30%)');
    expect(value('--row-selected')).toBe('rgb(255 255 255 / 29%)');
    expect(value('--row-hover')).toBe('rgb(255 255 255 / 4%)');
    expect(value('--field-fill')).toBe('rgb(255 255 255 / 4%)');
    expect(value('--strip-hover')).toBe('rgb(255 255 255 / 4%)');
    // DefaultColors.swift:49-52 and :9-12.
    expect(value('--space-window')).toBe('#252525');
    expect(value('--space-accent')).toBe('#1E7099');
  });

  it("paints the sidebar in the incognito theme's own colour", () => {
    const { shell } = setup('incognito');
    expect(styleValue(css, shell, '--space-sidebar', 'light')).toBe(INCOGNITO_SIDEBAR);
  });

  it("never takes a Space's theme", () => {
    const { shell, bridge } = setup('incognito');
    const spaces = parseClientMessage(spacesFixture);
    if (!spaces) throw new Error('a fixture the page does not read');
    act(() => {
      bridge.emit(spaces);
    });
    expect(styleValue(css, shell, '--space-sidebar', 'light')).toBe(INCOGNITO_SIDEBAR);
    expect(styleValue(css, shell, '--space-sidebar', 'dark')).toBe(INCOGNITO_SIDEBAR);
  });

  // One set of values: what the system's dark gives a normal window is what
  // the forced dark gives, token by token, so a later change reaches both.
  it('is the very dark a normal window gets from a dark system', () => {
    const incognito = setup('incognito');
    const tokens = rootTokens(css);
    const forced = tokens.map((token) => styleValue(css, incognito.shell, token, 'light'));
    incognito.view.unmount();
    const normal = setup('normal');
    const system = tokens.map((token) => styleValue(css, normal.shell, token, 'dark'));
    expect(forced).toEqual(system);
  });

  it("takes the dark picture of Phi's default icon", () => {
    const { bridge, view } = setup('incognito');
    bridge.emit({
      type: 'state',
      state: {
        tabs: { items: [makeTab(1, { url: 'chrome://newtab/', active: true })] },
      },
    });
    return vi.waitFor(() => {
      const source = view.container.querySelector('.tab-favicon source');
      expect(source?.getAttribute('media')).toBe('all');
    });
  });
});

describe('a normal window', () => {
  it('follows a light system', () => {
    const { shell } = setup('normal');
    const value = (property: string) => styleValue(css, shell, property, 'light');
    expect(usedAppearance(css, shell, 'light')).toBe('light');
    expect(value('--fg')).toBe('rgb(0 0 0 / 85%)');
    expect(value('--row-selected')).toBe('#fff');
    expect(value('--space-sidebar')).toBe('#DADADA');
    expect(value('--space-window')).toBe('#EAEAEA');
  });

  it('follows a dark system', () => {
    const { shell } = setup('normal');
    const value = (property: string) => styleValue(css, shell, property, 'dark');
    expect(usedAppearance(css, shell, 'dark')).toBe('dark');
    expect(value('--fg')).toBe('rgb(255 255 255 / 80%)');
    expect(value('--space-sidebar')).toBe('#3A3A3A');
  });

  it("takes the default icon's picture by the system", () => {
    const { bridge, view } = setup('normal');
    bridge.emit({
      type: 'state',
      state: {
        tabs: { items: [makeTab(1, { url: 'chrome://newtab/', active: true })] },
      },
    });
    return vi.waitFor(() => {
      const source = view.container.querySelector('.tab-favicon source');
      expect(source?.getAttribute('media')).toBe('(prefers-color-scheme: dark)');
    });
  });
});
