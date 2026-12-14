// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { ClientStore } from '../bridge';
import { usePanelPressKeyboard } from './panel-keyboard';
import { makeClient } from './test-helpers';

// Linux-differs: with the address panel open, a
// press that takes no keyboard (a blank part of the sidebar, the corner
// island) closes the panel and leaves the keyboard in the web page, as
// Escape does (Mac hides both ways through hideOmniBox,
// OmniBoxContainerViewController.swift:190-213, :353-365); a press on
// something that takes the keyboard leaves it there.

function Probe({ client }: { readonly client: ClientStore }) {
  usePanelPressKeyboard(client);
  return (
    <div>
      <p data-testid="blank">text</p>
      <input data-testid="field" />
      <button type="button" data-testid="button">
        b
      </button>
    </div>
  );
}

function setup() {
  const utils = makeClient();
  const view = render(<Probe client={utils.client} />);
  const panel = (open: boolean) => {
    act(() => {
      utils.bridge.emit({ type: 'address_panel_state', open });
    });
  };
  const closedByPress = () => {
    act(() => {
      utils.bridge.emit({ type: 'address_panel_closed_by_press' });
    });
  };
  const focusSent = () => utils.bridge.sent.filter((m) => m.type === 'focus_content').length;
  return { ...utils, view, panel, closedByPress, focusSent };
}

/** A pointerdown of `pointerType` (jsdom has no PointerEvent). */
function pointerDown(target: Element, pointerType: string) {
  const down = new MouseEvent('pointerdown', { bubbles: true, button: 0 });
  Object.defineProperty(down, 'pointerType', { value: pointerType });
  target.dispatchEvent(down);
}

/** A real left mouse press on `target`; `focuses` is what its default action focuses. */
function press(target: Element, focuses?: HTMLElement) {
  pointerDown(target, 'mouse');
  target.dispatchEvent(new MouseEvent('mousedown', { bubbles: true, button: 0 }));
  if (focuses) focuses.focus();
  else (document.activeElement as HTMLElement | null)?.blur();
}

describe('a press with the address panel open', () => {
  beforeEach(() => {
    vi.useFakeTimers();
  });
  afterEach(() => {
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  it('on a part of the page that takes no keyboard gives it to the web page', () => {
    const { view, panel, focusSent } = setup();
    panel(true);
    press(view.getByTestId('blank'));
    expect(focusSent()).toBe(0); // after the press's own default action
    vi.runAllTimers();
    expect(focusSent()).toBe(1);
  });

  it('on a field leaves the keyboard in it', () => {
    const { view, panel, focusSent } = setup();
    panel(true);
    const field = view.getByTestId('field');
    press(field, field);
    vi.runAllTimers();
    expect(focusSent()).toBe(0);
  });

  it('on a button (the address bar, one that opens a menu) leaves it as before', () => {
    const { view, panel, focusSent } = setup();
    panel(true);
    const button = view.getByTestId('button');
    press(button, button);
    vi.runAllTimers();
    expect(focusSent()).toBe(0);
  });

  // Rule 43: a touch tap is not reported, so it closes no panel; the panel's
  // field keeps the keyboard.
  it('by touch does nothing (it does not close the panel)', () => {
    const { view, panel, focusSent } = setup();
    panel(true);
    pointerDown(view.getByTestId('blank'), 'touch');
    pointerDown(view.getByTestId('blank'), 'pen');
    vi.runAllTimers();
    expect(focusSent()).toBe(0);
  });

  it('with no panel open does nothing', () => {
    const { view, panel, focusSent } = setup();
    press(view.getByTestId('blank'));
    panel(true);
    panel(false);
    press(view.getByTestId('blank'));
    vi.runAllTimers();
    expect(focusSent()).toBe(0);
  });
});

describe('a press in the page area closed the panel', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('gives the keyboard to the web page when the hide gave it to this page', () => {
    const { panel, closedByPress, focusSent } = setup();
    panel(true);
    panel(false);
    vi.spyOn(document, 'hasFocus').mockReturnValue(true);
    closedByPress();
    expect(focusSent()).toBe(1);
  });

  it('does nothing when the web page took the keyboard', () => {
    const { panel, closedByPress, focusSent } = setup();
    panel(true);
    panel(false);
    vi.spyOn(document, 'hasFocus').mockReturnValue(false);
    closedByPress();
    expect(focusSent()).toBe(0);
  });

  it('does nothing when this page was pressed since the close', () => {
    const { view, panel, closedByPress, focusSent } = setup();
    panel(true);
    panel(false);
    const field = view.getByTestId('field');
    press(field, field);
    vi.spyOn(document, 'hasFocus').mockReturnValue(true);
    closedByPress();
    expect(focusSent()).toBe(0);
  });
});
