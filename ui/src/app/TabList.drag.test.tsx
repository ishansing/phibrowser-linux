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
 * The list of `tabs` (and the rest of the slice, and of the state), each
 * row's box at a pitch of 36 from the top in the order the rows are drawn
 * (the New Tab row after them unless `state` puts it at the top), the list
 * and its scroll box 0 to 400.
 */
function setup(
  tabs: readonly Tab[] = FOUR,
  slice: Partial<NonNullable<ShellState['tabs']>> = {},
  state: Partial<ShellState> = {},
) {
  const utils = makeClient();
  const { container } = render(<TabList client={utils.client} />);
  utils.emit({ tabs: { items: tabs, ...slice }, ...state });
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

function drag(
  type: 'dragEnter' | 'dragOver' | 'drop' | 'dragLeave',
  target: Element,
  y: number,
  data: Transfer,
) {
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

  // The update that brings the pointer onto another element is a dragenter
  // alone; refused, a release soon after it is no drop.
  it('a release right after the pointer enters another row still drops', () => {
    const { row, line, bridge } = setup();
    const { data } = start(row(2));
    expect(drag('dragEnter', row(3), 100, data)).toBe(false);
    expect(data.dropEffect).toBe('move');
    expect(line()?.style.top).toBe('107px');
    bridge.sent.length = 0;
    drag('drop', row(3), 100, data);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 2, before: 4 }]);
  });

  it('refuses to enter a row where nothing can land, and takes the line away', () => {
    const { row, line, bridge } = setup();
    const { data } = start(row(2));
    drag('dragEnter', row(3), 100, data);
    expect(line()).not.toBeNull();
    expect(drag('dragEnter', row(2), 40, data)).toBe(true);
    expect(line()).toBeNull();
    bridge.sent.length = 0;
    drag('drop', row(2), 40, data);
    expect(bridge.sent).toEqual([]);
  });

  it("refuses the entry of a drag that is not the list's own", () => {
    const { row, line } = setup();
    // No own drag in progress, then one without the marker.
    const marked = Object.assign(new Transfer(), { types: [TAB_DRAG_TYPE] });
    expect(drag('dragEnter', row(3), 100, marked)).toBe(true);
    start(row(2));
    const files = Object.assign(new Transfer(), { types: ['Files'] });
    expect(drag('dragEnter', row(3), 100, files)).toBe(true);
    expect(line()).toBeNull();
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

describe('a pinned cell dragged over the tab list', () => {
  it('is not accepted', () => {
    const { row, line, bridge } = setup();
    // Its type alone refuses it, also when a row's drag has not ended.
    start(row(1));
    bridge.sent.length = 0;
    const pin = Object.assign(new Transfer(), { types: ['application/x-phi-pin'] });
    expect(drag('dragOver', row(3), 100, pin)).toBe(true);
    expect(drag('drop', row(3), 100, pin)).toBe(true);
    expect(line()).toBeNull();
    expect(bridge.sent).toEqual([]);
  });
});

/*
 * The edges of the list: beside a group, a split row and the New Tab row
 * (Mac SidebarGroupDropResolver.swift:263-281, SidebarTabListViewController
 * .swift:3496-3544, :55-70 with :1874-1880), and the New Tab row taken out of
 * its stuck place while a tab is dragged over the list (:6163-6176 calling
 * :5155-5166).
 */
describe('dropping a tab at the edges of the list', () => {
  const GROUPED = [makeTab(1), makeTab(2, { group: 'g' }), makeTab(3, { group: 'g' }), makeTab(4)];

  it.each([false, true])(
    'goes before a group from the upper half of its header (collapsed: %s)',
    (collapsed) => {
      const { list, row, line, bridge } = setup(GROUPED, {
        groups: [{ id: 'g', title: '', color: 'blue', collapsed }],
      });
      const header = list.querySelector('.tab-group-header')!;
      // The header is the second box, 36 to 72.
      const { data } = start(row(4));
      expect(drag('dragOver', header, 40, data)).toBe(false);
      expect(line()?.style.top).toBe('35px');
      bridge.sent.length = 0;
      drag('drop', header, 40, data);
      // Before the group's first tab: the client keeps the tab out of the group.
      expect(bridge.sent).toEqual([{ type: 'tab_move', id: 4, before: 2 }]);
    },
  );

  it("takes no drop on a group header's lower half or on a member", () => {
    const { list, row, line } = setup(GROUPED, {
      groups: [{ id: 'g', title: '', color: 'blue', collapsed: false }],
    });
    const { data } = start(row(4));
    expect(drag('dragOver', list.querySelector('.tab-group-header')!, 60, data)).toBe(true);
    expect(drag('dragOver', row(2), 75, data)).toBe(true);
    expect(line()).toBeNull();
  });

  const SPLIT = { splits: [{ id: 's', layout: 'vertical' as const, tabs: [2, 3] }] };

  it('goes before a split row from its upper half, after it from its lower half', () => {
    const tabs = [makeTab(1), makeTab(2, { split: 's' }), makeTab(3, { split: 's' }), makeTab(4)];
    const { list, row, line, bridge } = setup(tabs, SPLIT);
    const split = list.querySelector('.split-row')!;
    // The split row is the second box, 36 to 72; the tab after it is 4.
    let { data } = start(row(1));
    expect(drag('dragOver', split, 66, data)).toBe(false);
    expect(line()?.style.top).toBe('71px');
    bridge.sent.length = 0;
    drag('drop', split, 66, data);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 1, before: 4 }]);
    ({ data } = start(row(4)));
    expect(drag('dragOver', split, 40, data)).toBe(false);
    expect(line()?.style.top).toBe('35px');
    bridge.sent.length = 0;
    drag('drop', split, 40, data);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 4, before: 2 }]);
  });

  it('goes to the end from the lower half of a split row that is last', () => {
    const tabs = [makeTab(1), makeTab(4), makeTab(2, { split: 's' }), makeTab(3, { split: 's' })];
    const { list, row, line, bridge } = setup(tabs, SPLIT);
    const split = list.querySelector('.split-row')!;
    // The split row is the third box, 72 to 108.
    const { data } = start(row(1));
    expect(drag('dragOver', split, 102, data)).toBe(false);
    expect(line()?.style.top).toBe('107px');
    bridge.sent.length = 0;
    drag('drop', split, 102, data);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 1, before: 0 }]);
  });

  it.each([
    // The New Tab row after the four rows (144 to 180): the last slot.
    ['bottom', false, 150, '143px', 0],
    // The New Tab row before them (0 to 36): the first slot.
    ['top', true, 10, '35px', 1],
  ])('takes the New Tab row at the %s as the slot next to it', (_edge, atTop, y, top, before) => {
    const { list, row, line, bridge } = setup(FOUR, {}, { new_tabs_at_top: atTop });
    const newTab = list.querySelector('.new-tab-row')!;
    const { data } = start(row(3));
    expect(drag('dragOver', newTab, y, data)).toBe(false);
    expect(line()?.style.top).toBe(top);
    bridge.sent.length = 0;
    drag('drop', newTab, y, data);
    expect(bridge.sent).toEqual([{ type: 'tab_move', id: 3, before }]);
  });

  it('takes the New Tab row out of its stuck place only while a tab is dragged over the list', () => {
    const { list, row } = setup();
    const over = () => list.getAttribute('data-drag-over');
    // A drag that is no tab's changes nothing.
    drag('dragOver', row(3), 100, Object.assign(new Transfer(), { types: ['Files'] }));
    expect(over()).toBeNull();
    let { data } = start(row(2));
    expect(over()).toBeNull();
    // Over the list, also where nothing can land.
    drag('dragOver', row(2), 40, data);
    expect(over()).toBe('true');
    // dragleave between the list's children: still over it.
    drag('dragLeave', row(2), 30, data);
    expect(over()).toBe('true');
    // Out of the list's scroll box: stuck again until the drag comes back.
    drag('dragLeave', list, 450, data);
    expect(over()).toBeNull();
    drag('dragOver', row(3), 100, data);
    expect(over()).toBe('true');
    drag('drop', row(3), 100, data);
    expect(over()).toBeNull();
    // A drag that ends (Escape, a release elsewhere) puts it back too.
    ({ data } = start(row(2)));
    drag('dragOver', row(3), 100, data);
    expect(over()).toBe('true');
    fireEvent.dragEnd(row(2), { dataTransfer: data });
    expect(over()).toBeNull();
  });
});
