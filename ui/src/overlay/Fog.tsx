// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { CSSProperties, DragEvent } from 'react';
import type { OpenFogMessage } from '../bridge';
import { findTheme } from '../app/themes';
import { AgentCursorLayer } from './AgentCursor';
import type { CursorState, PlayedEffect } from './AgentCursor';
import { fogConicGradient } from './fog-colors';
import './fog.css';

interface FogProps {
  readonly fog: OpenFogMessage;
  /** This page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /**
   * A press on the fog while the input panel or a popup is open above it: the item closes, as
   * a press outside its box does (the overlay covers the page here, so the press reaches
   * nothing else). Absent when no such item is open.
   */
  readonly onOutsidePress?: () => void;
  /** The agent's cursor and its input effects, drawn in the fog's box. */
  readonly cursor?: CursorState | null;
  readonly effects?: readonly PlayedEffect[];
  readonly onEffectDone?: (key: number) => void;
}

/** Nothing is dropped on the agent's page: the drop is refused here. */
function refuseDrop(event: DragEvent) {
  event.preventDefault();
  event.dataTransfer.dropEffect = 'none';
}

/**
 * The agent fog (Mac EdgeFogOverlayView.swift): over the content area of an agent
 * Space while the agent controls it, a wash of the Space's theme colour at 0.2 (:19-22) and a lit
 * ring 2 wide flush inside its edge whose light sweeps round in 3.0 s and breathes in 3.4 s, with
 * a 1 px edge line (:24-45, :200-279). Under it a catcher takes every press, wheel (it scrolls
 * nothing here), drag and drop
 * on this page's window (the client gives the overlay the content area, rule 30), so none of the
 * user's input reaches the page. The theme colour is the light or dark one of the Space's theme
 * (Mac WebContentViewController.swift:1064-1078). Transparent (the Developer switch;
 * Mac :133-141) it draws no wash and no edge light; the catcher and the agent's cursor stay.
 */
export function Fog({
  fog,
  origin,
  onOutsidePress,
  cursor = null,
  effects = [],
  onEffectDone,
}: FogProps) {
  const color = findTheme(fog.theme).themeColor;
  const style = {
    left: fog.x - origin.x,
    top: fog.y - origin.y,
    width: fog.width,
    height: fog.height,
    '--fog-light': color.light,
    '--fog-dark': color.dark,
    '--fog-conic-light': fogConicGradient(color.light),
    '--fog-conic-dark': fogConicGradient(color.dark),
    '--fog-side': `${String(Math.ceil(Math.hypot(fog.width, fog.height)))}px`,
  } as CSSProperties;
  return (
    <>
      <div
        className="fog-catcher"
        role="presentation"
        data-testid="fog-catcher"
        onPointerDown={(event) => {
          event.preventDefault();
          onOutsidePress?.();
        }}
        onDragEnter={refuseDrop}
        onDragOver={refuseDrop}
        onDrop={refuseDrop}
      />
      <div
        className={fog.transparent ? 'agent-fog transparent' : 'agent-fog'}
        data-testid="agent-fog"
        style={style}
      >
        <div className="agent-fog-line" />
        <div className="agent-fog-ring" />
        <AgentCursorLayer
          theme={color}
          cursor={cursor}
          effects={effects}
          onEffectDone={onEffectDone}
          area={{ width: fog.width, height: fog.height }}
        />
      </div>
    </>
  );
}
