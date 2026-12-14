// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef } from 'react';
import type { NoticeClosedMessage, OpenNoticeMessage } from '../bridge';
import { t } from './i18n';

interface NoticeProps {
  readonly notice: OpenNoticeMessage;
  readonly onClose: (reason: NoticeClosedMessage['reason']) => void;
}

/**
 * A notice (toast): text, a bordered button when it has an action (Mac
 * OverlayToastView.swift:60-63; a press ends the notice) and a dismiss
 * button, ending by itself after
 * `timeoutMs` when that is not 0. It never takes the keyboard (the overlay is
 * shown without it for a notice alone) and sits in a corner strip of its own
 * so that the rest of the window stays clickable. ARIA: role status.
 */
export function Notice({ notice, onClose }: NoticeProps) {
  // The latest handler, so that a new one does not restart the timer.
  const close = useRef(onClose);
  useEffect(() => {
    close.current = onClose;
  }, [onClose]);

  const { timeoutMs } = notice;
  useEffect(() => {
    if (timeoutMs === 0) return;
    const timer = setTimeout(() => {
      close.current('timeout');
    }, timeoutMs);
    return () => {
      clearTimeout(timer);
    };
  }, [timeoutMs]);

  return (
    <div className="notice" role="status">
      <span className="notice-text">{notice.text}</span>
      {notice.action === undefined ? null : (
        <button
          type="button"
          className="notice-action"
          onClick={() => {
            onClose('action');
          }}
        >
          {notice.action}
        </button>
      )}
      <button
        type="button"
        className="notice-dismiss"
        aria-label={t('linux.overlay.notice.dismissButton')}
        onClick={() => {
          onClose('button');
        }}
      >
        <span aria-hidden="true">&times;</span>
      </button>
    </div>
  );
}
