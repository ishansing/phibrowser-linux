// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, useSyncExternalStore } from 'react';
import type { ClientStore, SpacesState } from '../bridge';
import { ProfileNameDialog } from '../shared/ProfileNameDialog';
import type { CreateDraft } from './create-draft';
import { IconChooser } from './IconChooser';
import { inSkinRow } from './skin-row-place';
import { t } from './i18n';
import { THEMES, accentVariables, findTheme } from './themes';

function prefersDark(): boolean {
  return typeof matchMedia === 'function' && matchMedia('(prefers-color-scheme: dark)').matches;
}

interface CreateSpaceFormProps {
  readonly client: ClientStore;
  readonly draft: CreateDraft;
  readonly onChange: (draft: CreateDraft) => void;
  readonly onClose: () => void;
}

/**
 * The profile the form opens on (Mac CreateSpacePanel.swift:404-410): that
 * of the Space this window shows when it is offered, else the first offered
 * one; "" while the client offers none.
 */
function initialProfile(spaces: SpacesState | undefined): string {
  const offered = spaces?.profiles ?? [];
  const shown = spaces?.items.find((space) => space.id === spaces.current)?.profile_id;
  if (shown !== undefined && offered.some((profile) => profile.id === shown)) return shown;
  return offered[0]?.id ?? '';
}

/**
 * The create form inside the sidebar (Mac CreateSpacePanel, the
 * sidebar version). The name, the profile, the icon (the
 * picker's Icon and Emoji tabs, CreateSpacePanel.swift:206-219; the strip's
 * placeholder shows the draft's, :60-64) and the theme (8 swatches). Create
 * asks the client and waits for its answer: made closes the form, refused
 * (or a profile the client does not list) says so and keeps it.
 */
