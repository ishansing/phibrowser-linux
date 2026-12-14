// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenDownloadsPanelMessage } from '../bridge';
import { Downloads } from './Downloads';

const NOW = Date.UTC(2026, 10, 25, 20, 0, 0);

function row(over: Record<string, unknown> = {}) {
  return {
    id: 3,
    name: 'report.pdf',
    url: 'http://127.0.0.1:8000/slow/report.pdf',
    host: '127.0.0.1',
    state: 'in_progress',
    paused: false,
    received: 300000,
    total: 4000000,
    speed: 300000,
    percent: 7,
    end_time: 0,
    exists: true,
    danger: 'normal',
    insecure: false,
    mime: 'application/pdf',
    can_open: false,
    can_resume: false,
    buttons: [
      { id: 'copy', enabled: true },
      { id: 'pause', enabled: true },
      { id: 'cancel', enabled: true },
    ],
    ...over,
  };
}

function panel(rows: unknown[], id = 14): OpenDownloadsPanelMessage {
  return {
    type: 'open_downloads_panel',
    id,
    x: 12,
    y: 52,
    maxHeight: 640,
    fill: false,
    json: JSON.stringify(rows),
  };
}

function setup(rows: unknown[], origin = { x: 0, y: 0 }) {
  const bridge = new FakeOverlayBridge();
  const onAction = vi.fn();
  const onPage = vi.fn();
  const onDismiss = vi.fn();
  render(
    <Downloads
      panel={panel(rows)}
      origin={origin}
      bridge={bridge}
      onAction={onAction}
      onPage={onPage}
      onDismiss={onDismiss}
    />,
  );
  return { bridge, onAction, onPage, onDismiss };
}

const rowEl = (name: string) =>
  screen.getByText((_, el) => el?.getAttribute('data-download-name') === name, {
    selector: '[role=listitem]',
  });

beforeEach(() => {
  vi.useFakeTimers({ shouldAdvanceTime: false });
  vi.setSystemTime(NOW);
});
afterEach(() => {
  vi.useRealTimers();
});

