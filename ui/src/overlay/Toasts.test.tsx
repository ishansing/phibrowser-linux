// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads toasts: what a toast shows and when it
// leaves. Timing as Mac (LivingDownloadsListView.swift:84-119,
// 158-164): 3 s after it appeared; again 3 s from the moment its download
// ended while it was up; not while the pointer is over it (3 s anew after it
// left); never while its safety state is not normal.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { OpenToastsMessage } from '../bridge';
import { COPIED_MS } from './downloads';
import { Toasts } from './Toasts';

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
    buttons: [],
    ...over,
  };
}

function message(rows: unknown[], x = 664, y = 520): OpenToastsMessage {
  return { type: 'open_toasts', id: 21, x, y, json: JSON.stringify(rows) };
}

function setup(rows: unknown[], origin = { x: 0, y: 0 }) {
  const onRanOut = vi.fn<(download: number) => void>();
  const onDismiss = vi.fn<(download: number) => void>();
  const onAction = vi.fn<(download: number, action: string) => void>();
  const props = { origin, onRanOut, onDismiss, onAction };
  const view = render(<Toasts toasts={message(rows)} {...props} />);
  const update = (next: unknown[]) => {
    view.rerender(<Toasts toasts={message(next)} {...props} />);
  };
  return { ...view, onRanOut, onDismiss, onAction, update };
}

const toastOf = (name: string) =>
  document.querySelector<HTMLElement>(`.toast[data-download-name="${name}"]`);
const advance = (ms: number) => {
  act(() => {
    vi.advanceTimersByTime(ms);
  });
};

