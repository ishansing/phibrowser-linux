// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which catalog emoji are listed: Mac filters the catalog
// once at load by what the system draws (EmojiCatalog.swift:89-117).
import { afterEach, describe, expect, it, vi } from 'vitest';
import type { EmojiGroup } from './emoji-catalog.generated';
import { listedEmojiGroups } from './emoji-catalog';

const WAVE = '\u{1F44B}';
const WAVE_LIGHT = '\u{1F44B}\u{1F3FB}';
const WAVE_DARK = '\u{1F44B}\u{1F3FF}';

const GROUPS: readonly EmojiGroup[] = [
  {
    name: 'Smileys & Emotion',
    items: [{ id: '1F600', name: 'grinning face', subgroup: 'face-smiling', variants: [] }],
  },
  {
    name: 'People & Body',
    items: [
      {
        id: '1F44B',
        name: 'waving hand',
        subgroup: 'hand-fingers-open',
        variants: [
          { id: '1F44B-1F3FB', name: 'waving hand: light skin tone' },
          { id: '1F44B-1F3FF', name: 'waving hand: dark skin tone' },
        ],
      },
      { id: '1FAE9', name: 'face with bags under eyes', subgroup: 'face-sleepy', variants: [] },
    ],
  },
];

const ids = (groups: readonly EmojiGroup[]) =>
  groups.map((group) => [
    group.name,
    group.items.map((item) => [item.id, item.variants.map((variant) => variant.id)]),
  ]);

describe('listedEmojiGroups', () => {
  it('keeps everything the judgement passes, in order, and asks it with the emoji text', () => {
    const asked: string[] = [];
    const listed = listedEmojiGroups(GROUPS, (text) => {
      asked.push(text);
      return true;
    });
    expect(ids(listed)).toEqual(ids(GROUPS));
    expect(asked).toEqual(
      expect.arrayContaining(['\u{1F600}', WAVE, WAVE_LIGHT, WAVE_DARK, '\u{1FAE9}']),
    );
  });

  it('drops a skin variant that fails from its base (Mac :95-97)', () => {
    const listed = listedEmojiGroups(GROUPS, (text) => text !== WAVE_DARK);
    expect(ids(listed)).toEqual([
      ['Smileys & Emotion', [['1F600', []]]],
      [
        'People & Body',
        [
          ['1F44B', ['1F44B-1F3FB']],
          ['1FAE9', []],
        ],
      ],
    ]);
  });

  it('drops a base that fails with its variants, without asking for them (Mac :94)', () => {
    const asked: string[] = [];
    const listed = listedEmojiGroups(GROUPS, (text) => {
      asked.push(text);
      return text !== WAVE;
    });
    expect(ids(listed)).toEqual([
      ['Smileys & Emotion', [['1F600', []]]],
      ['People & Body', [['1FAE9', []]]],
    ]);
    expect(asked).not.toContain(WAVE_LIGHT);
  });

  it('drops a group left empty (Mac :107)', () => {
    const listed = listedEmojiGroups(GROUPS, (text) => text === '\u{1F600}');
    expect(ids(listed)).toEqual([['Smileys & Emotion', [['1F600', []]]]]);
  });

  it('lists nothing when nothing is drawn (no colour emoji font)', () => {
    expect(listedEmojiGroups(GROUPS, () => false)).toEqual([]);
  });
});

