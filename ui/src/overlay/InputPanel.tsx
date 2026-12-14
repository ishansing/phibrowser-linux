// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useRef, useState, type KeyboardEvent } from 'react';
import type { OpenInputMessage, OverlayBridge } from '../bridge';
import { CloseIcon, GlobeIcon, MagnifierIcon } from '../app/icons';
import { PageIcon } from '../app/PageIcon';
import { sanitizePaste } from './addressText';
import { t } from './i18n';
import {
  applyResults,
  acceptKeyword,
  canAcceptWithSpace,
  clearList,
  completionFor,
  engineColor,
  keywordHint,
  initialList,
  listHeight,
  selectNext,
  selectPrevious,
  shownTextFor,
  SWITCH_HINT,
  type Engine,
  type OmniboxRow,
  preventInlineFor,
  queryFor,
  readResults,
  startQuery,
} from './omnibox';

/**
 * What a submit carries besides the text: a suggestion row (`line`, and
 * `switchTab` to switch to the tab that has its page open), or a keyword
 * search (`keyword`; `site`: open the engine's site, an engine row was picked).
 */
export type Pick =
  | { readonly line: number; readonly switchTab: boolean }
  | { readonly keyword: string; readonly site?: boolean };

/** Mac OmniBoxViewController.swift:89: the input row is 57 high. */
const INPUT_ROW_HEIGHT = 57;

interface InputPanelProps {
  readonly panel: OpenInputMessage;
  /** Where this page's own top left is in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** Where the panel asks for suggestions and hears the result sets. */
  readonly bridge: OverlayBridge;
  /** `pick`: see Pick. */
  readonly onSubmit: (text: string, pick?: Pick) => void;
  /** 'key': Ctrl+W or Ctrl+L typed in the row. */
  readonly onDismiss: (reason: 'escape' | 'key') => void;
}

/**
 * The address bar's input panel (Mac OmniBoxViewController without
 * suggestions): one input row, 57 high (:89), modal for its Phi window. The
 * text is selected when it opens. Enter submits (not while an input method is
 * composing, OmniBoxTextField.swift:253), Escape closes, a press outside
 * closes and is not passed on.
 */
