// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space strip.
import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { SpaceStrip } from './SpaceStrip';
import { centerScrollLeft } from './strip-scroll';
import { makeClient } from './test-helpers';
import { stubEmojiCanvas } from './test-emoji-canvas';
import type { PageMessage, ShellState, SpaceCardMessage, SpaceItem } from '../bridge';

// A stored emoji icon is drawn only where the machine draws it (jsdom has no
// canvas to say so).
beforeAll(() => {
  stubEmojiCanvas();
});
afterAll(() => {
  vi.unstubAllGlobals();
});

function space(id: string, over: Partial<SpaceItem> = {}): SpaceItem {
  return {
    id,
    name: `Space ${id}`,
    color: '#112233',
    icon: 'phi:phi-icon-mail',
    theme: '',
    profile: '',
    profile_id: 'Default',
    ...over,
  };
}
const ABC = [space('a'), space('b', { icon: 'phi:phi-icon-cloud' }), space('c')];
const state = (current: string, items: readonly SpaceItem[] = ABC) => ({
  spaces: { items, current, profiles: [] },
});

function setup(draft: { icon: string; theme: string } | null = null, onAdd = vi.fn()) {
  const utils = makeClient();
  const view = render(<SpaceStrip client={utils.client} draft={draft} onAdd={onAdd} />);
  return { ...utils, onAdd, view };
}

describe('the strip before the client has Spaces', () => {
  it('shows nothing', () => {
    setup();
    expect(screen.queryAllByRole('button')).toEqual([]);
  });
});

describe('the items', () => {
  it('are one button per Space in the client order, named for assistive tech only', () => {
    const { emit } = setup();
    emit(state('a'));
    const items = screen.getAllByRole('button', { name: /^Space [abc]$/ });
    expect(items.map((item) => item.getAttribute('aria-label'))).toEqual([
      'Space a',
      'Space b',
      'Space c',
    ]);
    // The icon, not the name, is what is drawn.
    for (const item of items) {
      expect(item.querySelector('svg')).not.toBeNull();
      expect(item.textContent).toBe('');
    }
  });

  it('are shown with a single Space too (the strip is always there)', () => {
    const { emit } = setup();
    emit(state('a', [space('a')]));
    expect(screen.getAllByRole('button', { name: 'Space a' })).toHaveLength(1);
    expect(screen.getByRole('button', { name: 'New Space' })).not.toBeNull();
  });

  it('mark this window\u2019s current Space, and follow it', () => {
    const { emit } = setup();
    emit(state('b'));
    const pressed = () =>
      screen
        .getAllByRole('button', { name: /^Space [abc]$/ })
        .map((item) => item.getAttribute('aria-pressed'));
    expect(pressed()).toEqual(['false', 'true', 'false']);
    emit(state('c'));
    expect(pressed()).toEqual(['false', 'false', 'true']);
  });

  it('have no limit: a thousand Spaces are a thousand items in one row', () => {
    const many = Array.from({ length: 1000 }, (_, n) => space(`s${String(n)}`));
    const { emit } = setup();
    emit(state('s500', many));
    expect(screen.getAllByRole('button', { name: /^Space s/ })).toHaveLength(1000);
    const track = document.querySelector('.space-track');
    expect(track?.querySelectorAll('.space-item')).toHaveLength(1000);
  });
});

describe('switching', () => {
  it('asks for the Space when the mouse goes down, not when it comes up', () => {
    const { bridge, emit } = setup();
    emit(state('a'));
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space b' }), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'space_select', space_id: 'b' }]);
  });

  it('asks once for a whole click, and not for another button or a modified click', () => {
    const { bridge, emit } = setup();
    emit(state('a'));
    const item = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerDown(item, { button: 0 });
    fireEvent.click(item, { detail: 1 });
    expect(bridge.sent).toHaveLength(1);
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space c' }), { button: 2 });
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space c' }), {
      button: 0,
      ctrlKey: true,
    });
    expect(bridge.sent).toHaveLength(1);
  });

  it('works from the keyboard too (Enter or Space on a focused item)', () => {
    const { bridge, emit } = setup();
    emit(state('a'));
    fireEvent.click(screen.getByRole('button', { name: 'Space c' }), { detail: 0 });
    expect(bridge.sent).toEqual([{ type: 'space_select', space_id: 'c' }]);
  });

  it('does not ask for the Space the window already shows', () => {
    const { bridge, emit } = setup();
    emit(state('a'));
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space a' }), { button: 0 });
    expect(bridge.sent).toEqual([]);
  });
});

