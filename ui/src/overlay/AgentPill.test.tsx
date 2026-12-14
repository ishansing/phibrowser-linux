// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent pill (Mac AgentSpaceOverlayView.swift, adb9b209):
// what it says, its buttons, the fold, and the box it reports.

import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenAgentPillMessage } from '../bridge';
import { AgentPill } from './AgentPill';

// U+2026 and U+26A0 U+FE0E, as the client sends them.
const ELLIPSIS = String.fromCodePoint(0x2026);
const WARNING = String.fromCodePoint(0x26a0, 0xfe0e);

const PILL: OpenAgentPillMessage = {
  type: 'open_agent_pill',
  id: 32,
  x: 260,
  y: 0,
  width: 1020,
  height: 800,
  name: 'Claude Code',
  mark: 'agent-claude',
  caption: `Agent is working${ELLIPSIS}`,
  error: false,
  user: false,
  minimised: false,
};

function pill(more: Partial<OpenAgentPillMessage> = {}, onButton = vi.fn(), onBox = vi.fn()) {
  return render(
    <AgentPill
      pill={{ ...PILL, ...more }}
      origin={{ x: 0, y: 0 }}
      onButton={onButton}
      onBox={onBox}
    />,
  );
}

function buttons(): string[] {
  return screen
    .getAllByRole('button')
    .filter((b) => !b.classList.contains('agent-pill-fold'))
    .map((b) => b.textContent);
}

