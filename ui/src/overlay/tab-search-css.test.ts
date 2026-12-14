// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search's layout, read from the file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './tab-search.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

// The height the page computes (resultsHeight) counts 42 a row: 40 and 1
// above and below (Mac SearchTabsResultsView.swift:17-23, :265-285). Margins
// of neighbours in block layout collapse into one, which would make it 41.
describe('tab-search.css', () => {
  it("lays a section's rows out so their margins add up", () => {
    const match = /\.tab-search-list \[role='group'\]\s*\{([^}]*)\}/.exec(css);
    expect(match?.[1]).toContain('display: flex');
    expect(match?.[1]).toContain('flex-direction: column');
  });
});
