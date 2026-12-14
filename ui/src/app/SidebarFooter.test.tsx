// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { AgentNotificationCard } from '../bridge';
import { SidebarFooter } from './SidebarFooter';
import { makeClient, pressAt, shellFocusedAt } from './test-helpers';

const CARD: AgentNotificationCard = {
  id: 'agent-notification:1',
  title: 'Ready',
  message: 'Done.',
  button: 'Run',
};

function setup(covered = false) {
  const utils = makeClient();
  const view = render(<SidebarFooter client={utils.client} covered={covered} />);
  const footer = () => screen.getByRole('group', { name: 'Sidebar footer' });
  return { ...utils, view, footer };
}

const names = (footer: HTMLElement) =>
  within(footer)
    .getAllByRole('button')
    .map((b) => b.getAttribute('aria-label'));

// Mac's bottom bar (SidebarBottomBar.swift:
// 100-107, identifier sidebar.footer), from the window's edge the profile
// button, the downloads button and the card entry (:160-165).
describe('sidebar footer', () => {
  it('holds the avatar first and the downloads button, with no card no bulb', () => {
    const { footer, emit } = setup();
    expect(names(footer())).toEqual(['Profile menu', 'Downloads']);
    emit({ agent_notifications: { cards: [], current: 0, shown: false } });
    expect(names(footer())).toEqual(['Profile menu', 'Downloads']);
  });

  it('puts the bulb after the downloads button while there is a card', () => {
    const { footer, emit } = setup();
    emit({ agent_notifications: { cards: [CARD], current: 0, shown: false } });
    expect(names(footer())).toEqual(['Profile menu', 'Downloads', 'Show notifications']);
  });

  // Mac's button has no help text (DownloadButton.swift:
  // 92-122).
  it('gives the downloads button no hover text', () => {
    setup();
    expect(screen.getByRole('button', { name: 'Downloads' }).getAttribute('title')).toBeNull();
  });

  // Mac toggles its popover from the button (SidebarBottomBar.swift:210-213);
  // the client places it above the button's box and tells a second press.
  it('sends its press and its click with its box and the client area', () => {
    const { bridge } = setup();
    const button = screen.getByRole('button', { name: 'Downloads' });
    vi.spyOn(button, 'getBoundingClientRect').mockReturnValue({
      left: 16.4,
      right: 40.4,
      top: 660,
      bottom: 684.2,
      width: 24,
      height: 24,
      x: 16.4,
      y: 660,
      toJSON: () => ({}),
    });
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1000 });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: 700 });
    fireEvent.pointerDown(button, { button: 2 });
    fireEvent.pointerDown(button, { button: 0 });
    fireEvent.click(button);
    expect(bridge.sent).toEqual([
      { type: 'downloads_button_press', left: false },
      { type: 'downloads_button_press', left: true },
      {
        type: 'downloads_button',
        x: 16,
        y: 660,
        width: 24,
        height: 24,
        view_width: 1000,
        view_height: 700,
      },
    ]);
  });

  // Mac ProfileButton.swift:56-57: the hover text and the accessible name.
  it('names the avatar and shows it on hover', () => {
    setup();
    const avatar = screen.getByRole('button', { name: 'Profile menu' });
    expect(avatar.getAttribute('title')).toBe('Profile menu');
    expect(avatar.getAttribute('aria-haspopup')).toBe('menu');
    // A placeholder the page draws itself (the account's picture: below).
    expect(avatar.querySelector('svg')).not.toBeNull();
    expect(avatar.querySelector('img')).toBeNull();
  });

  // Mac opens the menu at the button (ProfileButton.swift:94-107); the client
  // places it 5 above the button's box.
  it("sends a click on the avatar with the button's box", () => {
    const { bridge } = setup();
    const avatar = screen.getByRole('button', { name: 'Profile menu' });
    vi.spyOn(avatar, 'getBoundingClientRect').mockReturnValue({
      left: 8.2,
      right: 32.2,
      top: 660,
      bottom: 684,
      width: 24,
      height: 24,
      x: 8.2,
      y: 660,
      toJSON: () => ({}),
    });
    fireEvent.pointerDown(avatar, { button: 0 });
    fireEvent.click(avatar);
    expect(bridge.sent).toEqual([{ type: 'profile_menu', x: 8, y: 660, width: 24, height: 24 }]);
  });

  // Mac hides the bar's controls and keeps its height while the New Space
  // form covers it (SidebarBottomBar.swift:644-649).
  it('keeps its place but no button while the New Space form covers it', () => {
    const { footer, emit } = setup(true);
    emit({ agent_notifications: { cards: [CARD], current: 0, shown: false } });
    // Not drawn (shell.css, shell-css.test.ts) and taking no press.
    expect(footer().dataset['covered']).toBe('');
    const buttons = [...footer().querySelectorAll('button')];
    expect(buttons).toHaveLength(3);
    for (const b of buttons) expect(b.closest('[inert]')).not.toBeNull();
  });
});

