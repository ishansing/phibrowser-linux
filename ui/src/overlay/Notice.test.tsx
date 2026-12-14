// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import type { OpenNoticeMessage } from '../bridge';
import { Notice } from './Notice';

afterEach(() => {
  vi.useRealTimers();
});

function setup(timeoutMs: number, text = 'Saved', action?: string) {
  const notice: OpenNoticeMessage = {
    type: 'open_notice',
    id: 3,
    text,
    timeoutMs,
    x: 0,
    y: 0,
    ...(action === undefined ? {} : { action }),
  };
  const onClose = vi.fn<(reason: 'timeout' | 'button' | 'action') => void>();
  const view = render(<Notice notice={notice} onClose={onClose} />);
  return { ...view, onClose };
}

describe('Notice', () => {
  it('is a status message with its text and a dismiss button', () => {
    setup(0);
    const status = screen.getByRole('status');
    expect(status.textContent).toContain('Saved');
    expect(screen.getByRole('button', { name: 'Dismiss' })).toBeDefined();
  });

  // Mac OverlayToastCenter.swift:316-329, OverlayToastView.swift:60-63.
  it('draws a button for its action, and a press reports the action', () => {
    const { onClose } = setup(3000, '2 tabs auto archived.', 'View Archive');
    fireEvent.click(screen.getByRole('button', { name: 'View Archive' }));
    expect(onClose).toHaveBeenCalledExactlyOnceWith('action');
  });

  it('has only the dismiss button without an action', () => {
    setup(0);
    expect(screen.getAllByRole('button')).toHaveLength(1);
  });

  it('still reports its dismiss button when it has an action', () => {
    const { onClose } = setup(0, 'Saved', 'View Archive');
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(onClose).toHaveBeenCalledExactlyOnceWith('button');
  });

  it('takes no focus when it appears', () => {
    setup(0);
    expect(document.activeElement).toBe(document.body);
  });

  it('reports the dismiss button', () => {
    const { onClose } = setup(0);
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(onClose).toHaveBeenCalledExactlyOnceWith('button');
  });

  it('stays until dismissed when it has no timeout', () => {
    vi.useFakeTimers();
    const { onClose } = setup(0);
    act(() => {
      vi.advanceTimersByTime(10 * 60 * 1000);
    });
    expect(onClose).not.toHaveBeenCalled();
  });

  it('closes itself when its time is up, once', () => {
    vi.useFakeTimers();
    const { onClose } = setup(4000);
    act(() => {
      vi.advanceTimersByTime(3999);
    });
    expect(onClose).not.toHaveBeenCalled();
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(onClose).toHaveBeenCalledExactlyOnceWith('timeout');
    act(() => {
      vi.advanceTimersByTime(10000);
    });
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it('does not report a timeout after it is gone', () => {
    vi.useFakeTimers();
    const { onClose, unmount } = setup(4000);
    unmount();
    act(() => {
      vi.advanceTimersByTime(10000);
    });
    expect(onClose).not.toHaveBeenCalled();
  });
});
