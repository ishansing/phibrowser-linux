// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What a key press does while the Shortcuts pane records (Mac
// Shortcuts.swift:378-413 recordingKey and recordingAction, with Ctrl for
// Command and Alt for Option; Super is not recorded).
import type { ShortcutKey } from './host';

export type RecorderAction =
  | { readonly kind: 'ignore' }
  /** A modifier key alone: only the preview changes. */
  | { readonly kind: 'modifiers' }
  | { readonly kind: 'cancel' }
  | { readonly kind: 'clear' }
  | { readonly kind: 'unsupported'; readonly reason: 'escape' | 'modifier' }
  | { readonly kind: 'key'; readonly key: ShortcutKey };

const BACKSPACE = 8;
const ESCAPE = 27;
/** F1 to F20 (Mac isStandardFunctionKey, :606-609). */
const isFunctionKey = (vk: number) => vk >= 112 && vk <= 131;
/** Shift, Ctrl, Alt. */
const isModifier = (vk: number) => vk >= 16 && vk <= 18;
/**
 * A code no shortcut can hold: none, out of range, an input method's, the
 * Super and menu keys, a left or right modifier.
 */
const hasNoShortcut = (vk: number) =>
  vk < 1 || vk > 254 || vk === 229 || (vk >= 91 && vk <= 93) || (vk >= 160 && vk <= 165);

/**
 * True for the code of a key that types a character: letters, digits, space,
 * the number pad, punctuation. For a key without its text (one the window
 * took, a dead key); the client's own check uses the same codes.
 */
function typesCharacter(vk: number): boolean {
  return (
    vk === 32 ||
    (vk >= 48 && vk <= 57) ||
    (vk >= 65 && vk <= 90) ||
    (vk >= 96 && vk <= 111) ||
    (vk >= 186 && vk <= 192) ||
    (vk >= 219 && vk <= 223) ||
    vk === 226
  );
}

function actionOf(key: ShortcutKey, types: boolean): RecorderAction {
  const { vk, ctrl, shift, alt } = key;
  const bare = !ctrl && !shift && !alt;
  if (vk === ESCAPE && bare) return { kind: 'cancel' };
  if (vk === BACKSPACE && bare) return { kind: 'clear' };
  if (vk === ESCAPE && !ctrl) return { kind: 'unsupported', reason: 'escape' };
  if ((bare && !isFunctionKey(vk)) || (shift && !ctrl && !alt && types)) {
    return { kind: 'unsupported', reason: 'modifier' };
  }
  return { kind: 'key', key };
}

/** What a keydown the page got does. */
export function actionOfEvent(event: KeyboardEvent): RecorderAction {
  // The key's code is what the client gets for the same press.
  // eslint-disable-next-line @typescript-eslint/no-deprecated
  const vk = event.keyCode;
  if (
    event.metaKey ||
    event.getModifierState('AltGraph') ||
    event.isComposing ||
    event.repeat ||
    hasNoShortcut(vk)
  ) {
    return { kind: 'ignore' };
  }
  if (isModifier(vk)) return { kind: 'modifiers' };
  const key = { vk, ctrl: event.ctrlKey, shift: event.shiftKey, alt: event.altKey };
  return actionOf(key, event.key.length === 1 || typesCharacter(vk));
}

/** What a key the window took before the page saw it does (never Super or AltGr). */
export function actionOfTakenKey(key: ShortcutKey): RecorderAction {
  return actionOf(key, typesCharacter(key.vk));
}
