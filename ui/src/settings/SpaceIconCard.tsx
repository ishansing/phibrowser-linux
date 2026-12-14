// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { IconChooser } from '../app/IconChooser';

/**
 * The icon card of the Spaces pane's detail (Mac SpacesSettingsView.swift:
 * 410-428): the icon chooser (Icon and Emoji tabs, the strip's popup's
 * picker laid out by the card's width) for the selected Space, its current
 * icon marked. A press writes at once (:421-423); what is marked is what the
 * client's last state said, and an icon changed from outside puts the
 * chooser on its tab (IconPicker.swift:104-110). The pane keys the card by
 * Space, so another Space starts with empty searches on the tab of its icon.
 * The New Space dialog holds the same card for its draft.
 */
export function SpaceIconCard({
  icon,
  onChoose,
}: {
  /** The stored value of the Space's icon. */
  readonly icon: string;
  readonly onChoose: (icon: string) => void;
}) {
  return (
    <section className="spaces-card space-icon-card">
      <IconChooser selected={icon} onSelect={onChoose} />
    </section>
  );
}
