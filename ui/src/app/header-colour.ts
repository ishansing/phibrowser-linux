// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The web header's colour and the load progress's look,
// as Mac draws them (phibrowser-mac d19373f7, Sources/UserInterface/
// WebContent/Header/WebContentHeader.swift:557-615, WebContentAddressBar.
// swift:761-805). Pure: the page's components apply the answers.

import type { Appearance } from './island-colours';
import { channels, effectiveOverlay, INCOGNITO_OVERLAY, type Theme } from './themes';

/**
 * The appearance a page colour asks for: light when (299 R + 587 G + 114 B) / 1000 >= 0.5 with
 * channels 0..1 (Mac DynamicColor.isLight, DynamicColor.swift:168-173; WebContentHeader.swift:
 * 587-589). Integer channels here: the same comparison without rounding.
 */
export function pageAppearance(hex: string): Appearance {
  const [r, g, b] = channels(hex);
  return 299 * r + 587 * g + 114 * b >= 127500 ? 'light' : 'dark';
}

/**
 * The overlay colour of the window's theme in dark, which the dark extension surface scales:
 * Mac's windowOverlayBackground (ThemedColors.swift makeDesignTheme sets it from the theme's
 * overlay; ThemeManager adjusts the built-in ones, themes.ts effectiveOverlay). `null` is an
 * incognito window (or an Incognito Space): Mac's Theme.incognito, #383838 (ThemedColors.swift:
 * 143-151).
 */
export function surfaceOverlay(theme: Theme | null): string {
  return theme ? effectiveOverlay(theme).dark : INCOGNITO_OVERLAY;
}

/**
 * Mac's extension surface (Theme.extensionSurfaceBackground, Theme.swift:594-606), the header
 * without a page colour (WebContentHeader.swift:561): white in light; in dark the overlay with
 * each channel times 1 - 0.80 (extensionSurfaceScrimOpacity), its alpha not used. "#RRGGBB".
 */
export function extensionSurface(overlay: string, appearance: Appearance): string {
  if (appearance === 'light') return '#FFFFFF';
  return `#${channels(overlay)
    .map((channel) =>
      Math.round(channel * 0.2)
        .toString(16)
        .padStart(2, '0'),
    )
    .join('')}`.toUpperCase();
}

export interface HeaderLook {
  /** The header's background, "#rrggbb". */
  readonly background: string;
  /** The appearance its contents take; null keeps the window's own. */
  readonly appearance: Appearance | null;
}

/**
 * The header's colour (Mac WebContentHeader.updatePageColor, :557-615): the page's colour and its
 * appearance when there is one and the window is in neither placeholder mode nor a group
 * overview (:567-583; the split, the new tab page and the Peek are the client's part of the rule,
 * README "Slices tabs and nav"); otherwise the extension surface for the window's appearance.
 */
export function headerLook(input: {
  readonly pageColor: string;
  readonly placeholder: boolean;
  readonly overview: boolean;
  readonly appearance: Appearance;
  readonly overlay: string;
}): HeaderLook {
  if (input.pageColor !== '' && !input.placeholder && !input.overview) {
    return { background: input.pageColor, appearance: pageAppearance(input.pageColor) };
  }
  return { background: extensionSurface(input.overlay, input.appearance), appearance: null };
}

/** Mac String.isNTP (Tab.swift:1233-1235). */
function isNewTabPage(url: string): boolean {
  return url.startsWith('chrome://newtab') || url.startsWith('phi://newtab');
}

/**
 * Whether the bar shows the load progress (Mac WebContentHeaderState.updateProgressVisibility,
 * WebContentHeader.swift:96-111): loading, 0 < progress < 1, and not the new tab page. At 1 it
 * hides at once: the line is never drawn full width. The reload button is Stop under the same
 * condition, in both layouts (NavigationButtons).
 */
export function progressShown(nav: {
  readonly url: string;
  readonly loading: boolean;
  readonly progress?: number;
}): boolean {
  const progress = nav.progress ?? 1;
  return nav.loading && progress > 0 && progress < 1 && !isNewTabPage(nav.url);
}

/**
 * The opacities of the line's two layers (Mac AddressBarProgressBarView, WebContentAddressBar.
 * swift:781-800): the solid theme colour up to 0.3, the window-to-theme gradient from 0.5, the two
 * crossfaded between.
 */
export function progressLook(progress: number): { solid: number; gradient: number } {
  const gradient = Math.max(0, Math.min(1, (progress - 0.3) / 0.2));
  return { solid: 1 - gradient, gradient };
}
