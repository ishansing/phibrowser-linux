// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { AgentNotificationCard } from '../bridge';
import { NotificationBulb, NotificationCard } from './NotificationCard';
import { makeClient, shellFocusedAt } from './test-helpers';

const ONE: AgentNotificationCard = {
  id: 'agent-notification:1',
  title: 'Ready <b>to</b> review',
  message: 'The report is done.\n<img src=x onerror=alert(1)>',
  button: 'Run',
};
const TWO: AgentNotificationCard = {
  id: 'agent-notification:2',
  title: 'Trip ideas',
  message: 'I can compare prices.',
  button: 'Compare',
};

// The slice says whether the stack is shown.
const SHOWN = { shown: true };

function setup() {
  const utils = makeClient();
  const view = render(<NotificationCard client={utils.client} />);
  const card = () => screen.getByRole('group', { name: 'Notification' });
  return { ...utils, view, card };
}

describe('notification card (Mac NotificationMessageCardView.swift)', () => {
  it('draws nothing before the client has sent a card, and nothing without one', () => {
    const { emit, view } = setup();
    expect(view.container.innerHTML).toBe('');
    emit({ agent_notifications: { cards: [], current: 0, shown: false } });
    expect(view.container.innerHTML).toBe('');
  });

  // Mac hides the card while the New Space form covers the sidebar
  // (SidebarViewController.swift:1914-1916) and shows it again after.
  it('is not drawn while the New Space form covers the sidebar', () => {
    const utils = makeClient();
    const view = render(<NotificationCard client={utils.client} covered />);
    utils.emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    expect(view.container.innerHTML).toBe('');
    view.rerender(<NotificationCard client={utils.client} covered={false} />);
    expect(screen.getByRole('group', { name: 'Notification' })).toBeTruthy();
  });

  // Every text is plain text: markup in it is shown, never run.
  it('draws the mark, the title, the text and the button as plain text', () => {
    const { emit, card, view } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    const box = card();
    expect(screen.getByRole('region', { name: 'Notifications' })).toBeTruthy();
    expect(within(box).getByText('Ready <b>to</b> review')).toBeTruthy();
    expect(within(box).getByText(/<img src=x onerror=alert\(1\)>/)).toBeTruthy();
    expect(view.container.querySelector('b, img')).toBeNull();
    expect(within(box).getByRole('button', { name: 'Run' })).toBeTruthy();
    expect(within(box).getByRole('button', { name: 'Dismiss' })).toBeTruthy();
    expect(box.querySelector('.notification-mark svg')).not.toBeNull();
  });

  // Mac :181-184, :306-333: the pager only with more than one card.
  it('has a pager and the stack only with several cards', () => {
    const { emit, card } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    expect(within(card()).queryByRole('button', { name: 'Previous' })).toBeNull();
    expect(within(card()).queryByRole('button', { name: 'Next' })).toBeNull();
    expect(card().hasAttribute('data-stacked')).toBe(false);
    emit({ agent_notifications: { cards: [ONE, TWO], current: 1, ...SHOWN } });
    expect(within(card()).getByRole('button', { name: 'Previous' })).toBeTruthy();
    expect(within(card()).getByRole('button', { name: 'Next' })).toBeTruthy();
    expect(card().hasAttribute('data-stacked')).toBe(true);
    // The card shown is the client's `current`.
    expect(within(card()).getByText('Trip ideas')).toBeTruthy();
    expect(within(card()).getByRole('button', { name: 'Compare' })).toBeTruthy();
  });

  it('sends what each button means for the card shown', () => {
    const { emit, card, bridge } = setup();
    emit({ agent_notifications: { cards: [ONE, TWO], current: 1, ...SHOWN } });
    fireEvent.click(within(card()).getByRole('button', { name: 'Compare' }));
    fireEvent.click(within(card()).getByRole('button', { name: 'Dismiss' }));
    fireEvent.click(within(card()).getByRole('button', { name: 'Previous' }));
    fireEvent.click(within(card()).getByRole('button', { name: 'Next' }));
    expect(bridge.sent).toEqual([
      { type: 'notification_accept', guid: 'agent-notification:2' },
      { type: 'notification_reject', guid: 'agent-notification:2' },
      { type: 'notification_previous' },
      { type: 'notification_next' },
    ]);
  });

  // The card does not take the keyboard (Mac's card does not):
  // a left press that took it from the web page hands it back first.
  it.each(['Run', 'Dismiss', 'Previous', 'Next', 'Hide', 'Notification settings'])(
    'gives the keyboard back to the web page when a press on %s took it',
    (name) => {
      const { emit, card, bridge } = setup();
      emit({ agent_notifications: { cards: [ONE, TWO], current: 0, ...SHOWN } });
      shellFocusedAt(8000);
      const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
      Object.defineProperty(down, 'timeStamp', { value: 7999 });
      within(card()).getByRole('button', { name }).dispatchEvent(down);
      expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
      shellFocusedAt(Number.NEGATIVE_INFINITY);
    },
  );

  it('leaves the keyboard in the shell page when it had it before the press', () => {
    const { emit, card, bridge } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    shellFocusedAt(6000);
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 9000 });
    within(card()).getByRole('button', { name: 'Run' }).dispatchEvent(down);
    expect(bridge.sent).toEqual([]);
    shellFocusedAt(Number.NEGATIVE_INFINITY);
  });

  // Mac's head (NotificationMessageCardView.swift:229-238): the
  // menu, the close box, the hide button, in that order.
  it('has the menu, the close box and the hide button in its head, in that order', () => {
    const { emit, card } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    const head = card().querySelector('.notification-head');
    expect(head).not.toBeNull();
    const names = within(head as HTMLElement)
      .getAllByRole('button')
      .map((button) => button.getAttribute('aria-label'));
    expect(names).toEqual(['Notification settings', 'Dismiss', 'Hide']);
  });

  it('sends the hide and, where it was pressed, the menu', () => {
    const { emit, card, bridge } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    fireEvent.click(within(card()).getByRole('button', { name: 'Hide' }));
    fireEvent.click(within(card()).getByRole('button', { name: 'Notification settings' }), {
      clientX: 214.4,
      clientY: 701.6,
      detail: 1,
    });
    expect(bridge.sent).toEqual([
      { type: 'notification_hide' },
      { type: 'notification_menu', x: 214, y: 702 },
    ]);
  });

  // Mac shouldShowInSidebar (NotificationCardManager.swift:59-69): hidden or
  // muted, the card is queued but not drawn.
  it('is not drawn while the client does not show the stack', () => {
    const { emit, view } = setup();
    emit({ agent_notifications: { cards: [ONE], current: 0, shown: false } });
    expect(view.container.innerHTML).toBe('');
  });
});

