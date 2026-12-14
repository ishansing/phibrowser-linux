// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, render } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { PhiIcon } from './PhiIcon';
import { phiIconId, phiIconValue } from './phi-icon-value';
import { stubEmojiCanvas } from './test-emoji-canvas';

describe('the stored icon value (Mac IconPickerSelection.swift:15-29)', () => {
  it('is phi:phi-icon-<name> for a Phi icon', () => {
    expect(phiIconValue('mail')).toBe('phi:phi-icon-mail');
    expect(phiIconId('phi:phi-icon-mail')).toBe('mail');
    expect(phiIconId('phi:phi-icon-view-grid-add')).toBe('view-grid-add');
  });

  it('is not one for another prefix or an icon that is not in the set', () => {
    expect(phiIconId('emoji:1F600')).toBeNull();
    expect(phiIconId('phi:phi-icon-nope')).toBeNull();
    expect(phiIconId('')).toBeNull();
    expect(phiIconId('star.fill')).toBeNull();
  });
});

describe('PhiIcon', () => {
  it('draws a Phi icon as a 20 square SVG in the text colour', () => {
    const { container } = render(<PhiIcon value="phi:phi-icon-mail" name="Work" />);
    const svg = container.querySelector('svg');
    expect(svg?.getAttribute('width')).toBe('20');
    expect(svg?.getAttribute('viewBox')).toBe('0 0 20 20');
    expect(svg?.getAttribute('aria-hidden')).toBe('true');
    expect(svg?.innerHTML).toContain('currentColor');
  });

  it('falls back to the first letter of the name for a value it cannot draw', () => {
    const { container } = render(<PhiIcon value="star.fill" name="work" />);
    expect(container.querySelector('svg')).toBeNull();
    expect(container.textContent).toBe('W');
  });
});

// A stored emoji is drawn only when this machine draws it and the catalog
// lists it, as Mac resolves it against its filtered catalog
// (IconPickerSelection.swift:48-53); otherwise it is the fallback of a Space
// without a usable icon (SpacesStripView.swift:663-686).
const ROCKET = '\u{1F680}';
const SAUCER = '\u{1F6F8}';
const WAVE = '\u{1F44B}';

/** A page load of its own: the catalog module is new, with the canvas stubbed. */
async function freshPage() {
  vi.resetModules();
  stubEmojiCanvas([ROCKET]);
  const catalog = await import('./emoji-catalog');
  const { PhiIcon: Fresh } = await import('./PhiIcon');
  return { catalog, Fresh };
}

describe('PhiIcon with a stored emoji', () => {
  afterEach(() => {
    vi.unstubAllGlobals();
  });

  it('draws a listed emoji as text, a sequence too', async () => {
    const { catalog, Fresh } = await freshPage();
    await catalog.loadEmojiCatalog();
    const { container } = render(<Fresh value="emoji:1F469-200D-1F4BB" name="Work" />);
    expect(container.querySelector('.space-emoji')?.textContent).toBe('\u{1F469}\u200d\u{1F4BB}');
    expect(container.querySelector('.space-letter')).toBeNull();
  });

  it('draws an emoji the machine does not draw as the first letter of the name', async () => {
    const { catalog, Fresh } = await freshPage();
    await catalog.loadEmojiCatalog();
    const { container } = render(<Fresh value="emoji:1F680" name="work" />);
    expect(container.querySelector('.space-emoji')).toBeNull();
    expect(container.querySelector('.space-letter')?.textContent).toBe('W');
  });

  it('draws an emoji that is not in the catalog as the first letter, drawn or not', async () => {
    const { catalog, Fresh } = await freshPage();
    await catalog.loadEmojiCatalog();
    const { container } = render(<Fresh value="emoji:E000" name="work" />);
    expect(container.querySelector('.space-letter')?.textContent).toBe('W');
  });

  it('judges the one emoji before the catalog is in, without loading it', async () => {
    const { Fresh } = await freshPage();
    const drawn = render(<Fresh value="emoji:1F6F8" name="work" />);
    expect(drawn.container.querySelector('.space-emoji')?.textContent).toBe(SAUCER);
    const undrawn = render(<Fresh value="emoji:1F680" name="work" />);
    expect(undrawn.container.querySelector('.space-emoji')).toBeNull();
    expect(undrawn.container.querySelector('.space-letter')?.textContent).toBe('W');
  });

  it('turns to the letter when the catalog arrives without the emoji, and not before', async () => {
    const { catalog, Fresh } = await freshPage();
    const { container } = render(<Fresh value="emoji:E000" name="work" />);
    expect(container.querySelector('.space-emoji')).not.toBeNull();
    await act(async () => {
      await catalog.loadEmojiCatalog();
    });
    expect(container.querySelector('.space-emoji')).toBeNull();
    expect(container.querySelector('.space-letter')?.textContent).toBe('W');
  });

  it('keeps a listed emoji through the load of the catalog', async () => {
    const { catalog, Fresh } = await freshPage();
    const { container } = render(<Fresh value="emoji:1F44B" name="work" />);
    expect(container.querySelector('.space-emoji')?.textContent).toBe(WAVE);
    await act(async () => {
      await catalog.loadEmojiCatalog();
    });
    expect(container.querySelector('.space-emoji')?.textContent).toBe(WAVE);
  });
});
