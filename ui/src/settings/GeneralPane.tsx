// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ReactNode } from 'react';
import type {
  AppearanceChoice,
  LayoutMode,
  NewTabBehaviour,
  ProfileSettings,
  SettingsHost,
  SettingsState,
} from './host';
import { LayoutPicture } from '../shared/LayoutPicture';
import { ProfileSettingsCard } from './ProfileSettingsCard';
import { SpaceColorRow } from './SpaceColorRow';
import { t } from './i18n';

/**
 * A sketch of what each new-tab choice shows (Mac's cards carry pictures,
 * assets newtab-ntp and newtab-omibar, GeneralSettingView.swift:464-471;
 * drawn here instead of copied).
 */
function NewTabPicture({ behaviour }: { readonly behaviour: NewTabBehaviour }) {
  return (
    <svg className="card-picture" viewBox="0 0 120 72" aria-hidden="true">
      <rect x="1" y="1" width="118" height="70" rx="6" className="picture-frame" />
      <rect x="1" y="1" width="26" height="70" rx="6" className="picture-sidebar" />
      {behaviour === 'ntp' ? (
        <>
          <rect x="52" y="20" width="44" height="6" rx="3" className="picture-bar" />
          <rect x="44" y="34" width="14" height="14" rx="3" className="picture-tile" />
          <rect x="66" y="34" width="14" height="14" rx="3" className="picture-tile" />
          <rect x="88" y="34" width="14" height="14" rx="3" className="picture-tile" />
        </>
      ) : (
        <rect x="38" y="30" width="72" height="12" rx="4" className="picture-omnibox" />
      )}
    </svg>
  );
}

/**
 * A sketch of where the New Tab row goes (Mac's cards carry pictures, assets
 * newtab-top and newtab-bottom, GeneralSettingView.swift:505-510: a window
 * whose sidebar lists three tabs, the "+" row above or below them; drawn here
 * instead of copied).
 */
function NewTabPositionPicture({ atTop }: { readonly atTop: boolean }) {
  const barsY = atTop ? 28 : 12;
  const plusY = atTop ? 12 : 40;
  return (
    <svg className="card-picture" viewBox="0 0 120 72" aria-hidden="true">
      <rect x="1" y="1" width="118" height="70" rx="6" className="picture-frame" />
      <rect x="1" y="1" width="34" height="70" rx="6" className="picture-sidebar" />
      {[0, 1, 2].map((i) => (
        <rect
          key={i}
          x="6"
          y={barsY + i * 8}
          width="24"
          height="4"
          rx="2"
          className="picture-bar"
        />
      ))}
      <rect x="6" y={plusY} width="24" height="12" rx="3" className="picture-tile" />
      <path d={`M18 ${String(plusY + 3)}v6M15 ${String(plusY + 6)}h6`} className="picture-plus" />
    </svg>
  );
}

const NEW_TAB_POSITION_CARDS: readonly { readonly atTop: boolean; readonly label: string }[] = [
  { atTop: true, label: t('settings.general.newTabPosition.topOption') },
  { atTop: false, label: t('settings.general.newTabPosition.bottomOption') },
];

const NEW_TAB_CARDS: readonly { readonly behaviour: NewTabBehaviour; readonly label: string }[] = [
  { behaviour: 'ntp', label: t('settings.general.newTabShortcut.newTabPageOption') },
  { behaviour: 'omnibox', label: t('settings.general.newTabShortcut.addressBarOption') },
];

/**
 * A sketch of a window in each appearance, in the manner of Mac's assets
 * appearance-system, -light and -dark (GeneralSettingView.swift:265-275: a
 * window with a tab strip; System is half light, half dark); drawn here.
 * Its colours are fixed, whatever the page's own appearance.
 */
