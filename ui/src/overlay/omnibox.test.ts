// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  applyResults,
  acceptKeyword,
  canAcceptWithSpace,
  clearList,
  engineColor,
  keywordHint,
  completionFor,
  normalizeForUrlComparison,
  initialList,
  selectNext,
  selectPrevious,
  shownTextFor,
  listHeight,
  ROW_HEIGHT,
  MAX_VISIBLE_ROWS,
  SWITCH_HINT,
  preventInlineFor,
  queryFor,
  readResults,
  startQuery,
  type OmniboxRow,
} from './omnibox';

function match(over: Record<string, unknown> = {}): Record<string, unknown> {
  return {
    line: 0,
    type: 'history-url',
    contents: 'example.com/a',
    description: 'Page A',
    url: 'http://example.com/a',
    fillIntoEdit: 'example.com/a',
    inline: '',
    isDefault: true,
    deletable: false,
    hasTabMatch: false,
    swap: false,
    ...over,
  };
}

function results(input: string, matches: Record<string, unknown>[]): string {
  return JSON.stringify({ input, matches });
}

function rowsOf(...matches: Record<string, unknown>[]): readonly OmniboxRow[] {
  const read = readResults(results('q', matches));
  if (!read) throw new Error('unreadable');
  return read.rows;
}

describe('queryFor', () => {
  it('is the trimmed text, and nothing for blank text (Mac OmniBoxViewModel.swift:854-868)', () => {
    expect(queryFor('  goo ')).toBe('goo');
    expect(queryFor('a b')).toBe('a b');
    expect(queryFor('')).toBeNull();
    expect(queryFor(' \t\n ')).toBeNull();
  });
});

describe('preventInlineFor', () => {
  // OmniBoxTextField.swift:362-369
  it('is true when text was deleted or the text is unchanged', () => {
    expect(preventInlineFor('goo', 'go', 0)).toBe(true);
    expect(preventInlineFor('goo', 'goo', 0)).toBe(true);
  });
  it('is false when text was added', () => {
    expect(preventInlineFor('go', 'goo', 0)).toBe(false);
  });
  it('is false when the typing replaced a selection', () => {
    expect(preventInlineFor('goo', 'x', 3)).toBe(false);
    expect(preventInlineFor('goo', '', 3)).toBe(false);
  });
});

