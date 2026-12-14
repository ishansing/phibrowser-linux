// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, type KeyboardEvent } from 'react';
import { ConfirmDeleteProfile } from './ConfirmDeleteProfile';
import type { ProfileSettings, ProfileSummary, SettingsHost } from './host';
import { ProfileNameDialog } from '../shared/ProfileNameDialog';
import { ProfileSettingsCard } from './ProfileSettingsCard';
import { checkProfileName, trimProfileName } from './profile-name';
import { PencilIcon, RenameField } from './RenameField';
import { formatCount, t, tn } from './i18n';

/** Mac's status text of a row (ProfilesSettingsView.swift:179-187, :277-287). */
function statusOf(spaceCount: number): string {
  if (spaceCount === 0) return t('settings.profiles.unusedStatus');
  return tn('settings.profiles.boundSpaceCount', spaceCount, formatCount(spaceCount));
}

/**
 * The Profiles pane (Mac ProfilesSettingsView.swift:30-200): the list of
 * profiles on the left, the selected one's settings card on the right
 * (:214-227). A name is
 * renamed in its row: the pencil, a double click or Return on the selected
 * row starts it (:13-15).
 */
export function ProfilesPane({
  host,
  profiles,
  chosen,
  onChoose,
  settingsOf,
}: {
  readonly host: SettingsHost;
  readonly profiles: readonly ProfileSummary[];
  /**
   * The row picked, by the user or by the client's word of a new profile (Mac
   * :301-305); null for none yet. The window keeps it while another pane is
   * looked at (Mac :40-47 chooses the first row only when none is).
   */
  readonly chosen: string | null;
  readonly onChoose: (id: string) => void;
  /** What the page knows of a profile's settings. */
  readonly settingsOf: (profileId: string) => ProfileSettings;
}) {
  const [creating, setCreating] = useState(false);
  // The profile whose deletion is being confirmed.
  const [deleting, setDeleting] = useState<ProfileSummary | null>(null);
  // The profile whose name is being edited, and the field's text.
  const [renaming, setRenaming] = useState<string | null>(null);
  const [draft, setDraft] = useState('');
  const list = useRef<HTMLDivElement>(null);
  // Mac keeps the selection valid as the list changes (:44-47): with none, or
  // with the selected profile gone, the default profile, else the first row
  // (selectInitialProfile, :247-255).
  const selected =
    profiles.find((p) => p.id === chosen) ?? profiles.find((p) => p.isDefault) ?? profiles[0];
  // Mac canDeleteSelected (:237-245): a row, not the default profile, and no
  // Space using it. The client checks again when asked.
  const canDelete = selected !== undefined && !selected.isDefault && selected.spaceCount === 0;
  // An edit of a profile that is gone ends with it.
  if (renaming !== null && !profiles.some((p) => p.id === renaming)) setRenaming(null);

  // The list has the keyboard when the pane is shown (Mac SettingsListFocus).
  useEffect(() => {
    list.current?.focus();
  }, []);

  const select = (id: string) => {
    // Selecting another row cancels an edit in progress (Mac :262-266).
    if (renaming !== id) setRenaming(null);
    onChoose(id);
  };
  const begin = (profile: ProfileSummary) => {
    if (renaming === profile.id) return;
    onChoose(profile.id);
    setDraft(profile.name);
    setRenaming(profile.id);
  };
  // Ends the edit of `id` only (Mac endRename).
  const end = (id: string, refocusList: boolean) => {
    setRenaming((current) => (current === id ? null : current));
    if (refocusList) list.current?.focus();
  };
  const submit = (profile: ProfileSummary) => {
    // Mac :336-352: stays open while the name is empty or another's.
    if (checkProfileName(draft, profiles, profile.id) !== 'ok') return;
    const name = trimProfileName(draft);
    end(profile.id, true);
    if (name !== profile.name) host.renameProfile(profile.id, name);
  };
  const onListKey = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.target !== event.currentTarget || renaming !== null) return;
    if (event.key === 'Enter') {
      if (selected) {
        event.preventDefault();
        begin(selected);
      }
      return;
    }
    const step = event.key === 'ArrowDown' ? 1 : event.key === 'ArrowUp' ? -1 : 0;
    if (step === 0 || profiles.length === 0) return;
    event.preventDefault();
    const at = selected ? profiles.findIndex((p) => p.id === selected.id) : -1;
    const next = Math.min(Math.max(at + step, 0), profiles.length - 1);
    const target = profiles[next];
    if (target) select(target.id);
  };

  return (
    <div className="profiles">
      <section className="profile-list-card">
        <p className="profile-list-title">{t('settings.profiles.listTitle')}</p>
        <div
          ref={list}
          className="profile-list"
          role="listbox"
          tabIndex={0}
          aria-label={t('settings.profiles.listTitle')}
          onKeyDown={onListKey}
        >
          {profiles.map((profile) => {
            const editing = renaming === profile.id;
            const duplicate =
              editing && checkProfileName(draft, profiles, profile.id) === 'duplicate';
            return (
              // The listbox owns the keyboard (arrows, Return), as a listbox does.
              // eslint-disable-next-line jsx-a11y/click-events-have-key-events, jsx-a11y/interactive-supports-focus
              <div
                key={profile.id}
                role="option"
                aria-selected={profile.id === selected?.id}
                className="profile-row"
                onClick={() => {
                  select(profile.id);
                }}
                onDoubleClick={() => {
                  begin(profile);
                }}
              >
                {editing ? (
                  <span className="profile-edit">
                    <RenameField
                      initial={profile.id}
                      label={t('settings.profiles.nameField.placeholder')}
                      draft={draft}
                      onDraft={setDraft}
                      onSubmit={() => {
                        submit(profile);
                      }}
                      onCancel={(refocus) => {
                        end(profile.id, refocus);
                      }}
                    />
                    {duplicate && (
                      <span className="field-error" role="alert">
                        {t('settings.profiles.nameField.duplicateError')}
                      </span>
                    )}
                  </span>
                ) : (
                  <span className="profile-name">{profile.name}</span>
                )}
                {profile.isDefault && <span className="badge">{t('settings.defaultBadge')}</span>}
                <span className="profile-status">{statusOf(profile.spaceCount)}</span>
              </div>
            );
          })}
        </div>
        <div className="profile-toolbar">
          <button
            type="button"
            className="profile-tool"
            title={t('settings.profiles.newButtonTooltip')}
            aria-label={t('settings.profiles.newButtonTooltip')}
            onClick={() => {
              setCreating(true);
            }}
          >
            +
          </button>
          <button
            type="button"
            className="profile-tool"
            title={t('settings.profiles.deleteButtonTooltip')}
            aria-label={t('settings.profiles.deleteButtonTooltip')}
            disabled={!canDelete}
            onClick={() => {
              if (canDelete) setDeleting(selected);
            }}
          >
            {'\u2212'}
          </button>
          <button
            type="button"
            className="profile-tool"
            title={t('settings.profiles.renameButtonTooltip')}
            aria-label={t('settings.profiles.renameButtonTooltip')}
            disabled={!selected}
            onClick={() => {
              if (selected) begin(selected);
            }}
          >
            <PencilIcon />
          </button>
        </div>
      </section>
      <section className="profile-detail">
        {selected ? (
          <ProfileSettingsCard
            key={selected.id}
            host={host}
            profileId={selected.id}
            settings={settingsOf(selected.id)}
            spaceCount={selected.spaceCount}
          />
        ) : (
          <p className="muted">{t('settings.profiles.details.emptyPlaceholder')}</p>
        )}
      </section>
      {deleting && (
        <ConfirmDeleteProfile
          name={deleting.name}
          onCancel={() => {
            setDeleting(null);
            list.current?.focus();
          }}
          onDelete={() => {
            setDeleting(null);
            host.deleteProfile(deleting.id);
          }}
        />
      )}
      {creating && (
        <ProfileNameDialog
          profiles={profiles}
          onCancel={() => {
            setCreating(false);
          }}
          onCreate={(name) => {
            setCreating(false);
            host.createProfile(name);
          }}
        />
      )}
    </div>
  );
}
