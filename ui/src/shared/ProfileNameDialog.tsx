// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef, useState } from 'react';
import { checkProfileName, trimProfileName } from '../settings/profile-name';
import { t } from '../settings/i18n';

interface Props {
  /** The profiles the name is checked against (the client's list, as sent). */
  readonly profiles: readonly { readonly id: string; readonly name: string }[];
  /** Create was pressed with this (trimmed, accepted) name. */
  readonly onCreate: (name: string) => void;
  readonly onCancel: () => void;
}

/**
 * The create-profile dialog (Mac ProfilesSettingsView.swift:409-429 with its
 * validation :434-447): one component, used by the settings window's Profiles
 * pane and by the shell page's New Space form ("New Profile...", Mac
 * CreateSpacePanel.swift:416-423). Create is off while the trimmed name is
 * empty or another profile's; the red line shows only for the latter. Return
 * presses Create when it is on, Escape and Cancel close it.
 */
export function ProfileNameDialog({ profiles, onCreate, onCancel }: Props) {
  const titleId = useId();
  const messageId = useId();
  const input = useRef<HTMLInputElement>(null);
  const [name, setName] = useState('');
  const check = checkProfileName(name, profiles);
  const create = () => {
    if (check === 'ok') onCreate(trimProfileName(name));
  };

  useEffect(() => input.current?.focus(), []);
  // Escape closes this dialog and only it: caught before the window's own
  // handler, which closes the window, sees it (and wherever the focus is).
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
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={messageId}
      >
        <h2 id={titleId} className="dialog-title">
          {t('settings.profiles.createDialog.title')}
        </h2>
        <p id={messageId} className="dialog-message">
          {t('settings.profiles.createDialog.message')}
        </p>
        <input
          ref={input}
          type="text"
          className="text-field"
          value={name}
          placeholder={t('settings.profiles.nameField.placeholder')}
          aria-label={t('settings.profiles.nameField.placeholder')}
          aria-invalid={check === 'duplicate'}
          onChange={(event) => {
            setName(event.target.value);
          }}
          onKeyDown={(event) => {
            if (event.key === 'Enter') {
              event.preventDefault();
              create();
            }
          }}
        />
        <p className="field-error" role="alert">
          {check === 'duplicate' ? t('settings.profiles.nameField.duplicateError') : ''}
        </p>
        <div className="dialog-buttons">
          <button type="button" className="button" onClick={onCancel}>
            {t('settings.profiles.createDialog.cancelButton')}
          </button>
          <button
            type="button"
            className="button primary"
            disabled={check !== 'ok'}
            onClick={create}
          >
            {t('settings.profiles.createDialog.createButton')}
          </button>
        </div>
      </div>
    </div>
  );
}
