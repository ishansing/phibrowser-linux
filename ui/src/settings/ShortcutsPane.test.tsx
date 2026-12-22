// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Shortcuts pane. Expectation sources: Mac AppController+Settings.swift
// :34-51 (the pane after Devices, before Advanced), Preferences/Shortcuts/
// ShortcutsSettingsView.swift :14-75 (the layout), :90-108 (Cmd+F, Escape),
// ShortcutsListSection.swift :14-64 and :86-130 (the list, a row, "No
// Results"), ShortcutDetailSection.swift :20-52 and ShortcutRecordingSection
// .swift :18-81 (the detail), ShortcutsViewModel.swift :154-159 (the
// selection), ShortcutsSearchSection.swift :39-87 (the filter).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type {
  SettingsState,
  ShortcutGroup,
  ShortcutKeycap,
  ShortcutRow,
  SyncPaneState,
} from './host';
import { SettingsApp } from './SettingsApp';

const SYNC: SyncPaneState = {
  state: 'notStarted',
  report: null,
  syncNow: false,
  setUp: 'hidden',
  keyring: 'checking',
  keyStoreLocked: false,
  devices: 'loading',
  deviceList: [],
  requests: [],
  requestNote: null,
  setup: null,
  cleanup: null,
  startOver: null,
  startOverAnswering: false,
  startOverAnswer: null,
  startOverAnswerNote: null,
};

const cap = (key: string, mods: Partial<ShortcutKeycap> = {}): ShortcutKeycap => ({
  vk: 0,
  ctrl: false,
  shift: false,
  alt: false,
  key,
  ...mods,
});

const row = (commandId: number, key: ShortcutKeycap | null, rest: Partial<ShortcutRow> = {}) => ({
  commandId,
  key,
  aliases: [],
  overridden: false,
  spaceName: '',
  ...rest,
});

const GROUPS: ShortcutGroup[] = [
  { id: 'app', rows: [row(40015, cap(',', { ctrl: true }))] },
  {
    id: 'file',
    rows: [
      row(34014, cap('T', { ctrl: true })),
      row(34028, cap('T', { ctrl: true, shift: true })),
      row(99999, cap('Q', { ctrl: true })),
    ],
  },
  { id: 'edit', rows: [row(90020, null)] },
  { id: 'view', rows: [row(33002, cap('R', { ctrl: true }), { aliases: [cap('F5')] })] },
  {
    id: 'spaces',
    rows: [
      row(90005, cap('PageDown', { ctrl: true, alt: true })),
      row(90010, cap('1', { alt: true }), { spaceName: 'Work' }),
      row(90011, cap('2', { alt: true })),
    ],
  },
];

function open(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({ shortcuts: GROUPS, ...state });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Shortcuts' }));
  return host;
}

const list = () => screen.getByRole('listbox');
const options = () => within(list()).getAllByRole('option');
const titleOfOption = (o: HTMLElement) => o.querySelector('.shortcut-row-title')?.textContent;
const titles = () => options().map(titleOfOption);
const selected = () =>
  options()
    .filter((o) => o.getAttribute('aria-selected') === 'true')
    .map(titleOfOption);
const detail = () => screen.getByTestId('shortcut-detail');
const field = () => screen.getByRole('textbox', { name: 'Find shortcut keys' });
const type = (text: string) => {
  fireEvent.change(field(), { target: { value: text } });
};
const key = (k: string, init: KeyboardEventInit = {}) => {
  fireEvent.keyDown(document.activeElement ?? document.body, { key: k, ...init });
};

afterEach(cleanup);

describe('the place of the pane', () => {
  const tabs = () => screen.getAllByRole('tab').map((tab) => tab.textContent);

  it('comes after Navigation without Sync, before Advanced', () => {
    render(<SettingsApp host={new FakeSettingsHost({ shortcuts: GROUPS })} />);
    const names = tabs();
    expect(names.indexOf('Shortcuts')).toBe(names.indexOf('Navigation') + 1);
    expect(names.indexOf('Advanced')).toBe(names.indexOf('Shortcuts') + 1);
  });

  it('comes after Sync when Sync is shown', () => {
    render(
      <SettingsApp
        host={new FakeSettingsHost({ shortcuts: GROUPS, account: 'signedIn', sync: SYNC })}
      />,
    );
    const names = tabs();
    expect(names.indexOf('Shortcuts')).toBe(names.indexOf('Sync') + 1);
    expect(names.indexOf('Advanced')).toBe(names.indexOf('Shortcuts') + 1);
  });
});

