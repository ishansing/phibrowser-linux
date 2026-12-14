// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { ConfirmDelete } from './ConfirmDelete';
import type { PinScope } from './host';
import { t } from './i18n';
import { pinScopeMessages } from './pin-scope-messages';

interface Props {
  /** The display name of the profile the Space would move to. */
  readonly profile: string;
  /** The stored pinned tab scope when the confirmation opened. */
  readonly pinScope: PinScope;
  readonly onChange: () => void;
  readonly onCancel: () => void;
}

/**
 * The change-of-profile confirmation of a Space row (Mac
 * SpacesSettingsView.swift:832-848, the strip's texts): the title names the
 * new profile in curly quotes, the body is the one of the pinned tab scope
 * (:857-872); Change Profile is Mac's first button, the default one, and is
 * not destructive. The page's confirmation component, its button plain.
 */
export function ConfirmChangeProfile({ profile, pinScope, onChange, onCancel }: Props) {
  return (
    <ConfirmDelete
      title={t('settings.spaces.changeProfileConfirmation.title', profile)}
      message={pinScopeMessages(pinScope).changeProfile}
      deleteLabel={t('settings.spaces.changeProfileConfirmation.confirmButton')}
      cancelLabel={t('settings.spaces.changeProfileConfirmation.cancelButton')}
      danger={false}
      onDelete={onChange}
      onCancel={onCancel}
    />
  );
}