describe('readResults', () => {
  it('reads the input and the rows of the framework JSON', () => {
    const read = readResults(
      results('exa', [
        match({ line: 0, type: 'url-what-you-typed', contents: 'exa', description: '' }),
        match({ line: 2, type: 'history-url', deletable: true, hasTabMatch: true, swap: true }),
      ]),
    );
    expect(read?.input).toBe('exa');
    expect(read?.rows).toHaveLength(2);
    expect(read?.rows[1]).toMatchObject({
      line: 2,
      deletable: true,
      hasTabMatch: true,
      url: 'http://example.com/a',
      fill: 'example.com/a',
    });
  });

  it('swaps the contents and the description when the row says so (Mac cell view :256-259)', () => {
    const [plain, swapped] = rowsOf(match(), match({ swap: true }));
    expect([plain?.title, plain?.subtitle]).toEqual(['example.com/a', 'Page A']);
    expect([swapped?.title, swapped?.subtitle]).toEqual(['Page A', 'example.com/a']);
  });

  it('shows chrome:// as phi:// in the contents and the fill text, not the description', () => {
    const [row] = rowsOf(
      match({
        type: 'url-what-you-typed',
        contents: 'chrome://version',
        fillIntoEdit: 'chrome://version',
        description: 'chrome://x',
      }),
    );
    expect(row?.title).toBe('phi://version');
    expect(row?.fill).toBe('phi://version');
    expect(row?.subtitle).toBe('chrome://x');
  });

  it('drops pedals and rows with neither contents nor description (Mac :228-229, :914)', () => {
    const rows = rowsOf(
      match({ line: 0, type: 'pedal' }),
      match({ line: 1, contents: '', description: '' }),
      match({ line: 2, contents: '', description: 'only a description' }),
      match({ line: 3 }),
    );
    expect(rows.map((r) => r.line)).toEqual([2, 3]);
  });

  it('maps the type to an icon: search rows a magnifier, history its page, the rest a globe', () => {
    const rows = rowsOf(
      match({ line: 0, type: 'search-what-you-typed' }),
      match({ line: 1, type: 'search-suggest' }),
      match({ line: 2, type: 'search-other-engine', url: '', keyword: 'bing.com', engine: 'Bing' }),
      match({ line: 3, type: 'history-url' }),
      match({ line: 4, type: 'search-history' }),
      match({ line: 5, type: 'history-title' }),
      match({ line: 6, type: 'url-what-you-typed' }),
      match({ line: 7, type: 'bookmark-title' }),
    );
    expect(rows.map((r) => r.icon)).toEqual([
      'search',
      'search',
      'search',
      'history',
      'history',
      'globe',
      'globe',
      'globe',
    ]);
    expect(rows[3]?.pageUrl).toBe('http://example.com/a');
    expect(rows[5]?.pageUrl).toBeNull();
  });

  it.each([true, false])(
    'shows the new tab page (tab match %s) as the framework sends it (a navsuggest): a globe, phi://newtab first, no subtitle (Mac OmniBoxModels.swift:136-157, :235-238, :466-486)',
    (hasTabMatch) => {
      // The data is what the real binary sent for the typed text chrome://newt
      // type navsuggest, no description, no swap, a tab match when the
      // page is open. Guard test: it passed at once, Linux already matched Mac.
      const json = JSON.stringify({
        input: 'chrome://newt',
        matches: [
          match({
            type: 'navsuggest',
            contents: 'chrome://newtab',
            description: '',
            fillIntoEdit: 'chrome://newtab',
            url: 'chrome://newtab/',
            inline: 'ab',
            isDefault: true,
            swap: false,
            hasTabMatch,
          }),
        ],
      });
      const row = readResults(json)?.rows[0];
      expect(row?.title).toBe('phi://newtab');
      expect(row?.subtitle).toBe('');
      expect(row?.icon).toBe('globe');
      expect(row?.pageUrl).toBeNull();
      expect(row?.hasTabMatch).toBe(hasTabMatch);
    },
  );

  it('is null for text that is not a result set', () => {
    expect(readResults('')).toBeNull();
    expect(readResults('[]')).toBeNull();
    expect(readResults('{"matches":[]}')).toBeNull();
    expect(readResults('{"input":"a"}')).toBeNull();
    expect(readResults('{"input":"a","matches":[{"line":"x"}]}')).toBeNull();
  });

  it('reads a row without the optional members', () => {
    const read = readResults('{"input":"a","matches":[{"line":1,"contents":"c"}]}');
    expect(read?.rows[0]).toMatchObject({ line: 1, title: 'c', deletable: false, inline: '' });
  });
});

describe('the list', () => {
  const two = rowsOf(match({ line: 0, isDefault: true }), match({ line: 1, isDefault: false }));

  it('selects the first row when it may be the default (Mac :927-931)', () => {
    const state = applyResults(startQuery(initialList(), 'q'), 'q', two);
    expect(state.selected).toBe(0);
    const none = applyResults(
      startQuery(initialList(), 'q'),
      'q',
      rowsOf(match({ isDefault: false }), match({ line: 1 })),
    );
    expect(none.selected).toBe(-1);
  });

  it('drops a result set whose input is not the latest query', () => {
    const state = startQuery(initialList(), 'abc');
    expect(applyResults(state, 'ab', two)).toBe(state);
    expect(applyResults(clearList(state), 'abc', two).rows).toEqual([]);
    expect(applyResults(initialList(), 'abc', two).rows).toEqual([]);
  });

  it('returns the same state for a set it already shows (no flicker)', () => {
    const state = applyResults(startQuery(initialList(), 'q'), 'q', two);
    expect(
      applyResults(state, 'q', rowsOf(match({ line: 0 }), match({ line: 1, isDefault: false }))),
    ).toBe(state);
  });

  it('keeps a pick made with the arrows when newer results arrive (Mac :919-926)', () => {
    let state = applyResults(startQuery(initialList(), 'q'), 'q', two);
    state = { ...state, selected: 1, manual: true };
    const newer = applyResults(
      state,
      'q',
      rowsOf(match({ line: 0, contents: 'x' }), match({ line: 1 })),
    );
    expect(newer.selected).toBe(1);
    // A new query starts afresh.
    const next = applyResults(startQuery(newer, 'qq'), 'qq', two);
    expect(next.selected).toBe(0);
  });

  it('forgets a pick that no longer has a row', () => {
    let state = applyResults(startQuery(initialList(), 'q'), 'q', two);
    state = { ...state, selected: 1, manual: true };
    const fewer = applyResults(state, 'q', rowsOf(match({ line: 0 })));
    expect(fewer.selected).toBe(0);
  });

  it('is emptied by an empty text', () => {
    const state = applyResults(startQuery(initialList(), 'q'), 'q', two);
    expect(clearList(state)).toEqual({
      query: null,
      answered: null,
      rows: [],
      selected: -1,
      manual: false,
    });
  });
});

