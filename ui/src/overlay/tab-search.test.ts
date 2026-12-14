// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  displayTitle,
  firstSelection,
  markedRanges,
  matchScore,
  anchoredPanelBox,
  panelBox,
  readEntries,
  selectionAfterRemoval,
  resultsHeight,
  searchOpenTabs,
  searchSections,
  selectNext,
  selectPrevious,
  type ClosedEntry,
  type Entry,
  type SidebarEntry,
  type TabEntry,
} from './tab-search';

// Mac SearchTabsQueryMatcher.swift:9-77.
describe('matchScore', () => {
  it('scores a title that starts with the query 400', () => {
    expect(matchScore('doc', 'Docs home', 'https://a.test/')).toBe(400);
  });
  it('scores a title that contains the query 300', () => {
    expect(matchScore('doc', 'My docs', 'https://a.test/')).toBe(300);
  });
  it('scores a host that contains the query 200', () => {
    expect(matchScore('docs', 'Home', 'https://docs.example.com/x')).toBe(200);
  });
  it('scores an address that contains the query outside the host 100', () => {
    expect(matchScore('report', 'Home', 'https://a.test/report.html')).toBe(100);
  });
  it('takes the best score', () => {
    expect(matchScore('docs', 'docs', 'https://docs.example.com/')).toBe(400);
    expect(matchScore('docs', 'my docs', 'https://docs.example.com/')).toBe(300);
  });
  it('leaves a row out when nothing contains the query', () => {
    expect(matchScore('zebra', 'Home', 'https://a.test/x')).toBeNull();
  });
  it('folds case and diacritics on both sides', () => {
    expect(matchScore('CAFE', 'Caf\u00e9 menu', 'https://a.test/')).toBe(400);
    expect(matchScore('caf\u00e9', 'cafe menu', 'https://a.test/')).toBe(400);
  });
  it('trims the query', () => {
    expect(matchScore('  doc \n', 'Docs', 'https://a.test/')).toBe(400);
  });
  it('gives an empty or blank query 0 for every row', () => {
    expect(matchScore('', 'Anything', 'https://a.test/')).toBe(0);
    expect(matchScore('   ', 'Anything', '')).toBe(0);
  });
  it('takes a query with a space as one substring', () => {
    expect(matchScore('new york', 'Weather in New York', 'https://a.test/')).toBe(300);
    expect(matchScore('york new', 'Weather in New York', 'https://a.test/')).toBeNull();
  });
  it('gives no host score to an address it cannot parse, only the address score', () => {
    expect(matchScore('abc', 'Home', 'not a url abc')).toBe(100);
    expect(matchScore('abc', 'Home', '')).toBeNull();
  });
});

function tab(over: Partial<TabEntry> & { tabId: number }): TabEntry {
  return {
    kind: 'open',
    windowId: 1,
    index: 0,
    title: `t${String(over.tabId)}`,
    url: 'https://a.test/',
    active: false,
    hostWindow: false,
    closable: false,
    lastActiveText: '',
    ...over,
  };
}

function closed(over: Partial<ClosedEntry> & { sessionId: number }): ClosedEntry {
  return {
    kind: 'closed',
    title: `c${String(over.sessionId)}`,
    url: 'https://c.test/',
    lastActiveText: '',
    ...over,
  };
}

function side(
  over: Partial<SidebarEntry> & { kind: SidebarEntry['kind']; guid: string },
): SidebarEntry {
  return {
    title: over.guid,
    url: 'https://s.test/',
    open: false,
    active: false,
    tab: 0,
    favicon: 0,
    stored: 0,
    ...over,
  };
}

