// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useMemo, useRef, useState } from 'react';
import {
  CATEGORIES,
  isOn,
  needsDownload,
  type Picks,
  summary,
  togglesToTurnOff,
  withPicks,
} from './content-blocking-rules';
import type {
  ContentBlockingCategory,
  ContentBlockingState,
  ProfileSettings,
  SettingsHost,
} from './host';
import { t } from './i18n';
import { RuleSetSheet } from './RuleSetSheet';
import { ToggleRow } from './ToggleRow';

const TITLES: Readonly<Record<ContentBlockingCategory, string>> = {
  ads: t('settings.privacy.contentBlocking.blockAds'),
  cookie_banners: t('settings.privacy.contentBlocking.blockCookieBanners'),
  trackers: t('settings.privacy.contentBlocking.blockTrackers'),
};

const NO_PICKS: Picks = { switches: {}, lists: new Map(), removed: new Set() };

/** Three sliders (Mac's SF Symbol "slider.horizontal.3", ContentBlockingSettingsSection.swift:180). */
function SlidersIcon() {
  return (
    <svg width="14" height="14" viewBox="0 0 16 16" aria-hidden="true">
      <path
        d="M1.5 3.5h7M12.5 3.5h2M1.5 8h2M7.5 8h7M1.5 12.5h7M12.5 12.5h2"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.3"
        strokeLinecap="round"
      />
      <g fill="none" stroke="currentColor" strokeWidth="1.3">
        <circle cx="10.5" cy="3.5" r="1.6" />
        <circle cx="5.5" cy="8" r="1.6" />
        <circle cx="10.5" cy="12.5" r="1.6" />
      </g>
    </svg>
  );
}

/**
 * The small print under the card (Mac :129-143): the rules could not be
 * built, with the framework's reason, or a switch is on with nothing
 * downloaded. The other states say nothing.
 */
function notesOf(state: ContentBlockingState | null): readonly string[] {
  if (state?.status === 'degraded') {
    const line = t('settings.privacy.contentBlocking.status.degraded');
    return state.statusDetail === '' ? [line] : [line, state.statusDetail];
  }
  if (state?.status === 'no_lists') return [t('settings.privacy.contentBlocking.status.noLists')];
  return [];
}

/**
 * "Content blocking" in a profile's card (Mac
 * ContentBlockingSettingsSection.swift): the three switches, each with the
 * button that opens its rule sets. A switch goes on only with a usable rule
 * set: without one its press opens the sheet, and the switch goes on when
 * the sheet closes with something usable (:103-118). A switch left with
 * nothing usable is turned off while the card is on the screen (:92-98), and
 * not again until a state has shown it off.
 */
export function ContentBlockingSection({
  host,
  profileId,
  settings,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly settings: ProfileSettings;
}) {
  const said = settings.contentBlocking;
  // What the user changed counts at once, for the sheet's Done too, until the
  // client's next word of this profile, which is the truth again.
  const [picked, setPicked] = useState<{ picks: Picks; against: ProfileSettings } | null>(null);
  const picks = picked?.against === settings ? picked.picks : NO_PICKS;
  const state = useMemo(
    () => (said === null || picks === NO_PICKS ? said : withPicks(said, picks)),
    [said, picks],
  );
  const [sheet, setSheet] = useState<{
    category: ContentBlockingCategory;
    enablesOnClose: boolean;
  } | null>(null);
  // What was pressed to open the sheet: it has the keyboard again after it.
  const opener = useRef<Element | null>(null);

  // The switches turned off here that no state has shown off since. The client
  // sends the state again when the write is refused: answering that with the
  // same write would never end. Another profile's card starts with none.
  const turnedOff = useRef(new Set<ContentBlockingCategory>());
  useEffect(() => {
    if (said === null) return;
    for (const category of CATEGORIES) {
      if (!isOn(category, said)) turnedOff.current.delete(category);
    }
    for (const category of togglesToTurnOff(said)) {
      if (turnedOff.current.has(category)) continue;
      turnedOff.current.add(category);
      host.setContentBlocking(profileId, category, false);
    }
  }, [host, profileId, said]);

  const set = (category: ContentBlockingCategory, on: boolean) => {
    setPicked({
      picks: { ...picks, switches: { ...picks.switches, [category]: on } },
      against: settings,
    });
    host.setContentBlocking(profileId, category, on);
  };
  const setList = (listId: string, checked: boolean) => {
    setPicked({
      picks: { ...picks, lists: new Map(picks.lists).set(listId, checked) },
      against: settings,
    });
    host.setContentBlockingList(profileId, listId, checked);
  };
  // No question; the list is back if the client's next state still has it
  // (Mac ContentBlockingSettings.swift:387-403).
  const removeList = (listId: string) => {
    setPicked({
      picks: { ...picks, removed: new Set(picks.removed).add(listId) },
      against: settings,
    });
    host.removeContentBlockingCustomList(profileId, listId);
  };
  const open = (category: ContentBlockingCategory, enablesOnClose: boolean) => {
    // The card behind an open sheet is still within reach of the Tab key.
    if (sheet !== null) return;
    opener.current = document.activeElement;
    setSheet({ category, enablesOnClose });
  };
  const close = () => {
    if (sheet?.enablesOnClose && state !== null && !needsDownload(sheet.category, state)) {
      set(sheet.category, true);
    }
    setSheet(null);
    if (opener.current instanceof HTMLElement) opener.current.focus();
  };

  return (
    <>
      <h3 className="subsection-title">{t('settings.privacy.contentBlocking.title')}</h3>
      <div className="profile-card content-blocking">
        {CATEGORIES.map((category) => {
          const on = state !== null && isOn(category, state);
          return (
            <ToggleRow
              key={category}
              title={TITLES[category]}
              description={
                on && !needsDownload(category, state) ? summary(category, state) : undefined
              }
              on={on}
              disabled={state === null}
              extra={(titleId) =>
                state !== null && (
                  <button
                    type="button"
                    className="rule-sets-button"
                    title={t('settings.privacy.contentBlocking.summary.help')}
                    aria-label={t('settings.privacy.contentBlocking.summary.help')}
                    aria-describedby={titleId}
                    onClick={() => {
                      open(category, false);
                    }}
                  >
                    <SlidersIcon />
                  </button>
                )
              }
              onChange={(value) => {
                if (value && state !== null && needsDownload(category, state)) open(category, true);
                else set(category, value);
              }}
            />
          );
        })}
      </div>
      {notesOf(state).map((line) => (
        <p key={line} className="hint content-blocking-note">
          {line}
        </p>
      ))}
      {sheet !== null && (
        <RuleSetSheet
          host={host}
          profileId={profileId}
          category={sheet.category}
          state={state}
          onCheck={setList}
          onRemove={removeList}
          onClose={close}
        />
      )}
    </>
  );
}
