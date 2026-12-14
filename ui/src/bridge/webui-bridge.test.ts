// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import { createWebUiBridge } from './webui-bridge';
import type { ClientMessage } from './protocol';

function fakeWindow() {
  const send = vi.fn<(name: string, args: string[]) => void>();
  const target = { chrome: { send } } as unknown as Window;
  return { target, send };
}

const STATE = JSON.stringify({ v: 1, type: 'state', state: { sidebar: { width: 260 } } });

describe('createWebUiBridge', () => {
  it('delivers a client message to every subscriber, parsed', () => {
    const { target } = fakeWindow();
    const bridge = createWebUiBridge(target);
    const a: ClientMessage[] = [];
    const b: ClientMessage[] = [];
    bridge.subscribe((m) => a.push(m));
    bridge.subscribe((m) => b.push(m));
    target.phiShell!.onMessage(STATE);
    const expected = { type: 'state', state: { sidebar: { width: 260 } } };
    expect(a).toEqual([expected]);
    expect(b).toEqual([expected]);
  });

  it('delivers a focus_address_bar event parsed', () => {
    const { target } = fakeWindow();
    const bridge = createWebUiBridge(target);
    const seen: ClientMessage[] = [];
    bridge.subscribe((m) => seen.push(m));
    target.phiShell!.onMessage('{"v":1,"type":"focus_address_bar"}');
    expect(seen).toEqual([{ type: 'focus_address_bar' }]);
  });

  it('stops delivering after unsubscribe', () => {
    const { target } = fakeWindow();
    const bridge = createWebUiBridge(target);
    const seen: ClientMessage[] = [];
    const off = bridge.subscribe((m) => seen.push(m));
    off();
    target.phiShell!.onMessage(STATE);
    expect(seen).toEqual([]);
  });

  it('drops a malformed message, logs its kind and nothing from its content', () => {
    const { target } = fakeWindow();
    const warn = vi.spyOn(console, 'warn').mockImplementation(() => undefined);
    const bridge = createWebUiBridge(target);
    const seen: ClientMessage[] = [];
    bridge.subscribe((m) => seen.push(m));
    target.phiShell!.onMessage('{"v":9,"type":"state","secret":"https://x.example/"}');
    expect(seen).toEqual([]);
    expect(warn).toHaveBeenCalledTimes(1);
    expect(String(warn.mock.calls[0])).not.toContain('x.example');
  });

  it('says ready through the WebUI ready message, once asked', () => {
    const { target, send } = fakeWindow();
    const bridge = createWebUiBridge(target);
    expect(send).not.toHaveBeenCalled();
    bridge.ready();
    expect(send).toHaveBeenCalledExactlyOnceWith('ready', []);
  });

  it('installs its handler before it says ready', () => {
    const { target, send } = fakeWindow();
    const bridge = createWebUiBridge(target);
    send.mockImplementation(() => {
      expect(target.phiShell).toBeDefined();
    });
    bridge.ready();
    expect(send).toHaveBeenCalled();
  });

  it('sends a page message as one JSON string through chrome.send phi', () => {
    const { target, send } = fakeWindow();
    createWebUiBridge(target).send({ type: 'set_sidebar_width', width: 300 });
    expect(send).toHaveBeenCalledExactlyOnceWith('phi', [
      '{"v":1,"type":"set_sidebar_width","width":300}',
    ]);
  });

  it('does nothing outside a WebUI page (no chrome.send)', () => {
    const target = {} as Window;
    const bridge = createWebUiBridge(target);
    expect(() => {
      bridge.ready();
      bridge.send({ type: 'set_sidebar_width', width: 300 });
    }).not.toThrow();
  });
});