describe('the list', () => {
  it('shows a heading per group in the state order and the rows the page knows', () => {
    open();
    const headings = Array.from(document.querySelectorAll('.shortcut-group-title')).map(
      (h) => h.textContent,
    );
    expect(headings).toEqual(['App', 'File', 'Edit', 'View', 'Spaces']);
    // 99999 is unknown to the page: no row, no number.
    expect(titles()).toEqual([
      'Settings',
      'New Tab',
      'Reopen Closed Tab',
      'Copy URL',
      'Reload Page',
      'Next Space',
      'Go to Space "Work"',
      'Go to Space 2',
    ]);
  });

  it('writes the key as text and "Add New" for a row without one', () => {
    open();
    const keyOf = (name: string) =>
      options()
        .find((o) => titleOfOption(o) === name)
        ?.querySelector('.shortcut-row-key')?.textContent;
    expect(keyOf('Reopen Closed Tab')).toBe('Ctrl+Shift+T');
    expect(keyOf('Settings')).toBe('Ctrl+,');
    expect(keyOf('Copy URL')).toBe('Add New');
    expect(keyOf('Next Space')).toBe('Ctrl+Alt+PageDown');
  });

  it('rebuilds from a new state and keeps the selection while the row is there', () => {
    const host = open();
    fireEvent.click(options()[1]!);
    expect(selected()).toEqual(['New Tab']);
    act(() => {
      host.set({
        shortcuts: GROUPS.map((g) =>
          g.id === 'spaces'
            ? {
                ...g,
                rows: [...g.rows, row(90012, cap('3', { alt: true }), { spaceName: 'Read' })],
              }
            : g,
        ),
      });
    });
    expect(titles()).toContain('Go to Space "Read"');
    expect(selected()).toEqual(['New Tab']);
  });
});

describe('the selection', () => {
  it('selects the first row on entering', () => {
    open();
    expect(selected()).toEqual(['Settings']);
  });

  it('selects a pressed row', () => {
    open();
    fireEvent.click(options()[3]!);
    expect(selected()).toEqual(['Copy URL']);
  });

  it('moves with Down and Up across a group boundary and stops at the ends', () => {
    open();
    key('ArrowUp');
    expect(selected()).toEqual(['Settings']);
    key('ArrowDown');
    expect(selected()).toEqual(['New Tab']);
    key('ArrowDown');
    key('ArrowDown');
    expect(selected()).toEqual(['Copy URL']);
    key('ArrowUp');
    expect(selected()).toEqual(['Reopen Closed Tab']);
    for (let i = 0; i < 20; i++) key('ArrowDown');
    expect(selected()).toEqual(['Go to Space 2']);
  });

  it('has the keyboard in the list when the pane is shown', () => {
    open();
    expect(document.activeElement).toBe(list());
  });

  it('moves to the first visible row when the selected one is filtered out', () => {
    open();
    fireEvent.click(options()[1]!);
    type('reload');
    expect(selected()).toEqual(['Reload Page']);
  });

  it('says "No Results" and shows the empty detail when nothing is visible', () => {
    open();
    type('zzzz');
    expect(screen.getByText('No Results')).toBeTruthy();
    expect(screen.queryByRole('listbox')).toBeNull();
    expect(screen.getByText('Select a shortcut to view its details.')).toBeTruthy();
  });
});

