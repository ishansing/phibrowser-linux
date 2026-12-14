// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, useSyncExternalStore, type RefObject } from 'react';
import { DEFAULT_FOOTER_BUTTONS, type ClientStore } from '../bridge';
import { askAreaMenu } from './area-menu';
import { boxOf } from './box-of';
import { BugIcon, DownloadsIcon, ProfileIcon } from './icons';
import { NotificationBulb } from './NotificationCard';
import { keepPageKeyboard } from './press-keyboard';
import { t } from './i18n';

/**
 * The sidebar's bottom bar (Mac SidebarBottomBar.swift:
 * 100-107, identifier sidebar.footer): from the window's edge the profile
 * button, the downloads button, then the bulb while there is a card
 * (:153-165; Linux has no memory button). The profile button opens its
 * menu (Mac ProfileButton.swift:94-107); the client places it above the
 * button and the menu covers the window, so a second press on the button only
 * closes it. The downloads button toggles the
 * downloads popup above it (:206-221); the client places it and tells the
 * press that closed it (downloads_button_press, as the "..." button's
 * more_press). While the New Space form covers the sidebar the buttons are
 * not drawn and the bar keeps its height (:644-649). While a download of the
 * window's profile runs, the downloads button has a progress bar under its
 * icon, and its arrow moves once for each new download (Mac
 * DownloadButton.swift:101-125). The profile and downloads buttons are drawn
 * only while their setting is on, and a bar with neither and no bulb is not
 * there (Mac :157-165, :598-619). A right click on the bar, over a button
 * too, asks for the tab area's menu (:529-535). At the page-side end, after
 * the flexible space, the feedback button for a signed-in user while its
 * setting is on; a press asks the client for the feedback form (Mac
 * :45, :130-131, :139-177, :392-430; SidebarViewController.swift:366-368).
 * The profile button draws the signed-in account's picture while the client
 * has one, else the placeholder (Mac ProfileButton.swift:74-88).
 */
export function SidebarFooter({
  client,
  covered = false,
  downloadsRef,
}: {
  readonly client: ClientStore;
  /** The New Space form covers the sidebar. */
  readonly covered?: boolean;
  /** The downloads button, the anchor of the popup Ctrl+J opens (NavButtons). */
  readonly downloadsRef?: RefObject<HTMLButtonElement | null>;
}) {
  const indicator = useSyncExternalStore(
    client.subscribe,
    () => client.getState().download_indicator,
  );
  const shows = useSyncExternalStore(
    client.subscribe,
    () => client.getState().footer_buttons ?? DEFAULT_FOOTER_BUTTONS,
  );
  const hasCard = useSyncExternalStore(
    client.subscribe,
    () => (client.getState().agent_notifications?.cards.length ?? 0) > 0,
  );
  // A button that is off plays nothing, as a covered one.
  const arrow = useArrowPlay(indicator?.started, covered || !shows.downloads);
  const feedback = shows.feedback && shows.signedIn;
  const present = shows.profile || shows.downloads || hasCard || feedback;
  // Listeners, not React props, as the tab area's (Sidebar.tsx): the bar is a
  // group, not a control.
  const bar = useRef<HTMLDivElement>(null);
  useEffect(() => {
    const element = bar.current;
    if (!element || covered) return;
    // As the empty tab area; a button hands the keyboard back on
    // its own press.
    const onDown = (event: MouseEvent) => {
      if (event.target instanceof Element && !event.target.closest('button')) {
        keepPageKeyboard(client, event);
      }
    };
    const onMenu = (event: MouseEvent) => {
      askAreaMenu(client, event);
    };
    element.addEventListener('mousedown', onDown);
    element.addEventListener('contextmenu', onMenu);
    return () => {
      element.removeEventListener('mousedown', onDown);
      element.removeEventListener('contextmenu', onMenu);
    };
  }, [client, covered, present]);
  if (!present) return null;
  return (
    <div
      ref={bar}
      className="sidebar-footer"
      role="group"
      aria-label={t('linux.app.sidebarFooter.regionName')}
      data-covered={covered ? '' : undefined}
      inert={covered}
    >
      {shows.profile && (
        <button
          type="button"
          className="sidebar-footer-button sidebar-footer-profile"
          aria-label={t('profile.button.accessibilityLabel')}
          aria-haspopup="menu"
          title={t('profile.button.accessibilityLabel')}
          onPointerDown={(event) => {
            // As the "..." button: the menu returns the keyboard to the web
            // page it was taken from (shell ABI rule 31).
            keepPageKeyboard(client, event.nativeEvent, { left: true });
          }}
          onClick={(event) => {
            client.send({
              type: 'profile_menu',
              ...boxOf(event.currentTarget.getBoundingClientRect()),
            });
          }}
        >
          {shows.avatar > 0 ? (
            // The client serves the signed-in account's picture under the
            // number it last told (Mac ProfileButton.swift:77-83).
            <img
              className="sidebar-footer-avatar"
              src={`/avatar/${String(shows.avatar)}.png`}
              alt=""
            />
          ) : (
            <ProfileIcon />
          )}
        </button>
      )}
      {shows.downloads && (
        <button
          ref={downloadsRef}
          type="button"
          className="sidebar-footer-button sidebar-footer-downloads"
          aria-label={t('linux.app.sidebarFooter.downloadsButton')}
          onPointerDown={(event) => {
            // As the "..." button: a left press that took the keyboard from
            // the web page hands it back first, so the popup returns it there
            // when it closes (shell ABI rule 31).
            keepPageKeyboard(client, event.nativeEvent, { left: true });
            client.send({ type: 'downloads_button_press', left: event.button === 0 });
          }}
          onClick={(event) => {
            client.send({
              type: 'downloads_button',
              ...boxOf(event.currentTarget.getBoundingClientRect()),
              view_width: window.innerWidth,
              view_height: window.innerHeight,
            });
          }}
        >
          <DownloadsIcon {...arrow} />
          <span
            className="sidebar-footer-progress"
            data-active={indicator?.active ? '' : undefined}
            aria-hidden="true"
          >
            <span
              className="sidebar-footer-progress-fill"
              style={{ width: `${String((indicator?.permille ?? 0) / 10)}%` }}
            />
          </span>
        </button>
      )}
      <NotificationBulb client={client} />
      {feedback && (
        <button
          type="button"
          className="sidebar-footer-button sidebar-footer-feedback"
          aria-label={t('sidebar.feedbackButton.tooltip')}
          title={t('sidebar.feedbackButton.tooltip')}
          onClick={() => {
            client.send({ type: 'feedback_button' });
          }}
        >
          <BugIcon />
        </button>
      )}
    </div>
  );
}

/**
 * The arrow's plays: one each time the count of new downloads (`started`)
 * goes up from what the page had. The first count it hears is only noted
 * (the page may be new, the downloads are not), and nothing plays while the
 * bar is covered.
 */
function useArrowPlay(started: number | undefined, covered: boolean) {
  const [step, setStep] = useState<{ started: number | undefined; play: number }>({
    started,
    play: 0,
  });
  const [played, setPlayed] = useState(0);
  if (started !== step.started) {
    const up = step.started !== undefined && started !== undefined && started > step.started;
    setStep({ started, play: up ? step.play + 1 : step.play });
    if (up && covered) setPlayed(step.play + 1);
  }
  return {
    play: step.play,
    playing: step.play > played,
    onPlayed: () => {
      setPlayed(step.play);
    },
  };
}
