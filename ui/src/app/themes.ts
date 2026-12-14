// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { t, type TextKey } from './i18n';

// The 8 built-in themes of Mac (MAC/Utilities/Theme/ThemedColors.swift:
// 199-312) and how a Space's theme becomes the colours of the window. A theme
// is the five colours Mac's makeDesignTheme sets (:158-195); of them the page
// uses the overlay (the sidebar), the window background and the theme colour
// (the Create button).

export interface ThemeColor {
  readonly light: string;
  readonly dark: string;
}

export interface Theme {
  readonly id: string;
  readonly name: string;
  readonly overlay: ThemeColor;
  readonly windowBackground: ThemeColor;
  readonly themeColor: ThemeColor;
}

const WINDOW_BACKGROUND: ThemeColor = { light: '#EAEAEA', dark: '#252525' };

function theme(
  id: string,
  nameKey: TextKey,
  overlay: [string, string],
  themeColor: [string, string],
): Theme {
  return {
    id,
    // Read at each use, so that it follows the current language.
    get name() {
      return t(nameKey);
    },
    overlay: { light: overlay[0], dark: overlay[1] },
    // Theme.colorPair forces the role to the neutral default whatever the
    // theme says (Theme.swift:547-550, DefaultColors.swift:49-52).
    windowBackground: WINDOW_BACKGROUND,
    themeColor: { light: themeColor[0], dark: themeColor[1] },
  };
}

/** `Theme.builtInThemes`, in Mac's order (ThemedColors.swift:303-312). */
export const THEMES: readonly Theme[] = [
  theme('pure', 'themes.theme.pure.name', ['#FFFFFF', '#383838'], ['#3AA4D5', '#1E7099']),
  theme('mint', 'themes.theme.mint.name', ['#8AE25A', '#1B380B'], ['#73BD4B', '#48802A']),
  theme('mist', 'themes.theme.mist.name', ['#66CCFF', '#0B2938'], ['#57AED9', '#1E7099']),
  theme('aqua', 'themes.theme.aqua.name', ['#5BDEE3', '#0B3738'], ['#4BB9BD', '#2A7D80']),
  theme('iris', 'themes.theme.iris.name', ['#7566FF', '#100B38'], ['#6357D9', '#3D339C']),
  theme('petal', 'themes.theme.petal.name', ['#D966FF', '#2D0B38'], ['#B857D9', '#82339C']),
  theme('coral', 'themes.theme.coral.name', ['#FF6666', '#380B0B'], ['#D95757', '#9C3E3E']),
  theme('amber', 'themes.theme.amber.name', ['#FFD966', '#382D0B'], ['#D9B857', '#9C8133']),
];

/** Mac's `Theme.default` (Theme.swift:787): what a Space without a pinned theme shows. */
export const DEFAULT_THEME_ID = 'pure';

/** The theme of an id; no pin, or one this page does not know, is the default. */
export function findTheme(id: string): Theme {
  const found = THEMES.find((candidate) => candidate.id === id);
  if (found) return found;
  const fallback = THEMES.find((candidate) => candidate.id === DEFAULT_THEME_ID);
  if (!fallback) throw new Error('the built-in themes have no default');
  return fallback;
}

/** The fixed alpha of the overlay colour (Theme.swift:652 defaultOverlayAlpha). */
const OVERLAY_ALPHA = 0.8;

/** Theme.swift:654 defaultSaturation, and :655 defaultPureSliderValue = 50 (brightness below). */
const DEFAULT_SATURATION = 0.4;
const PURE_BRIGHTNESS = { light: 0.89, dark: 0.2 } as const;

/**
 * What the sidebar's overlay lies over. Mac draws it over a system material
 * (ColoredVisualEffectView.swift), which a page cannot have, so this is a
 * MEASURED approximation, not derived: the neutral grey that makes the
 * overlay of the palette theme Mist blue show the sidebar colours measured
 * on Mac (ui-align-2026-11-23/NOTES.md); the material follows the wallpaper
 * on Mac, so these are one sample.
 */
const MATERIAL = { light: 0x88, dark: 0x2d } as const;

type Appearance = 'light' | 'dark';

