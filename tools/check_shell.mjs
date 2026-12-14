#!/usr/bin/env node
// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// Shell page check: opens the shell page and the overlay page, and then the
// onboarding page, in the framework's real browser with a real client and
// fails on any Content Security Policy or Trusted Types violation in their
// consoles. The first browser starts with --skip-onboarding (a Phi window);
// the second is a first run (the onboarding window).
//
//   node tools/check_shell.mjs --chrome <framework build dir>/chrome --client <libphi_client.so>
//
// The browser runs headless in a fresh profile and loads the client with
// --phi-client, so the pages run under the policy the framework gives
// chrome://phi-shell/, not the dev server's. The consoles are read over the
// DevTools protocol (Log, Runtime). As a smoke test it also waits for the
// shell page to be ready and to list tabs, which the client sends only after
// the page said 'ready'. Exit status 0 means no violation and the smoke test
// passed; anything else prints why. build-client.py --check-shell builds the
// client and runs this. Tests: tools/check_shell_test.mjs.

import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, realpathSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const SHELL_URL = 'chrome://phi-shell/';
const OVERLAY_URL = 'chrome://phi-shell/overlay.html';
const ONBOARDING_URL = 'chrome://phi-shell/onboarding.html';

/**
 * What each start shows and when its pages are ready. The Phi window start
 * lists tabs (the client sends them after the page said 'ready'); the first
 * run draws the login page's buttons.
 */
export const SCENARIOS = {
  phi: {
    args: ['--skip-onboarding'],
    what: 'the shell page and the overlay',
    urls: [SHELL_URL, OVERLAY_URL],
    ready: [
      "document.readyState === 'complete' && " +
        "document.querySelectorAll('.tab-list [role=tab]').length > 0",
      "document.readyState === 'complete'",
    ],
  },
  onboarding: {
    args: [],
    what: 'the onboarding page',
    urls: [ONBOARDING_URL],
    ready: [
      "document.readyState === 'complete' && " +
        "document.querySelectorAll('.actions button').length > 0",
    ],
  },
};
// How long late messages get after the smoke test passed.
const SETTLE_MS = 1500;
// The whole check, from starting the browser to the end of the settling.
const TIMEOUT_MS = 30000;

/** Whether a console message reports a CSP or Trusted Types violation. */
export function isPolicyViolation(text) {
  // "Trusted Type" with a space: Blink's message for eval under Trusted Types.
  return /Content Security Policy|Trusted ?(Type|HTML|Script)/.test(text);
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

class CheckError extends Error {}

/** A DevTools session on one page that records its console. */
async function attach(target) {
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    ws.onopen = resolve;
    ws.onerror = () => reject(new CheckError(`cannot attach to ${target.url}`));
  });
  const messages = [];
  const pending = new Map();
  let nextId = 0;
  ws.onmessage = (event) => {
    const message = JSON.parse(event.data);
    if (message.id) {
      pending.get(message.id)?.(message);
      pending.delete(message.id);
      return;
    }
    const { method, params } = message;
    if (method === 'Log.entryAdded') {
      messages.push(params.entry.text);
    } else if (method === 'Runtime.consoleAPICalled') {
      messages.push(params.args.map((arg) => arg.value ?? arg.description ?? '').join(' '));
    } else if (method === 'Runtime.exceptionThrown') {
      const details = params.exceptionDetails;
      messages.push(details.exception?.description ?? details.text);
    }
  };
  const call = (method, params = {}) =>
    new Promise((resolve) => {
      const id = ++nextId;
      pending.set(id, resolve);
      ws.send(JSON.stringify({ id, method, params }));
    });
  const evaluate = async (expression) => {
    const reply = await call('Runtime.evaluate', { expression, returnByValue: true });
    const error = reply.error?.message ?? reply.result?.exceptionDetails?.text;
    if (error) {
      throw new Error(error);
    }
    return reply.result.result.value;
  };
  // Both replay what the page logged before the session started.
  await call('Log.enable');
  await call('Runtime.enable');
  return { url: target.url, messages, evaluate, close: () => ws.close() };
}

/** Ends the process group |pid| leads; returns once no member is left. */
async function stopGroup(pid) {
  const signal = (name) => {
    try {
      process.kill(-pid, name);
      return true;
    } catch {
      return false; // ESRCH: the group is empty.
    }
  };
  signal('SIGTERM');
  const deadline = Date.now() + 5000;
  while (signal(0)) {
    if (Date.now() > deadline) {
      signal('SIGKILL');
    }
    await sleep(100);
  }
}

