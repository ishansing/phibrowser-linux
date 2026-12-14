// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The dot of an open pinned tab or bookmark that is not the active one (Mac
 * TabOpenIndicatorView, TabContentView.swift:346-361: a circle 2 across,
 * black in a light and white in a dark sidebar; TabFaviconPresentation.
 * showsOpenIndicator, :72-74). Where it sits and its 0.3 while the tab is
 * unloaded come from the stylesheet.
 */
export function OpenDot() {
  return <span className="tab-open-dot" aria-hidden="true" />;
}
