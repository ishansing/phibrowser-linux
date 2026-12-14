// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, screen } from '@testing-library/react';
import { act } from 'react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { FakeBridge } from '../bridge/fake-page-bridge';
import type { PeekLayout, PeekPageMessage } from '../bridge/peek-protocol';
import { installBackdrop } from './backdrop';

// The card at (40, 0) 888 x 700 and the strip right of it, as the client
// tells the backdrop (protocol/README.md "Peek backdrop").
const LAYOUT: PeekLayout = {
  card: { x: 40, y: 0, width: 888, height: 700 },
  strip: { x: 928, y: 0, width: 48, height: 700 },
  size: 'large',
  theme: 'mist',
};

let uninstall: (() => void) | undefined;
afterEach(() => {
  uninstall?.();
  uninstall = undefined;
});

function install(): FakeBridge<PeekLayout, PeekPageMessage> {
  const bridge = new FakeBridge<PeekLayout, PeekPageMessage>();
  act(() => {
    uninstall = installBackdrop(bridge, document);
  });
  return bridge;
}

function deliver(bridge: FakeBridge<PeekLayout, PeekPageMessage>, layout: PeekLayout): void {
  act(() => {
    bridge.deliver(layout);
  });
}

function press(button: number, x: number, y: number): void {
  fireEvent.mouseDown(document.body, { button, clientX: x, clientY: y });
}

/**
 * A press of `which` on `target` with the page's focus event at the given
 * side of it: a mouse event's timeStamp is the time of the press, the focus
 * event's the time it was dispatched (ui/src/app/press-keyboard.ts).
 */
function pressTakingFocus(
  target: Element,
  which: number,
  focus: 'before' | 'after',
  x = 950,
  y = 20,
): void {
  const down = new MouseEvent('mousedown', {
    bubbles: true,
    cancelable: true,
    button: which,
    clientX: x,
    clientY: y,
  });
  Object.defineProperty(down, 'timeStamp', { value: 1000 });
  const focused = new FocusEvent('focus');
  Object.defineProperty(focused, 'timeStamp', { value: focus === 'after' ? 1000 : 999 });
  window.dispatchEvent(focused);
  target.dispatchEvent(down);
}

describe('the Peek backdrop', () => {
  it('listens first, then says it is ready', () => {
    expect(install().log).toEqual(['subscribe', 'ready']);
  });

  // Mac PeekPanelController.swift:1350-1414: the monitor watches the left
  // and the right button; a press on the page pane around the card closes.
  it.each([
    ['left', 0],
    ['right', 2],
  ])('reports one %s press beside the card', (_name, button) => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    press(button, 20, 300);
    expect(bridge.sent).toEqual([{ type: 'peek_outside' }]);
  });

  // Mac :1407-1408: a press on the panel's content passes.
  it('reports nothing for a press on the card', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    press(0, 500, 300);
    press(2, 40, 0);
    press(0, 927, 699);
    expect(bridge.sent).toEqual([]);
  });

  // Mac :1409-1412: the gutter's part that misses a button closes; the strip
  // has no button yet.
  it('reports a press on the strip', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    press(0, 950, 300);
    expect(bridge.sent).toEqual([{ type: 'peek_outside' }]);
  });

  // Mac :1352-1353 watches neither the middle nor any other button.
  it('reports nothing for a middle press', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    press(1, 20, 300);
    expect(bridge.sent).toEqual([]);
  });

  // Linux's choice: before the client said where the card is, the page
  // cannot tell beside from on.
  it('reports nothing before the first layout', () => {
    const bridge = install();
    press(0, 20, 300);
    expect(bridge.sent).toEqual([]);
  });

  it('takes a new layout in place of the old one', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    deliver(bridge, {
      ...LAYOUT,
      card: { x: 100, y: 0, width: 400, height: 700 },
      strip: { x: 500, y: 0, width: 48, height: 700 },
    });
    press(0, 60, 300);
    expect(bridge.sent).toEqual([{ type: 'peek_outside' }]);
    press(0, 150, 300);
    expect(bridge.sent).toHaveLength(1);
  });

  it('stops listening when it is removed', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    act(() => {
      uninstall?.();
    });
    uninstall = undefined;
    press(0, 20, 300);
    expect(bridge.sent).toEqual([]);
    expect(screen.queryAllByRole('button')).toEqual([]);
  });
});

// The system's appearance the page is given (prefers-color-scheme).
function appearance(dark: boolean): void {
  vi.stubGlobal(
    'matchMedia',
    (query: string) =>
      ({
        matches: dark && query === '(prefers-color-scheme: dark)',
        media: query,
        addEventListener: () => undefined,
        removeEventListener: () => undefined,
      }) as unknown as MediaQueryList,
  );
}

afterEach(() => {
  vi.unstubAllGlobals();
});

function rect(element: HTMLElement): [string, string, string, string] {
  const { left, top, width, height } = element.style;
  return [left, top, width, height];
}

function border(element: HTMLElement): [string, string, string] {
  const { borderWidth, borderStyle, borderColor } = element.style;
  return [borderWidth, borderStyle, borderColor];
}

