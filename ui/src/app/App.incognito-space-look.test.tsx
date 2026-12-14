// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// While the window's current Space is an
// Incognito Space, Phi's own sidebar has the incognito look, the one of an
// incognito window (Mac BrowserThemeContext.swift:39-49, theme .incognito and
// the dark appearance; SpaceManager.swift:12611-12615, entering an Incognito
// Space takes Theme.incognito). A normal Space puts the system's appearance and
// its own theme back at once. The create form's preview is the chosen theme
// (CreateSpacePanel.swift:98-103; BrowserThemeContext.setTheme is refused only
// for a kiosk window, :187), in the dark appearance the context keeps.
import { act, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { PageMessage, ShellState, SpaceItem } from '../bridge';
import { styleValue, usedAppearance } from '../shared/appearance-test-helpers';
import { App } from './App';
import { makeClient, makeTab } from './test-helpers';
import { t } from './i18n';
import css from './shell.css?raw';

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

const NORMAL: SpaceItem = {
  id: 'a',
  name: 'Default',
  color: '#3A6FF8',
  icon: '',
  theme: '',
  profile: 'Person 1',
  profile_id: 'Default',
};
const MINT: SpaceItem = { ...NORMAL, id: 'b', name: 'Mint', theme: 'mint' };
const INCOGNITO: SpaceItem = {
  id: 'space.incognito.1',
  name: 'Incognito',
  color: '#5F6368',
  icon: 'emoji:1F977',
  theme: '',
  profile: '',
  profile_id: 'PhiIncognitoSpace',
  kind: 'incognito',
};
// #383838 at 0.8 over the page's stand-in for the dark window material.
const INCOGNITO_SIDEBAR = '#363636';

const spaces = (current: string): ShellState => ({
  spaces: { items: [NORMAL, MINT, INCOGNITO], current, profiles: [] },
});

function setup(current: string) {
  const { bridge, client, emit } = makeClient();
  const view = render(<App client={client} />);
  emit({ tabs: { items: [makeTab(1, { active: true })] } });
  emit(spaces(current));
  const shell = () => {
    const element = view.container.querySelector<HTMLElement>('.shell');
    if (!element) throw new Error('no shell');
    return element;
  };
  const island = (): PageMessage | undefined =>
    bridge.sent.filter((message) => message.type === 'island_colors').at(-1);
  const sidebar = (appearance: 'light' | 'dark' = 'light') =>
    styleValue(css, shell(), '--space-sidebar', appearance);
  return { bridge, emit, shell, island, sidebar };
}

describe('an Incognito Space as the current Space, the system light', () => {
  it('marks the document and draws the dark appearance', () => {
    const { shell } = setup(INCOGNITO.id);
    expect(document.documentElement.dataset['windowMode']).toBe('incognito');
    expect(usedAppearance(css, document.documentElement, 'light')).toBe('dark');
    expect(usedAppearance(css, shell(), 'light')).toBe('dark');
  });

  it("paints the sidebar in the incognito window's colour, the Space's theme or none", () => {
    const { sidebar } = setup(INCOGNITO.id);
    expect(sidebar('light')).toBe(INCOGNITO_SIDEBAR);
    expect(sidebar('dark')).toBe(INCOGNITO_SIDEBAR);
  });

  it('tells the client the incognito sidebar as the corner island', () => {
    const { island } = setup(INCOGNITO.id);
    expect(island()).toEqual({
      type: 'island_colors',
      ground: '#363636FF',
      glyph: '#FFFFFFCC',
      hover: '#FFFFFF14',
    });
  });

  it('takes the same dark as the system dark gives a normal Space', () => {
    const incognito = setup(INCOGNITO.id);
    const forced = styleValue(css, incognito.shell(), '--fg', 'light');
    expect(forced).toBe('rgb(255 255 255 / 80%)');
  });
});

describe('switching between an Incognito Space and normal Spaces', () => {
  it('puts the normal Space back at once, and the incognito look again on return', () => {
    const { emit, shell, sidebar, island } = setup(INCOGNITO.id);
    emit(spaces(NORMAL.id));
    expect(document.documentElement.dataset['windowMode']).toBeUndefined();
    expect(usedAppearance(css, shell(), 'light')).toBe('light');
    expect(sidebar('light')).toBe('#DADADA');
    expect(island()).toMatchObject({ ground: '#DADADAFF' });
    emit(spaces(INCOGNITO.id));
    expect(document.documentElement.dataset['windowMode']).toBe('incognito');
    expect(sidebar('light')).toBe(INCOGNITO_SIDEBAR);
  });

  it('keeps the theme of a normal Space through in, out and in again', () => {
    const { emit, sidebar, island } = setup(MINT.id);
    const mint = sidebar('light');
    expect(mint).not.toBe('#DADADA');
    emit(spaces(INCOGNITO.id));
    expect(sidebar('light')).toBe(INCOGNITO_SIDEBAR);
    emit(spaces(MINT.id));
    expect(sidebar('light')).toBe(mint);
    expect(island()).toMatchObject({ ground: '#B5D896FF' });
  });

  it('follows the system for the normal Space, as before', () => {
    const { emit, shell } = setup(INCOGNITO.id);
    emit(spaces(NORMAL.id));
    expect(usedAppearance(css, shell(), 'dark')).toBe('dark');
    expect(usedAppearance(css, shell(), 'light')).toBe('light');
  });
});

describe('the create form opened from an Incognito Space', () => {
  it('previews the chosen theme in the dark appearance, then the incognito look again', () => {
    const { bridge, shell, sidebar, island } = setup(INCOGNITO.id);
    act(() => {
      bridge.emit({ type: 'open_create_form' });
    });
    // The form is open: Mac previews the draft's theme (a random one, never
    // the Space's own), and the window stays in its dark appearance.
    expect(
      screen.getByRole('group', { name: t('sidebar.createSpace.colorPicker.label') }),
    ).toBeTruthy();
    expect(document.documentElement.dataset['windowMode']).toBe('incognito');
    expect(sidebar('light')).not.toBe(INCOGNITO_SIDEBAR);
    expect(sidebar('light')).toBe(sidebar('dark'));
    expect(usedAppearance(css, shell(), 'light')).toBe('dark');
    expect(island()).not.toMatchObject({ ground: '#363636FF' });
  });
});

describe('an incognito window', () => {
  it('keeps its look, with a normal Space item arriving', () => {
    const { bridge, client, emit } = makeClient();
    const view = render(<App client={client} />);
    emit({ window: { mode: 'incognito' } });
    emit(spaces(NORMAL.id));
    const shell = view.container.querySelector<HTMLElement>('.shell');
    if (!shell) throw new Error('no shell');
    expect(document.documentElement.dataset['windowMode']).toBe('incognito');
    expect(styleValue(css, shell, '--space-sidebar', 'light')).toBe(INCOGNITO_SIDEBAR);
    expect(bridge.sent.length).toBeGreaterThan(0);
  });
});
