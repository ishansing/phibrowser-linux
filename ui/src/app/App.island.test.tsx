// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The page tells the client the colours
// of the corner island (island_colors) whenever they change: a Space switch,
// a theme change of the current Space, the system appearance changing, an
// incognito window; and never again for the same colours.
import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { t } from './i18n';
import { makeClient, makeTab } from './test-helpers';
import type { PageMessage, ShellState, SpaceItem } from '../bridge';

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

/** The system's prefers-color-scheme, which a test can change while the page runs. */
class FakeScheme {
  private dark = false;
  private readonly listeners = new Set<() => void>();
  readonly matchMedia = (query: string) => {
    if (query !== '(prefers-color-scheme: dark)') throw new Error(`unexpected query ${query}`);
    const read = () => this.dark;
    return {
      get matches() {
        return read();
      },
      addEventListener: (_type: string, listener: () => void) => this.listeners.add(listener),
      removeEventListener: (_type: string, listener: () => void) => this.listeners.delete(listener),
    };
  };
  set(dark: boolean) {
    this.dark = dark;
    act(() => {
      for (const listener of this.listeners) listener();
    });
  }
}
let scheme = new FakeScheme();

beforeEach(() => {
  scheme = new FakeScheme();
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.stubGlobal('matchMedia', scheme.matchMedia);
});
afterEach(() => {
  vi.unstubAllGlobals();
});

const item = (id: string, theme: string): SpaceItem => ({
  id,
  name: `Space ${id}`,
  color: '#000000',
  icon: 'phi:phi-icon-mail',
  theme,
  profile: '',
  profile_id: 'Default',
});
const spaces = (current: string, themeOfB = 'mint'): ShellState => ({
  spaces: { items: [item('a', ''), item('b', themeOfB)], current, profiles: [] },
});

const DEFAULT_LIGHT = {
  type: 'island_colors',
  ground: '#DADADAFF',
  glyph: '#000000D9',
  hover: '#00000014',
};

function setup(first: ShellState = spaces('a')) {
  const { bridge, client, emit } = makeClient();
  render(<App client={client} />);
  emit(first);
  const islandMessages = (): PageMessage[] =>
    bridge.sent.filter((message) => message.type === 'island_colors');
  const splitMessages = (): PageMessage[] =>
    bridge.sent.filter((message) => message.type === 'split_style');
  return { emit, islandMessages, splitMessages };
}

describe('the island colours the page sends', () => {
  it('are sent once for the window as it starts', () => {
    const { islandMessages } = setup();
    expect(islandMessages()).toEqual([DEFAULT_LIGHT]);
  });

  it('follow a Space switch, once each way', () => {
    const { emit, islandMessages } = setup();
    emit(spaces('b'));
    emit(spaces('a'));
    expect(islandMessages()).toEqual([
      DEFAULT_LIGHT,
      { ...DEFAULT_LIGHT, ground: '#B5D896FF' },
      DEFAULT_LIGHT,
    ]);
  });

  it('follow a theme change of the current Space, with no switch', () => {
    const { emit, islandMessages } = setup(spaces('b'));
    emit(spaces('b', 'coral'));
    // The first is the page's before the client's first state.
    expect(islandMessages()).toEqual([
      DEFAULT_LIGHT,
      { ...DEFAULT_LIGHT, ground: '#B5D896FF' },
      { ...DEFAULT_LIGHT, ground: '#E4A2A0FF' },
    ]);
  });

  it('follow the system appearance changing', () => {
    const { islandMessages } = setup();
    scheme.set(true);
    expect(islandMessages()).toEqual([
      DEFAULT_LIGHT,
      { type: 'island_colors', ground: '#3A3A3AFF', glyph: '#FFFFFFCC', hover: '#FFFFFF14' },
    ]);
  });

  it('are not sent again while they stay the same', () => {
    const { emit, islandMessages } = setup();
    emit({ tabs: { items: [makeTab(1, { active: true })] } });
    emit(spaces('a'));
    scheme.set(false);
    expect(islandMessages()).toEqual([DEFAULT_LIGHT]);
  });

  it("of an incognito window are its dark sidebar's, whatever the system says", () => {
    const { islandMessages } = setup({ window: { mode: 'incognito' } });
    scheme.set(false);
    expect(islandMessages().at(-1)).toEqual({
      type: 'island_colors',
      ground: '#363636FF',
      glyph: '#FFFFFFCC',
      hover: '#FFFFFF14',
    });
  });
});

