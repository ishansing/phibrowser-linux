// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The icon set is exactly Mac's 158 Phi icons (PhiIconCatalog.swift:36-203, at
// the commit pinned in phi-icons.manifest.json); tools/gen-phi-icons.py
// writes the files and `--check` compares them with a Mac checkout.
import { describe, expect, it } from 'vitest';
import { PHI_ICONS } from './phi-icons.generated';
import manifest from './phi-icons.manifest.json';

/**
 * The catalog's names in its order, written out on purpose: a changed set must change this
 * list. Copied once from PhiIconCatalog.swift:36-203 at Mac adb9b2090c28f107d4a44985dc91b8d2d2b5b722
 * (the asset slugs: Icon("A", assetSlug: "letter-a") is 'letter-a').
 */
const EXPECTED = [
  'mail',
  'color-swatch',
  'camera',
  'chat',
  'bell',
  'user',
  'globe-alt',
  'sun',
  'sparkles',
  'credit-card',
  'ticket',
  'moon',
  'briefcase',
  'archive',
  'lock-closed',
  'office-building',
  'chart-pie',
  'shield-exclamation',
  'photograph',
  'cog',
  'filter',
  'qrcode',
  'clipboard-list',
  'lightning-bolt',
  'light-bulb',
  'view-grid-add',
  'md-library',
  'play',
  'presentation-chart-line',
  'chip',
  'cube-transparent',
  'search-circle',
  'cloud',
  'academic-cap',
  'gift',
  'truck',
  'cake',
  'beaker',
  'table',
  'paper-airplane',
  'device-mobile',
  'music-note',
  'film',
  'database',
  'server',
  'identification',
  'rss',
  'map',
  'home',
  'star',
  'flag',
  'heart',
  'fire',
  'bookmark',
  'tag',
  'squares-2x2',
  'check-badge',
  'hand-thumb-up',
  'face-smile',
  'trophy',
  'rocket-launch',
  'calendar-days',
  'clock',
  'document-text',
  'folder',
  'pencil-square',
  'clipboard-document-check',
  'inbox',
  'rectangle-stack',
  'calculator',
  'paper-clip',
  'chart-bar',
  'chat-bubble-left-right',
  'users',
  'user-group',
  'at-symbol',
  'phone',
  'video-camera',
  'megaphone',
  'microphone',
  'newspaper',
  'book-open',
  'language',
  'lifebuoy',
  'shopping-cart',
  'shopping-bag',
  'building-storefront',
  'banknotes',
  'wallet',
  'currency-dollar',
  'currency-euro',
  'receipt-percent',
  'arrow-trending-up',
  'scale',
  'code-bracket',
  'command-line',
  'cube',
  'computer-desktop',
  'device-tablet',
  'wifi',
  'signal',
  'finger-print',
  'key',
  'shield-check',
  'bug-ant',
  'wrench-screwdriver',
  'puzzle-piece',
  'tv',
  'radio',
  'speaker-wave',
  'paint-brush',
  'scissors',
  'eye',
  'cursor-arrow-rays',
  'map-pin',
  'globe-americas',
  'globe-europe-africa',
  'globe-asia-australia',
  'number-1',
  'number-2',
  'number-3',
  'number-4',
  'number-5',
  'number-6',
  'number-7',
  'number-8',
  'number-9',
  'number-0',
  'letter-a',
  'letter-b',
  'letter-c',
  'letter-d',
  'letter-e',
  'letter-f',
  'letter-g',
  'letter-h',
  'letter-i',
  'letter-j',
  'letter-k',
  'letter-l',
  'letter-m',
  'letter-n',
  'letter-o',
  'letter-p',
  'letter-q',
  'letter-r',
  'letter-s',
  'letter-t',
  'letter-u',
  'letter-v',
  'letter-w',
  'letter-x',
  'letter-y',
  'letter-z',
  'question-mark',
  'exclamation-mark',
  'tilde',
  'backtick',
];

/** The icons that carry a legacyNumber there (the `phi-icon-<n>` of older releases), by slug. */
const LEGACY: readonly (readonly [string, number])[] = [
  ['mail', 47],
  ['color-swatch', 46],
  ['camera', 45],
  ['chat', 44],
  ['bell', 43],
  ['user', 42],
  ['globe-alt', 41],
  ['sun', 40],
  ['sparkles', 39],
  ['credit-card', 38],
  ['ticket', 37],
  ['moon', 36],
  ['briefcase', 35],
  ['archive', 34],
  ['lock-closed', 33],
  ['office-building', 32],
  ['chart-pie', 31],
  ['shield-exclamation', 30],
  ['photograph', 29],
  ['cog', 28],
  ['filter', 27],
  ['qrcode', 26],
  ['clipboard-list', 25],
  ['lightning-bolt', 24],
  ['light-bulb', 23],
  ['view-grid-add', 22],
  ['md-library', 21],
  ['play', 20],
  ['presentation-chart-line', 19],
  ['chip', 18],
  ['cube-transparent', 17],
  ['search-circle', 16],
  ['cloud', 15],
  ['academic-cap', 14],
  ['gift', 13],
  ['truck', 12],
  ['cake', 11],
  ['beaker', 10],
  ['table', 9],
  ['paper-airplane', 8],
  ['device-mobile', 7],
  ['music-note', 6],
  ['film', 5],
  ['database', 4],
  ['server', 3],
  ['identification', 2],
  ['rss', 1],
  ['map', 48],
];

describe('the Phi icon set', () => {
  it('is exactly the 158 names of the Mac catalog, in its order', () => {
    expect(PHI_ICONS.map((icon) => icon.id)).toEqual(EXPECTED);
    expect(PHI_ICONS).toHaveLength(158);
    expect(new Set(EXPECTED).size).toBe(158);
  });

  it('carries the legacy number of each icon that has one, and no number twice', () => {
    const carried = PHI_ICONS.flatMap((icon) =>
      icon.legacy === undefined ? [] : [[icon.id, icon.legacy] as const],
    );
    expect(carried).toEqual(LEGACY);
    expect(new Set(carried.map(([, legacy]) => legacy)).size).toBe(carried.length);
  });

  it('agrees with its manifest (Mac commit, one source hash per icon)', () => {
    expect(manifest.mac_commit).toBe('adb9b2090c28f107d4a44985dc91b8d2d2b5b722');
    expect(manifest.icons.map((icon) => icon.id)).toEqual(EXPECTED);
    for (const icon of manifest.icons) expect(icon.sha256).toMatch(/^[0-9a-f]{64}$/);
    expect(manifest.icons.map((icon) => icon.label)).toEqual(PHI_ICONS.map((icon) => icon.label));
  });

  it('is paths in a 20 box, each with its outline', () => {
    for (const icon of PHI_ICONS) {
      expect(icon.paths.length).toBeGreaterThan(0);
      for (const path of icon.paths) expect(path.d).toMatch(/^[Mm][-\d. ]/);
    }
  });

  it('labels the digits, letters and symbols the way Figma does (searchable)', () => {
    const labels = new Map(PHI_ICONS.map((icon) => [icon.id, icon.label]));
    expect(labels.get('number-1')).toBe('1');
    expect(labels.get('letter-a')).toBe('A');
    expect(labels.get('question-mark')).toBe('?');
    expect(labels.get('backtick')).toBe('`');
  });
});
