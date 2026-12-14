// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The About window's page. Expectation sources: Mac
// AboutView.swift:20-130 (the rows, the acknowledgement sentence and its
// three links), :47-58 (the engine version, "Unknown" when unreadable),
// :99-117 (the labels' formats).
import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { AboutApp } from './AboutApp';
import { FakeAboutHost } from './fake-host';
import type { AboutState } from './host';

const STATE: AboutState = { name: 'Phi', version: '0.0.5', build: '0' };

async function setup(options: { state?: AboutState | null; engine?: string | null } = {}) {
  const host = new FakeAboutHost(
    options.state === undefined ? STATE : options.state,
    options.engine === undefined ? '158.0.8127.66' : options.engine,
  );
  render(<AboutApp host={host} />);
  await act(async () => {
    await Promise.resolve();
  });
  return host;
}

afterEach(() => {
  cleanup();
  vi.useRealTimers();
});

describe('the rows', () => {
  it('shows the name, Phi\u2019s version and build, and the engine\u2019s version', async () => {
    await setup();
    expect(screen.getByRole('heading', { name: 'Phi' })).toBeTruthy();
    expect(screen.getByText('Version 0.0.5 (0)')).toBeTruthy();
    expect(screen.getByText('Chromium Engine Version 158.0.8127.66')).toBeTruthy();
  });

  it('says Unknown when the engine\u2019s version cannot be read', async () => {
    await setup({ engine: null });
    expect(screen.getByText('Chromium Engine Version Unknown')).toBeTruthy();
  });

  it('shows no version line before the client has sent its state', async () => {
    await setup({ state: null });
    expect(screen.getByRole('heading', { name: 'Phi' })).toBeTruthy();
    expect(screen.queryByText(/^Version /)).toBeNull();
  });

  it('shows the copyright line with this year and Mac\u2019s characters', async () => {
    vi.useFakeTimers({ toFake: ['Date'] });
    vi.setSystemTime(new Date('2031-03-04T12:00:00Z'));
    await setup();
    expect(screen.getByText('\u00a9 2031 Phinomenon. All rights reserved.')).toBeTruthy();
  });

  it('follows the client when the state changes', async () => {
    const host = await setup();
    act(() => {
      host.set({ ...STATE, build: '7' });
    });
    expect(screen.getByText('Version 0.0.5 (7)')).toBeTruthy();
  });
});

describe('the acknowledgement sentence', () => {
  it('is Mac\u2019s, with its three links', async () => {
    await setup();
    const sentence = screen.getByTestId('acknowledgements');
    // Mac: about.acknowledgements.text, its straight apostrophe included
    // (Localizable.xcstrings; AboutView.swift:78-82).
    expect(sentence.textContent).toBe(
      'Phi is made possible by the Chromium open source project, ' +
        "Chromium's open source software, as well as other open source software.",
    );
    // Each link where Mac's %1$@, %2$@, %3$@ stand.
    expect(
      Array.from(sentence.childNodes, (node) =>
        node instanceof HTMLElement && node.getAttribute('role') === 'link'
          ? `[link:${node.textContent}]`
          : node.textContent,
      ),
    ).toEqual([
      'Phi is made possible by the ',
      '[link:Chromium]',
      " open source project, Chromium's ",
      '[link:open source software]',
      ', as well as other ',
      '[link:open source software]',
      '.',
    ]);
    expect(screen.getAllByRole('link').map((link) => link.textContent)).toEqual([
      'Chromium',
      'open source software',
      'open source software',
    ]);
  });

  it('asks for each link by its name', async () => {
    const host = await setup();
    const links = screen.getAllByRole('link');
    for (const link of links) fireEvent.click(link);
    expect(host.calls).toEqual(['openLink:chromium', 'openLink:source', 'openLink:credits']);
  });
});

describe('Escape', () => {
  it('closes the window', async () => {
    const host = await setup();
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(host.calls).toEqual(['close']);
  });

  it('is left alone when something else took it', async () => {
    const host = await setup();
    fireEvent.keyDown(document, { key: 'a' });
    expect(host.calls).toEqual([]);
  });
});