// The row at the sidebar's bottom with the bulb (Mac
// SidebarBottomBar.swift:252-262, CardEntryButton :460-505), only while a
// card is queued, shown or not.
describe('notification bulb', () => {
  function bulbSetup() {
    const utils = makeClient();
    const view = render(<NotificationBulb client={utils.client} />);
    return { ...utils, view };
  }

  it('is there only while there is a card', () => {
    const { emit, view } = bulbSetup();
    expect(view.container.innerHTML).toBe('');
    emit({ agent_notifications: { cards: [], current: 0, shown: false } });
    expect(view.container.innerHTML).toBe('');
    emit({ agent_notifications: { cards: [ONE], current: 0, shown: false } });
    expect(screen.getByRole('button', { name: 'Show notifications' })).toBeTruthy();
    emit({ agent_notifications: { cards: [ONE], current: 0, ...SHOWN } });
    expect(screen.getByRole('button', { name: 'Show notifications' })).toBeTruthy();
  });

  it('asks the client to show the cards', () => {
    const { emit, bridge } = bulbSetup();
    emit({ agent_notifications: { cards: [ONE], current: 0, shown: false } });
    fireEvent.click(screen.getByRole('button', { name: 'Show notifications' }));
    expect(bridge.sent).toEqual([{ type: 'notification_show' }]);
  });

  it('gives the keyboard back to the web page when its press took it', () => {
    const { emit, bridge } = bulbSetup();
    emit({ agent_notifications: { cards: [ONE], current: 0, shown: false } });
    shellFocusedAt(8000);
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 7999 });
    screen.getByRole('button', { name: 'Show notifications' }).dispatchEvent(down);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
    shellFocusedAt(Number.NEGATIVE_INFINITY);
  });
});