// Mac's button tells that something is
// downloading (DownloadButton.swift:101-125).
describe('sidebar footer downloads indicator', () => {
  const button = () => screen.getByRole('button', { name: 'Downloads', hidden: true });
  const bar = () => button().querySelector<HTMLElement>('.sidebar-footer-progress')!;
  const fill = () => bar().querySelector<HTMLElement>('.sidebar-footer-progress-fill')!;
  const arrow = () => button().querySelector('.download-arrow')!;
  const playing = () => arrow().classList.contains('download-arrow-play');
  const indicator = (active: boolean, permille: number, started: number) => ({
    download_indicator: { active, permille, started },
  });

  it('shows the bar while downloads run, as wide as their progress', () => {
    const { emit } = setup();
    expect(bar().dataset['active']).toBeUndefined();
    emit(indicator(true, 375, 0));
    expect(bar().dataset['active']).toBe('');
    expect(fill().style.width).toBe('37.5%');
    emit(indicator(true, 600, 0));
    expect(fill().style.width).toBe('60%');
    emit(indicator(false, 0, 0));
    expect(bar().dataset['active']).toBeUndefined();
  });

  // Mac plays when the count changes (:122), and once.
  it('plays the arrow once for each step of the counter', () => {
    const { emit } = setup();
    emit(indicator(false, 0, 2));
    expect(playing()).toBe(false); // What the page finds is not new.
    emit(indicator(true, 0, 3));
    expect(playing()).toBe(true);
    const first = arrow();
    // jsdom has no AnimationEvent, so React listens for the prefixed name.
    fireEvent(first, new Event('webkitAnimationEnd', { bubbles: true }));
    expect(playing()).toBe(false);
    emit(indicator(true, 500, 3));
    expect(playing()).toBe(false);
    emit(indicator(true, 500, 4));
    expect(playing()).toBe(true);
    // Choice: a further one while it plays starts it again.
    const second = arrow();
    emit(indicator(true, 500, 5));
    expect(playing()).toBe(true);
    expect(arrow()).not.toBe(second);
  });

  it('plays nothing while the New Space form covers the bar, nor after', () => {
    const { emit, view, client } = setup(true);
    emit(indicator(false, 0, 0));
    emit(indicator(true, 100, 1));
    expect(playing()).toBe(false);
    view.rerender(<SidebarFooter client={client} />);
    expect(playing()).toBe(false);
  });
});

