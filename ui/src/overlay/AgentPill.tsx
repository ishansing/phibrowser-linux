// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef, useState } from 'react';
import type { OpenAgentPillMessage } from '../bridge';
import { AgentMark } from '../shared/AgentMark';
import { TerminalMark } from '../shared/TerminalMark';
import { t } from './i18n';
import './agent-pill.css';

/** A box in the client area, in whole DIPs. */
export interface PillBox {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

interface AgentPillProps {
  readonly pill: OpenAgentPillMessage;
  /** This page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** A press of a button: 'take_control', 'hand_back' or 'finish'. */
  readonly onButton: (button: 'take_control' | 'hand_back' | 'finish') => void;
  /** Where the pill is now, whenever that changes (the client shows the overlay there). */
  readonly onBox: (box: PillBox) => void;
}

/**
 * The pill of an agent Space (Mac AgentSpaceOverlayView.swift, PILL below): the
 * agent's mark and name, a divider and the caption, then the ownership buttons (Take control
 * while the agent holds control; Hand back and Finish while the user does, :600-612) and the
 * fold. Expanded it sits at the bottom centre of the content area, 24 above its bottom, 40 high,
 * at least 16 from either side and at most 720 wide, the caption giving way first (:303-334);
 * folded it keeps only the buttons and the fold and parks in the bottom-right corner, 24 in, the
 * caption on its tooltip (:383-401, :470-480). The fold is the user's choice and outlives every
 * update (:44-51), but for the Developer switch (`minimised`; :44-51, :72-84):
 * a pill starts folded while it is on, and its change folds or unfolds the pill. It reports its
 * box so that, without the fog, the overlay is the pill alone.
 */
export function AgentPill({ pill, origin, onButton, onBox }: AgentPillProps) {
  const [collapsed, setCollapsed] = useState(pill.minimised);
  // The switch as this pill last saw it: only a change of it moves the fold.
  const [minimised, setMinimised] = useState(pill.minimised);
  if (pill.minimised !== minimised) {
    setMinimised(pill.minimised);
    setCollapsed(pill.minimised);
  }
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

  const fold = collapsed
    ? t('agent.controlPill.expandButton')
    : t('agent.controlPill.minimiseButton');
  return (
    <div
      className="agent-pill-area"
      data-testid="agent-pill-area"
      style={{
        left: pill.x - origin.x,
        top: pill.y - origin.y,
        width: pill.width,
        height: pill.height,
      }}
    >
      <div
        ref={ref}
        className={collapsed ? 'agent-pill collapsed' : 'agent-pill'}
        data-testid="agent-pill"
        title={collapsed ? pill.caption : ''}
      >
        <div className="agent-pill-detail" aria-hidden={collapsed}>
          <span className="agent-pill-mark" data-testid="agent-pill-mark" data-mark={pill.mark}>
            {pill.mark === 'terminal' ? <TerminalMark /> : <AgentMark image={pill.mark} />}
          </span>
          <span className="agent-pill-name" title={pill.name}>
            {pill.name}
          </span>
          <span className="agent-pill-divider" />
          <span
            className={pill.error ? 'agent-pill-caption agent-pill-error' : 'agent-pill-caption'}
            title={pill.caption}
          >
            {pill.caption}
          </span>
        </div>
        {pill.user ? (
          <>
            <button
              type="button"
              className="agent-pill-button primary"
              onClick={() => {
                onButton('hand_back');
              }}
            >
              {t('linux.agent.controlPill.handBackButton')}
            </button>
            <button
              type="button"
              className="agent-pill-button"
              onClick={() => {
                onButton('finish');
              }}
            >
              {t('linux.agent.controlPill.finishButton')}
            </button>
          </>
        ) : (
          <button
            type="button"
            className="agent-pill-button primary"
            onClick={() => {
              onButton('take_control');
            }}
          >
            {t('linux.agent.controlPill.takeControlButton')}
          </button>
        )}
        <button
          type="button"
          className="agent-pill-fold"
          title={fold}
          aria-label={fold}
          onClick={() => {
            setCollapsed((c) => !c);
          }}
        >
          <svg viewBox="0 0 16 16" aria-hidden="true">
            <path d={collapsed ? 'M10 3.5 5.5 8l4.5 4.5' : 'M6 3.5 10.5 8 6 12.5'} />
          </svg>
        </button>
      </div>
    </div>
  );
}
