// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useSyncExternalStore } from 'react';
import type { ClientStore } from '../bridge';
import { CloseIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';
import { t } from './i18n';

/**
 * The card's mark: Mac draws the account's Phi agent avatar and, without
 * one, the `sparkles` symbol in an 18 pt circle (NotificationMessageCardView
 * .swift:551-594). Linux has no Phi agent, so it always draws the fallback;
 * this is the page's own drawing of a sparkle, no symbol file.
 */
function AgentMark() {
  return (
    <span className="notification-mark" aria-hidden="true">
      <svg width="12" height="12" viewBox="0 0 16 16" focusable="false">
        <path
          fill="currentColor"
          d="M7 1.5l1.3 3.9 3.9 1.3-3.9 1.3L7 11.9 5.7 8 1.8 6.7l3.9-1.3zM12.5 9.5l.6 1.8 1.8.6-1.8.6-.6 1.8-.6-1.8-1.8-.6 1.8-.6z"
        />
      </svg>
    </span>
  );
}

/** The hide button's symbol: a bar with a chevron going down to it (the page's own drawing). */
function HideIcon() {
  return (
    <svg
      width="12"
      height="12"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.6"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M4.5 4.5L8 8l3.5-3.5M3 12h10" />
    </svg>
  );
}

/** The menu button's symbol: a bell (the page's own drawing; the menu sets the popup mode). */
function BellIcon() {
  return (
    <svg
      width="12"
      height="12"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.4"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M4 11V7.5a4 4 0 018 0V11l1 1H3zM6.5 13.5a1.5 1.5 0 003 0" />
    </svg>
  );
}

/** The bulb's symbol (the page's own drawing). */
function BulbIcon() {
  return (
    <svg
      width="16"
      height="16"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.3"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M8 1.75a4.25 4.25 0 00-2.5 7.7c.4.3.75.85.75 1.55h3.5c0-.7.35-1.25.75-1.55A4.25 4.25 0 008 1.75zM6.25 12.75h3.5M6.75 14.5h2.5" />
    </svg>
  );
}

/**
 * A left press that took the keyboard from the web page hands it back before the button acts:
 * the card's buttons and the bulb.
 */
function keepKeyboard(client: ClientStore) {
  return (event: React.MouseEvent) => {
    keepPageKeyboard(client, event.nativeEvent, { left: true });
  };
}

function PageIcon({ next }: { readonly next: boolean }) {
  return (
    <svg
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.8"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d={next ? 'M6 3l5 5-5 5' : 'M10 3L5 8l5 5'} />
    </svg>
  );
}

/**
 * The agents' notification card under the tab list (Mac's
 * sidebar form, NotificationMessageCardView.swift, SidebarViewController
 * .swift:1050-1075, :1586-1606): the card shown (the client's `current`),
 * the stack behind it and the pager when there are several. The texts are
 * plain text. No button takes the keyboard from the web page (Mac's card
 * does not): a left press that took it hands it
 * back before the button acts. The client owns the cards and the pager, and
 * says whether the card is drawn (`shown`: hidden, or muted and
 * not asked for with the bulb).
 */
export function NotificationCard({
  client,
  covered = false,
}: {
  readonly client: ClientStore;
  /**
   * The New Space form covers the sidebar: the card is not drawn until it
   * closes (Mac SidebarViewController.swift:1914-1916).
   */
  readonly covered?: boolean;
}) {
  const state = useSyncExternalStore(client.subscribe, () => client.getState().agent_notifications);
  // The protocol keeps `current` below the number of cards.
  const card = state?.cards[state.current];
  if (!card || !state.shown || covered) return null;
  const cards = state.cards;
  const several = cards.length > 1;
  const keep = keepKeyboard(client);
  const pager = (next: boolean) => (
    <button
      type="button"
      className="notification-page"
      aria-label={
        next ? t('linux.app.notifications.nextButton') : t('linux.app.notifications.previousButton')
      }
      onMouseDown={keep}
      onClick={() => {
        client.send({ type: next ? 'notification_next' : 'notification_previous' });
      }}
    >
      <PageIcon next={next} />
    </button>
  );
  return (
    <section className="notification-area" aria-label={t('linux.app.notifications.regionName')}>
      <div
        className="notification-card"
        role="group"
        aria-label={t('linux.app.notifications.cardName')}
        data-stacked={several ? '' : undefined}
      >
        <div className="notification-head">
          <AgentMark />
          {/* Mac's order: menu, close, hide (NotificationMessageCardView.swift:229-238). */}
          <div className="notification-head-buttons">
            <button
              type="button"
              className="notification-icon"
              aria-label={t('linux.app.notifications.menuButton')}
              aria-haspopup="menu"
              onMouseDown={keep}
              onClick={(event) => {
                // Mac opens the menu where the pointer pressed (:401); a key
                // press has no pointer: under the button.
                const box = event.currentTarget.getBoundingClientRect();
                const pointer = event.detail > 0;
                client.send({
                  type: 'notification_menu',
                  x: Math.max(0, Math.round(pointer ? event.clientX : box.left)),
                  y: Math.max(0, Math.round(pointer ? event.clientY : box.bottom + 2)),
                });
              }}
            >
              <BellIcon />
            </button>
            <button
              type="button"
              className="notification-icon"
              aria-label={t('linux.app.notifications.dismissButton')}
              onMouseDown={keep}
              onClick={() => {
                client.send({ type: 'notification_reject', guid: card.id });
              }}
            >
              <CloseIcon />
            </button>
            <button
              type="button"
              className="notification-icon"
              aria-label={t('linux.app.notifications.hideButton')}
              onMouseDown={keep}
              onClick={() => {
                client.send({ type: 'notification_hide' });
              }}
            >
              <HideIcon />
            </button>
          </div>
        </div>
        <div className="notification-text">
          <div className="notification-title">{card.title}</div>
          <div className="notification-message">{card.message}</div>
        </div>
        <div className="notification-actions">
          {several && pager(false)}
          <button
            type="button"
            className="notification-run"
            onMouseDown={keep}
            onClick={() => {
              client.send({ type: 'notification_accept', guid: card.id });
            }}
          >
            {card.button}
          </button>
          {several && pager(true)}
        </div>
      </div>
    </section>
  );
}

/**
 * The bulb in the sidebar's footer (Mac
 * SidebarBottomBar.swift:252-262, CardEntryButton :460-505): there while a
 * card is queued, shown or not; a press shows the cards (Mac showManually,
 * SidebarViewController.swift:1618-1621; a second press does not hide them).
 * Its press keeps the web page's keyboard as the card's buttons do.
 */
export function NotificationBulb({ client }: { readonly client: ClientStore }) {
  const state = useSyncExternalStore(client.subscribe, () => client.getState().agent_notifications);
  if (!state || state.cards.length === 0) return null;
  return (
    <button
      type="button"
      className="sidebar-footer-button notification-bulb"
      aria-label={t('linux.app.notifications.showButton')}
      onMouseDown={keepKeyboard(client)}
      onClick={() => {
        client.send({ type: 'notification_show' });
      }}
    >
      <BulbIcon />
    </button>
  );
}
