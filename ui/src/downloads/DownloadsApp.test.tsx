// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The All Downloads page as the user sees it: Mac AllDownloadsListView.swift
// (header, filter, banner, empty state, sections) and DownloadItemRow.swift
// (each row's lines and buttons).

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import type {
  DownloadItem,
  DownloadsClientMessage,
  DownloadsPageMessage,
} from '../bridge/downloads-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { DownloadsApp } from './DownloadsApp';
import { DownloadsModel } from './model';
import { item } from './test-items';

type Bridge = FakeBridge<DownloadsClientMessage, DownloadsPageMessage>;

const NOW = new Date(2026, 11, 8, 12, 0).getTime();
const PROFILES = [
  { id: 'Default', name: 'Person 1' },
  { id: 'Work', name: 'Work' },
];

afterEach(cleanup);

function lastQuery(bridge: Bridge) {
  const query = bridge.sent.filter((m) => m.type === 'downloads_query').at(-1);
  if (!query) throw new Error('no query');
  return query;
}

function show(items: DownloadItem[] = [], failed: string[] = []) {
  const bridge: Bridge = new FakeBridge();
  const model = new DownloadsModel(bridge);
  render(<DownloadsApp model={model} now={() => NOW} />);
  act(() => {
    bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
    bridge.deliver({
      type: 'downloads_reply',
      request: lastQuery(bridge).request,
      items,
      failed,
    });
  });
  return { bridge, model };
}

const rowOf = (name: string) => {
  const row = screen.getByText(name).closest('[data-download-row]');
  if (!(row instanceof HTMLElement)) throw new Error(`no row ${name}`);
  return row;
};
const hover = (row: HTMLElement) => {
  fireEvent.mouseEnter(row);
};
/** The row's buttons, as the pointer over it shows them. */
const buttonsOf = (row: HTMLElement) => {
  hover(row);
  return within(row)
    .queryAllByRole('button')
    .map((b) => b.getAttribute('aria-label'));
};
const button = (row: HTMLElement, name: string) => {
  hover(row);
  return within(row).getByRole('button', { name });
};
const lastAction = (bridge: Bridge) => bridge.sent.at(-1);

describe('the page', () => {
  it('is titled All Downloads (AllDownloadsListView.swift:286)', () => {
    show();
    expect(screen.getByRole('heading', { level: 1 }).textContent).toBe('All Downloads');
  });

  it('has the search field with its placeholder (:198)', () => {
    show();
    const field = screen.getByRole('searchbox', { name: 'Search Downloads' });
    expect(field.getAttribute('placeholder')).toBe('Search Downloads');
  });

  it('shows the spinner while loading and keeps the rows (:22-25)', () => {
    const { model } = show([item('a')]);
    expect(screen.queryByRole('status', { name: 'Loading Downloads\u2026' })).toBeNull();
    act(() => {
      model.selectProfile('Default');
    });
    expect(screen.getByRole('status', { name: 'Loading Downloads\u2026' })).toBeTruthy();
    expect(screen.getByText('a.zip')).toBeTruthy();
  });

  it('shows the failure banner with the names (:29-38)', () => {
    show([], ['Work', 'Gone']);
    const banner = screen.getByText('Some profiles could not be loaded.').parentElement;
    expect(banner?.textContent).toContain('Work, Gone');
  });

  it('has no banner when nothing failed', () => {
    show();
    expect(screen.queryByText('Some profiles could not be loaded.')).toBeNull();
  });

  it('says No Downloads with the download icon, and No Matching Downloads while searching', () => {
    show();
    expect(screen.getByText('No Downloads')).toBeTruthy();
    expect(document.querySelector('[data-empty-icon="download"]')).toBeTruthy();
    fireEvent.change(screen.getByRole('searchbox'), { target: { value: 'x' } });
    expect(screen.getByText('No Matching Downloads')).toBeTruthy();
    expect(document.querySelector('[data-empty-icon="search"]')).toBeTruthy();
  });

  it('says Loading Downloads before the first answer (:116-118)', () => {
    const bridge: Bridge = new FakeBridge();
    render(<DownloadsApp model={new DownloadsModel(bridge)} now={() => NOW} />);
    expect(screen.getAllByText('Loading Downloads\u2026').length).toBeGreaterThan(0);
  });

  it('heads each day with its date and puts Unknown Date last (:70-81)', () => {
    show([
      item('a', { startTime: new Date(2026, 11, 8, 9).getTime() }),
      item('b', { startTime: new Date(2026, 11, 7, 9).getTime() }),
      item('c', { startTime: 0 }),
    ]);
    const headers = screen.getAllByRole('heading', { level: 2 }).map((h) => h.textContent);
    expect(headers).toEqual(['December 8, 2026', 'December 7, 2026', 'Unknown Date']);
  });

  it('filters by the search as typed, at once (:200)', () => {
    show([item('apple'), item('pear')]);
    fireEvent.change(screen.getByRole('searchbox'), { target: { value: 'APP' } });
    expect(screen.getByText('apple.zip')).toBeTruthy();
    expect(screen.queryByText('pear.zip')).toBeNull();
  });

  it('puts the keyboard in the search field on Ctrl+F (:253-263)', () => {
    show();
    const event = new KeyboardEvent('keydown', { key: 'f', ctrlKey: true, cancelable: true });
    act(() => {
      document.dispatchEvent(event);
    });
    expect(document.activeElement).toBe(screen.getByRole('searchbox'));
    expect(event.defaultPrevented).toBe(true);
  });
});

