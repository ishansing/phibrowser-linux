// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId, type ReactNode } from 'react';

/**
 * A switch with its title and, under the title, the sentence that explains
 * it, as one row (Windows AddToggleRow, phi_settings_window.cc:1939-1947: the
 * description belongs to the row; Mac DeveloperSettingsView.swift).
 */
export function ToggleRow({
  title,
  description,
  on,
  disabled = false,
  extra,
  onChange,
}: {
  readonly title: string;
  readonly description?: string | undefined;
  readonly on: boolean;
  /**
   * Drawn at 0.4 opacity, takes no press and no key (Mac's disabled rows,
   * NavigationsSettingsView.swift:127-128).
   */
  readonly disabled?: boolean;
  /** Another control of the row, before the switch; it is given the id of the row's title. */
  readonly extra?: (titleId: string) => ReactNode;
  /** Called with the value the press asks for. */
  readonly onChange: (on: boolean) => void;
}) {
  const titleId = useId();
  const descriptionId = useId();
  return (
    <div className={disabled ? 'row toggle-row row-disabled' : 'row toggle-row'}>
      <div className="toggle-text">
        <span id={titleId} className="row-title">
          {title}
        </span>
        {description !== undefined && (
          <span id={descriptionId} className="hint">
            {description}
          </span>
        )}
      </div>
      {extra?.(titleId)}
      <button
        type="button"
        role="switch"
        className="switch"
        aria-checked={on}
        aria-labelledby={titleId}
        aria-describedby={description === undefined ? undefined : descriptionId}
        disabled={disabled}
        onClick={() => {
          onChange(!on);
        }}
      >
        <span className="switch-knob" />
      </button>
    </div>
  );
}
