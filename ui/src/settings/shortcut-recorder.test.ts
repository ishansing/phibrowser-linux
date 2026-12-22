// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Expectation sources: Mac Preferences/Shortcuts/Shortcuts.swift :378-413
// (what is recorded), :606-618 (F1 to F20, a character that types),
// ShortcutsViewModel.swift :413-435 (the preview, the two messages).
import { describe, expect, it } from 'vitest';
import { actionOfEvent, actionOfTakenKey } from './shortcut-recorder';

const press = (keyCode: number, key: string, init: KeyboardEventInit = {}) =>
  // eslint-disable-next-line @typescript-eslint/no-deprecated
  actionOfEvent(new KeyboardEvent('keydown', { key, keyCode, ...init }));
const recorded = (vk: number, mods: { ctrl?: true; shift?: true; alt?: true } = {}) => ({
  kind: 'key',
  key: { vk, ctrl: false, shift: false, alt: false, ...mods },
});
const IGNORED = { kind: 'ignore' };
const UNSUPPORTED = { kind: 'unsupported', reason: 'modifier' };

describe('a key while recording', () => {
  it('is ignored with Super, AltGr, a composition or as a repeat', () => {
    expect(press(84, 't', { ctrlKey: true, metaKey: true })).toEqual(IGNORED);
    expect(press(84, 't', { ctrlKey: true, altKey: true, modifierAltGraph: true })).toEqual(
      IGNORED,
    );
    expect(press(84, 't', { ctrlKey: true, isComposing: true })).toEqual(IGNORED);
    expect(press(229, 'Process', { ctrlKey: true })).toEqual(IGNORED);
    expect(press(84, 't', { ctrlKey: true, repeat: true })).toEqual(IGNORED);
  });

  it('is ignored when it has no code a shortcut can hold', () => {
    expect(press(0, 'Unidentified', { ctrlKey: true })).toEqual(IGNORED);
    expect(press(255, 'x', { ctrlKey: true })).toEqual(IGNORED);
    for (const own of [91, 92, 93]) {
      expect(press(own, 'ContextMenu', { ctrlKey: true })).toEqual(IGNORED);
    }
  });

  it('is only previewed when it is a modifier', () => {
    expect(press(16, 'Shift', { shiftKey: true })).toEqual({ kind: 'modifiers' });
    expect(press(17, 'Control', { ctrlKey: true })).toEqual({ kind: 'modifiers' });
    expect(press(18, 'Alt', { altKey: true })).toEqual({ kind: 'modifiers' });
  });

  it('cancels as bare Escape and clears as bare Backspace', () => {
    expect(press(27, 'Escape')).toEqual({ kind: 'cancel' });
    expect(press(8, 'Backspace')).toEqual({ kind: 'clear' });
    expect(press(8, 'Backspace', { ctrlKey: true })).toEqual(recorded(8, { ctrl: true }));
  });

  it('wants Ctrl for Escape with a modifier', () => {
    const escape = { kind: 'unsupported', reason: 'escape' };
    expect(press(27, 'Escape', { shiftKey: true })).toEqual(escape);
    expect(press(27, 'Escape', { altKey: true })).toEqual(escape);
    expect(press(27, 'Escape', { ctrlKey: true })).toEqual(recorded(27, { ctrl: true }));
  });

  it('wants a modifier unless it is F1 to F20', () => {
    expect(press(65, 'a')).toEqual(UNSUPPORTED);
    expect(press(46, 'Delete')).toEqual(UNSUPPORTED);
    expect(press(37, 'ArrowLeft')).toEqual(UNSUPPORTED);
    expect(press(112, 'F1')).toEqual(recorded(112));
    expect(press(131, 'F20')).toEqual(recorded(131));
    expect(press(132, 'F21')).toEqual(UNSUPPORTED);
  });

  it('wants more than Shift for a key that types', () => {
    expect(press(65, 'A', { shiftKey: true })).toEqual(UNSUPPORTED);
    expect(press(32, ' ', { shiftKey: true })).toEqual(UNSUPPORTED);
    // A dead key has no character of its own yet.
    expect(press(222, 'Dead', { shiftKey: true })).toEqual(UNSUPPORTED);
    expect(press(116, 'F5', { shiftKey: true })).toEqual(recorded(116, { shift: true }));
    expect(press(37, 'ArrowLeft', { shiftKey: true })).toEqual(recorded(37, { shift: true }));
  });

  it('is recorded with Ctrl or Alt', () => {
    expect(press(49, '1', { altKey: true })).toEqual(recorded(49, { alt: true }));
    expect(press(84, 'T', { ctrlKey: true, shiftKey: true })).toEqual(
      recorded(84, { ctrl: true, shift: true }),
    );
  });
});

describe('a key the window took', () => {
  it('follows the same rules', () => {
    const key = (vk: number, mods: object = {}) =>
      actionOfTakenKey({ vk, ctrl: false, shift: false, alt: false, ...mods });
    expect(key(87, { ctrl: true })).toEqual(recorded(87, { ctrl: true }));
    expect(key(116)).toEqual(recorded(116));
    expect(key(116, { shift: true })).toEqual(recorded(116, { shift: true }));
    expect(key(65, { shift: true })).toEqual(UNSUPPORTED);
    expect(key(190, { shift: true })).toEqual(UNSUPPORTED);
    expect(key(27, { alt: true })).toEqual({ kind: 'unsupported', reason: 'escape' });
  });
});
