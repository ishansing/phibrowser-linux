// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useEffectEvent, useId, useRef, useState } from 'react';
import type {
  ProfileSummary,
  SettingsHost,
  SettingsSpace,
  UrlRule,
  UrlRuleKind,
  UrlRuleTouch,
} from './host';
import { t } from './i18n';

/** The generic Incognito target (Mac incognitoRuleTargetId, SpaceManager.swift:380). */
const INCOGNITO_TARGET = 'space.incognito';
/** The Kiosk target (Mac kioskRuleTargetId): only on a greyed rule. */
const KIOSK_TARGET = '__phi_kiosk__';
/** The target menu's "Ask every time" (Mac askSpaceTag, SpaceURLRulesEditor.swift:56). */
const ASK = '__phi_ask__';

/** The kinds Linux offers, in Mac's order (:504-531, without App). */
const OFFERED_KINDS: readonly UrlRuleKind[] = ['domain_suffix', 'domain', 'domain_contains', 'url'];

const KIND_LABELS: Readonly<Record<UrlRuleKind, string>> = {
  domain_suffix: t('sidebar.urlRulesEditor.matchType.domainSuffix'),
  domain: t('sidebar.urlRulesEditor.matchType.domain'),
  domain_contains: t('sidebar.urlRulesEditor.matchType.domainContains'),
  url: t('sidebar.urlRulesEditor.matchType.url'),
  app: t('sidebar.urlRulesEditor.matchType.app'),
};

const PLACEHOLDERS: Readonly<Record<UrlRuleKind, string>> = {
  domain_suffix: t('sidebar.urlRulesEditor.matchValue.domainSuffixPlaceholder'),
  domain: t('sidebar.urlRulesEditor.matchValue.domainPlaceholder'),
  domain_contains: t('sidebar.urlRulesEditor.matchValue.domainContainsPlaceholder'),
  url: t('sidebar.urlRulesEditor.matchValue.urlPlaceholder'),
  app: '',
};

/** The order of the touched words in a Save. */
const TOUCH_ORDER: readonly UrlRuleTouch[] = ['value', 'kind', 'ask', 'target'];

interface Row {
  /** The list key: the stored id, or one of this editor's own. */
  readonly key: string;
  /** The stored rule's id; "" for a row added here. */
  readonly id: string;
  readonly kind: UrlRuleKind;
  readonly value: string;
  readonly spaceId: string;
  readonly ask: boolean;
  readonly locked: boolean;
  readonly touched: readonly UrlRuleTouch[];
}

interface Target {
  readonly id: string;
  readonly title: string;
}

/**
 * What a rule may target (Mac ruleTargetSpaces, :120-123): every stored Space
 * (never an Incognito or agent Space: the state lists none) as "Space --
 * Profile" (:1250-1261: the profile's name, else its id; the Space's name
 * alone when that is empty), and the one generic Incognito. No Kiosk.
 */
function targetsOf(
  spaces: readonly SettingsSpace[],
  profiles: readonly ProfileSummary[],
): readonly Target[] {
  return [
    ...spaces.map((space) => {
      const profile = profiles.find((p) => p.id === space.profileId)?.name ?? space.profileId;
      return {
        id: space.id,
        title: profile === '' ? space.name : `${space.name} \u2014 ${profile}`,
      };
    }),
    { id: INCOGNITO_TARGET, title: t('spaces.builtIn.incognito.routingTargetName') },
  ];
}

function touch(row: Row, ...words: readonly UrlRuleTouch[]): readonly UrlRuleTouch[] {
  return TOUCH_ORDER.filter((word) => row.touched.includes(word) || words.includes(word));
}

let counter = 0;
function newKey(): string {
  counter += 1;
  return `new-${String(counter)}`;
}

function TrashIcon() {
  return (
    <svg viewBox="0 0 16 16" width="14" height="14" aria-hidden="true">
      <path
        d="M3 4.5h10M6.5 4.5V3h3v1.5M4.5 4.5l.7 8.5h5.6l.7-8.5"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
    </svg>
  );
}

/**
 * One rule (Mac RuleCellView, :1100-1135): the kind, the value with the
 * kind's placeholder and the delete button; under them, right-aligned, "Open
 * in" and the target menu (:1138-1186). A greyed rule (App or Kiosk)
 * shows what it is and offers nothing to change.
 */