describe('the detail', () => {
  it('shows the keys as caps in the order Ctrl, Alt, Shift, key, and the text', () => {
    open();
    fireEvent.click(options()[2]!);
    const caps = Array.from(detail().querySelectorAll('kbd')).map((k) => k.textContent);
    expect(caps).toEqual(['Ctrl', 'Shift', 'T']);
    expect(within(detail()).getByText('Reopen Closed Tab')).toBeTruthy();
    expect(within(detail()).getByText('Reopen the most recently closed tab.')).toBeTruthy();
  });

  it('shows "Add New" in a box for a row without a key', () => {
    open();
    fireEvent.click(options()[3]!);
    expect(detail().querySelectorAll('kbd')).toHaveLength(0);
    expect(within(detail()).getByText('Add New')).toBeTruthy();
  });

  it('names the other keys, only when there are some', () => {
    open();
    fireEvent.click(options()[4]!);
    expect(within(detail()).getByText('Also: F5')).toBeTruthy();
    fireEvent.click(options()[1]!);
    expect(within(detail()).queryByText(/^Also:/)).toBeNull();
  });

  it('describes a numbered Space by its position', () => {
    open();
    fireEvent.click(options()[7]!);
    expect(within(detail()).getByText('Go to Space 2')).toBeTruthy();
    expect(within(detail()).getByText('Switch to Space 2 in the current window.')).toBeTruthy();
  });
});

describe('search', () => {
  it('finds a title word', () => {
    open();
    type('closed');
    expect(titles()).toEqual(['Reopen Closed Tab']);
  });

  it('finds a keyword only Mac lists', () => {
    open();
    type('refresh');
    expect(titles()).toEqual(['Reload Page']);
  });

  it('finds a chord typed with words, a prefix and a plus', () => {
    open();
    type('ctrl shift t');
    expect(titles()).toEqual(['Reopen Closed Tab']);
    type('ctr shift t');
    expect(titles()).toEqual(['Reopen Closed Tab']);
    type('ctrl+shift+t');
    expect(titles()).toEqual(['Reopen Closed Tab']);
  });

  it('wants a single letter to be the key once the whole text found nothing', () => {
    open();
    type('ctrl t');
    expect(titles()).toEqual(['New Tab', 'Reopen Closed Tab']);
    type('t');
    expect(titles()).toContain('Go to Space 2');
  });

  it('does not join a modifier of one binding with the key of an alias', () => {
    open();
    type('ctrl f5');
    expect(screen.getByText('No Results')).toBeTruthy();
  });

  it('finds a Space by its name and by "space 2"', () => {
    open();
    type('work');
    expect(titles()).toEqual(['Go to Space "Work"']);
    type('space 2');
    expect(titles()).toEqual(['Go to Space 2']);
  });

  it('has the placeholder and a tooltip', () => {
    open();
    expect(field().getAttribute('placeholder')).toBe('Find shortcut keys');
    expect(field().getAttribute('title')).toBe('Search by name or keys, such as ctrl shift T.');
  });
});

describe('filter', () => {
  const filterButton = () => screen.getByRole('button', { name: 'Filter Shortcuts' });
  const choose = (name: string) => {
    fireEvent.click(filterButton());
    fireEvent.click(screen.getByRole('menuitemradio', { name }));
  };
  const withOverride = GROUPS.map((g) =>
    g.id === 'file'
      ? { ...g, rows: g.rows.map((r) => (r.commandId === 34014 ? { ...r, overridden: true } : r)) }
      : g.id === 'spaces'
        ? {
            ...g,
            rows: g.rows.map((r) =>
              r.commandId === 90005 ? { ...r, key: null, overridden: true } : r,
            ),
          }
        : g,
  );

  it('lists All, Customized, then the groups, with the choice ticked', () => {
    open();
    fireEvent.click(filterButton());
    const items = screen.getAllByRole('menuitemradio');
    expect(items.map((i) => i.textContent)).toEqual([
      'All Shortcuts',
      'Customized Shortcuts',
      'App',
      'File',
      'Edit',
      'View',
      'Spaces',
    ]);
    expect(items.map((i) => i.getAttribute('aria-checked'))).toEqual([
      'true',
      'false',
      'false',
      'false',
      'false',
      'false',
      'false',
    ]);
  });

  it('shows only the customized rows and marks the button', () => {
    open({ shortcuts: withOverride });
    expect(filterButton().getAttribute('data-active')).toBeNull();
    choose('Customized Shortcuts');
    expect(titles()).toEqual(['New Tab', 'Next Space']);
    expect(filterButton().getAttribute('data-active')).toBe('true');
    choose('All Shortcuts');
    expect(filterButton().getAttribute('data-active')).toBeNull();
  });

  it('shows one group, and the search applies on top', () => {
    open();
    choose('Spaces');
    expect(titles()).toEqual(['Next Space', 'Go to Space "Work"', 'Go to Space 2']);
    type('work');
    expect(titles()).toEqual(['Go to Space "Work"']);
  });
});

