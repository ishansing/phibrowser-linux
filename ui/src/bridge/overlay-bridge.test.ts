// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import { createOverlayBridge } from './overlay-bridge';
import type { OverlayClientMessage } from './overlay-protocol';

function fakeWindow() {
  const send = vi.fn<(name: string, args: string[]) => void>();
  const target = { chrome: { send } } as unknown as Window;
  return { target, send };
}

const CLOSE = JSON.stringify({ v: 1, type: 'close', id: 4 });

describe('createOverlayBridge', () => {
  it('delivers a client message to every subscriber, parsed', () => {
    const { target } = fakeWindow();
    const bridge = createOverlayBridge(target);
    const a: OverlayClientMessage[] = [];
    const b: OverlayClientMessage[] = [];
    bridge.subscribe((m) => a.push(m));
    bridge.subscribe((m) => b.push(m));
    target.phiShell!.onMessage(CLOSE);
    expect(a).toEqual([{ type: 'close', id: 4 }]);
    expect(b).toEqual([{ type: 'close', id: 4 }]);
  });

  it('stops delivering after unsubscribe', () => {
    const { target } = fakeWindow();
    const bridge = createOverlayBridge(target);
    const seen: OverlayClientMessage[] = [];
    const off = bridge.subscribe((m) => seen.push(m));
    off();
    target.phiShell!.onMessage(CLOSE);
    expect(seen).toEqual([]);
  });

  it('drops a malformed message and logs its kind, never its content', () => {
    const { target } = fakeWindow();
    const warn = vi.spyOn(console, 'warn').mockImplementation(() => undefined);
    const bridge = createOverlayBridge(target);
    const seen: OverlayClientMessage[] = [];
    bridge.subscribe((m) => seen.push(m));
    target.phiShell!.onMessage('{"v":9,"type":"open","secret":"https://x.example/"}');
    expect(seen).toEqual([]);
    expect(warn).toHaveBeenCalledTimes(1);
    expect(String(warn.mock.calls[0])).not.toContain('x.example');
  });

  it('installs its handler before it says ready, and says it once asked', () => {
    const { target, send } = fakeWindow();
    const bridge = createOverlayBridge(target);
    expect(send).not.toHaveBeenCalled();
    send.mockImplementation(() => {
      expect(target.phiShell).toBeDefined();
    });
    bridge.ready();
    expect(send).toHaveBeenCalledExactlyOnceWith('ready', []);
  });

  it('sends an answer as one JSON string through chrome.send phi', () => {
    const { target, send } = fakeWindow();
    createOverlayBridge(target).send({ type: 'choose', id: 3, item: 'a' });
    expect(send).toHaveBeenCalledExactlyOnceWith('phi', [
      '{"v":1,"type":"choose","id":3,"item":"a"}',
    ]);
  });

  it('does nothing outside a WebUI page (no chrome.send)', () => {
    const bridge = createOverlayBridge({} as Window);
    expect(() => {
      bridge.ready();
      bridge.send({ type: 'dismiss', id: 1, reason: 'escape' });
    }).not.toThrow();
  });
});
