// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { PinScope } from './host';
import { t } from './i18n';

/**
 * The bodies of the Delete Space and Change Profile confirmations for the
 * pinned tab scope stored when one opens (Mac
 * Common/SyncedDeletionConfirmation.swift:54-71,
 * Spaces/SpacesSettingsView.swift:857-872).
 */
export function pinScopeMessages(scope: PinScope) {
  const changeProfile = {
    space: t('settings.spaces.changeProfileConfirmation.spaceScopedMessage'),
    profile: t('settings.spaces.changeProfileConfirmation.profileScopedMessage'),
    app: t('settings.spaces.changeProfileConfirmation.appScopedMessage'),
  };
  return {
    deleteSpace:
      scope === 'space'
        ? t('settings.spaces.deleteConfirmation.spaceScopedMessage')
        : t('settings.spaces.deleteConfirmation.message'),
    changeProfile: changeProfile[scope],
  };
}
