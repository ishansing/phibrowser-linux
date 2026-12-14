// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { ConfirmDelete } from './ConfirmDelete';
import { t } from './i18n';

interface Props {
  /** The display name of the profile to delete. */
  readonly name: string;
  readonly onDelete: () => void;
  readonly onCancel: () => void;
}

/**
 * The delete-profile confirmation (Mac SyncedDeletionConfirmation.swift:
 * 80-109): the title names the profile in curly quotes, the body is one
 * sentence on Linux.
 */
export function ConfirmDeleteProfile({ name, onDelete, onCancel }: Props) {
  return (
    <ConfirmDelete
      title={t('settings.profiles.deleteConfirmation.title', name)}
      message={t('linux.settings.profiles.deleteConfirmation.browserData')}
      deleteLabel={t('settings.profiles.deleteConfirmation.deleteButton')}
      cancelLabel={t('settings.profiles.deleteConfirmation.cancelButton')}
      onDelete={onDelete}
      onCancel={onCancel}
    />
  );
}
