// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The cursor's colours and its glide (Mac AgentSpaceOverlayView.swift :141-166
// and :642-685).

import { describe, expect, it } from 'vitest';
import { agentCursorColors, cursorGlide } from './agent-cursor-motion';

describe('agentCursorColors', () => {
  it('fills light from a pale tint to the theme colour, bordered dark in the same hue (:141-156)', () => {
    // Pure: #3AA4D5 is hue 199, saturation 0.728, brightness 0.835. Brightness 0.3 is 76.5 of 255: rounded up.
    expect(agentCursorColors({ light: '#3AA4D5', dark: '#1E7099' }).light).toEqual({
      top: '#C3E5F5',
      bottom: '#3AA4D5',
      border: '#113A4D',
    });
    expect(agentCursorColors({ light: '#73BD4B', dark: '#48802A' }).light).toEqual({
      top: '#DAF5CB',
      bottom: '#73BD4B',
      border: '#2C4D1B',
    });
  });

  it('fills dark with the theme colour outlined in white (:157-163)', () => {
    expect(agentCursorColors({ light: '#3AA4D5', dark: '#1E7099' }).dark).toEqual({
      top: '#1E7099',
      bottom: '#1E7099',
      border: '#FFFFFF',
    });
  });

  it('gives a grey border the 0.05 saturation Mac adds (:150)', () => {
    const { light } = agentCursorColors({ light: '#808080', dark: '#808080' });
    expect(light.top).toBe('#F5F5F5');
    expect(light.border).toBe('#4D4949');
  });
});

describe('cursorGlide', () => {
  const reduce = false;
  it('does not animate the first appearance (:661-666)', () => {
    expect(cursorGlide(null, { x: 10, y: 10 }, null, reduce)).toEqual({ ms: 0, easing: 'linear' });
  });

  it('does not animate a move of less than 2 (:660)', () => {
    expect(cursorGlide({ x: 10, y: 10 }, { x: 11, y: 10.5 }, 500, reduce).ms).toBe(0);
  });

  it('bridges points less than 0.09 s apart over about one interval, at most 0.05 s, linearly (:667-672)', () => {
    expect(cursorGlide({ x: 0, y: 0 }, { x: 30, y: 40 }, 40, reduce)).toEqual({
      ms: 46,
      easing: 'linear',
    });
    expect(cursorGlide({ x: 0, y: 0 }, { x: 30, y: 40 }, 80, reduce).ms).toBe(50);
    expect(cursorGlide({ x: 0, y: 0 }, { x: 30, y: 40 }, 2, reduce).ms).toBeCloseTo(1000 / 120, 5);
  });

  it('eases an isolated move over 0.18 to 0.45 s by distance / 1000 (:673-678)', () => {
    const eased = 'cubic-bezier(0.3, 0, 0.15, 1)';
    expect(cursorGlide({ x: 0, y: 0 }, { x: 30, y: 40 }, 500, reduce)).toEqual({
      ms: 180,
      easing: eased,
    });
    // 500 away: the 0.45 s cap.
    expect(cursorGlide({ x: 0, y: 0 }, { x: 300, y: 400 }, null, reduce)).toEqual({
      ms: 450,
      easing: eased,
    });
    expect(cursorGlide({ x: 0, y: 0 }, { x: 240, y: 70 }, 90, reduce).ms).toBeCloseTo(250, 0);
  });

  it('jumps with the system reduce-motion on', () => {
    expect(cursorGlide({ x: 0, y: 0 }, { x: 300, y: 400 }, 500, true).ms).toBe(0);
  });
});