describe('readEntries', () => {
  it('reads the client JSON rows, open and closed', () => {
    const open = tab({ tabId: 7, windowId: 3, index: 2, active: true, lastActiveText: 'now' });
    const gone = closed({ sessionId: 9, lastActiveText: '2 mins ago' });
    expect(readEntries(JSON.stringify([open, gone]))).toEqual([open, gone]);
  });
  it('skips a row of the wrong shape and reads none from text that is no array', () => {
    const json = JSON.stringify([
      tab({ tabId: 1 }),
      { ...tab({ tabId: 2 }), tabId: 'x' },
      { ...tab({ tabId: 3 }), lastActiveText: undefined },
      { ...closed({ sessionId: 4 }), sessionId: '4' },
      { ...closed({ sessionId: 5 }), title: undefined },
      { ...closed({ sessionId: 6 }), kind: 'other' },
      5,
      closed({ sessionId: 8 }),
    ]);
    expect(readEntries(json)).toEqual([tab({ tabId: 1 }), closed({ sessionId: 8 })]);
    expect(readEntries('{')).toEqual([]);
    expect(readEntries('{}')).toEqual([]);
  });
  // The client says which open rows can be closed; no flag is "no".
  it('reads whether an open row can be closed, false when it says nothing', () => {
    const yes = tab({ tabId: 1, closable: true });
    const no = tab({ tabId: 2 });
    const odd = { ...tab({ tabId: 3 }), closable: 'yes' };
    const json = JSON.stringify([yes, no, odd]);
    expect(readEntries(json).map((row) => row.kind === 'open' && row.closable)).toEqual([
      true,
      false,
      false,
    ]);
  });
  // The pinned tabs and the bookmarks of the current Space.
  it('reads pinned and bookmark rows and skips one of the wrong shape', () => {
    const pin = side({ kind: 'pin', guid: 'p1', open: true, active: true, tab: 4, favicon: 2 });
    const mark = side({ kind: 'bookmark', guid: 'b1', stored: 7 });
    const json = JSON.stringify([
      pin,
      { ...side({ kind: 'pin', guid: 'p2' }), guid: 3 },
      { ...side({ kind: 'bookmark', guid: 'b2' }), open: 'yes' },
      { ...side({ kind: 'bookmark', guid: 'b3' }), stored: undefined },
      mark,
    ]);
    expect(readEntries(json)).toEqual([pin, mark]);
  });
});

// The asking window's tabs first, the active tab first, then window id
// and position (Mac SearchTabsAggregator.swift:284-301 less lastActiveElapsedMs).
describe('searchOpenTabs', () => {
  const rows = [
    tab({ tabId: 1, windowId: 9, index: 0 }),
    tab({ tabId: 2, windowId: 5, index: 1 }),
    tab({ tabId: 3, windowId: 5, index: 0, active: true }),
    tab({ tabId: 4, windowId: 7, index: 1, hostWindow: true }),
    tab({ tabId: 5, windowId: 7, index: 0, hostWindow: true }),
    tab({ tabId: 6, windowId: 7, index: 2, hostWindow: true, active: true }),
  ];
  it('orders by the asking window, the active tab, the window id and the position', () => {
    expect(searchOpenTabs(rows, '').map((e) => e.tabId)).toEqual([6, 5, 4, 3, 2, 1]);
  });
  it('lists every tab for an empty query', () => {
    expect(searchOpenTabs(rows, '   ')).toHaveLength(6);
  });
  it('leaves out what does not match', () => {
    const named = [tab({ tabId: 1, title: 'Alpha' }), tab({ tabId: 2, title: 'Beta' })];
    expect(searchOpenTabs(named, 'alp').map((e) => e.tabId)).toEqual([1]);
  });
  it('does not reorder by the score', () => {
    const named = [
      tab({ tabId: 1, windowId: 1, index: 0, title: 'my report' }),
      tab({ tabId: 2, windowId: 1, index: 1, title: 'report' }),
    ];
    expect(searchOpenTabs(named, 'report').map((e) => e.tabId)).toEqual([1, 2]);
  });
});

// Mac SearchTabsAggregator.swift:214-231, :244-250, :268-279, :303-316;
// SearchTabsModels.swift:35-39 (the sections' order).
describe('searchSections', () => {
  const entries: Entry[] = [
    closed({ sessionId: 1, title: 'my notes' }),
    closed({ sessionId: 2, title: 'other' }),
    tab({ tabId: 3, title: 'open notes' }),
    closed({ sessionId: 4, title: 'notes' }),
    closed({ sessionId: 5, title: 'notes too' }),
  ];
  const listed = (query: string) =>
    searchSections(entries, query).map((section) => [
      section.kind,
      section.rows.map((row) =>
        row.kind === 'open' ? row.tabId : row.kind === 'closed' ? row.sessionId : row.guid,
      ),
    ]);

  it('puts the closed tabs after the open ones, in the order given, with an empty query', () => {
    expect(listed('')).toEqual([
      ['open', [3]],
      ['closed', [1, 2, 4, 5]],
    ]);
  });
  it('orders closed tabs by the score, then the order given, and leaves out what does not match', () => {
    expect(listed('notes')).toEqual([
      ['open', [3]],
      ['closed', [4, 5, 1]],
    ]);
  });
  it('has no section without rows', () => {
    expect(listed('open')).toEqual([['open', [3]]]);
    expect(listed('my')).toEqual([['closed', [1]]]);
    expect(listed('zebra')).toEqual([]);
  });
});