export function InputPanel({ panel, origin, bridge, onSubmit, onDismiss }: InputPanelProps) {
  const field = useRef<HTMLInputElement | null>(null);
  const [text, setText] = useState(panel.text);
  const focused = useRef(false);
  const [list, setList] = useState(initialList);
  // What the user has typed (a completion is not typed) and how much of the
  // field was selected before the change that is being read.
  const typed = useRef(panel.text);
  const selected = useRef(panel.text.length);
  const querying = useRef(false);
  // The completion appended to the typed text and selected: where it is in
  // the field, null for none. A completion is not typed: `typed` is without it.
  const completion = useRef<{ start: number; end: number } | null>(null);
  // False after a change that deleted text: the next query's completion is left out.
  const allowInline = useRef(true);
  const composing = useRef(false);
  // The next text set by the panel is selected whole (Mac selectToEnd after a chip is chosen or left).
  const selectWhole = useRef(false);
  // The engine chosen by Tab or Space: the chip. While it shows, the text is the search terms.
  const [engine, setEngine] = useState<Engine | null>(null);
  const hint = engine === null ? keywordHint(list, list.query ?? '') : null;
  const hintKeyword = hint?.keyword ?? null;
  const withSpace = canAcceptWithSpace(list, list.query ?? '', panel.keywordSpace);

  useEffect(
    () =>
      bridge.subscribe((message) => {
        if (message.type !== 'omnibox_results' || message.id !== panel.id) return;
        const read = readResults(message.json);
        if (!read) return;
        setList((current) => applyResults(current, read.input, read.rows));
      }),
    [bridge, panel.id],
  );

  // What the field shows for the list: the arrowed pick's text, or the typed
  // text with the default row's completion (Mac updateSelectIndex).
  useEffect(() => {
    const base = typed.current;
    const shown = shownTextFor(list, base);
    const inline = composing.current
      ? ''
      : completionFor(list, base, allowInline.current && hintKeyword === null);
    const value = shown === base && inline !== '' ? base + inline : shown;
    const hadCompletion = completion.current !== null;
    completion.current = inline === '' ? null : { start: base.length, end: value.length };
    if (list.manual || inline !== '' || hadCompletion) setText(value);
  }, [list, hintKeyword]);

  // The box's height, for the client: the overlay is that box and nothing
  // else, so a press outside it is the page's (Mac's backdrop owns the
  // box only). Said when it changes, not for the bare row.
  const boxHeight = INPUT_ROW_HEIGHT + listHeight(list.rows.length);
  const saidHeight = useRef(INPUT_ROW_HEIGHT);
  useEffect(() => {
    if (saidHeight.current === boxHeight) return;
    saidHeight.current = boxHeight;
    bridge.send({ type: 'input_size', id: panel.id, height: boxHeight });
  }, [bridge, panel.id, boxHeight]);

  // The completion is selected, so that typing goes on over it.
  useLayoutEffect(() => {
    if (selectWhole.current) {
      selectWhole.current = false;
      field.current?.select();
      return;
    }
    const at = completion.current;
    if (at && field.current?.value.length === at.end) {
      field.current.setSelectionRange(at.start, at.end);
    }
  }, [text]);

  /** Moving the caret off the completion accepts it (Mac: originalText = what is shown). */
  const accept = () => {
    if (completion.current === null) return;
    typed.current = field.current?.value ?? typed.current;
    completion.current = null;
  };

  /** Opens the picked row, or submits the text when there is none for what is typed. */
  const submit = (value: string, ctrl: boolean, index = list.selected) => {
    const row = list.rows[index];
    if (engine !== null) {
      if (value.trim() !== '') onSubmit(value, { keyword: engine.keyword });
      return;
    }
    if (row?.engineSelect && list.answered === queryFor(typed.current)) {
      onSubmit(typed.current.trim(), { keyword: row.keyword, site: true });
      return;
    }
    if (row !== undefined && list.answered !== null && list.answered === queryFor(typed.current)) {
      onSubmit(value, { line: row.line, switchTab: ctrl && row.hasTabMatch });
    } else {
      onSubmit(value);
    }
  };

  /** Tab or Space chose an engine: the chip, the rest of the text as the query (Mac acceptKeywordSearch). */
  const chooseEngine = (): boolean => {
    const chosen = acceptKeyword(list, list.query ?? '');
    if (!chosen) return false;
    if (querying.current) {
      querying.current = false;
      bridge.send({ type: 'omnibox_stop', id: panel.id });
    }
    typed.current = chosen.query;
    selected.current = 0;
    completion.current = null;
    setEngine(chosen.engine);
    setList(clearList);
    selectWhole.current = true;
    setText(chosen.query);
    return true;
  };

  /** The user changed the text to `next`: the query follows it (Mac handleInputChanged). */
  const changed = (next: string, chip = engine !== null) => {
    // The selected completion is not a selection the user made.
    const prevent = preventInlineFor(
      typed.current,
      next,
      completion.current ? 0 : selected.current,
    );
    typed.current = next;
    selected.current = 0;
    completion.current = null;
    allowInline.current = !prevent;
    setText(next);
    if (chip) return; // Search terms: no suggestions (Mac handleInputChanged).
    const query = queryFor(next);
    if (query === null) {
      if (querying.current) {
        querying.current = false;
        bridge.send({ type: 'omnibox_stop', id: panel.id });
      }
      setList(clearList);
      return;
    }
    querying.current = true;
    setList((current) => startQuery(current, query));
    bridge.send({ type: 'omnibox_query', id: panel.id, text: query, prevent_inline: prevent });
  };

  useLayoutEffect(() => {
    if (focused.current) return;
    focused.current = true;
    field.current?.focus();
    field.current?.select();
  }, []);

  const onKeyDown = (event: KeyboardEvent<HTMLInputElement>) => {
    if (event.nativeEvent.isComposing) return;
    if (event.key === 'Escape') {
      event.preventDefault();
      onDismiss('escape');
    } else if (event.key === 'Enter') {
      event.preventDefault();
      submit(event.currentTarget.value, event.ctrlKey);
    } else if (event.key === 'Tab' && !event.shiftKey && !event.ctrlKey && !event.altKey) {
      if (chooseEngine()) event.preventDefault();
    } else if (
      event.key === ' ' &&
      !event.ctrlKey &&
      !event.altKey &&
      !event.metaKey &&
      engine === null &&
      withSpace &&
      event.currentTarget.selectionStart === event.currentTarget.value.length &&
      event.currentTarget.selectionEnd === event.currentTarget.value.length
    ) {
      if (chooseEngine()) event.preventDefault();
    } else if (event.key === 'Backspace' && engine !== null && event.currentTarget.value === '') {
      event.preventDefault();
      setEngine(null);
      changed(engine.keyword, false);
      selectWhole.current = true;
    } else if (['ArrowRight', 'ArrowLeft', 'End', 'Home'].includes(event.key)) {
      accept();
    } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      if (list.rows.length === 0) return;
      event.preventDefault();
      setList(event.key === 'ArrowDown' ? selectNext(list) : selectPrevious(list));
    } else if (
      event.ctrlKey &&
      !event.shiftKey &&
      !event.altKey &&
      (event.key.toLowerCase() === 'w' || event.key.toLowerCase() === 'l')
    ) {
      event.preventDefault();
      onDismiss('key');
    }
  };

  return (
    <>
      {/* eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions */}
      <div
        className="input-panel"
        role="dialog"
        aria-modal="true"
        // Where the box is in the client area: the overlay page starts at the
        // box, so only this says it (the real-binary steps read it).
        data-client-x={panel.x}
        data-client-y={panel.y}
        style={{ left: panel.x - origin.x, top: panel.y - origin.y, width: panel.width }}
        // A press on the box that is not on the input (its border, a gap) must
        // not leave the page without a focused element: the input keeps the
        // keyboard (Mac's panel is not a first responder either).
        onMouseDown={(event) => {
          if (event.target !== field.current) event.preventDefault();
        }}
      >
        <div className="input-panel-row">
          {/* The selected row's icon; a magnifier in keyword search and with no row (Mac :392-394, :440-443). */}
          <RowIcon row={engine ? null : (list.rows[list.selected] ?? null)} lead />
          {engine ? (
            <span
              className="omni-chip"
              style={{ background: engineColor(engine.keyword) ?? 'var(--accent)' }}
            >
              {engine.name}
            </span>
          ) : null}
          <input
            ref={field}
            className="input-panel-field"
            type="text"
            aria-label={t('linux.omnibox.addressLabel')}
            placeholder={
              engine ? t('addressBar.keywordSearch.queryPlaceholder') : panel.placeholder
            }
            spellCheck={false}
            autoComplete="off"
            value={text}
            onSelect={(event) => {
              const input = event.currentTarget;
              selected.current = (input.selectionEnd ?? 0) - (input.selectionStart ?? 0);
            }}
            onCompositionStart={() => {
              composing.current = true;
            }}
            onCompositionEnd={() => {
              composing.current = false;
              // The committed text may be completed now: look at the rows again.
              setList((current) => ({ ...current }));
            }}
            onChange={(event) => {
              composing.current = (event.nativeEvent as InputEvent).isComposing;
              changed(event.target.value);
            }}
            onPaste={(event) => {
              const pasted = event.clipboardData.getData('text');
              event.preventDefault();
              const input = event.currentTarget;
              const start = input.selectionStart ?? input.value.length;
              const end = input.selectionEnd ?? start;
              const insert = sanitizePaste(pasted);
              changed(input.value.slice(0, start) + insert + input.value.slice(end));
              const caret = start + insert.length;
              requestAnimationFrame(() => {
                input.setSelectionRange(caret, caret);
              });
            }}
            onKeyDown={onKeyDown}
          />
          {hint ? (
            <span className="omni-keyword-hint">
              {withSpace
                ? t('addressBar.keywordSearch.tabOrSpaceHint', hint.name)
                : t('addressBar.keywordSearch.tabHint', hint.name)}
            </span>
          ) : null}
        </div>
        {list.rows.length > 0 ? (
          <div
            className="omni-list"
            role="listbox"
            aria-label={t('linux.omnibox.suggestionsLabel')}
            style={{ height: listHeight(list.rows.length) }}
          >
            {list.rows.map((row, index) => (
              <SuggestionRow
                key={row.line}
                row={row}
                picked={index === list.selected}
                onOpen={(ctrl) => {
                  submit(row.fill === '' ? typed.current : row.fill, ctrl, index);
                }}
                onDelete={() => {
                  bridge.send({ type: 'omnibox_delete', id: panel.id, line: row.line });
                }}
              />
            ))}
          </div>
        ) : null}
      </div>
    </>
  );
}

