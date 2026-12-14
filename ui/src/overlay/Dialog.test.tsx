// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenDialogMessage } from '../bridge';
import { Dialog } from './Dialog';

const CANCEL = { id: 'cancel', label: 'Cancel', isDefault: false, destructive: false };
const DELETE = { id: 'delete', label: 'Delete', isDefault: true, destructive: true };

function setup(overrides: Partial<OpenDialogMessage> = {}) {
  const dialog: OpenDialogMessage = {
    type: 'open_dialog',
    id: 9,
    title: 'Delete Space?',
    body: 'This cannot be undone.',
    buttons: [CANCEL, DELETE],
    theme: null,
    field: null,
    checkbox: null,
    ...overrides,
  };
  const onButton =
    vi.fn<(button: string, text: string | undefined, checked: boolean | undefined) => void>();
  const onDismiss = vi.fn<(reason: 'escape') => void>();
  const view = render(<Dialog dialog={dialog} onButton={onButton} onDismiss={onDismiss} />);
  return { ...view, onButton, onDismiss };
}

describe('Dialog structure', () => {
  it('is a modal alert dialog named by its title and described by its body', () => {
    setup();
    const dialog = screen.getByRole('alertdialog');
    expect(dialog.getAttribute('aria-modal')).toBe('true');
    expect(screen.getByRole('alertdialog', { name: 'Delete Space?' })).toBe(dialog);
    expect(dialog.getAttribute('aria-describedby')).toBe(
      screen.getByText('This cannot be undone.').id,
    );
  });

  it('lists the buttons in the given order and marks default and destructive', () => {
    setup();
    const buttons = screen.getAllByRole('button');
    expect(buttons.map((b) => b.textContent)).toEqual(['Cancel', 'Delete']);
    expect(buttons[0]!.dataset['kind']).toBe('secondary');
    expect(buttons[1]!.dataset['kind']).toBe('destructive');
    expect(buttons[1]!.dataset['default']).toBe('true');
  });

  it('marks a default button that is not destructive as primary', () => {
    setup({ buttons: [{ id: 'ok', label: 'OK', isDefault: true, destructive: false }] });
    expect(screen.getByRole('button', { name: 'OK' }).dataset['kind']).toBe('primary');
  });

  it('shows no body paragraph for an empty body', () => {
    setup({ body: '' });
    expect(screen.getByRole('alertdialog').getAttribute('aria-describedby')).toBeNull();
  });
});