describe('the profile filter (AllDownloadsListView.swift:138-171)', () => {
  it('is labelled All, and lists All then each profile', () => {
    show();
    const button = screen.getByRole('button', { name: 'All' });
    fireEvent.click(button);
    const menu = screen.getByRole('menu');
    expect(
      within(menu)
        .getAllByRole('menuitemradio')
        .map((i) => i.textContent),
    ).toEqual(['All', 'Person 1', 'Work']);
    expect(within(menu).getByRole('separator')).toBeTruthy();
    expect(
      within(menu).getByRole('menuitemradio', { name: 'All' }).getAttribute('aria-checked'),
    ).toBe('true');
  });

  it('asks for the profile chosen, and shows its name', () => {
    const { bridge } = show();
    fireEvent.click(screen.getByRole('button', { name: 'All' }));
    fireEvent.click(screen.getByRole('menuitemradio', { name: 'Work' }));
    expect(lastQuery(bridge).profileIds).toEqual(['Work']);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(screen.getByRole('button', { name: 'Work' })).toBeTruthy();
  });

  it('closes on Escape without a choice', () => {
    const { bridge } = show();
    const before = bridge.sent.length;
    fireEvent.click(screen.getByRole('button', { name: 'All' }));
    // The keyboard is in the menu once it opens, on the chosen entry.
    expect(document.activeElement).toBe(screen.getByRole('menuitemradio', { name: 'All' }));
    fireEvent.keyDown(document.activeElement!, { key: 'Escape' });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(bridge.sent.length).toBe(before);
  });
});

