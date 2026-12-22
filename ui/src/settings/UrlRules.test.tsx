// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Navigation pane and the URL rules editor. Expectation
// sources, phibrowser-mac 10286e03: AppController+Settings.swift:35-46 (the
// pane after Spaces), Navigations/NavigationsSettingViewController.swift:
// 14-16 (its title "Navigation"), NavigationsSettingsView.swift:166-187 (the
// section, its row and description); Sidebar/Spaces/SpaceURLRulesEditor.swift
// ("ED"): :96-110 (head), :136-157 (foot and keys), :302-307 and :668-677
// (a new row), :504-550 (kinds and placeholders), :778-786 (empty state),
// :1053 ("Open in"), :1087-1092 ("Remove rule"), :1138-1186 (the target
// menu and the unavailable item), :1250-1261 ("Space -- Profile"), :928-941
// (picking a target or "Ask every time"), :62-72 (what a control touches).
// Linux-differs: the editor is a layer of the settings window; no App
// kind and no Kiosk target; App and Kiosk rules greyed and kept (Linux's
// choice). Choice: the description without "Kiosk", the failure line.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState, UrlRule } from './host';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string, profileId = 'Default'): SettingsSpace {
  return {
    id,
    name,
    icon: '',
    theme: 'pure',
    profileId,
    deletable: true,
    profileLocked: false,
  };
}

const PROFILES = [
  { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 1 },
  { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 1 },
];
const SPACES = [space('default-space', 'Home'), space('s2', 'Play', 'P 1')];

function rule(change: Partial<UrlRule> = {}): UrlRule {
  return {
    id: 'r1',
    kind: 'domain_suffix',
    value: 'localhost',
    spaceId: 's2',
    ask: false,
    locked: false,
    ...change,
  };
}

function start(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({ spaces: SPACES, profiles: PROFILES, ...state });
  render(<SettingsApp host={host} />);
  return host;
}

function openEditor(state: Partial<SettingsState> = {}) {
  const host = start(state);
  fireEvent.click(screen.getByRole('tab', { name: 'Navigation' }));
  fireEvent.click(screen.getByRole('button', { name: /Manage URL Rules\u2026/ }));
  return host;
}

const editor = () => screen.getByRole('dialog', { name: 'URL Rules' });
const ruleRows = () => within(editor()).queryAllByRole('group');
const kindOf = (row: HTMLElement) => within(row).getByRole('combobox', { name: 'Match' });
const targetOf = (row: HTMLElement) => within(row).getByRole('combobox', { name: 'Open in' });
const valueOf = (row: HTMLElement) => within(row).getByRole<HTMLInputElement>('textbox');
const button = (name: string) => within(editor()).getByRole<HTMLButtonElement>('button', { name });
/** What a <select> lists: its options' texts, "-" for a separator. */
const items = (select: HTMLElement) =>
  Array.from(select.children).map((child) => (child.tagName === 'HR' ? '-' : child.textContent));

afterEach(() => {
  cleanup();
});

