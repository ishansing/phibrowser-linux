// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { PhiIcon } from './PhiIcon';
import { phiIconId, phiIconValue } from './phi-icon-value';
import type { PhiIconShape } from './phi-icons.generated';

export interface IconCellsProps {
  readonly icons: readonly PhiIconShape[];
  /** The stored value shown selected; a numbered value of an older release marks its icon. */
  readonly selected: string;
  readonly onSelect: (value: string) => void;
}

/**
 * One button per icon, the selected one pressed (Mac IconPickerGridButton,
 * IconPicker.swift:614-660): the Icon grid of the overlay's icon picker
 * and of the page's icon chooser (IconChooser).
 */
export function IconCells({ icons, selected, onSelect }: IconCellsProps) {
  const chosen = phiIconId(selected);
  return (
    <>
      {icons.map((icon) => {
        const value = phiIconValue(icon.id);
        return (
          <button
            key={icon.id}
            type="button"
            className="icon-cell"
            aria-label={icon.label}
            aria-pressed={icon.id === chosen}
            onClick={() => {
              onSelect(value);
            }}
          >
            <PhiIcon value={value} name={icon.label} />
          </button>
        );
      })}
    </>
  );
}
