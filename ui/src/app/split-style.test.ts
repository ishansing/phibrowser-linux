// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Split view: the colours the framework paints a split's chrome with
// (SetSplitViewStyle). The focused pane's ring is the Space's theme colour (Mac
// SplitPaneHostView.swift:2023-2027, ThemedColor.themeColor); the ground outside
// a pane's rounded corner, the divider's strip and its hairline are Windows'
// (phi_shell_window.cc PushSplitViewStyle: the sidebar's ground; #FAFAFA and
// black 4% in light, the window ground and white 6% in dark).
import { describe, expect, it } from 'vitest';
import { splitStyle } from './split-style';
import { findTheme, incognitoVariables, themeVariables } from './themes';

describe('the split style of a built-in theme', () => {
  it('is the default theme light: ring #3AA4D5, the light sidebar, the light divider', () => {
    expect(splitStyle(themeVariables(findTheme('')), 'light')).toEqual({
      focus: '#3AA4D5FF',
      background: '#DADADAFF',
      divider: '#FAFAFAFF',
      border: '#0000000A',
    });
  });

  it('is the default theme dark: ring #1E7099, the dark sidebar and window ground', () => {
    expect(splitStyle(themeVariables(findTheme('')), 'dark')).toEqual({
      focus: '#1E7099FF',
      background: '#3A3A3AFF',
      divider: '#252525FF',
      border: '#FFFFFF0F',
    });
  });

  it("follows the theme's colour and sidebar", () => {
    expect(splitStyle(themeVariables(findTheme('coral')), 'light')).toMatchObject({
      focus: '#D95757FF',
      background: '#E4A2A0FF',
    });
    expect(splitStyle(themeVariables(findTheme('mint')), 'dark').focus).toBe('#48802AFF');
  });
});

describe('the split style of an incognito window', () => {
  it('is the dark one with the default dark theme colour', () => {
    expect(splitStyle(incognitoVariables(), 'dark')).toEqual({
      focus: '#1E7099FF',
      background: '#363636FF',
      divider: '#252525FF',
      border: '#FFFFFF0F',
    });
  });
});