function AppearancePicture({ choice }: { readonly choice: AppearanceChoice }) {
  const half = (side: 'light' | 'dark', x: number, width: number) => (
    <g className={`appearance-${side}`}>
      <rect x={x} y="1" width={width} height="70" className="appearance-window" />
      <rect x={x} y="20" width={width} height="1" className="appearance-line" />
    </g>
  );
  return (
    <svg className="card-picture" viewBox="0 0 120 72" aria-hidden="true">
      <clipPath id={`appearance-clip-${choice}`}>
        <rect x="1" y="1" width="118" height="70" rx="6" />
      </clipPath>
      <g clipPath={`url(#appearance-clip-${choice})`}>
        {choice === 'system' ? (
          <>
            {half('light', 0, 60)}
            {half('dark', 60, 60)}
          </>
        ) : (
          half(choice, 0, 120)
        )}
        <g className={choice === 'dark' ? 'appearance-dark' : 'appearance-light'}>
          <rect x="10" y="6" width="30" height="15" rx="3" className="appearance-tab" />
        </g>
        <g className={choice === 'light' ? 'appearance-light' : 'appearance-dark'}>
          <rect x="64" y="7" width="24" height="9" rx="3" className="appearance-pill" />
        </g>
      </g>
      <rect x="1" y="1" width="118" height="70" rx="6" className="appearance-border" />
    </svg>
  );
}

/** Mac LayoutMode.allCases order (PhiPreferences.swift:30-33), without Comfortable. */
const LAYOUT_CARDS: readonly { readonly mode: LayoutMode; readonly label: string }[] = [
  { mode: 'balanced', label: t('settings.general.layoutMode.balancedOption') },
  { mode: 'performance', label: t('settings.general.layoutMode.performanceOption') },
];

const APPEARANCE_CARDS: readonly { readonly choice: AppearanceChoice; readonly label: string }[] = [
  { choice: 'system', label: t('themes.appearance.systemOption') },
  { choice: 'light', label: t('themes.appearance.lightOption') },
  { choice: 'dark', label: t('themes.appearance.darkOption') },
];

function Section({ title, children }: { readonly title: string; readonly children: ReactNode }) {
  return (
    <section className="section">
      <h2 className="section-title">{title}</h2>
      {children}
    </section>
  );
}

/**
 * The General pane: what of Mac's has a function on Linux:
 * Browsing / New tab behavior and Open new tabs, and the
 * "Profile" section (Mac GeneralSettingView.swift:611-656): the sole profile's card inline, or,
 * with more than one profile of the client's list (Linux has no agent
 * profile to leave out), the hint and the way to the Profiles pane, and
 * nothing else (the data links are the card's).
 */
