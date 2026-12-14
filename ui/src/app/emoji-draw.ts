// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** Whether this machine draws the emoji `text` well. */
export type EmojiJudgement = (text: string) => boolean;

/** What the judgement uses of a 2D canvas context. */
export interface EmojiCanvas {
  font: string;
  measureText(text: string): { readonly width: number };
  clearRect(x: number, y: number, w: number, h: number): void;
  fillText(text: string, x: number, y: number): void;
  getImageData(x: number, y: number, w: number, h: number): { readonly data: Uint8ClampedArray };
}

// Mac EmojiRuntimeSupportDetector (EmojiCatalog.swift:145-155): the three
// tag-sequence flags it takes, the 64 point canvas and the colour pixel rule.
const TAG_FLAGS: ReadonlySet<string> = new Set([
  '\u{1F3F4}\u{E0067}\u{E0062}\u{E0065}\u{E006E}\u{E0067}\u{E007F}',
  '\u{1F3F4}\u{E0067}\u{E0062}\u{E0073}\u{E0063}\u{E0074}\u{E007F}',
  '\u{1F3F4}\u{E0067}\u{E0062}\u{E0077}\u{E006C}\u{E0073}\u{E007F}',
]);
const SIZE = 64;
const ALPHA_THRESHOLD = 8;
const COLOUR_THRESHOLD = 8;
const MIN_COLOUR_PIXELS = 8;
// Mac measures in the 16 point system UI font (:161); the page's is system-ui.
const FONT = '16px system-ui, sans-serif';
const FACE = '\u{1F600}';

/**
 * `text` as the page draws an emoji icon, with font-variant-emoji: emoji: a
 * canvas has no such property, so a single code point gets the emoji
 * variation selector, which a canvas honours alike (measured on the build
 * host for every catalog emoji, sequences included); a sequence is left as
 * it is, a selector inside it would break it.
 */
function presented(text: string): string {
  const points = Array.from(text);
  return points.length === 1 ? `${text}\uFE0F` : text;
}

function hasTags(text: string): boolean {
  return /[\u{E0020}-\u{E007F}]/u.test(text);
}

/** Pixels drawn in colour: alpha over 8 and, premultiplied as Mac's, a channel over 8 (:272-286). */
function colourPixels(data: Uint8ClampedArray): number {
  let count = 0;
  for (let i = 0; i + 3 < data.length; i += 4) {
    const alpha = data[i + 3] ?? 0;
    if (alpha <= ALPHA_THRESHOLD) continue;
    const channel = Math.max(data[i] ?? 0, data[i + 1] ?? 0, data[i + 2] ?? 0);
    if ((channel * alpha) / 255 > COLOUR_THRESHOLD) count += 1;
  }
  return count;
}

/**
 * Mac supportsEmoji (EmojiCatalog.swift:168-200) as a page can measure it,
 * on the text as the page presents it (presented): a tag sequence only if
 * one of the three flags (:171-174; Mac's "one glyph" for it, :183, cannot
 * be measured here, the width stands for it); one cell wide, its advance
 * over 0 and at most 1.25 times the grinning face's (:184, :290-294); and
 * drawn in colour, at least 8 coloured pixels when drawn in
 * black on a 64 square (Mac asks this of flags, :185-187, :230-288). The
 * last stands for what a page cannot ask, the font of each run and its glyph
 * ids (:202-228): a fallback box or a black and white glyph drawn in black
 * has no coloured pixel, so it is refused as Mac refuses a run without Apple
 * Color Emoji.
 */
export function judgeEmojiOn(canvas: EmojiCanvas, text: string): boolean {
  if (text === '') return false;
  if (hasTags(text) && !TAG_FLAGS.has(text)) return false;
  canvas.font = FONT;
  const shown = presented(text);
  const cell = canvas.measureText(presented(FACE)).width;
  const width = canvas.measureText(shown).width;
  if (!(cell > 0) || !(width > 0) || width > cell * 1.25) return false;
  canvas.clearRect(0, 0, SIZE, SIZE);
  canvas.fillText(shown, SIZE / 2, SIZE / 2);
  return colourPixels(canvas.getImageData(0, 0, SIZE, SIZE).data) >= MIN_COLOUR_PIXELS;
}

/** A judgement on the canvas `open` gives (null: nothing passes), each text judged once. */
export function makeEmojiJudgement(open: () => EmojiCanvas | null): EmojiJudgement {
  const known = new Map<string, boolean>();
  let canvas: EmojiCanvas | null = null;
  let opened = false;
  return (text) => {
    const memo = known.get(text);
    if (memo !== undefined) return memo;
    if (!opened) {
      canvas = open();
      opened = true;
    }
    const answer = canvas !== null && judgeEmojiOn(canvas, text);
    known.set(text, answer);
    return answer;
  };
}

function openCanvas(): EmojiCanvas | null {
  if (typeof OffscreenCanvas === 'undefined') return null;
  const context = new OffscreenCanvas(SIZE, SIZE).getContext('2d', { willReadFrequently: true });
  if (context === null) return null;
  context.fillStyle = '#000';
  context.textAlign = 'center';
  context.textBaseline = 'middle';
  return context;
}

/**
 * This page's judgement: synchronous, each text measured once per page load
 * (the canvas is made at the first call). Nothing passes without a canvas.
 */
export const drawsEmoji: EmojiJudgement = makeEmojiJudgement(openCanvas);
