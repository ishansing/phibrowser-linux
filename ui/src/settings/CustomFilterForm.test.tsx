// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The form "Custom filter" over the rule set sheet. The expectations are
// Mac's ContentBlockingCustomFilterSheet.swift (F), and Windows'
// phi_content_blocking_window.cc where Mac is silent.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type {
  ContentBlockingAddAnswer,
  ContentBlockingList,
  ContentBlockingState,
  SettingsState,
} from './host';
import { SettingsApp } from './SettingsApp';

afterEach(cleanup);

const EMPTY: ContentBlockingState = {
  blockAds: false,
  blockCookieBanners: false,
  blockTrackers: false,
  status: 'disabled',
  statusDetail: '',
  lists: [],
};
const EASY: ContentBlockingList = {
  id: 'easylist',
  category: 'ads',
  name: '',
  custom: false,
  checked: true,
  available: false,
  downloading: false,
  lastError: '',
  sourceUrl: '',
  homepage: '',
  license: '',
  downloadedBytes: 0,
  totalBytes: -1,
  fetchedAt: 0,
};
const PROFILES: SettingsState['profiles'] = [
  { id: 'Default', name: 'Personal', isDefault: true, spaceCount: 1 },
  { id: 'Work', name: 'Work', isDefault: false, spaceCount: 1 },
];

const NAME_ERROR = 'Give the filter a name.';
const URL_ERROR = 'Enter a full http(s) URL.';
const RULES_ERROR = 'Enter at least one filter rule.';
const ADDRESS = 'https://lists.test/mine.txt';

const form = () => screen.queryByRole('dialog', { name: 'Custom filter' });
const sheet = () => screen.queryByRole('dialog', { name: 'Rule sets for blocking ads' });
const inForm = () => within(screen.getByRole('dialog', { name: 'Custom filter' }));
const kind = (name: string) => inForm().getByRole<HTMLInputElement>('radio', { name });
const field = (name: string) => inForm().getByRole<HTMLInputElement>('textbox', { name });
const add = () => inForm().getByRole<HTMLButtonElement>('button', { name: 'Add' });
const message = () => inForm().queryByRole('alert')?.textContent ?? null;
const type = (name: string, value: string) => fireEvent.change(field(name), { target: { value } });
const press = (key: string, on: Element = document.body, more: KeyboardEventInit = {}) =>
  fireEvent.keyDown(on, { key, ...more });
const openForm = () => fireEvent.click(screen.getByRole('button', { name: 'Add Filter\u2026' }));

/** The rule set sheet of Block ads with the form over it. */
function opened(profiles: SettingsState['profiles'] = PROFILES.slice(0, 1), pane = 'General') {
  const host = new FakeSettingsHost({
    settingsProfile: 'Default',
    profiles,
    contentBlocking: EMPTY,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: pane }));
  fireEvent.click(screen.getByRole('switch', { name: 'Block ads' }));
  openForm();
  return host;
}

/** What the page asked to add: the token, and the rest of the call. */
function asks(host: FakeSettingsHost) {
  return host.calls.map((call) => {
    const [, request = '', rest] = /^addContentBlockingCustomList:([^|]+)\|(.*)$/s.exec(call) ?? [];
    return { request, rest };
  });
}

function answer(host: FakeSettingsHost, contentBlockingAdd: ContentBlockingAddAnswer) {
  act(() => {
    host.set({ contentBlockingAdd });
  });
}