describe('a row (DownloadItemRow.swift)', () => {
  it('shows its buttons only under the pointer (:28-30, :53-57)', () => {
    show([item('a')]);
    const row = rowOf('a.zip');
    const buttons = row.querySelector('.downloads-row-buttons');
    expect(buttons?.getAttribute('data-shown')).toBe('false');
    expect(buttons?.getAttribute('aria-hidden')).toBe('true');
    hover(row);
    expect(buttons?.getAttribute('data-shown')).toBe('true');
    expect(buttons?.getAttribute('aria-hidden')).toBeNull();
    fireEvent.mouseLeave(row);
    expect(buttons?.getAttribute('data-shown')).toBe('false');
  });

  it('has the buttons of a complete download, Show in Folder by canShowInFolder (:328-348)', () => {
    show([item('a'), item('b', { canShowInFolder: false })]);
    expect(buttonsOf(rowOf('a.zip'))).toEqual(['Copy Link', 'Show in Folder', 'Remove']);
    const show1 = button(rowOf('a.zip'), 'Show in Folder');
    expect((show1 as HTMLButtonElement).disabled).toBe(false);
    const show2 = button(rowOf('b.zip'), 'Show in Folder');
    expect((show2 as HTMLButtonElement).disabled).toBe(true);
  });

  it('has the buttons of a running and of a paused download (:309-326)', () => {
    show([item('a', { state: 0 }), item('b', { state: 0, isPaused: true })]);
    expect(buttonsOf(rowOf('a.zip'))).toEqual(['Copy Link', 'Pause', 'Cancel']);
    expect(buttonsOf(rowOf('b.zip'))).toEqual(['Copy Link', 'Resume', 'Cancel']);
  });

  it('has Retry for a stopped download only when it can resume (:353-373)', () => {
    show([item('a', { state: 2 }), item('b', { state: 3, canResume: true })]);
    expect(buttonsOf(rowOf('a.zip'))).toEqual(['Copy Link', 'Remove']);
    expect(buttonsOf(rowOf('b.zip'))).toEqual(['Copy Link', 'Retry', 'Remove']);
  });

  it('has the safety buttons before any other (:267-304)', () => {
    show([
      item('scan', { dangerType: 10, state: 0 }),
      item('warn', { isDangerous: true, dangerType: 1, state: 0 }),
      item('block', { isDangerous: true, dangerType: 2, state: 3 }),
      item('policy', { dangerType: 11, state: 3 }),
    ]);
    expect(buttonsOf(rowOf('scan.zip'))).toEqual(['Cancel']);
    expect(buttonsOf(rowOf('warn.zip'))).toEqual(['Keep', 'Discard']);
    expect(buttonsOf(rowOf('block.zip'))).toEqual(['Discard']);
    expect(buttonsOf(rowOf('policy.zip'))).toEqual(['Discard']);
  });

  it('sends the verb of each button (DownloadsManager.swift:510-581)', () => {
    const { bridge } = show([
      item('run', { state: 0, profileId: 'Work' }),
      item('paused', { state: 0, isPaused: true }),
      item('done'),
      item('failed', { state: 3, canResume: true }),
      item('warn', { isDangerous: true, dangerType: 1 }),
      item('insecure', { isInsecure: true, insecureDownloadStatus: 3 }),
      item('scan', { dangerType: 10 }),
    ]);
    const press = (name: string, label: string) => {
      fireEvent.click(button(rowOf(name), label));
      return lastAction(bridge);
    };
    expect(press('run.zip', 'Pause')).toEqual({
      type: 'downloads_action',
      profileId: 'Work',
      guid: 'run',
      action: 'pause',
    });
    expect(press('run.zip', 'Cancel')).toMatchObject({ action: 'cancel' });
    expect(press('paused.zip', 'Resume')).toMatchObject({ action: 'resume' });
    expect(press('done.zip', 'Show in Folder')).toMatchObject({ action: 'show', guid: 'done' });
    expect(press('done.zip', 'Remove')).toMatchObject({ action: 'remove', guid: 'done' });
    expect(press('failed.zip', 'Retry')).toMatchObject({ action: 'resume', guid: 'failed' });
    expect(press('failed.zip', 'Remove')).toMatchObject({ action: 'remove', guid: 'failed' });
    expect(press('warn.zip', 'Keep')).toMatchObject({ action: 'validate-dangerous' });
    expect(press('warn.zip', 'Discard')).toMatchObject({ action: 'remove', guid: 'warn' });
    expect(press('insecure.zip', 'Keep')).toMatchObject({ action: 'validate-insecure' });
    expect(press('scan.zip', 'Cancel')).toMatchObject({ action: 'cancel', guid: 'scan' });
  });

  it('writes the raw URL on Copy Link, and tells the client nothing (DownloadsManager.swift:583-588)', () => {
    const writeText = vi.fn(() => Promise.resolve());
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    const { bridge } = show([item('a', { url: 'http://127.0.0.1:8000/a b.zip?x=1' })]);
    const before = bridge.sent.length;
    fireEvent.click(button(rowOf('a.zip'), 'Copy Link'));
    expect(writeText).toHaveBeenCalledWith('http://127.0.0.1:8000/a b.zip?x=1');
    expect(bridge.sent.length).toBe(before);
  });

  it('strikes the name through and says why (:93-110, :174-185)', () => {
    show([
      item('c', { state: 2 }),
      item('f', { state: 3 }),
      item('d', { canShowInFolder: false }),
      item('ok'),
    ]);
    const label = (name: string) => rowOf(name).querySelector('.downloads-row-status')?.textContent;
    const struck = (name: string) =>
      rowOf(name).querySelector('.downloads-row-name')?.getAttribute('data-struck');
    expect(label('c.zip')).toBe('\u00b7 Canceled');
    expect(label('f.zip')).toBe('\u00b7 Failed');
    expect(label('d.zip')).toBe('\u00b7 Deleted');
    expect(label('ok.zip')).toBeUndefined();
    expect([struck('c.zip'), struck('f.zip'), struck('d.zip'), struck('ok.zip')]).toEqual([
      'true',
      'true',
      'true',
      'false',
    ]);
  });

  it('says when a complete download ended, else where it came from (:113-154)', () => {
    show([
      item('a', { endTime: NOW - 5 * 60 * 1000 }),
      item('b', { state: 2, url: 'http://127.0.0.1:8000/b.zip' }),
      item('c', { endTime: 0 }),
    ]);
    expect(within(rowOf('a.zip')).getByText('5 min ago')).toBeTruthy();
    expect(within(rowOf('b.zip')).getByText('From 127.0.0.1')).toBeTruthy();
    expect(within(rowOf('c.zip')).getByText('From 127.0.0.1')).toBeTruthy();
  });

  it('shows the progress bar of a running download, and its numbers under the pointer (:228-263)', () => {
    show([
      item('a', {
        state: 0,
        percentComplete: 40,
        receivedBytes: 4e6,
        totalBytes: 1e7,
        currentSpeed: 2e6,
      }),
      item('b', {
        state: 0,
        isPaused: true,
        receivedBytes: 4e6,
        totalBytes: 1e7,
        currentSpeed: 2e6,
      }),
    ]);
    const bar = within(rowOf('a.zip')).getByRole('progressbar');
    expect(bar.getAttribute('aria-valuenow')).toBe('40');
    hover(rowOf('a.zip'));
    expect(within(rowOf('a.zip')).queryByRole('progressbar')).toBeNull();
    expect(rowOf('a.zip').querySelector('.downloads-row-second')?.textContent).toBe(
      '4.0 / 10.0 MB\u30fb2.0 MB/s',
    );
    hover(rowOf('b.zip'));
    expect(rowOf('b.zip').querySelector('.downloads-row-second')?.textContent).toBe(
      '4.0 / 10.0 MB\u30fbPaused',
    );
  });

  it('shows the safety text with the long text as its tip (:205-225)', () => {
    show([item('w', { isDangerous: true, dangerType: 5, state: 0 })]);
    const text = within(rowOf('w.zip')).getByText('Suspicious download blocked');
    expect(text.getAttribute('title')).toBe(
      "This file isn't commonly downloaded and it may be dangerous",
    );
  });

  it('opens on a double click only a complete, safe, openable file (:49-51, :81-90)', () => {
    const { bridge } = show([
      item('ok'),
      item('run', { state: 0 }),
      item('warn', { isDangerous: true, dangerType: 1 }),
      item('closed', { canOpenDownload: false }),
    ]);
    const before = bridge.sent.length;
    for (const name of ['run.zip', 'warn.zip', 'closed.zip']) {
      fireEvent.doubleClick(screen.getByText(name));
    }
    expect(bridge.sent.length).toBe(before);
    fireEvent.doubleClick(screen.getByText('ok.zip'));
    expect(lastAction(bridge)).toMatchObject({ action: 'open', guid: 'ok' });
  });

  it('has no menu of its own (:350-351)', () => {
    show([item('a')]);
    expect(buttonsOf(rowOf('a.zip'))).not.toContain('More');
    expect(within(rowOf('a.zip')).queryByRole('menu')).toBeNull();
  });
});
