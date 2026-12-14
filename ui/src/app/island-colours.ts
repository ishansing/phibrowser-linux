// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The colours of the corner island, the block of window buttons the framework
// draws over the top right of the web page when the desktop puts them on the
// right: the ground of this window's
// sidebar, and the glyph and hover circle of the page's own window buttons.
// The framework cannot know them (the theme table is this page's), so the page
// sends them (island_colors, protocol/README.md; phi_linux_shell_api.h rule
// 51). Linux-differs: Mac has no counterpart (phibrowser-mac 77938788
// removed its band).

export type Appearance = 'light' | 'dark';

/** Each colour as #RRGGBBAA (CSS order, upper case). */
export interface IslandColours {
  readonly ground: string;
  readonly glyph: string;
  readonly hover: string;
}

/**
 * The window buttons' glyph (shell.css .window-button: color var(--fg)) and
 * hover circle (.window-button:hover::before: var(--cell-hover)), as the two
 * appearances resolve them: black 85% / white 80%, black 8% / white 8%.
 * island-colours.test.ts holds them equal to the stylesheet.
 */
const BUTTONS: Readonly<Record<Appearance, { glyph: string; hover: string }>> = {
  light: { glyph: '#000000D9', hover: '#00000014' },
  dark: { glyph: '#FFFFFFCC', hover: '#FFFFFF14' },
};

/**
 * The island's colours for a window whose .shell carries `variables` (the
 * themeVariables or incognitoVariables of themes.ts), drawn in `appearance`:
 * the ground is the sidebar's (shell.css .sidebar: var(--space-sidebar)).
 */
export function islandColours(
  variables: Readonly<Record<string, string>>,
  appearance: Appearance,
): IslandColours {
  const sidebar = variables[`--space-sidebar-${appearance}`];
  if (!sidebar) throw new Error(`no sidebar colour for ${appearance}`);
  return { ground: `${sidebar.toUpperCase()}FF`, ...BUTTONS[appearance] };
}