describe('the hover card', () => {
  beforeEach(() => {
    vi.useFakeTimers();
  });
  afterEach(() => {
    vi.useRealTimers();
  });

  let sent: readonly PageMessage[] = [];
  const start = (onAdd = vi.fn()) => {
    const utils = setup(null, onAdd);
    sent = utils.bridge.sent;
    return utils;
  };
  // A real pointer coming onto an item: the enter, then a move that moved.
  const hover = (name: string) => {
    const item = screen.getByRole('button', { name });
    fireEvent.pointerEnter(item);
    fireEvent.pointerMove(item, { movementX: 1 });
  };
  /** The card the strip last asked the client to show, null once it asked for none. */
  const card = (): SpaceCardMessage | null => {
    const last = sent.filter((m) => m.type === 'space_card' || m.type === 'space_card_hide').at(-1);
    return last?.type === 'space_card' ? last : null;
  };
  const cards = () => sent.filter((m) => m.type === 'space_card').length;

  // The overlay draws it (Mac's own panel, SpacesStripView.swift:3104-3116): the shell page
  // cannot draw over the web content.
  it('draws no card itself: it asks the client to show one', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
    expect(screen.queryByRole('tooltip')).toBeNull();
  });

  // Mac SpacesStripView.swift:1562-1564: no card while the icon picker is open,
  // and the one up goes.
  it('stays away while the icon picker is open, and comes again after', () => {
    const { bridge, emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
    act(() => {
      bridge.emit({ type: 'icon_picker_state', open: true });
    });
    expect(card()).toBeNull();
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(card()).toBeNull();
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space a' }));
    act(() => {
      bridge.emit({ type: 'icon_picker_state', open: false });
    });
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
  });

  // Mac's HoverShield holds every other hover while a pin's picker is open
  // (PinnedTabItem.swift:407-409).
  it('stays away while a pinned cell\u2019s icon picker is open', () => {
    const { bridge, emit } = start();
    emit(state('a'));
    act(() => {
      bridge.emit({ type: 'pin_icon_picker_state', open: true, guid: 'g' });
    });
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(card()).toBeNull();
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    act(() => {
      bridge.emit({ type: 'pin_icon_picker_state', open: false, guid: 'g' });
    });
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
  });

  it('comes up after 0.3 seconds on an item, with its name and its place (the keycaps)', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(299);
    });
    expect(card()).toBeNull();
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(card()).toMatchObject({ name: 'Space b', profile: '', index: 1 });
  });

  // Mac :2697-2700: the window theme's accent for the window's appearance, which the
  // window (App) resolves.
  it("carries the window's accent and appearance", () => {
    const utils = makeClient();
    sent = utils.bridge.sent;
    render(
      <SpaceStrip
        client={utils.client}
        draft={null}
        onAdd={vi.fn()}
        cardLook={{ accent: '#A94343', dark: true }}
      />,
    );
    utils.emit(state('a'));
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ accent: '#A94343', dark: true });
  });

  // Mac opens the card at where the pointer is when it comes up, and leaves it there while
  // the pointer moves on the item (SpacesStripView.swift:2843-2848, :2946).
  it('says where the pointer was when it came up, and nothing more as it moves', () => {
    const { emit } = start();
    emit(state('a'));
    const item = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerEnter(item, { clientX: 60, clientY: 50 });
    fireEvent.pointerMove(item, { clientX: 64, clientY: 52, movementX: 4, movementY: 2 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ x: 64, y: 52 });
    const before = cards();
    fireEvent.pointerMove(item, { clientX: 70, clientY: 60, movementX: 6, movementY: 8 });
    expect(cards()).toBe(before);
  });

  // Walking pip to pip is a new presentation: the card opens at the pointer
  // on the next item (:2944-2946).
  it('opens at the pointer again on the next item', () => {
    const { emit } = start();
    emit(state('a'));
    const b = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerEnter(b, { clientX: 60, clientY: 50 });
    fireEvent.pointerMove(b, { clientX: 60, clientY: 50, movementX: 1 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    fireEvent.pointerLeave(b);
    const c = screen.getByRole('button', { name: 'Space c' });
    fireEvent.pointerEnter(c, { clientX: 90, clientY: 51 });
    fireEvent.pointerMove(c, { clientX: 90, clientY: 51, movementX: 3 });
    expect(card()).toMatchObject({ name: 'Space c', x: 90, y: 51 });
  });

  // A window that appears under a resting pointer gets an enter and a move
  // that did not move (the browser's synthesized move; on Wayland at a place
  // that may belong to another window). Mac starts the card on the
  // pointer's hover (.onHover, SpacesStripView.swift:1457-1464) and presents
  // it only under the real pointer (:2935-2937): the strip starts the card at
  // the first move over the item that moved.
  it('starts no card for a pointer that has not moved, and one at its first real move', () => {
    const { emit } = start();
    emit(state('a'));
    const b = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerEnter(b, { clientX: 48, clientY: 20 });
    fireEvent.pointerMove(b, { clientX: 48, clientY: 20, movementX: 0, movementY: 0 });
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(card()).toBeNull();
    fireEvent.pointerMove(b, { clientX: 49, clientY: 20, movementX: 1, movementY: 0 });
    act(() => {
      vi.advanceTimersByTime(299);
    });
    expect(card()).toBeNull();
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(card()).toMatchObject({ name: 'Space b', x: 49, y: 20 });
    // Moving on over the item starts nothing again.
    const before = cards();
    fireEvent.pointerMove(b, { clientX: 52, clientY: 21, movementX: 3, movementY: 1 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(cards()).toBe(before);
  });

  // Blink gives the first move after the pointer comes back from another surface (the web
  // content, another window) no movement; its place differs from where this page last saw the
  // pointer, so it is a real move.
  it('starts a card for a pointer that comes back at another place with no movement', () => {
    const { emit } = start();
    emit(state('a'));
    const a = screen.getByRole('button', { name: 'Space a' });
    fireEvent.pointerEnter(a, { clientX: 20, clientY: 20 });
    fireEvent.pointerMove(a, { clientX: 20, clientY: 20, movementX: 2 });
    fireEvent.pointerLeave(a);
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    const b = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerEnter(b, { clientX: 48, clientY: 20 });
    fireEvent.pointerMove(b, { clientX: 48, clientY: 20, movementX: 0, movementY: 0 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ name: 'Space b', x: 48, y: 20 });
  });

  it('starts no card after a leave for an enter that did not move', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    const b = screen.getByRole('button', { name: 'Space b' });
    fireEvent.pointerLeave(b);
    // Within the hand-off, an item entered by a pointer that has not moved.
    const c = screen.getByRole('button', { name: 'Space c' });
    fireEvent.pointerEnter(c);
    fireEvent.pointerMove(c, { movementX: 0, movementY: 0 });
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(card()).toBeNull();
  });

  // Mac SpacesStripView.swift:1679-1686, :2687-2720
  // (Mac :2709-2712): the profile's name stands after the Space's name unless
  // the user has one profile and the Space is on it.
  const TWO = [
    { id: 'Default', name: 'Person 1' },
    { id: 'P2', name: 'Work' },
  ];
  const emitTwo = (emit: (s: ShellState) => void, items: readonly SpaceItem[]) => {
    emit({ spaces: { items, current: 'a', profiles: TWO } });
  };

  it('names the Space\u2019s profile', () => {
    const { emit } = start();
    emitTwo(emit, [
      space('a', { profile: 'Person 1' }),
      space('b', { profile: 'Work', profile_id: 'P2' }),
    ]);
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ name: 'Space b', profile: 'Work' });
  });

  it('names no profile with one profile and the Space on it (Mac :2709-2712)', () => {
    const { emit } = start();
    emit({
      spaces: {
        items: [space('a', { profile: 'Person 1' })],
        current: 'a',
        profiles: [{ id: 'Default', name: 'Person 1' }],
      },
    });
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ name: 'Space a', profile: '' });
  });

  it('names no profile for a Space without a name (Incognito, unlisted)', () => {
    const { emit } = start();
    emitTwo(emit, [space('a', { profile: '' })]);
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ profile: '' });
  });

  it('follows a renamed profile while the card is up', () => {
    const { emit } = start();
    emitTwo(emit, [space('a', { profile: 'Person 1' })]);
    hover('Space a');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()?.profile).toBe('Person 1');
    emitTwo(emit, [space('a', { profile: 'Home' })]);
    expect(card()?.profile).toBe('Home');
  });

  it('gives the tenth Space its place too (the overlay draws no keycaps from there on)', () => {
    const many = Array.from({ length: 12 }, (_, n) => space(`s${String(n)}`));
    const { emit } = start();
    emit(state('s0', many));
    hover('Space s9');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).toMatchObject({ name: 'Space s9', index: 9, profile: '' });
  });

  it('goes when the pointer leaves, and a quick pass shows none', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(cards()).toBe(0);
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    expect(card()).toBeNull();
  });

  it('moves to the next item at once while a card is up', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    hover('Space c');
    expect(card()?.name).toBe('Space c');
  });

  it('does not come back after a click until the pointer has left that item', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space b' }), { button: 0 });
    expect(card()).toBeNull();
    fireEvent.pointerEnter(screen.getByRole('button', { name: 'Space b' }));
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(card()).toBeNull();
    fireEvent.pointerLeave(screen.getByRole('button', { name: 'Space b' }));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(card()).not.toBeNull();
  });

  it('asks for no card again when nothing changed (one show per card)', () => {
    const { emit } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    emit(state('a'));
    expect(cards()).toBe(1);
  });

  it('takes its card away when the strip goes', () => {
    const { emit, view } = start();
    emit(state('a'));
    hover('Space b');
    act(() => {
      vi.advanceTimersByTime(300);
    });
    view.unmount();
    expect(card()).toBeNull();
  });
});

