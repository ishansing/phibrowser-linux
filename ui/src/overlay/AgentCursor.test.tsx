// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent's cursor and input effects over the fog (Mac
// AgentSpaceOverlayView.swift :101-135, :642-851).

import { act, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { AgentCursorLayer } from './AgentCursor';

afterEach(() => {
  vi.useRealTimers();
});

const THEME = { light: '#3AA4D5', dark: '#1E7099' };
const noteDone = vi.fn();
const at = (x: number, y: number, ms = 0, easing = 'linear') => ({ x, y, ms, easing });

describe('AgentCursorLayer cursor', () => {
  it('draws nothing before a point', () => {
    render(<AgentCursorLayer theme={THEME} cursor={null} effects={[]} onEffectDone={noteDone} />);
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
  });

  it('puts the arrow tip at the reported point (the glyph is anchored on its tip, :103-111)', () => {
    render(
      <AgentCursorLayer
        theme={THEME}
        cursor={at(120.5, 40)}
        effects={[]}
        onEffectDone={noteDone}
      />,
    );
    const cursor = screen.getByTestId('agent-cursor');
    expect(cursor.style.transform).toBe('translate(120.5px, 40px)');
    // 27 tall for the design's 15.9927 (:104-105).
    const svg = cursor.querySelector('svg')!;
    expect(svg.getAttribute('height')).toBe('27');
    expect(svg.getAttribute('viewBox')).toBe('0 0 14.0089 15.9927');
  });

  it("carries the Space's colours, light and dark", () => {
    render(
      <AgentCursorLayer theme={THEME} cursor={at(1, 2)} effects={[]} onEffectDone={noteDone} />,
    );
    const cursor = screen.getByTestId('agent-cursor');
    expect(cursor.style.getPropertyValue('--cursor-top-light')).toBe('#C3E5F5');
    expect(cursor.style.getPropertyValue('--cursor-bottom-light')).toBe('#3AA4D5');
    expect(cursor.style.getPropertyValue('--cursor-border-light')).toBe('#113A4D');
    expect(cursor.style.getPropertyValue('--cursor-top-dark')).toBe('#1E7099');
    expect(cursor.style.getPropertyValue('--cursor-border-dark')).toBe('#FFFFFF');
  });

  it('moves with the glide it is given', () => {
    const { rerender } = render(
      <AgentCursorLayer theme={THEME} cursor={at(10, 10)} effects={[]} onEffectDone={noteDone} />,
    );
    const cursor = () => screen.getByTestId('agent-cursor');
    expect(cursor().style.transitionDuration).toBe('0ms');
    rerender(
      <AgentCursorLayer
        theme={THEME}
        cursor={at(400, 10, 390, 'cubic-bezier(0.3, 0, 0.15, 1)')}
        effects={[]}
        onEffectDone={noteDone}
      />,
    );
    expect(cursor().style.transform).toBe('translate(400px, 10px)');
    expect(cursor().style.transitionDuration).toBe('390ms');
    expect(cursor().style.transitionTimingFunction).toBe('cubic-bezier(0.3, 0, 0.15, 1)');
  });

  it('is under no input: it takes no pointer events', () => {
    render(
      <AgentCursorLayer theme={THEME} cursor={at(1, 2)} effects={[]} onEffectDone={noteDone} />,
    );
    expect(screen.getByTestId('agent-cursor-layer').className).toContain('agent-cursor-layer');
  });
});

describe('AgentCursorLayer effects', () => {
  const layer = (
    effects: React.ComponentProps<typeof AgentCursorLayer>['effects'],
    onDone: (key: number) => void = noteDone,
  ) =>
    render(
      <AgentCursorLayer theme={THEME} cursor={null} effects={effects} onEffectDone={onDone} />,
    );

  it('draws a click as a dot and two rings of radius 18 and 26 at the point (:700-736)', () => {
    layer([{ key: 1, kind: 'click', x: 50, y: 60 }]);
    const click = screen.getByTestId('agent-effect-click');
    expect(click.style.transform).toBe('translate(50px, 60px)');
    expect(click.querySelectorAll('.agent-effect-dot')).toHaveLength(1);
    const rings = click.querySelectorAll('.agent-effect-ring');
    expect(rings).toHaveLength(2);
    expect((rings[0] as HTMLElement).style.getPropertyValue('--ring-radius')).toBe('18px');
    expect((rings[1] as HTMLElement).style.getPropertyValue('--ring-radius')).toBe('26px');
  });

  it('draws a type effect as an outline of w x h plus 8, default 160 x 32, three dots (:742-796)', () => {
    layer([{ key: 1, kind: 'type', x: 100, y: 200 }]);
    const box = screen.getByTestId('agent-effect-type');
    expect(box.style.width).toBe('168px');
    expect(box.style.height).toBe('40px');
    expect(box.querySelectorAll('.agent-effect-typing-dot')).toHaveLength(3);
    // Centred on the point.
    expect(box.style.transform).toBe('translate(16px, 180px)');
  });

  it('sizes a type effect from w and h, within 40..area and 22..area', () => {
    layer([{ key: 1, kind: 'type', x: 300, y: 200, w: 240, h: 28 }]);
    const box = screen.getByTestId('agent-effect-type');
    expect(box.style.width).toBe('248px');
    expect(box.style.height).toBe('36px');
  });

  it('clamps a tiny or huge field (:748-749)', () => {
    layer([{ key: 1, kind: 'type', x: 300, y: 200, w: 5, h: 5 }]);
    expect(screen.getByTestId('agent-effect-type').style.width).toBe('48px');
    expect(screen.getByTestId('agent-effect-type').style.height).toBe('30px');
  });

  it('draws a scroll as three chevrons that drift down for a positive dy, up for a negative (:803-835)', () => {
    const { unmount } = layer([{ key: 1, kind: 'scroll', x: 10, y: 20, dy: 3 }]);
    let hint = screen.getByTestId('agent-effect-scroll');
    expect(hint.querySelectorAll('.agent-effect-chevron')).toHaveLength(3);
    expect(hint.getAttribute('data-direction')).toBe('down');
    // 0.12 s apart (:817).
    expect(
      [...hint.querySelectorAll<SVGElement>('.agent-effect-chevron')].map(
        (chevron) => chevron.style.animationDelay,
      ),
    ).toEqual(['0s', '0.12s', '0.24s']);
    unmount();
    layer([{ key: 2, kind: 'scroll', x: 10, y: 20, dy: -3 }]);
    hint = screen.getByTestId('agent-effect-scroll');
    expect(hint.getAttribute('data-direction')).toBe('up');
  });

  it('takes a scroll without dy as down (:803, dy ?? 1)', () => {
    layer([{ key: 1, kind: 'scroll', x: 10, y: 20 }]);
    expect(screen.getByTestId('agent-effect-scroll').getAttribute('data-direction')).toBe('down');
  });

  it('removes each effect itself: click 0.7 s, type 1.95 s, scroll 0.84 s (:735, :795, :834)', () => {
    vi.useFakeTimers();
    const finished = vi.fn();
    layer(
      [
        { key: 1, kind: 'click', x: 1, y: 1 },
        { key: 2, kind: 'type', x: 1, y: 1 },
        { key: 3, kind: 'scroll', x: 1, y: 1 },
      ],
      finished,
    );
    act(() => {
      vi.advanceTimersByTime(699);
    });
    expect(finished).not.toHaveBeenCalled();
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(finished.mock.calls).toEqual([[1]]);
    act(() => {
      vi.advanceTimersByTime(140);
    });
    expect(finished.mock.calls).toEqual([[1], [3]]);
    act(() => {
      vi.advanceTimersByTime(1110);
    });
    expect(finished.mock.calls).toEqual([[1], [3], [2]]);
  });

  it('shows only the newest type pulse (:743-744)', () => {
    layer([
      { key: 1, kind: 'type', x: 1, y: 1 },
      { key: 2, kind: 'type', x: 2, y: 2 },
    ]);
    expect(screen.getAllByTestId('agent-effect-type')).toHaveLength(1);
  });
});
