// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { ConfirmDelete } from './ConfirmDelete';
import type { PinScope } from './host';
import { t } from './i18n';
import { pinScopeMessages } from './pin-scope-messages';

interface Props {
  /** The name of the Space to delete. */
  readonly name: string;
  /** The stored pinned tab scope when the confirmation opened. */
  readonly pinScope: PinScope;
  readonly onDelete: () => void;
  readonly onCancel: () => void;
}

/**
 * The delete-Space confirmation (Mac SyncedDeletionConfirmation.swift:
 * 36-70, the same texts as the Space strip's): the title names the Space in
 * curly quotes; the body is the one of the pinned tab scope, without the
 * synced-devices note.
 */
export function ConfirmDeleteSpace({ name, pinScope, onDelete, onCancel }: Props) {
  return (
    <ConfirmDelete
      title={t('settings.spaces.deleteConfirmation.title', name)}
      message={pinScopeMessages(pinScope).deleteSpace}
      deleteLabel={t('settings.spaces.deleteConfirmation.deleteButton')}
      cancelLabel={t('settings.spaces.deleteConfirmation.cancelButton')}
      onDelete={onDelete}
      onCancel={onCancel}
    />
  );
}
