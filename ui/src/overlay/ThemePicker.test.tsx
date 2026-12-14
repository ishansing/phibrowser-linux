// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Edit Theme strip in the overlay (the eight built-in themes
// moved, not redesigned).
import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenThemePickerPanelMessage } from '../bridge';
import { THEMES } from '../app/themes';
import { ThemePicker } from './ThemePicker';
import source from './ThemePicker.tsx?raw';

const PICKER: OpenThemePickerPanelMessage = {
  type: 'open_theme_picker_panel',
  id: 23,
  x: 55,
  y: 66,
  selected: 'mint',
};

function setup(picker = PICKER) {
  const onChoose = vi.fn<(theme: string) => void>();
  const onDismiss = vi.fn<(reason: 'escape') => void>();
  render(
    <ThemePicker
      picker={picker}
      origin={{ x: 10, y: 44 }}
      onChoose={onChoose}
      onDismiss={onDismiss}
    />,
  );
  const dialog = screen.getByRole('dialog', { name: 'Edit theme' });
  const swatches = () => within(dialog).getAllByRole('button');
  return { dialog, swatches, onChoose, onDismiss };
}

describe('the theme strip', () => {
  it('sits at its place in the page', () => {
    const { dialog } = setup();
    expect(dialog.style.left).toBe('45px');
    expect(dialog.style.top).toBe('22px');
    expect(dialog.className).toBe('theme-picker-panel');
    expect(dialog.dataset['clientX']).toBe('55');
    expect(dialog.dataset['clientY']).toBe('66');
  });

  it('has the eight built-in themes as swatches, in the table\u2019s order', () => {
    const { swatches } = setup();
    expect(swatches().map((swatch) => swatch.getAttribute('aria-label'))).toEqual(
      THEMES.map((theme) => theme.name),
    );
    expect(swatches()).toHaveLength(8);
  });

  it('names the swatch group Color', () => {
    const { dialog } = setup();
    expect(within(dialog).getByRole('group', { name: 'Color' })).toBeTruthy();
  });

  it('paints each swatch from the one table the shell page uses', () => {
    const { swatches } = setup();
    swatches().forEach((swatch, index) => {
      const theme = THEMES[index];
      expect(theme).toBeDefined();
      expect(swatch.style.getPropertyValue('--swatch-light')).toBe(theme?.overlay.light);
      expect(swatch.style.getPropertyValue('--swatch-dark')).toBe(theme?.overlay.dark);
    });
  });

  it('keeps no colour of its own: the values come from themes.ts', () => {
    expect(source).toContain("from '../app/themes'");
    expect(source).not.toMatch(/#[0-9a-fA-F]{6}\b/);
  });

  it('shows the Space\u2019s theme selected, and the default theme\u2019s when it has none', () => {
    const { swatches } = setup();
    const pressed = swatches().filter((s) => s.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((s) => s.getAttribute('aria-label'))).toEqual(['Mint']);
  });

  it.each(['', 'nope'])('shows the default theme selected for "%s"', (selected) => {
    const { swatches } = setup({ ...PICKER, selected });
    const pressed = swatches().filter((s) => s.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((s) => s.getAttribute('aria-label'))).toEqual(['Pure']);
  });

  it('has the keyboard on the selected swatch when it opens', () => {
    const { swatches } = setup();
    expect(document.activeElement).toBe(swatches()[1]);
    expect(document.activeElement?.getAttribute('aria-label')).toBe('Mint');
  });

  it('has the keyboard on the default swatch when the Space has no theme', () => {
    const { swatches } = setup({ ...PICKER, selected: '' });
    expect(document.activeElement).toBe(swatches()[0]);
  });

  it('moves the keyboard with the arrow keys, not past the ends', () => {
    const { swatches } = setup();
    fireEvent.keyDown(swatches()[1]!, { key: 'ArrowRight' });
    expect(document.activeElement).toBe(swatches()[2]);
    fireEvent.keyDown(swatches()[2]!, { key: 'ArrowLeft' });
    fireEvent.keyDown(swatches()[1]!, { key: 'ArrowLeft' });
    expect(document.activeElement).toBe(swatches()[0]);
    fireEvent.keyDown(swatches()[0]!, { key: 'ArrowLeft' });
    expect(document.activeElement).toBe(swatches()[0]);
    const last = swatches()[7]!;
    last.focus();
    fireEvent.keyDown(last, { key: 'ArrowRight' });
    expect(document.activeElement).toBe(last);
  });

  it('sends the theme of the swatch pressed', () => {
    const { swatches, onChoose, onDismiss } = setup();
    fireEvent.click(within(screen.getByRole('dialog')).getByRole('button', { name: 'Coral' }));
    expect(onChoose).toHaveBeenCalledTimes(1);
    expect(onChoose).toHaveBeenCalledWith('coral');
    expect(onDismiss).not.toHaveBeenCalled();
    expect(swatches()).toHaveLength(8);
  });

  it('sends the swatch that has the keyboard on Enter', () => {
    const { swatches, onChoose } = setup();
    const target = swatches()[5]!;
    target.focus();
    // A button's Enter is a click in a browser; jsdom needs the click.
    fireEvent.keyDown(target, { key: 'Enter' });
    fireEvent.click(target);
    expect(onChoose).toHaveBeenCalledWith('petal');
  });

  it('sends dismiss on Escape, but not while an input method composes', () => {
    const { swatches, onDismiss } = setup();
    fireEvent.keyDown(swatches()[1]!, { key: 'Escape', isComposing: true });
    expect(onDismiss).not.toHaveBeenCalled();
    fireEvent.keyDown(swatches()[1]!, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledTimes(1);
    expect(onDismiss).toHaveBeenCalledWith('escape');
  });
});