async function check({ chrome, client }, scenario) {
  const profile = mkdtempSync(join(tmpdir(), 'phi-check-shell.'));
  let stderr = '';
  const browser = spawn(
    chrome,
    [
      '--headless',
      `--user-data-dir=${profile}`,
      '--remote-debugging-port=0',
      `--phi-client=${client}`,
      '--no-first-run',
      '--no-default-browser-check',
      ...scenario.args,
    ],
    // Its own process group, so that cleanup can wait for every child.
    { stdio: ['ignore', 'ignore', 'pipe'], detached: true },
  );
  browser.stderr.on('data', (chunk) => (stderr += chunk));
  const exited = new Promise((resolve) => {
    browser.on('exit', (code, signal) => resolve(signal ?? `status ${code}`));
    browser.on('error', (error) => resolve(error.message)); // Not started.
  });
  const sessions = [];
  // One deadline for the whole check: a step that hangs (a DevTools call
  // that never answers) fails it as surely as one that never succeeds.
  let waitingFor = 'the browser';
  let lastError = '';
  let timer;
  let stopped = false;
  const poll = async (what, probe) => {
    waitingFor = what;
    lastError = '';
    while (!stopped) {
      try {
        const value = await probe();
        if (value) {
          return value;
        }
      } catch (error) {
        lastError = error.message;
      }
      await sleep(100);
    }
    throw new CheckError('stopped');
  };
  try {
    const died = exited.then((how) => {
      throw new CheckError(`the browser exited (${how}) before the check finished`);
    });
    const timedOut = new Promise((resolve, reject) => {
      timer = setTimeout(() => {
        const last = lastError ? ` (last error: ${lastError})` : '';
        reject(new CheckError(`timed out after ${TIMEOUT_MS} ms waiting for ${waitingFor}${last}`));
      }, TIMEOUT_MS);
    });
    const run = async () => {
      const port = await poll(
        'the DevTools port',
        async () => readFileSync(join(profile, 'DevToolsActivePort'), 'utf8').split('\n')[0],
      );
      const pages = await poll(scenario.what, async () => {
        const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
        const found = scenario.urls.map((url) =>
          targets.find((t) => t.type === 'page' && t.url === url),
        );
        return found.every(Boolean) && found;
      });
      waitingFor = 'DevTools sessions on the pages';
      for (const page of pages) {
        sessions.push(await attach(page));
      }
      for (const [index, session] of sessions.entries()) {
        await poll(`${session.url} to be ready`, () => session.evaluate(scenario.ready[index]));
      }
      await sleep(SETTLE_MS);
    };
    await Promise.race([run(), died, timedOut]);
    return sessions.flatMap((s) =>
      s.messages.filter(isPolicyViolation).map((text) => `${s.url}: ${text}`),
    );
  } catch (error) {
    if (error instanceof CheckError && stderr) {
      error.message += `\nbrowser stderr (last lines):\n${stderr.split('\n').slice(-20).join('\n')}`;
    }
    throw error;
  } finally {
    stopped = true;
    clearTimeout(timer);
    sessions.forEach((s) => s.close());
    await stopGroup(browser.pid);
    rmSync(profile, { recursive: true, force: true });
  }
}

async function main() {
  const { values } = parseArgs({
    options: {
      chrome: { type: 'string' },
      client: { type: 'string' },
    },
  });
  const fail = (message) => {
    process.stderr.write(`check-shell: ${message}\n`);
    process.exit(1);
  };
  if (!values.chrome || !values.client) {
    fail('usage: check_shell.mjs --chrome <framework build dir>/chrome --client <libphi_client.so>');
  }
  if (!existsSync(values.chrome)) {
    fail(`no browser build at ${values.chrome}; build chrome in the framework checkout's x64 build directory first`);
  }
  if (!existsSync(values.client)) {
    fail(`no client at ${values.client}; build it with build-client.py first`);
  }
  const violations = [];
  try {
    for (const scenario of Object.values(SCENARIOS)) {
      violations.push(...(await check({ chrome: values.chrome, client: values.client }, scenario)));
    }
  } catch (error) {
    fail(error instanceof CheckError ? error.message : error.stack);
  }
  if (violations.length) {
    fail(
      `${violations.length} CSP or Trusted Types violation(s):\n` +
        violations.map((v) => `  ${v.replaceAll('\n', '\n    ')}`).join('\n') +
        '\nThe page must not use inline script, eval or HTML strings ' +
        '(ui/eslint.config.js lists the patterns).',
    );
  }
}

if (process.argv[1] && realpathSync(process.argv[1]) === fileURLToPath(import.meta.url)) {
  await main();
}