describe('the + button', () => {
  it('is called New Space, last in the row, and asks the page to open the form', () => {
    const { emit, onAdd } = setup();
    emit(state('a'));
    const add = screen.getByRole('button', { name: 'New Space' });
    expect(add.getAttribute('title')).toBe('New Space');
    const buttons = screen.getAllByRole('button');
    expect(buttons[buttons.length - 1]).toBe(add);
    fireEvent.click(add);
    expect(onAdd).toHaveBeenCalledTimes(1);
  });

  it('is outside the part that scrolls, so it stays at the end of the row', () => {
    const { emit } = setup();
    emit(state('a'));
    const add = screen.getByRole('button', { name: 'New Space' });
    expect(add.closest('.space-viewport')).toBeNull();
  });
});

describe('while the create form is open', () => {
  const draft = { icon: 'phi:phi-icon-cake', theme: 'mint' };

  it('keeps the items, but a mouse down on one does not switch', () => {
    const { bridge, emit } = setup(draft);
    emit(state('a'));
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Space b' }), { button: 0 });
    expect(bridge.sent).toEqual([]);
    expect(screen.getByRole('button', { name: 'Space b' }).getAttribute('aria-disabled')).toBe(
      'true',
    );
  });

  it('shows a dashed placeholder right after the current Space, with the chosen icon', () => {
    const { emit } = setup(draft);
    emit(state('b'));
    const track = document.querySelector('.space-track')!;
    const order = [...track.children].map((child) => child.getAttribute('aria-label') ?? '(new)');
    expect(order).toEqual(['Space a', 'Space b', '(new)', 'Space c']);
    const placeholder = track.querySelector('.space-item.creating')!;
    expect(placeholder.getAttribute('aria-hidden')).toBe('true');
    expect(placeholder.querySelector('svg')).not.toBeNull();
  });

  it('has the current item without its selection block while the placeholder is shown', () => {
    const { emit } = setup(draft);
    emit(state('b'));
    expect(screen.getByRole('button', { name: 'Space b' }).getAttribute('aria-pressed')).toBe(
      'false',
    );
  });

  it('has no placeholder without the form', () => {
    const { emit } = setup(null);
    emit(state('b'));
    expect(document.querySelector('.space-item.creating')).toBeNull();
  });
});