// Mac SearchTabsAggregator.swift:214-231 (only with a query),
// SearchTabsModels.swift:35-39 (Open Tabs, Pinned Tabs, Bookmarks, Recently
// Closed), :233-269, :303-316 (open ones first, then the score, then the
// active one, then the order given).
describe('searchSections with pinned tabs and bookmarks', () => {
  const idOf = (row: Entry): string | number =>
    row.kind === 'open' ? row.tabId : row.kind === 'closed' ? row.sessionId : row.guid;
  const listed = (entries: readonly Entry[], query: string) =>
    searchSections(entries, query).map((section) => [section.kind, section.rows.map(idOf)]);

  it('shows neither with an empty query', () => {
    const entries: Entry[] = [
      tab({ tabId: 1, title: 'news' }),
      side({ kind: 'pin', guid: 'p', title: 'news' }),
      side({ kind: 'bookmark', guid: 'b', title: 'news' }),
      closed({ sessionId: 2, title: 'news' }),
    ];
    expect(listed(entries, '')).toEqual([
      ['open', [1]],
      ['closed', [2]],
    ]);
    expect(listed(entries, '  ')).toEqual([
      ['open', [1]],
      ['closed', [2]],
    ]);
  });
  it('puts them between the open and the closed tabs, in that order', () => {
    const entries: Entry[] = [
      closed({ sessionId: 2, title: 'news' }),
      side({ kind: 'bookmark', guid: 'b', title: 'news' }),
      side({ kind: 'pin', guid: 'p', title: 'news' }),
      tab({ tabId: 1, title: 'news' }),
    ];
    expect(listed(entries, 'news')).toEqual([
      ['open', [1]],
      ['pin', ['p']],
      ['bookmark', ['b']],
      ['closed', [2]],
    ]);
  });
  it('orders a section: open ones first, then the score, then the active one, then the order given', () => {
    const entries: Entry[] = [
      side({ kind: 'pin', guid: 'closed-best', title: 'news' }),
      side({ kind: 'pin', guid: 'open-weak', title: 'my news', open: true }),
      side({ kind: 'pin', guid: 'open-best', title: 'news', open: true }),
      side({ kind: 'pin', guid: 'open-best-active', title: 'news', open: true, active: true }),
      side({ kind: 'pin', guid: 'closed-weak-1', title: 'old news' }),
      side({ kind: 'pin', guid: 'closed-weak-2', title: 'big news' }),
    ];
    expect(listed(entries, 'news')).toEqual([
      [
        'pin',
        [
          'open-best-active',
          'open-best',
          'open-weak',
          'closed-best',
          'closed-weak-1',
          'closed-weak-2',
        ],
      ],
    ]);
    const marks = entries.map((entry) =>
      entry.kind === 'pin' ? { ...entry, kind: 'bookmark' as const } : entry,
    );
    expect(listed(marks, 'news')[0]?.[1]).toEqual([
      'open-best-active',
      'open-best',
      'open-weak',
      'closed-best',
      'closed-weak-1',
      'closed-weak-2',
    ]);
  });
  it('finds a row by its address alone and leaves out what does not match', () => {
    const entries: Entry[] = [
      side({ kind: 'pin', guid: 'p', title: 'Home', url: 'http://127.0.0.1/reports/q3' }),
      side({ kind: 'bookmark', guid: 'b', title: 'Other', url: 'http://127.0.0.1/x' }),
    ];
    expect(listed(entries, 'q3')).toEqual([['pin', ['p']]]);
  });
});

// Mac SearchTabsViewModel.swift:133-154.
describe('selection', () => {
  it('selects the first row of a list, none of an empty one', () => {
    expect(firstSelection(3)).toBe(0);
    expect(firstSelection(0)).toBe(-1);
  });
  it('moves down and stops at the last row', () => {
    expect(selectNext(0, 3)).toBe(1);
    expect(selectNext(2, 3)).toBe(2);
    expect(selectNext(0, 0)).toBe(-1);
  });
  it('moves up and stops at the first row', () => {
    expect(selectPrevious(2, 3)).toBe(1);
    expect(selectPrevious(0, 3)).toBe(0);
    expect(selectPrevious(0, 0)).toBe(-1);
  });
});

// Mac SearchTabsViewModel.swift:71-97 (removeItem).
describe('selectionAfterRemoval', () => {
  const ids = ['a', 'b', 'c'];
  it('keeps another selected row selected, by its new place', () => {
    expect(selectionAfterRemoval(ids, 2, 'a')).toBe(1);
    expect(selectionAfterRemoval(ids, 0, 'c')).toBe(0);
  });
  it('selects the row now at the removed one, the last when it was last', () => {
    expect(selectionAfterRemoval(ids, 1, 'b')).toBe(1);
    expect(selectionAfterRemoval(ids, 2, 'c')).toBe(1);
  });
  it('selects nothing when no row is left, and changes nothing for an unknown row', () => {
    expect(selectionAfterRemoval(['a'], 0, 'a')).toBe(-1);
    expect(selectionAfterRemoval(ids, 1, 'x')).toBe(1);
  });
});

