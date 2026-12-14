// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent fog (Mac EdgeFogOverlayView.swift): where it sits,
// its colour, and what a press, the wheel and a drop on it do.

import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenFogMessage } from '../bridge';
import { Fog } from './Fog';

const FOG: OpenFogMessage = {
  type: 'open_fog',
  id: 31,
  x: 260,
  y: 0,
  width: 1020,
  height: 800,
  theme: 'mint',
  transparent: false,
};

describe('Fog', () => {
  it('covers the content area, placed from the page origin', () => {
    render(<Fog fog={FOG} origin={{ x: 12, y: 0 }} />);
    const fog = screen.getByTestId('agent-fog');
    expect(fog.style.left).toBe('248px');
    expect(fog.style.top).toBe('0px');
    expect(fog.style.width).toBe('1020px');
    expect(fog.style.height).toBe('800px');
  });

  it("carries the Space theme's colour, light and dark (Mint)", () => {
    render(<Fog fog={FOG} origin={{ x: 260, y: 0 }} />);
    const fog = screen.getByTestId('agent-fog');
    expect(fog.style.getPropertyValue('--fog-light')).toBe('#73BD4B');
    expect(fog.style.getPropertyValue('--fog-dark')).toBe('#48802A');
    expect(fog.style.getPropertyValue('--fog-conic-light')).toMatch(/^conic-gradient\(/);
  });

  it('uses the default theme for a Space without one', () => {
    render(<Fog fog={{ ...FOG, theme: '' }} origin={{ x: 260, y: 0 }} />);
    expect(screen.getByTestId('agent-fog').style.getPropertyValue('--fog-light')).toBe('#3AA4D5');
  });

  it('turns a press on it into the open item closing, and only then', () => {
    const onOutsidePress = vi.fn();
    const { rerender } = render(<Fog fog={FOG} origin={{ x: 260, y: 0 }} />);
    fireEvent.pointerDown(screen.getByTestId('fog-catcher'));
    rerender(<Fog fog={FOG} origin={{ x: 260, y: 0 }} onOutsidePress={onOutsidePress} />);
    fireEvent.pointerDown(screen.getByTestId('fog-catcher'));
    expect(onOutsidePress).toHaveBeenCalledTimes(1);
  });

  // Mac ( EdgeFogOverlayView.swift:133-141): told so, the fog
  // draws no wash and no edge light, and keeps its catcher, its box and the
  // agent's cursor layer.
  it('draws nothing when transparent, and keeps taking the input', () => {
    const onOutsidePress = vi.fn();
    const { rerender } = render(<Fog fog={FOG} origin={{ x: 260, y: 0 }} />);
    expect(screen.getByTestId('agent-fog').classList.contains('transparent')).toBe(false);
    rerender(
      <Fog
        fog={{ ...FOG, transparent: true }}
        origin={{ x: 260, y: 0 }}
        onOutsidePress={onOutsidePress}
      />,
    );
    const fog = screen.getByTestId('agent-fog');
    expect(fog.classList.contains('transparent')).toBe(true);
    expect(fog.style.width).toBe('1020px');
    const catcher = screen.getByTestId('fog-catcher');
    expect(catcher.classList.contains('transparent')).toBe(false);
    fireEvent.pointerDown(catcher);
    expect(onOutsidePress).toHaveBeenCalledTimes(1);
    expect(fireEvent.drop(catcher, { dataTransfer: { dropEffect: 'copy' } })).toBe(false);
  });

  it('refuses a drop', () => {
    render(<Fog fog={FOG} origin={{ x: 260, y: 0 }} />);
    const catcher = screen.getByTestId('fog-catcher');
    expect(fireEvent.dragOver(catcher, { dataTransfer: { dropEffect: 'copy' } })).toBe(false);
    expect(fireEvent.drop(catcher, { dataTransfer: { dropEffect: 'copy' } })).toBe(false);
  });
});
