// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The app menu's New Profile...: the client sends
// open_profile_dialog while the create form is closed. Mac newProfile
// (AppController+Menu.swift:1144-1147) asks the name and makes the profile,
// nothing else.

import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { SpacesState } from '../bridge';
import { App } from './App';
import { makeClient } from './test-helpers';

class FakeResizeObserver {
  observe(): void {
    // Not needed here.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
});
afterEach(() => {
  cleanup();
  vi.unstubAllGlobals();
});

function spaces(current: string): SpacesState {
  const space = (id: string) => ({
    id,
    name: id,
    color: '#112233',
    icon: 'phi:phi-icon-mail',
    theme: '',
    profile: 'Your Phi',
    profile_id: 'Default',
  });
  return {
    items: [space('a'), space('b')],
    current,
    profiles: [
      { id: 'Default', name: 'Your Phi' },
      { id: 'Profile 1', name: 'Work' },
    ],
  };
}

function setup() {
  const made = makeClient();
  render(<App client={made.client} />);
  made.emit({ spaces: spaces('a') });
  const ask = () => {
    act(() => {
      made.bridge.emit({ type: 'open_profile_dialog' });
    });
  };
  const profileMessages = () =>
    made.bridge.sent.filter((message) => message.type.startsWith('space_'));
  return { ...made, ask, profileMessages };
}

const field = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Profile name' });

describe('the New Profile dialog with the create form closed', () => {
  it('asks the name, sends it, and does nothing else', () => {
    const { ask, profileMessages } = setup();
    expect(screen.queryByRole('dialog')).toBeNull();
    ask();
    expect(screen.getByRole('dialog', { name: 'New Profile' })).toBeTruthy();
    expect(document.activeElement).toBe(field());
    // The Profiles pane's name rule.
    fireEvent.change(field(), { target: { value: ' work ' } });
    expect(screen.getByRole<HTMLButtonElement>('button', { name: 'Create' }).disabled).toBe(true);
    fireEvent.change(field(), { target: { value: '  Home ' } });
    fireEvent.click(screen.getByRole('button', { name: 'Create' }));
    expect(profileMessages()).toEqual([{ type: 'space_profile_create', text: 'Home' }]);
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
  });

  it('closes on Escape and on Cancel, sending nothing', () => {
    const { ask, profileMessages } = setup();
    ask();
    fireEvent.keyDown(field(), { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    ask();
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(profileMessages()).toEqual([]);
  });

  it('keeps Tab inside the dialog', () => {
    const { ask } = setup();
    ask();
    fireEvent.change(field(), { target: { value: 'Home' } });
    const create = screen.getByRole('button', { name: 'Create' });
    create.focus();
    fireEvent.keyDown(create, { key: 'Tab' });
    expect(document.activeElement).toBe(field());
  });

  // Mac's alert is modal and gives the keyboard back when it goes.
  it('gives the keyboard back to the web page on Create, Cancel and Escape', () => {
    const { ask, bridge, emit } = setup();
    const returns = () => bridge.sent.filter((message) => message.type === 'focus_content').length;
    ask();
    fireEvent.change(field(), { target: { value: 'Home' } });
    fireEvent.click(screen.getByRole('button', { name: 'Create' }));
    expect(returns()).toBe(1);
    ask();
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(returns()).toBe(2);
    ask();
    fireEvent.keyDown(field(), { key: 'Escape' });
    expect(returns()).toBe(3);
    // A switch focuses the new Space's page by itself.
    ask();
    emit({ spaces: spaces('b') });
    expect(returns()).toBe(3);
  });

  // As the form: a switch gives the keyboard to the web page.
  it('closes when the window changes Space, and stays closed on the way back', () => {
    const { ask, emit } = setup();
    ask();
    expect(screen.getByRole('dialog')).toBeTruthy();
    emit({ spaces: spaces('b') });
    expect(screen.queryByRole('dialog')).toBeNull();
    emit({ spaces: spaces('a') });
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('is the only dialog when the form is open: the form asks its own', () => {
    const { ask, bridge } = setup();
    act(() => {
      bridge.emit({ type: 'open_create_form' });
    });
    ask();
    expect(screen.getAllByRole('dialog', { name: 'New Profile' })).toHaveLength(1);
  });

  it('goes when the form opens', () => {
    const { ask, bridge } = setup();
    ask();
    expect(screen.getByRole('dialog')).toBeTruthy();
    act(() => {
      bridge.emit({ type: 'open_create_form' });
    });
    expect(screen.queryByRole('dialog')).toBeNull();
  });
});
