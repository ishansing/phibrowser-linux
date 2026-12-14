// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useId, useLayoutEffect, useRef, useState, type KeyboardEvent } from 'react';
import type { OpenEditorMessage } from '../bridge';
import { PageIcon } from '../app/PageIcon';

// One level of the folder choice's indentation: options take no padding in the
// native list, so non-breaking spaces (Mac indents by indentationLevel).
const INDENT = '\u00a0\u00a0\u00a0';

// The value of the folder choice's last entry, "New Folder...": never a folder's id (those are
// guids, and "" for the root). It is not a choice: it opens the new folder page (Mac EV:1072-1083).
const NEW_FOLDER = '\u0001new-folder';

interface EditorProps {
  readonly editor: OpenEditorMessage;
  /**
   * Save: every pane's name and address, trimmed, in the order of the panes, the chosen folder's
   * id when the editor has a folder choice, and the trimmed name of a folder to make when it came
   * from the new folder page.
   */
  readonly onSave: (
    panes: readonly { name: string; url: string }[],
    folder?: string,
    newFolder?: string,
  ) => void;
  /** Cancel and Escape: the client changes nothing. */
  readonly onDismiss: () => void;
}

/**
 * The editor of a pinned tab (Mac EditPinnedTabView.swift),
 * centred over a scrim like the dialogs: modal for its Phi
 * window, so a press on the scrim does nothing. A header (the page's favicon,
 * the title and the subtitle, EV:425-448), a name and an address field per pane
 * with their labels above them (EV:559-600), and Cancel and Save on the right
 * (EV:764-810). Save is disabled while a required field is blank after trimming
 * (EV:812-837); Return presses it only then, Escape is Cancel. The keyboard
 * starts in the first name field (EV:868-873) with its text selected, and Tab
 * stays inside. Every text comes from the client. A bookmark's editor has a
 * folder choice under the fields (EV:670-690, :1029-1063):
 * a native select, which opens its list inside the overlay window and brings
 * its own keys; entries are indented by depth. The choice can end with "New Folder..."
 * (EV:1049-1056): choosing it leaves the choice where it was and shows, in place of the
 * editor's page, a page that names the folder (EV:875-946: Cancel and Escape go back with the
 * editor's fields kept; Save is disabled while the name is blank and answers once with the fields,
 * the choice and the name; the editor's own required fields are not asked, EV:936).
 */
