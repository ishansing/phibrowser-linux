// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { createContext, useContext, useState, useSyncExternalStore, type ReactNode } from 'react';
import { PhiDefaultIcon } from '../app/PhiDefaultIcon';
import { usesPhiDefaultIcon } from '../app/phi-default-icon';
import type { HistoryIcons, IconSource } from './icons';
import { paneFrames } from './pane-frames';

const IconContext = createContext<IconSource>({ panel: 0, epoch: 0 });

/** Gives the rows below the page's icon source (icons.ts). */
export function HistoryIconSource({
  icons,
  children,
}: {
  readonly icons: HistoryIcons;
  readonly children: ReactNode;
}) {
  const source = useSyncExternalStore(icons.subscribe, icons.getSnapshot);
  return <IconContext.Provider value={source}>{children}</IconContext.Provider>;
}

/**
 * The client resource with a page URL's favicon from the panel's own
 * Browser (client ServeHistoryIcon: FaviconForUrlBgra); the
 * epoch only names the file, so asking again is not answered from the cache.
 */
function historyIconSrc(panel: number, epoch: number, url: string): string {
  return `/historyicon/${String(panel)}/${String(epoch)}/${encodeURIComponent(url)}.png`;
}

/**
 * The favicon over the globe, which stays until the image loaded (Mac
 * HistoryListView.swift:1052-1066). A row whose image failed (no icon yet)
 * asks once more at the next epoch; a loaded one never asks again. The
 * image stays in the layout (only transparent) so that `loading="lazy"`
 * sees it near the view.
 */
function FaviconOverGlobe({ url, panel, epoch }: { url: string } & IconSource) {
  const [asked, setAsked] = useState(epoch);
  const [answer, setAnswer] = useState<'none' | 'loaded' | 'failed'>('none');
  if (answer === 'failed' && epoch !== asked) {
    setAsked(epoch);
    setAnswer('none');
  }
  return (
    <>
      {answer === 'loaded' ? null : <span className="globe" aria-hidden="true" />}
      <img
        src={historyIconSrc(panel, asked, url)}
        alt=""
        width={16}
        height={16}
        loading="lazy"
        draggable={false}
        className={answer === 'loaded' ? 'loaded' : undefined}
        onLoad={() => {
          setAnswer('loaded');
        }}
        onError={() => {
          setAnswer('failed');
        }}
      />
    </>
  );
}

/** The inside of an icon place: Phi's default icon, the globe, or the favicon over the globe. */
function IconContent({ url }: { readonly url: string }) {
  const source = useContext(IconContext);
  // Mac FaviconDataProvider.swift:155-160 (rule FaviconProvider.swift:40-54).
  if (usesPhiDefaultIcon(url)) return <PhiDefaultIcon size={16} />;
  if (source.panel === 0 || url === '') return <span className="globe" aria-hidden="true" />;
  return <FaviconOverGlobe key={`${String(source.panel)} ${url}`} url={url} {...source} />;
}

/** A row's 16 px icon (Mac HistoryListView.swift:1073-1076). */
export function HistoryIcon({ url }: { readonly url: string }) {
  return (
    <span className="row-icon" aria-hidden="true">
      <IconContent url={url} />
    </span>
  );
}

/** Mac's tile is the 16 px icon place grown by 1 px each way (HistoryListView.swift:1075). */
const TILE_SIZE = 18;

/**
 * A split record's icon: its first four members' icons in one tile, corner
 * 3 (Mac HistorySplitFaviconView, HistoryListView.swift:1111-1153).
 */
export function SplitHistoryIcon({ urls }: { readonly urls: readonly string[] }) {
  const shown = urls.slice(0, 4);
  const frames = paneFrames(shown.length, TILE_SIZE);
  return (
    <span className="split-tile" aria-hidden="true">
      {frames.map((frame, index) => (
        <span
          // The members of a record do not move.
          key={index}
          className="pane"
          style={{
            left: `${String(frame.x)}px`,
            top: `${String(frame.y)}px`,
            width: `${String(frame.width)}px`,
            height: `${String(frame.height)}px`,
          }}
        >
          <span className="pane-icon">
            <IconContent url={shown[index] ?? ''} />
          </span>
        </span>
      ))}
    </span>
  );
}
