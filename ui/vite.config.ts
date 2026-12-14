// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import react from '@vitejs/plugin-react';
import type { Plugin } from 'vite';
import { defineConfig } from 'vitest/config';

// The policy a chrome:// WebUI page runs under, close to WebUIDataSource's
// defaults: no inline or eval'd script and Trusted Types enforced with no
// policy allowed. Injected into the production build only (the dev server's
// React Refresh needs an inline preamble), so `npm run build && npm run
// preview` in Chrome shows the violations the real page would hit.
const WEBUI_CSP = [
  "script-src 'self'",
  "object-src 'none'",
  "base-uri 'none'",
  "require-trusted-types-for 'script'",
  'trusted-types',
].join('; ');

function webuiCsp(): Plugin {
  return {
    name: 'phi-webui-csp',
    apply: 'build',
    transformIndexHtml: () => [
      {
        tag: 'meta',
        attrs: { 'http-equiv': 'Content-Security-Policy', content: WEBUI_CSP },
        injectTo: 'head-prepend',
      },
    ],
  };
}

// Page tests in the optional directory ../.claude/tests/ui run with the
// page's own when it is present. They live outside ui/, so their bare
// imports (react, vitest, ...) resolve as from a page source.
function pathOf(relative: string): string {
  return decodeURIComponent(new URL(relative, import.meta.url).pathname);
}
const LOCAL_TESTS = pathOf('../.claude/tests/ui/');
const PAGE_SOURCE = pathOf('src/main.tsx');

function localTestImports(): Plugin {
  return {
    name: 'phi-local-test-imports',
    enforce: 'pre',
    resolveId(id, importer) {
      if (!importer?.startsWith(LOCAL_TESTS) || /^[./]/.test(id)) {
        return null;
      }
      return this.resolve(id, PAGE_SOURCE, { skipSelf: true });
    },
  };
}

export default defineConfig({
  plugins: [react(), webuiCsp(), localTestImports()],
  // Served from chrome://phi-shell/ by the client; relative URLs keep the
  // bundle independent of the origin it is served from.
  base: './',
  build: {
    // The page only ever runs in this Chromium.
    target: 'chrome140',
    // Every asset is a file the client serves; no data: URLs, no inline
    // module-preload polyfill script.
    assetsInlineLimit: 0,
    modulePreload: { polyfill: false },
    sourcemap: true,
    // The pages: the shell (index.html), the overlay (overlay.html), the
    // onboarding window's (onboarding.html), the settings window's
    // (settings.html), the About window's (about.html), the History page's
    // (history.html, a page panel over a tab) and the Peek backdrop's
    // (peek.html, a page panel under a Peek card), each served by the client
    // from the same root.
    rolldownOptions: {
      input: {
        index: 'index.html',
        overlay: 'overlay.html',
        onboarding: 'onboarding.html',
        settings: 'settings.html',
        about: 'about.html',
        history: 'history.html',
        downloads: 'downloads.html',
        peek: 'peek.html',
      },
    },
  },
  // The protocol fixtures (../protocol/fixtures) are read by the page's tests.
  server: { fs: { allow: ['..'] } },
  test: {
    // Lets a test read shell.css (`?raw`) and assert on the rules that decide
    // what is focusable; without it every CSS import is empty in tests.
    css: true,
    environment: 'jsdom',
    // The tests of the optional directory .claude/ run with the page's own
    // when it is present.
    include: ['src/**/*.test.{ts,tsx}', '../.claude/tests/ui/**/*.test.{ts,tsx}'],
    setupFiles: ['vitest.setup.ts'],
    restoreMocks: true,
    // The default 5 s is exceeded by cold imports of entry files under
    // coverage when other builds load a shared host; a case that needs more than this
    // is a finding.
    testTimeout: 20_000,
    // `npm run test:coverage`. The bridge (the page's half of the protocol:
    // parsing and checking every message) is gated at 90% of lines and 85%
    // of branches, over every file under src/bridge taken together, tested
    // or not; the components only get the report.
    coverage: {
      provider: 'v8',
      include: ['src/**/*.{ts,tsx}'],
      exclude: ['src/**/*.test.{ts,tsx}'],
      reporter: ['text', 'html'],
      thresholds: { 'src/bridge/**': { lines: 90, branches: 85 } },
    },
  },
});
