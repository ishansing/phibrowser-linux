// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The colours of a split view's chrome, which Chromium paints in the content
// area (SetSplitViewStyle, phi_framework_api.h:1040-1051): the framework cannot
// know them (the theme table is this page's), so the page sends them
// (split_style, protocol/README.md) as it sends the corner island's.
// The focused pane's ring is the Space's theme colour (Mac
// SplitPaneHostView.swift:2023-2027, ThemedColor.themeColor). Mac draws its
// panes itself and has no counterpart of the other three; they are Windows'
// (phibrowser-win client/phi_shell_window.cc PushSplitViewStyle): the ground
// outside a pane's rounded corner is the sidebar's, the divider's strip is
// #FAFAFA in light and the window ground in dark, its hairline black 4% in
// light and white 6% in dark.

import type { Appearance } from './island-colours';

/** Each colour as #RRGGBBAA (CSS order, upper case). */
export interface SplitStyle {
  readonly focus: string;
  readonly background: string;
  readonly divider: string;
  readonly border: string;
}

const HAIRLINE: Readonly<Record<Appearance, string>> = {
  light: '#0000000A',
  dark: '#FFFFFF0F',
};

function opaque(variables: Readonly<Record<string, string>>, name: string): string {
  const value = variables[name];
  if (!value) throw new Error(`no ${name}`);
  return `${value.toUpperCase()}FF`;
}

/**
 * The split style of a window whose .shell carries `variables` (the
 * themeVariables or incognitoVariables of themes.ts), drawn in `appearance`.
 */
export function splitStyle(
  variables: Readonly<Record<string, string>>,
  appearance: Appearance,
): SplitStyle {
  return {
    focus: opaque(variables, `--space-accent-${appearance}`),
    background: opaque(variables, `--space-sidebar-${appearance}`),
    divider: appearance === 'light' ? '#FAFAFAFF' : opaque(variables, '--space-window-dark'),
    border: HAIRLINE[appearance],
  };
}
