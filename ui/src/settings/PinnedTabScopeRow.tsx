// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId, useRef, useState } from 'react';
import { ConfirmDelete } from './ConfirmDelete';
import { PIN_SCOPES, type PinScope } from './host';
import { t } from './i18n';

/** Mac PinnedTabScope.allCases (LocalStore+PinnedTabScope.swift:9-12), narrowest first. */
const SCOPES = PIN_SCOPES;

const NAME: Readonly<Record<PinScope, string>> = {
  space: t('settings.spaces.pinnedTabScope.spaceOption'),
  profile: t('settings.spaces.pinnedTabScope.profileOption'),
  app: t('settings.spaces.pinnedTabScope.appOption'),
};

const DESCRIPTION: Readonly<Record<PinScope, string>> = {
  space: t('settings.spaces.pinnedTabScope.spaceDescription'),
  profile: t('settings.spaces.pinnedTabScope.profileDescription'),
  app: t('settings.spaces.pinnedTabScope.appDescription'),
};

/**
 * The Spaces pane's "Pinned tab scope" row (Mac
 * SpacesSettingsView.swift:479-531): the title and the sentence for the value
 * shown on the left, the picker on the right. A choice shows at once and asks
 * first (:567-599); Cancel puts the picker back. Confirmed, the picker is
 * disabled until the client answers (`answers` counts the answers the window
 * has had); the answer's state brings the store's scope, and a failure's
 * notice is the window's.
 */
export function PinnedTabScopeRow({
  scope,
  answers,
  disabled = false,
  onChange,
}: {
  /** The store's scope, as the client last said. */
  readonly scope: PinScope;
  /** How many answers to a change the window has had: a new one ends the wait. */
  readonly answers: number;
  /** No change can be asked for now. */
  readonly disabled?: boolean;
  readonly onChange: (scope: PinScope) => void;
}) {
  const titleId = useId();
  const descriptionId = useId();
  const select = useRef<HTMLSelectElement>(null);
  // The value being confirmed, and the one sent and not answered yet.
  const [asked, setAsked] = useState<PinScope | null>(null);
  const [waiting, setWaiting] = useState<PinScope | null>(null);
  const [seenAnswers, setSeenAnswers] = useState(answers);
  if (answers !== seenAnswers) {
    setSeenAnswers(answers);
    setWaiting(null);
  }
  const shown = asked ?? waiting ?? scope;
  // Mac :580: against the scope the store has, not the picker's.
  const narrowing = asked !== null && SCOPES.indexOf(asked) < SCOPES.indexOf(scope);
  const end = () => {
    setAsked(null);
    select.current?.focus();
  };

  return (
    <div className="pin-scope-row">
      <div className="pin-scope-text">
        <span id={titleId} className="pin-scope-title">
          {t('settings.spaces.pinnedTabScope.title')}
        </span>
        <span id={descriptionId} className="hint">
          {DESCRIPTION[shown]}
        </span>
      </div>
      <select
        ref={select}
        className="popup pin-scope-picker"
        aria-labelledby={titleId}
        aria-describedby={descriptionId}
        value={shown}
        disabled={disabled || waiting !== null}
        onChange={(event) => {
          const value = SCOPES.find((s) => s === event.target.value);
          // Mac :568-569: the value it has asks nothing.
          if (value !== undefined && value !== scope) setAsked(value);
        }}
      >
        {SCOPES.map((value) => (
          <option key={value} value={value}>
            {NAME[value]}
          </option>
        ))}
      </select>
      {asked !== null && (
        <ConfirmDelete
          title={t('settings.spaces.pinnedTabScopeConfirmation.title')}
          message={
            narrowing
              ? t('settings.spaces.pinnedTabScopeConfirmation.narrowingMessage')
              : t('settings.spaces.pinnedTabScopeConfirmation.broadeningMessage')
          }
          deleteLabel={t('settings.spaces.pinnedTabScopeConfirmation.confirmButton')}
          cancelLabel={t('settings.spaces.pinnedTabScopeConfirmation.cancelButton')}
          danger={false}
          onCancel={end}
          onDelete={() => {
            setWaiting(asked);
            end();
            onChange(asked);
          }}
        />
      )}
    </div>
  );
}