describe('the list height (Mac OmniBoxViewController.swift:89-92, :460-468)', () => {
  it('is nothing without rows', () => {
    expect(listHeight(0)).toBe(0);
  });
  it('is 44 a row plus the 2 above and 4 below, up to five rows', () => {
    expect(ROW_HEIGHT).toBe(44);
    expect(MAX_VISIBLE_ROWS).toBe(5);
    expect(listHeight(1)).toBe(50);
    expect(listHeight(3)).toBe(138);
    expect(listHeight(5)).toBe(226);
  });
  it('stays at 226 for more rows, which scroll', () => {
    expect(listHeight(6)).toBe(226);
    expect(listHeight(20)).toBe(226);
  });
  it('words the hint for Ctrl (Windows uses this wording; Mac says Hold the command key)', () => {
    expect(SWITCH_HINT).toBe('Hold Ctrl to switch \u2192');
  });
});

describe('moving through the rows (Mac OmniBoxModels.swift:372-386)', () => {
  const three = rowsOf(
    match({ line: 0 }),
    match({ line: 1, isDefault: false }),
    match({ line: 2, isDefault: false }),
  );
  function listAt(selected: number) {
    const state = applyResults(startQuery(initialList(), 'q'), 'q', three);
    return { ...state, selected };
  }

  it('goes down one row and wraps from the last to the first', () => {
    expect(selectNext(listAt(0)).selected).toBe(1);
    expect(selectNext(listAt(1)).selected).toBe(2);
    expect(selectNext(listAt(2)).selected).toBe(0);
  });
  it('goes up one row and wraps from the first to the last', () => {
    expect(selectPrevious(listAt(2)).selected).toBe(1);
    expect(selectPrevious(listAt(0)).selected).toBe(2);
  });
  it('starts at the first row going down and at the last going up from no pick', () => {
    expect(selectNext(listAt(-1)).selected).toBe(0);
    expect(selectPrevious(listAt(-1)).selected).toBe(2);
  });
  it('marks the pick as the user own, so newer results keep it', () => {
    expect(selectNext(listAt(0)).manual).toBe(true);
  });
  it('does nothing without rows', () => {
    const empty = initialList();
    expect(selectNext(empty)).toBe(empty);
    expect(selectPrevious(empty)).toBe(empty);
  });
});

describe('the text shown for a pick (Mac OmniBoxTextField.swift:263-272, OmniBoxViewController.swift:497-499)', () => {
  const rows = rowsOf(
    match({ line: 0, fillIntoEdit: 'first.com' }),
    match({ line: 1, isDefault: false, fillIntoEdit: 'second.com' }),
    match({ line: 2, isDefault: false, fillIntoEdit: '' }),
  );
  const base = { ...applyResults(startQuery(initialList(), 'q'), 'q', rows), manual: true };

  it('is the row fill text for a row that is not the default one', () => {
    expect(shownTextFor({ ...base, selected: 1 }, 'typed')).toBe('second.com');
  });
  it('is the typed text for the first row when it may be the default, and for a row without fill text', () => {
    expect(shownTextFor({ ...base, selected: 0 }, 'typed')).toBe('typed');
    expect(shownTextFor({ ...base, selected: 2 }, 'typed')).toBe('typed');
  });
  it('is the typed text when the user has not picked with the arrows', () => {
    expect(shownTextFor({ ...base, manual: false, selected: 1 }, 'typed')).toBe('typed');
  });
});

