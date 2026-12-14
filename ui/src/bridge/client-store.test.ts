// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import { createClientStore } from './client-store';
import { FakeBridge } from './fake-bridge';

describe('createClientStore', () => {
  it('starts with no state', () => {
    expect(createClientStore(new FakeBridge()).getState()).toEqual({});
  });

  it('keeps the latest of each slice and merges slices', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    bridge.emit({ type: 'state', state: { versions: { framework_abi: 10, shell_abi: 2 } } });
    bridge.emit({ type: 'state', state: { sidebar: { width: 260 } } });
    bridge.emit({ type: 'state', state: { sidebar: { width: 300 } } });
    expect(client.getState()).toEqual({
      versions: { framework_abi: 10, shell_abi: 2 },
      sidebar: { width: 300 },
    });
  });

  it('keeps the tabs and nav slices whole, the latest of each', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    const nav = {
      url: 'u',
      copy_url: 'u',
      title: '',
      not_secure: '' as const,
      can_go_back: false,
      can_go_forward: false,
      loading: false,
      reader: false,
    };
    bridge.emit({ type: 'state', state: { tabs: { items: [] }, nav } });
    bridge.emit({ type: 'state', state: { nav: { ...nav, loading: true } } });
    expect(client.getState().tabs).toEqual({ items: [] });
    expect(client.getState().nav?.loading).toBe(true);
  });

  it('sends the new page messages through the bridge as they are', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    client.send({ type: 'navigate', text: 'x y' });
    client.send({ type: 'tab_set_muted', id: 3, muted: true });
    expect(bridge.sent).toEqual([
      { type: 'navigate', text: 'x y' },
      { type: 'tab_set_muted', id: 3, muted: true },
    ]);
  });

  it('notifies subscribers on each change and gives a new state object', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    const listener = vi.fn();
    client.subscribe(listener);
    const before = client.getState();
    bridge.emit({ type: 'state', state: { sidebar: { width: 260 } } });
    expect(listener).toHaveBeenCalledTimes(1);
    expect(client.getState()).not.toBe(before);
  });

  it('keeps the same state object when nothing arrived', () => {
    const client = createClientStore(new FakeBridge());
    expect(client.getState()).toBe(client.getState());
  });

  it('stops notifying after unsubscribe', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    const listener = vi.fn();
    client.subscribe(listener)();
    bridge.emit({ type: 'state', state: { sidebar: { width: 260 } } });
    expect(listener).not.toHaveBeenCalled();
  });

  it('sends what the page asks and changes no state itself', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    bridge.emit({ type: 'state', state: { sidebar: { width: 260 } } });
    client.send({ type: 'set_sidebar_width', width: 400 });
    expect(bridge.sent).toEqual([{ type: 'set_sidebar_width', width: 400 }]);
    expect(client.getState()).toEqual({ sidebar: { width: 260 } });
  });

  it('hands an event to event subscribers only, not to state subscribers', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    const stateListener = vi.fn();
    const eventListener = vi.fn();
    client.subscribe(stateListener);
    client.subscribeEvents(eventListener);
    const before = client.getState();
    bridge.emit({ type: 'focus_address_bar' });
    bridge.emit({ type: 'focus_address_bar' });
    expect(eventListener).toHaveBeenCalledTimes(2);
    expect(eventListener).toHaveBeenCalledWith({ type: 'focus_address_bar' });
    expect(stateListener).not.toHaveBeenCalled();
    expect(client.getState()).toBe(before);
  });

  it('does not hand state messages to event subscribers, and stops after unsubscribe', () => {
    const bridge = new FakeBridge();
    const client = createClientStore(bridge);
    const eventListener = vi.fn();
    const off = client.subscribeEvents(eventListener);
    bridge.emit({ type: 'state', state: { sidebar: { width: 260 } } });
    expect(eventListener).not.toHaveBeenCalled();
    off();
    bridge.emit({ type: 'focus_address_bar' });
    expect(eventListener).not.toHaveBeenCalled();
  });
});
