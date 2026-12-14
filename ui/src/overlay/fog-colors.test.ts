// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The ring's colours from one theme colour, as Mac computes them
// (EdgeFogOverlayView.swift:200-235, :280-336).

import { describe, expect, it } from 'vitest';
import { fogConicGradient } from './fog-colors';

describe('fogConicGradient', () => {
  it("has the design's nine stops, white at both ends and the base at 88deg", () => {
    const gradient = fogConicGradient('#3AA4D5');
    const stops = gradient.match(/#[0-9A-F]{6} \d+deg/g) ?? [];
    expect(stops.map((stop) => stop.split(' ')[1])).toEqual([
      '0deg',
      '42deg',
      '88deg',
      '142deg',
      '190deg',
      '238deg',
      '286deg',
      '330deg',
      '360deg',
    ]);
    expect(stops[0]).toBe('#FFFFFF 0deg');
    expect(stops[2]).toBe('#3AA4D5 88deg');
    expect(stops[8]).toBe('#FFFFFF 360deg');
  });

  it("mixes the base with white at 0.42 and with the deep tone at 0.72 (Mac's color-mix)", () => {
    const stops = fogConicGradient('#3AA4D5').match(/#[0-9A-F]{6}/g) ?? [];
    // 0x3A*0.42 + 0xFF*0.58 = 172.3; 0xA4*0.42+0xFF*0.58 = 216.8; 0xD5*0.42+0xFF*0.58 = 237.4
    expect(stops[1]).toBe('#ACD9ED');
    // 0x3A*0.72 + 0x11*0.28 = 46.5; 0xA4*0.72+0x10*0.28 = 122.6; 0xD5*0.72+0x15*0.28 = 159.2
    expect(stops[5]).toBe('#2F7B9F');
  });

  it("falls back to Mac's tint for what is no colour", () => {
    expect(fogConicGradient('nope')).toContain('#6B8FA1 88deg');
  });
});
