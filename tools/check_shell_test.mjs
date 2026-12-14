// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
// Tests of check_shell.mjs. Run: node --test tools/check_shell_test.mjs
//
// The decision whether a console message is a policy violation, and the
// command's refusal to run without a browser or a client. The check itself
// runs against a real browser (build-client.py --check-shell).

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { describe, it } from 'node:test';
import { fileURLToPath } from 'node:url';

import { SCENARIOS, isPolicyViolation } from './check_shell.mjs';

const SCRIPT = fileURLToPath(new URL('./check_shell.mjs', import.meta.url));

describe('isPolicyViolation', () => {
  // Messages as Chromium words them.
  const violations = [
    "Executing inline script violates the following Content Security Policy directive 'script-src chrome://resources 'self''. Either the 'unsafe-inline' keyword, a hash ('sha256-...'), or a nonce ('nonce-...') is required to enable inline execution. The action has been blocked.",
    "Refused to execute inline script because it violates the following Content Security Policy directive: \"script-src chrome://resources 'self'\". Either the 'unsafe-inline' keyword, a hash ('sha256-...'), or a nonce ('nonce-...') is required to enable inline execution.",
    "Refused to load the script 'https://example.com/a.js' because it violates the following Content Security Policy directive: \"script-src 'self'\".",
    "Refused to evaluate a string as JavaScript because 'unsafe-eval' is not an allowed source of script in the following Content Security Policy directive: \"script-src 'self'\".",
    "[Report Only] Refused to load the stylesheet 'https://example.com/a.css' because it violates the following Content Security Policy directive: \"style-src 'self'\".",
    "This document requires 'TrustedHTML' assignment.",
    "This document requires 'TrustedScriptURL' assignment.",
    "This document requires 'TrustedScriptURL' assignment and no 'default' policy for 'TrustedScriptURL' has been defined.",
    "Uncaught TypeError: Failed to set the 'src' property on 'HTMLScriptElement': This document requires 'TrustedScriptURL' assignment.",
    "This document requires 'TrustedScript' assignment.",
    // Blink's wording for eval under require-trusted-types-for alone.
    "Evaluating a string as JavaScript violates this document's Trusted Type assignment requirements.",
    "Uncaught TypeError: Failed to set the 'innerHTML' property on 'Element': This document requires 'TrustedHTML' assignment.",
    'Refused to create a TrustedTypePolicy named \'app\' because it violates the following Content Security Policy directive: "trusted-types".',
  ];
  for (const text of violations) {
    it(`flags: ${text.slice(0, 60)}`, () => {
      assert.equal(isPolicyViolation(text), true);
    });
  }

  const others = [
    'Failed to load resource: net::ERR_FILE_NOT_FOUND',
    'Uncaught TypeError: Cannot read properties of null (reading "id")',
    'dropped malformed message of type tabs',
    '',
  ];
  for (const text of others) {
    it(`passes: ${JSON.stringify(text)}`, () => {
      assert.equal(isPolicyViolation(text), false);
    });
  }
});

describe('check_shell.mjs', () => {
  function run(args) {
    return spawnSync(process.execPath, [SCRIPT, ...args], { encoding: 'utf8' });
  }

  function withFile(test) {
    const dir = mkdtempSync(join(tmpdir(), 'check_shell_test.'));
    try {
      const file = join(dir, 'present');
      writeFileSync(file, '');
      test(dir, file);
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  }

  it('says the browser build is missing', () => {
    withFile((dir, client) => {
      const chrome = join(dir, 'out/Linux/chrome');
      const result = run(['--chrome', chrome, '--client', client]);
      assert.notEqual(result.status, 0);
      assert.match(result.stderr, /no browser build/);
      assert.ok(result.stderr.includes(chrome), result.stderr);
    });
  });

  it('says the client is missing', () => {
    withFile((dir, chrome) => {
      const client = join(dir, 'libphi_client.so');
      const result = run(['--chrome', chrome, '--client', client]);
      assert.notEqual(result.status, 0);
      assert.match(result.stderr, /no client/);
      assert.ok(result.stderr.includes(client), result.stderr);
    });
  });
});

describe('SCENARIOS', () => {
  it('checks the shell page, the overlay and the onboarding page', () => {
    const urls = Object.values(SCENARIOS).flatMap((scenario) => scenario.urls);
    assert.deepEqual(urls.sort(), [
      'chrome://phi-shell/',
      'chrome://phi-shell/onboarding.html',
      'chrome://phi-shell/overlay.html',
    ]);
  });

  it('has a readiness test for every page it opens', () => {
    for (const scenario of Object.values(SCENARIOS)) {
      assert.equal(scenario.ready.length, scenario.urls.length);
    }
  });

  it('starts the Phi window with the skip switch and the onboarding as a first run', () => {
    assert.deepEqual(SCENARIOS.phi.args, ['--skip-onboarding']);
    assert.deepEqual(SCENARIOS.onboarding.args, []);
  });
});
