// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding page's fit rule. Source: Mac
// OnboardingWindowController.swift:158-164 (fitToScreen) and :403-411
// (fittedSize): s = min(1, width / 640, height / 800), no margin, no
// smallest scale. The centring is Linux's (the framework only shortens the
// window's height today, so the viewport can be wider than the scaled page).
import { describe, expect, it } from 'vitest';
import { stageLayout } from './scale';

describe('stageLayout', () => {
  it('is the design size, unmoved, at 640x800', () => {
    expect(stageLayout(640, 800)).toEqual({ scale: 1, x: 0, y: 0 });
  });

  it('never enlarges: a larger viewport keeps scale 1 and centres the page', () => {
    expect(stageLayout(1000, 900)).toEqual({ scale: 1, x: 180, y: 50 });
  });

  it('scales by the height when the height is the tighter side (640x660)', () => {
    const { scale, x, y } = stageLayout(640, 660);
    expect(scale).toBeCloseTo(0.825, 10);
    expect(x).toBeCloseTo((640 - 640 * 0.825) / 2, 10);
    expect(y).toBe(0);
  });

  it('scales by the width when the width is the tighter side', () => {
    const { scale, x, y } = stageLayout(480, 1000);
    expect(scale).toBeCloseTo(0.75, 10);
    expect(x).toBe(0);
    expect(y).toBeCloseTo((1000 - 800 * 0.75) / 2, 10);
  });

  it('has no smallest scale (500x400 gives 0.5)', () => {
    const { scale, x, y } = stageLayout(500, 400);
    expect(scale).toBe(0.5);
    expect(x).toBe(90);
    expect(y).toBe(0);
  });

  it('gives a page that fits exactly when the viewport has the design ratio', () => {
    const { scale, x, y } = stageLayout(320, 400);
    expect(scale).toBe(0.5);
    expect([x, y]).toEqual([0, 0]);
  });

  it('never gives a zero or negative scale for an empty viewport', () => {
    expect(stageLayout(0, 0).scale).toBeGreaterThan(0);
  });
});
