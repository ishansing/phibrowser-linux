// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId } from 'react';
import type { SettingsHost, SyncReplaceOffer, SyncReplaceRefusal } from './host';
import { formatCount, t, tn } from './i18n';

/**
 * The method page and the confirmation of "Use your account's data",
 * as Mac's data-core branch draws them
 * (DataCoreReplaceMethodPage and DataCoreReplaceConfirmPage,
 * DataCoreSetupView.swift:836-1104, VIEW below). The client sends the core's
 * counts; every word is chosen here. "Mac" in Mac's texts is "device".
 */

type Kind = 'profiles' | 'spaces' | 'bookmarks' | 'pinnedTabs' | 'urlRules';
/** A kind and its count; null when the core does not know it (VIEW:839-845). */
type Row = readonly [Kind, number | null];

/** Each kind's plural pair (VIEW:871-889). */
const COUNTS = {
  profiles: 'sync.pairing.count.profiles',
  spaces: 'sync.pairing.count.spaces',
  bookmarks: 'sync.pairing.count.bookmarks',
  pinnedTabs: 'sync.pairing.count.pinnedTabs',
  urlRules: 'sync.pairing.count.urlRules',
} as const;

/** A count in words, or the kind's name when unknown (VIEW:842-845, :891-903). */
function phrase([kind, count]: Row): string {
  if (count === null) {
    switch (kind) {
      case 'bookmarks':
        return t('sync.pairing.kind.bookmarks');
      case 'pinnedTabs':
        return t('sync.pairing.kind.pinnedTabs');
      case 'urlRules':
        return t('sync.pairing.kind.urlRules');
      case 'profiles':
      case 'spaces':
        return '';
    }
  }
  return tn(COUNTS[kind], count, formatCount(count));
}

/** One comparison line: the label, then every kind, joined (VIEW:847-853). */
function line(label: string, rows: readonly Row[]): string {
  return rows.reduce(
    (text, row) => t('sync.pairing.method.compare.join', text, phrase(row)),
    label,
  );
}

function deviceRows(offer: SyncReplaceOffer): Row[] {
  const { device } = offer;
  return [
    ['profiles', device.profiles],
    ['spaces', device.spaces],
    ['bookmarks', device.bookmarks],
    ['pinnedTabs', device.pins],
    ['urlRules', device.rules],
  ];
}

function accountRows(offer: SyncReplaceOffer): Row[] {
  const { account } = offer;
  return [
    ['profiles', account.profiles],
    ['spaces', account.spaces],
    ['bookmarks', account.items?.bookmarks ?? null],
    ['pinnedTabs', account.items?.pins ?? null],
    ['urlRules', account.items?.rules ?? null],
  ];
}

/** One of the method page's two choices: a plain button with title, badge and detail (VIEW:951-971). */
function Choice({
  title,
  detail,
  recommended,
  onPress,
}: {
  readonly title: string;
  readonly detail: string;
  readonly recommended: boolean;
  readonly onPress: () => void;
}) {
  const detailId = useId();
  return (
    <button
      type="button"
      className="sync-replace-choice"
      aria-label={title}
      aria-describedby={detailId}
      onClick={onPress}
    >
      <span className="sync-replace-choice-head">
        <span className="sync-replace-choice-title">{title}</span>
        {recommended && <span className="badge">{t('sync.pairing.method.recommended')}</span>}
      </span>
      <span id={detailId} className="sync-replace-choice-detail">
        {detail}
      </span>
    </button>
  );
}

/** The method page (VIEW:907-949): what each side holds, then Merge or the account's data. */
export function SyncMethodPage({
  host,
  offer,
  titleId,
}: {
  readonly host: SettingsHost;
  readonly offer: SyncReplaceOffer;
  readonly titleId: string;
}) {
  return (
    <div className="sync-pairing">
      <h2 id={titleId} className="dialog-title sync-setup-title">
        {t('linux.sync.pairing.method.title')}
      </h2>
      <p className="sync-setup-text">{t('linux.sync.pairing.method.explanation')}</p>
      <div className="sync-replace-compare">
        <p>{line(t('linux.sync.pairing.method.compare.thisMac'), deviceRows(offer))}</p>
        <p>{line(t('sync.pairing.method.compare.account'), accountRows(offer))}</p>
      </div>
      <Choice
        title={t('linux.sync.pairing.method.merge.title')}
        detail={t('sync.pairing.method.merge.detail')}
        recommended
        onPress={() => {
          host.chooseSyncSetupMerge();
        }}
      />
      <Choice
        title={t('sync.pairing.method.useAccount.title')}
        detail={t('linux.sync.pairing.method.useAccount.detail')}
        recommended={false}
        onPress={() => {
          host.chooseSyncSetupAccountData();
        }}
      />
    </div>
  );
}

/** "1 profile: Home" or "2 profiles: Home, Travel" (VIEW:1092-1103; String(format:): no separator). */
function profilesText(names: readonly string[]): string {
  const joined = names.join(', ');
  return names.length === 1
    ? t('sync.pairing.replaceLocal.removedProfile', joined)
    : t('sync.pairing.replaceLocal.removedProfiles', names.length, joined);
}