function RowIcon({
  row,
  lead = false,
}: {
  readonly row: OmniboxRow | null;
  /** The icon at the left of the input row, not of a suggestion row. */
  readonly lead?: boolean;
}) {
  // No row: a magnifier (Mac OmniBoxViewController.swift:57-64, :442).
  const icon = row?.icon ?? 'search';
  return (
    <span className={lead ? 'input-panel-icon' : 'omni-icon'} data-icon={icon}>
      {icon === 'search' ? (
        <MagnifierIcon size={16} />
      ) : icon === 'history' ? (
        <PageIcon url={row?.pageUrl ?? ''} size={16} />
      ) : (
        <GlobeIcon size={16} />
      )}
    </span>
  );
}

/** One suggestion: an icon, the title, " - " and the subtitle, and the switch hint (Mac OmniBoxSuggestionCellView.swift:252-297). */
function SuggestionRow({
  row,
  picked,
  onOpen,
  onDelete,
}: {
  readonly row: OmniboxRow;
  readonly picked: boolean;
  readonly onOpen: (ctrl: boolean) => void;
  readonly onDelete: () => void;
}) {
  return (
    // A press must not take the keyboard from the input (Mac's table does not);
    // the rows are driven by the input's keys, as a listbox of a combobox is.
    // eslint-disable-next-line jsx-a11y/click-events-have-key-events, jsx-a11y/interactive-supports-focus
    <div
      className="omni-row"
      role="option"
      aria-selected={picked}
      onMouseDown={(event) => {
        event.preventDefault();
      }}
      onClick={(event) => {
        onOpen(event.ctrlKey);
      }}
    >
      <RowIcon row={row} />
      <span className="omni-title">{row.title}</span>
      {row.subtitle === '' ? null : <span className="omni-subtitle">{` - ${row.subtitle}`}</span>}
      {row.hasTabMatch ? <span className="omni-hint">{SWITCH_HINT}</span> : null}
      {row.deletable ? (
        <button
          type="button"
          className="omni-delete"
          aria-label={t('linux.omnibox.removeSuggestionButton')}
          tabIndex={-1}
          onClick={(event) => {
            event.stopPropagation();
            onDelete();
          }}
        >
          <CloseIcon />
        </button>
      ) : null}
    </div>
  );
}