function RuleRow({
  row,
  targets,
  focusOnMount,
  onChange,
  onRemove,
}: {
  readonly row: Row;
  readonly targets: readonly Target[];
  readonly focusOnMount: boolean;
  readonly onChange: (row: Row) => void;
  readonly onRemove: () => void;
}) {
  const openInId = useId();
  const value = useRef<HTMLInputElement>(null);
  useEffect(() => {
    if (focusOnMount) value.current?.focus();
  }, [focusOnMount]);
  const kinds = row.kind === 'app' ? [...OFFERED_KINDS, 'app' as const] : OFFERED_KINDS;
  const known = targets.some((target) => target.id === row.spaceId);
  return (
    <div role="group" className="url-rule" aria-disabled={row.locked ? 'true' : undefined}>
      <div className="url-rule-line">
        <select
          className="popup url-rule-kind"
          aria-label={t('linux.urlRulesEditor.matchTypeLabel')}
          value={row.kind}
          disabled={row.locked}
          onChange={(event) => {
            const kind = OFFERED_KINDS.find((k) => k === event.target.value);
            if (kind) onChange({ ...row, kind, touched: touch(row, 'kind') });
          }}
        >
          {kinds.map((kind) => (
            <option key={kind} value={kind}>
              {KIND_LABELS[kind]}
            </option>
          ))}
        </select>
        <input
          ref={value}
          type="text"
          className="url-rule-value"
          aria-label={KIND_LABELS[row.kind]}
          placeholder={PLACEHOLDERS[row.kind]}
          spellCheck={false}
          value={row.value}
          disabled={row.locked}
          onChange={(event) => {
            onChange({ ...row, value: event.target.value, touched: touch(row, 'value') });
          }}
        />
        <button
          type="button"
          className="url-rule-remove"
          aria-label={t('sidebar.urlRulesEditor.removeRuleButton.tooltip')}
          title={t('sidebar.urlRulesEditor.removeRuleButton.tooltip')}
          disabled={row.locked}
          onClick={onRemove}
        >
          <TrashIcon />
        </button>
      </div>
      <div className="url-rule-line url-rule-target-line">
        <span id={openInId} className="url-rule-open-in">
          {t('sidebar.urlRulesEditor.targetSpaceLabel')}
        </span>
        <select
          className="popup url-rule-target"
          aria-labelledby={openInId}
          value={row.ask ? ASK : row.spaceId}
          disabled={row.locked}
          onChange={(event) => {
            // :928-941: "Ask every time" sets the flag and keeps the target;
            // a target clears the flag.
            const picked = event.target.value;
            onChange(
              picked === ASK
                ? { ...row, ask: true, touched: touch(row, 'ask') }
                : { ...row, ask: false, spaceId: picked, touched: touch(row, 'ask', 'target') },
            );
          }}
        >
          {!known && row.spaceId === KIOSK_TARGET && (
            <option value={KIOSK_TARGET}>{t('sidebar.urlRulesEditor.target.kioskOption')}</option>
          )}
          {!known && row.spaceId !== KIOSK_TARGET && !row.ask && (
            // :1174-1186: kept as it is, saved back untouched.
            <option value={row.spaceId} disabled>
              {t('sidebar.urlRulesEditor.target.unavailablePlaceholder')}
            </option>
          )}
          {targets.map((target) => (
            <option key={target.id} value={target.id}>
              {target.title}
            </option>
          ))}
          <hr />
          <option value={ASK}>{t('sidebar.urlRulesEditor.target.askEveryTimeOption')}</option>
        </select>
      </div>
    </div>
  );
}

/**
 * The URL rules editor (Mac URLRulesEditor,
 * SpaceURLRulesEditor.swift), a layer of the settings window where
 * Mac opens a window. The rows are the store's rules as the editor opened
 * (later states do not change them; nothing else writes rules); the
 * targets follow the state. Save sends every row with the controls the user
 * touched and the stored rows deleted here; the client works out what to
 * write (Mac computeEditSet) and answers: saved closes the layer, failed keeps
 * it with the user's rows and says so. Cancel and Escape close it and write
 * nothing; Return saves unless a button or a menu has the keyboard (Mac's
 * default button, :150-154).
 */