// "Bottom Buttons" of the tab area's menu says
// which buttons the bar draws (Mac SidebarBottomBar.swift:157-165), and the
// bar has that menu too (:529-535, SidebarViewController.swift:1073).
describe('sidebar footer buttons', () => {
  const shows = (profile: boolean, downloads: boolean) => ({
    footer_buttons: { profile, downloads, feedback: true, signedIn: false, avatar: 0 },
  });
  const cards = (list: readonly AgentNotificationCard[]) => ({
    agent_notifications: { cards: list, current: 0, shown: false },
  });
  const bar = () => screen.queryByRole('group', { name: 'Sidebar footer' });

  it('draws each button only while its setting is on', () => {
    const { footer, emit } = setup();
    emit(shows(false, true));
    expect(names(footer())).toEqual(['Downloads']);
    emit(shows(true, false));
    expect(names(footer())).toEqual(['Profile menu']);
    emit(shows(true, true));
    expect(names(footer())).toEqual(['Profile menu', 'Downloads']);
  });

  // Mac takes an empty bar out of the stack (SidebarBottomBar.swift:598-619).
  it('is not there with no button and no card, and comes back', () => {
    const { emit, footer } = setup();
    emit(shows(false, false));
    expect(bar()).toBeNull();
    emit(shows(false, true));
    expect(names(footer())).toEqual(['Downloads']);
  });

  it('stays for the bulb alone', () => {
    const { emit, footer } = setup();
    emit(shows(false, false));
    emit(cards([CARD]));
    expect(names(footer())).toEqual(['Show notifications']);
    emit(cards([]));
    expect(bar()).toBeNull();
  });

  // A button that comes back is a new one on Mac: it replays nothing.
  it('plays nothing for a download that began while the button was off', () => {
    const { emit } = setup();
    emit({ download_indicator: { active: false, permille: 0, started: 0 } });
    emit(shows(true, false));
    emit({ download_indicator: { active: true, permille: 10, started: 1 } });
    emit(shows(true, true));
    const arrow = screen
      .getByRole('button', { name: 'Downloads' })
      .querySelector('.download-arrow')!;
    expect(arrow.classList.contains('download-arrow-play')).toBe(false);
  });

  it('asks for the area menu at the pointer on a right click, over a button too', () => {
    const { bridge, footer, emit } = setup();
    emit(cards([CARD]));
    expect(fireEvent.contextMenu(footer(), { clientX: 100.4, clientY: 670.6 })).toBe(false);
    for (const name of ['Profile menu', 'Downloads', 'Show notifications']) {
      const button = screen.getByRole('button', { name });
      expect(fireEvent.contextMenu(button, { clientX: 20, clientY: 671 })).toBe(false);
    }
    expect(bridge.sent).toEqual([
      { type: 'area_menu', x: 100, y: 671 },
      { type: 'area_menu', x: 20, y: 671 },
      { type: 'area_menu', x: 20, y: 671 },
      { type: 'area_menu', x: 20, y: 671 },
    ]);
  });

  // As the empty tab area: the press hands the keyboard back first,
  // once, from the bar or from the button under it.
  it.each(['bar', 'Profile menu', 'Downloads', 'Show notifications'])(
    'hands the keyboard back once on a right press on %s',
    (where) => {
      const { bridge, footer, emit } = setup();
      emit(cards([CARD]));
      const target = where === 'bar' ? footer() : screen.getByRole('button', { name: where });
      shellFocusedAt(1000.5);
      act(() => {
        if (where === 'Profile menu' || where === 'Downloads') {
          const down = new MouseEvent('pointerdown', { bubbles: true, button: 2 });
          Object.defineProperty(down, 'timeStamp', { value: 1000 });
          target.dispatchEvent(down);
        }
        pressAt(target, 2, 1000);
      });
      expect(bridge.sent.filter((m) => m.type !== 'downloads_button_press')).toEqual([
        { type: 'focus_content' },
        { type: 'area_menu', x: 10, y: 20 },
      ]);
    },
  );

  it('asks for nothing while the New Space form covers it', () => {
    const { bridge, footer } = setup(true);
    fireEvent.contextMenu(footer(), { clientX: 10, clientY: 20 });
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(footer(), 2, 1000);
    });
    expect(bridge.sent).toEqual([]);
  });
});

