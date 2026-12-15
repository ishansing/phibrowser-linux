// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// When the hidden sidebar slides over the web content and when it goes again
// (Mac FloatingSidebarHostViewController.swift:903-929, :1333-1360, :1515-1560).

import { act, renderHook } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { useSidebarReveal, type SidebarRevealInput } from './use-sidebar-reveal';

beforeEach(() => {
  vi.useFakeTimers();
});

afterEach(() => {
  vi.useRealTimers();
});

const AWAY: SidebarRevealInput = { enabled: true, zone: 'elsewhere', inside: false, held: false };

function setup(first: Partial<SidebarRevealInput> = {}) {
  let input = { ...AWAY, ...first };
  const hook = renderHook((props: SidebarRevealInput) => useSidebarReveal(props), {
    initialProps: input,
  });
  return {
    set: (change: Partial<SidebarRevealInput>) => {
      input = { ...input, ...change };
      hook.rerender(input);
    },
    pass: (ms: number) => {
      act(() => {
        vi.advanceTimersByTime(ms);
      });
    },
    shown: () => hook.result.current,
    unmount: hook.unmount,
  };
}

/** Hidden for long enough, then shown from the edge with the pointer in the sidebar. */
function revealed() {
  const it = setup();
  it.pass(1000);
  it.set({ zone: 'left_edge' });
  it.pass(150);
  it.set({ zone: 'elsewhere', inside: true });
  return it;
}

describe('showing', () => {
  it('waits for 150 ms at the left edge', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'left_edge' });
    s.pass(149);
    expect(s.shown()).toBe(false);
    s.pass(1);
    expect(s.shown()).toBe(true);
  });

  it('does not come for a pointer that only passes, nor add its visits up', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'left_edge' });
    s.pass(100);
    s.set({ zone: 'elsewhere' });
    s.pass(1000);
    s.set({ zone: 'left_edge' });
    s.pass(100);
    expect(s.shown()).toBe(false);
  });

  it('waits as long for a pointer that left past the edge, from the moment it left', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'left_edge' });
    s.pass(100);
    s.set({ zone: 'past_left' });
    s.pass(149);
    expect(s.shown()).toBe(false);
    s.pass(1);
    expect(s.shown()).toBe(true);
  });

  it('does not come for a pointer that is back in the page before that', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'past_left' });
    s.pass(100);
    s.set({ zone: 'elsewhere' });
    s.pass(5000);
    expect(s.shown()).toBe(false);
  });

  it('does not come in the first 350 ms after the sidebar was hidden', () => {
    const s = setup({ zone: 'left_edge' });
    s.pass(349);
    expect(s.shown()).toBe(false);
    s.pass(1);
    expect(s.shown()).toBe(true);
  });

  it('never comes while it is not enabled', () => {
    const s = setup({ enabled: false, zone: 'left_edge' });
    s.pass(5000);
    expect(s.shown()).toBe(false);
  });
});

describe('hiding', () => {
  it('waits for 120 ms after the pointer left', () => {
    const s = revealed();
    s.pass(1000);
    s.set({ inside: false });
    s.pass(119);
    expect(s.shown()).toBe(true);
    s.pass(1);
    expect(s.shown()).toBe(false);
  });

  it('stays for at least 500 ms', () => {
    const s = revealed();
    s.set({ inside: false });
    s.pass(499);
    expect(s.shown()).toBe(true);
    s.pass(1);
    expect(s.shown()).toBe(false);
  });

  it('is called off by a pointer that comes back', () => {
    const s = revealed();
    s.pass(1000);
    s.set({ inside: false });
    s.pass(100);
    s.set({ inside: true });
    s.pass(5000);
    expect(s.shown()).toBe(true);
  });

  it.each(['left_edge', 'beside_cover', 'past_left'] as const)(
    'waits while the pointer, once in the sidebar, is %s',
    (zone) => {
      const s = revealed();
      s.pass(1000);
      s.set({ inside: false, zone });
      s.pass(5000);
      expect(s.shown()).toBe(true);
      s.set({ zone: 'elsewhere' });
      s.pass(120);
      expect(s.shown()).toBe(false);
    },
  );

  it.each([
    ['the zone first', { zone: 'past_left' }, { inside: false }],
    ['the sidebar first', { inside: false }, { zone: 'past_left' }],
  ] as const)('waits while it is past the edge, told of %s', (_, first, second) => {
    const s = revealed();
    s.pass(1000);
    s.set(first);
    s.pass(20);
    s.set(second);
    s.pass(5000);
    expect(s.shown()).toBe(true);
  });

  it('waits past the edge too after a rest at the edge of the shown sidebar', () => {
    const s = revealed();
    s.pass(1000);
    s.set({ zone: 'left_edge' });
    s.pass(1000);
    s.set({ zone: 'past_left' });
    s.pass(0);
    s.set({ inside: false });
    s.pass(5000);
    expect(s.shown()).toBe(true);
  });

  it('goes when the pointer left past the edge and never was in the sidebar', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'past_left' });
    s.pass(150);
    expect(s.shown()).toBe(true);
    s.pass(500);
    expect(s.shown()).toBe(false);
  });

  it('does not come back for the same pointer outside: it has to come in first', () => {
    const s = setup();
    s.pass(1000);
    s.set({ zone: 'past_left' });
    s.pass(150); // Shown; its wait to go starts with the render after this.
    expect(s.shown()).toBe(true);
    s.pass(500);
    expect(s.shown()).toBe(false);
    s.pass(5000);
    expect(s.shown()).toBe(false);
  });

  it('waits while something of the sidebar is held, and counts again after it', () => {
    const s = revealed();
    s.pass(1000);
    s.set({ inside: false, held: true });
    s.pass(5000);
    expect(s.shown()).toBe(true);
    s.set({ held: false });
    s.pass(119);
    expect(s.shown()).toBe(true);
    s.pass(1);
    expect(s.shown()).toBe(false);
  });

  it('is at once when it is no longer enabled, also while held', () => {
    const s = revealed();
    s.set({ held: true });
    s.set({ enabled: false });
    expect(s.shown()).toBe(false);
  });

  it('starts hidden when it is enabled again, with nothing left of the wait before', () => {
    const s = revealed();
    s.set({ enabled: false, inside: false });
    s.set({ enabled: true });
    expect(s.shown()).toBe(false);
    s.pass(5000);
    expect(s.shown()).toBe(false);
  });
});

it('leaves no timer behind', () => {
  const s = setup({ zone: 'left_edge' });
  s.unmount();
  expect(vi.getTimerCount()).toBe(0);
});