export function GeneralPane({
  host,
  state,
  settingsOf,
  onOpenProfiles,
  onOpenSpaces,
}: {
  readonly host: SettingsHost;
  readonly state: SettingsState;
  /** What the page knows of a profile's settings. */
  readonly settingsOf: (profileId: string) => ProfileSettings;
  /** "Edit in Profiles settings\u2026" was pressed. */
  readonly onOpenProfiles: () => void;
  /** "Edit in Spaces settings\u2026" was pressed. */
  readonly onOpenSpaces: () => void;
}) {
  // The sole profile; before the client's list, whose the state's settings are.
  const sole = state.profiles[0]?.id ?? state.settingsProfile;
  const newTabTitle = t('settings.general.newTabShortcut.title');
  const appearanceTitle = t('settings.general.appearance.title');
  const layoutTitle = t('settings.general.layoutMode.title');
  const positionTitle = t('settings.general.newTabPosition.title');
  // The Theme section (Mac GeneralSettingView.swift:80-99): the default
  // Space's colour; with more than one stored Space it is locked (the Spaces
  // pane edits each).
  const target = state.spaces.find((s) => s.id === state.defaultSpace) ?? state.spaces[0];
  const locked = state.spaces.length > 1;
  return (
    <>
      <Section title={t('settings.general.theme.sectionTitle')}>
        <div className={locked ? 'theme-locked' : undefined}>
          {/* Keyed so an open popup is gone when the Space or the lock changes. */}
          <SpaceColorRow
            key={`${target?.id ?? ''}:${locked ? 'locked' : 'free'}`}
            theme={target?.theme ?? ''}
            disabled={locked || target === undefined}
            onChoose={(theme) => {
              if (target) host.setSpaceTheme(target.id, theme);
            }}
          />
        </div>
        {locked && <hr className="theme-divider" />}
        {locked && (
          <div className="row theme-hint-row">
            <span className="hint">
              {t('linux.settings.general.theme.perSpaceCustomizationHint')}
            </span>
            <button type="button" className="text-link" onClick={onOpenSpaces}>
              {t('settings.general.pinnedTabScope.openSpacesSettingsLink')}
            </button>
          </div>
        )}
      </Section>
      {/* Mac's section "Appearance" (GeneralSettingView.swift:160) opens with
          the "Layout mode" row (:162-173), then "Color
          appearance" (:177-191). */}
      <Section title={t('settings.general.appearance.sectionTitle')}>
        <div className="row row-top">
          <span className="row-title">{layoutTitle}</span>
          <div className="cards" role="radiogroup" aria-label={layoutTitle}>
            {LAYOUT_CARDS.map(({ mode, label }) => (
              <button
                key={mode}
                type="button"
                role="radio"
                aria-checked={state.layoutMode === mode}
                className="picture-card"
                onClick={() => {
                  host.setLayoutMode(mode);
                }}
              >
                <LayoutPicture mode={mode} className="card-picture" />
                <span>{label}</span>
              </button>
            ))}
          </div>
        </div>
        <div className="row row-top">
          <span className="row-title">{appearanceTitle}</span>
          <div className="cards" role="radiogroup" aria-label={appearanceTitle}>
            {APPEARANCE_CARDS.map(({ choice, label }) => (
              <button
                key={choice}
                type="button"
                role="radio"
                aria-checked={state.appearance === choice}
                className="picture-card"
                onClick={() => {
                  host.setAppearance(choice);
                }}
              >
                <AppearancePicture choice={choice} />
                <span>{label}</span>
              </button>
            ))}
          </div>
        </div>
      </Section>
      <Section title={t('settings.general.browsing.sectionTitle')}>
        <div className="row row-top">
          <span className="row-title">{newTabTitle}</span>
          <div className="cards" role="radiogroup" aria-label={newTabTitle}>
            {NEW_TAB_CARDS.map(({ behaviour, label }) => (
              <button
                key={behaviour}
                type="button"
                role="radio"
                aria-checked={state.newTab === behaviour}
                className="picture-card"
                onClick={() => {
                  host.setNewTab(behaviour);
                }}
              >
                <NewTabPicture behaviour={behaviour} />
                <span>{label}</span>
              </button>
            ))}
          </div>
        </div>
        {/* "Open new tabs" (Mac GeneralSettingView.swift:463-476). */}
        <div className="row row-top">
          <span className="row-title">{positionTitle}</span>
          <div className="cards" role="radiogroup" aria-label={positionTitle}>
            {NEW_TAB_POSITION_CARDS.map(({ atTop, label }) => (
              <button
                key={label}
                type="button"
                role="radio"
                aria-checked={state.newTabsAtTop === atTop}
                className="picture-card"
                onClick={() => {
                  host.setNewTabsAtTop(atTop);
                }}
              >
                <NewTabPositionPicture atTop={atTop} />
                <span>{label}</span>
              </button>
            ))}
          </div>
        </div>
      </Section>
      <Section title={t('settings.general.profile.sectionTitle')}>
        {state.profiles.length > 1 ? (
          <div className="row">
            <span className="hint">{t('settings.general.profile.multipleProfilesHint')}</span>
            <button type="button" className="text-link" onClick={onOpenProfiles}>
              {t('settings.general.profile.openProfilesSettingsLink')}
            </button>
          </div>
        ) : (
          <ProfileSettingsCard
            key={sole}
            host={host}
            profileId={sole}
            settings={settingsOf(sole)}
            spaceCount={state.profiles[0]?.spaceCount}
          />
        )}
      </Section>
    </>
  );
}