export function CreateSpaceForm({ client, draft, onChange, onClose }: CreateSpaceFormProps) {
  const [name, setName] = useState('');
  const [pending, setPending] = useState(false);
  const [failed, setFailed] = useState(false);
  const asked = useRef(false);
  const nameField = useRef<HTMLInputElement>(null);
  const chosen = findTheme(draft.theme);
  const spaces = useSyncExternalStore(client.subscribe, client.getState).spaces;
  // The choice: the first value, fixed when the form opens (Mac onAppear,
  // CreateSpacePanel.swift:86), then the menu's or the dialog's. null only
  // while the client has offered no profile yet.
  const [pickedProfile, setPickedProfile] = useState<string | null>(
    () => initialProfile(client.getState().spaces) || null,
  );
  const profile = pickedProfile ?? initialProfile(spaces);
  const profileName = spaces?.profiles.find((item) => item.id === profile)?.name ?? '';
  const pill = useRef<HTMLButtonElement>(null);
  // The New Profile dialog is up (Mac: the same alert as the Profiles pane).
  const [profileDialog, setProfileDialog] = useState(false);

  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type === 'space_profile') setPickedProfile(event.profile);
        if (event.type === 'open_profile_dialog') setProfileDialog(true);
      }),
    [client],
  );

  // On mount, and again when the New Profile dialog goes (Create, Cancel or
  // Escape): it took the keyboard and unmounts with it, which would leave it
  // in no field (Mac: the prompt is a modal alert and the name field is first
  // responder after it, CreateSpacePanel.swift:106, :418-424; P-07).
  useEffect(() => {
    if (!profileDialog) nameField.current?.focus();
  }, [profileDialog]);

  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type !== 'space_create_result' || !asked.current) return;
        asked.current = false;
        setPending(false);
        if (event.ok) {
          onClose();
        } else {
          setFailed(true);
        }
      }),
    [client, onClose],
  );

  // Escape cancels wherever the keyboard is in the page (Mac: the
  // cancel action of the window, CreateSpacePanel.swift:361).
  useEffect(() => {
    // While the New Profile dialog is up, Escape is the dialog's only.
    if (profileDialog) return;
    const onKey = (event: KeyboardEvent) => {
      // The Escape that cancels an input method composition is the input
      // method's (as for Enter below).
      if (event.key !== 'Escape' || event.isComposing) return;
      // The icon chooser's row of skin forms closes first (its own Escape).
      if (inSkinRow(event.target)) return;
      event.preventDefault();
      onClose();
    };
    // Capture: the address field under the form (which a late Ctrl+L can give
    // the keyboard) handles Escape itself.
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onClose, profileDialog]);

  const create = () => {
    if (asked.current) return;
    asked.current = true;
    setPending(true);
    setFailed(false);
    client.send({
      type: 'space_create',
      name,
      icon: draft.icon,
      theme: chosen.id,
      color: prefersDark() ? chosen.overlay.dark : chosen.overlay.light,
      profile,
    });
  };

  return (
    <div className="create-space">
      <form
        aria-label={t('sidebar.createSpace.title')}
        onSubmit={(event) => {
          event.preventDefault();
        }}
      >
        <div className="create-space-body">
          <h2>{t('sidebar.createSpace.title')}</h2>
          <p className="create-space-subtitle">{t('sidebar.createSpace.subtitle')}</p>
          <input
            ref={nameField}
            type="text"
            className="create-space-name"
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
          <div className="profile-row">
            <span className="profile-label">{t('sidebar.createSpace.profilePicker.label')}</span>
            <button
              ref={pill}
              type="button"
              className="profile-pill"
              aria-label={`${t('sidebar.createSpace.profilePicker.label')}: ${profileName}`}
              aria-haspopup="menu"
              onClick={() => {
                const box = pill.current?.getBoundingClientRect();
                if (!box) return;
                client.send({
                  type: 'space_profile_menu',
                  x: Math.max(0, Math.round(box.left)),
                  y: Math.max(0, Math.round(box.bottom + 2)),
                });
              }}
            >
              <span className="profile-pill-name">{profileName}</span>
              <svg width="8" height="10" viewBox="0 0 8 10" aria-hidden="true">
                <path d="M1 4 4 1l3 3M1 6l3 3 3-3" fill="none" stroke="currentColor" />
              </svg>
            </button>
          </div>
          <div className="create-space-icon">
            <IconChooser
              selected={draft.icon}
              onSelect={(icon) => {
                onChange({ ...draft, icon });
              }}
            />
          </div>
          <div className="color-row">
            <span className="color-label">{t('sidebar.createSpace.colorPicker.label')}</span>
            <div
              className="color-swatches"
              role="group"
              aria-label={t('sidebar.createSpace.colorPicker.label')}
            >
              {THEMES.map((theme) => (
                <button
                  key={theme.id}
                  type="button"
                  className="color-swatch"
                  aria-label={theme.name}
                  aria-pressed={theme.id === chosen.id}
                  style={
                    {
                      '--swatch-light': theme.overlay.light,
                      '--swatch-dark': theme.overlay.dark,
                    } as React.CSSProperties
                  }
                  onClick={() => {
                    onChange({ ...draft, theme: theme.id });
                  }}
                />
              ))}
            </div>
          </div>
          {failed && (
            <p className="create-space-error" role="alert">
              {t('linux.app.createSpace.failedMessage')}
            </p>
          )}
          <div className="create-space-actions">
            <button
              type="button"
              className="create-button"
              style={accentVariables(chosen)}
              aria-busy={pending}
              onClick={create}
            >
              {t('sidebar.createSpace.createButton')}
            </button>
            <button type="button" className="cancel-button" onClick={onClose}>
              {t('sidebar.createSpace.cancelButton')}
            </button>
          </div>
        </div>
      </form>
      {profileDialog && (
        <ProfileNameDialog
          profiles={spaces?.profiles ?? []}
          onCreate={(name) => {
            setProfileDialog(false);
            client.send({ type: 'space_profile_create', text: name });
          }}
          onCancel={() => {
            setProfileDialog(false);
          }}
        />
      )}
    </div>
  );
}