// Mac SearchTabsResultCellView.swift:388-424.
describe('markedRanges', () => {
  it('marks every place the trimmed query is, case- and diacritic-blind', () => {
    expect(markedRanges('Doc and docs', ' doc ')).toEqual([
      [0, 3],
      [8, 11],
    ]);
    expect(markedRanges('Caf\u00e9 cafe', 'cafe')).toEqual([
      [0, 4],
      [5, 9],
    ]);
  });
  it('marks a decomposed accent with its letter', () => {
    expect(markedRanges('cafe\u0301!', 'caf\u00e9')).toEqual([[0, 5]]);
  });
  it('marks nothing for a blank query or no match', () => {
    expect(markedRanges('Docs', '  ')).toEqual([]);
    expect(markedRanges('Docs', 'zz')).toEqual([]);
  });
  it('does not overlap', () => {
    expect(markedRanges('aaaa', 'aa')).toEqual([
      [0, 2],
      [2, 4],
    ]);
  });
});

// Mac SearchTabsResultCellView.swift:335-380.
describe('displayTitle', () => {
  it('is the title, or the host when the title is blank', () => {
    expect(displayTitle({ title: 'Docs', url: 'https://d.test/x' })).toBe('Docs');
    expect(displayTitle({ title: '  ', url: 'https://d.test/x' })).toBe('d.test');
    expect(displayTitle({ title: '', url: '' })).toBe('');
  });
});

// Mac SearchTabsContainerViewController.swift:273-295 (the centred branch),
// SearchTabsViewController.swift:10-22, :41-42; SearchTabsResultsView.swift:17-23.
describe('panelBox', () => {
  it('is 680 wide, centred, its top where the tallest panel centred would have it', () => {
    // The tallest panel is 57 + 460 = 517: (1000 - 517) / 2, in whole pixels.
    expect(panelBox(1280, 1000, 57)).toEqual({ x: 300, y: 241, width: 680, height: 57 });
    expect(panelBox(1280, 1000, 300)).toEqual({ x: 300, y: 241, width: 680, height: 300 });
  });
  it('keeps 16 at the sides and 32 above and below in a small window', () => {
    expect(panelBox(500, 400, 517)).toEqual({ x: 16, y: 32, width: 468, height: 336 });
  });
});

// Mac SearchTabsContainerViewController.swift:298-326 (updateAnchoredSearchTabsFrame) with
// SearchTabsViewController.swift:10-21 (.compact is 350 wide); in the page's top-down coordinates.
describe('anchoredPanelBox', () => {
  const button = { x: 209, y: 8, width: 24, height: 24 };
  it('is 350 wide, its left edge 12 left of the button right edge, its top on the button bottom', () => {
    expect(anchoredPanelBox(1200, 800, 57, button)).toEqual({
      x: 221,
      y: 32,
      width: 350,
      height: 57,
    });
    expect(anchoredPanelBox(1200, 800, 300, button)).toEqual({
      x: 221,
      y: 32,
      width: 350,
      height: 300,
    });
  });
  it('keeps 16 at the right edge for a button far right', () => {
    const right = { x: 1100, y: 8, width: 24, height: 24 };
    expect(anchoredPanelBox(1200, 800, 57, right).x).toBe(1200 - 366);
  });
  it('is the area less 32 wide, 16 from the left, in a narrow window', () => {
    expect(anchoredPanelBox(360, 800, 57, button)).toEqual({
      x: 16,
      y: 32,
      width: 328,
      height: 57,
    });
  });
  it('goes above the button when below would come within 16 of the bottom', () => {
    const low = { x: 209, y: 200, width: 24, height: 24 };
    expect(anchoredPanelBox(1200, 300, 100, low)).toEqual({
      x: 221,
      y: 100,
      width: 350,
      height: 100,
    });
    // Above does not fit either: 16 from the top.
    expect(anchoredPanelBox(1200, 300, 200, low)).toEqual({
      x: 221,
      y: 16,
      width: 350,
      height: 200,
    });
  });
  it('is at most the area less 32 high', () => {
    expect(anchoredPanelBox(1200, 300, 517, button)).toEqual({
      x: 221,
      y: 16,
      width: 350,
      height: 268,
    });
  });
});

describe('resultsHeight', () => {
  it('is nothing without sections', () => {
    expect(resultsHeight([])).toBe(0);
  });
  it('is the padding, a head per section and 42 per row, at most 460', () => {
    expect(resultsHeight([1])).toBe(6 + 28 + 42 + 8);
    expect(resultsHeight([3])).toBe(6 + 28 + 3 * 42 + 8);
    expect(resultsHeight([2, 1])).toBe(6 + 28 + 2 * 42 + 28 + 42 + 8);
    expect(resultsHeight([50, 50])).toBe(460);
  });
});