export function UrlRulesEditor({
  host,
  rules,
  spaces,
  profiles,
  onClose,
}: {
  readonly host: SettingsHost;
  readonly rules: readonly UrlRule[];
  readonly spaces: readonly SettingsSpace[];
  readonly profiles: readonly ProfileSummary[];
  readonly onClose: () => void;
}) {
  const titleId = useId();
  const subtitleId = useId();
  const dialog = useRef<HTMLDivElement>(null);
  const [rows, setRows] = useState<readonly Row[]>(() =>
    rules.map((rule) => ({
      key: rule.id,
      id: rule.id,
      kind: rule.kind,
      value: rule.value,
      spaceId: rule.spaceId,
      ask: rule.ask,
      locked: rule.locked,
      touched: [],
    })),
  );
  const [removed, setRemoved] = useState<readonly string[]>([]);
  const [added, setAdded] = useState<string | null>(null);
  const [waiting, setWaiting] = useState(false);
  const [failed, setFailed] = useState(false);
  const targets = targetsOf(spaces, profiles);

  useEffect(() => {
    dialog.current?.focus();
  }, []);

  // The answer to this editor's own Save: every state the client sends is
  // looked at while it waits, so none is missed.
  useEffect(() => {
    if (!waiting) return undefined;
    return host.subscribe(() => {
      const result = host.getState().urlRulesResult;
      if (result === 'saved') {
        onClose();
      } else if (result === 'failed') {
        setWaiting(false);
        setFailed(true);
      }
    });
  }, [waiting, host, onClose]);

  const save = () => {
    if (waiting) return;
    setFailed(false);
    setWaiting(true);
    host.saveUrlRules(
      rows.map((row) => ({
        id: row.id,
        kind: row.kind,
        value: row.value,
        spaceId: row.spaceId,
        ask: row.ask,
        touched: row.touched,
      })),
      removed,
    );
  };
  const onReturn = useEffectEvent(save);

  // Caught before the window's own Escape, which closes the window.
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.isComposing) return;
      if (event.key === 'Escape') {
        event.preventDefault();
        onClose();
        return;
      }
      if (event.key !== 'Enter') return;
      const target = event.target;
      if (target instanceof Element && target.closest('button, select, textarea')) return;
      event.preventDefault();
      onReturn();
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onClose]);

  const addRule = () => {
    const first = targets[0];
    if (!first) return;
    // :302-307, :668-677: Domain suffix, the first target, no ask.
    const key = newKey();
    setRows([
      ...rows,
      {
        key,
        id: '',
        kind: 'domain_suffix',
        value: '',
        spaceId: first.id,
        ask: false,
        locked: false,
        touched: [],
      },
    ]);
    setAdded(key);
  };

  return (
    <div className="scrim">
      <div
        ref={dialog}
        className="dialog url-rules-dialog"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={subtitleId}
        tabIndex={-1}
      >
        <div className="url-rules-head">
          <h2 id={titleId} className="dialog-title url-rules-title">
            {t('sidebar.urlRulesEditor.title')}
          </h2>
          <p id={subtitleId} className="url-rules-subtitle">
            {t('sidebar.urlRulesEditor.subtitle')}
          </p>
        </div>
        <div className="url-rules-list">
          {rows.length === 0 ? (
            <div className="url-rules-empty">
              <p className="url-rules-empty-title">{t('sidebar.urlRulesEditor.emptyTitle')}</p>
              <p className="url-rules-empty-hint">{t('sidebar.urlRulesEditor.emptyHint')}</p>
            </div>
          ) : (
            rows.map((row) => (
              <RuleRow
                key={row.key}
                row={row}
                targets={targets}
                focusOnMount={row.key === added}
                onChange={(next) => {
                  setRows(rows.map((r) => (r.key === row.key ? next : r)));
                }}
                onRemove={() => {
                  setRows(rows.filter((r) => r.key !== row.key));
                  if (row.id !== '') setRemoved([...removed, row.id]);
                }}
              />
            ))
          )}
        </div>
        <div className="url-rules-foot">
          <button
            type="button"
            className="button url-rules-add"
            disabled={targets.length === 0 || waiting}
            onClick={addRule}
          >
            {t('sidebar.urlRulesEditor.addRuleButton')}
          </button>
          {failed && (
            <p role="alert" className="url-rules-error">
              {t('linux.urlRulesEditor.saveFailed')}
            </p>
          )}
          <span className="url-rules-spacer" />
          <button type="button" className="button url-rules-cancel" onClick={onClose}>
            {t('sidebar.urlRulesEditor.cancelButton')}
          </button>
          <button
            type="button"
            className="button primary url-rules-save"
            disabled={waiting}
            onClick={save}
          >
            {t('sidebar.urlRulesEditor.saveButton')}
          </button>
        </div>
      </div>
    </div>
  );
}
