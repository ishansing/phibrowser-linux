// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The stylesheet carries numbers the layout stands on; they are read from the
// file the page ships.
import { toggleFits } from './head-row';
import { SIDEBAR_FLOAT_INSET, SIDEBAR_FLOAT_SHADOW } from './use-sidebar-cover';
import { describe, expect, it } from 'vitest';
import { rootTokens, styleValue, type Appearance } from '../shared/appearance-test-helpers';
import moreButton from './MoreButton.tsx?raw';
import navigationButtons from './NavigationButtons.tsx?raw';
import searchTabsButton from './SearchTabsButton.tsx?raw';
import sidebarToggleButton from './SidebarToggleButton.tsx?raw';
import raw from './shell.css?raw';
import header from '../../../client/shell_json.h?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the first rule whose selector is exactly `selector`. */
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

/** The :root custom properties as a light and as a dark appearance resolve them. */
function variables(): { light: Record<string, string>; dark: Record<string, string> } {
  const read = (appearance: Appearance) =>
    Object.fromEntries(
      rootTokens(css).map((token) => [
        token,
        styleValue(css, document.documentElement, token, appearance),
      ]),
    );
  return { light: read('light'), dark: read('dark') };
}

/** Every rule of the sheet: its selector and its declarations (media blocks flattened). */
function allRules(): { selector: string; body: string }[] {
  const rules: { selector: string; body: string }[] = [];
  const pattern = /([^{}]+)\{([^{}]*)\}/g;
  for (const match of css.matchAll(pattern)) {
    const selector = (match[1] ?? '').trim();
    if (selector.startsWith('@')) continue;
    rules.push({ selector, body: match[2] ?? '' });
  }
  return rules;
}

