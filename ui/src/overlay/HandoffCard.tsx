// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef } from 'react';
import type { OpenHandoffCardMessage } from '../bridge';
import { t } from './i18n';
import './handoff-card.css';

/** A box in the client area, in whole DIPs. */
export interface CardBox {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

interface HandoffCardProps {
  readonly card: OpenHandoffCardMessage;
  /** This page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** A press of a button: 'switch' (Switch to Agent Space) or 'later'. */
  readonly onButton: (button: 'switch' | 'later') => void;
  /** Where the card is now, whenever that changes (the client shows the overlay there). */
  readonly onBox: (box: CardBox) => void;
}

/**
 * The card of an agent's handoff (Mac HandoffPromptView, AgentSpaceManager.swift:
 * 1593-1634): "The agent needs you", the agent's message as plain text, and the two buttons, one
 * above the other. It is centred in the content area and grows with its text. It takes no
 * keyboard (Mac's floating panel is non-activating, :1049-1052; Return and Esc are not bound,
 * a Linux choice): its buttons are out of the tab order and a press does not move the focus.
 */
export function HandoffCard({ card, origin, onButton, onBox }: HandoffCardProps) {
  const ref = useRef<HTMLDivElement>(null);
  const last = useRef('');

  useLayoutEffect(() => {
    const element = ref.current;
    if (!element) return;
    const report = () => {
      const rect = element.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) return;
      const x = Math.floor(rect.left + origin.x);
      const y = Math.floor(rect.top + origin.y);
      const box = {
        x,
        y,
        width: Math.ceil(rect.left + rect.width + origin.x) - x,
        height: Math.ceil(rect.top + rect.height + origin.y) - y,
      };
      const key = JSON.stringify(box);
      if (key === last.current) return;
      last.current = key;
      onBox(box);
    };
    report();
    if (typeof ResizeObserver === 'undefined') return;
    const observer = new ResizeObserver(report);
    observer.observe(element);
    return () => {
      observer.disconnect();
    };
  });

  const button = (name: 'switch' | 'later', label: string, primary: boolean) => (
    <button
      type="button"
      tabIndex={-1}
      className={primary ? 'handoff-card-button primary' : 'handoff-card-button'}
      onMouseDown={(event) => {
        // A press must not take the focus from where the user was typing.
        event.preventDefault();
      }}
      onClick={() => {
        onButton(name);
      }}
    >
      {label}
    </button>
  );

  return (
    <div
      className="handoff-card-area"
      data-testid="handoff-card-area"
      style={{
        left: card.x - origin.x,
        top: card.y - origin.y,
        width: card.width,
        height: card.height,
      }}
    >
      <div ref={ref} className="handoff-card" data-testid="handoff-card">
        <div className="handoff-card-title">{t('agent.handoffPrompt.title')}</div>
        <div className="handoff-card-body" data-testid="handoff-card-body">
          {card.body}
        </div>
        <div className="handoff-card-buttons">
          {button('switch', t('agent.handoffPrompt.switchToAgentSpaceButton'), true)}
          {button('later', t('agent.handoffPrompt.laterButton'), false)}
        </div>
      </div>
    </div>
  );
}
