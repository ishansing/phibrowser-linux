// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { LayoutMode } from '../bridge/protocol';

/**
 * A sketch of each layout, in the manner of Mac's assets tab-layout-balanced
 * and tab-layout-performance (GeneralSettingView.swift:220-229): a window
 * with its sidebar of tabs; Balanced has a bar above the web content that
 * holds the address, Performance keeps the address in the sidebar. Drawn
 * here instead of copied. Shared by the settings card and the onboarding
 * layout page; each page's stylesheet paints the `picture-*` classes in its
 * own colours.
 */
export function LayoutPicture({
  mode,
  className,
}: {
  readonly mode: LayoutMode;
  readonly className: string;
}) {
  const balanced = mode === 'balanced';
  return (
    <svg className={className} viewBox="0 0 120 72" preserveAspectRatio="none" aria-hidden="true">
      <rect x="1" y="1" width="118" height="70" rx="6" className="picture-frame" />
      <rect x="1" y="1" width="34" height="70" rx="6" className="picture-sidebar" />
      {!balanced && <rect x="6" y="6" width="24" height="6" rx="3" className="picture-omnibox" />}
      {[0, 1, 2].map((i) => (
        <rect
          key={i}
          x="6"
          y={(balanced ? 8 : 18) + i * 8}
          width="24"
          height="4"
          rx="2"
          className="picture-bar"
        />
      ))}
      {balanced && <rect x="44" y="5" width="66" height="8" rx="4" className="picture-omnibox" />}
    </svg>
  );
}
