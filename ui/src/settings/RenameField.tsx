// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef } from 'react';

/** The pencil of the toolbar (Mac ProfilesSettingsView.swift:106-109, SF Symbol "pencil"). */
export function PencilIcon() {
  return (
    <svg width="14" height="14" viewBox="0 0 16 16" aria-hidden="true">
      <path
        d="M11.5 1.8l2.7 2.7-8.6 8.6-3.6.9.9-3.6z"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.3"
        strokeLinejoin="round"
      />
    </svg>
  );
}

/**
 * The name field of a row being renamed, in the Profiles and Spaces panes
 * (Mac InlineRenameField.swift:9-18, :118-139): it takes the keyboard with
 * all of the name selected; Return asks `onSubmit`, which says whether the
 * edit is over; Escape and losing the keyboard (a press outside, Tab) give
 * up. `initial` names the edit: a new one selects the name again.
 */
export function RenameField({
  initial,
  label,
  draft,
  onDraft,
  onSubmit,
  onCancel,
}: {
  readonly initial: string;
  readonly label: string;
  readonly draft: string;
  readonly onDraft: (text: string) => void;
  readonly onSubmit: () => void;
  readonly onCancel: (refocusList: boolean) => void;
}) {
  const input = useRef<HTMLInputElement>(null);
  useEffect(() => {
    input.current?.focus();
    input.current?.select();
  }, [initial]);
  return (
    <input
      ref={input}
      type="text"
      className="text-field profile-rename"
      value={draft}
      aria-label={label}
      onChange={(event) => {
        onDraft(event.target.value);
      }}
      onKeyDown={(event) => {
        if (event.key === 'Enter') {
          event.preventDefault();
          onSubmit();
        } else if (event.key === 'Escape') {
          // Only the edit ends: the window's own Escape must not see it.
          event.preventDefault();
          onCancel(true);
        }
      }}
      onBlur={() => {
        onCancel(false);
      }}
    />
  );
}
