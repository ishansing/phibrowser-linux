// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the address bar and its input panel show and accept as text. Mac:
// OmniBoxViewModel.swift:380-421 (prefill), URLProcessor.swift:79-83
// (phi brand; the phi:// to chrome:// turn is the client's, linux_shell_address.cc), OmniBoxTextField.swift:344-357 (paste folds line breaks).
// Windows phi_omnibox_session.h:125-160 (javascript: stripped from pasted text).

/** The address shown for a page: "" for the new-tab page and about:blank, phi:// for chrome://. */
export function displayAddress(url: string): string {
  const lower = url.toLowerCase();
  if (
    lower === 'about:blank' ||
    lower === 'chrome://newtab' ||
    lower.startsWith('chrome://newtab/') ||
    lower === 'chrome://new-tab-page' ||
    lower.startsWith('chrome://new-tab-page/')
  ) {
    return '';
  }
  return lower.startsWith('chrome://') ? `phi://${url.slice('chrome://'.length)}` : url;
}

/**
 * What the sidebar's address bar shows: only the domain, as
 * Mac's Performance layout. Mac SideAddressBar.swift:481-491 (the new-tab page
 * shows nothing) and URLProcessor.displayName (URLProcessor.swift:65-77): the
 * URL's host without a leading "www."; no port, user, path or query; the
 * whole text when it has no host (about:blank, file:, data:, view-source:, not
 * a URL); "" for chrome-extension:. An internal page shows its host
 * ("settings" for chrome://settings): Mac does not map it to phi://.
 */
export function displayDomain(url: string): string {
  const lower = url.toLowerCase();
  if (
    url === '' ||
    lower.startsWith('phi://newtab') ||
    (displayAddress(url) === '' && lower !== 'about:blank')
  ) {
    return '';
  }
  let host = '';
  try {
    host = new URL(url).hostname;
  } catch {
    return url;
  }
  if (host === '') return url;
  if (lower.startsWith('chrome-extension:')) return '';
  // Swift's URL.host has no brackets round an IPv6 address.
  if (host.startsWith('[') && host.endsWith(']')) host = host.slice(1, -1);
  return host.startsWith('www.') ? host.slice(4) : host;
}

const URL_PARTS = /^[A-Za-z][A-Za-z0-9+.-]*:\/\/([^/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$/;

/**
 * What the Balanced bar shows with "Always Show URL Path" on (Mac
 * WebContentAddressBar.swift:112-157, formattedDisplayText and
 * displayURLWithoutScheme): the address without its scheme, host without a leading "www.", then
 * the port, path, query and fragment as written; chrome:// is phi:// (URLProcessor.swift:79-83)
 * and so loses its scheme too; an address with no host but a "://" loses scheme and a leading
 * "www." (:138-145); anything else stays. Every trailing "/" goes while more than one character
 * is left (:147-157). Nothing for no address and the new-tab page (:118-120; about:blank is
 * not one for Mac and stays). Not Mac's reader-page rule (:114).
 */
export function displayPath(url: string): string {
  const lower = url.toLowerCase();
  if (
    url === '' ||
    lower.startsWith('phi://newtab') ||
    (displayAddress(url) === '' && lower !== 'about:blank')
  ) {
    return '';
  }
  const branded = url.startsWith('chrome://') ? `phi://${url.slice('chrome://'.length)}` : url;
  const parts = URL_PARTS.exec(branded);
  const authority = parts?.[1] ?? '';
  const at = authority.lastIndexOf('@');
  let hostPort = at === -1 ? authority : authority.slice(at + 1);
  let port = '';
  const colon = /:(\d+)$/.exec(hostPort);
  if (colon) {
    port = colon[0];
    hostPort = hostPort.slice(0, colon.index);
  }
  let shown = branded;
  if (parts && hostPort !== '') {
    // Swift's URL.host has no brackets round an IPv6 address.
    const host =
      hostPort.startsWith('[') && hostPort.endsWith(']') ? hostPort.slice(1, -1) : hostPort;
    shown = `${host.startsWith('www.') ? host.slice(4) : host}${port}${parts[2] ?? ''}${parts[3] ?? ''}${parts[4] ?? ''}`;
  } else {
    const scheme = branded.indexOf('://');
    if (scheme !== -1) {
      const rest = branded.slice(scheme + 3);
      shown = rest.startsWith('www.') ? rest.slice(4) : rest;
    }
  }
  let end = shown.length;
  while (end > 1 && shown[end - 1] === '/') end -= 1;
  return shown.slice(0, end);
}

const SCHEME = 'javascript:';

function isBlankOrControl(code: number): boolean {
  return (
    code <= 0x20 ||
    code === 0x7f ||
    code === 0xa0 ||
    code === 0x3000 ||
    (code >= 0x2000 && code <= 0x200b) ||
    code === 0xfeff
  );
}

/** Skips blanks, control characters and any number of leading "javascript:" (case-blind). */
function stripJavascript(text: string): string {
  let i = 0;
  let found = false;
  while (i < text.length) {
    if (isBlankOrControl(text.charCodeAt(i))) {
      i += 1;
    } else if (text.slice(i, i + SCHEME.length).toLowerCase() === SCHEME) {
      found = true;
      i += SCHEME.length;
    } else {
      break;
    }
  }
  return found ? text.slice(i) : text;
}

/** Pasted text: line breaks become spaces, a leading javascript: goes. */
export function sanitizePaste(text: string): string {
  return stripJavascript(text.replace(/\r\n|\n|\r/g, ' '));
}
