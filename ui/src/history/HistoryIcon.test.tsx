// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, cleanup, fireEvent, render } from '@testing-library/react';
import type { ReactNode } from 'react';
import { afterEach, describe, expect, it } from 'vitest';
import type { HistoryClientMessage, HistoryPageMessage } from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { HistoryIcon, HistoryIconSource, SplitHistoryIcon } from './HistoryIcon';
import { paneFrames } from './pane-frames';
import { HistoryIcons } from './icons';

// A History row's favicon. Mac HistoryListView.swift:1052-1066 shows
// the globe until the loader answers and then the icon; the split tile
// (:1111-1153) has up to four panes, each a globe until its icon comes, laid
// out by OmniboxSplitFaviconView.paneFrames (OmniBoxSuggestionCellView.swift
// :418-433). The icons are served at /historyicon/<panel>/<epoch>/<url>.png
// (FaviconForUrlBgra on the panel's Browser); a 404 means
// not yet, and the client's history_icons says when to ask again.

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

afterEach(cleanup);

const A = 'http://127.0.0.1:8000/a.html?q=1';
const B = 'http://127.0.0.1:8000/b.html';
const src = (panel: number, epoch: number, url: string) =>
  `/historyicon/${String(panel)}/${String(epoch)}/${encodeURIComponent(url)}.png`;

function show(ui: ReactNode, panel = 3) {
  const bridge: Bridge = new FakeBridge();
  const icons = new HistoryIcons(bridge);
  const view = render(<HistoryIconSource icons={icons}>{ui}</HistoryIconSource>);
  const told = () => {
    act(() => {
      bridge.deliver({ type: 'history_icons', panel });
    });
  };
  return { ...view, told, icons };
}
const images = (root: HTMLElement) => [...root.querySelectorAll('img')];

describe('the History icon source', () => {
  it('learns the panel and raises the epoch at every history_icons', () => {
    const bridge: Bridge = new FakeBridge();
    const icons = new HistoryIcons(bridge);
    let calls = 0;
    icons.subscribe(() => {
      calls += 1;
    });
    expect(icons.getSnapshot()).toEqual({ panel: 0, epoch: 0 });
    bridge.deliver({ type: 'history_icons', panel: 4 });
    expect(icons.getSnapshot()).toEqual({ panel: 4, epoch: 1 });
    bridge.deliver({ type: 'history_profile' });
    bridge.deliver({ type: 'history_icons', panel: 4 });
    expect(icons.getSnapshot()).toEqual({ panel: 4, epoch: 2 });
    expect(calls).toBe(2);
    icons.dispose();
    bridge.deliver({ type: 'history_icons', panel: 4 });
    expect(icons.getSnapshot().epoch).toBe(2);
  });
});

describe('a History row icon', () => {
  it('is the globe and asks nothing before the page knows its panel', () => {
    const { container } = show(<HistoryIcon url={A} />);
    expect(container.querySelector('.globe')).not.toBeNull();
    expect(images(container)).toEqual([]);
  });

  it('shows the globe, then the image once it loaded', () => {
    const { container, told } = show(<HistoryIcon url={A} />);
    told();
    const [image] = images(container);
    expect(image?.getAttribute('src')).toBe(src(3, 1, A));
    expect(image?.getAttribute('loading')).toBe('lazy');
    expect(container.querySelector('.globe')).not.toBeNull();
    fireEvent.load(image!);
    expect(container.querySelector('.globe')).toBeNull();
    expect(image?.classList.contains('loaded')).toBe(true);
  });

  it('keeps the globe after an error and asks once more at the next epoch only', () => {
    const { container, told } = show(
      <>
        <HistoryIcon url={A} />
        <HistoryIcon url={B} />
      </>,
    );
    told();
    const [a, b] = images(container);
    fireEvent.error(a!);
    fireEvent.load(b!);
    expect(container.querySelectorAll('.globe')).toHaveLength(1);
    expect(a?.getAttribute('src')).toBe(src(3, 1, A));
    told();
    // The failed row asks under the new epoch; the loaded one keeps its file.
    expect(a?.getAttribute('src')).toBe(src(3, 2, A));
    expect(b?.getAttribute('src')).toBe(src(3, 1, B));
    // Still waiting: another notice does not ask again before an answer.
    told();
    expect(a?.getAttribute('src')).toBe(src(3, 2, A));
    fireEvent.load(a!);
    expect(container.querySelector('.globe')).toBeNull();
  });

  it("is Phi's default icon for Phi's own pages (Mac FaviconProvider.swift:40-54)", () => {
    const { container, told } = show(<HistoryIcon url="chrome://newtab/" />);
    told();
    expect(container.querySelector('.phi-default-icon')).not.toBeNull();
    expect(container.querySelector('img[src^="/historyicon/"]')).toBeNull();
    expect(container.querySelector('.globe')).toBeNull();
  });
});

describe('a split record icon', () => {
  it("lays out its panes as Mac's paneFrames in the 18 px tile", () => {
    expect(paneFrames(2, 18)).toEqual([
      { x: 0, y: 0, width: 8.5, height: 18 },
      { x: 9.5, y: 0, width: 8.5, height: 18 },
    ]);
    expect(paneFrames(3, 18)).toEqual([
      { x: 0, y: 0, width: 8.5, height: 8.5 },
      { x: 0, y: 9.5, width: 8.5, height: 8.5 },
      { x: 9.5, y: 0, width: 8.5, height: 18 },
    ]);
    expect(paneFrames(4, 18)).toEqual([
      { x: 0, y: 0, width: 8.5, height: 8.5 },
      { x: 9.5, y: 0, width: 8.5, height: 8.5 },
      { x: 0, y: 9.5, width: 8.5, height: 8.5 },
      { x: 9.5, y: 9.5, width: 8.5, height: 8.5 },
    ]);
  });

  it('draws one pane per member, at most four, each a globe until its icon loads', () => {
    const urls = [A, B, `${A}#3`, `${A}#4`, `${A}#5`];
    const { container, told } = show(<SplitHistoryIcon urls={urls} />);
    told();
    const panes = [...container.querySelectorAll('.split-tile .pane')];
    expect(panes).toHaveLength(4);
    expect(images(container).map((image) => image.getAttribute('src'))).toEqual(
      urls.slice(0, 4).map((url) => src(3, 1, url)),
    );
    expect(container.querySelectorAll('.split-tile .globe')).toHaveLength(4);
    fireEvent.load(images(container)[1]!);
    expect(container.querySelectorAll('.split-tile .globe')).toHaveLength(3);
    expect((panes[1] as HTMLElement).style.left).toBe('9.5px');
    expect((panes[2] as HTMLElement).style.top).toBe('9.5px');
  });
});
