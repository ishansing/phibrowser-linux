// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Whether this machine draws an emoji well: Mac
// EmojiRuntimeSupportDetector (EmojiCatalog.swift:145-334), measured in a
// canvas. The canvas is faked: what each text measures and which pixels it
// leaves.
import { describe, expect, it } from 'vitest';
import { judgeEmojiOn, makeEmojiJudgement, type EmojiCanvas } from './emoji-draw';

const FACE = '\u{1F600}';
const ENGLAND = '\u{1F3F4}\u{E0067}\u{E0062}\u{E0065}\u{E006E}\u{E0067}\u{E007F}';
const UNKNOWN_TAGS = '\u{1F3F4}\u{E0061}\u{E0061}\u{E007F}';

interface Drawn {
  readonly width: number;
  /** Pixels left by fillText in black: [r, g, b, a] each. */
  readonly pixels: readonly (readonly [number, number, number, number])[];
}

const SUN = '\u2600';
const CLOUD = '\u2601';
const UMBRELLA = '\u2602';

const COLOUR: Drawn['pixels'] = Array.from({ length: 8 }, () => [200, 120, 0, 255] as const);

/** A canvas where each text draws as `drawn` says; anything else as nothing. */
function fakeCanvas(drawn: Record<string, Drawn>) {
  const calls = { fillText: [] as string[], measureText: [] as string[], font: [] as string[] };
  let last: string | null = null;
  // A text keyed bare stands for its presented form too (the selector the
  // judgement adds to a single code point), unless that is keyed itself.
  const look = (text: string) => drawn[text] ?? drawn[text.replace(/\uFE0F$/u, '')];
  const canvas: EmojiCanvas = {
    set font(value: string) {
      calls.font.push(value);
    },
    measureText(text: string) {
      calls.measureText.push(text);
      return { width: look(text)?.width ?? 0 };
    },
    clearRect() {
      last = null;
    },
    fillText(text: string) {
      calls.fillText.push(text);
      last = text;
    },
    getImageData(_x: number, _y: number, w: number, h: number) {
      const data = new Uint8ClampedArray(w * h * 4);
      (last === null ? [] : (look(last)?.pixels ?? [])).forEach((px, i) => {
        data.set(px, i * 4);
      });
      return { data };
    },
  };
  return { canvas, calls };
}

describe('judgeEmojiOn', () => {
  it('passes an emoji one cell wide with colour pixels, measured at 16px in the UI font', () => {
    const { canvas, calls } = fakeCanvas({ [FACE]: { width: 20, pixels: COLOUR } });
    expect(judgeEmojiOn(canvas, FACE)).toBe(true);
    expect(calls.font.at(-1)).toBe('16px system-ui, sans-serif');
  });

  it('refuses one wider than 1.25 times the grinning face (Mac :290-294)', () => {
    const { canvas } = fakeCanvas({
      [FACE]: { width: 20, pixels: COLOUR },
      '\u{1F469}\u{200D}\u{1F4BB}': { width: 25.5, pixels: COLOUR },
      '\u{1F469}\u{200D}\u{1F52C}': { width: 25, pixels: COLOUR },
    });
    expect(judgeEmojiOn(canvas, '\u{1F469}\u{200D}\u{1F4BB}')).toBe(false);
    expect(judgeEmojiOn(canvas, '\u{1F469}\u{200D}\u{1F52C}')).toBe(true);
  });

  it('refuses a text that measures nothing, and everything when the face measures nothing', () => {
    expect(
      judgeEmojiOn(fakeCanvas({ [FACE]: { width: 20, pixels: COLOUR } }).canvas, '\u{1FAE9}'),
    ).toBe(false);
    const { canvas } = fakeCanvas({ '\u{1F680}': { width: 20, pixels: COLOUR } });
    expect(judgeEmojiOn(canvas, '\u{1F680}')).toBe(false);
  });

  it('refuses a black drawing: a box or a black and white glyph has no colour pixels (Mac :272-286)', () => {
    const black = Array.from({ length: 50 }, () => [0, 0, 0, 255] as const);
    const faint = Array.from({ length: 50 }, () => [255, 0, 0, 8] as const);
    const seven = COLOUR.slice(0, 7);
    const { canvas } = fakeCanvas({
      [FACE]: { width: 20, pixels: COLOUR },
      [SUN]: { width: 20, pixels: black },
      [CLOUD]: { width: 20, pixels: faint },
      [UMBRELLA]: { width: 20, pixels: seven },
    });
    expect(judgeEmojiOn(canvas, SUN)).toBe(false);
    expect(judgeEmojiOn(canvas, CLOUD)).toBe(false);
    expect(judgeEmojiOn(canvas, UMBRELLA)).toBe(false);
  });

  it('takes of the tag sequences only the three flags of Mac (:146-150), others not even drawn', () => {
    const { canvas, calls } = fakeCanvas({
      [FACE]: { width: 20, pixels: COLOUR },
      [ENGLAND]: { width: 20, pixels: COLOUR },
      [UNKNOWN_TAGS]: { width: 20, pixels: COLOUR },
    });
    expect(judgeEmojiOn(canvas, ENGLAND)).toBe(true);
    expect(judgeEmojiOn(canvas, UNKNOWN_TAGS)).toBe(false);
    expect(calls.fillText).not.toContain(UNKNOWN_TAGS);
  });

  it('judges a single code point as the page draws it, with emoji presentation (U+FE0F), a sequence as it is', () => {
    // The page draws emoji icons with font-variant-emoji: emoji; a canvas
    // has no such property, and a variation selector does the same there.
    const VS = '\uFE0F';
    const KEYCAP = '#\uFE0F\u20E3';
    const { canvas, calls } = fakeCanvas({
      [FACE + VS]: { width: 20, pixels: COLOUR },
      [SUN + VS]: { width: 20, pixels: COLOUR },
      [KEYCAP]: { width: 20, pixels: COLOUR },
      // Without the selector: a black and white glyph of the page's font.
      [SUN]: { width: 16, pixels: [] },
    });
    expect(judgeEmojiOn(canvas, SUN)).toBe(true);
    expect(judgeEmojiOn(canvas, KEYCAP)).toBe(true);
    expect(calls.fillText).toEqual([SUN + VS, KEYCAP]);
    expect(calls.measureText).not.toContain(SUN);
    expect(calls.measureText).not.toContain(FACE);
  });

  it('refuses the empty text', () => {
    expect(judgeEmojiOn(fakeCanvas({ [FACE]: { width: 20, pixels: COLOUR } }).canvas, '')).toBe(
      false,
    );
  });
});

describe('makeEmojiJudgement', () => {
  it('answers each text once and from memory afterwards, synchronously', () => {
    const { canvas, calls } = fakeCanvas({ [FACE]: { width: 20, pixels: COLOUR } });
    const draws = makeEmojiJudgement(() => canvas);
    expect(draws(FACE)).toBe(true);
    expect(draws('\u{1F680}')).toBe(false);
    const drawn = calls.fillText.length;
    expect(draws(FACE)).toBe(true);
    expect(draws('\u{1F680}')).toBe(false);
    expect(calls.fillText.length).toBe(drawn);
  });

  it('passes nothing where there is no canvas, and tries to make one once', () => {
    let opened = 0;
    const draws = makeEmojiJudgement(() => {
      opened += 1;
      return null;
    });
    expect(draws(FACE)).toBe(false);
    expect(draws('\u{1F680}')).toBe(false);
    expect(opened).toBe(1);
  });
});
