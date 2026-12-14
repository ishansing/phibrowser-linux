// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The corner island has its window's
// sidebar ground and the page's window-button glyph and hover circle.
import { describe, expect, it } from 'vitest';
import { styleValue, type Appearance } from '../shared/appearance-test-helpers';
import { islandColours } from './island-colours';
import { findTheme, incognitoVariables, themeVariables } from './themes';
import css from './shell.css?raw';

describe('the island colours of a built-in theme', () => {
  it('are the default theme light sidebar and the light buttons', () => {
    expect(islandColours(themeVariables(findTheme('')), 'light')).toEqual({
      ground: '#DADADAFF',
      glyph: '#000000D9',
      hover: '#00000014',
    });
  });

  it('are the default theme dark sidebar and the dark buttons', () => {
    expect(islandColours(themeVariables(findTheme('')), 'dark')).toEqual({
      ground: '#3A3A3AFF',
      glyph: '#FFFFFFCC',
      hover: '#FFFFFF14',
    });
  });

  it("follow the theme's sidebar", () => {
    expect(islandColours(themeVariables(findTheme('mint')), 'light').ground).toBe('#B5D896FF');
    expect(islandColours(themeVariables(findTheme('mint')), 'dark').ground).toBe('#353E2DFF');
  });
});

describe('the island colours of an incognito window', () => {
  it("are the incognito sidebar's dark ground and the dark buttons", () => {
    expect(islandColours(incognitoVariables(), 'dark')).toEqual({
      ground: '#363636FF',
      glyph: '#FFFFFFCC',
      hover: '#FFFFFF14',
    });
  });
});

/** rgb(R G B / P%) as #RRGGBBAA. */
function hex(value: string): string {
  const match = /^rgb\((\d+) (\d+) (\d+) \/ (\d+)%\)$/.exec(value);
  if (!match) throw new Error(`not an rgb() with alpha: ${value}`);
  const [, r = '', g = '', b = '', alpha = ''] = match;
  return [r, g, b, String(Math.round((Number(alpha) / 100) * 255))]
    .map((channel) => Number(channel).toString(16).padStart(2, '0'))
    .join('')
    .toUpperCase()
    .replace(/^/, '#');
}

describe("the island's buttons are the page's window buttons", () => {
  const button = document.createElement('button');
  button.className = 'window-button';
  document.body.append(button);

  it.each<Appearance>(['light', 'dark'])('in %s', (appearance) => {
    const colours = islandColours(themeVariables(findTheme('')), appearance);
    expect(colours.glyph).toBe(hex(styleValue(css, button, 'color', appearance)));
    expect(colours.hover).toBe(
      hex(styleValue(css, document.documentElement, '--cell-hover', appearance)),
    );
  });
});
