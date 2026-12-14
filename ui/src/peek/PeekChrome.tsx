// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useState } from 'react';
import type { CSSProperties, ReactNode } from 'react';
import { OpenAsSplitIcon, OpenAsTabIcon, PeekCloseIcon } from '../app/icons';
import type { Appearance } from '../app/island-colours';
import { useSystemAppearance } from '../app/system-appearance';
import { channels, findTheme, hoverThemeColor } from '../app/themes';
import type { PeekLayout, PeekPageMessage } from '../bridge/peek-protocol';
import { t } from './i18n';

// Mac PeekPanelController.swift:314-321.
const BUTTON_SIZE = 32;
const BUTTON_RADIUS = 8;
const BUTTON_SPACING = 6;
const TOP_INSET = 6;
// The card's corner radius (Mac :312).
const CARD_RADIUS = 12;
// The chip's own material, the same whatever the Space's theme (Mac
// ThemedColors.swift:49-50, a fixed light and dark pair).
const CHIP = { light: '#FFFFFF', dark: '#212121' } as const;
// The share of the theme colour in a hovered chip (Mac :271-274).
const HOVER_MIX = 0.14;

/** What a button of the strip asks for: a page message other than a press. */
export type PeekAction = Exclude<PeekPageMessage['type'], 'peek_outside' | 'peek_focus_card'>;

type PeekKey =
  | 'peek.panel.closeButtonTooltip'
  | 'peek.panel.expandButtonTooltip'
  | 'peek.panel.splitButtonTooltip';

// The buttons this page draws, top down (Mac :1062-1097). Reader View is not
// offered yet; a button not drawn leaves no gap (Mac restackControlButtons,
// :686-711).
interface Control {
  readonly action: PeekAction;
  readonly title: PeekKey;
  readonly icon: ReactNode;
}
const CONTROLS: readonly Control[] = [
  { action: 'peek_close', title: 'peek.panel.closeButtonTooltip', icon: <PeekCloseIcon /> },
  { action: 'peek_open_tab', title: 'peek.panel.expandButtonTooltip', icon: <OpenAsTabIcon /> },
  { action: 'peek_open_split', title: 'peek.panel.splitButtonTooltip', icon: <OpenAsSplitIcon /> },
];

/** `top` with `share` of `over` mixed in, as rgb(): NSColor blended(withFraction:of:). */
function mix(top: string, over: string, share: number): string {
  const a = channels(top);
  const b = channels(over);
  const parts = a.map((channel, index) =>
    Math.round(channel * (1 - share) + (b[index] ?? 0) * share),
  );
  return `rgb(${parts.join(', ')})`;
}

interface ButtonProps {
  readonly control: Control;
  readonly index: number;
  readonly layout: PeekLayout;
  readonly appearance: Appearance;
  readonly onAction: (action: PeekAction) => void;
}

function ControlButton({ control, index, layout, appearance, onAction }: ButtonProps) {
  const { action, title, icon } = control;
  const [hovered, setHovered] = useState(false);
  const theme = findTheme(layout.theme);
  const dark = appearance === 'dark';
  // Mac updateColors (:258-275).
  const accent = (hovered ? hoverThemeColor(theme) : theme.themeColor)[appearance];
  const chip = CHIP[appearance];
  const style: CSSProperties = {
    position: 'absolute',
    left: `${String(layout.strip.x + (layout.strip.width - BUTTON_SIZE) / 2)}px`,
    top: `${String(layout.strip.y + TOP_INSET + index * (BUTTON_SIZE + BUTTON_SPACING))}px`,
    width: `${String(BUTTON_SIZE)}px`,
    height: `${String(BUTTON_SIZE)}px`,
    borderRadius: `${String(BUTTON_RADIUS)}px`,
    color: dark ? '#FFFFFF' : accent,
    backgroundColor: hovered ? mix(chip, accent, HOVER_MIX) : chip,
    borderWidth: dark ? '1px' : '0px',
    borderStyle: dark ? 'solid' : 'none',
    borderColor: dark ? `rgba(255, 255, 255, ${hovered ? '0.28' : '0.2'})` : 'transparent',
    // The chip's own shadow (Mac PeekControlButton, :121-127).
    boxShadow: '0px 1px 4px rgba(0, 0, 0, 0.18)',
  };
  return (
    <button
      type="button"
      data-peek-control=""
      aria-label={t(title)}
      title={t(title)}
      style={style}
      // The chips are plain NSButtons (Mac :1125-1138), which AppKit does not
      // make the first responder on a click: the Peek's page keeps the keyboard.
      onMouseDown={(event) => {
        event.preventDefault();
      }}
      onMouseEnter={() => {
        setHovered(true);
      }}
      onMouseLeave={() => {
        setHovered(false);
      }}
      onClick={() => {
        onAction(action);
      }}
    >
      {icon}
    </button>
  );
}

interface Props {
  readonly layout: PeekLayout;
  readonly onAction: (action: PeekAction) => void;
}

/**
 * What the backdrop draws: the card's shadow under the card (Mac
 * PeekContainerView, PeekPanelController.swift:47-76) and the control strip
 * to its right (Mac buildControls, :1054-1123).
 */
export function PeekChrome({ layout, onAction }: Props) {
  const appearance = useSystemAppearance();
  const { card } = layout;
  // Mac updateShadow (:65-76): black at 0.44, 0.6 in dark, blur 8, 3 down.
  const shadow: CSSProperties = {
    position: 'absolute',
    left: `${String(card.x)}px`,
    top: `${String(card.y)}px`,
    width: `${String(card.width)}px`,
    height: `${String(card.height)}px`,
    borderRadius: `${String(CARD_RADIUS)}px`,
    boxShadow: `0px 3px 8px rgba(0, 0, 0, ${appearance === 'dark' ? '0.6' : '0.44'})`,
  };
  return (
    <>
      <div data-peek-shadow="" style={shadow} />
      {CONTROLS.map((control, index) => (
        <ControlButton
          key={control.action}
          control={control}
          index={index}
          layout={layout}
          appearance={appearance}
          onAction={onAction}
        />
      ))}
    </>
  );
}
