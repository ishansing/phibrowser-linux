// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/*
 * Dragging a tab row in the list (HTML5 drag and drop). jsdom has no
 * DataTransfer and no DragEvent: the events carry a plain object, the
 * pointer's y is set on the event and every box is stubbed. Where a drop
 * lands is tab-drag.test.ts; this is the list's handling of the events.
 */

import { createEvent, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import type { ShellState, Tab } from '../bridge';
import { TAB_DRAG_TYPE } from './tab-drag';
import { TabList } from './TabList';
import { makeClient, makeTab } from './test-helpers';

/** A DataTransfer as far as the page uses one. */
class Transfer {
  types: string[] = [];
  values = new Map<string, string>();
  effectAllowed = 'uninitialized';
  dropEffect = 'none';
  setData(type: string, value: string) {
    if (!this.types.includes(type)) this.types.push(type);
    this.values.set(type, value);
  }
}

function box(element: Element, top: number, height = 36) {
  vi.spyOn(element, 'getBoundingClientRect').mockReturnValue({
    x: 0,
    y: top,
    top,
    bottom: top + height,
    left: 0,
    right: 240,
    width: 240,
    height,
    toJSON: () => ({}),
  });
}

const FOUR = [makeTab(1, { active: true }), makeTab(2), makeTab(3), makeTab(4)];

/**
 * The list of `tabs` (and the rest of the slice), each row's box at a pitch
 * of 36 from the top, the New Tab row after them, the list and its scroll box
 * 0 to 400.
 */
function setup(tabs: readonly Tab[] = FOUR, slice: Partial<NonNullable<ShellState['tabs']>> = {}) {
  const utils = makeClient();
  const { container } = render(<TabList client={utils.client} />);
  utils.emit({ tabs: { items: tabs, ...slice } });
  const list = container.querySelector('.tab-list')!;
  const layout = () => {
    box(container, 0, 400);
    box(list, 0, 400);
    let top = 0;
    for (const row of list.querySelectorAll(
      '.tab-rows .tab-row, .tab-rows .split-row, .tab-group-header, .new-tab-row',
    )) {
      box(row, top);
      top += 36;
    }
  };
  layout();
  const row = (id: number) => screen.getByRole('tab', { name: `Tab ${String(id)}` });
  const line = () => list.querySelector<HTMLElement>('.tab-drop-line');
  return { ...utils, list, row, line, layout };
}

function drag(type: 'dragOver' | 'drop' | 'dragLeave', target: Element, y: number, data: Transfer) {
  const event = createEvent[type](target, { dataTransfer: data });
  Object.defineProperty(event, 'clientY', { value: y });
  Object.defineProperty(event, 'clientX', { value: 100 });
  return fireEvent(target, event);
}

/** A left press on `target` and the drag that follows it from `row`. */
function start(row: Element, target: Element = row) {
  fireEvent.mouseDown(target, { button: 0 });
  const data = new Transfer();
  const started = fireEvent.dragStart(row, { dataTransfer: data });
  return { data, started };
}

afterEach(() => {
  vi.restoreAllMocks();
  vi.useRealTimers();
});

describe('dragging a tab row', () => {
  it('lets only ungrouped tabs in no split be dragged, never their favicon image', () => {
    const tabs = [
      makeTab(1, { favicon: 3 }),
      makeTab(2, { group: 'g' }),
      makeTab(3, { split: 's' }),
      makeTab(4, { split: 's' }),
      // A split the page cannot draw as one row: its pane is a row of its own.
      makeTab(5, { split: 'lone' }),
    ];
    setup(tabs, {
      groups: [{ id: 'g', title: '', color: 'blue', collapsed: false }],
      splits: [
        { id: 's', layout: 'vertical', tabs: [3, 4] },
        { id: 'lone', layout: 'vertical', tabs: [5, 6] },
      ],
    });
    const rows = screen.getAllByRole('tab');
    // The tab row, the group's row, the split row, the lone pane's row.
    expect(rows.map((r) => r.getAttribute('draggable') === 'true')).toEqual([
      true,
      false,
      false,
      false,
    ]);
    const favicon = rows[0]!.querySelector('img')!;
    expect(favicon.getAttribute('draggable')).toBe('false');
  });

  it('carries only its own empty marker and allows a move', () => {
    const { row } = setup();
    const { data, started } = start(row(2));
    expect(started).toBe(true);
    expect(data.types).toEqual([TAB_DRAG_TYPE]);
    expect(data.values.get(TAB_DRAG_TYPE)).toBe('');
    expect(data.effectAllowed).toBe('move');
  });

  it('is cancelled when the press was on the close or the mute button', () => {
    const { row, line, list } = setup([makeTab(1), makeTab(2, { audible: true }), makeTab(3)]);
    for (const name of ['Close tab', 'Mute tab']) {
      const button = row(2).querySelector(`[aria-label="${name}"]`)!;
      const { data, started } = start(row(2), button);
      expect(started).toBe(false);
      expect(data.types).toEqual([]);
      expect(
        drag('dragOver', list, 100, Object.assign(new Transfer(), { types: [TAB_DRAG_TYPE] })),
      ).toBe(true);
      expect(line()).toBeNull();
    }
  });

  it('starts from a press on the favicon or the title', () => {
    const { row } = setup([makeTab(1), makeTab(2, { favicon: 1 }), makeTab(3)]);
    for (const part of ['img', '.tab-title-text']) {
      const { started, data } = start(row(2), row(2).querySelector(part)!);
      expect(started).toBe(true);
      expect(data.types).toEqual([TAB_DRAG_TYPE]);
    }
  });

  it('accepts a slot with a move and shows the line between the rows', () => {
    const { row, line } = setup();
    const { data } = start(row(2));
    // The lower half of the third row: before the fourth.
    expect(drag('dragOver', row(3), 100, data)).toBe(false);
    expect(data.dropEffect).toBe('move');
    // The edge between rows 3 and 4 (y 108), less half the line's height.
    expect(line()?.style.top).toBe('107px');
  });

  it("refuses the dragged tab's own slot: no line, not accepted", () => {
    const { row, line } = setup();
    const { data } = start(row(2));
    expect(drag('dragOver', row(3), 100, data)).toBe(false);
    expect(drag('dragOver', row(3), 74, data)).toBe(true);
    expect(line()).toBeNull();
  });

  it('never takes a drag without the marker', () => {
    const { row, line, list } = setup();
    const files = Object.assign(new Transfer(), { types: ['Files'] });
    expect(drag('dragOver', row(3), 100, files)).toBe(true);
    // Not even while one of its own rows is dragged.
    start(row(2));
    expect(drag('dragOver', list, 100, files)).toBe(true);
    expect(line()).toBeNull();
  });

  it('takes the blank area below the list as the end', () => {
    const { row, line, list, bridge } = setup();
    const { data } = start(row(1));
    expect(drag('dragOver', list, 300, data)).toBe(false);
    // Below the fourth row (the New Tab row is the fifth box, 144 to 180).
    expect(line()?.style.top).toBe('143px');
    expect(drag('drop', list, 300, data)).toBe(false);
    expect(bridge.sent).toContainEqual({ type: 'tab_move', id: 1, before: 0 });
  });

  it('keeps the line while the pointer moves between rows and drops it outside the list', () => {
    const { row, line, list } = setup();
    const { data } = start(row(4));
    drag('dragOver', row(1), 10, data);
    expect(line()).not.toBeNull();
    // dragleave fires between a list's children: still inside.
    drag('dragLeave', row(1), 30, data);
    expect(line()).not.toBeNull();
    // Out of the list's scroll box; a drag that leaves the page leaves at 0, 0.
    drag('dragLeave', list, 450, data);
    expect(line()).toBeNull();
  });

  it('sends one move for the slot the last dragover showed', () => {
    const { row, bridge } = setup();
    const { data } = start(row(2));
    drag('dragOver', row(1), 10, data);
    drag('dragOver', row(3), 100, data);
    bridge.sent.length = 0;
    expect(drag('drop', row(3), 100, data)).toBe(false);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 2, before: 4 }]);
  });

  it('drops the line on the drop and on the end of the drag', () => {
    const { row, line } = setup();
    let { data } = start(row(2));
    drag('dragOver', row(3), 100, data);
    drag('drop', row(3), 100, data);
    expect(line()).toBeNull();
    ({ data } = start(row(2)));
    drag('dragOver', row(3), 100, data);
    fireEvent.dragEnd(row(2), { dataTransfer: data });
    expect(line()).toBeNull();
  });

  it('sends nothing for a drop where nothing can land', () => {
    const { row, bridge } = setup();
    const { data } = start(row(2));
    drag('dragOver', row(3), 100, data);
    drag('dragOver', row(2), 40, data);
    bridge.sent.length = 0;
    drag('drop', row(2), 40, data);
    expect(bridge.sent).toEqual([]);
  });

  it('sends nothing when a web page took the drop', () => {
    const { row, bridge } = setup();
    const { data } = start(row(2));
    drag('dragOver', row(3), 100, data);
    bridge.sent.length = 0;
    // The drag went on over the web content, whose page accepted it.
    data.dropEffect = 'move';
    fireEvent.dragEnd(row(2), { dataTransfer: data });
    expect(bridge.sent).toEqual([]);
  });

  it('leaves the order of its rows to the client', () => {
    const { row, emit } = setup();
    const { data } = start(row(1));
    drag('dragOver', row(3), 100, data);
    drag('drop', row(3), 100, data);
    const labels = () => screen.getAllByRole('tab').map((r) => r.getAttribute('aria-label'));
    expect(labels()).toEqual(['Tab 1', 'Tab 2', 'Tab 3', 'Tab 4']);
    emit({ tabs: { items: [FOUR[1]!, FOUR[2]!, FOUR[0]!, FOUR[3]!] } });
    expect(labels()).toEqual(['Tab 2', 'Tab 3', 'Tab 1', 'Tab 4']);
  });

  it('ends a drag whose tab left the list', () => {
    const { row, line, list, emit, bridge, layout } = setup();
    const { data } = start(row(2));
    drag('dragOver', row(3), 100, data);
    expect(line()).not.toBeNull();
    emit({ tabs: { items: [FOUR[0]!, FOUR[2]!, FOUR[3]!] } });
    layout();
    expect(line()).toBeNull();
    bridge.sent.length = 0;
    expect(drag('dragOver', list, 100, data)).toBe(true);
    drag('drop', list, 100, data);
    expect(bridge.sent).toEqual([]);
  });

  it('runs no timer and asks for no animation frame', () => {
    vi.useFakeTimers();
    const frame = vi.spyOn(window, 'requestAnimationFrame');
    const { row, list } = setup();
    const { data } = start(row(1));
    drag('dragOver', row(2), 50, data);
    drag('dragOver', row(3), 100, data);
    drag('dragLeave', row(2), 50, data);
    drag('drop', list, 100, data);
    fireEvent.dragEnd(row(1), { dataTransfer: data });
    expect(vi.getTimerCount()).toBe(0);
    expect(frame).not.toHaveBeenCalled();
  });
});