function buttons(): HTMLElement[] {
  return screen.queryAllByRole('button');
}

function button(name: string): HTMLElement {
  return screen.getByRole('button', { name });
}

// Mac PeekPanelController.swift:1054-1123 (buildControls), :314-321 (the
// sizes), :686-711 (restackControlButtons).
describe("the Peek's control strip", () => {
  it('shows nothing before the first layout', () => {
    install();
    expect(buttons()).toEqual([]);
  });

  it('shows Close, Open as Tab and Open as Split View, 32 square, 6 apart, from 6 below the top, centred in 48', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    expect(buttons().map((element) => element.getAttribute('aria-label'))).toEqual([
      'Close',
      'Open as Tab',
      'Open as Split View',
    ]);
    // The strip is at x 928, 48 wide: (48 - 32) / 2 = 8 in.
    expect(rect(button('Close'))).toEqual(['936px', '6px', '32px', '32px']);
    expect(rect(button('Open as Tab'))).toEqual(['936px', '44px', '32px', '32px']);
    // 6 + 2 x (32 + 6).
    expect(rect(button('Open as Split View'))).toEqual(['936px', '82px', '32px', '32px']);
  });

  // Mac :1064-1075: the tooltip is the title.
  it('gives each button its tooltip', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    expect(button('Close').title).toBe('Close');
    expect(button('Open as Tab').title).toBe('Open as Tab');
    expect(button('Open as Split View').title).toBe('Open as Split View');
  });

  it('moves with a new layout', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    deliver(bridge, {
      ...LAYOUT,
      card: { x: 100, y: 20, width: 400, height: 600 },
      strip: { x: 500, y: 20, width: 48, height: 600 },
    });
    expect(rect(button('Close'))).toEqual(['508px', '26px', '32px', '32px']);
    expect(rect(button('Open as Tab'))).toEqual(['508px', '64px', '32px', '32px']);
    expect(rect(button('Open as Split View'))).toEqual(['508px', '102px', '32px', '32px']);
  });

  // Mac :646-653: the buttons' actions; an AppKit button acts on a left
  // press released on it. Mac :1407-1413: a press on a control passes the
  // dismiss monitor.
  it.each([
    ['Close', 'peek_close'],
    ['Open as Tab', 'peek_open_tab'],
    ['Open as Split View', 'peek_open_split'],
  ] as const)('sends one message for a left click on %s and no outside press', (name, type) => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    const target = button(name);
    fireEvent.mouseDown(target, { button: 0, clientX: 950, clientY: 20 });
    fireEvent.mouseUp(target, { button: 0, clientX: 950, clientY: 20 });
    fireEvent.click(target, { button: 0, clientX: 950, clientY: 20 });
    expect(bridge.sent).toEqual([{ type }]);
  });

  // An AppKit button does not take the keyboard from the Peek's page: a
  // press on a chip leaves the focus where it is.
  it.each([
    ['Close', 0],
    ['Open as Tab', 0],
    ['Open as Tab', 2],
    ['Open as Split View', 0],
  ])('keeps the keyboard where it is on a press on %s (button %d)', (name, which) => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    expect(fireEvent.mouseDown(button(name), { button: which })).toBe(false);
  });

  it.each(['Close', 'Open as Tab', 'Open as Split View'])(
    'sends nothing for a right press on %s',
    (name) => {
      const bridge = install();
      deliver(bridge, LAYOUT);
      const target = button(name);
      fireEvent.mouseDown(target, { button: 2, clientX: 950, clientY: 20 });
      fireEvent.mouseUp(target, { button: 2, clientX: 950, clientY: 20 });
      expect(bridge.sent).toEqual([]);
    },
  );

  // Mac :1125-1138 (plain NSButtons) and :1353 (a middle press is not
  // watched): a right or middle press on a chip leaves the first responder
  // in the Peek's page. On Linux the press gives the backdrop page the
  // keyboard first; when it did (the page got it at or after the press), the
  // page asks for the card to have it back.
  it.each([
    ['Close', 2],
    ['Close', 1],
    ['Open as Tab', 2],
    ['Open as Tab', 1],
    ['Open as Split View', 2],
    ['Open as Split View', 1],
  ])(
    'asks for the card to have the keyboard after a press on %s (button %d) took it',
    (name, which) => {
      const bridge = install();
      deliver(bridge, LAYOUT);
      pressTakingFocus(button(name), which, 'after');
      expect(bridge.sent).toEqual([{ type: 'peek_focus_card' }]);
    },
  );

  it('asks for nothing when the page had the keyboard before the press', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    pressTakingFocus(button('Open as Tab'), 2, 'before');
    expect(bridge.sent).toEqual([]);
  });

  it('asks for nothing on a left press on a chip, whose click acts', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    pressTakingFocus(button('Close'), 0, 'after');
    expect(bridge.sent).toEqual([]);
    fireEvent.click(button('Close'), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'peek_close' }]);
  });

  it('still reports only the press for a right press beside the card', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    pressTakingFocus(document.body, 2, 'after', 20, 300);
    expect(bridge.sent).toEqual([{ type: 'peek_outside' }]);
  });

  it('asks for nothing before the first layout', () => {
    const bridge = install();
    pressTakingFocus(document.body, 2, 'after', 950, 20);
    expect(bridge.sent).toEqual([]);
  });

  // Mac :278-297, :1409-1412: the strip below its buttons is page pane.
  it.each([
    ['left', 0],
    ['right', 2],
  ])('reports a %s press on the strip below the buttons', (_name, which) => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    press(which, 950, 120);
    expect(bridge.sent).toEqual([{ type: 'peek_outside' }]);
  });
});

