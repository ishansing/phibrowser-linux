// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useState } from 'react';
import { ContentBlockingSection } from './ContentBlockingSection';
import {
  ARCHIVE_INTERVALS,
  type ArchiveInterval,
  type DataPage,
  type ProfileSettings,
  type SettingsHost,
} from './host';
import { t } from './i18n';

/**
 * The search engine pop-up (Mac ProfileDetailSettingsView.swift:104-130,
 * :331-350): a spinner until the client has said, "Unavailable" for no
 * list, the pick shown at once and the client's value again after a
 * refused set.
 */
function SearchEngineControl({
  host,
  profileId,
  settings,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly settings: ProfileSettings;
}) {
  // A pick is shown until the client's next word of this profile, which is
  // the truth (the new engine, or the old one after a refused set).
  const [picked, setPicked] = useState<{ value: string; against: ProfileSettings } | null>(null);
  const shown = picked !== null && picked.against === settings ? picked.value : settings.engine;
  const label = t('settings.profiles.details.searchEngineLabel');
  if (settings.loading || settings.engines === null) {
    return <span className="spinner" role="progressbar" aria-label={label} />;
  }
  if (settings.engines.length === 0) {
    return <span className="muted">{t('settings.profiles.searchEngine.unavailableStatus')}</span>;
  }
  return (
    <select
      className="popup"
      aria-label={label}
      value={shown}
      onChange={(event) => {
        setPicked({ value: event.target.value, against: settings });
        host.setEngine(profileId, event.target.value);
      }}
    >
      {settings.engines.map((engine) => (
        <option key={engine.keyword} value={engine.keyword}>
          {engine.name}
        </option>
      ))}
    </select>
  );
}

/** The last path component, as Mac shows it (:176-182, NSString lastPathComponent); "/" stays "/". */
function folderName(path: string): string {
  const trimmed = path.replace(/\/+$/, '');
  if (trimmed === '') return path === '' ? '' : '/';
  return trimmed.slice(trimmed.lastIndexOf('/') + 1);
}

/**
 * The download location button (Mac ProfileDetailSettingsView.swift:155-182):
 * a spinner while the profile loads, then the folder's name, or
 * "Choose\u2026" when there is none; the whole path is its tooltip (Mac shows
 * none: a small Linux addition). A press asks the client for the system's
 * dialog; the client sends the new state.
 */
function DownloadLocationControl({
  host,
  profileId,
  settings,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly settings: ProfileSettings;
}) {
  if (settings.loading) {
    return (
      <span
        className="spinner"
        role="progressbar"
        aria-label={t('settings.profiles.details.downloadLocationLabel')}
      />
    );
  }
  const hasFolder = settings.downloadDir !== '';
  return (
    <button
      type="button"
      className="folder-button"
      title={hasFolder ? settings.downloadDir : undefined}
      onClick={() => {
        host.chooseFolder(profileId);
      }}
    >
      {hasFolder
        ? folderName(settings.downloadDir)
        : t('settings.profiles.downloadLocation.choosePlaceholder')}
    </button>
  );
}

/** Mac's titles of the choices (TabArchiveSettingsView.swift:66-78). */
const ARCHIVE_TITLES: Readonly<Record<ArchiveInterval, string>> = {
  0: t('tabArchive.settings.off'),
  720: t('tabArchive.settings.twelveHours'),
  1440: t('tabArchive.settings.oneDay'),
  4320: t('tabArchive.settings.threeDays'),
  10080: t('tabArchive.settings.oneWeek'),
  43200: t('tabArchive.settings.thirtyDays'),
};

/**
 * "Archive tabs after" (Mac TabArchiveSettingsView.swift:
 * 14-60): a pop-up of Mac's choices, the pick shown at once and the client's
 * value again after its next word; disabled while the client has no value
 * (Mac :42) and Mac's error line under it (:44).
 */
