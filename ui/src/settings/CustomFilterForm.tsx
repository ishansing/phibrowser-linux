// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useEffectEvent, useId, useRef, useState } from 'react';
import type { SettingsHost } from './host';
import { t } from './i18n';
import { wrapTab } from './wrap-tab';

// The line numbers in this file are of Mac's ContentBlockingCustomFilterSheet.swift.

/** Mac's examples in the empty fields, which it does not translate (:73-74, :87). */
const ADDRESS_EXAMPLE = 'https://example.com/filters.txt';
const RULES_EXAMPLE = '||example.com^\n@@||allowed.example^';

type Kind = 'url' | 'rules';
const KINDS: readonly { readonly kind: Kind; readonly label: string }[] = [
  { kind: 'url', label: t('settings.privacy.contentBlocking.customFilter.kind.url') },
  { kind: 'rules', label: t('settings.privacy.contentBlocking.customFilter.kind.rules') },
];

/**
 * A whole http or https address (:31-36). The slashes and the host are looked
 * for in the text: the parser here would add them, Mac's does not.
 */
function isFullAddress(address: string): boolean {
  return /^https?:\/\/[^/?#:]/i.test(address) && URL.canParse(address);
}

/**
 * The form "Custom filter" (:46-148), a layer over the rule set sheet: a name
 * and either an address or the rules themselves. From the first press of Add on its checks are shown and follow
 * what is typed (:97, :121). Add waits for the client's answer under this
 * ask's token: added closes the form, refused shows the reason as it is until
 * the next press (:132-147). Return is Add's except in the text area and on a
 * button; Escape and Cancel close the form at any time, also while an add is
 * out, which then goes on without it (:105-112).
 */
export function CustomFilterForm({
  host,
  profileId,
  onClose,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly onClose: () => void;
}) {
  const id = useId();
  const nameField = useRef<HTMLInputElement>(null);
  const [kind, setKind] = useState<Kind>('url');
  const [name, setName] = useState('');
  const [address, setAddress] = useState('');
  const [rules, setRules] = useState('');
  const [attempted, setAttempted] = useState(false);
  // The token of the ask that is out; null while none is.
  const [asked, setAsked] = useState<string | null>(null);
  const [refusal, setRefusal] = useState<string | null>(null);

  // The first thing that is missing (:26-43).
  const missing = (): string | null => {
    if (name.trim() === '') return t('settings.privacy.contentBlocking.customFilter.error.name');
    if (kind === 'url') {
      return isFullAddress(address.trim())
        ? null
        : t('settings.privacy.contentBlocking.customFilter.error.url');
    }
    return rules.trim() === ''
      ? t('settings.privacy.contentBlocking.customFilter.error.rules')
      : null;
  };
  const message = refusal ?? (attempted ? missing() : null);

  useEffect(() => {
    nameField.current?.focus();
  }, []);

  // The answer is taken in the state that brings it: a later one may carry
  // the answer to an ask of an earlier form instead.
  const onState = useEffectEvent(() => {
    const answer = host.getState().contentBlockingAdd;
    if (asked === null || answer?.request !== asked) return;
    if (answer.ok) {
      onClose();
      return;
    }
    setAsked(null);
    setRefusal(answer.error);
  });
  useEffect(
    () =>
      host.subscribe(() => {
        onState();
      }),
    [host],
  );

  const add = () => {
    if (asked !== null) return;
    setAttempted(true);
    setRefusal(null);
    if (missing() !== null) return;
    const request = crypto.randomUUID();
    setAsked(request);
    host.addContentBlockingCustomList(
      profileId,
      request,
      name.trim(),
      kind === 'url' ? { url: address.trim() } : { rules },
    );
  };

  const dialog = useRef<HTMLDivElement>(null);

  // The sheet's own keys rest while the form is open.
  const onKey = useEffectEvent((event: KeyboardEvent) => {
    if (event.isComposing) {
      // The input method's key, not the window's Escape either.
      event.stopPropagation();
      return;
    }
    if (event.key === 'Escape') {
      event.preventDefault();
      if (!event.repeat) onClose();
      return;
    }
    wrapTab(event, dialog.current);
    if (event.key !== 'Enter') return;
    if (event.target instanceof Element && event.target.closest('button, textarea')) return;
    event.preventDefault();
    // Not the Return still held down that opened the form.
    if (!event.repeat) add();
  });
  useEffect(() => {
    const listener = (event: KeyboardEvent) => {
      onKey(event);
    };
    document.addEventListener('keydown', listener, true);
    return () => {
      document.removeEventListener('keydown', listener, true);
    };
  }, []);

  return (
    <div className="scrim rule-set-scrim">
      <div
        ref={dialog}
        className="dialog custom-filter-dialog"
        role="dialog"
        aria-modal="true"
        aria-labelledby={`${id}-title`}
      >
        <h2 id={`${id}-title`} className="rule-set-heading">
          {t('settings.privacy.contentBlocking.customFilter.title')}
        </h2>
        <div className="custom-filter-kinds" role="radiogroup" aria-labelledby={`${id}-title`}>
          {KINDS.map((choice) => (
            <label key={choice.kind}>
              <input
                type="radio"
                name={`${id}-kind`}
                checked={kind === choice.kind}
                onChange={() => {
                  setKind(choice.kind);
                }}
              />
              {choice.label}
            </label>
          ))}
        </div>
        <label className="custom-filter-field">
          {t('settings.privacy.contentBlocking.customFilter.name')}
          <input
            ref={nameField}
            type="text"
            className="text-field"
            placeholder={t('settings.privacy.contentBlocking.customFilter.namePlaceholder')}
            value={name}
            onChange={(event) => {
              setName(event.target.value);
            }}
          />
        </label>
        {kind === 'url' ? (
          <label key="url" className="custom-filter-field">
            {t('settings.privacy.contentBlocking.customFilter.url')}
            <input
              type="text"
              className="text-field"
              placeholder={ADDRESS_EXAMPLE}
              spellCheck={false}
              value={address}
              onChange={(event) => {
                setAddress(event.target.value);
              }}
            />
          </label>
        ) : (
          <label key="rules" className="custom-filter-field custom-filter-rules">
            {t('settings.privacy.contentBlocking.customFilter.rules')}
            <textarea
              className="text-field"
              placeholder={RULES_EXAMPLE}
              spellCheck={false}
              value={rules}
              onChange={(event) => {
                setRules(event.target.value);
              }}
            />
          </label>
        )}
        {message !== null && (
          <p className="custom-filter-error" role="alert">
            {message}
          </p>
        )}
        <div className="custom-filter-foot">
          <button type="button" className="button" onClick={onClose}>
            {t('settings.privacy.contentBlocking.customFilter.cancel')}
          </button>
          <button type="button" className="button primary" disabled={asked !== null} onClick={add}>
            {t('settings.privacy.contentBlocking.customFilter.add')}
          </button>
        </div>
      </div>
    </div>
  );
}
