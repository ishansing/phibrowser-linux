// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useStoredEmojiListed } from './emoji-catalog';
import { emojiIdOf, emojiText } from './emoji-value';
import { phiIconId } from './phi-icon-value';
import { PHI_ICONS } from './phi-icons.generated';

const SHAPES = new Map(PHI_ICONS.map((icon) => [icon.id, icon]));

interface PhiIconProps {
  /** The Space's stored icon value. */
  readonly value: string;
  /** The Space's name: the fallback is its first letter. */
  readonly name: string;
}

/**
 * A Space's icon, in the text colour: a Phi icon as its 20 square SVG, a
 * stored emoji as text when this machine draws it, anything else (an older SF
 * Symbol name, an emoji not drawn here, nothing) as the first letter of the
 * name. Mac resolves a stored emoji against its filtered catalog and draws
 * the Space's default symbol for one it does not list (IconPickerSelection
 * .swift:48-53, SpacesStripView.swift:663-686): the letter is Linux's
 * default.
 */
export function PhiIcon({ value, name }: PhiIconProps) {
  const emojiId = emojiIdOf(value);
  const listed = useStoredEmojiListed(emojiId);
  const id = phiIconId(value);
  const shape = id === null ? undefined : SHAPES.get(id);
  if (shape) {
    const paths = shape.paths.map((path) => (
      <path
        key={path.d}
        d={path.d}
        fill="currentColor"
        fillRule={path.evenodd ? 'evenodd' : undefined}
        clipRule={path.evenodd ? 'evenodd' : undefined}
      />
    ));
    return (
      <svg width="20" height="20" viewBox="0 0 20 20" fill="none" aria-hidden="true">
        {shape.scaled ? <g transform="translate(2 2) scale(0.8)">{paths}</g> : paths}
      </svg>
    );
  }
  const emoji = emojiId === null || !listed ? null : emojiText(emojiId);
  if (emoji !== null) return <span className="space-emoji">{emoji}</span>;
  return <span className="space-letter">{name.slice(0, 1).toUpperCase()}</span>;
}
