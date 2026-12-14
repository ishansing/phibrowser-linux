// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shared page-text lookup (i18n/README.md). Expectation sources: positional {n}
// placeholders as Windows' strings-source.json writes them, plurals as two
// keys <base>.one / <base>.other as Windows' tools/gen-strings-catalog.py
// splits them, English when a language has no catalog.
import { afterEach, describe, expect, it } from 'vitest';
import { format, formatParts, language, makeI18n, setLanguage } from './index';

afterEach(() => {
  setLanguage('en');
});

// First in the file: nothing has set a language yet.
describe('language', () => {
  it('starts in English', () => {
    expect(language()).toBe('en');
  });
});

describe('format', () => {
  it('puts each argument at its position, in the order the text wants', () => {
    expect(format('{1} before {0}', ['a', 'b'])).toBe('b before a');
  });

  it('writes a number as text', () => {
    expect(format('\u00a9 {0} Phinomenon.', [2031])).toBe('\u00a9 2031 Phinomenon.');
  });

  it('leaves a position without an argument empty', () => {
    expect(format('Version {0} ({1})', ['1.0'])).toBe('Version 1.0 ()');
  });

  it('returns a text without placeholders as it is', () => {
    expect(format('Unknown', ['x'])).toBe('Unknown');
  });

  it('leaves a brace that is not a placeholder alone', () => {
    expect(format('{a} {} {0', ['x'])).toBe('{a} {} {0');
  });
});

describe('formatParts', () => {
  it('returns the pieces of text and the arguments in the text\u2019s order', () => {
    const one = { link: 1 };
    const two = { link: 2 };
    expect(formatParts('By {1} and {0}.', [one, two])).toEqual(['By ', two, ' and ', one, '.']);
  });

  it('returns no empty piece around a placeholder at either end', () => {
    expect(formatParts('{0} x {1}', ['A', 'B'])).toEqual(['A', ' x ', 'B']);
  });

  it('drops a position without an argument', () => {
    expect(formatParts('a {0} b', [])).toEqual(['a ', ' b']);
  });
});

const CATALOG = {
  'demo.greeting': 'Hello {0}',
  'demo.tabs.one': '{0} tab',
  'demo.tabs.other': '{0} tabs',
};

describe('makeI18n', () => {
  it('t gives the text of a key with its arguments', () => {
    const { t } = makeI18n(CATALOG);
    expect(t('demo.greeting', 'Phi')).toBe('Hello Phi');
  });

  it('tParts gives the pieces of a key\u2019s text with the arguments at their positions', () => {
    const { tParts } = makeI18n({ 'demo.by': 'By {1} and {0}.' });
    const one = { link: 1 };
    const two = { link: 2 };
    expect(tParts('demo.by', [one, two])).toEqual(['By ', two, ' and ', one, '.']);
  });

  it('tn picks .one or .other by the count, in English', () => {
    const { tn } = makeI18n(CATALOG);
    expect([0, 1, 2].map((n) => tn('demo.tabs', n, n))).toEqual(['0 tabs', '1 tab', '2 tabs']);
  });

  it('tn does not insert the count by itself', () => {
    const { tn } = makeI18n({ 'demo.x.one': 'one thing', 'demo.x.other': 'things {0}' });
    expect(tn('demo.x', 5)).toBe('things ');
  });

  it('falls back to English for a language without a catalog', () => {
    setLanguage('xx-unknown');
    const { t, tn } = makeI18n(CATALOG);
    expect(language()).toBe('xx-unknown');
    expect(t('demo.greeting', 'Phi')).toBe('Hello Phi');
    expect(tn('demo.tabs', 1, 1)).toBe('1 tab');
  });

  it('uses a language\u2019s catalog and its plural rules when it has one', () => {
    setLanguage('fr');
    const { t, tn } = makeI18n(CATALOG, {
      fr: {
        'demo.greeting': 'Bonjour {0}',
        'demo.tabs.one': '{0} onglet',
        'demo.tabs.other': '{0} onglets',
      },
    });
    expect(t('demo.greeting', 'Phi')).toBe('Bonjour Phi');
    // French counts 0 as one; English does not.
    expect(tn('demo.tabs', 0, 0)).toBe('0 onglet');
  });

  it('takes a missing key of a language from English', () => {
    setLanguage('fr');
    const { t } = makeI18n(CATALOG, { fr: {} });
    expect(t('demo.greeting', 'Phi')).toBe('Hello Phi');
  });
});

// Mac writes these counts with
// String.localizedStringWithFormat (HistoryListView.swift:1037,
// ProfilesSettingsView.swift:344-353).
describe('formatCount', () => {
  it('writes a thousands separator from 1000 on (Mac)', () => {
    const { formatCount } = makeI18n({});
    expect(formatCount(999)).toBe('999');
    expect(formatCount(1000)).toBe('1,000');
    expect(formatCount(1234567)).toBe('1,234,567');
  });

  // Choice: the language of the plural rule, so that a text and its
  // number agree; not the host's locale.
  it('follows the language of the plural rule', () => {
    const catalog = { a: 'one' };
    const { formatCount } = makeI18n(catalog, { de: { a: 'eins' } });
    setLanguage('de');
    expect(formatCount(1000)).toBe('1.000');
    setLanguage('fr');
    expect(formatCount(1000)).toBe('1,000');
  });
});
