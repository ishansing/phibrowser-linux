// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A table of what each built-in theme shows in
// the sidebar, light and dark, computed by themes.ts (themes.test.ts
// checks its rows; log it from a scratch test to print it).
import { THEMES, effectiveOverlay, sidebarColour } from './themes';

/** What Mac showed (NOTES.md): the palette theme Mist blue, the only measured one. */
export const MEASURED_MAC = {
  overlay: { light: '#D3E1F3', dark: '#415671' },
  sidebar: { light: '#C6CEDD', dark: '#404C62' },
} as const;

export function themeTable(): string {
  const lines = [
    '| theme | overlay light | overlay dark | sidebar light | sidebar dark |',
    '|---|---|---|---|---|',
  ];
  for (const theme of THEMES) {
    const overlay = effectiveOverlay(theme);
    lines.push(
      `| ${theme.id} | ${overlay.light} | ${overlay.dark} | ${sidebarColour(overlay.light, 'light')} | ${sidebarColour(overlay.dark, 'dark')} |`,
    );
  }
  lines.push(
    `| mac-measured Mist blue (palette, not built in) | ${MEASURED_MAC.overlay.light} | ${MEASURED_MAC.overlay.dark} | model ${sidebarColour(MEASURED_MAC.overlay.light, 'light')} vs measured ${MEASURED_MAC.sidebar.light} | model ${sidebarColour(MEASURED_MAC.overlay.dark, 'dark')} vs measured ${MEASURED_MAC.sidebar.dark} |`,
  );
  return lines.join('\n');
}
