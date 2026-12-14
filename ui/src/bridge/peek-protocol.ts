// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The messages the Peek backdrop (chrome://phi-shell/peek.html, a page panel
 * under a Peek card) and the client exchange (protocol/README.md, "Peek
 * backdrop"): JSON strings the framework passes on unread, each with the
 * protocol version. The client's side is client/peek.cc with its JSON in
 * client/shell_json.cc.
 */
export const PEEK_PROTOCOL_VERSION = 1;

/** A rectangle in whole DIPs, in the backdrop's own coordinates. */
export interface PeekRect {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** The card's width setting (Mac PeekPanelSize, PhiPreferences.swift:75-91). */
export type PeekSize = 'large' | 'medium' | 'small';

/**
 * Where the card and the control strip are (`peek_layout`), and the theme of
 * the opener's Space the strip is drawn in (its id; "" when none is pinned).
 */
export interface PeekLayout {
  readonly card: PeekRect;
  readonly strip: PeekRect;
  readonly size: PeekSize;
  readonly theme: string;
}

/**
 * What the page tells the client: a press beside the card, the strip's
 * Close, Open as Tab and Open as Split View, and a press on the strip that
 * took the keyboard from the card without acting (the card is to have it
 * back).
 */
export interface PeekPageMessage {
  readonly type:
    'peek_outside' | 'peek_close' | 'peek_open_tab' | 'peek_open_split' | 'peek_focus_card';
}

/** The JSON text of a page -> client message, version first. */
export function encodePeekMessage(message: PeekPageMessage): string {
  return JSON.stringify({ v: PEEK_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function parseRect(value: unknown): PeekRect | null {
  if (!isRecord(value)) return null;
  const { x, y, width, height } = value;
  if (
    typeof x !== 'number' ||
    typeof y !== 'number' ||
    typeof width !== 'number' ||
    typeof height !== 'number'
  ) {
    return null;
  }
  return { x, y, width, height };
}

function isSize(value: unknown): value is PeekSize {
  return value === 'large' || value === 'medium' || value === 'small';
}

/**
 * The layout a client message carries, or null when the message is not one
 * (not a string, not JSON, another version or type, a member missing or of
 * another kind). A page that cannot read a message keeps the layout it had.
 */
export function parsePeekLayout(raw: unknown): PeekLayout | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== PEEK_PROTOCOL_VERSION) return null;
  if (value['type'] !== 'peek_layout') return null;
  const card = parseRect(value['card']);
  const strip = parseRect(value['strip']);
  const size = value['size'];
  const theme = value['theme'];
  if (!card || !strip || !isSize(size) || typeof theme !== 'string') return null;
  return { card, strip, size, theme };
}
