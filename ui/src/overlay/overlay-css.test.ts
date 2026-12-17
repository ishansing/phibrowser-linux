// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The numbers the overlay's look stands on, read from the file the page ships.
import { describe, expect, it } from 'vitest';
import { styleValue, type Appearance } from '../shared/appearance-test-helpers';
import extensions from './extensions-menu.css?raw';
import raw from './overlay.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the first rule whose selector is exactly `selector`. */
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

function zIndex(selector: string): number {
  const match = /z-index:\s*(\d+)/.exec(rule(selector));
  if (!match) throw new Error(`no z-index in ${selector}`);
  return Number(match[1]);
}

describe('overlay.css', () => {
  // The list is 6 + 44n high (omnibox.ts listHeight); a border on top
  // adds 1 to the content and made two rows overflow, with a scrollbar.
  it('draws the line above the suggestion list inside its height, so rows that fit do not scroll', () => {
    expect(rule('.omni-list')).not.toMatch(/border(-top)?:/);
  });

  // Mac WebContentAddressBarMenu.swift:389-395: the title alone is red.
  it("draws a critical menu row's label in the danger colour", () => {
    expect(rule(".menu-item[data-critical='true'] .menu-label")).toContain('color: var(--danger)');
  });

  // Mac's shadow, OmniBoxViewController.swift:33-38 (black, 20 down,
  // blur 50; alpha 0.30 light, 0.50 dark) and its 1 px border (:20-27, 20%).
  it("draws the input panel's outer shadow and a 1 px border as Mac does, in both looks", () => {
    expect(rule('.input-panel')).toContain('0 20px 50px var(--panel-shadow)');
    expect(rule('.input-panel')).toContain('inset 0 0 0 1px var(--panel-line)');
    expect(rule('.input-panel')).toContain('border-radius: 14px');
    const value = (token: string, appearance: Appearance) =>
      styleValue(css, document.documentElement, token, appearance);
    expect(value('--panel-shadow', 'light')).toBe('rgb(0 0 0 / 30%)');
    expect(value('--panel-line', 'light')).toBe('rgb(0 0 0 / 20%)');
    expect(value('--panel-shadow', 'dark')).toBe('rgb(0 0 0 / 50%)');
    expect(value('--panel-line', 'dark')).toBe('rgb(255 255 255 / 20%)');
  });

  // "Agent access request" carries Windows' line breaks and a
  // program path that has no space to break at.
  it("keeps a dialog body's line breaks and wraps a long word inside the card", () => {
    expect(rule('.dialog-body')).toContain('white-space: pre-line');
    expect(rule('.dialog-body')).toContain('overflow-wrap: anywhere');
  });

  it('leaves the page transparent: the web content shows through', () => {
    expect(rule('html,\nbody')).toContain('background: transparent');
  });

  it('makes the backdrop cover the page, so that a press outside a menu stays in it', () => {
    const backdrop = rule('.overlay-backdrop');
    expect(backdrop).toContain('position: fixed');
    expect(backdrop).toContain('inset: 0');
  });

  it('draws a submenu on an opaque background, so the root menu under it does not show through', () => {
    for (const appearance of ['light', 'dark'] as const) {
      const solid = styleValue(css, document.documentElement, '--menu-bg-solid', appearance);
      expect(solid).not.toContain('/'); // no alpha
    }
    expect(rule('.menu.submenu')).toContain('background: var(--menu-bg-solid)');
  });

  it('stacks notices under the backdrop, the backdrop under the menu, the menu under a dialog', () => {
    expect(zIndex('.notice-stack')).toBeLessThan(zIndex('.overlay-backdrop'));
    expect(zIndex('.overlay-backdrop')).toBeLessThan(zIndex('.menu'));
    expect(zIndex('.menu')).toBeLessThan(zIndex('.dialog-scrim'));
  });

  it("sizes the dialog and its buttons as Mac's alert (PhiAlert.swift:8-30, :378-405)", () => {
    const dialog = rule('.dialog');
    expect(dialog).toContain('width: 465px');
    expect(dialog).toContain('padding: 24px');
    expect(dialog).toContain('border-radius: 24px');
    const button = rule('.dialog-button');
    expect(button).toContain('width: 130px');
    expect(button).toContain('height: 36px');
    expect(button).toContain('border-radius: 8px');
  });

  it('keeps the dialog inside a small window', () => {
    expect(rule('.dialog')).toContain('max-width: calc(100vw - 32px)');
  });
});

// A button does not inherit the page's font by itself.
describe('extensions-menu.css', () => {
  it("draws the Website section's row buttons in the popup's font family", () => {
    const menu = extensions.replace(/\/\*[\s\S]*?\*\//g, '');
    expect(menu).toMatch(
      /\.extensions-site-certificate,\s*\.extensions-site-blocking,\s*\.extensions-site-settings\s*\{[^}]*font-family: inherit;/,
    );
  });
});