// The feedback button at the page-side end of
// the bar (Mac SidebarBottomBar.swift:139-177, :392-430), for a signed-in
// user while its setting is on (:45, :130-131, :591-596).
describe('sidebar footer feedback button', () => {
  const shows = (profile: boolean, downloads: boolean, feedback: boolean, signedIn: boolean) => ({
    footer_buttons: { profile, downloads, feedback, signedIn, avatar: 0 },
  });
  const bar = () => screen.queryByRole('group', { name: 'Sidebar footer' });

  it('is drawn last, after the bulb, for a signed-in user', () => {
    const { footer, emit } = setup();
    emit({ agent_notifications: { cards: [CARD], current: 0, shown: false } });
    emit(shows(true, true, true, true));
    expect(names(footer())).toEqual([
      'Profile menu',
      'Downloads',
      'Show notifications',
      'Feedback',
    ]);
  });

  it('is not drawn for a guest, nor while its setting is off', () => {
    const { footer, emit } = setup();
    emit(shows(true, true, true, false));
    expect(names(footer())).toEqual(['Profile menu', 'Downloads']);
    emit(shows(true, true, false, true));
    expect(names(footer())).toEqual(['Profile menu', 'Downloads']);
  });

  it('has the hover text Feedback', () => {
    const { emit } = setup();
    emit(shows(true, true, true, true));
    expect(screen.getByRole('button', { name: 'Feedback' }).getAttribute('title')).toBe('Feedback');
  });

  // Mac SidebarViewController.swift:366-368: a press shows the form.
  it('asks for the form on a press', () => {
    const { bridge, emit } = setup();
    emit(shows(true, true, true, true));
    fireEvent.click(screen.getByRole('button', { name: 'Feedback' }));
    expect(bridge.sent).toEqual([{ type: 'feedback_button' }]);
  });

  // Mac SidebarBottomBar.swift:598-619 counts a visible feedback button.
  it('keeps the bar for itself alone', () => {
    const { footer, emit } = setup();
    emit(shows(false, false, true, true));
    expect(names(footer())).toEqual(['Feedback']);
    emit(shows(false, false, true, false));
    expect(bar()).toBeNull();
    emit(shows(false, false, false, true));
    expect(bar()).toBeNull();
  });

  it('is not drawn while the New Space form covers the bar', () => {
    const utils = makeClient();
    render(<SidebarFooter client={utils.client} covered />);
    utils.emit(shows(true, true, true, true));
    const button = screen.getByRole('button', { name: 'Feedback', hidden: true });
    expect(button.closest('[inert]')).not.toBeNull();
  });
});

// The signed-in account's picture (Mac
// ProfileButton.swift:74-88): the client's /avatar/<n>.png while it has one,
// else the placeholder.
describe('sidebar footer avatar picture', () => {
  const picture = (avatar: number) => ({
    footer_buttons: { profile: true, downloads: true, feedback: true, signedIn: true, avatar },
  });

  it("draws the account's picture, then the placeholder again", () => {
    const { emit } = setup();
    emit(picture(4));
    const avatar = screen.getByRole('button', { name: 'Profile menu' });
    const img = avatar.querySelector('img');
    expect(img?.getAttribute('src')).toBe('/avatar/4.png');
    expect(img?.getAttribute('alt')).toBe('');
    expect(img?.className).toBe('sidebar-footer-avatar');
    expect(avatar.querySelector('svg')).toBeNull();
    emit(picture(5));
    expect(avatar.querySelector('img')?.getAttribute('src')).toBe('/avatar/5.png');
    emit(picture(0));
    expect(avatar.querySelector('img')).toBeNull();
    expect(avatar.querySelector('svg')).not.toBeNull();
  });

  it('keeps the name, the hover text and the menu with a picture', () => {
    const { emit, bridge } = setup();
    emit(picture(1));
    const avatar = screen.getByRole('button', { name: 'Profile menu' });
    expect(avatar.getAttribute('title')).toBe('Profile menu');
    fireEvent.click(avatar);
    expect(bridge.sent.map((m) => m.type)).toEqual(['profile_menu']);
  });
});