describe('Dialog focus', () => {
  it('starts on the default button', () => {
    setup();
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Delete' }));
  });

  it('starts on the first button when none is the default', () => {
    setup({ buttons: [CANCEL, { ...DELETE, isDefault: false }] });
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Cancel' }));
  });

  it('shows the field placeholder', () => {
    setup({ field: { value: '', selectAll: true, placeholder: 'Folder Name' } });
    expect(screen.getByRole<HTMLInputElement>('textbox').placeholder).toBe('Folder Name');
  });

  it('starts in the text field, its text selected, when there is one', () => {
    setup({ field: { value: 'Work', selectAll: true } });
    const field = screen.getByRole<HTMLInputElement>('textbox');
    expect(document.activeElement).toBe(field);
    expect(field.value).toBe('Work');
    expect(field.selectionStart).toBe(0);
    expect(field.selectionEnd).toBe(4);
  });

  it('puts the caret at the end when the text is not to be selected', () => {
    setup({ field: { value: 'Work', selectAll: false } });
    const field = screen.getByRole<HTMLInputElement>('textbox');
    expect(field.selectionStart).toBe(4);
    expect(field.selectionEnd).toBe(4);
  });

  it('cycles Tab and Shift+Tab inside the dialog', () => {
    setup({ field: { value: '', selectAll: true } });
    const field = screen.getByRole('textbox');
    const cancel = screen.getByRole('button', { name: 'Cancel' });
    const del = screen.getByRole('button', { name: 'Delete' });
    const tab = (shift: boolean) =>
      fireEvent.keyDown(document.activeElement!, { key: 'Tab', shiftKey: shift });
    // The dialog moves the focus itself at the ends; the browser does it
    // between the controls.
    cancel.focus();
    del.focus();
    tab(false); // Last -> first.
    expect(document.activeElement).toBe(field);
    tab(true); // First -> last.
    expect(document.activeElement).toBe(del);
  });

  it('keeps the focus when the scrim is pressed', () => {
    const { container, onButton, onDismiss } = setup();
    const scrim = container.querySelector('.dialog-scrim')!;
    const down = new Event('pointerdown', { bubbles: true, cancelable: true });
    scrim.dispatchEvent(down);
    expect(down.defaultPrevented).toBe(true);
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Delete' }));
    expect(onButton).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it("keeps the focus when the dialog's own text is pressed", () => {
    setup();
    const down = new Event('pointerdown', { bubbles: true, cancelable: true });
    screen.getByRole('heading').dispatchEvent(down);
    expect(down.defaultPrevented).toBe(true);
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Delete' }));
  });

  it('still lets the text field take a press', () => {
    setup({ field: { value: 'Work', selectAll: true } });
    const down = new Event('pointerdown', { bubbles: true, cancelable: true });
    screen.getByRole('textbox').dispatchEvent(down);
    expect(down.defaultPrevented).toBe(false);
  });

  it('still lets a button take a press', () => {
    setup();
    const down = new Event('pointerdown', { bubbles: true, cancelable: true });
    screen.getByRole('button', { name: 'Cancel' }).dispatchEvent(down);
    expect(down.defaultPrevented).toBe(false);
  });
});

describe('Dialog answers', () => {
  it('sends the button that is clicked', () => {
    const { onButton } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(onButton).toHaveBeenCalledExactlyOnceWith('cancel', undefined, undefined);
  });

  it('presses the default button on Enter with the focus not on a button', () => {
    const { onButton } = setup({ field: { value: 'x', selectAll: true } });
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Enter' });
    expect(onButton).toHaveBeenCalledExactlyOnceWith('delete', 'x', undefined);
  });

  it('leaves Enter on a focused button to the button itself', () => {
    const { onButton } = setup();
    const event = new KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true });
    screen.getByRole('button', { name: 'Cancel' }).dispatchEvent(event);
    expect(event.defaultPrevented).toBe(false);
    expect(onButton).not.toHaveBeenCalled();
  });

  it('ignores Enter without a default button', () => {
    const { onButton } = setup({ buttons: [CANCEL], field: { value: '', selectAll: true } });
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Enter' });
    expect(onButton).not.toHaveBeenCalled();
  });

  it('ignores Enter and Escape while the input method composes', () => {
    const { onButton, onDismiss } = setup({ field: { value: '', selectAll: true } });
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Enter', isComposing: true });
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Escape', isComposing: true });
    expect(onButton).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('cancels on Escape', () => {
    const { onDismiss, onButton } = setup();
    fireEvent.keyDown(screen.getByRole('alertdialog'), { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('escape');
    expect(onButton).not.toHaveBeenCalled();
  });

  it('sends what was typed with any button', () => {
    const { onButton } = setup({ field: { value: 'Work', selectAll: true } });
    fireEvent.change(screen.getByRole('textbox'), { target: { value: 'Home' } });
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(onButton).toHaveBeenCalledExactlyOnceWith('cancel', 'Home', undefined);
  });
});

// The close-Incognito-Space confirmation's "Do not ask
// again" (Mac SpaceManager.swift:8797-8803, NSAlert's suppression button).
describe('Dialog checkbox', () => {
  const CLOSE = { id: 'close', label: 'Close', isDefault: true, destructive: false };
  const boxed = { buttons: [CANCEL, CLOSE], checkbox: { label: 'Do not ask again' } };

  it('shows the checkbox with its label, off, above the buttons', () => {
    const { container } = setup(boxed);
    const box = screen.getByRole<HTMLInputElement>('checkbox', { name: 'Do not ask again' });
    expect(box.checked).toBe(false);
    const actions = container.querySelector('.dialog-actions')!;
    expect(box.compareDocumentPosition(actions) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  it('starts on the default button, not on the checkbox', () => {
    setup(boxed);
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Close' }));
  });

  it('sends the state of the checkbox with whichever button is pressed', () => {
    const first = setup(boxed);
    fireEvent.click(screen.getByRole('checkbox'));
    fireEvent.click(screen.getByRole('button', { name: 'Close' }));
    expect(first.onButton).toHaveBeenCalledExactlyOnceWith('close', undefined, true);
    first.unmount();
    const second = setup(boxed);
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(second.onButton).toHaveBeenCalledExactlyOnceWith('cancel', undefined, false);
  });

  it('takes the checkbox into the Tab cycle, first', () => {
    setup(boxed);
    const box = screen.getByRole('checkbox');
    const close = screen.getByRole('button', { name: 'Close' });
    fireEvent.keyDown(close, { key: 'Tab' }); // Last -> first.
    expect(document.activeElement).toBe(box);
    fireEvent.keyDown(box, { key: 'Tab', shiftKey: true }); // First -> last.
    expect(document.activeElement).toBe(close);
  });

  it('leaves Space on the checkbox to the checkbox and keeps Enter for the default button', () => {
    const { onButton } = setup(boxed);
    const box = screen.getByRole('checkbox');
    box.focus();
    const space = new KeyboardEvent('keydown', { key: ' ', bubbles: true, cancelable: true });
    box.dispatchEvent(space);
    expect(space.defaultPrevented).toBe(false);
    expect(onButton).not.toHaveBeenCalled();
    fireEvent.click(box); // What the browser makes of the Space.
    fireEvent.keyDown(box, { key: 'Enter' });
    expect(onButton).toHaveBeenCalledExactlyOnceWith('close', undefined, true);
  });

  it('lets the checkbox and its label take a press', () => {
    setup(boxed);
    for (const target of [screen.getByRole('checkbox'), screen.getByText('Do not ask again')]) {
      const down = new Event('pointerdown', { bubbles: true, cancelable: true });
      target.dispatchEvent(down);
      expect(down.defaultPrevented).toBe(false);
    }
  });
});

describe('Dialog accent', () => {
  const OK = { id: 'ok', label: 'OK', isDefault: true, destructive: false };

  it('gives the default non-destructive button the colours of the Space\u2019s theme', () => {
    const { container } = setup({ buttons: [CANCEL, OK], theme: 'coral' });
    const panel = container.querySelector<HTMLElement>('.dialog')!;
    expect(panel.style.getPropertyValue('--dialog-accent-light')).toBe('#D95757');
    expect(panel.style.getPropertyValue('--dialog-accent-dark')).toBe('#9C3E3E');
  });

  it('takes the default theme for a Space with none pinned (theme "")', () => {
    const { container } = setup({ buttons: [CANCEL, OK], theme: '' });
    const panel = container.querySelector<HTMLElement>('.dialog')!;
    expect(panel.style.getPropertyValue('--dialog-accent-light')).toBe('#3AA4D5');
  });

  it('leaves the page\u2019s own colour when no theme was sent', () => {
    const { container } = setup({ buttons: [CANCEL, OK], theme: null });
    const panel = container.querySelector<HTMLElement>('.dialog')!;
    expect(panel.style.getPropertyValue('--dialog-accent-light')).toBe('');
  });
});
