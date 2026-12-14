// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useState } from 'react';

/** The size the onboarding pages are laid out at (Mac's window, 640x800). */
export const DESIGN_WIDTH = 640;
export const DESIGN_HEIGHT = 800;

export interface StageLayout {
  /** The whole page is drawn at this scale, never above 1. */
  readonly scale: number;
  /** Where the scaled page's top left corner is in the viewport (CSS px). */
  readonly x: number;
  readonly y: number;
}

/**
 * Mac's fit rule (OnboardingWindowController.swift:158-164, :403-411):
 * s = min(1, width / 640, height / 800); no margin, no smallest scale. The
 * scaled page is centred: the window can be wider or taller than the page
 * (the framework only shortens the window's height), and the background fills
 * the rest.
 */
export function stageLayout(width: number, height: number): StageLayout {
  const scale = Math.max(Number.EPSILON, Math.min(1, width / DESIGN_WIDTH, height / DESIGN_HEIGHT));
  return {
    scale,
    x: (width - DESIGN_WIDTH * scale) / 2,
    y: (height - DESIGN_HEIGHT * scale) / 2,
  };
}

function read(): StageLayout {
  return stageLayout(window.innerWidth, window.innerHeight);
}

/** The layout for the window's viewport, kept up to date as it changes. */
export function useStageLayout(): StageLayout {
  const [layout, setLayout] = useState(read);
  useEffect(() => {
    const update = () => {
      setLayout((now) => {
        const next = read();
        return next.scale === now.scale && next.x === now.x && next.y === now.y ? now : next;
      });
    };
    update();
    window.addEventListener('resize', update);
    return () => {
      window.removeEventListener('resize', update);
    };
  }, []);
  return layout;
}
