// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef, useState, useSyncExternalStore } from 'react';
import { newDraft } from '../app/create-draft';
import { inSkinRow } from '../app/skin-row-place';
import { findTheme } from '../app/themes';
import type { ProfileSummary, SettingsHost } from './host';
import { SpaceColorRow } from './SpaceColorRow';
import { SpaceIconCard } from './SpaceIconCard';
import { t } from './i18n';

function prefersDark(): boolean {
  return typeof matchMedia === 'function' && matchMedia('(prefers-color-scheme: dark)').matches;
}

let counter = 0;
/** A token of one ask: the client's answer names it, so no other answer is taken for it. */
function newRequest(): string {
  counter += 1;
  return `r${Date.now().toString(36)}-${String(counter)}-${Math.random().toString(36).slice(2, 8)}`;
}

/**
 * The new Space dialog of the Spaces pane, drawn in the
 * page (Mac opens CreateSpacePanel in a window of its own,
 * SpacesSettingsView.swift:785-794). The fields are the panel's, in its order
 * (CreateSpacePanel.swift:194-197): the name, which has the keyboard (:106),
 * the profile, the icon and the colour; the first icon and theme are the
 * strip's form's (`newDraft`, :87-98). Return in the name and "Create Space"
 * ask the client, which makes the Space as the strip's form does and answers
 * in the state under this ask's token; made closes the dialog, refused keeps
 * it with what was typed and says so (the strip's form's way). Escape and
 * "Cancel" close it and make nothing (:361). "Create Space" is never
 * disabled (the strip's form only refuses a second ask while one waits).
 */
export function NewSpaceDialog({
  host,
  profiles,
  profileId,
  theme,
  onClose,
}: {
  readonly host: SettingsHost;
  readonly profiles: readonly ProfileSummary[];
  /** The profile it starts on. */
  readonly profileId: string;
  /** The theme of the Space it starts from: the new one differs from it. */
  readonly theme: string;
  readonly onClose: () => void;
}) {
  const titleId = useId();
  const [name, setName] = useState('');
  const [profile, setProfile] = useState(profileId);
  const [draft, setDraft] = useState(() => newDraft(theme));
  // The token of the last ask made here; null before the first.
  const [asked, setAsked] = useState<string | null>(null);
  const nameField = useRef<HTMLInputElement>(null);
  const answer = useSyncExternalStore(host.subscribe, host.getState).spaceCreate;
  // The client's answer to the last ask made here, by its token (an answer
  // under another token, or one already there when the dialog opened, is not
  // this ask's; the client keeps the answer in every later state, so it cannot
  // be missed).
  const reply = asked !== null && answer?.request === asked ? answer : null;
  const waiting = asked !== null && reply === null;
  const failed = reply?.ok === false;
  const made = reply?.ok === true;
  useEffect(() => {
    if (made) onClose();
  }, [made, onClose]);

  useEffect(() => {
    nameField.current?.focus();
  }, []);

  // Escape closes the dialog, caught before the window's own Escape (which
  // closes the window).
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.isComposing) return;
      // The colour popup's Escape and the icon chooser's row of skin forms'
      // are their own.
      if ((event.target as Element).closest('.space-color-popup') || inSkinRow(event.target)) {
        return;
      }
      event.preventDefault();
      onClose();
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onClose]);

  const create = () => {
    if (waiting) return;
    const request = newRequest();
    const chosen = findTheme(draft.theme);
    setAsked(request);
    host.createSpace({
      request,
      name,
      profileId: profile,
      icon: draft.icon,
      theme: chosen.id,
      color: prefersDark() ? chosen.overlay.dark : chosen.overlay.light,
    });
  };

  return (
    <div className="scrim">
      <div
        className="dialog new-space-dialog"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
      >
        <h2 id={titleId} className="dialog-title new-space-title">
          {t('sidebar.createSpace.title')}
        </h2>
        <p className="new-space-subtitle">{t('sidebar.createSpace.subtitle')}</p>
        <input
          ref={nameField}
          type="text"
          className="new-space-name"
          aria-label={t('sidebar.createSpace.nameField.placeholder')}
          placeholder={t('sidebar.createSpace.nameField.placeholder')}
          value={name}
          onChange={(event) => {
            setName(event.target.value);
          }}
          onKeyDown={(event) => {
            if (event.key === 'Enter' && !event.nativeEvent.isComposing) {
              event.preventDefault();
              create();
            }
          }}
        />
        <div className="new-space-profile">
          <span>{t('sidebar.createSpace.profilePicker.label')}</span>
          <select
            className="popup"
            aria-label={t('sidebar.createSpace.profilePicker.label')}
            value={profile}
            onChange={(event) => {
              setProfile(event.target.value);
            }}
          >
            {profiles.map((item) => (
              <option key={item.id} value={item.id}>
                {item.name}
              </option>
            ))}
          </select>
        </div>
        <div className="new-space-parts">
          <SpaceIconCard
            icon={draft.icon}
            onChoose={(icon) => {
              setDraft({ ...draft, icon });
            }}
          />
          <SpaceColorRow
            theme={draft.theme}
            onChoose={(chosen) => {
              setDraft({ ...draft, theme: chosen });
            }}
          />
        </div>
        {failed && (
          <p className="new-space-error" role="alert">
            {t('linux.settings.spaces.create.failed')}
          </p>
        )}
        <div className="dialog-buttons">
          <button type="button" className="button" onClick={onClose}>
            {t('sidebar.createSpace.cancelButton')}
          </button>
          <button type="button" className="button primary" aria-busy={waiting} onClick={create}>
            {t('sidebar.createSpace.createButton')}
          </button>
        </div>
      </div>
    </div>
  );
}