describe('many Spaces', () => {
  it('centres the current item in the part that scrolls, and keeps to the ends', () => {
    // 28 per item: 24 wide and 4 apart; a 140 wide window shows 5.
    expect(centerScrollLeft(10, 100, 140)).toBe(10 * 28 + 12 - 70);
    expect(centerScrollLeft(0, 100, 140)).toBe(0);
    expect(centerScrollLeft(99, 100, 140)).toBe(100 * 28 - 4 - 140);
    expect(centerScrollLeft(3, 4, 140)).toBe(0);
  });

  it('puts the current item in view when the Space changes', () => {
    const many = Array.from({ length: 50 }, (_, n) => space(`s${String(n)}`));
    const { emit } = setup();
    expect(document.querySelector('.space-viewport')).toBeNull(); // Nothing until the list is there.
    emit(state('s0', many));
    const el = document.querySelector('.space-viewport')!;
    let left = 0;
    Object.defineProperty(el, 'clientWidth', { configurable: true, value: 140 });
    Object.defineProperty(el, 'scrollWidth', { configurable: true, value: 50 * 28 - 4 });
    Object.defineProperty(el, 'scrollLeft', {
      configurable: true,
      get: () => left,
      set: (value: number) => {
        left = value;
      },
    });
    emit(state('s30', many));
    expect(left).toBe(30 * 28 + 12 - 70);
  });

  it('slides by whole items with the wheel, and only for the vertical wheel', () => {
    const many = Array.from({ length: 50 }, (_, n) => space(`s${String(n)}`));
    const { emit } = setup();
    emit(state('s0', many));
    const el = document.querySelector('.space-viewport')!;
    let left = 0;
    Object.defineProperty(el, 'clientWidth', { configurable: true, value: 140 });
    Object.defineProperty(el, 'scrollWidth', { configurable: true, value: 50 * 28 - 4 });
    Object.defineProperty(el, 'scrollLeft', {
      configurable: true,
      get: () => left,
      set: (value: number) => {
        left = value;
      },
    });
    fireEvent.wheel(el, { deltaY: 28 });
    expect(left).toBe(28);
    fireEvent.wheel(el, { deltaY: 56 });
    expect(left).toBe(28 * 3);
    fireEvent.wheel(el, { deltaY: -28 });
    expect(left).toBe(28 * 2);
    fireEvent.wheel(el, { deltaY: -10000 });
    expect(left).toBe(0);
    fireEvent.wheel(el, { deltaY: 10000 });
    expect(left).toBe(50 * 28 - 4 - 140);
    left = 56;
    fireEvent.wheel(el, { deltaX: 40, deltaY: 0 });
    expect(left).toBe(56);
  });
});

