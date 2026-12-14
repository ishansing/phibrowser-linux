// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The selected cell of the icon chooser on the Settings page: the chooser
// sits on a card of the same white as Mac's selected cell, so the page marks
// it with its accent instead (Windows phi_icon_picker.cc:322-324).

import { describe, expect, it } from 'vitest';

import chooserCss from '../app/icon-chooser.css?raw';
import { styleValue } from '../shared/appearance-test-helpers';
import settings from './settings.css?raw';

// The page loads the shared sheet's rules and its own.
const css = `${chooserCss}\n${settings}`;

function selectedCell(): Element {
  const card = document.createElement('section');
  card.className = 'spaces-card space-icon-card';
  const chooser = card.appendChild(document.createElement('div'));
  chooser.className = 'icon-chooser';
  const cell = chooser.appendChild(document.createElement('button'));
  cell.className = 'icon-cell';
  cell.setAttribute('aria-pressed', 'true');
  // Attached, so that the tokens of :root reach it.
  document.body.replaceChildren(card);
  return cell;
}

describe("the selected cell of Settings' icon chooser", () => {
  it.each(['light', 'dark'] as const)('is marked with the accent (%s)', (appearance) => {
    const cell = selectedCell();
    expect(styleValue(css, cell, 'background', appearance)).toBe(
      'color-mix(in srgb, #3a6ff8 15%, transparent)',
    );
    expect(styleValue(css, cell, 'box-shadow', appearance)).toBe('inset 0 0 0 1px #3a6ff8');
  });
});