describe('the Navigation pane', () => {
  it('comes after Spaces, named as Mac names it', () => {
    start();
    expect(screen.getAllByRole('tab').map((tab) => tab.textContent)).toEqual([
      'Guest',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
  });

  it('has the URL Rules section with one row and its description', () => {
    start();
    fireEvent.click(screen.getByRole('tab', { name: 'Navigation' }));
    const pane = screen.getByRole('tabpanel', { name: 'Navigation' });
    expect(within(pane).getByRole('heading', { name: 'URL Rules' })).toBeTruthy();
    const row = within(pane).getByRole('button', { name: /Manage URL Rules\u2026/ });
    expect(row.textContent).toContain('Route matching domains or URLs to a Space or Incognito.');
    expect(screen.queryByRole('dialog')).toBeNull();
  });
});

describe('the editor', () => {
  it('has Mac\u2019s head, the empty state and the foot', () => {
    openEditor();
    expect(within(editor()).getByRole('heading', { name: 'URL Rules' })).toBeTruthy();
    expect(editor().textContent).toContain(
      'URLs matching any rule will open in the selected destination, no matter where you click or type them.',
    );
    expect(editor().textContent).toContain('No rules yet.');
    expect(editor().textContent).toContain(
      'Pick a target Space and enter a host like \u201Cgithub.com\u201D.',
    );
    expect(ruleRows()).toHaveLength(0);
    expect(button('Add Rule').disabled).toBe(false);
    expect(button('Cancel')).toBeTruthy();
    expect(button('Save')).toBeTruthy();
  });

  it('shows the stored rules as the client sends them', () => {
    openEditor({
      urlRules: [
        rule(),
        rule({ id: 'r2', kind: 'url', value: 'a.b/c', spaceId: 'space.incognito' }),
      ],
    });
    expect(editor().textContent).not.toContain('No rules yet.');
    const [first, second] = ruleRows();
    expect((kindOf(first!) as HTMLSelectElement).value).toBe('domain_suffix');
    expect(valueOf(first!).value).toBe('localhost');
    expect((targetOf(first!) as HTMLSelectElement).value).toBe('s2');
    expect((kindOf(second!) as HTMLSelectElement).value).toBe('url');
    expect(valueOf(second!).value).toBe('a.b/c');
    expect((targetOf(second!) as HTMLSelectElement).value).toBe('space.incognito');
  });

  it('lists the four kinds Linux offers, each with Mac\u2019s placeholder', () => {
    openEditor({ urlRules: [rule()] });
    const row = ruleRows()[0]!;
    expect(items(kindOf(row))).toEqual(['Domain suffix', 'Domain', 'Domain contains', 'URL']);
    const placeholders: Record<string, string> = {
      domain_suffix: 'example.com',
      domain: 'www.example.com',
      domain_contains: 'example',
      url: 'https://example.com/path',
    };
    for (const [kind, placeholder] of Object.entries(placeholders)) {
      fireEvent.change(kindOf(row), { target: { value: kind } });
      expect(valueOf(row).placeholder).toBe(placeholder);
    }
  });

  it('lists the targets: each Space with its profile, Incognito, then Ask every time', () => {
    openEditor({ urlRules: [rule()] });
    const row = ruleRows()[0]!;
    expect(within(row).getByText('Open in')).toBeTruthy();
    expect(items(targetOf(row))).toEqual([
      'Home \u2014 Person 1',
      'Play \u2014 Work',
      'Incognito',
      '-',
      'Ask every time',
    ]);
  });

  it('shows an ask rule on Ask every time', () => {
    openEditor({ urlRules: [rule({ ask: true })] });
    expect((targetOf(ruleRows()[0]!) as HTMLSelectElement).value).toBe('__phi_ask__');
  });

  it('shows a rule whose target is gone with Mac\u2019s disabled first item', () => {
    openEditor({ urlRules: [rule({ spaceId: 'gone' })] });
    const target = targetOf(ruleRows()[0]!) as HTMLSelectElement;
    expect(items(target)[0]).toBe('Target Space unavailable');
    const first = target.children[0] as HTMLOptionElement;
    expect(first.disabled).toBe(true);
    expect(target.selectedIndex).toBe(0);
  });

  it('greys an App or Kiosk rule and offers nothing to change on it', () => {
    openEditor({
      urlRules: [
        rule({ id: 'a', kind: 'app', value: 'com.example', locked: true }),
        rule({
          id: 'k',
          kind: 'domain',
          value: 'kiosk.example',
          spaceId: '__phi_kiosk__',
          locked: true,
        }),
      ],
    });
    for (const row of ruleRows()) {
      expect(row.getAttribute('aria-disabled')).toBe('true');
      expect((kindOf(row) as HTMLSelectElement).disabled).toBe(true);
      expect(valueOf(row).disabled).toBe(true);
      expect((targetOf(row) as HTMLSelectElement).disabled).toBe(true);
      expect(
        within(row).getByRole<HTMLButtonElement>('button', { name: 'Remove rule' }).disabled,
      ).toBe(true);
    }
    expect(items(kindOf(ruleRows()[0]!))).toContain('App');
  });

  it('adds a Domain suffix row on the first target with the value field focused', () => {
    openEditor();
    fireEvent.click(button('Add Rule'));
    const row = ruleRows()[0]!;
    expect((kindOf(row) as HTMLSelectElement).value).toBe('domain_suffix');
    expect((targetOf(row) as HTMLSelectElement).value).toBe('default-space');
    expect(valueOf(row).value).toBe('');
    expect(document.activeElement).toBe(valueOf(row));
  });

  it('saves every row with what the user touched, and the removed stored rows', () => {
    const host = openEditor({
      urlRules: [rule(), rule({ id: 'r2', value: 'two.example' }), rule({ id: 'r3', value: 'x' })],
    });
    const [first, , third] = ruleRows();
    fireEvent.change(targetOf(first!), { target: { value: '__phi_ask__' } });
    fireEvent.change(valueOf(third!), { target: { value: 'y' } });
    fireEvent.change(kindOf(third!), { target: { value: 'domain' } });
    fireEvent.click(within(ruleRows()[1]!).getByRole('button', { name: 'Remove rule' }));
    fireEvent.click(button('Add Rule'));
    fireEvent.change(valueOf(ruleRows()[2]!), { target: { value: 'new.example' } });
    fireEvent.change(targetOf(ruleRows()[2]!), { target: { value: 's2' } });
    fireEvent.click(button('Save'));
    expect(host.urlRuleSaves).toEqual([
      {
        rows: [
          {
            id: 'r1',
            kind: 'domain_suffix',
            value: 'localhost',
            spaceId: 's2',
            ask: true,
            touched: ['ask'],
          },
          {
            id: 'r3',
            kind: 'domain',
            value: 'y',
            spaceId: 's2',
            ask: false,
            touched: ['value', 'kind'],
          },
          {
            id: '',
            kind: 'domain_suffix',
            value: 'new.example',
            spaceId: 's2',
            ask: false,
            touched: ['value', 'ask', 'target'],
          },
        ],
        removed: ['r2'],
      },
    ]);
  });

  it('closes when the client says it saved', () => {
    const host = openEditor({ urlRules: [rule()] });
    fireEvent.click(button('Save'));
    expect(editor()).toBeTruthy();
    expect(button('Save').disabled).toBe(true);
    act(() => {
      host.set({ urlRulesResult: 'saved' });
    });
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('stays open with the user\u2019s rows and says so when the save failed', () => {
    const host = openEditor({ urlRules: [rule()] });
    fireEvent.change(valueOf(ruleRows()[0]!), { target: { value: 'changed.example' } });
    fireEvent.click(button('Save'));
    act(() => {
      host.set({ urlRulesResult: 'failed' });
    });
    expect(within(editor()).getByRole('alert').textContent).toBe(
      'The rules could not be saved. Your changes are still here.',
    );
    expect(valueOf(ruleRows()[0]!).value).toBe('changed.example');
    expect(button('Save').disabled).toBe(false);
  });

  it('takes an answer only after its own save', () => {
    const host = openEditor({ urlRules: [rule()] });
    act(() => {
      host.set({ urlRulesResult: 'saved' });
    });
    expect(editor()).toBeTruthy();
  });

  it('closes on Cancel and on Escape without saving and without closing the window', () => {
    const host = openEditor({ urlRules: [rule()] });
    fireEvent.change(valueOf(ruleRows()[0]!), { target: { value: 'changed.example' } });
    fireEvent.click(button('Cancel'));
    expect(screen.queryByRole('dialog')).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: /Manage URL Rules\u2026/ }));
    expect(valueOf(ruleRows()[0]!).value).toBe('localhost');
    fireEvent.keyDown(valueOf(ruleRows()[0]!), { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(host.calls).not.toContain('saveUrlRules');
    expect(host.calls).not.toContain('close');
  });

  it('saves on Return in a value field, not on Return on a button', () => {
    const host = openEditor({ urlRules: [rule()] });
    fireEvent.keyDown(button('Cancel'), { key: 'Enter' });
    expect(host.urlRuleSaves).toHaveLength(0);
    fireEvent.keyDown(valueOf(ruleRows()[0]!), { key: 'Enter' });
    expect(host.urlRuleSaves).toHaveLength(1);
  });

  it('opens on the Navigation pane when the client says so (the Spaces menu)', () => {
    const host = start({ urlRules: [rule()] });
    act(() => {
      host.set({ urlRulesOpen: true });
    });
    expect(screen.getByRole('tab', { name: 'Navigation' }).getAttribute('aria-selected')).toBe(
      'true',
    );
    expect(ruleRows()).toHaveLength(1);
  });
});
