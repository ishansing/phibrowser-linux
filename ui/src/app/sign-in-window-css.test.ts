// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sign-in window's stylesheet. Its one drag area is the strip
// along the top edge, over the whole width, 28 high (Mac's hidden title bar of
// the onboarding window, OnboardingWindowController.swift:133-140; AppKit's
// standard 28, as the onboarding strip, ui/src/onboarding/onboarding.css
// .drag-strip).
import { describe, expect, it } from 'vitest';
import raw from './sign-in-window.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function allRules(): { selector: string; body: string }[] {
  const rules: { selector: string; body: string }[] = [];
  const pattern = /([^{}]+)\{([^}]*)\}/g;
  for (let match = pattern.exec(css); match; match = pattern.exec(css)) {
    rules.push({ selector: (match[1] ?? '').trim(), body: (match[2] ?? '').replace(/\s+/g, ' ') });
  }
  return rules;
}

describe('sign-in-window.css', () => {
  it('SignInStrip drags the window by a 28 high strip along the top edge, over the whole width', () => {
    const strip = allRules().find((r) => r.selector === '.sign-in-strip');
    expect(strip).toBeDefined();
    const body = strip?.body ?? '';
    expect(body).toContain('position: fixed');
    expect(body).toContain('top: 0');
    expect(body).toContain('right: 0');
    expect(body).toContain('left: 0');
    expect(body).toContain('height: 28px');
    expect(body).toContain('app-region: drag');
  });

  it('SignInStrip declares no other drag or no-drag area', () => {
    const regions = allRules()
      .filter((r) => r.body.includes('app-region'))
      .map((r) => r.selector);
    expect(regions).toEqual(['.sign-in-strip']);
  });
});
