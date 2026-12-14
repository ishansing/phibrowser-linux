// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import { createPageBridge } from './page-bridge';

function fakeWindow() {
  const send = vi.fn<(name: string, args: string[]) => void>();
  const target = { chrome: { send } } as unknown as Window;
  return { target, send };
}

const parse = (raw: unknown): { n: number } | null =>
  typeof raw === 'string' && /^\d+$/.test(raw) ? { n: Number(raw) } : null;
const encode = (message: { type: string }): string => `msg:${message.type}`;

describe('createPageBridge', () => {
  it('delivers each parsed state to every subscriber until it unsubscribes', () => {
    const { target } = fakeWindow();
    const bridge = createPageBridge(parse, encode, 'phi-test', target);
    const a: number[] = [];
    const b: number[] = [];
    const offA = bridge.subscribe((s) => a.push(s.n));
    bridge.subscribe((s) => b.push(s.n));
    target.phiShell!.onMessage('1');
    offA();
    target.phiShell!.onMessage('2');
    expect(a).toEqual([1]);
    expect(b).toEqual([1, 2]);
  });

  it('drops a malformed message and says only its kind', () => {
    const { target } = fakeWindow();
    const warn = vi.spyOn(console, 'warn').mockImplementation(() => undefined);
    const bridge = createPageBridge(parse, encode, 'phi-test', target);
    const seen: number[] = [];
    bridge.subscribe((s) => seen.push(s.n));
    target.phiShell!.onMessage('Secret');
    expect(seen).toEqual([]);
    expect(warn).toHaveBeenCalledTimes(1);
    expect(String(warn.mock.calls[0]?.[0])).toContain('phi-test');
    expect(String(warn.mock.calls[0]?.[0])).not.toContain('Secret');
  });

  it('says ready and sends messages through chrome.send', () => {
    const { target, send } = fakeWindow();
    const bridge = createPageBridge(parse, encode, 'phi-test', target);
    bridge.ready();
    bridge.send({ type: 'x' });
    expect(send.mock.calls).toEqual([
      ['ready', []],
      ['phi', ['msg:x']],
    ]);
  });

  it('does nothing without chrome.send', () => {
    const target = {} as Window;
    const bridge = createPageBridge(parse, encode, 'phi-test', target);
    expect(() => {
      bridge.ready();
      bridge.send({ type: 'x' });
    }).not.toThrow();
  });
});