/** The red, green and blue of `#RRGGBB`, 0-255. */
export function channels(hex: string): [number, number, number] {
  const value = Number.parseInt(hex.slice(1), 16);
  return [(value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff];
}

function toHex(rgb: readonly number[]): string {
  return `#${rgb.map((channel) => Math.round(channel).toString(16).padStart(2, '0')).join('')}`.toUpperCase();
}

function toHsb(hex: string): [number, number, number] {
  const [r, g, b] = channels(hex).map((channel) => channel / 255) as [number, number, number];
  const max = Math.max(r, g, b);
  const delta = max - Math.min(r, g, b);
  let hue = 0;
  if (delta > 0) {
    if (max === r) hue = ((g - b) / delta + 6) % 6;
    else if (max === g) hue = (b - r) / delta + 2;
    else hue = (r - g) / delta + 4;
  }
  return [hue, max === 0 ? 0 : delta / max, max];
}

function fromHsb(hue: number, saturation: number, brightness: number): string {
  const channel = (n: number) => {
    const k = (n + hue) % 6;
    return (brightness - brightness * saturation * Math.max(0, Math.min(k, 4 - k, 1))) * 255;
  };
  return toHex([channel(5), channel(3), channel(1)]);
}

/** withHSBSaturation / withHSBBrightness of Theme.swift:805-831: the other two components stay. */
function withSaturation(hex: string, saturation: number): string {
  const [hue, , brightness] = toHsb(hex);
  return fromHsb(hue, saturation, brightness);
}

function withBrightness(hex: string, brightness: number): string {
  const [hue, saturation] = toHsb(hex);
  return fromHsb(hue, saturation, brightness);
}

/**
 * The dark themeColorOnHover of a built-in theme: makeDesignTheme raises the
 * dark theme colour's HSB brightness by 5 points, clamped to 1
 * (ThemedColors.swift:186-191, adjustingBrightness Theme.swift:952-961).
 */
function darkHoverAccent(hex: string): string {
  const [, , brightness] = toHsb(hex);
  return withBrightness(hex, Math.min(brightness + 0.05, 1));
}

/**
 * The overlay colour a theme really has on Mac: ThemeManager.init applies
 * applyingDefaultColorComponent to every built-in theme (ThemeManager.swift:
 * 136-143, Theme.swift:767-780): saturation 0.40, and for Pure the brightness
 * of slider value 50.
 */
export function effectiveOverlay(chosen: Theme): ThemeColor {
  if (chosen.id === 'pure') {
    return {
      light: withBrightness(chosen.overlay.light, PURE_BRIGHTNESS.light),
      dark: withBrightness(chosen.overlay.dark, PURE_BRIGHTNESS.dark),
    };
  }
  return {
    light: withSaturation(chosen.overlay.light, DEFAULT_SATURATION),
    dark: withSaturation(chosen.overlay.dark, DEFAULT_SATURATION),
  };
}

/** The overlay at Mac's fixed alpha over `base`, as the opaque #RRGGBB. */
export function blend(overlay: string, base: string): string {
  const top = channels(overlay);
  const bottom = channels(base);
  return toHex(
    top.map(
      (channel, index) => channel * OVERLAY_ALPHA + (bottom[index] ?? 0) * (1 - OVERLAY_ALPHA),
    ),
  );
}

/**
 * The sidebar of each built-in theme as Mac showed it: raw pixels of the blank
 * sidebar in 16 screenshots of Mac over a #808080 backdrop. Mac lets about 9.5% of what is
 * behind the window through; this page draws an opaque sidebar, so it takes
 * the value measured over the mid-grey backdrop. It replaces the model below
 * for the built-in themes, which the model did not reproduce (Pure light:
 * measured #DADADA, model #D1D1D1).
 */
const BUILT_IN_SIDEBAR: Readonly<Record<string, ThemeColor>> = {
  pure: { light: '#DADADA', dark: '#3A3A3A' },
  mint: { light: '#B5D896', dark: '#353E2D' },
  mist: { light: '#ACD5EE', dark: '#2F383E' },
  aqua: { light: '#A3D6D9', dark: '#303D3E' },
  iris: { light: '#A6A1ED', dark: '#2E2D3D' },
  petal: { light: '#D3A3ED', dark: '#382D3D' },
  coral: { light: '#E4A2A0', dark: '#3B2D2C' },
  amber: { light: '#EDDCA4', dark: '#3D3A2D' },
};

/**
 * The sidebar's colour for a colour without a measurement (a palette or custom
 * colour): the overlay over the approximated material. The built-in themes use
 * BUILT_IN_SIDEBAR; no Linux page offers a palette yet, so the two never meet.
 */
export function sidebarColour(overlay: string, appearance: Appearance): string {
  const grey = MATERIAL[appearance];
  return blend(overlay, toHex([grey, grey, grey]));
}

/** Mac's Theme.incognito (ThemedColors.swift:143-151): its one colour of its own. */
export const INCOGNITO_OVERLAY = '#383838';

/** The dark theme colour of a theme without its own (DefaultColors.swift:9-12). */
const DEFAULT_DARK_THEME_COLOUR = '#1E7099';

/** The dark hover theme colour of a theme without its own (DefaultColors.swift:19-22). */
const DEFAULT_DARK_HOVER_ACCENT = '#368CB7';

/**
 * The custom properties of an incognito window, whose theme is no Space's and
 * whose appearance is dark (Mac BrowserThemeContext.swift:41-50). Only the
 * sidebar's overlay is the theme's own; it is not a built-in theme, so Mac
 * adjusts nothing in it (ThemeManager.swift:142-147). The window background and
 * the theme colour are the dark ones of a theme without its own
 * (DefaultColors.swift:49-52, :9-12). There is no light pair to show.
 */
export function incognitoVariables(): Record<string, string> {
  const sidebar = sidebarColour(INCOGNITO_OVERLAY, 'dark');
  return {
    '--space-sidebar-light': sidebar,
    '--space-sidebar-dark': sidebar,
    '--space-window-light': WINDOW_BACKGROUND.dark,
    '--space-window-dark': WINDOW_BACKGROUND.dark,
    '--space-accent-light': DEFAULT_DARK_THEME_COLOUR,
    '--space-accent-dark': DEFAULT_DARK_THEME_COLOUR,
    '--space-accent-hover-dark': DEFAULT_DARK_HOVER_ACCENT,
  };
}

/**
 * A theme's themeColorOnHover, both appearances: the theme colour's HSB
 * brightness 5 points lower in light and 5 higher in dark, clamped
 * (ThemedColors.swift:186-191, adjustingBrightness Theme.swift:952-961).
 */
export function hoverThemeColor(chosen: Theme): ThemeColor {
  const [, , brightness] = toHsb(chosen.themeColor.light);
  return {
    light: withBrightness(chosen.themeColor.light, Math.max(brightness - 0.05, 0)),
    dark: darkHoverAccent(chosen.themeColor.dark),
  };
}

/** The Create button's colour, both appearances; the stylesheet picks one. */
export function accentVariables(chosen: Theme): Record<string, string> {
  return {
    '--space-accent-light': chosen.themeColor.light,
    '--space-accent-dark': chosen.themeColor.dark,
  };
}

/**
 * The custom properties of a window showing `chosen`, both appearances: the
 * stylesheet's light-dark() picks the one of the window's appearance.
 */
export function themeVariables(chosen: Theme): Record<string, string> {
  const sidebar = BUILT_IN_SIDEBAR[chosen.id];
  if (!sidebar) throw new Error(`no measured sidebar for the theme ${chosen.id}`);
  return {
    '--space-sidebar-light': sidebar.light,
    '--space-sidebar-dark': sidebar.dark,
    '--space-window-light': chosen.windowBackground.light,
    '--space-window-dark': chosen.windowBackground.dark,
    ...accentVariables(chosen),
    // The Space hover card's accent in dark (Mac SpacesStripView.swift:2697-2700).
    '--space-accent-hover-dark': darkHoverAccent(chosen.themeColor.dark),
    // A row's agent badge in light: the bookmark folder icon's
    // stroke, BookmarkFolderIcon.swift:83-85, :320-346; dark is white.
    '--space-badge-light': fromHsb(toHsb(chosen.themeColor.light)[0], 0.65, 0.3),
  };
}
