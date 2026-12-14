// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { Fragment, useEffect, useState, useSyncExternalStore } from 'react';
import type { AboutHost, AboutLink } from './host';
import { t, tParts } from './i18n';

// Shown until the client's about_state brings the product name: a product
// name, not a text to translate (Mac takes it from the bundle,
// AboutView.swift:13-14, with "Phi" as its fallback).
const APP_NAME = 'Phi';

interface LinkProps {
  readonly host: AboutHost;
  readonly link: AboutLink;
  readonly children: string;
}

/** A link of the acknowledgement sentence: the client opens it in a tab of a Phi window. */
function SentenceLink({ host, link, children }: LinkProps) {
  return (
    <button
      type="button"
      role="link"
      className="link"
      onClick={() => {
        host.openLink(link);
      }}
    >
      {children}
    </button>
  );
}

/**
 * Mac's About view without the draggable conch (AboutView.swift:80-130): the
 * name, the version rows, the copyright line and the acknowledgement
 * sentence with its three links.
 */
export function AboutApp({ host }: { readonly host: AboutHost }) {
  const state = useSyncExternalStore(host.subscribe, host.getState);
  const [engine, setEngine] = useState<string | null | undefined>(undefined);

  useEffect(() => {
    let current = true;
    void host.engineVersion().then((version) => {
      if (current) setEngine(version);
    });
    return () => {
      current = false;
    };
  }, [host]);

  // Escape closes the window (the client does); Ctrl+W reaches the client as
  // a key of its own.
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.defaultPrevented) return;
      event.preventDefault();
      host.close();
    };
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('keydown', onKey);
    };
  }, [host]);

  return (
    <main className="about">
      <h1 className="name">{state?.name ?? APP_NAME}</h1>
      <div className="versions">
        {state && <p>{t('about.versionLabel', state.version, state.build)}</p>}
        {engine !== undefined && (
          <p>
            {t('about.chromiumVersionLabel', engine ?? t('linux.about.chromiumVersionUnknown'))}
          </p>
        )}
      </div>
      <p className="copyright">{t('about.copyrightNotice', new Date().getFullYear())}</p>
      <p className="acknowledgements" data-testid="acknowledgements">
        {/* Mac's one sentence with the three links at its positions
            (AboutView.swift:78-118). */}
        {tParts('about.acknowledgements.text', [
          <SentenceLink key="chromium" host={host} link="chromium">
            {t('about.acknowledgements.chromiumProjectLink')}
          </SentenceLink>,
          <SentenceLink key="source" host={host} link="source">
            {t('about.acknowledgements.chromiumSourceLink')}
          </SentenceLink>,
          <SentenceLink key="credits" host={host} link="credits">
            {t('about.acknowledgements.otherOpenSourceLink')}
          </SentenceLink>,
        ]).map((part, index) => (
          <Fragment key={index}>{part}</Fragment>
        ))}
      </p>
    </main>
  );
}
