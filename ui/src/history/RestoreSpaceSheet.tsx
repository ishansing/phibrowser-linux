// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ArchiveSource } from '../bridge/history-protocol';
import { Sheet } from './Sheet';
import { t } from './i18n';

/**
 * Mac's "Choose a Space" sheet (NativeHistoryView.swift:466-495), shown
 * when a record to restore has lost its source Space: the profile's Spaces
 * after the placeholder; "Restore" is the default button and stays off
 * until a Space is chosen; "Cancel" restores nothing.
 */
export function RestoreSpaceSheet({
  spaces,
  target,
  onChoose,
  onRestore,
  onCancel,
}: {
  readonly spaces: readonly ArchiveSource[];
  /** The chosen Space, "" for none. */
  readonly target: string;
  readonly onChoose: (space: string) => void;
  readonly onRestore: () => void;
  readonly onCancel: () => void;
}) {
  return (
    <Sheet
      labelledBy="restore-space-title"
      canSubmit={target !== ''}
      onSubmit={onRestore}
      onCancel={onCancel}
    >
      <h2 id="restore-space-title">{t('history.restore.chooseSpaceTitle')}</h2>
      <p className="sheet-text">{t('history.error.archiveSpaceMissing')}</p>
      <label className="sheet-period">
        {t('history.restore.destinationLabel')}
        <select
          className="popup"
          value={target}
          onChange={(event) => {
            onChoose(event.target.value);
          }}
        >
          <option value="">{t('history.restore.destinationPlaceholder')}</option>
          {spaces.map((space) => (
            <option key={space.id} value={space.id}>
              {space.name}
            </option>
          ))}
        </select>
      </label>
      <div className="sheet-buttons">
        <button type="button" className="push" onClick={onCancel}>
          {t('history.restore.cancelButton')}
        </button>
        <button type="submit" className="push prominent" disabled={target === ''}>
          {t('history.restore.confirmButton')}
        </button>
      </div>
    </Sheet>
  );
}