describe('shell.css', () => {
  it('gives the Space strip and the address bar rows 32 high (Mac SidebarHeaderView.swift:60, SpacesStripView.sidebarHeight)', () => {
    expect(rule('.row.spaces')).toContain('height: 32px');
    expect(rule('.row.address')).toContain('height: 32px');
  });

  it('keeps the sidebar between 193 and 500 (Mac MainSplitViewController.swift:9-10)', () => {
    const sidebar = rule('.sidebar');
    expect(sidebar).toContain('width: var(--sidebar-width)');
    expect(sidebar).toContain('min-width: 193px');
    expect(sidebar).toContain('max-width: 500px');
  });

  // Balanced layout: Mac WebContentConstant.headerHeight 40
  // (WebContentViewController.swift:89); its colour is set by the page
  // (header-colour.ts), not by the sheet.
  it('makes the web header 40 high, as wide as the column, coloured by the page', () => {
    const bar = rule('.web-header');
    expect(bar).toContain('flex: none');
    expect(bar).toContain('height: 40px');
    expect(bar).toContain('position: relative');
    expect(bar).not.toContain('background');
  });

  // Mac WebContentHeader.swift:25-52 (0.25 s, ease-in-ease-out), only within one tab.
  it("fades the header's colour in 0.25 s within one tab", () => {
    expect(rule(".web-header[data-fade='on']")).toContain(
      'transition: background-color 0.25s ease-in-out',
    );
    expect(rule('.web-header')).not.toContain('transition');
  });

  // Mac WebContentHeader.swift:166-170, :231-238, :603-605: 1 high at the bottom edge, full
  // width, the separator colour in the header's appearance (inside the 40, the page does not move).
  it('draws the separator 1 high at the bottom of the header', () => {
    const line = rule('.web-header-separator');
    expect(line).toContain('position: absolute');
    expect(line).toContain('bottom: 0');
    expect(line).toContain('left: 0');
    expect(line).toContain('right: 0');
    expect(line).toContain('height: 1px');
    expect(line).toContain('background: var(--separator)');
  });

  // Mac WebContentAddressBar.swift:333-345: no fill at rest, the emphasized hover colour on
  // hover, the hovered colour in placeholder mode; Performance's row keeps its fill.
  it("gives the Balanced bar no fill at rest, Mac's hover fill, the field fill in placeholder mode", () => {
    expect(rule('.row.address.web-address')).toContain('background: transparent');
    expect(rule('.row.address.web-address:hover')).toContain('background: var(--field-hover)');
    expect(rule(".shell[data-placeholder='on'] .row.address.web-address:not(:hover)")).toContain(
      'background: var(--field-fill)',
    );
    expect(rule('.row.address')).toContain('background: var(--field-fill)');
  });

  // Mac WebContentAddressBar.swift:280-286, :299, :347-376, :761-805: the line 1 high at the
  // bar's bottom with rounded ends, the glow behind the content, both clipped to the capsule;
  // width changes in 0.2 s ease-in-out.
  it('draws the progress line and glow inside the bar, clipped, widths in 0.2 s', () => {
    const clip = rule('.address-progress');
    expect(clip).toContain('position: absolute');
    expect(clip).toContain('inset: 0');
    expect(clip).toContain('border-radius: inherit');
    expect(clip).toContain('overflow: hidden');
    expect(clip).toContain('pointer-events: none');
    expect(rule('.address-progress.behind')).toContain('z-index: -1');
    expect(rule('.row.address.web-address')).toContain('isolation: isolate');
    const line = rule('.address-progress-line');
    expect(line).toContain('bottom: 0');
    expect(line).toContain('height: 1px');
    expect(line).toContain('border-radius: 0.5px');
    expect(line).toContain('transition: width 0.2s ease-in-out');
    expect(rule('.address-progress-glow')).toContain('transition: width 0.2s ease-in-out');
    expect(rule('.address-progress-solid')).toContain('background: var(--space-accent)');
    expect(rule('.address-progress-gradient')).toContain(
      'background: linear-gradient(to right, var(--space-window), var(--space-accent))',
    );
  });

  // Mac WebContentHeaderView.swift:92-99 (the row centred in the header), :182-184 (16 from
  // the leading edge), :233-264 (8 apart), :339-360 (each 24 square).
  it('puts back, forward and reload in the web header 16 from its left edge, 8 apart, centred', () => {
    expect(rule('.web-header')).toContain('display: flex');
    expect(rule('.web-header')).toContain('align-items: center');
    const row = rule('.web-navigation');
    expect(row).toContain('padding-left: 16px');
    expect(row).toContain('gap: 8px');
    expect(row).toContain('align-items: center');
    expect(rule('.nav-button')).toContain('width: 24px');
    expect(rule('.nav-button')).toContain('height: 24px');
  });

  // Mac WebContentHeaderView.swift:97-117 (the bar fills the row, 6 on each side),
  // WebContentAddressBar.swift:276 (26 high), :323 (a capsule), :260-269 (the controls flush to
  // its end, 24 square, 2 apart), :484-485 (a 0.15 s fade); SidebarHeaderView.swift:48-50 (the
  // Space strip 12 under the control row without the bar).
  it('lays the address bar in the web header: fills it, 26 high, a capsule, 6 from each side', () => {
    const bar = rule('.row.address.web-address');
    expect(bar).toContain('flex: 1');
    expect(bar).toContain('height: 26px');
    expect(bar).toContain('margin: 0 6px');
    expect(bar).toContain('border-radius: 13px');
    expect(rule('.row.address')).toContain('background: var(--field-fill)');
    expect(rule('.web-header > .row.address.web-address:first-child')).toContain(
      'margin-left: 8px',
    );
  });

  it('makes the whole header bar the click surface, also with no text', () => {
    expect(rule('.web-address .address-input')).toContain('align-self: stretch');
  });

  it('keeps the header bar out of the window-drag area', () => {
    expect(rule(".shell[data-page-frame='true'] .web-address")).toContain('app-region: no-drag');
  });

  it("centres the header bar's controls in its 26 and fades them in 0.15 s", () => {
    const controls = rule('.web-address .address-controls');
    expect(controls).toContain('top: 1px');
    expect(controls).toContain('right: 0');
    expect(controls).toContain('transition-duration: 0.15s');
    // Performance keeps its 0.1 s.
    expect(rule('.address-controls')).toContain('transition: opacity 0.1s ease-in-out');
  });

  // Mac WebContentAddressBar.swift:510-540 (a circular hover fill, a 24 circle while the menu is open).
  it("gives the bar's site menu button a round hover fill and, while its menu is open, a 24 circle fill", () => {
    expect(rule('.site-menu-button')).toContain('border-radius: 50%');
    expect(rule(".site-menu-button[data-open='true']")).toContain('background: var(--row-hover)');
  });

  it('puts the Space strip 12 under the head row when the bar is not in the sidebar', () => {
    expect(rule('.header')).toContain('gap: 8px');
    expect(rule(".header[data-layout='balanced']")).toContain('gap: 12px');
  });

  it('lets the content area take the rest and lets nothing paint over the web content', () => {
    expect(rule('.content')).toContain('flex: 1');
    expect(rule('.content')).toContain('background: transparent');
  });

  it("makes the sidebar edge a draggable column on the sidebar's right", () => {
    const edge = rule('.resize-edge');
    expect(edge).toContain('cursor: col-resize');
    expect(edge).toContain('right: 0');
    expect(edge).toContain('touch-action: none');
  });

  it("keeps the whole 6 px handle inside the sidebar: none of it is under the hosted Browser's native window", () => {
    const edge = rule('.resize-edge');
    expect(edge).toContain('width: 6px');
    expect(edge).toContain('margin-right: 0');
    expect(edge).not.toMatch(/margin-right:\s*-/);
  });

  it('keeps the navigation row 24 high with 24 square buttons (Mac SidebarHeaderView.swift:352)', () => {
    expect(rule('.row.navigation')).toContain('height: 24px');
    expect(rule('.nav-button')).toContain('width: 24px');
    expect(rule('.nav-button')).toContain('height: 24px');
  });

  it('draws tab rows as 32 high pills in a 36 slot (Mac SidebarTabListViewController.swift:4187-4203, SideTabView.swift)', () => {
    const base = rule('.new-tab-row,\n.tab-row');
    expect(base).toContain('height: 32px');
    expect(base).toContain('margin: 2px 0');
    expect(base).toContain('border-radius: 8px');
    expect(base).toContain('gap: 8px');
    expect(base).toContain('padding: 2px 4px 2px 6px');
  });

  it('shows the close button only under the pointer (Mac SideTabView.swift:109), or when the button itself has the keyboard; hidden by opacity so the keyboard still reaches it', () => {
    expect(rule('.tab-close')).toContain('opacity: 0');
    expect(rule('.tab-row:hover .tab-close')).toContain('opacity: 1');
    expect(rule('.tab-close:focus-visible')).toContain('opacity: 1');
    expect(css).not.toMatch(/focus-within[^{]*\.tab-close/);
    expect(css).not.toMatch(/\.tab-close\s*\{[^}]*(display: none|visibility)/);
  });

  it('scales the favicon of an unloaded row to 0.8 and dims nothing (Mac TabContentView.swift:30-56)', () => {
    expect(rule('.tab-row[data-unloaded] .tab-favicon-art')).toContain('transform: scale(0.8)');
    // No icon is dimmed; the 0.3 is the open dot's (Mac PinnedTabItem.swift:551-562,
    // BookmarkCellView.swift:1453-1463).
    const dimmed = allRules()
      .filter((r) => /data-(dot-)?unloaded/.test(r.selector) && r.body.includes('opacity'))
      .flatMap((r) => r.selector.split(',').map((x) => x.trim()));
    expect(dimmed.sort()).toEqual([
      '.bm-row[data-dot-unloaded] .tab-open-dot',
      '.pin-cell[data-unloaded] .tab-open-dot',
    ]);
    expect(allRules().some((r) => r.body.includes('opacity: 0.3'))).toBe(true);
  });

  it('strokes the unloaded ring black at 13% in light and white at 6% in dark (Mac TabContentView.swift:293-298)', () => {
    const { light, dark } = variables();
    expect([light['--tab-ring'], dark['--tab-ring']]).toEqual([
      'rgb(0 0 0 / 13%)',
      'rgb(255 255 255 / 6%)',
    ]);
    expect(rule('.tab-unloaded-ring circle')).toContain('stroke: var(--tab-ring)');
  });

  it('centres a ring that does not take part in layout or hit testing, and overflows the 16px favicon box (Mac :317, 20 pt circle)', () => {
    const ring = rule('.tab-unloaded-ring');
    expect(ring).toContain('position: absolute');
    expect(ring).toContain('pointer-events: none');
    expect(ring).toContain('overflow: visible');
    expect(rule('.tab-favicon')).toContain('position: relative');
  });

  it('shimmers loading titles for 1.5 s and stops for reduced motion (Mac TabContentView.swift:373-380)', () => {
    expect(rule('.tab-row[data-loading] .tab-title-text')).toContain('1.5s');
    expect(css).toMatch(
      /prefers-reduced-motion: reduce\)\s*\{\s*\.tab-row\[data-loading\] \.tab-title-text\s*\{\s*animation: none/,
    );
  });

  it('clips the title and the address with a 24px fade, not an ellipsis (Mac SideAddressBar.swift:19, :686)', () => {
    expect(rule('.tab-title')).toContain('calc(100% - 24px)');
    // The address's 24px fade ends where the shown controls begin (below).
    expect(rule('.address-input').replace(/\s+/g, ' ')).toContain(
      '#000 calc(100% - var(--address-clear) * (46px + var(--address-extensions, 0) * 26px) - 24px), transparent calc(100% - var(--address-clear) * (46px + var(--address-extensions, 0) * 26px))',
    );
    for (const selector of ['.tab-title', '.address-input']) {
      expect(rule(selector)).not.toContain('ellipsis');
    }
  });

  // Mac SideAddressBar.swift:14-21: 24 square, 2 apart, 4 from the bar's edge;
  // HoverableButtonConfig of :28-42: hover fill, radius 4.
  it("places the address row's controls as Mac does", () => {
    const row = rule('.address-controls');
    expect(row).toContain('position: absolute');
    expect(row).toContain('right: 4px');
    expect(row).toContain('gap: 2px');
    expect(rule('.row.address')).toContain('position: relative');
    const control = rule('.address-control');
    for (const declaration of ['width: 24px', 'height: 24px', 'border-radius: 4px']) {
      expect(control).toContain(declaration);
    }
    expect(rule('.address-control:hover')).toContain('background: var(--row-hover)');
  });

  // Mac SideAddressBar.swift:20, :145-175: 0.1 s, none with reduced motion;
  // :215-260: the text's fade moves with the controls and the text keeps the
  // whole width while they are hidden (the 46px: the row's left edge from the
  // address button's right one).
  it('fades the controls and the text together in 0.1 s, at once with reduced motion', () => {
    expect(rule('.address-controls')).toContain('opacity: 0');
    expect(rule('.address-controls')).toContain('pointer-events: none');
    expect(rule('.address-controls')).toContain('transition: opacity 0.1s ease-in-out');
    expect(rule(".address-controls[data-shown='true']")).toContain('opacity: 1');
    expect(rule(".address-controls[data-shown='true']")).toContain('pointer-events: auto');
    expect(css).toMatch(/@property --address-clear\s*\{[^}]*initial-value: 0;/);
    expect(rule('.address-input')).toContain('transition: --address-clear 0.1s ease-in-out');
    expect(rule(".row.address:has(> [data-shown='true']) .address-input")).toContain(
      '--address-clear: 1;',
    );
    expect(css).toMatch(
      /prefers-reduced-motion: reduce\)\s*\{\s*\.address-controls,\s*\.address-input,\s*\.web-address \.address-controls,\s*\.web-address \.address-input\s*\{\s*transition: none/,
    );
  });

  // Mac SideAddressBar.swift:517-555 (a 16 square icon in
  // the 24 button), HeaderExtensionsView.swift:18-31, :84-93 (the badge: 8pt
  // semibold, 2 side padding, at least 11 square, a capsule whose lower right
  // is 4 beyond the icon's, i.e. at the button's), ExtensionManager.swift:
  // 576-600 (greyed: no saturation and 20% towards white, each channel
  // 0.8 * c + 0.2, alpha kept; the filter chain below is exactly that).
  it('draws the extension buttons as Mac does', () => {
    expect(rule('.extension-action')).toContain('position: relative');
    const icon = rule('.extension-icon');
    expect(icon).toContain('width: 16px');
    expect(icon).toContain('height: 16px');
    expect(rule(".extension-action[data-grayscale='true'] .extension-icon")).toContain(
      'filter: grayscale(1) invert(1) brightness(0.8) invert(1)',
    );
    const badge = rule('.extension-badge');
    for (const declaration of [
      'position: absolute',
      'right: 0',
      'bottom: 0',
      'min-width: 11px',
      'height: 11px',
      'padding: 0 2px',
      'border-radius: 999px',
      'font-size: 8px',
      'font-weight: 600',
      'pointer-events: none',
    ]) {
      expect(badge).toContain(declaration);
    }
  });

  // Mac PinnedExtensionItem.swift:150-190 (the cell: the
  // hovered tab's colour as background, the emphasized one under the pointer,
  // corner radius 6, the icon 16 centred with radius 4; the colours are the
  // 4% and 8% sets of :root), :100-140 (the badge over the icon's corner, as
  // in the address row: the face is the same 24 square), PinnedTabLayout.swift
  // :31-36 (28 high, 8 apart).
  it('draws the cells of the extension row as Mac does', () => {
    const shelf = rule('.extension-shelf');
    for (const declaration of ['display: grid', 'grid-auto-rows: 28px', 'gap: 8px']) {
      expect(shelf).toContain(declaration);
    }
    expect(shelf).toContain('flex: none');
    const cell = rule('.extension-cell');
    for (const declaration of [
      'display: grid',
      'place-items: center',
      'padding: 0',
      'border: 0',
      'border-radius: 6px',
      'background: var(--row-hover)',
    ]) {
      expect(cell).toContain(declaration);
    }
    expect(rule('.extension-cell:hover')).toContain('background: var(--cell-hover)');
    const face = rule('.extension-face');
    for (const declaration of ['position: relative', 'width: 24px', 'height: 24px']) {
      expect(face).toContain(declaration);
    }
    // PinnedExtensionItem.swift:170-174: the cell's icon only; the address
    // row's has no rounding of its own (SideAddressBar.swift:517-555).
    expect(rule('.extension-cell .extension-icon')).toContain('border-radius: 4px');
    expect(rule('.extension-icon')).not.toContain('border-radius');
  });

  // Settings Advanced: Mac SidebarNewTabStickyResolver
  // (SidebarTabListViewController.swift:22-26) and README.md:274-276: the row
  // sticks to the edge it is at once it would scroll past it; the rows under
  // it are hidden (the sidebar's own colour).
  it('sticks the New Tab row to its edge of the tab area', () => {
    expect(rule(".new-tab-row[data-edge='top']")).toMatch(/position:\s*sticky/);
    expect(rule(".new-tab-row[data-edge='top']")).toMatch(/top:\s*0/);
    expect(rule(".new-tab-row[data-edge='bottom']")).toMatch(/position:\s*sticky/);
    expect(rule(".new-tab-row[data-edge='bottom']")).toMatch(/bottom:\s*0/);
    expect(rule('.new-tab-row')).toMatch(/background:\s*var\(--space-sidebar\)/);
  });

  // Mac SidebarTabListViewController.swift:6163-6176 calling :5155-5166: a
  // drag over the list removes the floating New Tab cell, its end puts it
  // back; the row sits in the list as a row meanwhile.
  it('lets the New Tab row sit in the list while a tab is dragged over it', () => {
    expect(rule('.tab-list[data-drag-over] > .new-tab-row')).toMatch(/position:\s*static/);
  });

  it('scrolls the tab list inside its region', () => {
    expect(rule('.tabs')).toContain('overflow-y: auto');
  });

  it('uses no external resource', () => {
    expect(css).not.toMatch(/https?:|@import|url\(/);
  });

  it('keeps the margins of neighbouring rows from collapsing (36 pitch, measured 34 on the real binary)', () => {
    expect(rule('.tab-rows')).toContain('display: flex');
    expect(rule('.tab-rows')).toContain('flex-direction: column');
  });

  it('draws the Space strip as Mac does (SpacesStripView.swift:420-440, :1031-1033)', () => {
    const strip = rule('.space-strip');
    expect(strip).toContain('height: 32px');
    // Mac's strip padding is edgesSpacing 8 (:423), which the sidebar's own padding already is.
    expect(strip).toMatch(/padding:\s*0;/);
    expect(rule('.space-track')).toContain('gap: 4px');
    const item = rule('.space-item');
    expect(item).toContain('width: 24px');
    expect(item).toContain('height: 24px');
    expect(item).toContain('border-radius: 8px');
    expect(rule(".space-item[aria-pressed='true']")).toContain('0 1px 1px rgb(0 0 0 / 15%)');
  });

  it("draws the agent group's divider as Mac does: 1 by 14, centred in the 4 px gap, not hit (SpacesStripView.swift:1159-1169)", () => {
    expect(rule('.space-item')).toContain('position: relative');
    const divider = rule('.space-agent-divider');
    expect(divider).toContain('position: absolute');
    expect(divider).toContain('width: 1px');
    expect(divider).toContain('height: 14px');
    expect(divider).toContain('top: 5px');
    expect(divider).toContain('left: -2.5px');
    expect(divider).toContain('pointer-events: none');
  });

  it("colours an agent pip's badge by its state, in the top trailing corner (SpacesStripView.swift:1346-1368)", () => {
    const badge = rule('.space-badge');
    expect(badge).toContain('top: 2px');
    expect(badge).toContain('right: 2px');
    expect(badge).toContain('light-dark(#34c759, #30d158)');
    expect(rule(".space-badge[data-badge='idle']")).toContain('light-dark(#8e8e93, #98989d)');
    expect(rule(".space-badge[data-badge='error']")).toContain('light-dark(#ff3b30, #ff453a)');
    expect(rule(".space-badge[data-badge='user']")).toContain('light-dark(#ff9500, #ff9f0a)');
    expect(rule(".space-badge[data-badge='error']::after")).toContain("content: '!'");
  });

  it('clips the Space strip with 24 * 0.2 of room above and below, laid out as 32 (Mac SpacesStripView.swift:1054, :1083)', () => {
    const viewport = rule('.space-viewport');
    expect(viewport).toContain('padding: 4.8px 0');
    expect(viewport).toContain('margin: -4.8px 0');
  });

  it('right-aligns back, forward and reload 1 apart, 9 from the edge, with the "..." button leading (Mac SidebarHeaderView.swift:301-307, :66, :385-390)', () => {
    const row = rule('.row.navigation');
    expect(row).toContain('justify-content: flex-start');
    expect(rule('.nav-more + .nav-button')).toContain('margin-left: auto');
    expect(row).toContain('gap: 1px');
    // The sidebar's padding is 8; Mac's trailing inset is 9.
    expect(row).toContain('padding-right: 1px');
  });

  it("gives the page-drawn frame's head row the default's layout and only adds the drag area", () => {
    for (const r of allRules()) {
      if (!r.selector.includes("[data-page-frame='true']")) continue;
      if (!/\.row\.navigation|\.nav-more|\.nav-button/.test(r.selector)) continue;
      expect(r.body.replace(/\s+/g, ' ').trim(), r.selector).toMatch(/^app-region: (no-)?drag;$/);
    }
    expect(rule(".shell[data-page-frame='true'] .row.navigation")).toContain('app-region: drag');
  });

  it('starts the head row\'s own controls 10 after the window buttons on the left: 9 of margin and the row\'s gap of 1 (Mac SidebarHeaderView.swift:750-752, "x + 10")', () => {
    expect(rule(".window-buttons[data-side='leading']")).toContain('margin-right: 9px');
    expect(rule('.row.navigation')).toContain('gap: 1px');
  });

  it('fills the address bar with the hovered-row colour, black or white 4%, and 8% under the pointer (Mac SideAddressBar.swift:649-661, sidebar-tab-hovered colour sets)', () => {
    expect(rule('.row.address')).toContain('background: var(--field-fill)');
    expect(rule('.row.address:hover')).toContain('background: var(--field-hover)');
    expect(rule('.row.address')).toContain('padding: 0 8px 0 12px');
    const { light, dark } = variables();
    expect([light['--field-fill'], light['--field-hover']]).toEqual([
      'rgb(0 0 0 / 4%)',
      'rgb(0 0 0 / 8%)',
    ]);
    expect([dark['--field-fill'], dark['--field-hover']]).toEqual([
      'rgb(255 255 255 / 4%)',
      'rgb(255 255 255 / 8%)',
    ]);
  });

  it('colours rows by Mac asset colours: hover 4%, selection white in light and white 29% in dark (measured) (Assets sidebar-tab-*)', () => {
    const { light, dark } = variables();
    expect([light['--row-hover'], light['--row-selected']]).toEqual(['rgb(0 0 0 / 4%)', '#fff']);
    expect([dark['--row-hover'], dark['--row-selected']]).toEqual([
      'rgb(255 255 255 / 4%)',
      'rgb(255 255 255 / 29%)',
    ]);
  });

  it('applies the measured text colours by rule: header 55%, selected row text, New Tab 30% (NOTES-BUILTIN.md)', () => {
    expect(rule('.bm-header-title')).toContain('color: var(--header-text)');
    expect(rule(".tab-row[aria-selected='true']")).toContain('color: var(--row-selected-text)');
    expect(rule(".bm-row[aria-selected='true']")).toContain('color: var(--row-selected-text)');
    expect(rule('.new-tab-row')).toContain('color: var(--tertiary)');
    expect(rule('.pin-cell')).toContain('background: var(--strip-hover)');
    const { light, dark } = variables();
    expect([light['--header-text'], dark['--header-text']]).toEqual([
      'rgb(0 0 0 / 55%)',
      'rgb(255 255 255 / 55%)',
    ]);
    expect(light['--row-selected-text']).toBe('#232323');
  });

  it('keeps the bookmark rename field opaque although the selected row is translucent in dark', () => {
    expect(rule('.bm-edit')).toContain('background: var(--field-edit)');
    const { light, dark } = variables();
    expect([light['--field-edit'], dark['--field-edit']]).toEqual(['#fff', '#3a3a3d']);
  });

  it('colours text by the appearance only, as Mac does (DefaultColors.swift:16-33)', () => {
    const { light, dark } = variables();
    expect([light['--fg'], light['--muted'], light['--tertiary']]).toEqual([
      'rgb(0 0 0 / 85%)',
      '#666',
      'rgb(0 0 0 / 30%)',
    ]);
    expect([dark['--fg'], dark['--muted'], dark['--tertiary']]).toEqual([
      'rgb(255 255 255 / 80%)',
      '#b3b3b3',
      'rgb(255 255 255 / 30%)',
    ]);
  });

  it('keeps the strip on one line and the + in its place, out of sight until the pointer is in the row', () => {
    expect(rule('.space-viewport')).toContain('overflow: hidden');
    expect(rule('.space-track')).toContain('width: max-content');
    expect(rule('.space-add')).toContain('opacity: 0');
    expect(
      rule('.space-strip:hover .space-add,\n.space-strip:has(:focus-visible) .space-add'),
    ).toContain('opacity: 1');
  });

  it('lets the create form cover the sidebar under the strip, in the sidebar colour', () => {
    const overlay = rule('.create-space-overlay');
    expect(overlay).toContain('position: absolute');
    expect(overlay).toContain('bottom: 0');
    expect(overlay).toContain('background: var(--space-sidebar)');
    expect(rule('.create-space form')).toContain('max-width: 320px');
  });

  it('gives the window the colours of the Space theme, dark ones in a dark appearance', () => {
    expect(rule('.sidebar')).toContain('background: var(--space-sidebar)');
    expect(rule('.shell')).toMatch(
      /--space-sidebar: light-dark\(\s*var\(--space-sidebar-light[^;]*var\(--space-sidebar-dark/,
    );
  });

  // The form's Color row must wrap instead of running out of the
  // narrowest sidebar. jsdom does not lay out, so this ties the rules and the
  // arithmetic to each other: it proves the rules that let the row wrap and
  // that the 8 swatches still fit one line at the default 240 (with 36 px for
  // the label); the real boxes are a real-binary check's.
  it('lets the Color row wrap in a narrow sidebar and keeps its 8 swatches on one line at 240', () => {
    // `gap: <row> <column>`: the column gap is the second value.
    const columnGap = (body: string) => {
      const match = /(?:^|[;\s])gap:\s*[\d.]+px\s+([\d.]+)px/.exec(body);
      if (!match) throw new Error(`no two-value gap in ${body}`);
      return Number(match[1]);
    };
    const px = (body: string, name: string) => {
      const match = new RegExp(`(?:^|[;\\s])${name}:\\s*([\\d.]+)px`).exec(body);
      if (!match) throw new Error(`no ${name} in ${body}`);
      return Number(match[1]);
    };
    const swatches = rule('.color-swatches');
    expect(swatches).toContain('flex-wrap: wrap');
    expect(swatches).toContain('min-width: 0');
    expect(rule('.color-swatch')).toContain('flex: none');
    // The row grows with its lines: no fixed height.
    expect(rule('.color-row')).not.toMatch(/(?:^|[;\s])height:/);
    expect(px(rule('.color-row'), 'min-height')).toBe(32);
    const width = px(rule('.color-swatch'), 'width');
    const line = 8 * width + 7 * columnGap(swatches);
    const row = rule('.color-row');
    const padding = /padding:\s*\S+\s+(\d+)px\s+\S+\s+(\d+)px/.exec(row);
    const sides = padding ? Number(padding[1]) + Number(padding[2]) : NaN;
    // 240 wide, the overlay's 16 px on each side, the row's own padding, the
    // gap after the label, and 36 px for the label.
    const room = 240 - 2 * 16 - sides - columnGap(row) - 36;
    expect(line).toBeLessThanOrEqual(room);
  });

  // Incognito 03: a colour asked of the system alone would stay light in an
  // incognito window, which is dark by its color-scheme only.
  it('takes every difference between the looks from light-dark(), never from the media query', () => {
    expect(css).not.toContain('prefers-color-scheme');
  });

  // Incognito 03 changes no normal window: the create form's swatches and
  // button had dark rules that the later base rules always overrode, so they
  // show the light values in a dark appearance too.
  it("keeps the swatches' and the Create button's light values in a dark appearance, as shipped", () => {
    const element = (className: string) => {
      const box = document.createElement('button');
      box.className = className;
      box.style.setProperty('--swatch-light', '#111111');
      box.style.setProperty('--swatch-dark', '#222222');
      box.style.setProperty('--space-accent-light', '#333333');
      box.style.setProperty('--space-accent-dark', '#444444');
      document.body.replaceChildren(box);
      return box;
    };
    expect(styleValue(css, element('color-swatch'), 'background', 'dark')).toBe('#111111');
    expect(styleValue(css, element('create-button'), 'background', 'dark')).toBe('#333333');
  });

  // Where the window is dragged by; only with the page-drawn frame.
  it('drags the window by the head row and by nothing else (not the tab list, not the other rows, nothing above the web page)', () => {
    const dragging = allRules()
      .filter((r) => /app-region:\s*drag/.test(r.body))
      .map((r) => r.selector)
      .sort();
    // And the Balanced web header's empty part (its buttons are .nav-button).
    expect(dragging).toEqual([
      ".shell[data-page-frame='true'] .row.navigation",
      ".shell[data-page-frame='true'] .web-header",
    ]);
    expect(rule(".shell[data-page-frame='true'] .window-button")).toMatch(/app-region: no-drag/);
    expect(rule(".shell[data-page-frame='true'] .nav-button")).toMatch(/app-region: no-drag/);
  });

  it('declares no drag or no-drag area at all with the system frame', () => {
    for (const r of allRules()) {
      if (!r.body.includes('app-region')) continue;
      expect(
        r.selector.includes("[data-page-frame='true']"),
        'an app-region outside the page-drawn frame',
      ).toBe(true);
    }
  });

  it('lets the web content fill the right of the sidebar in either frame: no card, no band', () => {
    expect(rule('.content').replace(/\s+/g, ' ').trim()).toBe(
      'flex: 1; min-width: 0; background: transparent;',
    );
    expect(rule('.main').replace(/\s+/g, ' ').trim()).toBe(
      'display: flex; flex: 1; flex-direction: column; min-width: 0;',
    );
    // Nothing else reaches them: no padding, no radius, no outline, no band.
    for (const r of allRules()) {
      if (r.selector === '.content' || r.selector === '.main') continue;
      expect(/(^|[\s>])\.(main|content|band)\b/.test(r.selector), r.selector).toBe(false);
    }
  });

  it('has no divider on the sidebar (Mac has none)', () => {
    expect(rule('.sidebar')).not.toMatch(/border(?!-box)/);
  });

  it('hovers a window button with a light grey circle of 28 and never turns the close button red', () => {
    expect(rule('.window-button')).toContain('width: 32px');
    expect(rule('.window-button::before')).toContain('width: 28px');
    expect(rule('.window-button::before')).toContain('border-radius: 50%');
    expect(rule('.window-button:hover::before')).toContain('background: var(--cell-hover)');
    // Every rule that can reach a window button: no colour but a variable,
    // transparent, or a grey (equal channels).
    const reaching = allRules().filter((r) => /window-button|window-buttons/.test(r.selector));
    expect(reaching.length).toBeGreaterThan(3);
    for (const r of reaching) {
      const colours =
        r.body.match(/#[0-9a-fA-F]{3,8}\b|rgba?\([^)]*\)|\b(?:red|crimson|tomato)\b/g) ?? [];
      for (const colour of colours) {
        const channels = /rgba?\(\s*(\d+)[ ,]+(\d+)[ ,]+(\d+)/.exec(colour);
        const grey =
          channels !== null && channels[1] === channels[2] && channels[2] === channels[3];
        expect(grey, `${r.selector}: ${colour}`).toBe(true);
      }
    }
  });
});

// Mac's split row draws its inner divider in the theme's
// separator role (SidebarCellViews.swift:832), black or white 6%
// (DefaultColors.swift:54-57), so the sidebar's colour shows through.
describe('the split row separator', () => {
  it('is the 6% overlay of black or white, not the opaque line colour', () => {
    const { light, dark } = variables();
    expect(light['--separator']).toBe('rgb(0 0 0 / 6%)');
    expect(dark['--separator']).toBe('rgb(255 255 255 / 6%)');
    expect(rule('.split-segment + .split-segment::before')).toContain(
      'background: var(--separator)',
    );
  });
});

// A split pane's close button stays inside its pane beside its favicon
// (Mac SidebarCellViews.swift:1252-1267): it gives up its 2px inset, then its
// width, and the title collapses before it moves (:1276-1281). The page tests
// have no layout: they pin the declarations that make it so.
describe('a split segment close button', () => {
  it('narrows inside its segment, beside its favicon (Mac SidebarCellViews.swift:1252-1267)', () => {
    const segment = rule('.split-segment');
    expect(segment).toContain('container-type: inline-size');
    const close = rule('.split-close');
    expect(close).toContain('position: absolute');
    expect(close).toContain('width: 0');
    // No flex gap is left between the favicon and the button, and the
    // segment's right edge bounds it.
    expect(close).not.toContain('margin-left');
    const shown = rule(
      '.split-row:hover .split-close,\n.split-row:has(.split-close:focus-visible) .split-close',
    );
    expect(shown).toContain('width: var(--split-close-width)');
    expect(shown).toContain('right: var(--split-close-inset)');
    expect(segment).toMatch(/--split-close-width: clamp\(0px, [^;]*24px\)/);
    expect(segment).toMatch(/--split-close-inset: clamp\(0px, [^;]*2px\)/);
  });

  it('shows under the pointer or when one has the keyboard, not while the row merely holds it', () => {
    expect(css).not.toContain('.split-row:focus-within');
    expect(css).toContain('.split-row:has(.split-close:focus-visible)');
  });

  it('is reserved from the title only while it shows, and the title collapses first', () => {
    const title = rule(
      '.split-row:hover .split-segment .tab-title,\n.split-row:has(.split-close:focus-visible) .split-segment .tab-title',
    );
    expect(title).toContain(
      'margin-right: calc(var(--split-close-inset) + var(--split-close-width)',
    );
  });
});

// The Not secure chip keeps its label only while 120 px
// stay for the address beside it (Windows phi_shell_window.cc:7609-7616,
// `right + Scaled(120) > field.right`); the chip's own measures are Windows'
// (phi_shell_window.h:2084-2089): inset 4, lead 8, triangle 16, gap 5, trail
// 10, and the label's width, measured in Chromium (13px semibold).
describe('the Not secure cue', () => {
  const INSET = 4;
  const LEAD = 8;
  const TRIANGLE = 16;
  const GAP = 5;
  const TRAIL = 10;
  const LABEL = 79.3;
  const ADDRESS = 120;

  it('keeps the label only while the bar leaves 120 px for the address', () => {
    const full = Math.ceil(INSET + LEAD + TRIANGLE + GAP + LABEL + TRAIL + ADDRESS);
    const match = /@container \(width < (\d+)px\)\s*\{\s*\.address-cue \{/.exec(css);
    expect(match?.[1]).toBe(String(full));
  });

  it('gives the chip the measures it is laid out by', () => {
    const cue = rule('.address-cue');
    expect(cue).toContain('margin: 0 8px 0 4px');
    expect(cue).toContain('padding: 0 10px 0 8px');
    expect(cue).toContain('gap: 5px');
    expect(cue).toContain('height: 24px');
  });
});

// The sidebar's narrowest width with window buttons in the
// head row is the client's number (client/shell_json.h, SidebarMinWidth). It is
// derived from these rules; a later change of a button's size fails here.
describe('the head row and the sidebar narrowest width', () => {
  const px = (selector: string, property: string): number => {
    const match = new RegExp(`(?:^|[;\\s])${property}:\\s*(\\d+)px`).exec(rule(selector));
    if (!match) throw new Error(`no ${property} in ${selector}`);
    return Number(match[1]);
  };
  const cpp = (name: string): number => {
    const match = new RegExp(`inline constexpr int32_t ${name} = (\\d+);`).exec(header);
    if (!match) throw new Error(`no ${name} in shell_json.h`);
    return Number(match[1]);
  };

  it("has the client's numbers in the rules of the row", () => {
    expect(cpp('kSidebarPadding')).toBe(px('.sidebar', 'padding'));
    expect(cpp('kWindowButtonWidth')).toBe(px('.window-button', 'width'));
    expect(cpp('kWindowButtonsMargin')).toBe(
      px(".window-buttons[data-side='leading']", 'margin-right'),
    );
    expect(cpp('kHeadRowGap')).toBe(px('.row.navigation', 'gap'));
    expect(cpp('kHeadRowEndPadding')).toBe(px('.row.navigation', 'padding-right'));
    expect(cpp('kHeadRowButtonWidth')).toBe(px('.nav-button', 'width'));
    expect(cpp('kHeadRowDragStretch')).toBe(px('.nav-more', 'margin-right'));
  });

  // The row holds the sidebar toggle, "...", back, forward, reload in Performance and, in
  // Balanced, the sidebar toggle and Search Tabs ("..." is at the web header's right end); each
  // component's buttons are counted in its own file.
  it('has as many buttons beside the window buttons as the client counts, in each mode', () => {
    const buttons = (source: string) => [...source.matchAll(/className="nav-button/g)].length;
    // The head row's "..." (the header's is the same component with `inHeader`).
    expect(moreButton).toContain("'nav-button nav-more'");
    expect(buttons(navigationButtons)).toBe(3);
    expect(buttons(searchTabsButton)).toBe(1);
    // The toggle is not counted: without room for it the row goes without (below).
    expect(cpp('kHeadRowButtonsPerformance')).toBe(1 + buttons(navigationButtons));
    expect(buttons(sidebarToggleButton)).toBe(1);
    expect(cpp('kHeadRowButtonsBalanced')).toBe(
      buttons(searchTabsButton) + buttons(sidebarToggleButton),
    );
  });

  // The Balanced row's stretch to move the window by lies after the toggle.
  it("keeps the client's stretch after the Balanced row's toggle (Choice: as after Performance's \"...\")", () => {
    expect(cpp('kHeadRowDragStretch')).toBe(
      px('.row.navigation > .nav-sidebar-toggle', 'margin-right'),
    );
  });

  it("gives Performance's toggle room from the client's numbers and one more button on", () => {
    const narrowest = (windowButtons: number) =>
      2 * cpp('kSidebarPadding') +
      windowButtons * cpp('kWindowButtonWidth') +
      (windowButtons > 0 ? cpp('kWindowButtonsMargin') : 0) +
      (cpp('kHeadRowButtonsPerformance') + 1) * (cpp('kHeadRowButtonWidth') + cpp('kHeadRowGap')) +
      cpp('kHeadRowDragStretch') +
      cpp('kHeadRowEndPadding');
    for (const windowButtons of [0, 1, 2, 3]) {
      expect(toggleFits(narrowest(windowButtons), windowButtons)).toBe(true);
      expect(toggleFits(narrowest(windowButtons) - 1, windowButtons)).toBe(false);
    }
  });

  it('has one stretch only in Performance, after "...": none between the toggle and it', () => {
    expect(rule('.row.navigation > .nav-sidebar-toggle:has(+ .nav-more)')).toContain(
      'margin-right: 0',
    );
  });

  it("puts Search Tabs, the Balanced row's last button, at the row's end (auto margin)", () => {
    expect(searchTabsButton).toContain('className="nav-button nav-search-tabs"');
    expect(rule('.nav-search-tabs')).toContain('margin-left: auto');
  });

  it('keeps the rest of the row free for the back button (auto margin)', () => {
    expect(rule('.nav-more + .nav-button')).toContain('margin-left: auto');
  });
});

// The sidebar hidden and shown.
describe('the sidebar toggle', () => {
  it('draws a hidden sidebar 0 wide', () => {
    const hidden = rule('.shell[data-sidebar-hidden] .sidebar');
    expect(hidden).toContain('width: 0');
    expect(hidden).toContain('min-width: 0');
    expect(hidden).toContain('padding: 0');
    expect(hidden).toContain('overflow: clip');
  });

  it('lays the revealed sidebar over the content area, which keeps its place', () => {
    const revealed = rule('.shell[data-sidebar-revealed] .sidebar');
    expect(revealed).toContain('position: fixed');
    expect(revealed).toContain('inset: 5px auto 5px 5px');
  });

  it("moves the width in 110 ms on Mac's curve only while a toggle is in flight (Mac PhiSplitView.swift:88-92)", () => {
    const flight = rule('.shell[data-sidebar-toggling] .sidebar');
    expect(flight).toMatch(/transition:\s*width 0\.11s cubic-bezier\(0\.1, 0\.4, 0\.6, 1\)/);
    expect(flight).toContain('min-width: 0');
    expect(rule('.sidebar')).not.toContain('transition');
  });

  it('does not move it with reduced motion (Mac ShellSplitViewController.swift:207, :212-213)', () => {
    expect(raw.replace(/\/\*[\s\S]*?\*\//g, '')).toMatch(
      /prefers-reduced-motion: reduce\)\s*\{\s*\.shell\[data-sidebar-toggling\] \.sidebar\s*\{\s*transition: none/,
    );
  });

  it('keeps the contents at their width while the sidebar moves or is hidden (Choice: no reflow)', () => {
    expect(
      rule('.shell[data-sidebar-hidden] .sidebar > *,\n.shell[data-sidebar-toggling] .sidebar > *'),
    ).toContain('min-width: calc(var(--sidebar-width) - 16px)');
  });

  it('places the header toggle 16 from the edge, 8 in placeholder mode and after window buttons (Mac WebContentHeaderView.swift:182-184)', () => {
    expect(rule('.web-leading')).toContain('padding-left: 16px');
    expect(rule(".shell[data-placeholder='on'] .web-leading")).toContain('padding-left: 8px');
    expect(rule('.web-leading:has(.window-buttons)')).toContain('padding-left: 8px');
    expect(rule('.web-leading')).toContain('flex: none');
    // The toggle keeps the head row's x after the window buttons (the row's gap).
    expect(rule('.web-leading')).toContain('gap: 1px');
    expect(rule('.row.navigation')).toContain('gap: 1px');
  });

  it('puts Back 8 after the toggle (Mac WebContentHeaderView.swift:233-237)', () => {
    expect(rule('.web-leading + .web-navigation')).toContain('padding-left: 8px');
  });
});

// The agent's notification card in Mac's sidebar form
// (NotificationMessageCardView.swift, SidebarViewController.swift:1050-1075,
// :1586-1606).
describe('the notification card', () => {
  it('sits 8 in from both edges with 12 above for the stack, at most 200 high', () => {
    expect(rule('.notification-area')).toContain('margin: 12px 8px 8px');
    expect(rule('.notification-card')).toContain('max-height: 200px');
  });

  it('has a 10 by 8 padding, a radius of 8 and a gap of 8 (Mac :193-218)', () => {
    const card = rule('.notification-card');
    expect(card).toContain('padding: 8px 10px');
    expect(card).toContain('border-radius: 8px');
    expect(card).toContain('gap: 8px');
  });

  it('has a capsule main button 20 high in the Space colour (Mac :445-507)', () => {
    const run = rule('.notification-run');
    expect(run).toContain('height: 20px');
    expect(run).toContain('border-radius: 10px');
    expect(run).toContain('background: var(--space-accent)');
  });

  it('keeps the text to 8 lines and the title to one (Mac :242-263)', () => {
    expect(rule('.notification-message')).toContain('-webkit-line-clamp: 8');
    expect(rule('.notification-title')).toContain('white-space: nowrap');
  });

  it('shows the pager only while the pointer is on the card, its place kept (Mac :542-543)', () => {
    expect(rule('.notification-card:not(:hover) .notification-page')).toContain('opacity: 0');
  });

  // SwiftUI applies scaleEffect about the centre, then rotationEffect about the
  // bottom right corner, then offset; CSS applies a transform from the right.
  it('draws the stack behind a card of several: 0.9, 2 degrees, -6 and -12 (Mac :148-159)', () => {
    const back = rule('.notification-card[data-stacked]::before').replace(/\s+/g, ' ');
    expect(back).toContain(
      'transform: translate(-6px, -12px) translate(50%, 50%) rotate(2deg) translate(-50%, -50%) scale(0.9)',
    );
    expect(back).not.toContain('transform-origin');
    expect(back).toContain('z-index: -1');
  });

  // The card makes no stacking context of its own, so the card behind it
  // paints under its background; the area keeps it above the sidebar.
  it('paints the stack under the card and above the sidebar', () => {
    expect(rule('.notification-card')).not.toMatch(/isolation|z-index/);
    expect(rule('.notification-area')).toContain('isolation: isolate');
  });
  // The head's three icon buttons 2 apart (Mac :229-238).
  it('keeps the head buttons 2 apart', () => {
    expect(rule('.notification-head-buttons')).toContain('gap: 2px');
  });
});

// The sidebar's bottom bar (the row with the
// bulb): Mac SidebarBottomBar.swift:35, :104 (24 high), :137-139 (4 between
// the buttons), :150 (8 in from the edges); SidebarViewController.swift:
// 1072-1084 (8 below).
describe('the sidebar footer', () => {
  // The 8 in from the edges and below are the sidebar's own padding (the
  // bar has no margin or padding of its own).
  it('is 24 high, 8 in from the edges, with 8 below, and takes no height from elsewhere', () => {
    const bar = rule('.sidebar-footer');
    expect(rule('.sidebar')).toContain('padding: 8px');
    expect(bar).toContain('flex: none');
    expect(bar).toContain('height: 24px');
    expect(bar).toContain('padding: 0;');
    expect(bar).not.toContain('margin');
    expect(bar).toContain('gap: 4px');
  });

  // Mac DownloadButton.swift:85-97, :113 and CardEntryButton (SidebarBottomBar
  // .swift:460-505): 24 by 24, radius 6, the tab hover colour; one style.
  it('has one 24 by 24 button style, radius 6, the tab hover colour under the pointer', () => {
    const button = rule('.sidebar-footer-button');
    expect(button).toContain('width: 24px');
    expect(button).toContain('height: 24px');
    expect(button).toContain('border-radius: 6px');
    expect(button).toContain('border: 0');
    expect(rule('.sidebar-footer-button:hover')).toContain(
      'background: light-dark(rgb(0 0 0 / 4%), rgb(255 255 255 / 4%))',
    );
  });

  // Mac ProfileButton.swift:48-53: round (radius 12), clipped, no hover colour
  // (an unbordered NSButton) and no border without a picture (:85).
  it('has a round avatar with no hover colour', () => {
    const avatar = rule('.sidebar-footer-profile,\n.sidebar-footer-profile:hover');
    expect(avatar).toContain('border-radius: 12px');
    expect(avatar).toContain('background: transparent');
  });

  // Mac ProfileButton.swift:48-55, :82-83: the picture fills the round
  // 24 button, scaled to fit, with a border of 1 in common-border-color
  // (black 8%, white 8% in the dark).
  it("rounds the account's picture with a border of 1", () => {
    const img = rule('.sidebar-footer-avatar');
    expect(img).toContain('width: 24px');
    expect(img).toContain('height: 24px');
    expect(img).toContain('box-sizing: border-box');
    expect(img).toContain('border-radius: 12px');
    expect(img).toContain('object-fit: contain');
    expect(img).toContain('border: 1px solid light-dark(rgb(0 0 0 / 8%), rgb(255 255 255 / 8%))');
  });

  // Mac SidebarBottomBar.swift:644-649: the controls hidden, the bar's height kept.
  it('draws no button while the New Space form covers it, and keeps its height', () => {
    expect(rule('.sidebar-footer[data-covered] > *')).toContain('visibility: hidden');
  });

  // Mac pops it to 1.18 after 0.22 s, 0.12 s up and 0.18 s down.
  it('pops once as it appears', () => {
    expect(rule('.notification-bulb')).toContain('animation: notification-bulb-pop 0.52s');
  });
});

// Mac's progress bar and the button's own animation
// (DownloadButton.swift:87-89, :101-112). Choice: the arrow's move (2.5
// down and back in 0.6 s) is Linux's own, and it does not move, nor does the
// bar fade, under reduced motion.
describe('shell.css downloads indicator', () => {
  it('draws a bar 14 by 2 under the icon, 1 above the bottom, in the Space colour', () => {
    const bar = rule('.sidebar-footer-progress');
    expect(bar).toContain('width: 14px');
    expect(bar).toContain('height: 2px');
    expect(bar).toContain('bottom: 1px');
    expect(bar).toContain('color-mix(in srgb, var(--space-accent) 20%, transparent)');
    expect(bar).toContain('opacity: 0');
    expect(bar).toContain('transition: opacity 0.2s ease-in-out');
    expect(rule('.sidebar-footer-progress[data-active]')).toContain('opacity: 1');
    expect(rule('.sidebar-footer-progress-fill')).toContain('background: var(--space-accent)');
  });

  it('moves the arrow once, and not under reduced motion', () => {
    expect(rule('.download-arrow-play')).toContain('animation: download-arrow-move 0.6s');
    expect(rule('.download-arrow-play')).not.toContain('infinite');
    expect(css).toMatch(
      /@media \(prefers-reduced-motion: reduce\) \{\s*\.download-arrow-play \{\s*animation: none;/,
    );
  });
});

// The header's extension buttons (Mac HeaderExtensionsView.swift:10-14).
describe("the header's right end", () => {
  it('has 24 square buttons with a 14 icon, a round hover fill and a 26 high group', () => {
    const control = rule('.header-control');
    expect(control).toContain('width: 24px');
    expect(control).toContain('height: 24px');
    expect(control).toContain('border-radius: 50%');
    expect(rule('.header-control .extension-icon')).toContain('width: 14px');
    expect(rule('.header-extensions')).toContain('height: 26px');
    expect(rule('.header-extensions')).toContain('gap: 2px');
    expect(rule('.web-trailing')).toContain('gap: 6px');
    expect(rule('.web-trailing')).toContain('padding-right: 6px');
  });

  // The window buttons at the header's end follow the header's controls.
  it("has the trailing window buttons flush to the end, with the header controls' hover", () => {
    expect(rule(".window-buttons[data-side='trailing'] .window-button:hover::before")).toContain(
      'background: var(--row-hover)',
    );
    expect(rule('.header-control:hover')).toContain('background: var(--row-hover)');
    expect(() => rule(".window-buttons[data-side='trailing']")).toThrow();
    expect(rule('.window-button')).toContain('width: 32px');
  });

  // Linux's own rule (Mac's window buttons are in the sidebar's head): "..."
  // and the window buttons stay whole at every window width; before them the address bar, then the
  // navigation buttons (clipped from their end), then the Extensions button give way.
  it('keeps "..." and the window buttons whole and lets the parts before them give way', () => {
    expect(rule('.window-buttons')).toContain('flex: none');
    expect(rule('.header-more')).toContain('flex: none');
    const navigation = rule('.web-navigation');
    expect(navigation).toContain('min-width: 0');
    expect(navigation).toContain('overflow: clip');
    // The navigation gives way long before the Extensions button: its shrink weighs 1000 to 1.
    expect(navigation).toContain('flex: 0 1000 auto');
    const trailing = rule('.web-trailing');
    expect(trailing).toContain('flex: 0 1 auto');
    expect(trailing).toContain('min-width: 0');
    const extensions = rule('.header-extensions');
    expect(extensions).toContain('min-width: 0');
    expect(extensions).toContain('overflow: clip');
    expect(rule('.row.address.web-address')).toContain('min-width: 0');
    // Nothing in the header scrolls.
    for (const r of allRules().filter((x) =>
      /^\.(web-|header-(extensions|control|more))/.test(x.selector),
    )) {
      expect(r.body, r.selector).not.toMatch(/overflow(-x)?:\s*(auto|scroll|hidden)/);
    }
  });

  // "..." took a press as a window drag; the header's other buttons do not.
  it('keeps "..." out of the window-drag area', () => {
    expect(rule(".shell[data-page-frame='true'] .header-more")).toContain('app-region: no-drag');
  });
});

// The hidden sidebar shown over the web content is a panel of its own (Mac
// FloatingSidebarHostViewController.swift:907 the inset 5, :1083-1084 a border of 1
// in the border colour, DefaultColors.swift:69).
describe('the revealed sidebar', () => {
  const panel = () => rule('.shell[data-sidebar-revealed] .sidebar');

  it('stands 5 inside the window, rounded like its rows, its contents as wide as docked', () => {
    expect(panel()).toContain('inset: 5px auto 5px 5px');
    expect(panel()).toContain('border-radius: 8px');
    expect(panel()).toContain('border: 1px solid var(--floating-sidebar-border)');
    // The docked padding is 8; the border takes 1 of it.
    expect(panel()).toContain('padding: 7px');
    expect(panel()).not.toContain('overflow');
  });

  it('borders the panel black or white 8%', () => {
    expect(panel()).toContain(
      '--floating-sidebar-border: light-dark(rgb(0 0 0 / 8%), rgb(255 255 255 / 8%))',
    );
  });

  it('casts a shadow that ends within the room left for it', () => {
    const shadow = /box-shadow: (\d+)px 0 (\d+)px/.exec(panel());
    expect(Number(shadow?.[1]) + Number(shadow?.[2])).toBe(SIDEBAR_FLOAT_SHADOW);
  });

  it("paints the whole cut strip in the panel's colour, a little darker, in both appearances", () => {
    const backdrop = rule('.shell[data-sidebar-revealed]::before');
    expect(backdrop).toContain('position: fixed');
    const ground = (black: number) =>
      `color-mix(in srgb, var(--space-sidebar), #000 ${String(black)}%)`;
    expect(backdrop.replace(/\s+/g, ' ').replace(/\( /g, '(').replace(/ \)/g, ')')).toContain(
      `background: light-dark(${ground(8)}, ${ground(20)})`,
    );
    expect(backdrop).toContain(
      `width: calc(var(--sidebar-width) + ${String(SIDEBAR_FLOAT_INSET + SIDEBAR_FLOAT_SHADOW)}px)`,
    );
  });

  // A drag begun beside the panel would select the web header's text.
  it('starts no text selection from the panel, its gaps or its strip, only while revealed', () => {
    expect(panel()).toContain('user-select: none');
    expect(rule('.sidebar')).not.toContain('user-select');
  });

  it('counts the gaps and the shadow strip as the sidebar for the pointer', () => {
    // From the padding box: 1 of border, then 5 of gap or 10 of shadow.
    expect(rule('.shell[data-sidebar-revealed] .sidebar::before')).toContain(
      'inset: -6px -11px -6px -6px',
    );
  });

  it('keeps the edge handle and the dialog scrim within the rounded panel', () => {
    const edge = rule('.shell[data-sidebar-revealed] .resize-edge');
    expect(edge).toContain('top: 7px');
    expect(edge).toContain('bottom: 7px');
    const scrim = rule('.shell[data-sidebar-revealed] .sidebar .scrim');
    expect(scrim).toContain('inset: 5px auto 5px 5px');
    expect(scrim).toContain('border-radius: 8px');
  });

  it('rounds the New Space form with the panel it covers', () => {
    // The panel's 8 less its border's 1.
    expect(rule('.shell[data-sidebar-revealed] .create-space-overlay')).toContain(
      'border-radius: 0 0 7px 7px',
    );
  });

  it('leaves the docked sidebar as it was', () => {
    const sidebar = rule('.sidebar');
    expect(sidebar).toContain('padding: 8px');
    expect(sidebar).not.toMatch(/\bborder(-radius)?:/);
    expect(sidebar).not.toContain('box-shadow');
  });
});