// The catalog's judgement ahead of the first Emoji tab: in batches, each
// after the page went first (scheduler.yield); none where it cannot.
describe('the judgement ahead of the listing', () => {
  /** scheduler.yield, each call answered by the test. */
  function heldYields() {
    const waiting: (() => void)[] = [];
    vi.stubGlobal('scheduler', {
      yield: () =>
        new Promise<void>((resolve) => {
          waiting.push(resolve);
        }),
    });
    return async () => {
      waiting.shift()?.();
      // Let the batch that follows run.
      for (let i = 0; i < 5; i += 1) await Promise.resolve();
      return waiting.length;
    };
  }

  async function fresh() {
    vi.resetModules();
    return import('./emoji-catalog');
  }

  afterEach(() => {
    vi.unstubAllGlobals();
  });

  it('judges in batches, each after the page went first, until every emoji is judged', async () => {
    const release = heldYields();
    const asked: string[] = [];
    const catalog = await fresh();
    await catalog.loadEmojiCatalog((text) => {
      asked.push(text);
      return true;
    });
    expect(asked).toEqual([]);
    const sizes: number[] = [];
    while ((await release()) > 0) sizes.push(asked.length);
    expect(sizes.length).toBeGreaterThan(10);
    // No batch much over 150 (an emoji's skin variants go with it).
    sizes.forEach((size, i) => {
      expect(size - (sizes[i - 1] ?? 0)).toBeLessThanOrEqual(150 + 25);
    });
    expect(asked).toHaveLength(1914 + 1705);
  });

  it('stops once the listing is made', async () => {
    const release = heldYields();
    const asked: string[] = [];
    const catalog = await fresh();
    await catalog.loadEmojiCatalog((text) => {
      asked.push(text);
      return true;
    });
    await release();
    catalog.listedEmojiCatalog();
    const made = asked.length;
    expect(await release()).toBe(0);
    expect(asked.length).toBe(made);
  });

  it('does nothing ahead where the browser cannot give way', async () => {
    const asked: string[] = [];
    const catalog = await fresh();
    await catalog.loadEmojiCatalog((text) => {
      asked.push(text);
      return true;
    });
    for (let i = 0; i < 5; i += 1) await Promise.resolve();
    expect(asked).toEqual([]);
  });
});

// The load and the judgement ahead of the first open of the icon popup: when
// the page is idle after its start, with no timer (a requestIdleCallback with
// no timeout, and no setTimeout); the same batches as after a first use.
describe('the early load of the catalog', () => {
  async function fresh() {
    vi.resetModules();
    return import('./emoji-catalog');
  }

  afterEach(() => {
    vi.unstubAllGlobals();
  });

  /** requestIdleCallback held until the test lets the page be idle. */
  function heldIdle() {
    const calls: unknown[][] = [];
    const callbacks: (() => void)[] = [];
    vi.stubGlobal('requestIdleCallback', (...args: unknown[]) => {
      calls.push(args);
      callbacks.push(args[0] as () => void);
      return calls.length;
    });
    return { calls, idle: () => callbacks.shift()?.() };
  }

  it('asks for an idle moment with no timeout, and no timer', async () => {
    const { calls } = heldIdle();
    const timer = vi.spyOn(globalThis, 'setTimeout');
    const catalog = await fresh();
    catalog.loadEmojiCatalogWhenIdle();
    expect(calls).toHaveLength(1);
    expect(calls[0]).toHaveLength(1);
    expect(timer).not.toHaveBeenCalled();
  });

  it('loads nothing before the page is idle, then loads and judges ahead', async () => {
    const { idle } = heldIdle();
    const waiting: (() => void)[] = [];
    vi.stubGlobal('scheduler', {
      yield: () =>
        new Promise<void>((resolve) => {
          waiting.push(resolve);
        }),
    });
    const catalog = await fresh();
    catalog.loadEmojiCatalogWhenIdle();
    expect(catalog.isCatalogEmoji('1F600')).toBe(false);
    idle();
    await vi.waitFor(() => {
      expect(catalog.isCatalogEmoji('1F600')).toBe(true);
    });
    // The judgement ahead has begun: it waits for the page's first yield.
    await vi.waitFor(() => {
      expect(waiting.length).toBe(1);
    });
  });

  it('does nothing where the browser has no idle callback', async () => {
    const catalog = await fresh();
    expect(() => {
      catalog.loadEmojiCatalogWhenIdle();
    }).not.toThrow();
    await Promise.resolve();
    expect(catalog.isCatalogEmoji('1F600')).toBe(false);
  });

  it('posts a background task, with no delay, where the browser has postTask', async () => {
    const idle = heldIdle();
    const posted: { priority?: string; delay?: number }[] = [];
    const tasks: (() => void)[] = [];
    vi.stubGlobal('scheduler', {
      postTask: (task: () => void, options: { priority?: string; delay?: number }) => {
        posted.push(options);
        tasks.push(task);
        return Promise.resolve();
      },
    });
    const timer = vi.spyOn(globalThis, 'setTimeout');
    const catalog = await fresh();
    catalog.loadEmojiCatalogWhenIdle();
    catalog.loadEmojiCatalogWhenIdle();
    expect(posted).toEqual([{ priority: 'background' }]);
    expect(idle.calls).toHaveLength(0);
    expect(timer).not.toHaveBeenCalled();
    expect(catalog.isCatalogEmoji('1F600')).toBe(false);
    tasks[0]?.();
    await vi.waitFor(() => {
      expect(catalog.isCatalogEmoji('1F600')).toBe(true);
    });
  });

  it('asks once however often it is called', async () => {
    const { calls } = heldIdle();
    const catalog = await fresh();
    catalog.loadEmojiCatalogWhenIdle();
    catalog.loadEmojiCatalogWhenIdle();
    expect(calls).toHaveLength(1);
  });
});