// Split view: the split style (split-style.ts) goes the same way, but for
// each Space the window shows: once as the page starts, again when the current
// Space, its colour or the appearance changes, not twice for the same Space
// and colours. In setup() the first is the page's before the client's first
// state, the second the first Space's.
const SPLIT_DEFAULT_LIGHT = {
  type: 'split_style',
  focus: '#3AA4D5FF',
  background: '#DADADAFF',
  divider: '#FAFAFAFF',
  border: '#0000000A',
};

const SPLIT_IRIS_LIGHT = { ...SPLIT_DEFAULT_LIGHT, focus: '#6357D9FF', background: '#A6A1EDFF' };

/** The New Space form opened from the sidebar, with the swatch `name` pressed. */
function previewInForm(name: string) {
  fireEvent.click(
    screen.getByRole('button', { name: t('sidebar.spacesStrip.addSpaceButtonTooltip') }),
  );
  fireEvent.click(screen.getByRole('button', { name }));
}

describe('the split style the page sends', () => {
  it('is not sent again while the Space and the colours stay the same', () => {
    const { emit, splitMessages } = setup();
    emit({ tabs: { items: [makeTab(1, { active: true })] } });
    emit(spaces('a'));
    expect(splitMessages()).toEqual([SPLIT_DEFAULT_LIGHT, SPLIT_DEFAULT_LIGHT]);
  });

  it("follows a Space switch to another theme's colour", () => {
    const { emit, splitMessages } = setup();
    emit(spaces('b', 'coral'));
    expect(splitMessages()).toEqual([
      SPLIT_DEFAULT_LIGHT,
      SPLIT_DEFAULT_LIGHT,
      { ...SPLIT_DEFAULT_LIGHT, focus: '#D95757FF', background: '#E4A2A0FF' },
    ]);
  });

  // Mac: the ring is the theme colour of the window's Space, in every Space
  // (SplitPaneHostView.swift:2003-2005, :2022-2028). The client keeps and
  // pushes the style for the Space that is current when the message arrives,
  // so every Space the window shows needs one, also of the colours just sent.
  it('is sent again when the window shows another Space of the same colours', () => {
    const { emit, splitMessages } = setup(spaces('a', ''));
    const sent = splitMessages().length;
    emit(spaces('b', ''));
    emit(spaces('a', ''));
    expect(splitMessages().slice(sent)).toEqual([SPLIT_DEFAULT_LIGHT, SPLIT_DEFAULT_LIGHT]);
  });

  it('is sent for a Space the New Space form just made, after the same preview', () => {
    const { emit, splitMessages } = setup();
    previewInForm('Iris');
    const sent = splitMessages().length;
    expect(splitMessages().at(-1)).toEqual(SPLIT_IRIS_LIGHT);
    emit({
      spaces: {
        items: [item('a', ''), item('b', 'mint'), item('c', 'iris')],
        current: 'c',
        profiles: [],
      },
    });
    expect(splitMessages().slice(sent)).toEqual([SPLIT_IRIS_LIGHT]);
  });

  it("goes back to the Space's own colours when the New Space form is cancelled", () => {
    const { splitMessages } = setup();
    previewInForm('Iris');
    fireEvent.click(screen.getByRole('button', { name: t('sidebar.createSpace.cancelButton') }));
    expect(splitMessages().at(-1)).toEqual(SPLIT_DEFAULT_LIGHT);
  });

  it('follows the system appearance changing', () => {
    const { splitMessages } = setup();
    scheme.set(true);
    expect(splitMessages()).toEqual([
      SPLIT_DEFAULT_LIGHT,
      SPLIT_DEFAULT_LIGHT,
      {
        type: 'split_style',
        focus: '#1E7099FF',
        background: '#3A3A3AFF',
        divider: '#252525FF',
        border: '#FFFFFF0F',
      },
    ]);
  });
});
