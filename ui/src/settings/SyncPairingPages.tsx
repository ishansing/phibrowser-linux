// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ReactNode } from 'react';
import type {
  SettingsHost,
  SyncPairingAccountRow,
  SyncPairingChange,
  SyncPairingField,
  SyncPairingNote,
  SyncPairingProfile,
  SyncPairingRows,
  SyncPairingSpace,
  SyncPairingState,
  SyncPairingValue,
} from './host';
import { t } from './i18n';

/**
 * The pairing pages of the setup, as Mac's
 * data-core branch draws them (DataCorePairingPages, DataCoreSetupView.swift
 * :555-834, VIEW below): the Profiles, the Spaces and the review of what the
 * chosen Spaces of the account overwrite. The page keeps no draft: each menu
 * sends its choice, the core evaluates it and the client's next state shows
 * the row as chosen (Mac flow.choose, DataCoreSyncSetup.swift:894-910). Mac's
 * Menu is a <select>; each shows what the client sent, so it
 * holds an item for that value even when the value is not among the row's
 * options (Mac labels the menu from the draft, VIEW:645, :663, :734).
 */

/** The orange note (VIEW:568, :816-833). */
function noteText(note: SyncPairingNote): string {
  switch (note) {
    case 'incomplete':
      return t('sync.core.pairing.note.incomplete');
    case 'refused':
      return t('sync.core.pairing.note.refused');
    case 'reviewedAgain':
      return t('sync.core.pairing.note.reviewedAgain');
    case 'profileNotCreated':
      return t('linux.sync.core.pairing.note.profileNotCreated');
  }
}

/** A field's name in a change line (VIEW:788-803). */
function fieldName(field: SyncPairingField): string {
  switch (field) {
    case 'name':
      return t('sync.pairing.overwrite.field.name');
    case 'icon':
      return t('sync.pairing.overwrite.field.icon');
    case 'color':
      return t('sync.pairing.overwrite.field.color');
    case 'theme':
      return t('sync.pairing.overwrite.field.theme');
    case 'opacityLight':
    case 'opacityDark':
      return t('sync.core.pairing.overwrite.field.opacity');
  }
}

/** A field's value in a change line (VIEW:805-814). */
function valueText(value: SyncPairingValue): string {
  switch (value.kind) {
    case 'text':
    case 'icon':
      return value.text;
    case 'percent':
      return `${String(value.percent)}%`;
    case 'default':
      return t('sync.core.pairing.overwrite.default');
  }
}

/**
 * "<Field>: <local> -> <account>" with Mac's literal arrow U+2192 (VIEW:773):
 * not a catalog text on Mac, not here.
 */
function changeLine(change: SyncPairingChange): string {
  const arrow = '\u2192';
  return `${fieldName(change.field)}: ${valueText(change.local)} ${arrow} ${valueText(change.account)}`;
}

/** The names the rows show for ids (VIEW:625-631, :692-694, :714-716). */
function namesOf(rows: SyncPairingRows) {
  return {
    accountProfile: (id: string): string => {
      const name = rows.accountProfiles.find((profile) => profile.id === id)?.name ?? null;
      return name ?? t('linux.sync.core.pairing.unnamedProfile');
    },
    localProfile: (id: string): string =>
      rows.profiles.find((profile) => profile.id === id)?.name ?? id,
    accountSpace: (id: string): string =>
      rows.accountSpaces.find((space) => space.id === id)?.name ?? id,
  };
}

type Names = ReturnType<typeof namesOf>;

// A menu's values: an id with a prefix, so that no id is read as one of the
// fixed items.
const NEW = 'new';
const NONE = 'none';
const CREATE = 'create';
const ID = 'id:';
const idValue = (id: string) => `${ID}${id}`;
/** The id a menu value names; null for a fixed item. */
const idOf = (value: string): string | null =>
  value.startsWith(ID) ? value.slice(ID.length) : null;

/** The ids a menu lists: the row's options, and the current one after them when missing. */
function listed(options: readonly string[], current: string | null): readonly string[] {
  return current === null || options.includes(current) ? options : [...options, current];
}

function Row({
  name,
  value,
  disabled = false,
  onChoose,
  children,
}: {
  readonly name: string;
  readonly value: string;
  readonly disabled?: boolean;
  readonly onChoose: (value: string) => void;
  readonly children: ReactNode;
}) {
  return (
    <div className="sync-pairing-row">
      <span className="sync-pairing-name">{name}</span>
      <select
        className="sync-pairing-menu"
        aria-label={name}
        value={value}
        disabled={disabled}
        onChange={(event) => {
          onChoose(event.target.value);
        }}
      >
        {children}
      </select>
    </div>
  );
}

/** A Profile of this device (VIEW:639-655). */
function ProfileRow({
  host,
  profile,
  names,
}: {
  readonly host: SettingsHost;
  readonly profile: SyncPairingProfile;
  readonly names: Names;
}) {
  return (
    <Row
      name={profile.name}
      value={profile.selection === null ? NEW : idValue(profile.selection)}
      disabled={profile.fixed}
      onChoose={(value) => {
        host.chooseSyncPairingProfile(profile.id, idOf(value));
      }}
    >
      <option value={NEW}>{t('sync.pairing.profiles.registerAsNew')}</option>
      {listed(profile.options, profile.selection).map((id) => (
        <option key={id} value={idValue(id)}>
          {names.accountProfile(id)}
        </option>
      ))}
    </Row>
  );
}

