// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { BookmarkRowState, BookmarksState } from '../bridge';
import { BookmarkSection, RenameField } from './BookmarkSection';
import { vi } from 'vitest';
import { makeClient, pressAt, shellFocusedAt } from './test-helpers';

function row(guid: string, over: Partial<BookmarkRowState> = {}): BookmarkRowState {
  return {
    guid,
    title: `Title ${guid}`,
    url: `https://${guid}.example/`,
    folder: false,
    level: 1,
    expanded: false,
    tab: 0,
    active: false,
    unloaded: false,
    audible: false,
    muted: false,
    favicon: 0,
    stored: 0,
    ...over,
  };
}

function section(
  items: readonly BookmarkRowState[],
  over: Partial<BookmarksState> = {},
): BookmarksState {
  return { shown: true, title: 'Work', expanded: true, items, ...over };
}

function setup(state: BookmarksState = section([row('a'), row('b', { tab: 7, favicon: 3 })])) {
  const utils = makeClient();
  render(<BookmarkSection client={utils.client} />);
  utils.emit({ bookmarks: state });
  const rowOf = (name: string) => screen.getByRole('treeitem', { name });
  return { ...utils, rowOf };
}

describe('bookmark section', () => {
  it('shows the Phi default icon for an internal page without a favicon', () => {
    setup(section([row('n', { url: 'chrome://newtab/' }), row('v', { url: 'chrome://version/' })]));
    const [n, v] = screen.getAllByRole('treeitem');
    expect(n!.querySelector('picture.phi-default-icon')).not.toBeNull();
    expect(v!.querySelector('picture.phi-default-icon')).toBeNull();
  });

  it('shows nothing at all while the Space has no bookmark', () => {
    const { client } = makeClient();
    const view = render(<BookmarkSection client={client} />);
    expect(view.container.querySelector('.bookmarks')).toBeNull();
  });

  it('shows nothing for a section the client says is not shown', () => {
    setup(section([], { shown: false }));
    expect(document.querySelector('.bookmarks')).toBeNull();
  });

  it('has a header row with the Space name, then the rows', () => {
    setup();
    const header = screen.getByRole('button', { name: 'Work' });
    expect(header.getAttribute('aria-expanded')).toBe('true');
    expect(header.textContent).toContain('Work');
    expect(screen.getAllByRole('treeitem').map((el) => el.getAttribute('aria-label'))).toEqual([
      'Title a',
      'Title b',
    ]);
  });

  it('has no plus and no menu button on the header', () => {
    setup();
    const header = screen.getByRole('button', { name: 'Work' });
    expect(within(header).queryByRole('button')).toBeNull();
  });

  it('lists no row while the header is folded', () => {
    setup(section([row('a')], { expanded: false }));
    expect(screen.getByRole('button', { name: 'Work' }).getAttribute('aria-expanded')).toBe(
      'false',
    );
    expect(screen.queryAllByRole('treeitem')).toEqual([]);
  });

  it('presses the header on mouse down with the primary button only', () => {
    const { bridge } = setup();
    const header = screen.getByRole('button', { name: 'Work' });
    fireEvent.mouseDown(header, { button: 1 });
    fireEvent.mouseDown(header, { button: 2 });
    expect(bridge.sent).toEqual([]);
    fireEvent.mouseDown(header, { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'bm_root_toggle' }]);
  });

  it('indents each level by 10 (Mac SideBarOutlineView.swift:232)', () => {
    setup(
      section([
        row('f', { folder: true, expanded: true }),
        row('a', { level: 2 }),
        row('g', { level: 3 }),
      ]),
    );
    const indents = screen
      .getAllByRole('treeitem')
      .map((el) => el.style.getPropertyValue('--bm-level'));
    expect(indents).toEqual(['1', '2', '3']);
  });

  it('sends bm_click on mouse down of the primary button, not on release', () => {
    const { bridge, rowOf } = setup();
    fireEvent.mouseDown(rowOf('Title a'), { button: 2 });
    expect(bridge.sent).toEqual([]);
    fireEvent.mouseDown(rowOf('Title a'), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'bm_click', guid: 'a' }]);
    fireEvent.mouseUp(rowOf('Title a'), { button: 0 });
    fireEvent.click(rowOf('Title a'));
    expect(bridge.sent).toHaveLength(1);
  });

  it('does nothing for the middle button', () => {
    const { bridge, rowOf } = setup();
    fireEvent.mouseDown(rowOf('Title a'), { button: 1 });
    expect(bridge.sent).toEqual([]);
  });

  // Mac: bookmark rows are rows of the same outline as the tab rows
  // (SideBarOutlineView.swift:445-450, :599-613): the first responder is not
  // touched.
  it('gives the keyboard back to the web page when a right or middle press took it', () => {
    const { bridge, rowOf } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(rowOf('Title a'), 2, 1000);
    });
    shellFocusedAt(2000.5);
    act(() => {
      pressAt(rowOf('Title b'), 1, 2000);
    });
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'bm_menu', guid: 'a', x: 10, y: 20 },
      { type: 'focus_content' },
    ]);
  });

  it('does the same for a right press on the close button of an open row', () => {
    const { bridge, rowOf } = setup();
    shellFocusedAt(1500.5);
    act(() => {
      pressAt(within(rowOf('Title b')).getByRole('button', { name: 'Close tab' }), 2, 1500);
    });
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'bm_menu', guid: 'b', x: 10, y: 20 },
    ]);
  });

  it('leaves the keyboard on the shell page when the page had it before the press', () => {
    const { bridge, rowOf } = setup();
    shellFocusedAt(2500);
    act(() => {
      pressAt(rowOf('Title a'), 2, 3000);
      pressAt(rowOf('Title b'), 1, 3001);
    });
    expect(bridge.sent).toEqual([{ type: 'bm_menu', guid: 'a', x: 10, y: 20 }]);
  });

  it('sends bm_menu with the pointer position for a right click', () => {
    const { bridge, rowOf } = setup();
    fireEvent.contextMenu(rowOf('Title a'), { clientX: 41, clientY: 99 });
    expect(bridge.sent).toEqual([{ type: 'bm_menu', guid: 'a', x: 41, y: 99 }]);
  });

  it('shows the saved title, not the page, and marks open rows and the active one', () => {
    setup(
      section([
        row('a', { title: 'Saved' }),
        row('b', { tab: 7, favicon: 3, active: true }),
        row('c', { tab: 8 }),
      ]),
    );
    const [a, b, c] = screen.getAllByRole('treeitem');
    expect(a!.textContent).toContain('Saved');
    expect(a!.hasAttribute('data-open')).toBe(false);
    expect(b!.hasAttribute('data-open')).toBe(true);
    expect(b!.getAttribute('aria-selected')).toBe('true');
    expect(c!.getAttribute('aria-selected')).toBe('false');
  });

  it('does not dim a bookmark that is not open and shows no open dot', () => {
    setup();
    const closed = screen.getByRole('treeitem', { name: 'Title a' });
    expect(closed.querySelector('.bm-dot')).toBeNull();
    expect(closed.hasAttribute('data-unloaded')).toBe(false);
  });

  it('marks an unloaded open bookmark with the dashed ring', () => {
    setup(section([row('a', { tab: 4, favicon: 1, unloaded: true })]));
    const el = screen.getByRole('treeitem');
    expect(el.hasAttribute('data-unloaded')).toBe(true);
    expect(el.querySelector('.tab-unloaded-ring')).not.toBeNull();
  });

  // Settings Advanced: "Double-click to close tabs" leaves bookmarks alone
  // (Mac AdvancedSettingsView.swift:109-111 description).
  it('sends nothing on a double click on a row', () => {
    const { bridge, rowOf } = setup();
    fireEvent.doubleClick(rowOf('Title b'));
    expect(bridge.sent).toEqual([]);
  });

  it('has a close button only on an open row, sending tab_close and no press', () => {
    const { bridge, rowOf } = setup();
    expect(within(rowOf('Title a')).queryByRole('button', { name: 'Close tab' })).toBeNull();
    const close = within(rowOf('Title b')).getByRole('button', { name: 'Close tab' });
    fireEvent.mouseDown(close);
    fireEvent.click(close);
    expect(bridge.sent).toEqual([{ type: 'tab_close', id: 7 }]);
  });

  it('has a mute button only while the tab is audible or muted', () => {
    const { bridge } = setup(
      section([
        row('a', { tab: 1 }),
        row('b', { tab: 2, audible: true }),
        row('c', { tab: 3, muted: true }),
      ]),
    );
    expect(screen.getAllByRole('button', { name: /mute tab/i })).toHaveLength(2);
    fireEvent.click(screen.getByRole('button', { name: 'Mute tab' }));
    fireEvent.click(screen.getByRole('button', { name: 'Unmute tab' }));
    expect(bridge.sent).toEqual([
      { type: 'tab_set_muted', id: 2, muted: true },
      { type: 'tab_set_muted', id: 3, muted: false },
    ]);
  });

  it('shows the open page favicon, else the stored icon, else the globe (Mac BookmarkCellView.swift:776)', () => {
    setup(
      section([
        row('a', { tab: 7, favicon: 3 }),
        row('b', { stored: 9 }),
        row('c'),
        row('d', { tab: 5, favicon: 0, stored: 4 }),
        row('e', { tab: 6, favicon: 2, stored: 8 }),
      ]),
    );
    const [a, b, c, d, e] = screen.getAllByRole('treeitem');
    // The open page's icon comes before the stored one.
    expect(e!.querySelector('img')!.getAttribute('src')).toBe('/favicon/6/2.png');
    expect(a!.querySelector('img')!.getAttribute('src')).toBe('/favicon/7/3.png');
    expect(b!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/b/9.png');
    expect(c!.querySelector('img')).toBeNull();
    const globe = c!.querySelector('svg.favicon-globe.bm-favicon-art');
    expect(globe).not.toBeNull();
    expect([globe!.getAttribute('width'), globe!.getAttribute('height')]).toEqual(['14', '14']);
    expect(c!.querySelector('.tab-favicon-placeholder')).toBeNull();
    expect(d!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/d/4.png');
  });

  // Mac BookmarkCellView.swift:786-866, :1278-1301: a
  // split bookmark's row has one icon per pane, then the names joined by
  // " \u2022 "; a pane without a name shows its host without "www.".
  it('draws a split of two panes with two icons and both names', () => {
    setup(
      section([
        row('s', {
          title: 'Left',
          url: 'https://left.example/',
          stored: 4,
          panes: [{ url: 'https://www.right.example/p', title: '', stored: 0 }],
        }),
      ]),
    );
    const split = screen.getByRole('treeitem', { name: 'Left \u2022 right.example' });
    expect(split.querySelector('.bm-title-text')!.textContent).toBe('Left \u2022 right.example');
    const icons = split.querySelectorAll('.bm-favicon');
    expect(icons).toHaveLength(2);
    expect(icons[0]!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/s/4.png');
    // The second pane's icon is not stored yet: the globe.
    expect(icons[1]!.querySelector('img')).toBeNull();
    expect(icons[1]!.querySelector('svg')).not.toBeNull();
  });

  it('draws a split of four panes with four icons, each its own', () => {
    setup(
      section([
        row('s', {
          title: 'One',
          panes: [
            { url: 'https://two.example/', title: 'Two', stored: 7 },
            { url: 'https://www.three.example/', title: '', stored: 0 },
            { url: 'chrome://version/', title: 'Four', stored: 9 },
          ],
        }),
      ]),
    );
    const split = screen.getByRole('treeitem', {
      name: 'One \u2022 Two \u2022 three.example \u2022 Four',
    });
    const icons = split.querySelectorAll('.bm-favicon');
    expect(icons).toHaveLength(4);
    expect(icons[1]!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/s~1/7.png');
    expect(icons[3]!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/s~3/9.png');
  });

  // Mac BookmarkCellView.swift:676-719, :1286-1312: while
  // its split is open the second pane's icon and mute button are its tab's;
  // the third and fourth keep their stored icons; the minus closes every
  // pane (closeBookmark, BrowserState+Bookmark.swift:409-424).
  it('draws an open split with the second pane live and closes every pane', () => {
    const live = (
      tab: number,
      over: Partial<{ favicon: number; audible: boolean; muted: boolean }> = {},
    ) => ({
      tab,
      favicon: 0,
      unloaded: false,
      audible: false,
      muted: false,
      ...over,
    });
    const { bridge } = setup(
      section([
        row('s', {
          title: 'One',
          tab: 11,
          favicon: 2,
          panes: [
            {
              url: 'https://two.example/',
              title: 'Two',
              stored: 7,
              live: live(12, { favicon: 5, audible: true }),
            },
            {
              url: 'https://three.example/',
              title: 'Three',
              stored: 9,
              live: live(13, { favicon: 6 }),
            },
          ],
        }),
      ]),
    );
    const split = screen.getByRole('treeitem', { name: 'One \u2022 Two \u2022 Three' });
    const icons = split.querySelectorAll('.bm-favicon');
    expect(icons).toHaveLength(3);
    expect(icons[0]!.querySelector('img')!.getAttribute('src')).toBe('/favicon/11/2.png');
    expect(icons[1]!.querySelector('img')!.getAttribute('src')).toBe('/favicon/12/5.png');
    expect(icons[2]!.querySelector('img')!.getAttribute('src')).toBe('/pinfavicon/s~2/9.png');
    fireEvent.click(within(split).getByRole('button', { name: 'Mute tab' }));
    expect(bridge.sent).toEqual([{ type: 'tab_set_muted', id: 12, muted: true }]);
    bridge.sent.length = 0;
    const close = within(split).getByRole('button', { name: 'Close tab' });
    fireEvent.mouseDown(close);
    fireEvent.click(close);
    expect(bridge.sent).toEqual([
      { type: 'tab_close', id: 11 },
      { type: 'tab_close', id: 12 },
      { type: 'tab_close', id: 13 },
    ]);
  });

  it('keeps only the saved title of a split whose other panes have no name', () => {
    setup(
      section([row('s', { title: 'Only', panes: [{ url: 'about:blank', title: '', stored: 0 }] })]),
    );
    expect(screen.getByRole('treeitem', { name: 'Only' })).not.toBeNull();
  });

  it('renames a split by its saved title only', () => {
    const utils = setup(
      section([
        row('s', { title: 'Left', panes: [{ url: 'https://r.example/', title: 'R', stored: 0 }] }),
      ]),
    );
    act(() => {
      utils.bridge.emit({ type: 'bookmark_edit', guid: 's' });
    });
    expect(screen.getByRole<HTMLInputElement>('textbox').value).toBe('Left');
  });

  it('draws a folder with one static icon for open and one for closed', () => {
    setup(section([row('f', { folder: true, expanded: true }), row('g', { folder: true })]));
    const [open, closed] = screen.getAllByRole('treeitem');
    expect(open!.getAttribute('aria-expanded')).toBe('true');
    expect(closed!.getAttribute('aria-expanded')).toBe('false');
    expect(open!.querySelector('[data-folder-icon="open"]')).not.toBeNull();
    expect(closed!.querySelector('[data-folder-icon="closed"]')).not.toBeNull();
    expect(open!.querySelector('img')).toBeNull();
    expect(open!.querySelector('button')).toBeNull();
  });

  it('puts no aria-expanded on a bookmark', () => {
    setup(section([row('a')]));
    expect(screen.getByRole('treeitem').hasAttribute('aria-expanded')).toBe(false);
  });
});

describe('inline rename', () => {
  // What was renamed: the field's end message (bm_edit_end) aside.
  const renames = <M extends { type: string }>(sent: readonly M[]) =>
    sent.filter((m) => m.type !== 'bm_edit_end');
  function editing(guid = 'a') {
    const utils = setup(section([row('a'), row('f', { folder: true })]));
    act(() => {
      utils.bridge.emit({ type: 'bookmark_edit', guid });
    });
    const input = screen.getByRole<HTMLInputElement>('textbox');
    return { ...utils, input };
  }

  it('turns the row into a field holding the saved title, all selected', () => {
    const { input } = editing();
    expect(screen.getByRole('textbox', { name: 'Name' })).toBe(input);
    expect(input.value).toBe('Title a');
    expect(document.activeElement).toBe(input);
    expect(input.selectionStart).toBe(0);
    expect(input.selectionEnd).toBe('Title a'.length);
  });

  it('commits on Enter, trimmed', () => {
    const { bridge, input } = editing();
    fireEvent.change(input, { target: { value: '  New name ' } });
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(renames(bridge.sent)).toEqual([{ type: 'bm_rename', guid: 'a', text: 'New name' }]);
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('cancels on Escape without sending and without a blur commit after it', () => {
    const { bridge, input } = editing();
    fireEvent.change(input, { target: { value: 'Nope' } });
    fireEvent.keyDown(input, { key: 'Escape' });
    fireEvent.blur(input);
    expect(renames(bridge.sent)).toEqual([]);
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('commits on blur', () => {
    const { bridge, input } = editing();
    fireEvent.change(input, { target: { value: 'By blur' } });
    fireEvent.blur(input);
    expect(renames(bridge.sent)).toEqual([{ type: 'bm_rename', guid: 'a', text: 'By blur' }]);
  });

  it('sends nothing for an empty or unchanged name, and the saved title stays', () => {
    const first = editing();
    fireEvent.change(first.input, { target: { value: '   ' } });
    fireEvent.keyDown(first.input, { key: 'Enter' });
    expect(renames(first.bridge.sent)).toEqual([]);
    expect(screen.getByRole('treeitem', { name: 'Title a' })).toBeTruthy();
  });

  it('sends nothing for the same name', () => {
    const { bridge, input } = editing();
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(renames(bridge.sent)).toEqual([]);
  });

  it('commits once when Enter is followed by the blur the removal causes', () => {
    const { bridge, input } = editing();
    fireEvent.change(input, { target: { value: 'Once' } });
    fireEvent.keyDown(input, { key: 'Enter' });
    fireEvent.blur(input);
    expect(renames(bridge.sent)).toHaveLength(1);
  });

  it('finishes once even when the field loses focus after Enter', () => {
    const done = vi.fn<(text: string | null) => void>();
    render(<RenameField title="T" onDone={done} />);
    const input = screen.getByRole('textbox');
    fireEvent.keyDown(input, { key: 'Enter' });
    fireEvent.blur(input);
    fireEvent.keyDown(input, { key: 'Escape' });
    expect(done).toHaveBeenCalledExactlyOnceWith('T');
  });

  it('does not press the row while its field is used', () => {
    const { bridge, input } = editing();
    fireEvent.mouseDown(input, { button: 0 });
    fireEvent.contextMenu(input);
    expect(bridge.sent.filter((m) => m.type === 'bm_click')).toEqual([]);
  });

  // The client hears of every end (the overview takes the keyboard back it let the field
  // have), once, after the rename it sends.
  it('tells the client the field ended, once, whichever way', () => {
    const ends = (sent: readonly { type: string }[]) =>
      sent.filter((m) => m.type === 'bm_edit_end').length;
    const entered = editing();
    fireEvent.change(entered.input, { target: { value: 'New' } });
    fireEvent.keyDown(entered.input, { key: 'Enter' });
    fireEvent.blur(entered.input);
    expect(entered.bridge.sent.map((m) => m.type)).toEqual(['bm_rename', 'bm_edit_end']);
    cleanup();
    const escaped = editing();
    fireEvent.keyDown(escaped.input, { key: 'Escape' });
    fireEvent.blur(escaped.input);
    expect(ends(escaped.bridge.sent)).toBe(1);
    cleanup();
    const left = editing();
    fireEvent.blur(left.input);
    expect(ends(left.bridge.sent)).toBe(1);
  });

  it('works for a folder too', () => {
    const { bridge, input } = editing('f');
    fireEvent.change(input, { target: { value: 'Reading' } });
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(renames(bridge.sent)).toEqual([{ type: 'bm_rename', guid: 'f', text: 'Reading' }]);
  });

  it('forgets a pending edit when the window goes to another Space', () => {
    const { bridge, emit } = setup(section([row('a')]));
    emit({ spaces: { items: [], current: 's1', profiles: [] } });
    act(() => {
      bridge.emit({ type: 'bookmark_edit', guid: 'new' });
    });
    emit({ spaces: { items: [], current: 's2', profiles: [] } });
    // The user comes back, and the row is there: no field opens unasked.
    emit({ spaces: { items: [], current: 's1', profiles: [] } });
    emit({ bookmarks: section([row('a'), row('new', { folder: true })]) });
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('forgets an open field when the window goes to another Space', () => {
    const { bridge, emit } = setup(section([row('a')]));
    emit({ spaces: { items: [], current: 's1', profiles: [] } });
    act(() => {
      bridge.emit({ type: 'bookmark_edit', guid: 'a' });
    });
    expect(screen.getByRole('textbox')).toBeTruthy();
    emit({ spaces: { items: [], current: 's2', profiles: [] } });
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('waits for a row that is not there yet, and gives up when it is deleted', () => {
    const { bridge, emit } = setup(section([row('a')]));
    act(() => {
      bridge.emit({ type: 'bookmark_edit', guid: 'new' });
    });
    expect(screen.queryByRole('textbox')).toBeNull();
    emit({ bookmarks: section([row('a'), row('new', { folder: true, title: 'Untitled' })]) });
    expect(screen.getByRole<HTMLInputElement>('textbox').value).toBe('Untitled');
    emit({ bookmarks: section([row('a')]) });
    expect(screen.queryByRole('textbox')).toBeNull();
    // The old edit does not come back with a row of the same guid.
    emit({ bookmarks: section([row('a'), row('new')]) });
    expect(screen.queryByRole('textbox')).toBeNull();
  });
});

// Settings Advanced (Mac BookmarkCellView.swift:1443-1465): the dot left of
// the icon of an open bookmark that is not the active one, never on a folder.
describe('bookmark tab indicators', () => {
  const items = [
    row('closed'),
    row('open', { tab: 7 }),
    row('active', { tab: 8, active: true }),
    row('dormant', { tab: 9, unloaded: true }),
    row('folder', { folder: true, expanded: true }),
  ];
  const dot = (el: Element) => el.querySelector('.tab-open-dot');

  it('draws the ring by default and not with unloaded indicators off', () => {
    const { rowOf, emit } = setup(section(items));
    expect(rowOf('Title dormant').querySelector('.tab-unloaded-ring')).not.toBeNull();
    expect(rowOf('Title dormant').dataset['unloaded']).toBe('true');
    emit({ tab_indicators: { open: false, unloaded: false } });
    expect(rowOf('Title dormant').querySelector('.tab-unloaded-ring')).toBeNull();
    expect(rowOf('Title dormant').dataset['unloaded']).toBeUndefined();
  });

  it('has no dot while open indicators are off, the default', () => {
    setup(section(items));
    expect(document.querySelector('.tab-open-dot')).toBeNull();
  });

  // A bookmark whose page was closed keeps its row, dimmed (issue #2): open
  // and dormant rows are not dimmed, and a folder never is.
  it('marks a bookmark with no open page as closed, never a folder or an open one', () => {
    const { rowOf } = setup(section(items));
    expect(rowOf('Title closed').dataset['closed']).toBe('true');
    expect(rowOf('Title open').dataset['closed']).toBeUndefined();
    expect(rowOf('Title dormant').dataset['closed']).toBeUndefined();
    expect(rowOf('Title folder').dataset['closed']).toBeUndefined();
  });

  it('draws the dot on an open bookmark that is not the active one, never on a folder', () => {
    const { rowOf, emit } = setup(section(items));
    emit({ tab_indicators: { open: true, unloaded: true } });
    expect(dot(rowOf('Title open'))).not.toBeNull();
    expect(dot(rowOf('Title dormant'))).not.toBeNull();
    expect(dot(rowOf('Title active'))).toBeNull();
    expect(dot(rowOf('Title closed'))).toBeNull();
    expect(dot(rowOf('Title folder'))).toBeNull();
    emit({ tab_indicators: { open: false, unloaded: true } });
    expect(dot(rowOf('Title open'))).toBeNull();
  });

  // Mac fades the dot when either of the first two panes is unloaded
  // (BookmarkCellView.swift:1453-1460); the row's own icon keeps its look.
  it('dims the dot of an open split whose second pane is unloaded', () => {
    const second = { tab: 21, favicon: 0, unloaded: true, audible: false, muted: false };
    const { rowOf, emit } = setup(
      section([
        row('pair', {
          tab: 20,
          panes: [{ url: 'https://two.example/', title: 'Two', stored: 0, live: second }],
        }),
      ]),
    );
    emit({ tab_indicators: { open: true, unloaded: true } });
    const el = rowOf('Title pair \u2022 Two');
    expect(dot(el)).not.toBeNull();
    expect(el.dataset['dotUnloaded']).toBe('true');
    expect(el.dataset['unloaded']).toBeUndefined();
    emit({ tab_indicators: { open: true, unloaded: false } });
    expect(rowOf('Title pair \u2022 Two').dataset['dotUnloaded']).toBeUndefined();
  });

  it('keeps the unloaded mark on the row of a dormant bookmark only while unloaded indicators are on', () => {
    const { rowOf, emit } = setup(section(items));
    emit({ tab_indicators: { open: true, unloaded: false } });
    expect(dot(rowOf('Title dormant'))).not.toBeNull();
    expect(rowOf('Title dormant').dataset['unloaded']).toBeUndefined();
  });
});

describe('agent badge', () => {
  // Mac BookmarkCellView.swift:1338-1352: a bookmark row whose
  // tab an agent drives shows the badge; a split bookmark one for the pair;
  // a folder never.
  it('shows the agent badge on a bookmark row whose tab an agent drives', () => {
    const { rowOf } = setup(
      section([
        row('a', { tab: 5, agent: true }),
        row('b', { tab: 6 }),
        row('c', {
          tab: 7,
          panes: [
            {
              url: 'https://d.example/',
              title: 'D',
              stored: 0,
              live: {
                tab: 8,
                favicon: 0,
                unloaded: false,
                audible: false,
                muted: false,
                agent: true,
              },
            },
          ],
        }),
      ]),
    );
    const badge = rowOf('Title a').querySelector('.agent-badge');
    expect(badge?.getAttribute('aria-hidden')).toBe('true');
    expect(rowOf('Title b').querySelector('.agent-badge')).toBeNull();
    const pair = document.querySelectorAll('.bm-row');
    const split = Array.from(pair).find((r) => r.textContent.includes('Title c'));
    expect(split?.querySelectorAll('.agent-badge')).toHaveLength(1);
  });
});