// How a batch gives way: as a background-priority task, which the browser runs
// after the page's own work (React's updates included), where scheduler.yield's
// continuation would run before it. No delay, no timer.
describe('how a batch gives way to the page', () => {
  async function fresh() {
    vi.resetModules();
    return import('./emoji-catalog');
  }

  afterEach(() => {
    vi.unstubAllGlobals();
  });

  it('posts each batch as a background task with no delay, not as a yield', async () => {
    const posted: { priority?: string; delay?: number }[] = [];
    const yields = vi.fn(() => Promise.resolve());
    vi.stubGlobal('scheduler', {
      yield: yields,
      postTask: (task: () => unknown, options: { priority?: string; delay?: number }) => {
        posted.push(options);
        return Promise.resolve().then(task);
      },
    });
    const timer = vi.spyOn(globalThis, 'setTimeout');
    const catalog = await fresh();
    await catalog.loadEmojiCatalog(() => true);
    await vi.waitFor(() => {
      expect(posted.length).toBeGreaterThan(10);
    });
    expect(posted.every((options) => options.priority === 'background')).toBe(true);
    expect(posted.every((options) => options.delay === undefined)).toBe(true);
    expect(yields).not.toHaveBeenCalled();
    expect(timer).not.toHaveBeenCalled();
  });

  it('judges every emoji through background batches, none over its size', async () => {
    const asked: string[] = [];
    let batches = 0;
    vi.stubGlobal('scheduler', {
      postTask: (task: () => unknown) => {
        batches += 1;
        return Promise.resolve().then(task);
      },
    });
    const catalog = await fresh();
    await catalog.loadEmojiCatalog((text) => {
      asked.push(text);
      return true;
    });
    await vi.waitFor(() => {
      expect(asked).toHaveLength(1914 + 1705);
    });
    expect(batches).toBeGreaterThan(10);
  });

  it('stops once the listing is made, as with yields', async () => {
    const waiting: (() => void)[] = [];
    vi.stubGlobal('scheduler', {
      postTask: (task: () => unknown) =>
        new Promise<void>((resolve) => {
          waiting.push(() => {
            task();
            resolve();
          });
        }),
    });
    const asked: string[] = [];
    const catalog = await fresh();
    await catalog.loadEmojiCatalog((text) => {
      asked.push(text);
      return true;
    });
    await vi.waitFor(() => {
      expect(waiting.length).toBe(1);
    });
    waiting.shift()?.();
    for (let i = 0; i < 5; i += 1) await Promise.resolve();
    catalog.listedEmojiCatalog();
    const made = asked.length;
    waiting.shift()?.();
    for (let i = 0; i < 5; i += 1) await Promise.resolve();
    expect(waiting.length).toBe(0);
    expect(asked.length).toBe(made);
  });
});