beforeEach(() => {
  vi.useFakeTimers();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('Toasts: what a toast shows', () => {
  // Mac LivingDownloadsListView.swift:407-441,486-495.
  it('shows the file icon, the name, where it is from and a progress', () => {
    setup([row()]);
    const toast = toastOf('report.pdf');
    expect(toast).not.toBeNull();
    expect(toast!.querySelector('.download-file-icon')).not.toBeNull();
    expect(toast!.textContent).toContain('From 127.0.0.1');
    const progress = screen.getByRole('progressbar');
    expect(progress.getAttribute('aria-valuenow')).toBe('7');
  });

  it('shows the progress of new rows', () => {
    const { update } = setup([row()]);
    update([row({ received: 2000000, percent: 50 })]);
    expect(screen.getByRole('progressbar').getAttribute('aria-valuenow')).toBe('50');
  });

  // Mac's ring is orange while paused (LivingDownloadsListView.swift:492).
  it('marks a paused download', () => {
    setup([row({ paused: true })]);
    expect(document.querySelector('.toast-ring')!.classList.contains('paused')).toBe(true);
  });

  // A finished or failed download shows its state while up: the progress
  // goes and the toast carries the state (its buttons: see below).
  it('shows that its download ended', () => {
    const { update } = setup([row()]);
    update([row({ state: 'complete', percent: 100 })]);
    expect(screen.queryByRole('progressbar')).toBeNull();
    expect(toastOf('report.pdf')!.dataset['state']).toBe('complete');
    update([row({ state: 'interrupted' })]);
    expect(toastOf('report.pdf')!.dataset['state']).toBe('interrupted');
  });

  // Mac: the safety short text instead of the host (:415-433).
  it('shows the safety text of an unsafe download', () => {
    setup([row({ danger: 'warning' })]);
    expect(toastOf('report.pdf')!.textContent).not.toContain('From 127.0.0.1');
  });

  // Never the keyboard.
  it('takes no focus', () => {
    setup([row()]);
    // The toast is drawn: nothing drawn would pass the next line as well.
    expect(toastOf('report.pdf')).not.toBeNull();
    expect(document.activeElement).toBe(document.body);
  });

  // One toast per row, oldest first, at the client's place.
  it('stacks one toast per row at the place the client gave', () => {
    const { container } = setup([row({ id: 4, name: 'a.bin' }), row({ id: 5, name: 'b.bin' })], {
      x: 644,
      y: 510,
    });
    const names = [...container.querySelectorAll('.toast-name')].map((n) => n.textContent);
    expect(names).toEqual(['a.bin', 'b.bin']);
    const stack = container.querySelector<HTMLElement>('.toast-stack')!;
    expect(stack.style.left).toBe('20px');
    expect(stack.style.top).toBe('10px');
  });
});

describe('Toasts: when a toast leaves', () => {
  it('leaves 3 s after it appeared although its download still runs', () => {
    const { onRanOut } = setup([row()]);
    advance(2999);
    expect(onRanOut).not.toHaveBeenCalled();
    expect(toastOf('report.pdf')).not.toBeNull();
    advance(1);
    expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
    expect(toastOf('report.pdf')).toBeNull();
  });

  it('progress does not restart the count', () => {
    const { onRanOut, update } = setup([row()]);
    advance(2000);
    update([row({ received: 2000000, percent: 50 })]);
    advance(1000);
    expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
  });

  for (const state of ['complete', 'cancelled', 'interrupted']) {
    it(`counts 3 s anew from the moment its download is ${state}`, () => {
      const { onRanOut, update } = setup([row()]);
      advance(2000);
      update([row({ state })]);
      advance(2999);
      expect(onRanOut).not.toHaveBeenCalled();
      advance(1);
      expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
    });
  }

  // Only an end restarts it (LivingDownloadsListView.swift:46-56,158-164): a
  // failed download that runs again (Retry) does not.
  it('a download that runs again after it failed does not restart the count', () => {
    const { onRanOut, update } = setup([row()]);
    advance(1000);
    update([row({ state: 'interrupted' })]);
    advance(1000);
    update([row()]);
    advance(2000);
    expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
  });

  // Mac LivingDownloadsListView.swift:105-119.
  it('stays while the pointer is over it and leaves 3 s after the pointer left', () => {
    const { onRanOut } = setup([row()]);
    advance(2000);
    fireEvent.mouseEnter(toastOf('report.pdf')!);
    advance(10000);
    expect(onRanOut).not.toHaveBeenCalled();
    fireEvent.mouseLeave(toastOf('report.pdf')!);
    advance(2999);
    expect(onRanOut).not.toHaveBeenCalled();
    advance(1);
    expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
  });

  it('an end under the pointer does not start the count', () => {
    const { onRanOut, update } = setup([row()]);
    fireEvent.mouseEnter(toastOf('report.pdf')!);
    update([row({ state: 'complete' })]);
    advance(10000);
    expect(onRanOut).not.toHaveBeenCalled();
  });

  // LivingDownloadsListView.swift:58-87: no count while not normal; it
  // starts when the state becomes normal.
  it('stays while its download is not safe, and counts once it is', () => {
    const { onRanOut, update } = setup([row({ danger: 'warning' })]);
    advance(10000);
    expect(onRanOut).not.toHaveBeenCalled();
    update([row({ danger: 'normal' })]);
    advance(2999);
    expect(onRanOut).not.toHaveBeenCalled();
    advance(1);
    expect(onRanOut).toHaveBeenCalledExactlyOnceWith(3);
  });

  it('each toast leaves by its own count', () => {
    const { onRanOut, update } = setup([row({ id: 4, name: 'a.bin' })]);
    advance(1000);
    update([row({ id: 4, name: 'a.bin' }), row({ id: 5, name: 'b.bin' })]);
    advance(2000);
    expect(onRanOut.mock.calls).toEqual([[4]]);
    expect(toastOf('a.bin')).toBeNull();
    expect(toastOf('b.bin')).not.toBeNull();
    advance(1000);
    expect(onRanOut.mock.calls).toEqual([[4], [5]]);
  });

  // Mac's stack sits on the corner (OverlayToastContainer.swift:146-158): a
  // toast that left takes no room until the client sends the new rows.
  it('keeps the stack on the corner when a toast left', () => {
    const { container, update } = setup([row({ id: 4, name: 'a.bin' })]);
    advance(1000);
    update([row({ id: 4, name: 'a.bin' }), row({ id: 5, name: 'b.bin' })]);
    const stack = container.querySelector<HTMLElement>('.toast-stack')!;
    // Two toasts of 64, 8 apart: the rectangle the client gave.
    expect(stack.style.height).toBe('136px');
    advance(2000);
    expect(toastOf('a.bin')).toBeNull();
    expect(stack.style.height).toBe('136px');
  });

  // The page removed it at once; the client's next rows, which may still
  // have it until it hears the answer, do not bring it back.
  it('a toast that left does not come back with rows sent before the answer', () => {
    const { onRanOut, update } = setup([row()]);
    advance(3000);
    update([row({ received: 3000000 })]);
    expect(toastOf('report.pdf')).toBeNull();
    advance(3000);
    expect(onRanOut).toHaveBeenCalledTimes(1);
  });
});

// The buttons by state (Mac LivingDownloadsListView.swift:
// 486-545), the double click (:383-390), the safety buttons (:456-484).
describe('Toasts: the buttons of each state', () => {
  const names = () => screen.queryAllByRole('button').map((b) => b.getAttribute('aria-label'));
  const press = (name: string) => {
    fireEvent.click(screen.getByRole('button', { name }));
  };

  it('a running download has the round control, which cancels', () => {
    const { onAction, onDismiss } = setup([row()]);
    expect(names()).toEqual(['Cancel']);
    expect(screen.getByRole('progressbar')).toBeTruthy();
    press('Cancel');
    expect(onAction).toHaveBeenCalledExactlyOnceWith(3, 'cancel');
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('a finished one has Copy Link, Show in Folder and Dismiss', () => {
    const { onAction, onDismiss } = setup([row({ state: 'complete', percent: 100 })]);
    expect(names()).toEqual(['Copy Link', 'Show in Folder', 'Dismiss']);
    press('Show in Folder');
    expect(onAction).toHaveBeenCalledExactlyOnceWith(3, 'show');
    press('Dismiss');
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith(3);
    expect(onAction).toHaveBeenCalledOnce();
  });

  it('Copy Link puts the source address on the clipboard and asks the client nothing', () => {
    const writeText = vi.fn<(text: string) => Promise<void>>().mockResolvedValue(undefined);
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    const { onAction, onDismiss } = setup([row({ state: 'complete' })]);
    press('Copy Link');
    expect(writeText).toHaveBeenCalledExactlyOnceWith('http://127.0.0.1:8000/slow/report.pdf');
    expect(onAction).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
    expect(screen.getByRole('button', { name: 'Copy Link' }).dataset['copied']).toBe('true');
    // The tick lasts as long as the popup's (COPIED_MS).
    advance(COPIED_MS - 1);
    expect(screen.getByRole('button', { name: 'Copy Link' }).dataset['copied']).toBe('true');
    advance(1);
    expect(screen.getByRole('button', { name: 'Copy Link' }).dataset['copied']).toBeUndefined();
  });

  it('a finished one whose file is gone cannot show it', () => {
    // Its own buttons come from the row's state, not from the popup's list.
    setup([row({ state: 'complete', exists: false })]);
    expect(screen.getByRole<HTMLButtonElement>('button', { name: 'Show in Folder' }).disabled).toBe(
      true,
    );
  });

  it('a double click on a finished, safe one opens the file', () => {
    const { onAction } = setup([row({ state: 'complete', can_open: true })]);
    fireEvent.doubleClick(toastOf('report.pdf')!);
    expect(onAction).toHaveBeenCalledExactlyOnceWith(3, 'open');
  });

  it('a double click on one that cannot be opened does nothing', () => {
    const { onAction } = setup([row({ state: 'complete', can_open: false })]);
    fireEvent.doubleClick(toastOf('report.pdf')!);
    expect(onAction).not.toHaveBeenCalled();
  });

  it('a double click on a button is not an open', () => {
    const { onAction } = setup([row({ state: 'complete', can_open: true })]);
    fireEvent.doubleClick(screen.getByRole('button', { name: 'Dismiss' }));
    expect(onAction).not.toHaveBeenCalled();
  });

  it('an interrupted one has Retry when it can resume, and Dismiss', () => {
    const { onAction } = setup([row({ state: 'interrupted', can_resume: true, buttons: [] })]);
    expect(names()).toEqual(['Retry', 'Dismiss']);
    press('Retry');
    expect(onAction).toHaveBeenCalledExactlyOnceWith(3, 'retry');
  });

  it('an interrupted one that cannot resume has only Dismiss', () => {
    setup([row({ state: 'interrupted' })]);
    expect(names()).toEqual(['Dismiss']);
  });

  // Retry follows the row's can_resume, not the popup's button list.
  it('does not read the popup buttons to decide on Retry', () => {
    setup([
      row({ state: 'interrupted', can_resume: false, buttons: [{ id: 'retry', enabled: true }] }),
    ]);
    expect(names()).toEqual(['Dismiss']);
  });

  it('a cancelled one has only Dismiss, even if the client could resume it', () => {
    setup([row({ state: 'cancelled', can_resume: true })]);
    expect(names()).toEqual(['Dismiss']);
  });

  // :456-484, DownloadItemRow.swift:276-300.
  it('a warning has Keep and Discard, and no count', () => {
    const { onAction, onRanOut } = setup([row({ danger: 'warning' })]);
    expect(names()).toEqual(['Keep', 'Discard']);
    press('Keep');
    press('Discard');
    expect(onAction.mock.calls).toEqual([
      [3, 'keep'],
      [3, 'discard'],
    ]);
    advance(10000);
    expect(onRanOut).not.toHaveBeenCalled();
  });

  it('a blocked download, and one blocked by policy, can only be discarded', () => {
    const { update } = setup([row({ danger: 'blocked' })]);
    expect(names()).toEqual(['Discard']);
    update([row({ danger: 'policyBlocked' })]);
    expect(names()).toEqual(['Discard']);
  });

  it('a scan can be cancelled', () => {
    const { onAction } = setup([row({ danger: 'scanning' })]);
    expect(names()).toEqual(['Cancel']);
    press('Cancel');
    expect(onAction).toHaveBeenCalledExactlyOnceWith(3, 'cancel');
  });

  it('the buttons follow the row when its state changes', () => {
    const { update } = setup([row()]);
    update([row({ danger: 'warning' })]);
    expect(names()).toEqual(['Keep', 'Discard']);
    update([row({ state: 'complete' })]);
    expect(names()).toEqual(['Copy Link', 'Show in Folder', 'Dismiss']);
  });

  // The hover pause of 02 holds while the pointer is on a button.
  it('the count does not run while the pointer is on a button', () => {
    const { onRanOut } = setup([row({ state: 'complete' })]);
    advance(2000);
    fireEvent.mouseEnter(screen.getByRole('button', { name: 'Dismiss' }));
    advance(10000);
    expect(onRanOut).not.toHaveBeenCalled();
  });
});
