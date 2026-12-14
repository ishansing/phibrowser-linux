// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, type KeyboardEvent } from 'react';
import { PhiIcon } from '../app/PhiIcon';
import type { PinScope, ProfileSummary, SettingsHost, SettingsSpace } from './host';
import { SpaceColorRow } from './SpaceColorRow';
import { SpaceIconCard } from './SpaceIconCard';
import { ConfirmChangeProfile } from './ConfirmChangeProfile';
import { ConfirmDeleteSpace } from './ConfirmDeleteSpace';
import { NewSpaceDialog } from './NewSpaceDialog';
import { PinnedTabScopeRow } from './PinnedTabScopeRow';
import { PencilIcon, RenameField } from './RenameField';
import { revealNearestIn } from './reveal';
import { t } from './i18n';

/**
 * The Spaces pane (Mac SpacesSettingsView.swift:45-59): the stored Spaces on
 * the left, the selected one's settings on the right. This slice lists them
 * and selects, and renames a Space in its row (a double click, Return on the
 * selected row or the pencil: :274-276, :175-180, :197-200); the "-" deletes
 * the selected Space after a confirmation drawn here (:191-195, :796-799,
 * :850-855); the detail has the selected Space's icon card and colour row.
 * Under the two columns, 16 apart (:51-62), the "Pinned tab scope" card.
 */