export function Editor({ editor, onSave, onDismiss }: EditorProps) {
  const titleId = useId();
  const subtitleId = useId();
  const fieldId = useId();
  const panelRef = useRef<HTMLDivElement | null>(null);
  const firstRef = useRef<HTMLInputElement | null>(null);
  const [panes, setPanes] = useState(() =>
    editor.panes.map((pane) => ({ name: pane.name, url: pane.url })),
  );
  const [folder, setFolder] = useState(editor.folder);
  const [creating, setCreating] = useState(false);
  const [newName, setNewName] = useState('');
  const focused = useRef(false);
  const folderRef = useRef<HTMLSelectElement | null>(null);
  const newNameRef = useRef<HTMLInputElement | null>(null);
  const wasCreating = useRef(false);
  const newFolder = editor.newFolder;

  useLayoutEffect(() => {
    if (focused.current) return;
    focused.current = true;
    const first = firstRef.current;
    if (!first) return;
    first.focus();
    first.select();
  }, []);

  // The new folder page's field takes the keyboard when it is drawn (EV:420-425; Mac waits 0.05 s,
  // here there is no timer); coming back, the choice that opened it does.
  useLayoutEffect(() => {
    if (creating) {
      wasCreating.current = true;
      newNameRef.current?.focus();
    } else if (wasCreating.current) {
      wasCreating.current = false;
      folderRef.current?.focus();
    }
  }, [creating]);

  const canSave = editor.panes.every(
    (pane, index) =>
      (!pane.nameRequired || (panes[index]?.name ?? '').trim() !== '') &&
      (!pane.urlRequired || (panes[index]?.url ?? '').trim() !== ''),
  );

  const save = () => {
    if (!canSave) return;
    const trimmed = panes.map((pane) => ({ name: pane.name.trim(), url: pane.url.trim() }));
    if (editor.folders && folder !== undefined) onSave(trimmed, folder);
    else onSave(trimmed);
  };

  const canCreate = newName.trim() !== '';

  const saveNew = () => {
    if (!canCreate || folder === undefined) return;
    onSave(
      panes.map((pane) => ({ name: pane.name.trim(), url: pane.url.trim() })),
      folder,
      newName.trim(),
    );
  };

  const back = () => {
    setCreating(false);
    setNewName('');
  };

  const edit = (index: number, key: 'name' | 'url', value: string) => {
    setPanes((current) =>
      current.map((pane, at) => (at === index ? { ...pane, [key]: value } : pane)),
    );
  };

  const onKeyDown = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.nativeEvent.isComposing) return;
    if (event.key === 'Escape') {
      event.preventDefault();
      event.stopPropagation();
      if (creating) back();
      else onDismiss();
    } else if (event.key === 'Enter') {
      // On a button, Enter is that button's own click.
      if (event.target instanceof HTMLButtonElement) return;
      event.preventDefault();
      if (creating) saveNew();
      else save();
    } else if (event.key === 'Tab') {
      const controls = Array.from(
        panelRef.current?.querySelectorAll<HTMLElement>('input, select, button:not(:disabled)') ??
          [],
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
        // Modal: only the controls take a press; elsewhere the focus stays
        // (as the dialogs).
        if (
          !(event.target instanceof Element) ||
          !event.target.closest('input, select, button, label')
        ) {
          event.preventDefault();
        }
      }}
    >
      <div
        ref={panelRef}
        className="dialog editor"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={subtitleId}
      >
        {creating && newFolder ? (
          <>
            <div className="editor-header">
              <div className="editor-heading">
                <h2 id={titleId} className="editor-title">
                  {newFolder.title}
                </h2>
                <p id={subtitleId} className="editor-subtitle">
                  {newFolder.subtitle}
                </p>
              </div>
            </div>
            <div className="editor-fields">
              <div className="editor-pane">
                <label className="editor-label" htmlFor={`${fieldId}-new-folder`}>
                  {newFolder.label}
                </label>
                <input
                  ref={newNameRef}
                  id={`${fieldId}-new-folder`}
                  className="dialog-field editor-field"
                  type="text"
                  value={newName}
                  placeholder={newFolder.placeholder}
                  onChange={(event) => {
                    setNewName(event.target.value);
                  }}
                />
              </div>
            </div>
            <div className="dialog-actions">
              <button type="button" className="dialog-button" data-kind="secondary" onClick={back}>
                {editor.cancel}
              </button>
              <button
                type="button"
                className="dialog-button"
                data-kind="primary"
                data-default="true"
                disabled={!canCreate}
                onClick={saveNew}
              >
                {editor.save}
              </button>
            </div>
          </>
        ) : (
          <>
            <div className="editor-header">
              {editor.iconUrl === '' ? null : (
                <div className="editor-icon">
                  <PageIcon url={editor.iconUrl} size={56} />
                </div>
              )}
              <div className="editor-heading">
                <h2 id={titleId} className="editor-title">
                  {editor.title}
                </h2>
                <p id={subtitleId} className="editor-subtitle">
                  {editor.subtitle}
                </p>
              </div>
            </div>
            <div className="editor-fields">
              {editor.panes.map((pane, index) => (
                <div key={index} className="editor-pane">
                  <label className="editor-label" htmlFor={`${fieldId}-${String(index)}-name`}>
                    {pane.nameLabel}
                  </label>
                  <input
                    ref={index === 0 ? firstRef : undefined}
                    id={`${fieldId}-${String(index)}-name`}
                    className="dialog-field editor-field"
                    type="text"
                    value={panes[index]?.name ?? ''}
                    placeholder={pane.namePlaceholder}
                    onChange={(event) => {
                      edit(index, 'name', event.target.value);
                    }}
                  />
                  <label className="editor-label" htmlFor={`${fieldId}-${String(index)}-url`}>
                    {pane.urlLabel}
                  </label>
                  <input
                    id={`${fieldId}-${String(index)}-url`}
                    className="dialog-field editor-field"
                    type="text"
                    spellCheck={false}
                    value={panes[index]?.url ?? ''}
                    placeholder={pane.urlPlaceholder}
                    onChange={(event) => {
                      edit(index, 'url', event.target.value);
                    }}
                  />
                </div>
              ))}
              {editor.folders ? (
                <div className="editor-pane">
                  <label className="editor-label" htmlFor={`${fieldId}-folder`}>
                    {editor.folderLabel}
                  </label>
                  <select
                    ref={folderRef}
                    id={`${fieldId}-folder`}
                    className="dialog-field editor-field editor-folder"
                    value={folder}
                    onChange={(event) => {
                      if (newFolder && event.target.value === NEW_FOLDER) {
                        // Not a choice: the select goes back to its entry (the value is
                        // controlled) and the folder's page opens (EV:1072-1083, :684-686).
                        setNewName('');
                        setCreating(true);
                        return;
                      }
                      setFolder(event.target.value);
                    }}
                  >
                    {editor.folders.map((entry) => (
                      <option key={entry.id} value={entry.id}>
                        {INDENT.repeat(entry.depth) + entry.text}
                      </option>
                    ))}
                    {newFolder ? (
                      <>
                        <hr />
                        <option value={NEW_FOLDER}>{newFolder.entry}</option>
                      </>
                    ) : null}
                  </select>
                </div>
              ) : null}
            </div>
            <div className="dialog-actions">
              <button
                type="button"
                className="dialog-button"
                data-kind="secondary"
                onClick={onDismiss}
              >
                {editor.cancel}
              </button>
              <button
                type="button"
                className="dialog-button"
                data-kind="primary"
                data-default="true"
                disabled={!canSave}
                onClick={save}
              >
                {editor.save}
              </button>
            </div>
          </>
        )}
      </div>
    </div>
  );
}
