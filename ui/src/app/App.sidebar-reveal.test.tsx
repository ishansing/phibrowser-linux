// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The hidden sidebar over the web content: started by the pointer at the window's
// left edge, kept while it is used, and the web content whole again after it.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { createClientStore, FakeBridge, type PointerZone } from '../bridge';
import { App } from './App';

let observers: (() => void)[] = [];
let drawnWidth = 260;

class FakeResizeObserver {
  constructor(callback: () => void) {
    observers.push(callback);
  }
  observe(): void {
    // jsdom has no layout: the test calls the callbacks.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

beforeEach(() => {
  observers = [];
  drawnWidth = 260;
  vi.useFakeTimers();
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.spyOn(Element.prototype, 'getBoundingClientRect').mockImplementation(function (this: Element) {
    // jsdom has no layout: everything else is empty.
    if (!this.classList.contains('sidebar')) return new DOMRect();
    // The revealed sidebar stands 5 inside the window's edges, the docked one on them.
    return this.closest('[data-sidebar-revealed]')
      ? new DOMRect(5, 5, drawnWidth, 790)
      : new DOMRect(0, 0, drawnWidth, 800);
  });
});

afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const HIDDEN = { layout_mode: 'performance', sidebar: { width: 260, hidden: true } };

function setup(first: Record<string, unknown> = HIDDEN) {
  const bridge = new FakeBridge();
  const view = render(<App client={createClientStore(bridge)} />);
  const emit = (state: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const pass = (ms: number) => {
    act(() => {
      vi.advanceTimersByTime(ms);
    });
  };
  emit(first);
  pass(1000);
  return {
    bridge,
    emit,
    pass,
    unmount: view.unmount,
    zone: (zone: PointerZone) => {
      act(() => {
        bridge.emit({ type: 'pointer_zone', zone });
      });
    },
    overlay: (open: boolean) => {
      act(() => {
        bridge.emit({ type: 'overlay_open', open });
      });
    },
    shell: () => document.querySelector<HTMLElement>('.shell')!,
    aside: () => document.querySelector<HTMLElement>('aside.sidebar')!,
    shown: () => document.querySelector('.shell[data-sidebar-revealed]') !== null,
    covers: () => bridge.sent.filter((m) => m.type === 'content_cover').map((m) => m.left),
  };
}

/** Shown from the edge, the pointer in the sidebar, its shortest time over. */
function revealed(first?: Record<string, unknown>) {
  const s = setup(first);
  s.zone('left_edge');
  s.pass(150);
  fireEvent.pointerEnter(s.aside());
  s.zone('elsewhere');
  s.pass(1000);
  expect(s.shown()).toBe(true);
  return s;
}

describe.each(['performance', 'balanced'])('the hidden sidebar at the left edge (%s)', (mode) => {
  const first = { ...HIDDEN, layout_mode: mode };

  it('shows, usable, and takes its panel and shadow of the web content, at once (no slide)', () => {
    const s = setup(first);
    expect(s.covers()).toEqual([]);
    s.zone('left_edge');
    s.pass(150);
    expect(s.shown()).toBe(true);
    expect(s.shell().hasAttribute('data-sidebar-hidden')).toBe(false);
    expect(s.shell().hasAttribute('data-sidebar-toggling')).toBe(false);
    expect(s.aside().hasAttribute('inert')).toBe(false);
    expect(document.querySelector('.resize-edge')).not.toBeNull();
    expect(s.bridge.sent).toContainEqual({ type: 'content_cover', left: 275, duration_ms: 0 });
  });

  it('goes after the pointer left it, and the web content is whole again', () => {
    const s = revealed(first);
    fireEvent.pointerLeave(s.aside());
    s.pass(120);
    expect(s.shown()).toBe(false);
    expect(s.aside().hasAttribute('inert')).toBe(true);
    expect(s.covers()).toEqual([275, 0]);
  });
});

/** The edge handle pressed and moved to |clientX|; the width the client is told. */
function dragEdge(s: ReturnType<typeof setup>, clientX: number) {
  fireEvent.pointerDown(document.querySelector('.resize-edge')!, { button: 0 });
  act(() => {
    document.dispatchEvent(new MouseEvent('pointermove', { clientX }));
    document.dispatchEvent(new MouseEvent('pointerup', { clientX }));
  });
  return s.bridge.sent.filter((m) => m.type === 'set_sidebar_width').map((m) => m.width);
}

describe('a drag of the edge', () => {
  it('leaves the revealed panel edge under the pointer', () => {
    expect(dragEdge(revealed(), 305)).toEqual([300]);
  });

  it('measures the docked sidebar from the window edge', () => {
    const s = setup({ layout_mode: 'performance', sidebar: { width: 260 } });
    expect(dragEdge(s, 300)).toEqual([300]);
  });
});

describe('the cover', () => {
  it('follows the width while the edge is dragged, each width once', () => {
    const s = revealed();
    drawnWidth = 317;
    act(() => {
      for (const changed of observers) changed();
      for (const changed of observers) changed();
    });
    expect(s.covers()).toEqual([275, 332]);
  });

  it('is nothing for a sidebar that is not hidden', () => {
    const s = setup({ layout_mode: 'performance', sidebar: { width: 260 } });
    s.zone('left_edge');
    s.pass(5000);
    expect(s.covers()).toEqual([]);
  });

  it('ends when the sidebar is docked again, without a flight that never ends', () => {
    const s = revealed();
    s.emit({ sidebar: { width: 260 } });
    expect(s.shown()).toBe(false);
    expect(s.covers()).toEqual([275, 0]);
    expect(s.shell().hasAttribute('data-sidebar-toggling')).toBe(false);
  });

  it('ends when a page goes fullscreen, and none comes under it', () => {
    const s = revealed();
    s.emit({ content_fullscreen: { active: true } });
    expect(s.covers()).toEqual([275, 0]);
    s.zone('left_edge');
    s.pass(5000);
    expect(s.shown()).toBe(false);
  });

  it('ends with a layout switch, which calls a pending one off too', () => {
    const s = revealed();
    s.emit({ layout_mode: 'balanced' });
    expect(s.shown()).toBe(false);
    expect(s.covers()).toEqual([275, 0]);
    s.pass(1000);
    s.zone('left_edge');
    s.pass(100);
    s.emit({ layout_mode: 'performance' });
    s.pass(100);
    expect(s.shown()).toBe(false);
  });

  it('is called off by the sidebar docked while it is pending', () => {
    const s = setup();
    s.zone('left_edge');
    s.pass(100);
    s.emit({ sidebar: { width: 260 } });
    s.pass(5000);
    expect(s.shown()).toBe(false);
    expect(s.covers()).toEqual([]);
  });

  it('has no wait to go left over after the sidebar was docked and hidden again', () => {
    const s = revealed();
    s.pass(1000);
    s.zone('elsewhere');
    s.pass(60);
    s.emit({ sidebar: { width: 260 } });
    s.emit(HIDDEN);
    s.zone('left_edge');
    s.pass(350);
    expect(s.shown()).toBe(true);
    s.pass(2000);
    expect(s.shown()).toBe(true);
  });

  it('ends when the window is hidden', () => {
    const s = revealed();
    vi.spyOn(document, 'visibilityState', 'get').mockReturnValue('hidden');
    act(() => {
      document.dispatchEvent(new Event('visibilitychange'));
    });
    expect(s.covers()).toEqual([275, 0]);
  });

  it('ends with the page', () => {
    const s = revealed();
    s.unmount();
    expect(s.covers()).toEqual([275, 0]);
  });
});

describe('the revealed sidebar stays', () => {
  it('while a menu or a panel of the overlay is open', () => {
    const s = revealed();
    s.overlay(true);
    fireEvent.pointerLeave(s.aside());
    s.pass(5000);
    expect(s.shown()).toBe(true);
    s.overlay(false);
    s.pass(120);
    expect(s.shown()).toBe(false);
  });

  it('while its edge is dragged past the pointer', () => {
    const s = revealed();
    fireEvent.pointerDown(document.querySelector('.resize-edge')!, { button: 0 });
    fireEvent.pointerLeave(s.aside());
    s.pass(5000);
    expect(s.shown()).toBe(true);
    fireEvent.pointerUp(document);
    s.pass(120);
    expect(s.shown()).toBe(false);
  });

  it('while the New Space form is open', () => {
    const s = revealed({
      ...HIDDEN,
      spaces: {
        current: 'a',
        items: [
          {
            id: 'a',
            name: 'A',
            color: '',
            icon: '',
            theme: '',
            profile: '',
            profile_id: 'Default',
          },
        ],
        profiles: [{ id: 'Default', name: 'Person 1' }],
      },
    });
    act(() => {
      s.bridge.emit({ type: 'open_create_form' });
    });
    expect(document.querySelector('.create-space-overlay')).not.toBeNull();
    fireEvent.pointerLeave(s.aside());
    s.pass(5000);
    expect(s.shown()).toBe(true);
  });
});

it('gives the keyboard back to the web page when it goes with the focus inside', () => {
  const s = revealed();
  act(() => {
    screen.getAllByRole('button', { name: 'Toggle Sidebar' })[0]!.focus();
  });
  fireEvent.pointerLeave(s.aside());
  s.pass(120);
  expect(s.bridge.sent).toContainEqual({ type: 'focus_content' });
});
