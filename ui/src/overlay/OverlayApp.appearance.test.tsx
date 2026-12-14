// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Incognito 03: what Phi draws over the page of an incognito window is dark
// whatever the system says (Mac BrowserThemeContext.swift:41-50: the window's
// appearance is dark); the same layers of a normal window follow the system.
// The overlay page of each Phi window is its own document, so both kinds can
// be open at once.
import { act, render } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { FakeOverlayBridge, parseOverlayClientMessage } from '../bridge';
import { rootTokens, styleValue, usedAppearance } from '../shared/appearance-test-helpers';
import { OverlayApp } from './OverlayApp';
import overlay from './overlay.css?raw';
import downloads from './downloads.css?raw';
import extensions from './extensions-menu.css?raw';
import toasts from './toasts.css?raw';

const css = [overlay, downloads, extensions, toasts].join('\n');

/** Each layer: the client's message that opens it and its box as the component draws it. */
const LAYERS = [
  ['input panel', 'open-input', '.input-panel'],
  ['menu', 'open-menu', '.menu'],
  ['downloads popup', 'open-downloads', '.downloads'],
  ['extensions popup', 'open-extensions', '.extensions-menu'],
  ['toast', 'open-toasts', '.toast'],
  ['notice', 'open-notice', '.notice'],
  ['confirmation dialog', 'open-dialog', '.dialog'],
  ['name dialog', 'open-dialog-field', '.dialog'],
] as const;

const FIXTURES: Record<string, string> = import.meta.glob(
  '../../../protocol/fixtures/client-to-overlay/*.json',
  { eager: true, query: '?raw', import: 'default' },
);

function setup(mode?: 'incognito') {
  const bridge = new FakeOverlayBridge();
  const view = render(<OverlayApp bridge={bridge} />);
  act(() => {
    bridge.emit({ type: 'shell', shell: 3, ...(mode ? { mode } : {}) });
  });
  return { ...view, bridge };
}

/** Opens a layer as the client would and gives the background of its box. */
function layerBackground(
  view: ReturnType<typeof setup>,
  fixture: string,
  selector: string,
): (system: 'light' | 'dark') => string {
  const text = FIXTURES[`../../../protocol/fixtures/client-to-overlay/${fixture}.json`];
  const message = parseOverlayClientMessage(text ?? '');
  if (!message) throw new Error(`no fixture ${fixture}`);
  act(() => {
    view.bridge.emit(message);
  });
  const box = view.container.querySelector(selector);
  if (!box) throw new Error(`no ${selector} after ${fixture}`);
  return (system) => styleValue(css, box, 'background', system);
}

describe("an incognito window's overlay while the system is light", () => {
  it('draws the document in the dark appearance', () => {
    setup('incognito');
    expect(usedAppearance(css, document.body, 'light')).toBe('dark');
  });

  it.each(LAYERS)('draws the %s dark', (_name, fixture, selector) => {
    const background = layerBackground(setup('incognito'), fixture, selector);
    expect(background('light')).toMatch(/^rgb\(44 44 47/);
  });

  // A submenu is opaque, its own value of the same pair.
  it('draws a submenu dark', () => {
    setup('incognito');
    const box = document.createElement('div');
    box.className = 'menu submenu';
    document.body.append(box);
    expect(styleValue(css, box, 'background', 'light')).toBe('rgb(44 44 47)');
    box.remove();
  });

  it('draws text, lines and buttons with the dark values', () => {
    setup('incognito');
    const value = (token: string) => styleValue(css, document.body, token, 'light');
    expect(value('--menu-fg')).toBe('#f5f5f7');
    expect(value('--menu-muted')).toBe('#a1a1a6');
    expect(value('--menu-active')).toBe('rgb(255 255 255 / 12%)');
    expect(value('--secondary-bg')).toBe('#3d3d3d');
  });

  it('is the very dark a normal window gets from a dark system', () => {
    const tokens = rootTokens(css);
    const read = (system: 'light' | 'dark') =>
      tokens.map((token) => styleValue(css, document.body, token, system));
    const incognito = setup('incognito');
    const forced = read('light');
    incognito.unmount();
    setup();
    expect(forced).toEqual(read('dark'));
  });
});

// While the window's current Space is an Incognito
// Space the client says so in `shell`, again whenever it changes; what is drawn
// is dark then, and light again, for the system, when the Space is left.
describe("an Incognito Space's overlay while the system is light", () => {
  const space = (bridge: FakeOverlayBridge, incognito: boolean) => {
    act(() => {
      bridge.emit({
        type: 'shell',
        shell: 3,
        ...(incognito ? { space: 'incognito' as const } : {}),
      });
    });
  };

  it.each(LAYERS)(
    'draws the %s dark, and light after the Space is left',
    (_n, fixture, selector) => {
      const view = setup();
      space(view.bridge, true);
      expect(usedAppearance(css, document.body, 'light')).toBe('dark');
      const background = layerBackground(view, fixture, selector);
      expect(background('light')).toMatch(/^rgb\(44 44 47/);
      space(view.bridge, false);
      expect(usedAppearance(css, document.body, 'light')).toBe('light');
      expect(document.documentElement.dataset['windowMode']).toBeUndefined();
    },
  );

  it('is dark again when the Space is entered again', () => {
    const { bridge } = setup();
    space(bridge, true);
    space(bridge, false);
    space(bridge, true);
    expect(document.documentElement.dataset['windowMode']).toBe('incognito');
  });

  it('keeps an incognito window dark when a message without a Space arrives', () => {
    const { bridge } = setup('incognito');
    act(() => {
      bridge.emit({ type: 'shell', shell: 3, mode: 'incognito' });
    });
    expect(usedAppearance(css, document.body, 'light')).toBe('dark');
  });
});

describe("Phi's default icon in an overlay row", () => {
  it.each([
    ['incognito', 'all'],
    [undefined, '(prefers-color-scheme: dark)'],
  ] as const)('takes its dark picture (%s window) by %s', (mode, media) => {
    const bridge = new FakeOverlayBridge();
    const { container } = render(<OverlayApp bridge={bridge} />);
    act(() => {
      bridge.emit({ type: 'shell', shell: 3, ...(mode ? { mode } : {}) });
      bridge.emit({
        type: 'open_menu',
        id: 4,
        x: 0,
        y: 0,
        items: [
          {
            id: 'a',
            label: 'A',
            icon: '',
            shortcut: '',
            copy: '',
            enabled: true,
            checked: false,
            separator: false,
            items: [],
            pageUrl: 'chrome://newtab/',
          },
        ],
      });
    });
    expect(container.querySelector('picture source')?.getAttribute('media')).toBe(media);
  });
});

describe("a normal window's overlay", () => {
  it.each(LAYERS)('draws the %s by the system', (_name, fixture, selector) => {
    const background = layerBackground(setup(), fixture, selector);
    expect(background('light')).toMatch(/^rgb\(255 255 255/);
    expect(background('dark')).toMatch(/^rgb\(44 44 47/);
  });
});

describe('the overlay sheets', () => {
  it('take every difference between the looks from light-dark(), never from the media query', () => {
    expect(css.replace(/\/\*[\s\S]*?\*\//g, '')).not.toContain('prefers-color-scheme');
  });
});