/** An account Profile no Profile of this device stands for by its own row (VIEW:657-683). */
function AccountRow({
  host,
  row,
  names,
}: {
  readonly host: SettingsHost;
  readonly row: SyncPairingAccountRow;
  readonly names: Names;
}) {
  const { choice } = row;
  const adopter = typeof choice === 'string' ? null : choice.adoptedBy;
  return (
    <Row
      name={names.accountProfile(row.accountProfile)}
      value={typeof choice === 'string' ? choice : idValue(choice.adoptedBy)}
      onChoose={(value) => {
        const id = idOf(value);
        host.chooseSyncPairingAccountProfile(
          row.accountProfile,
          id !== null ? { adoptedBy: id } : value === CREATE ? CREATE : NONE,
        );
      }}
    >
      <option value={NONE}>{t('linux.sync.core.pairing.notOnThisMac')}</option>
      {(row.creatable || choice === CREATE) && (
        <option value={CREATE}>{t('linux.sync.core.pairing.createProfile')}</option>
      )}
      {listed(row.adopters, adopter).map((id) => (
        <option key={id} value={idValue(id)}>
          {names.localProfile(id)}
        </option>
      ))}
    </Row>
  );
}

/** A Space of this device (VIEW:730-753). */
function SpaceRow({
  host,
  space,
  names,
}: {
  readonly host: SettingsHost;
  readonly space: SyncPairingSpace;
  readonly names: Names;
}) {
  let value = '';
  if (space.accountSpace !== null) value = idValue(space.accountSpace);
  else if (space.addAsNew) value = NEW;
  return (
    <Row
      name={space.name}
      value={value}
      onChoose={(chosen) => {
        host.chooseSyncPairingSpace(space.id, idOf(chosen));
      }}
    >
      {value === '' && (
        <option value="" disabled>
          {t('sync.pairing.spaces.choosePlaceholder')}
        </option>
      )}
      <option value={NEW}>{t('sync.core.pairing.addSpaceAsNew')}</option>
      {listed(space.options, space.accountSpace).map((id) => (
        <option key={id} value={idValue(id)}>
          {names.accountSpace(id)}
        </option>
      ))}
    </Row>
  );
}

/** The review: what the chosen Spaces of the account overwrite (VIEW:758-786). */
function Review({ rows }: { readonly rows: SyncPairingRows }) {
  return (
    <>
      {rows.overwrites.length === 0 ? (
        <p className="sync-setup-text">{t('linux.sync.core.pairing.review.nothingOverwritten')}</p>
      ) : (
        <>
          <p className="sync-setup-text">{t('linux.sync.core.pairing.review.overwritten')}</p>
          {rows.overwrites.map((overwrite) => (
            <div key={overwrite.space} className="sync-pairing-overwrite">
              <strong>{overwrite.name}</strong>
              {overwrite.changes.map((change, index) => (
                <p key={index} className="sync-pairing-change">
                  {changeLine(change)}
                </p>
              ))}
            </div>
          ))}
        </>
      )}
      {rows.unassignedAccountSpaces > 0 && (
        <p className="sync-pairing-hint">
          {t('linux.sync.core.pairing.review.accountSpaces', rows.unassignedAccountSpaces)}
        </p>
      )}
    </>
  );
}

export function SyncPairingPages({
  host,
  pairing,
  titleId,
}: {
  readonly host: SettingsHost;
  readonly pairing: SyncPairingState;
  /** The layer names itself by this title. */
  readonly titleId: string;
}) {
  const { step, note, rows } = pairing;
  const names = namesOf(rows);
  let title: string;
  let content: ReactNode;
  switch (step) {
    case 'profiles':
      title = t('sync.pairing.profiles.title');
      content = (
        <>
          {rows.profiles.map((profile) => (
            <ProfileRow key={profile.id} host={host} profile={profile} names={names} />
          ))}
          {rows.accountRows.map((row) => (
            <AccountRow key={row.accountProfile} host={host} row={row} names={names} />
          ))}
        </>
      );
      break;
    case 'spaces':
      title = t('sync.pairing.spaces.title');
      content = (
        <>
          <div className="sync-pairing-row sync-pairing-heads">
            <span>{t('linux.sync.pairing.spaces.localColumn')}</span>
            <span className="sync-pairing-menu">{t('sync.pairing.spaces.accountColumn')}</span>
          </div>
          {rows.spaces.map((space) => (
            <SpaceRow key={space.id} host={host} space={space} names={names} />
          ))}
        </>
      );
      break;
    case 'review':
      title = t('sync.core.pairing.review.title');
      content = <Review rows={rows} />;
      break;
  }
  return (
    <div className="sync-pairing">
      <h2 id={titleId} className="dialog-title sync-setup-title">
        {title}
      </h2>
      {note !== null && <p className="sync-pairing-note">{noteText(note)}</p>}
      {rows.skipped > 0 && <p className="sync-pairing-hint">{t('sync.core.pairing.skipped')}</p>}
      {/* Busy while the core evaluates a choice (a Linux addition,
          invisible). */}
      <div className="sync-pairing-rows" aria-busy={pairing.evaluating ? true : undefined}>
        {content}
      </div>
      <div className="sync-pairing-buttons">
        {step !== 'profiles' && (
          <button
            type="button"
            className="button"
            onClick={() => {
              host.backSyncPairing();
            }}
          >
            {t('sync.recovery.entry.back')}
          </button>
        )}
        {step === 'review' ? (
          <button
            type="button"
            className="button primary sync-pairing-next"
            disabled={!rows.complete || pairing.evaluating}
            onClick={() => {
              host.finishSyncPairing();
            }}
          >
            {t('sync.pairing.finish')}
          </button>
        ) : (
          <button
            type="button"
            className="button primary sync-pairing-next"
            onClick={() => {
              host.continueSyncPairing();
            }}
          >
            {t('sync.pairing.continue')}
          </button>
        )}
      </div>
    </div>
  );
}
