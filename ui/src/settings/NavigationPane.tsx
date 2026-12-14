// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId } from 'react';

import type { PeekPanelSize, SettingsHost, SettingsState } from './host';
import { t } from './i18n';
import { ToggleRow } from './ToggleRow';

/** The sizes in Mac's order (PeekPanelSize.allCases). */
const PEEK_SIZES: readonly { readonly size: PeekPanelSize; readonly label: string }[] = [
  { size: 'large', label: t('settings.navigations.peek.size.largeOption') },
  { size: 'medium', label: t('settings.navigations.peek.size.mediumOption') },
  { size: 'small', label: t('settings.navigations.peek.size.smallOption') },
];

/**
 * Mac's "Peek" section (NavigationsSettingsView.swift:101-163): the switch,
 * the automatic Peek of a pinned tab's or bookmark's links and its same-site
 * option (:121-139), and the card's width. The automatic row is disabled
 * while the switch is off (:127-128), the same-site row while either is off
 * (:138-139), the width while the switch is off (:160-161).
 */
function PeekSection({
  host,
  state,
}: {
  readonly host: SettingsHost;
  readonly state: SettingsState;
}) {
  const headingId = useId();
  const sizeTitle = t('settings.navigations.peek.size.title');
  return (
    <section className="section" aria-labelledby={headingId}>
      <h2 id={headingId} className="section-title">
        {t('settings.navigations.peek.sectionTitle')}
      </h2>
      <p className="hint section-hint">{t('settings.navigations.peek.sectionDescription')}</p>
      <ToggleRow
        title={t('settings.navigations.peek.enableToggle.title')}
        description={t('linux.navigations.peek.enableToggle.description')}
        on={state.peekView}
        onChange={(on) => {
          host.setPeekView(on);
        }}
      />
      <ToggleRow
        title={t('settings.navigations.peek.autoToggle.title')}
        description={t('settings.navigations.peek.autoToggle.description')}
        on={state.autoPeekView}
        disabled={!state.peekView}
        onChange={(on) => {
          host.setAutoPeekView(on);
        }}
      />
      <ToggleRow
        title={t('settings.navigations.peek.sameSiteToggle.title')}
        description={t('settings.navigations.peek.sameSiteToggle.description')}
        on={state.autoPeekSameSite}
        disabled={!state.peekView || !state.autoPeekView}
        onChange={(on) => {
          host.setAutoPeekSameSite(on);
        }}
      />
      <div className={state.peekView ? 'row' : 'row row-disabled'}>
        <span className="row-title">{sizeTitle}</span>
        <select
          className="popup"
          aria-label={sizeTitle}
          value={state.peekPanelSize}
          disabled={!state.peekView}
          onChange={(event) => {
            const picked = PEEK_SIZES.find(({ size }) => size === event.target.value);
            if (picked !== undefined) host.setPeekPanelSize(picked.size);
          }}
        >
          {PEEK_SIZES.map(({ size, label }) => (
            <option key={size} value={size}>
              {label}
            </option>
          ))}
        </select>
      </div>
    </section>
  );
}

/**
 * The Navigation pane: Mac's "Peek" section and, below it, its "URL Rules"
 * section with the one row that opens the URL rules editor (Mac
 * NavigationsSettingsView.swift:166-187: the title, the description under it,
 * a chevron). Mac's third section, Kiosk, has nothing on Linux.
 */
export function NavigationPane({
  host,
  state,
  onManageUrlRules,
}: {
  readonly host: SettingsHost;
  readonly state: SettingsState;
  readonly onManageUrlRules: () => void;
}) {
  return (
    <>
      <PeekSection host={host} state={state} />
      <section className="section">
        <h2 className="section-title">{t('settings.navigations.urlRules.sectionTitle')}</h2>
        <button type="button" className="row nav-row" onClick={onManageUrlRules}>
          <span className="nav-row-text">
            <span className="nav-row-title">{t('settings.navigations.urlRules.openButton')}</span>
            <span className="nav-row-description">
              {t('linux.navigations.urlRules.sectionDescription')}
            </span>
          </span>
          <span className="nav-row-chevron" aria-hidden="true">
            {'\u203A'}
          </span>
        </button>
      </section>
    </>
  );
}
