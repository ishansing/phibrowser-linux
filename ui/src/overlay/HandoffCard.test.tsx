// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The handoff card (Mac HandoffPromptView, AgentSpaceManager.swift:1593-1634, adb9b209):
// its texts, its two buttons, the message as plain text, and the box it reports.

import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenHandoffCardMessage } from '../bridge';
import { HandoffCard } from './HandoffCard';
import raw from './handoff-card.css?raw';

const CARD: OpenHandoffCardMessage = {
  type: 'open_handoff_card',
  id: 33,
  x: 260,
  y: 0,
  width: 1020,
  height: 800,
  body: 'Sign in to the shop, then press Switch.',
};

function card(more: Partial<OpenHandoffCardMessage> = {}, onButton = vi.fn(), onBox = vi.fn()) {
  return render(
    <HandoffCard
      card={{ ...CARD, ...more }}
      origin={{ x: 0, y: 0 }}
      onButton={onButton}
      onBox={onBox}
    />,
  );
}

describe('HandoffCard', () => {
  it('says "The agent needs you", the message, and the two buttons (ASM :1012-1081)', () => {
    card();
    expect(screen.getByText('The agent needs you')).toBeTruthy();
    expect(screen.getByText(CARD.body)).toBeTruthy();
    expect(screen.getAllByRole('button').map((b) => b.textContent)).toEqual([
      'Switch to Agent Space',
      'Later',
    ]);
  });

  it('answers a press of each button by its name', () => {
    const onButton = vi.fn();
    card({}, onButton);
    fireEvent.click(screen.getByText('Later'));
    fireEvent.click(screen.getByText('Switch to Agent Space'));
    expect(onButton.mock.calls).toEqual([['later'], ['switch']]);
  });

  it('shows the message as text whatever it holds', () => {
    const body = '<img src=x onerror=alert(1)> <b>bold</b>';
    const { container } = card({ body });
    expect(screen.getByText(body)).toBeTruthy();
    expect(container.querySelector('img')).toBeNull();
    expect(container.querySelector('b')).toBeNull();
  });

  it('keeps the line breaks of the message', () => {
    card({ body: 'one\ntwo' });
    const body = screen.getByTestId('handoff-card-body');
    expect(body.textContent).toBe('one\ntwo');
  });

  it('takes no keyboard: its buttons are not in the tab order and nothing is focused', () => {
    card();
    for (const button of screen.getAllByRole('button')) {
      expect(button.getAttribute('tabindex')).toBe('-1');
    }
    expect(document.activeElement).toBe(document.body);
  });

  it('keeps a press on a button from moving the focus', () => {
    card();
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true });
    screen.getByText('Later').dispatchEvent(down);
    expect(down.defaultPrevented).toBe(true);
  });

  it('reports its box in the client area, offset by the page origin', () => {
    const onBox = vi.fn();
    const rect = { left: 470, top: 211, width: 320, height: 218 };
    const spy = vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockReturnValue({
      ...rect,
      right: rect.left + rect.width,
      bottom: rect.top + rect.height,
      x: rect.left,
      y: rect.top,
      toJSON: () => ({}),
    });
    render(<HandoffCard card={CARD} origin={{ x: 10, y: 20 }} onButton={vi.fn()} onBox={onBox} />);
    spy.mockRestore();
    expect(onBox).toHaveBeenCalledWith({ x: 480, y: 231, width: 320, height: 218 });
  });
});

describe('handoff-card.css', () => {
  const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');
  function rule(selector: string): string {
    const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
    const match = new RegExp(`(?:^|[{}])\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
    if (!match) throw new Error(`no rule for ${selector}`);
    return match[1] ?? '';
  }

  it('is 320 wide with 20 of padding, 14 between its parts and a 14 radius (ASM :1593-1634)', () => {
    const box = rule('.handoff-card');
    expect(box).toContain('width: 320px');
    expect(box).toContain('padding: 20px');
    expect(box).toContain('gap: 14px');
    expect(box).toContain('border-radius: 14px');
  });

  it('has 14 semibold for the title and 12 for the body, both centred', () => {
    expect(rule('.handoff-card-title')).toContain('font-size: 14px');
    expect(rule('.handoff-card-title')).toContain('font-weight: 600');
    expect(rule('.handoff-card-body')).toContain('font-size: 12px');
    expect(rule('.handoff-card-body')).toContain('text-align: center');
  });

  it('stacks the buttons 8 apart, each the full width', () => {
    expect(rule('.handoff-card-buttons')).toContain('gap: 8px');
    expect(rule('.handoff-card-button')).toContain('width: 100%');
  });

  it('lets only the card take presses, and a long message scroll inside it', () => {
    expect(rule('.handoff-card-area')).toContain('pointer-events: none');
    expect(rule('.handoff-card')).toContain('pointer-events: auto');
    expect(rule('.handoff-card')).toContain('max-height: calc(100% - 32px)');
    expect(rule('.handoff-card-body')).toContain('overflow-y: auto');
    expect(rule('.handoff-card-body')).toContain('overflow-wrap: anywhere');
    // The message's own line breaks stay (the client keeps one per run).
    expect(rule('.handoff-card-body')).toContain('white-space: pre-wrap');
  });
});