describe('the downloads popup', () => {
  it('says No Downloads when there are none, with the footer under it', () => {
    setup([]);
    expect(screen.getByText('No Downloads')).toBeTruthy();
    expect(screen.queryAllByRole('listitem')).toHaveLength(0);
    // Mac DownloadsListView.swift:104-114: the words and a right chevron.
    const footer = screen.getByRole('button', { name: 'All Downloads' });
    expect(footer.querySelector('svg')).toBeTruthy();
  });

  it('opens where the client put it, 340 wide (DownloadsListView.swift:27)', () => {
    setup([row()]);
    const box = screen.getByRole('dialog', { name: 'Downloads' });
    expect(box.style.left).toBe('12px');
    expect(box.style.top).toBe('52px');
    expect(box.classList.contains('downloads')).toBe(true);
  });

  // The client reports a box of min(room, 317) to the framework
  // (client/overlay_manager.cc DownloadsRect, kDownloadsMaxHeight); an inline
  // maxHeight above 317 drew the popup taller than that box.
  it('is at most 317 high when there is more room below it', () => {
    setup([row()]);
    expect(screen.getByRole('dialog', { name: 'Downloads' }).style.maxHeight).toBe('317px');
  });

  it('is as high as the room when the room is less than 317', () => {
    const bridge = new FakeOverlayBridge();
    render(
      <Downloads
        panel={{ ...panel([row()]), maxHeight: 200 }}
        origin={{ x: 0, y: 0 }}
        bridge={bridge}
        onAction={vi.fn()}
        onPage={vi.fn()}
        onDismiss={vi.fn()}
      />,
    );
    expect(screen.getByRole('dialog', { name: 'Downloads' }).style.maxHeight).toBe('200px');
  });

  // Above the sidebar footer's button the client reports a box of
  // min(room, 317) whatever the rows (Mac's popover is
  // 340 x 317, SidebarBottomBar.swift:307): it is drawn that high.
  it('is as high as its box when the client says it fills it', () => {
    const bridge = new FakeOverlayBridge();
    render(
      <Downloads
        panel={{ ...panel([]), maxHeight: 290, fill: true }}
        origin={{ x: 0, y: 0 }}
        bridge={bridge}
        onAction={vi.fn()}
        onPage={vi.fn()}
        onDismiss={vi.fn()}
      />,
    );
    const box = screen.getByRole('dialog', { name: 'Downloads' });
    expect(box.style.height).toBe('290px');
    expect(box.style.maxHeight).toBe('290px');
  });

  it('is drawn at its place in this page, whose window is the box and its shadow', () => {
    setup([row()], { x: 12 - 30, y: 52 - 22 });
    const box = screen.getByRole('dialog', { name: 'Downloads' });
    expect(box.style.left).toBe('30px');
    expect(box.style.top).toBe('22px');
    // Where it is in the client area, for the verify scenarios.
    expect(box.dataset['clientX']).toBe('12');
    expect(box.dataset['clientY']).toBe('52');
  });

  it('shows a running row with its progress, and bytes and speed on hover', () => {
    setup([row()]);
    const item = rowEl('report.pdf');
    const bar = within(item).getByRole('progressbar');
    expect(bar.getAttribute('aria-valuenow')).toBe('7');
    fireEvent.mouseEnter(item);
    expect(within(item).getByText('0.3 / 4.0 MB\u30fb300 KB/s')).toBeTruthy();
    expect(within(item).queryByRole('progressbar')).toBeNull();
    fireEvent.mouseLeave(item);
    expect(within(item).getByRole('progressbar')).toBeTruthy();
  });

  it('says Paused instead of the speed of a paused row', () => {
    setup([
      row({
        paused: true,
        buttons: [
          { id: 'copy', enabled: true },
          { id: 'resume', enabled: true },
          { id: 'cancel', enabled: true },
        ],
      }),
    ]);
    const item = rowEl('report.pdf');
    fireEvent.mouseEnter(item);
    expect(within(item).getByText('0.3 / 4.0 MB\u30fbPaused')).toBeTruthy();
  });

  it('shows when a finished row finished and where the others came from', () => {
    setup([
      row({ id: 5, name: 'done.txt', state: 'complete', end_time: NOW / 1000 - 300 }),
      row({ id: 6, name: 'gone.bin', state: 'cancelled' }),
    ]);
    expect(within(rowEl('done.txt')).getByText('5 min ago')).toBeTruthy();
    expect(within(rowEl('gone.bin')).getByText('From 127.0.0.1')).toBeTruthy();
  });

  it('strikes through and labels cancelled, failed and deleted rows', () => {
    setup([
      row({ id: 1, name: 'a', state: 'cancelled' }),
      row({ id: 2, name: 'b', state: 'interrupted' }),
      row({ id: 3, name: 'c', state: 'complete', exists: false, end_time: NOW / 1000 }),
      row({ id: 4, name: 'd', state: 'complete', end_time: NOW / 1000 }),
    ]);
    const label = (name: string) => rowEl(name).querySelector('.download-status')?.textContent;
    const struck = (name: string) =>
      rowEl(name).querySelector('.download-name')?.classList.contains('struck');
    expect([label('a'), label('b'), label('c'), label('d')]).toEqual([
      '\u00b7 Canceled',
      '\u00b7 Failed',
      '\u00b7 Deleted',
      undefined,
    ]);
    expect([struck('a'), struck('b'), struck('c'), struck('d')]).toEqual([true, true, true, false]);
  });

  it('draws the buttons the client gave, greyed when not enabled', () => {
    setup([
      row({
        state: 'complete',
        buttons: [
          { id: 'copy', enabled: true },
          { id: 'show', enabled: false },
          { id: 'remove', enabled: true },
        ],
      }),
    ]);
    const item = rowEl('report.pdf');
    const names = within(item)
      .getAllByRole('button')
      .map((b) => [b.getAttribute('aria-label'), (b as HTMLButtonElement).disabled]);
    expect(names).toEqual([
      ['Copy Link', false],
      ['Show in Folder', true],
      ['Remove', false],
    ]);
  });

  it('asks the client for a button and copies the link itself', async () => {
    const writeText = vi.fn(() => Promise.resolve());
    Object.assign(navigator, { clipboard: { writeText } });
    const { onAction } = setup([row()]);
    const item = rowEl('report.pdf');
    fireEvent.click(within(item).getByRole('button', { name: 'Pause' }));
    fireEvent.click(within(item).getByRole('button', { name: 'Cancel' }));
    expect(onAction.mock.calls).toEqual([
      [3, 'pause'],
      [3, 'cancel'],
    ]);
    fireEvent.click(within(item).getByRole('button', { name: 'Copy Link' }));
    expect(writeText).toHaveBeenCalledWith('http://127.0.0.1:8000/slow/report.pdf');
    expect(onAction).toHaveBeenCalledTimes(2);
    // The copied mark for a second (DownloadItemRow.swift:479-486).
    expect(within(item).getByRole('button', { name: 'Copy Link' }).dataset['copied']).toBe('true');
    await act(async () => {
      await vi.advanceTimersByTimeAsync(1000);
    });
    expect(within(item).getByRole('button', { name: 'Copy Link' }).dataset['copied']).toBe(
      undefined,
    );
  });

  it('opens a finished safe file on a double click, nothing else does', () => {
    const { onAction } = setup([
      row({ id: 5, name: 'ok.txt', state: 'complete', can_open: true }),
      row({ id: 6, name: 'no.txt', state: 'complete', can_open: false }),
    ]);
    fireEvent.doubleClick(rowEl('ok.txt').querySelector('.download-info')!);
    fireEvent.doubleClick(rowEl('no.txt').querySelector('.download-info')!);
    expect(onAction.mock.calls).toEqual([[5, 'open']]);
  });

  it('shows the short safety text with the long one as its tooltip', () => {
    setup([
      row({
        danger: 'warning',
        insecure: true,
        buttons: [
          { id: 'keep', enabled: true },
          { id: 'discard', enabled: true },
        ],
      }),
    ]);
    const item = rowEl('report.pdf');
    const text = within(item).getByText('Insecure download blocked');
    expect(text.getAttribute('title')).toBe(
      "This site isn't using a secure connection and the file may have been tampered with",
    );
    expect(within(item).queryByRole('progressbar')).toBeNull();
    expect(
      within(item)
        .getAllByRole('button')
        .map((b) => b.getAttribute('aria-label')),
    ).toEqual(['Keep', 'Discard']);
  });

  it('draws a file icon of the category', () => {
    setup([row({ mime: '', name: 'x.zip' })]);
    expect(rowEl('x.zip').querySelector('[data-category]')?.getAttribute('data-category')).toBe(
      'archive',
    );
  });

  it('takes new rows for its own id only', () => {
    const { bridge } = setup([row()]);
    act(() => {
      bridge.emit({ type: 'downloads_rows', id: 99, json: '[]' });
    });
    expect(screen.queryAllByRole('listitem')).toHaveLength(1);
    act(() => {
      bridge.emit({
        type: 'downloads_rows',
        id: 14,
        json: JSON.stringify([row({ id: 8, name: 'new.bin' })]),
      });
    });
    expect(screen.getAllByRole('listitem').map((el) => el.dataset['downloadName'])).toEqual([
      'new.bin',
    ]);
  });

  it('opens the footer page, and closes on Escape and Ctrl+J', () => {
    const { onPage, onDismiss } = setup([row()]);
    fireEvent.click(screen.getByRole('button', { name: 'All Downloads' }));
    expect(onPage).toHaveBeenCalledTimes(1);
    const box = screen.getByRole('dialog', { name: 'Downloads' });
    fireEvent.keyDown(box, { key: 'Escape' });
    fireEvent.keyDown(box, { key: 'j', ctrlKey: true });
    expect(onDismiss.mock.calls).toEqual([['escape'], ['key']]);
  });

  // A press outside the box is not this page's; it reaches
  // what is below and the client closes the popup (rule 43).
  it('has no backdrop of its own', () => {
    setup([row()]);
    expect(document.querySelector('.overlay-backdrop')).toBeNull();
  });
  it('still closes on Escape after the focused button went away with its state', () => {
    const { bridge, onDismiss } = setup([row()]);
    const pause = within(rowEl('report.pdf')).getByRole('button', { name: 'Pause' });
    pause.focus();
    act(() => {
      bridge.emit({
        type: 'downloads_rows',
        id: 14,
        json: JSON.stringify([
          row({ state: 'cancelled', buttons: [{ id: 'copy', enabled: true }] }),
        ]),
      });
    });
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(onDismiss.mock.calls).toEqual([['escape']]);
  });
});