export function SpacesPane({
  host,
  spaces,
  profiles,
  defaultSpace,
  chosen,
  onChoose,
  pinScope,
  pinScopeAnswers,
}: {
  readonly host: SettingsHost;
  readonly spaces: readonly SettingsSpace[];
  readonly profiles: readonly ProfileSummary[];
  /** The Space holding the default role: the first selection (Mac :738-746). */
  readonly defaultSpace: string;
  /** The row the user picked; null for none yet. The window keeps it while another pane is shown. */
  readonly chosen: string | null;
  readonly onChoose: (id: string) => void;
  /** The store's pinned tab scope, and how many answers to a change of it the window has had. */
  readonly pinScope: PinScope;
  readonly pinScopeAnswers: number;
}) {
  const list = useRef<HTMLDivElement>(null);
  // The Space whose name is being edited, and the field's text.
  const [renaming, setRenaming] = useState<string | null>(null);
  const [draft, setDraft] = useState('');
  // The new Space dialog is up.
  const [creating, setCreating] = useState(false);
  // The Space whose deletion is being confirmed, and the pinned tab scope then
  // (Mac reads it as the confirmation opens).
  const [deleting, setDeleting] = useState<{ space: string; scope: PinScope } | null>(null);
  // The picked Space, else (none yet, or it is gone: Mac :91-95) the default
  // Space, else the first (selectInitialSpace, :738-746).
  const selected =
    spaces.find((s) => s.id === chosen) ?? spaces.find((s) => s.id === defaultSpace) ?? spaces[0];
  const selectedId = selected?.id;
  // An edit of a Space that is gone ends with it.
  if (renaming !== null && !spaces.some((s) => s.id === renaming)) setRenaming(null);
  // The confirmation names the Space selected when it opened: it ends with the
  // Space, or when the Space may no longer be deleted (Mac :729-732, :850-851).
  const confirming = spaces.find((s) => s.id === deleting?.space && s.deletable);
  if (deleting !== null && !confirming) setDeleting(null);
  // The profile a row's picker asks for. Its confirmation ends when the
  // Space goes or is locked, or the profile is no longer listed.
  const [changing, setChanging] = useState<{
    space: string;
    profile: string;
    scope: PinScope;
  } | null>(null);
  const changeSpace = spaces.find((s) => s.id === changing?.space && !s.profileLocked);
  const changeProfile = profiles.find((p) => p.id === changing?.profile);
  if (changing !== null && (!changeSpace || !changeProfile)) setChanging(null);

  // The list has the keyboard each time the pane is shown (Mac :41-43, :171-174).
  useEffect(() => {
    list.current?.focus();
  }, []);
  // The selected row is scrolled into view (Mac :755-764); only the list
  // scrolls, never the settings page.
  useEffect(() => {
    const row = list.current?.querySelector('[aria-selected="true"]');
    if (list.current && row) revealNearestIn(list.current, row);
  }, [selectedId]);

  const closeCreating = () => {
    setCreating(false);
    list.current?.focus();
  };

  const select = (id: string) => {
    // Selecting another row cancels an edit in progress (Mac :748-751).
    if (renaming !== id) setRenaming(null);
    onChoose(id);
  };
  // Mac beginRename (:808-812): the row is selected and edited.
  const begin = (space: SettingsSpace) => {
    if (renaming === space.id) return;
    onChoose(space.id);
    setDraft(space.name);
    setRenaming(space.id);
  };
  // Ends the edit of `id` only (Mac endRename :816-820): the list has the
  // keyboard again when the edit was ended by the user's key.
  const end = (id: string, refocusList: boolean) => {
    setRenaming((current) => (current === id ? null : current));
    if (refocusList) list.current?.focus();
  };
  // Mac commitRename (:824-830): trimmed; empty or unchanged renames nothing,
  // silently. The client applies the same rule again.
  const submit = (space: SettingsSpace) => {
    const name = draft.trim();
    end(space.id, true);
    if (name !== '' && name !== space.name) host.renameSpace(space.id, name);
  };

  const onListKey = (event: KeyboardEvent<HTMLDivElement>) => {
    // The field owns its keys (Mac :755-756: no move while a row is edited).
    if (event.target !== event.currentTarget || renaming !== null) return;
    if (event.key === 'Enter') {
      if (selected) {
        event.preventDefault();
        begin(selected);
      }
      return;
    }
    const step = event.key === 'ArrowDown' ? 1 : event.key === 'ArrowUp' ? -1 : 0;
    if (step === 0 || spaces.length === 0) return;
    event.preventDefault();
    // Mac moveSelection (:755-764): from no selection Down starts at the
    // first row and Up at the last; the ends stop it.
    const at = selected
      ? spaces.findIndex((s) => s.id === selected.id)
      : step > 0
        ? -1
        : spaces.length;
    const target = spaces[Math.min(Math.max(at + step, 0), spaces.length - 1)];
    if (target) onChoose(target.id);
  };

  return (
    <div className="spaces-pane">
      <div className="spaces">
        <section className="profile-list-card spaces-list-card">
          <p className="profile-list-title">{t('settings.spaces.listTitle')}</p>
          <div
            ref={list}
            className="profile-list"
            role="listbox"
            tabIndex={0}
            aria-label={t('settings.spaces.listTitle')}
            onKeyDown={onListKey}
          >
            {spaces.map((space) => {
              // A profile the list does not have selects nothing (Mac's picker
              // shows no title for a tag it lacks).
              const listed = profiles.some((p) => p.id === space.profileId);
              return (
                // The listbox owns the keyboard (arrows), as a listbox does.
                // eslint-disable-next-line jsx-a11y/click-events-have-key-events, jsx-a11y/interactive-supports-focus
                <div
                  key={space.id}
                  role="option"
                  aria-selected={space.id === selectedId}
                  className="profile-row space-row"
                  onClick={() => {
                    select(space.id);
                  }}
                  onDoubleClick={() => {
                    begin(space);
                  }}
                >
                  <span className="space-row-icon">
                    <PhiIcon value={space.icon} name={space.name} />
                  </span>
                  {renaming === space.id ? (
                    <span className="profile-edit">
                      <RenameField
                        initial={space.id}
                        label={t('linux.settings.spaces.nameField.placeholder')}
                        draft={draft}
                        onDraft={setDraft}
                        onSubmit={() => {
                          submit(space);
                        }}
                        onCancel={(refocus) => {
                          end(space.id, refocus);
                        }}
                      />
                    </span>
                  ) : (
                    <span className="space-row-name" title={space.name}>
                      {space.name}
                    </span>
                  )}
                  {/* Mac :278-289: a menu of the profiles, the Space's own shown
                  (the client's word, :768-778); a choice only asks (:832-848).
                  Its presses are its own (Mac: the row's button does not
                  cover it). */}
                  <select
                    className="popup space-row-profile"
                    aria-label={t('linux.settings.spaces.profilePicker.label')}
                    value={listed ? space.profileId : ''}
                    disabled={space.profileLocked}
                    onClick={(event) => {
                      event.stopPropagation();
                    }}
                    onDoubleClick={(event) => {
                      event.stopPropagation();
                    }}
                    onChange={(event) => {
                      const profile = event.target.value;
                      if (profile !== space.profileId) {
                        setChanging({ space: space.id, profile, scope: pinScope });
                      }
                    }}
                  >
                    {!listed && <option value="" disabled />}
                    {profiles.map((profile) => (
                      <option key={profile.id} value={profile.id}>
                        {profile.name}
                      </option>
                    ))}
                  </select>
                </div>
              );
            })}
          </div>
          <div className="profile-toolbar">
            <button
              type="button"
              className="profile-tool"
              title={t('settings.spaces.newButtonTooltip')}
              aria-label={t('settings.spaces.newButtonTooltip')}
              onClick={() => {
                setCreating(true);
              }}
            >
              +
            </button>
            {/* Mac toolbarDivider, :395-399. */}
            <span className="profile-tool-divider" role="separator" aria-orientation="vertical" />
            <button
              type="button"
              className="profile-tool"
              title={t('settings.spaces.deleteButtonTooltip')}
              aria-label={t('settings.spaces.deleteButtonTooltip')}
              disabled={!selected?.deletable}
              onClick={() => {
                if (selected?.deletable) setDeleting({ space: selected.id, scope: pinScope });
              }}
            >
              {'\u2212'}
            </button>
            {/* Mac toolbarDivider, :395-399. */}
            <span className="profile-tool-divider" role="separator" aria-orientation="vertical" />
            <button
              type="button"
              className="profile-tool"
              title={t('settings.spaces.renameButtonTooltip')}
              aria-label={t('settings.spaces.renameButtonTooltip')}
              disabled={!selected}
              onClick={() => {
                if (selected) begin(selected);
              }}
            >
              <PencilIcon />
            </button>
          </div>
        </section>
        <section className="spaces-detail">
          {selected === undefined ? (
            <p className="muted">{t('settings.spaces.details.emptyPlaceholder')}</p>
          ) : (
            // Keyed by Space: another Space starts with a fresh search and no popup.
            <div key={selected.id} className="spaces-detail-cards">
              <SpaceIconCard
                icon={selected.icon}
                onChoose={(icon) => {
                  host.setSpaceIcon(selected.id, icon);
                }}
              />
              <SpaceColorRow
                theme={selected.theme}
                onChoose={(theme) => {
                  host.setSpaceTheme(selected.id, theme);
                }}
              />
            </div>
          )}
        </section>
      </div>
      {/* Mac :60-62: the first card under the two columns. */}
      <section className="spaces-card pin-scope-card">
        <PinnedTabScopeRow
          scope={pinScope}
          answers={pinScopeAnswers}
          // The request names the selected Space; there is always one while
          // the client lists a Space (the store keeps at least one).
          disabled={selectedId === undefined}
          onChange={(scope) => {
            // The preferred owner when the Phi window used last shows none
            // (Mac :616, PhiChromiumCoordinator.swift:1145).
            if (selectedId !== undefined) host.setPinScope(scope, selectedId);
          }}
        />
      </section>
      {changing && changeSpace && changeProfile && (
        <ConfirmChangeProfile
          profile={changeProfile.name}
          pinScope={changing.scope}
          onCancel={() => {
            setChanging(null);
            list.current?.focus();
          }}
          onChange={() => {
            setChanging(null);
            list.current?.focus();
            host.changeSpaceProfile(changeSpace.id, changeProfile.id);
          }}
        />
      )}
      {creating && (
        <NewSpaceDialog
          host={host}
          profiles={profiles}
          // Mac newSpace (:785-794): the selected Space's profile, else the
          // default Space's, else the default profile.
          profileId={
            selected?.profileId ??
            spaces.find((s) => s.id === defaultSpace)?.profileId ??
            profiles.find((p) => p.isDefault)?.id ??
            profiles[0]?.id ??
            ''
          }
          theme={selected?.theme ?? ''}
          onClose={closeCreating}
        />
      )}
      {deleting && confirming && (
        <ConfirmDeleteSpace
          name={confirming.name}
          pinScope={deleting.scope}
          onCancel={() => {
            setDeleting(null);
            list.current?.focus();
          }}
          onDelete={() => {
            setDeleting(null);
            list.current?.focus();
            host.deleteSpace(confirming.id);
          }}
        />
      )}
    </div>
  );
}
