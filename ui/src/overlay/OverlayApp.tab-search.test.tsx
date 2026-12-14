// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search in the overlay page: what the page tells the
// client (protocol/README.md, "Overlay", kind "tab_search").
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenTabSearchMessage } from '../bridge';
import { OverlayApp } from './OverlayApp';

const SEARCH: OpenTabSearchMessage = {
  type: 'open_tab_search',
  id: 25,
  hint: 'Ctrl+Shift+A',
  json: JSON.stringify([
    {
      kind: 'open',
      lastActiveText: '',
      tabId: 12,
      windowId: 3,
      index: 0,
      title: 'Docs',
      url: 'http://127.0.0.1/d',
      active: false,
      hostWindow: true,
      closable: true,
    },
    { kind: 'closed', sessionId: 7, title: 'Gone', url: '', lastActiveText: '' },
  ]),
};

// jsdom does not scroll; the selected row's reveal is watched through this.
const scrollIntoView = vi.fn();
beforeEach(() => {
  Element.prototype.scrollIntoView = scrollIntoView;
});
afterEach(() => {
  scrollIntoView.mockClear();
  delete (Element.prototype as Partial<Element>).scrollIntoView;
});

function setup() {
  const bridge = new FakeOverlayBridge();
  render(<OverlayApp bridge={bridge} />);
  act(() => {
    bridge.emit(SEARCH);
  });
  const dialog = () => screen.queryByRole('dialog', { name: 'Search Tabs' });
  return { bridge, dialog };
}

describe('OverlayApp tab search', () => {
  it('reports the panel box as the pill and card do', () => {
    const { bridge, dialog } = setup();
    expect(dialog()).not.toBeNull();
    const boxes = bridge.sent.filter((m) => m.type === 'pill_box');
    expect(boxes.at(-1)).toMatchObject({ type: 'pill_box', id: 25, width: 680 });
  });

  it('sends a row press as a choice of the tab id and stays until the client closes it', () => {
    const { bridge, dialog } = setup();
    fireEvent.click(within(dialog()!).getAllByRole('option')[0]!);
    expect(bridge.sent.filter((m) => m.type === 'choose')).toEqual([
      { type: 'choose', id: 25, item: '12' },
    ]);
    expect(dialog()).not.toBeNull();
    act(() => {
      bridge.emit({ type: 'close', id: 25 });
    });
    expect(dialog()).toBeNull();
  });

  it('sends a close button press as tab_search_close and drops the row when told', () => {
    const { bridge, dialog } = setup();
    const row = within(dialog()!).getAllByRole('option')[0]!;
    fireEvent.click(within(row).getByRole('button', { name: 'Close Tab' }));
    expect(bridge.sent.filter((m) => m.type === 'tab_search_close')).toEqual([
      { type: 'tab_search_close', id: 25, item: '12' },
    ]);
    expect(bridge.sent.filter((m) => m.type === 'choose')).toEqual([]);
    expect(within(dialog()!).getAllByRole('option')).toHaveLength(2);
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '12' });
    });
    expect(within(dialog()!).getAllByRole('option')).toHaveLength(1);
    expect(dialog()).not.toBeNull();
  });

  it('sends a closed row as a choice of its session id', () => {
    const { bridge, dialog } = setup();
    fireEvent.click(within(dialog()!).getAllByRole('option')[1]!);
    expect(bridge.sent.filter((m) => m.type === 'choose')).toEqual([
      { type: 'choose', id: 25, item: 'closed:7' },
    ]);
  });

  it('closes on Escape and says so', () => {
    const { bridge, dialog } = setup();
    fireEvent.keyDown(within(dialog()!).getByRole('combobox'), { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(bridge.sent.at(-1)).toEqual({ type: 'dismiss', id: 25, reason: 'escape' });
  });
});