// An agent task's pip, after the other Spaces (Mac
// SpacesStripView.swift:975-977, :1159-1169, :1336-1368).
describe('agent Spaces', () => {
  const agent = (id: string, badge?: string): SpaceItem => ({
    ...space(id, { name: id === 'agentspace-1' ? 'R1' : 'R2', icon: 'emoji:1F916' }),
    kind: 'agent',
    ...(badge === undefined ? {} : { badge }),
  });
  const badgeOf = (name: string) =>
    screen.getByRole('button', { name }).querySelector('.space-badge')?.getAttribute('data-badge');

  it('draw the badge the client sends in the corner of the pip, and none without one', () => {
    const { emit } = setup();
    emit(
      state('a', [
        space('a'),
        agent('agentspace-1', 'working'),
        { ...agent('agentspace-2'), name: 'R2' },
      ]),
    );
    expect(badgeOf('R1')).toBe('working');
    expect(badgeOf('R2')).toBeUndefined();
    expect(badgeOf('Space a')).toBeUndefined();
    for (const value of ['idle', 'error', 'completed', 'user']) {
      emit(state('a', [space('a'), agent('agentspace-1', value)]));
      expect(badgeOf('R1')).toBe(value);
    }
  });

  it('are set off by one divider before the first of them, drawn in the gap', () => {
    const { emit, view } = setup();
    emit(
      state('a', [space('a'), space('b'), agent('agentspace-1', 'idle'), agent('agentspace-2')]),
    );
    const dividers = view.container.querySelectorAll('.space-agent-divider');
    expect(dividers).toHaveLength(1);
    // Inside the first agent pip: the row's slots stay as they are.
    expect(dividers[0]?.closest('button')?.getAttribute('aria-label')).toBe('R1');
    expect(view.container.querySelectorAll('.space-track > *')).toHaveLength(4);
  });

  it('draw no divider without an agent Space', () => {
    const { emit, view } = setup();
    emit(state('a'));
    expect(view.container.querySelector('.space-agent-divider')).toBeNull();
  });

  it('switch on a press as any Space does', () => {
    const { bridge, emit } = setup();
    emit(state('a', [space('a'), agent('agentspace-1', 'working')]));
    fireEvent.pointerDown(screen.getByRole('button', { name: 'R1' }), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'space_select', space_id: 'agentspace-1' }]);
  });

  // Mac's only row is Show Transcript (:1444-1454); Linux keeps none.
  it('have no context menu: a right press asks for nothing', () => {
    const { bridge, emit } = setup();
    emit(state('a', [space('a'), agent('agentspace-1', 'working')]));
    const pip = screen.getByRole('button', { name: 'R1' });
    fireEvent.pointerDown(pip, { button: 2 });
    fireEvent.contextMenu(pip);
    expect(bridge.sent).toEqual([]);
  });
});

