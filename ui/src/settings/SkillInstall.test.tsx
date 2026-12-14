// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Install the phi-browser skill" on the Developer pane.
// Expectation sources: Mac DeveloperSettingsView.swift:605-876
// (SkillInstallRowView: the row :691-743, the menu's items and tick
// :704-743, the overwrite question :850-864, the notices :746-768,
// :833-848, :866-876); Windows phi_settings_window.cc:4030-4041 (the row
// only while "Allow agents to control Phi (CDP)" is on, after it).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsState, SkillTarget } from './host';
import { SettingsApp } from './SettingsApp';

const TARGETS: readonly SkillTarget[] = [
  {
    id: 'claude',
    name: 'Claude Code',
    folder: '~/.claude/skills',
    installed: true,
    image: 'agent-claude',
  },
  {
    id: 'codex',
    name: 'Codex',
    folder: '~/.codex/skills',
    installed: false,
    image: 'agent-openai',
  },
];

function setup(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({
    account: 'guest',
    developerMode: true,
    agentAccess: true,
    skillTargets: TARGETS,
    ...state,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Developer' }));
  return host;
}

const addButton = () => screen.getByRole('button', { name: 'Add skill to\u2026' });
const items = () => screen.getAllByRole('menuitem');

afterEach(cleanup);

describe('the skill row', () => {
  it('is there while agents may control Phi, between the switch and the profiles', () => {
    setup();
    const title = screen.getByText('Install the phi-browser skill');
    expect(document.body.textContent).toContain(
      'Links the skill bundled in this app into an AI coding agent\u2019s skills folder so it can drive Phi over the DevTools Protocol. Requires Node 22+.',
    );
    // Mac: DeveloperSettingsView.swift:139.
    const toggle = screen.getByRole('switch', { name: 'Allow agents to control Phi (CDP)' });
    const profiles = screen.getByText('Profiles agents can use');
    expect(toggle.compareDocumentPosition(title) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(title.compareDocumentPosition(profiles) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(addButton().getAttribute('aria-haspopup')).toBe('menu');
  });

  it('is not there while agents may not', () => {
    const host = setup({ agentAccess: false });
    expect(screen.queryByText('Install the phi-browser skill')).toBeNull();
    act(() => {
      host.set({ agentAccess: true });
    });
    expect(screen.getByText('Install the phi-browser skill')).toBeTruthy();
  });
});

describe('the "Add skill to\u2026" menu', () => {
  it('lists All agents, a separator, then every target with its folder and its tick', () => {
    setup();
    expect(screen.queryByRole('menu')).toBeNull();
    fireEvent.click(addButton());
    const menu = screen.getByRole('menu');
    expect(items().map((item) => item.textContent)).toEqual([
      'All agents',
      'Claude Code  ~/.claude/skills  \u2713',
      'Codex  ~/.codex/skills',
    ]);
    expect(within(menu).getAllByRole('separator')).toHaveLength(1);
    expect(menu.children[1]?.getAttribute('role')).toBe('separator');
  });

  it('follows the client\u2019s ticks', () => {
    const host = setup();
    fireEvent.click(addButton());
    act(() => {
      host.set({ skillTargets: TARGETS.map((t) => ({ ...t, installed: t.id === 'codex' })) });
    });
    expect(items()[1]?.textContent).toBe('Claude Code  ~/.claude/skills');
    expect(items()[2]?.textContent).toBe('Codex  ~/.codex/skills  \u2713');
  });

  it('sends the picked target, or all, and closes', () => {
    const host = setup();
    fireEvent.click(addButton());
    fireEvent.click(items()[2]!);
    expect(screen.queryByRole('menu')).toBeNull();
    fireEvent.click(addButton());
    fireEvent.click(items()[0]!);
    // Picking a ticked one again reinstalls (Mac :713-716).
    fireEvent.click(addButton());
    fireEvent.click(items()[1]!);
    expect(host.calls).toEqual(['installSkill:codex', 'installSkill:all', 'installSkill:claude']);
  });

  it('works with the keyboard: arrows move, Enter picks', () => {
    const host = setup();
    fireEvent.click(addButton());
    expect(document.activeElement).toBe(items()[0]);
    fireEvent.keyDown(document.activeElement!, { key: 'ArrowDown' });
    expect(document.activeElement).toBe(items()[1]);
    fireEvent.keyDown(document.activeElement!, { key: 'ArrowDown' });
    fireEvent.keyDown(document.activeElement!, { key: 'ArrowDown' });
    expect(document.activeElement).toBe(items()[0]);
    fireEvent.keyDown(document.activeElement!, { key: 'ArrowUp' });
    expect(document.activeElement).toBe(items()[2]);
    fireEvent.keyDown(document.activeElement!, { key: 'Enter' });
    expect(host.calls).toEqual(['installSkill:codex']);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(document.activeElement).toBe(addButton());
  });

  it('closes on Escape, gives the focus back, and leaves the window open', () => {
    const host = setup();
    fireEvent.click(addButton());
    fireEvent.keyDown(document.activeElement!, { key: 'Escape' });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(document.activeElement).toBe(addButton());
    expect(host.calls).toEqual([]);
  });

  it('closes on a press outside it without picking', () => {
    const host = setup();
    fireEvent.click(addButton());
    fireEvent.mouseDown(screen.getByText('Profiles agents can use'));
    expect(screen.queryByRole('menu')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

describe('the overwrite question', () => {
  const QUESTION = '/home/u/.codex/skills/phi-browser';

  it('is shown while the client asks, with the path, Replace the default', () => {
    const host = setup();
    expect(screen.queryByRole('alertdialog')).toBeNull();
    act(() => {
      host.set({ skillQuestion: QUESTION });
    });
    const dialog = screen.getByRole('alertdialog', { name: 'Replace the existing skill?' });
    expect(dialog.textContent).toContain(
      `\u201c${QUESTION}\u201d already exists and isn\u2019t a link created by Phi Browser. Replace it with a link to this app\u2019s bundled skill?`,
    );
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Replace' }));
    act(() => {
      host.set({ skillQuestion: '' });
    });
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('sends Replace or Cancel', () => {
    const host = setup({ skillQuestion: QUESTION });
    fireEvent.click(screen.getByRole('button', { name: 'Replace' }));
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(host.calls).toEqual(['answerSkillQuestion:replace', 'answerSkillQuestion:cancel']);
  });

  it('answers Cancel to Escape and keeps the window', () => {
    const host = setup({ skillQuestion: QUESTION });
    fireEvent.keyDown(document.activeElement!, { key: 'Escape' });
    expect(host.calls).toEqual(['answerSkillQuestion:cancel']);
  });
});

describe('the notice', () => {
  it('says one installed agent\u2019s name in Mac\u2019s sentence, until OK', () => {
    const host = setup();
    act(() => {
      host.set({ skillNotice: { kind: 'installed', names: ['Claude Code'] } });
    });
    act(() => {
      host.set({ skillNotice: null });
    });
    const dialog = screen.getByRole('alertdialog', { name: 'Skill installed' });
    expect(dialog.textContent).toContain(
      'Claude Code can now use the phi-browser skill. Restart newly configured agents; in Pi, /reload is enough.',
    );
    fireEvent.click(screen.getByRole('button', { name: 'OK' }));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('joins the names of all agents with ", "', () => {
    const host = setup();
    act(() => {
      host.set({ skillNotice: { kind: 'installed', names: ['Claude Code', 'Codex', 'Pi'] } });
    });
    expect(screen.getByRole('alertdialog').textContent).toContain(
      'Claude Code, Codex, Pi can now use the phi-browser skill.',
    );
  });

  it('shows the failures one per line under Mac\u2019s title; Escape closes it', () => {
    const host = setup();
    act(() => {
      host.set({
        skillNotice: { kind: 'failed', lines: ['Claude Code: Permission denied', 'Pi: No space'] },
      });
    });
    const dialog = screen.getByRole('alertdialog', { name: 'Couldn\u2019t install the skill' });
    expect(dialog.textContent).toContain('Claude Code: Permission denied\nPi: No space');
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

// Each target's image before its name, "All agents" without one
// (Mac DeveloperSettingsView.swift:699-702, :714-725).
describe("the menu's images", () => {
  it('lead every target and no "All agents"', () => {
    setup();
    fireEvent.click(addButton());
    const images = items().map((item) =>
      item.querySelector('[data-agent-image]')?.getAttribute('data-agent-image'),
    );
    expect(images).toEqual([undefined, 'agent-claude', 'agent-openai']);
    expect(items()[1]!.firstElementChild?.getAttribute('data-agent-image')).toBe('agent-claude');
    expect(items()[1]!.textContent).toBe('Claude Code  ~/.claude/skills  \u2713');
  });

  // Mac draws its terminal glyph for a target without artwork (:722-725).
  it('lead a target without one with the terminal glyph', () => {
    setup({
      skillTargets: [
        ...TARGETS,
        { id: 'agents', name: 'Common agents', folder: '~/.agents/skills', installed: false },
      ],
    });
    fireEvent.click(addButton());
    const glyph = (index: number) => items()[index]!.querySelector('svg.terminal-mark');
    expect(items()[3]!.firstElementChild).toBe(glyph(3));
    expect(glyph(3)).not.toBeNull();
    expect(glyph(0)).toBeNull();
    expect(glyph(1)).toBeNull();
    expect(items()[3]!.textContent).toBe('Common agents  ~/.agents/skills');
  });
});
