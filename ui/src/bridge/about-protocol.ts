// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { AboutLink, AboutState } from '../about/host';

/**
 * The messages the About page and the client exchange over
 * chrome://phi-shell/about.html (protocol/README.md, "About window"): JSON
 * strings the framework passes on unread, each with the protocol version.
 * The client sends the name and Phi's version after the page is ready; the
 * page sends one intent at a time.
 */
export const ABOUT_PROTOCOL_VERSION = 1;

/** What the page tells the client. */
export type AboutPageMessage =
  { readonly type: 'about_close' } | { readonly type: 'about_open'; readonly text: AboutLink };

/** The JSON text of a page -> client message, version first. */
export function encodeAboutMessage(message: AboutPageMessage): string {
  return JSON.stringify({ v: ABOUT_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/**
 * The state a client message carries, or null when the message is not one
 * (not a string, not JSON, another version or type, a member missing or not
 * text). A page that cannot read a message keeps its state.
 */
export function parseAboutState(raw: unknown): AboutState | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== ABOUT_PROTOCOL_VERSION) return null;
  if (value['type'] !== 'about_state') return null;
  const { name, version, build } = value;
  if (typeof name !== 'string' || typeof version !== 'string' || typeof build !== 'string') {
    return null;
  }
  return { name, version, build };
}
