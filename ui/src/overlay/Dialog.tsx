// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId, useLayoutEffect, useRef, useState, type KeyboardEvent } from 'react';
import type { DialogButtonData, OpenDialogMessage } from '../bridge';
import { findTheme } from '../app/themes';

interface DialogProps {
  readonly dialog: OpenDialogMessage;
  /**
   * `text` is the field's text, undefined for a dialog without a field; `checked` the
   * checkbox's state, undefined for a dialog without one.
   */
  readonly onButton: (
    button: string,
    text: string | undefined,
    checked: boolean | undefined,
  ) => void;
  /** Escape is Cancel; the client decides what that means for this dialog. */
  readonly onDismiss: (reason: 'escape') => void;
}

/** The look of a button: Mac's alert roles (PhiAlert.swift:426-480). */
function kindOf(button: DialogButtonData): 'primary' | 'destructive' | 'secondary' {
  if (button.destructive) return 'destructive';
  return button.isDefault ? 'primary' : 'secondary';
}

/**
 * A confirmation or text-input dialog, centred over a scrim:
 * modal for its Phi window, so a press on the scrim does nothing. Enter
 * presses the default button, Escape cancels, Tab cycles inside. The look is
 * Mac's alert (PhiAlert.swift:8-30 size and padding, :182-215 the buttons on
 * the right, the default last). ARIA: role alertdialog, labelled by the
 * title and described by the body.
 */
export function Dialog({ dialog, onButton, onDismiss }: DialogProps) {
  const titleId = useId();
  const bodyId = useId();
  const panelRef = useRef<HTMLDivElement | null>(null);
  const fieldRef = useRef<HTMLInputElement | null>(null);
  const [text, setText] = useState(dialog.field?.value ?? '');
  const [checked, setChecked] = useState(false);
  const defaultButton = dialog.buttons.find((button) => button.isDefault);
  const focused = useRef(false);

  // The keyboard goes into the dialog when it opens: the field, else the
  // default button, else the first one. Once: a later rendering must not
  // steal the focus from where the user moved it.
  useLayoutEffect(() => {
    if (focused.current) return;
    focused.current = true;
    const field = fieldRef.current;
    if (field) {
      field.focus();
      if (dialog.field?.selectAll ?? true) field.select();
      else field.setSelectionRange(field.value.length, field.value.length);
      return;
    }
    const buttons = panelRef.current?.querySelectorAll<HTMLButtonElement>('button');
    const wanted = defaultButton ? dialog.buttons.indexOf(defaultButton) : 0;
    buttons?.[wanted]?.focus();
  }, [dialog.buttons, dialog.field, defaultButton]);

  // The Space's theme colours the default non-destructive button, both
  // appearances; the stylesheet picks (Mac PhiAlert: the current Space's theme).
  const accent =
    dialog.theme === null
      ? undefined
      : ({
          '--dialog-accent-light': findTheme(dialog.theme).themeColor.light,
          '--dialog-accent-dark': findTheme(dialog.theme).themeColor.dark,
        } as React.CSSProperties);

  const answer = (button: string) => {
    onButton(button, dialog.field ? text : undefined, dialog.checkbox ? checked : undefined);
  };

  const onKeyDown = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.nativeEvent.isComposing) return;
    if (event.key === 'Escape') {
      event.preventDefault();
      event.stopPropagation();
      onDismiss('escape');
    } else if (event.key === 'Enter') {
      // On a button, Enter is that button's own click.
      if (event.target instanceof HTMLButtonElement) return;
      event.preventDefault();
      if (defaultButton) answer(defaultButton.id);
    } else if (event.key === 'Tab') {
      const controls = Array.from(
        panelRef.current?.querySelectorAll<HTMLElement>('input, button:not(:disabled)') ?? [],
      );
      const first = controls[0];
      const last = controls.at(-1);
      if (!first || !last) return;
      if (event.shiftKey && document.activeElement === first) {
        event.preventDefault();
        last.focus();
      } else if (!event.shiftKey && document.activeElement === last) {
        event.preventDefault();
        first.focus();
      }
    }
  };

  return (
    <div
      className="dialog-scrim"
      role="presentation"
      onKeyDown={onKeyDown}
      onPointerDown={(event) => {
        // Modal: a press on the scrim or on the card's own text does nothing,
        // and the focus stays (a press on a non-focusable element would move
        // it to the body, where Enter and Escape reach nothing). Only
        // the controls take a press.
        if (!(event.target instanceof Element) || !event.target.closest('input, button, label')) {
          event.preventDefault();
        }
      }}
    >
      <div
        ref={panelRef}
        className="dialog"
        role="alertdialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={dialog.body === '' ? undefined : bodyId}
        style={accent}
      >
        <h2 id={titleId} className="dialog-title">
          {dialog.title}
        </h2>
        {dialog.body === '' ? null : (
          <p id={bodyId} className="dialog-body">
            {dialog.body}
          </p>
        )}
        {dialog.field ? (
          <input
            ref={fieldRef}
            className="dialog-field"
            type="text"
            value={text}
            placeholder={dialog.field.placeholder}
            aria-labelledby={titleId}
            onChange={(event) => {
              setText(event.target.value);
            }}
          />
        ) : null}
        {dialog.checkbox ? (
          <label className="dialog-checkbox">
            <input
              type="checkbox"
              checked={checked}
              onChange={(event) => {
                setChecked(event.target.checked);
              }}
            />
            {dialog.checkbox.label}
          </label>
        ) : null}
        <div className="dialog-actions">
          {dialog.buttons.map((button) => (
            <button
              key={button.id}
              type="button"
              className="dialog-button"
              data-kind={kindOf(button)}
              data-default={button.isDefault ? 'true' : undefined}
              onClick={() => {
                answer(button.id);
              }}
            >
              {button.label}
            </button>
          ))}
        </div>
      </div>
    </div>
  );
}