describe('which results a pick belongs to', () => {
  it('remembers the input the rows answered', () => {
    const rows = rowsOf(match());
    expect(applyResults(startQuery(initialList(), 'q'), 'q', rows).answered).toBe('q');
  });
  it('is updated by a set with the same rows for a newer query', () => {
    const rows = rowsOf(match());
    let state = applyResults(startQuery(initialList(), 'q'), 'q', rows);
    state = startQuery(state, 'qq');
    expect(state.answered).toBe('q');
    expect(applyResults(state, 'qq', rows).answered).toBe('qq');
  });
});

describe('normalizeForUrlComparison (Mac OmniBoxModels.swift:514-523)', () => {
  it('drops the scheme, www., the trailing slashes and the case', () => {
    expect(normalizeForUrlComparison('HTTPS://www.Example.com/')).toBe('example.com');
    expect(normalizeForUrlComparison('example.com//')).toBe('example.com');
    expect(normalizeForUrlComparison('a.com/b')).toBe('a.com/b');
  });
});

describe('completionFor (Mac OmniBoxTextField.swift:274-303)', () => {
  const rows = rowsOf(
    match({ line: 0, inline: 'pha.html', fillIntoEdit: 'example.com/alpha.html' }),
    match({ line: 1, isDefault: false, inline: 'zzz', fillIntoEdit: 'other' }),
  );
  const answered = applyResults(
    startQuery(initialList(), 'example.com/al'),
    'example.com/al',
    rows,
  );

  it('is the inline text of the picked default row', () => {
    expect(completionFor(answered, 'example.com/al', true)).toBe('pha.html');
  });
  it('is nothing when the user has just deleted text', () => {
    expect(completionFor(answered, 'example.com/al', false)).toBe('');
  });
  it('is nothing for rows that answered another text', () => {
    expect(completionFor(answered, 'example.com/alp', true)).toBe('');
    expect(completionFor(startQuery(answered, 'example.com/alp'), 'example.com/alp', true)).toBe(
      '',
    );
  });
  it('is nothing when the typed text already is the completed address', () => {
    const same = applyResults(
      startQuery(initialList(), 'www.Example.com/alpha.html/'),
      'www.Example.com/alpha.html/',
      rows,
    );
    expect(completionFor(same, 'www.Example.com/alpha.html/', true)).toBe('');
  });
  it('is nothing for a row without a completion or when no row is picked', () => {
    expect(completionFor({ ...answered, selected: -1 }, 'example.com/al', true)).toBe('');
    expect(completionFor({ ...answered, selected: 1 }, 'example.com/al', true)).toBe('zzz');
    expect(
      completionFor(
        { ...answered, rows: [{ ...answered.rows[0]!, inline: '' }] },
        'example.com/al',
        true,
      ),
    ).toBe('');
  });
  it('is nothing for an arrowed pick that shows its own text', () => {
    expect(completionFor({ ...answered, selected: 1, manual: true }, 'example.com/al', true)).toBe(
      '',
    );
  });
});