// The pip of a known agent's live task draws the agent's brand
// image in place of the Space's icon (Mac SpacesStripView.swift:1377-1392);
// without one it keeps the icon.
describe("an agent Space's brand image", () => {
  const agent = (more: Partial<SpaceItem> = {}): SpaceItem => ({
    ...space('agentspace-1', { name: 'R1', icon: 'emoji:1F916' }),
    kind: 'agent',
    ...more,
  });
  const pip = () => screen.getByRole('button', { name: 'R1' });
  const image = () => pip().querySelector('[data-agent-image]')?.getAttribute('data-agent-image');

  it('is drawn instead of the stored icon', () => {
    const { emit } = setup();
    emit(state('a', [space('a'), agent({ agent_image: 'agent-claude' })]));
    expect(image()).toBe('agent-claude');
    expect(pip().textContent).toBe('');
    expect(screen.getByRole('button', { name: 'Space a' }).querySelector('svg')).not.toBeNull();
  });

  it('leaves the icon for an agent without one and for a name this page lacks', () => {
    const { emit } = setup();
    emit(state('a', [space('a'), agent()]));
    expect(image()).toBeUndefined();
    expect(pip().textContent).toBe('\u{1F916}');
    emit(state('a', [space('a'), agent({ agent_image: 'agent-nobody' })]));
    expect(image()).toBeUndefined();
    expect(pip().textContent).toBe('\u{1F916}');
  });
});