describe('the form (F:54-119)', () => {
  it('opens over the sheet with the address chosen and the keyboard in the name', () => {
    opened();
    expect(sheet()).not.toBeNull();
    expect([kind('URL').checked, kind('Custom').checked]).toEqual([true, false]);
    // One group, so that the arrow keys go from one to the other.
    expect(kind('URL').name).toBe(kind('Custom').name);
    expect(kind('URL').name).not.toBe('');
    expect(field('Name').placeholder).toBe('e.g. My filter');
    expect(field('URL').placeholder).toBe('https://example.com/filters.txt');
    expect(inForm().queryByRole('textbox', { name: 'Filter rules' })).toBeNull();
    expect(document.activeElement).toBe(field('Name'));
    // The Tab key stays off the sheet's controls behind it.
    expect(sheet()?.hasAttribute('inert')).toBe(true);
    expect(message()).toBeNull();
  });

  it('has a text area for rules, and keeps what was typed for both (F:16-19)', () => {
    opened();
    type('Name', 'Mine');
    type('URL', ADDRESS);
    fireEvent.click(kind('Custom'));
    expect(inForm().queryByRole('textbox', { name: 'URL' })).toBeNull();
    expect(field('Filter rules').placeholder).toBe('||example.com^\n@@||allowed.example^');
    type('Filter rules', '||a.test^');
    fireEvent.click(kind('URL'));
    expect([field('Name').value, field('URL').value]).toEqual(['Mine', ADDRESS]);
    fireEvent.click(kind('Custom'));
    expect(field('Filter rules').value).toBe('||a.test^');
  });

  it('is empty each time it opens (Windows ShowPage)', () => {
    opened();
    type('Name', 'Mine');
    fireEvent.click(add());
    fireEvent.click(inForm().getByRole('button', { name: 'Cancel' }));
    expect(form()).toBeNull();
    openForm();
    expect([field('Name').value, field('URL').value, message()]).toEqual(['', '', null]);
  });

  it('closes alone with Escape and with Cancel; the window and the sheet stay', () => {
    const host = opened();
    press('Escape', field('Name'));
    expect(form()).toBeNull();
    expect(sheet()?.hasAttribute('inert')).toBe(false);
    expect(document.activeElement).toBe(sheet());
    // The key held down is one Escape.
    press('Escape', document.body, { repeat: true });
    expect(sheet()).not.toBeNull();
    openForm();
    fireEvent.click(inForm().getByRole('button', { name: 'Cancel' }));
    expect(form()).toBeNull();
    expect(sheet()).not.toBeNull();
    expect(host.calls).toEqual([]);
    // Return is the sheet's Done again.
    press('Enter', document.activeElement ?? document.body);
    expect(sheet()).toBeNull();
  });

  it('leaves the keys of an input method alone', () => {
    const host = opened();
    press('Escape', field('Name'), { isComposing: true });
    press('Enter', field('Name'), { isComposing: true });
    expect(form()).not.toBeNull();
    expect(message()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('goes with the sheet', () => {
    const host = opened(PROFILES, 'Profiles');
    expect(form()).not.toBeNull();
    act(() => {
      host.set({ createdProfile: 'Work' });
    });
    expect(form()).toBeNull();
    expect(sheet()).toBeNull();
  });

  it('goes with the sheet that Done closes when its downloads have landed', () => {
    const host = opened();
    press('Escape');
    const say = (change: Partial<ContentBlockingList>) => {
      act(() => {
        host.set({ contentBlocking: { ...EMPTY, lists: [{ ...EASY, ...change }] } });
      });
    };
    say({});
    press('Enter');
    say({ downloading: true });
    openForm();
    expect(form()).not.toBeNull();
    say({ available: true });
    expect(form()).toBeNull();
    expect(sheet()).toBeNull();
  });
});

describe('the checks (F:26-43)', () => {
  it('speak from the first Add on, in their order, and follow the typing', () => {
    const host = opened();
    type('URL', 'lists');
    expect(message()).toBeNull();
    fireEvent.click(add());
    expect(message()).toBe(NAME_ERROR);
    type('Name', '  ');
    expect(message()).toBe(NAME_ERROR);
    type('Name', 'Mine');
    expect(message()).toBe(URL_ERROR);
    fireEvent.click(kind('Custom'));
    expect(message()).toBe(RULES_ERROR);
    type('Filter rules', ' \n\t');
    expect(message()).toBe(RULES_ERROR);
    fireEvent.click(add());
    expect(host.calls).toEqual([]);
    type('Filter rules', '! a comment');
    expect(message()).toBeNull();
  });

  it.each([
    '',
    'lists.test/mine.txt',
    'ftp://lists.test/mine.txt',
    'file:///mine.txt',
    'https://',
    'https://?a',
    // The page's parser would make a host of these, Mac's finds none.
    'http:lists.test',
    'https:///lists.test',
    'http://a b/mine.txt',
  ])('take no address like %j', (address) => {
    const host = opened();
    type('Name', 'Mine');
    type('URL', address);
    fireEvent.click(add());
    expect(message()).toBe(URL_ERROR);
    expect(host.calls).toEqual([]);
  });

  it.each([ADDRESS, 'HTTP://lists.test', 'http://127.0.0.1:8000/a?b#c', 'http://[::1]/a'])(
    'take %j',
    (address) => {
      const host = opened();
      type('Name', 'Mine');
      type('URL', address);
      fireEvent.click(add());
      expect(message()).toBeNull();
      expect(asks(host).map((ask) => ask.rest)).toEqual([`Mine|url|${address}@Default`]);
    },
  );
});

describe('Add (F:132-147)', () => {
  const fill = () => {
    type('Name', ' Mine ');
    type('URL', ` ${ADDRESS} `);
  };

  it('sends the trimmed name and address under a token, and waits for that one\u2019s answer', () => {
    const host = opened();
    fill();
    fireEvent.click(add());
    const [ask] = asks(host);
    expect(ask?.rest).toBe(`Mine|url|${ADDRESS}@Default`);
    expect(ask?.request).toMatch(/^.{1,128}$/);
    expect(add().disabled).toBe(true);
    press('Enter', field('Name'));
    expect(host.calls).toHaveLength(1);
    answer(host, { request: 'another', ok: true, error: '' });
    expect(form()).not.toBeNull();
    expect(add().disabled).toBe(true);
    answer(host, { request: ask?.request ?? '', ok: true, error: '' });
    expect(form()).toBeNull();
    expect(sheet()).not.toBeNull();
    // Return is Done's again, not Add Filter's.
    press('Enter', document.activeElement ?? document.body);
    expect(sheet()).toBeNull();
  });

  it('sends the rules as typed, however long', () => {
    const host = opened();
    fireEvent.click(kind('Custom'));
    type('Name', 'Mine');
    const rules = `  ||a.test^\n${'! padding\n'.repeat(1 << 17)}\n`;
    expect(rules.length).toBeGreaterThan(1 << 20);
    type('Filter rules', rules);
    fireEvent.click(add());
    expect(asks(host)[0]?.rest === `Mine|rules|${rules}@Default`).toBe(true);
  });

  it('shows the answer\u2019s error until the next press, and asks again under a new token', () => {
    const host = opened();
    fill();
    fireEvent.click(add());
    const error = 'the rules could not be saved';
    answer(host, { request: asks(host)[0]?.request ?? '', ok: false, error });
    expect(message()).toBe(error);
    expect(add().disabled).toBe(false);
    // Before the checks (F:97).
    type('Name', '');
    expect(message()).toBe(error);
    fireEvent.click(add());
    expect(message()).toBe(NAME_ERROR);
    type('Name', 'Mine');
    fireEvent.click(add());
    expect(message()).toBeNull();
    const [first, second] = asks(host);
    expect(second?.request).not.toBe(first?.request);
  });

  it('keeps its answer when that of an earlier, cancelled ask comes after it', () => {
    const host = opened();
    fill();
    fireEvent.click(add());
    press('Escape');
    openForm();
    fill();
    fireEvent.click(add());
    const [old, mine] = asks(host);
    answer(host, { request: mine?.request ?? '', ok: false, error: 'not added' });
    answer(host, { request: old?.request ?? '', ok: true, error: '' });
    expect(form()).not.toBeNull();
    expect(message()).toBe('not added');
    expect(add().disabled).toBe(false);
  });

  it('can be left while it is out: its answer is for nobody', () => {
    const host = opened();
    fill();
    fireEvent.click(add());
    press('Escape');
    expect(form()).toBeNull();
    answer(host, { request: asks(host)[0]?.request ?? '', ok: false, error: 'not added' });
    expect(sheet()).not.toBeNull();
    openForm();
    expect(message()).toBeNull();
  });

  it('is pressed by Return, but not in the text area, on a button, or held down', () => {
    const host = opened();
    press('Enter', field('Name'), { repeat: true });
    expect(message()).toBeNull();
    fireEvent.click(kind('Custom'));
    // Not prevented: the text area begins a new line.
    expect(press('Enter', field('Filter rules'))).toBe(true);
    expect(press('Enter', inForm().getByRole('button', { name: 'Cancel' }))).toBe(true);
    expect(message()).toBeNull();
    expect(press('Enter', field('Name'))).toBe(false);
    expect(message()).toBe(NAME_ERROR);
    expect(sheet()).not.toBeNull();
    expect(host.calls).toEqual([]);
  });
});