describe('AgentPill', () => {
  // Mac ( AgentSpaceOverlayView.swift:572-582).
  it("draws the agent's brand image for its mark, the terminal mark otherwise", () => {
    const mark = () => screen.getByTestId('agent-pill-mark');
    const first = pill();
    expect(mark().querySelector('[data-agent-image="agent-claude"]')).not.toBeNull();
    expect(mark().querySelector('svg')).toBeNull();
    first.unmount();
    pill({ mark: 'terminal' });
    expect(mark().querySelector('[data-agent-image]')).toBeNull();
    expect(mark().querySelector('svg')).not.toBeNull();
  });

  it("shows the agent's name, mark and caption, and Take control while the agent holds control (PILL :569-619)", () => {
    pill();
    expect(screen.getByText('Claude Code')).toBeTruthy();
    expect(screen.getByTestId('agent-pill-mark').dataset['mark']).toBe('agent-claude');
    expect(screen.getByText(`Agent is working${ELLIPSIS}`)).toBeTruthy();
    expect(buttons()).toEqual(['Take control']);
  });

  it('shows Hand back and Finish while the user holds control (PILL :604-609)', () => {
    pill({ user: true, caption: 'Agent paused', mark: 'terminal' });
    expect(buttons()).toEqual(['Hand back', 'Finish']);
    expect(screen.getByTestId('agent-pill-mark').dataset['mark']).toBe('terminal');
  });

  it('says a failure in red (PILL :590-591)', () => {
    pill({ caption: `${WARNING} no network`, error: true });
    expect(screen.getByText(`${WARNING} no network`).classList.contains('agent-pill-error')).toBe(
      true,
    );
  });

  it('names its buttons to the client (PILL :854-863)', () => {
    const onButton = vi.fn();
    const { rerender } = pill({}, onButton);
    fireEvent.click(screen.getByText('Take control'));
    rerender(
      <AgentPill
        pill={{ ...PILL, user: true }}
        origin={{ x: 0, y: 0 }}
        onButton={onButton}
        onBox={vi.fn()}
      />,
    );
    fireEvent.click(screen.getByText('Hand back'));
    fireEvent.click(screen.getByText('Finish'));
    expect(onButton.mock.calls).toEqual([['take_control'], ['hand_back'], ['finish']]);
  });

  it('keeps the caption whole in its tooltip', () => {
    pill({ caption: 'Reading a long page' });
    expect(screen.getByText('Reading a long page').title).toBe('Reading a long page');
  });

  it('folds to its buttons in the corner and back, the caption in its tooltip (PILL :383-401, :470-480)', () => {
    pill({ caption: 'Reading' });
    const fold = screen.getByRole('button', { name: 'Minimise' });
    expect(fold.title).toBe('Minimise');
    const root = screen.getByTestId('agent-pill');
    expect(root.classList.contains('collapsed')).toBe(false);
    expect(root.title).toBe('');
    fireEvent.click(fold);
    expect(root.classList.contains('collapsed')).toBe(true);
    expect(root.title).toBe('Reading');
    expect(buttons()).toEqual(['Take control']);
    const expand = screen.getByRole('button', { name: 'Expand' });
    expect(expand.title).toBe('Expand');
    fireEvent.click(expand);
    expect(root.classList.contains('collapsed')).toBe(false);
  });

  it('keeps the fold across a change of who holds control (PILL :44-51)', () => {
    const { rerender } = pill();
    fireEvent.click(screen.getByRole('button', { name: 'Minimise' }));
    rerender(
      <AgentPill
        pill={{ ...PILL, user: true }}
        origin={{ x: 0, y: 0 }}
        onButton={vi.fn()}
        onBox={vi.fn()}
      />,
    );
    expect(screen.getByTestId('agent-pill').classList.contains('collapsed')).toBe(true);
  });

  // Mac ( AgentSpaceOverlayView.swift:44-51, :72-84): the
  // Developer switch sets the fold a pill starts with and folds or unfolds a
  // shown pill when it flips; between flips the user's own fold stays.
  it('starts folded while the Developer switch is on, and Take control still works', () => {
    const onButton = vi.fn();
    pill({ minimised: true }, onButton);
    expect(screen.getByTestId('agent-pill').classList.contains('collapsed')).toBe(true);
    fireEvent.click(screen.getByRole('button', { name: 'Take control' }));
    expect(onButton).toHaveBeenCalledWith('take_control');
  });

  it('folds and unfolds a shown pill when the switch flips, and keeps the user fold between', () => {
    const view = (more: Partial<OpenAgentPillMessage>) => (
      <AgentPill
        pill={{ ...PILL, ...more }}
        origin={{ x: 0, y: 0 }}
        onButton={vi.fn()}
        onBox={vi.fn()}
      />
    );
    const { rerender } = render(view({}));
    const root = () => screen.getByTestId('agent-pill');
    rerender(view({ minimised: true }));
    expect(root().classList.contains('collapsed')).toBe(true);
    // The user unfolds it; an update that leaves the switch alone keeps that.
    fireEvent.click(screen.getByRole('button', { name: 'Expand' }));
    rerender(view({ minimised: true, user: true, caption: 'Agent paused' }));
    expect(root().classList.contains('collapsed')).toBe(false);
    rerender(view({ minimised: false, user: true, caption: 'Agent paused' }));
    expect(root().classList.contains('collapsed')).toBe(false);
    // Folded by the user with the switch off, then the switch on and off.
    fireEvent.click(screen.getByRole('button', { name: 'Minimise' }));
    rerender(view({ minimised: false, caption: 'Reading' }));
    expect(root().classList.contains('collapsed')).toBe(true);
    rerender(view({ minimised: true }));
    expect(root().classList.contains('collapsed')).toBe(true);
    rerender(view({ minimised: false }));
    expect(root().classList.contains('collapsed')).toBe(false);
  });

  it('sits in the content area, placed from the page origin', () => {
    render(<AgentPill pill={PILL} origin={{ x: 12, y: 0 }} onButton={vi.fn()} onBox={vi.fn()} />);
    const area = screen.getByTestId('agent-pill-area');
    expect(area.style.left).toBe('248px');
    expect(area.style.width).toBe('1020px');
    expect(area.style.height).toBe('800px');
  });

  it('reports its box in the client area', () => {
    const onBox = vi.fn();
    const spy = vi
      .spyOn(HTMLElement.prototype, 'getBoundingClientRect')
      .mockReturnValue({ left: 400.4, top: 736, width: 280.2, height: 40 } as DOMRect);
    render(<AgentPill pill={PILL} origin={{ x: 250, y: 0 }} onButton={vi.fn()} onBox={onBox} />);
    expect(onBox).toHaveBeenLastCalledWith({ x: 650, y: 736, width: 281, height: 40 });
    spy.mockRestore();
  });

  it('reports nothing before it is laid out', () => {
    const onBox = vi.fn();
    pill({}, vi.fn(), onBox);
    expect(onBox).not.toHaveBeenCalled();
  });
});