describe('keyword search (Mac OmniBoxViewModel.swift:508-579, OmniBoxModels.swift:27-48)', () => {
  const engineRow = (over: Record<string, unknown> = {}) =>
    match({
      line: 1,
      type: 'search-other-engine',
      contents: '<Type search term>',
      description: 'Microsoft Bing Search',
      url: '',
      fillIntoEdit: 'bing.com ',
      keyword: 'bing.com',
      engine: 'Microsoft Bing',
      isDefault: false,
      deletable: false,
      swap: false,
      ...over,
    });
  const listFor = (input: string, rows: readonly OmniboxRow[], selected = 0) => ({
    ...applyResults(startQuery(initialList(), input), input, rows),
    selected,
  });

  it('reads a keyword row as a title "Search <engine>" and the keyword as subtitle', () => {
    const [row] = rowsOf(engineRow());
    expect(row).toMatchObject({
      title: 'Search Microsoft Bing',
      subtitle: 'bing.com',
      engineSelect: true,
      keyword: 'bing.com',
      engine: 'Microsoft Bing',
      allowedDefault: false,
      deletable: false,
    });
  });

  it('offers the engine of the picked keyword row as the hint', () => {
    const rows = rowsOf(
      match({ line: 0, type: 'url-what-you-typed', isDefault: true }),
      engineRow(),
    );
    expect(keywordHint(listFor('bing.com', rows, 1), 'bing.com')).toEqual({
      keyword: 'bing.com',
      name: 'Microsoft Bing',
    });
  });

  it('falls back to the first keyword row that fits the input', () => {
    const rows = rowsOf(
      match({ line: 0, type: 'url-what-you-typed', isDefault: true }),
      engineRow(),
    );
    expect(keywordHint(listFor('bing.com', rows, 0), 'bing.com')?.keyword).toBe('bing.com');
  });

  it('has no hint for a keyword row that does not fit the input', () => {
    const rows = rowsOf(engineRow());
    expect(keywordHint(listFor('bing.com', rows), 'goo')).toBeNull();
    expect(keywordHint(listFor('bing.com', rows), '')).toBeNull();
  });

  it('keeps a hint for a query-free hint row whose keyword starts with the input, while newer rows are pending', () => {
    const rows = rowsOf(engineRow());
    const pending = startQuery(listFor('bing.co', rows), 'bing.com');
    expect(keywordHint(pending, 'bing')?.keyword).toBe('bing.com');
    expect(keywordHint(pending, 'xbing')).toBeNull();
  });

  it('lets Space accept only when the setting says so and a keyword row is picked', () => {
    const rows = rowsOf(match({ line: 0, type: 'url-what-you-typed' }), engineRow());
    expect(canAcceptWithSpace(listFor('bing.com', rows, 1), 'bing.com', true)).toBe(true);
    expect(canAcceptWithSpace(listFor('bing.com', rows, 1), 'bing.com', false)).toBe(false);
    expect(canAcceptWithSpace(listFor('bing.com', rows, 0), 'bing.com', true)).toBe(false);
  });

  it('accepts the picked keyword row: the engine, and no query for the hint row', () => {
    const rows = rowsOf(match({ line: 0, type: 'url-what-you-typed' }), engineRow());
    const state = listFor('bing.com', rows, 1);
    expect(acceptKeyword(state, 'bing.com')).toEqual({
      engine: { keyword: 'bing.com', name: 'Microsoft Bing' },
      query: '',
    });
  });

  it('takes the typed search terms of a keyword row that has a URL as the query', () => {
    const rows = rowsOf(
      engineRow({
        line: 0,
        url: 'https://www.bing.com/search?q=cats',
        contents: 'cats',
        isDefault: true,
      }),
    );
    expect(acceptKeyword(listFor('bing.com cats', rows, 0), 'bing.com cats')?.query).toBe('cats');
  });

  it('accepts nothing when no keyword row fits', () => {
    const rows = rowsOf(match({ line: 0, type: 'url-what-you-typed' }));
    expect(acceptKeyword(listFor('bing.com', rows, 0), 'bing.com')).toBeNull();
  });

  it('colours the chip by the keyword, the theme colour for others', () => {
    expect(engineColor('YouTube.com')).toBe('#FF0000');
    expect(engineColor('x.com')).toBe('#000000');
    expect(engineColor('twitter.com')).toBe('#000000');
    expect(engineColor('wikipedia.org')).toBe('#000000');
    expect(engineColor('spotify.com')).toBe('#1DB954');
    expect(engineColor('reddit.com')).toBe('#FF4500');
    expect(engineColor('github.com')).toBe('#24292F');
    expect(engineColor('gmail.com')).toBe('#EA4335');
    expect(engineColor('docs.google.com')).toBe('#4285F4');
    expect(engineColor('calendar.google.com')).toBe('#4285F4');
    expect(engineColor('drive.google.com')).toBe('#34A853');
    expect(engineColor('bing.com')).toBeNull();
  });
});
