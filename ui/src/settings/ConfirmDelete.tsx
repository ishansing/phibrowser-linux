// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef } from 'react';

interface Props {
  readonly title: string;
  readonly message: string;
  readonly deleteLabel: string;
  readonly cancelLabel: string;
  /** Drawn as a destructive button; false for a confirmation that deletes nothing. */
  readonly danger?: boolean;
  /**
   * Cancel takes the focus instead of Delete, so that Return cancels: the
   * Sync pane's cleanup confirmations, which cannot be undone (a Linux
   * choice).
   */
  readonly focusCancel?: boolean;
  readonly onDelete: () => void;
  readonly onCancel: () => void;
}

/**
 * A delete confirmation drawn in the page as the sign-out one is (Mac
 * SyncedDeletionConfirmation.swift): Delete is the first button of Mac's
 * NSAlert and so the default one (the Return key; the Delete Space
 * confirmation). Escape and Cancel close it and only it. The profile's
 * and the Space's confirmations differ in their texts only.
 */
export function ConfirmDelete({
  title,
  message,
  deleteLabel,
  cancelLabel,
  danger = true,
  focusCancel = false,
  onDelete,
  onCancel,
}: Props) {
  const titleId = useId();
  const messageId = useId();
  const remove = useRef<HTMLButtonElement>(null);
  const cancel = useRef<HTMLButtonElement>(null);
  useEffect(() => (focusCancel ? cancel : remove).current?.focus(), [focusCancel]);
  // Caught before the window's own Escape, which closes the window.
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      onCancel();
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onCancel]);
  return (
    <div className="scrim">
      <div
        className="dialog"
        role="alertdialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={messageId}
      >
        <h2 id={titleId} className="dialog-title">
          {title}
        </h2>
        <p id={messageId} className="dialog-message">
          {message}
        </p>
        <div className="dialog-buttons">
          <button type="button" ref={cancel} className="button" onClick={onCancel}>
            {cancelLabel}
          </button>
          <button
            type="button"
            ref={remove}
            className={danger ? 'button danger' : 'button'}
            onClick={onDelete}
          >
            {deleteLabel}
          </button>
        </div>
      </div>
    </div>
  );
}