// Mac :258-275 (updateColors), ThemedColors.swift:50
// (contentOverlayBackground #FFFFFF / #212121), :186-191 (themeColorOnHover:
// the theme colour's HSB brightness -5 in light, +5 in dark). The theme
// Mist: theme colour #57AED9 light, #1E7099 dark (ThemedColors.swift:199-312).
describe("the control strip's colours", () => {
  it('draws the glyph in the theme colour on a white chip with no border in light', () => {
    appearance(false);
    const bridge = install();
    deliver(bridge, LAYOUT);
    const close = button('Close');
    expect(close.style.color).toBe('rgb(87, 174, 217)');
    expect(close.style.backgroundColor).toBe('rgb(255, 255, 255)');
    expect(close.style.borderWidth).toBe('0px');
  });

  it('darkens the glyph and mixes 14% of it into the chip while hovered in light', () => {
    appearance(false);
    const bridge = install();
    deliver(bridge, LAYOUT);
    fireEvent.mouseEnter(button('Open as Tab'));
    const open = button('Open as Tab');
    // #57AED9 at HSB brightness 0.851 - 0.05: #52A4CC; 86% white + 14% of it.
    expect(open.style.color).toBe('rgb(82, 164, 204)');
    expect(open.style.backgroundColor).toBe('rgb(231, 242, 248)');
    // The other button is not hovered.
    expect(button('Close').style.color).toBe('rgb(87, 174, 217)');
    fireEvent.mouseLeave(open);
    expect(open.style.color).toBe('rgb(87, 174, 217)');
  });

  it('draws a white glyph with a white border at 0.2 on a near black chip in dark', () => {
    appearance(true);
    const bridge = install();
    deliver(bridge, LAYOUT);
    const close = button('Close');
    expect(close.style.color).toBe('rgb(255, 255, 255)');
    expect(close.style.backgroundColor).toBe('rgb(33, 33, 33)');
    expect(border(close)).toEqual(['1px', 'solid', 'rgba(255, 255, 255, 0.2)']);
  });

  it('raises the border to 0.28 and mixes the lighter theme colour in while hovered in dark', () => {
    appearance(true);
    const bridge = install();
    deliver(bridge, LAYOUT);
    fireEvent.mouseEnter(button('Close'));
    const close = button('Close');
    // #1E7099 at HSB brightness 0.6 + 0.05; 86% #212121 + 14% of it.
    expect(close.style.backgroundColor).toBe('rgb(33, 45, 52)');
    expect(border(close)).toEqual(['1px', 'solid', 'rgba(255, 255, 255, 0.28)']);
    expect(close.style.color).toBe('rgb(255, 255, 255)');
  });

  // Theme.swift:787: a Space with no pinned theme shows Pure (#3AA4D5).
  it('takes the default theme when none is pinned', () => {
    appearance(false);
    const bridge = install();
    deliver(bridge, { ...LAYOUT, theme: '' });
    expect(button('Close').style.color).toBe('rgb(58, 164, 213)');
  });
});

// Mac :65-76 (updateShadow), :47-57 (the rounded card's path), :312 (the
// corner radius 12).
describe("the card's shadow", () => {
  function shadow(): HTMLElement {
    const found = document.querySelector<HTMLElement>('[data-peek-shadow]');
    if (!found) throw new Error('no shadow');
    return found;
  }

  it('lies under the card, rounded by 12, black at 0.44, blur 8, 3 down in light', () => {
    appearance(false);
    const bridge = install();
    deliver(bridge, LAYOUT);
    expect(rect(shadow())).toEqual(['40px', '0px', '888px', '700px']);
    expect(shadow().style.borderRadius).toBe('12px');
    expect(shadow().style.boxShadow).toBe('rgba(0, 0, 0, 0.44) 0px 3px 8px');
  });

  it('is denser in dark', () => {
    appearance(true);
    const bridge = install();
    deliver(bridge, LAYOUT);
    expect(shadow().style.boxShadow).toBe('rgba(0, 0, 0, 0.6) 0px 3px 8px');
  });

  it('follows the card', () => {
    const bridge = install();
    deliver(bridge, LAYOUT);
    deliver(bridge, { ...LAYOUT, card: { x: 100, y: 20, width: 400, height: 600 } });
    expect(rect(shadow())).toEqual(['100px', '20px', '400px', '600px']);
  });

  it('is not there before the first layout', () => {
    install();
    expect(document.querySelector('[data-peek-shadow]')).toBeNull();
  });
});