function Line({ text, caption }: { readonly text: string; readonly caption?: string | undefined }) {
  return (
    <div className="sync-replace-line">
      <span>{text}</span>
      {caption !== undefined && <span className="sync-replace-caption">{caption}</span>}
    </div>
  );
}

/**
 * A card of the confirmation (VIEW:1055-1082): the counted kinds above zero
 * and those that cannot be counted, then "Synced settings", then the removed
 * Profiles.
 */
function Card({
  header,
  rows,
  profiles,
  spacesCaption,
}: {
  readonly header: string;
  readonly rows: readonly Row[];
  readonly profiles: readonly string[];
  readonly spacesCaption?: string;
}) {
  const listed = rows.filter(([, count]) => count === null || count > 0);
  return (
    <section className="sync-replace-card">
      <h3 className="sync-replace-card-header">{header}</h3>
      {listed.map((row) => (
        <Line
          key={row[0]}
          text={phrase(row)}
          caption={row[0] === 'spaces' ? spacesCaption : undefined}
        />
      ))}
      <Line text={t('sync.pairing.kind.syncedSettings')} />
      {profiles.length > 0 && (
        <Line
          text={profilesText(profiles)}
          caption={
            profiles.length === 1
              ? t('linux.sync.pairing.replaceLocal.removedProfileData')
              : t('linux.sync.pairing.replaceLocal.removedProfilesData')
          }
        />
      )}
    </section>
  );
}

/**
 * The confirmation (VIEW:984-1031). Replace (no default) sits before Back,
 * the default button: Return is Back, whatever has the keyboard (the layer
 * catches it, VIEW:1030).
 */
export function SyncConfirmReplacePage({
  host,
  offer,
  planChanged,
  titleId,
}: {
  readonly host: SettingsHost;
  readonly offer: SyncReplaceOffer;
  readonly planChanged: boolean;
  readonly titleId: string;
}) {
  // The Spaces other than the default one, which is seeded anew (VIEW:1033-1039).
  const removed: Row[] = [
    ['spaces', offer.device.spaces > 0 ? offer.device.spaces - 1 : 0],
    ['bookmarks', offer.device.bookmarks],
    ['pinnedTabs', offer.device.pins],
    ['urlRules', offer.device.rules],
  ];
  return (
    <div className="sync-pairing">
      <h2 id={titleId} className="dialog-title sync-setup-title">
        {t('linux.sync.pairing.replaceLocal.title')}
      </h2>
      {planChanged && (
        <p className="sync-pairing-note">{t('linux.sync.core.replace.planChanged')}</p>
      )}
      <p className="sync-setup-text">{t('linux.sync.pairing.replaceLocal.explanation')}</p>
      <div className="sync-replace-cards">
        <Card
          header={t('linux.sync.pairing.replaceLocal.removedHeader')}
          rows={removed}
          profiles={offer.removedProfiles}
          spacesCaption={t('sync.pairing.replaceLocal.spacesCloseTabs')}
        />
        <Card
          header={t('sync.pairing.replaceLocal.downloadedHeader')}
          rows={accountRows(offer)}
          profiles={[]}
        />
      </div>
      {offer.defaultUnavailable && (
        <p className="sync-setup-text">{t('linux.sync.pairing.replaceLocal.defaultUnavailable')}</p>
      )}
      <p className="sync-pairing-hint">{t('sync.pairing.replaceLocal.untouched')}</p>
      <div className="sync-pairing-buttons sync-replace-buttons">
        <button
          type="button"
          className="button"
          disabled={!offer.replaceable}
          onClick={() => {
            host.replaceSyncSetupData();
          }}
        >
          {t('linux.sync.pairing.replaceLocal.apply')}
        </button>
        <button
          type="button"
          className="button primary"
          onClick={() => {
            host.backToSyncSetupMethod();
          }}
        >
          {t('sync.pairing.back')}
        </button>
      </div>
    </div>
  );
}

/** Why the replace was not started (VIEW:465-508). */
function refusalText(refusal: SyncReplaceRefusal | null): string {
  switch (refusal) {
    case 'notCurrent':
      return t('sync.core.replace.refused.notCurrent');
    case 'importing':
      return t('linux.sync.core.replace.refused.importing');
    case 'agentRunning':
      return t('sync.core.replace.refused.agent');
    case 'defaultSpace':
      return t('linux.sync.core.replace.refused.defaultSpace');
    case 'windowsStayed':
      return t('sync.core.replace.refused.windows');
    case 'history':
      return t('linux.sync.core.replace.refused.history');
    case 'pendingWork':
      return t('linux.sync.core.replace.refused.pendingWork');
    case 'importedData':
      return t('linux.sync.core.replace.refused.importedData');
    case 'profileNotDeletable':
      return t('sync.core.replace.refused.profile');
    case 'unknown':
    case null:
      return t('linux.sync.core.replace.refused.unknown');
  }
}

/** The refused page's message (VIEW:247-251). */
export function SyncRefusalMessage({ refusal }: { readonly refusal: SyncReplaceRefusal | null }) {
  return <p className="sync-setup-text">{refusalText(refusal)}</p>;
}