describe('recording', () => {
  const NEW_TAB = 34014;
  const COPY_URL = 90020;
  const HELP = 'Click the shortcut to record a new combination.';
  const RECORDING_HELP = 'Press Escape to cancel, or Backspace to remove the shortcut.';
  const PROMPT = 'Press shortcut\u2026';
  const UNSUPPORTED = 'Use a modifier key. Letters and symbols require Ctrl or Alt.';
  const SAVE_FAILED =
    'The change could not be saved. Your previous shortcuts are still active. Try the change again.';
  const rowOf = (name: string) => options().find((o) => titleOfOption(o) === name)!;
  const rowKey = (name: string) => within(rowOf(name)).getByRole('button');
  const caps = () => detail().querySelector<HTMLButtonElement>('.shortcut-record')!;
  const capTexts = () => Array.from(detail().querySelectorAll('kbd')).map((k) => k.textContent);
  const press = (keyCode: number, k: string, init: KeyboardEventInit = {}) =>
    // eslint-disable-next-line @typescript-eslint/no-deprecated
    fireEvent.keyDown(document.activeElement ?? document.body, { key: k, keyCode, ...init });
  const recording = () => screen.queryByRole('button', { name: PROMPT }) !== null;
  const start = (name = 'New Tab', state: Partial<SettingsState> = {}) => {
    const host = open(state);
    fireEvent.click(rowKey(name));
    expect(recording()).toBe(true);
    return host;
  };
  const T = (mods: object) =>
    JSON.stringify({ vk: 84, ctrl: false, shift: false, alt: false, ...mods });
  const change = (id: number, rest: Partial<ShortcutRow>) =>
    GROUPS.map((g) => ({
      ...g,
      rows: g.rows.map((r) => (r.commandId === id ? { ...r, ...rest } : r)),
    }));

  it('starts from the key in the list: selects the row, says so, asks for a key', () => {
    const host = open();
    expect(rowKey('New Tab').getAttribute('title')).toBe(HELP);
    expect(within(detail()).getByText(HELP)).toBeTruthy();
    fireEvent.click(rowKey('New Tab'));
    expect(selected()).toEqual(['New Tab']);
    expect(host.calls).toEqual(['shortcutRecording:on']);
    expect(caps().getAttribute('aria-label')).toBe(PROMPT);
    expect(document.activeElement).toBe(caps());
    expect(within(detail()).getByText(RECORDING_HELP)).toBeTruthy();
    expect(within(detail()).queryByText(HELP)).toBeNull();
  });

  it('starts and stops from the key in the detail', () => {
    const host = open();
    expect(caps().getAttribute('aria-label')).toBe('Ctrl+,');
    fireEvent.click(caps());
    expect(recording()).toBe(true);
    fireEvent.click(caps());
    expect(recording()).toBe(false);
    expect(host.calls).toEqual(['shortcutRecording:on', 'shortcutRecording:off']);
  });

  it('shows the held modifiers and an ellipsis (ShortcutRecordingSection.swift:22-30)', () => {
    start();
    expect(capTexts()).toEqual(['Ctrl', 'T']);
    press(17, 'Control', { ctrlKey: true });
    press(16, 'Shift', { ctrlKey: true, shiftKey: true });
    expect(capTexts()).toEqual(['Ctrl', 'Shift', '\u2026']);
    fireEvent.keyUp(caps(), { key: 'Shift', keyCode: 16, ctrlKey: true });
    expect(capTexts()).toEqual(['Ctrl', '\u2026']);
    fireEvent.keyUp(caps(), { key: 'Control', keyCode: 17 });
    expect(capTexts()).toEqual(['Ctrl', 'T']);
  });

  it('shows the ellipsis alone for a row without a key', () => {
    start('Copy URL');
    expect(capTexts()).toEqual(['\u2026']);
  });

  it('saves a recorded key at once and ends', () => {
    const host = start();
    press(84, 't', { altKey: true });
    expect(host.calls).toEqual([
      'shortcutRecording:on',
      `setShortcut:${String(NEW_TAB)}:${T({ alt: true })}`,
      'shortcutRecording:off',
    ]);
    expect(recording()).toBe(false);
  });

  it('cancels on Escape without closing the window', () => {
    const host = start();
    press(27, 'Escape');
    expect(host.calls).toEqual(['shortcutRecording:on', 'shortcutRecording:off']);
    press(27, 'Escape');
    expect(host.calls.at(-1)).toBe('close');
  });

  it('does nothing more for the repeats of the key that ended it', () => {
    const host = start();
    press(27, 'Escape');
    press(27, 'Escape', { repeat: true });
    expect(host.calls).toEqual(['shortcutRecording:on', 'shortcutRecording:off']);
    fireEvent.click(caps());
    press(70, 'f', { ctrlKey: true });
    press(70, 'f', { ctrlKey: true, repeat: true });
    expect(document.activeElement).not.toBe(field());
  });

  it('records Ctrl+F instead of moving to the search field', () => {
    const host = start();
    press(70, 'f', { ctrlKey: true });
    expect(host.calls[1]).toContain('"vk":70');
    expect(document.activeElement).not.toBe(field());
  });

  it('removes the key on Backspace', () => {
    const host = start();
    press(8, 'Backspace');
    expect(host.calls).toEqual([
      'shortcutRecording:on',
      `setShortcut:${String(NEW_TAB)}:null`,
      'shortcutRecording:off',
    ]);
  });

  it('sends nothing for Backspace on a row that has no key', () => {
    const host = start('Copy URL');
    press(8, 'Backspace');
    expect(host.calls).toEqual(['shortcutRecording:on', 'shortcutRecording:off']);
  });

  it('goes back to no change when a key given to an empty row is removed', () => {
    const host = start('Copy URL');
    press(84, 't', { altKey: true });
    act(() => {
      host.set({ shortcuts: change(COPY_URL, { key: cap('T', { alt: true }), overridden: true }) });
    });
    // The page remembers it across panes (Mac's view model lives as long).
    fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Shortcuts' }));
    fireEvent.click(rowKey('Copy URL'));
    press(8, 'Backspace');
    expect(host.calls).toContain(`resetShortcut:${String(COPY_URL)}`);
    expect(host.calls).not.toContain(`setShortcut:${String(COPY_URL)}:null`);
  });

  it('disables a row the user had changed before this page', () => {
    const host = start('Copy URL', {
      shortcuts: change(COPY_URL, { key: cap('T', { alt: true }), overridden: true }),
    });
    press(8, 'Backspace');
    expect(host.calls).toContain(`setShortcut:${String(COPY_URL)}:null`);
  });

  it.each([
    [
      'a press on another row',
      () => {
        fireEvent.click(rowOf('Reload Page'));
      },
    ],
    [
      'another filter',
      () => {
        fireEvent.click(screen.getByRole('button', { name: 'Filter Shortcuts' }));
        fireEvent.click(screen.getByRole('menuitemradio', { name: 'File' }));
      },
    ],
    ['the window losing the keyboard', () => fireEvent.blur(window)],
    [
      'the key losing the keyboard',
      () => {
        act(() => {
          field().focus();
        });
      },
    ],
    [
      'another pane',
      () => {
        fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
      },
    ],
  ])('ends with %s', (_name, act_) => {
    const host = start();
    act_();
    expect(recording()).toBe(false);
    expect(host.calls).toEqual(['shortcutRecording:on', 'shortcutRecording:off']);
  });

  it('takes a key the window took, once, and only while recording', () => {
    const taken = { vk: 87, ctrl: true, shift: false, alt: false };
    const host = start();
    act(() => {
      host.set({ shortcutKey: taken });
      host.set({ shortcutKey: { ...taken, vk: 81 } });
      host.set({ shortcutKey: null });
    });
    expect(host.calls).toEqual([
      'shortcutRecording:on',
      `setShortcut:${String(NEW_TAB)}:${JSON.stringify(taken)}`,
      'shortcutRecording:off',
    ]);
    act(() => {
      host.set({ shortcutKey: taken });
    });
    expect(host.calls).toHaveLength(3);
  });

  it('says what an unsupported key lacks and goes on recording', () => {
    const host = start();
    press(65, 'a');
    expect(screen.getByText(UNSUPPORTED)).toBeTruthy();
    expect(recording()).toBe(true);
    const dismiss = screen.getByRole('button', { name: 'Dismiss' });
    // The press must not take the keyboard from the key: that would end it.
    expect(fireEvent.mouseDown(dismiss)).toBe(false);
    fireEvent.click(dismiss);
    expect(screen.queryByText(UNSUPPORTED)).toBeNull();
    expect(recording()).toBe(true);
    press(27, 'Escape', { shiftKey: true });
    expect(screen.getByText('Escape shortcuts require Ctrl.')).toBeTruthy();
    press(84, 't', { altKey: true });
    expect(screen.queryByText('Escape shortcuts require Ctrl.')).toBeNull();
    expect(host.calls.filter((c) => c.startsWith('setShortcut:'))).toHaveLength(1);
  });

  it('drops the unsupported line on another row', () => {
    start();
    press(65, 'a');
    fireEvent.click(rowOf('Reload Page'));
    expect(screen.queryByText(UNSUPPORTED)).toBeNull();
  });

  it('resets a changed row only', () => {
    const host = open({ shortcuts: change(NEW_TAB, { overridden: true }) });
    const reset = () => screen.getByRole<HTMLButtonElement>('button', { name: 'Reset' });
    expect(reset().disabled).toBe(true);
    fireEvent.click(rowOf('New Tab'));
    expect(reset().disabled).toBe(false);
    fireEvent.click(reset());
    expect(host.calls).toEqual([`resetShortcut:${String(NEW_TAB)}`]);
  });

  it('keeps the save failure until Dismiss or the next change', () => {
    const host = open({ shortcuts: change(NEW_TAB, { overridden: true }) });
    const fail = () => {
      act(() => {
        host.set({ shortcutSaveFailed: true });
        host.set({ shortcutSaveFailed: false });
      });
    };
    fail();
    expect(screen.getByText(SAVE_FAILED)).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(screen.queryByText(SAVE_FAILED)).toBeNull();
    fail();
    fireEvent.click(rowOf('New Tab'));
    expect(screen.getByText(SAVE_FAILED)).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Reset' }));
    expect(screen.queryByText(SAVE_FAILED)).toBeNull();
  });
});

describe('keys', () => {
  it('puts the keyboard in the field with Ctrl+F on this pane only', () => {
    const host = new FakeSettingsHost({ shortcuts: GROUPS });
    render(<SettingsApp host={host} />);
    fireEvent.keyDown(document.body, { key: 'f', ctrlKey: true });
    expect(screen.queryByRole('textbox', { name: 'Find shortcut keys' })).toBeNull();
    fireEvent.click(screen.getByRole('tab', { name: 'Shortcuts' }));
    fireEvent.keyDown(document.body, { key: 'f', ctrlKey: true });
    expect(document.activeElement).toBe(field());
  });

  it('takes the keyboard out of the field on Escape, keeps the text, and does not close', () => {
    const host = open();
    field().focus();
    type('refresh');
    fireEvent.keyDown(field(), { key: 'Escape' });
    expect(document.activeElement).not.toBe(field());
    expect((field() as HTMLInputElement).value).toBe('refresh');
    expect(host.calls.filter((c) => c.startsWith('close'))).toEqual([]);
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(host.calls.filter((c) => c.startsWith('close'))).toHaveLength(1);
  });
});