function ArchiveControl({
  host,
  profileId,
  settings,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly settings: ProfileSettings;
}) {
  const [picked, setPicked] = useState<{
    value: ArchiveInterval;
    against: ProfileSettings;
  } | null>(null);
  const shown =
    picked !== null && picked.against === settings ? picked.value : (settings.archiveAfter ?? 0);
  return (
    <select
      className="popup"
      aria-label={t('tabArchive.settings.timing')}
      value={String(shown)}
      disabled={settings.archiveAfter === null}
      onChange={(event) => {
        const value = ARCHIVE_INTERVALS.find((minutes) => String(minutes) === event.target.value);
        if (value === undefined) return;
        setPicked({ value, against: settings });
        host.setArchiveAfter(profileId, value);
      }}
    >
      {ARCHIVE_INTERVALS.map((minutes) => (
        <option key={minutes} value={String(minutes)}>
          {ARCHIVE_TITLES[minutes]}
        </option>
      ))}
    </select>
  );
}

/** Mac's three data links and their titles (ProfileDetailSettingsView.swift:253-265). */
const DATA_LINKS: readonly { readonly page: DataPage; readonly label: string }[] = [
  { page: 'privacy', label: t('settings.profiles.dataLinks.privacyAndSecurity') },
  { page: 'notifications', label: t('settings.profiles.dataLinks.notifications') },
  { page: 'clearBrowserData', label: t('settings.profiles.dataLinks.clearBrowsingData') },
];

/**
 * "Your Data and Settings" (Mac :267-295): each row opens a page in a
 * browser window of the profile. Only a Space can hold one, so without a
 * Space the rows are disabled and the note says why.
 */
function DataLinks({
  host,
  profileId,
  spaceCount,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly spaceCount: number | undefined;
}) {
  const hasSpace = spaceCount !== undefined && spaceCount > 0;
  return (
    <>
      <h3 className="subsection-title">{t('settings.profiles.dataLinks.sectionTitle')}</h3>
      <div className={hasSpace ? 'link-rows' : 'link-rows unavailable'}>
        {DATA_LINKS.map(({ page, label }) => (
          <button
            key={page}
            type="button"
            className="link-row"
            disabled={!hasSpace}
            onClick={() => {
              host.openPage(profileId, page);
            }}
          >
            {label}
          </button>
        ))}
      </div>
      {spaceCount === 0 && (
        <p className="hint link-note">{t('settings.profiles.dataLinks.unavailableWithoutSpace')}</p>
      )}
    </>
  );
}

/**
 * One profile's settings (Mac ProfileDetailSettingsView.swift:52-75, without
 * Folio, which Linux does not have): Search Engine, Download Location,
 * Archive tabs after, content blocking and the data links. Shown by the
 * General pane for the sole profile and by the Profiles pane for the
 * selected one. It tells the client which profile
 * it shows and when it is taken down; `settings` is what the client last said
 * of that profile and of no other.
 */
export function ProfileSettingsCard({
  host,
  profileId,
  settings,
  spaceCount,
}: {
  readonly host: SettingsHost;
  /** "" for none to name (before the client's first state). */
  readonly profileId: string;
  readonly settings: ProfileSettings;
  /**
   * How many Spaces use the profile, the count of the Profiles list;
   * undefined while the client has not listed it.
   */
  readonly spaceCount: number | undefined;
}) {
  useEffect(() => {
    if (profileId === '') return undefined;
    host.showProfile(profileId);
    return () => {
      host.hideProfile(profileId);
    };
  }, [host, profileId]);
  return (
    <>
      <div className="profile-card">
        <div className="row">
          <span className="row-title">{t('settings.profiles.details.searchEngineLabel')}</span>
          <SearchEngineControl host={host} profileId={profileId} settings={settings} />
        </div>
        <div className="row">
          <span className="row-title">{t('settings.profiles.details.downloadLocationLabel')}</span>
          <DownloadLocationControl host={host} profileId={profileId} settings={settings} />
        </div>
      </div>
      {/* Its own card after the first, as Mac's (ProfileDetailSettingsView.swift:73). */}
      <div className="profile-card">
        <div className="row">
          <span className="row-title">{t('tabArchive.settings.title')}</span>
          <ArchiveControl host={host} profileId={profileId} settings={settings} />
        </div>
      </div>
      {settings.archiveError && <p className="field-error">{t('tabArchive.settings.error')}</p>}
      <ContentBlockingSection host={host} profileId={profileId} settings={settings} />
      <DataLinks host={host} profileId={profileId} spaceCount={spaceCount} />
    </>
  );
}
