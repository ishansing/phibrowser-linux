// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { EditorPaneData, OpenEditorMessage } from '../bridge';
import { Editor } from './Editor';

// Mac EditPinnedTabView.swift in the .pin mode (EV:502, :551, :739, the
// placeholders of titlePlaceholder; the buttons :786, :795).
const PANE: EditorPaneData = {
  name: 'Work',
  url: 'http://127.0.0.1:8000/a.html',
  nameLabel: 'Name',
  urlLabel: 'URL',
  namePlaceholder: 'Tab Name',
  urlPlaceholder: 'https://example.com',
  nameRequired: true,
  urlRequired: true,
};

function setup(overrides: Partial<OpenEditorMessage> = {}) {
  const editor: OpenEditorMessage = {
    type: 'open_editor',
    id: 26,
    iconUrl: 'http://127.0.0.1:8000/a.html',
    title: 'Edit Pinned Tab',
    subtitle: 'Edit the name and address for this pinned tab.',
    panes: [PANE],
    cancel: 'Cancel',
    save: 'Save',
    ...overrides,
  };
  const onSave =
    vi.fn<
      (panes: readonly { name: string; url: string }[], folder?: string, newFolder?: string) => void
    >();
  const onDismiss = vi.fn<() => void>();
  const view = render(<Editor editor={editor} onSave={onSave} onDismiss={onDismiss} />);
  return { ...view, onSave, onDismiss };
}

const nameField = () => screen.getByLabelText<HTMLInputElement>('Name');
const urlField = () => screen.getByLabelText<HTMLInputElement>('URL');
const save = () => screen.getByRole<HTMLButtonElement>('button', { name: 'Save' });
const cancel = () => screen.getByRole<HTMLButtonElement>('button', { name: 'Cancel' });
const type = (field: HTMLInputElement, value: string) => {
  fireEvent.change(field, { target: { value } });
};

describe('Editor structure', () => {
  it('is a modal dialog named by its title and described by its subtitle', () => {
    setup();
    const dialog = screen.getByRole('dialog', { name: 'Edit Pinned Tab' });
    expect(dialog.getAttribute('aria-modal')).toBe('true');
    expect(dialog.getAttribute('aria-describedby')).toBe(
      screen.getByText('Edit the name and address for this pinned tab.').id,
    );
  });

  it('shows each field with its label, value and placeholder, then Cancel and Save', () => {
    setup();
    expect(nameField().value).toBe('Work');
    expect(nameField().placeholder).toBe('Tab Name');
    expect(urlField().value).toBe('http://127.0.0.1:8000/a.html');
    expect(urlField().placeholder).toBe('https://example.com');
    expect(screen.getAllByRole('button').map((button) => button.textContent)).toEqual([
      'Cancel',
      'Save',
    ]);
  });

  it("shows the favicon of the header's page, and none without one", () => {
    const first = setup();
    expect(first.container.querySelector('.editor-icon img')?.getAttribute('src')).toContain(
      encodeURIComponent('http://127.0.0.1:8000/a.html'),
    );
    first.unmount();
    const second = setup({ iconUrl: '' });
    expect(second.container.querySelector('.editor-icon')).toBeNull();
  });

  it('shows every pane in order', () => {
    setup({
      panes: [
        { ...PANE, nameLabel: 'Left Name', urlLabel: 'Left URL' },
        { ...PANE, name: 'B', nameLabel: 'Right Name', urlLabel: 'Right URL' },
      ],
    });
    expect(
      screen
        .getAllByRole<HTMLInputElement>('textbox')
        .map((field) => field.labels?.[0]?.textContent),
    ).toEqual(['Left Name', 'Left URL', 'Right Name', 'Right URL']);
    expect(screen.getByLabelText<HTMLInputElement>('Right Name').value).toBe('B');
  });
});

describe('Editor focus', () => {
  it('starts in the first name field with its text selected', () => {
    setup();
    expect(document.activeElement).toBe(nameField());
    expect(nameField().selectionStart).toBe(0);
    expect(nameField().selectionEnd).toBe(4);
  });

  it('cycles Tab and Shift+Tab inside the editor', () => {
    setup();
    const tab = (shift: boolean) =>
      fireEvent.keyDown(document.activeElement!, { key: 'Tab', shiftKey: shift });
    save().focus();
    tab(false); // Last -> first.
    expect(document.activeElement).toBe(nameField());
    tab(true); // First -> last.
    expect(document.activeElement).toBe(save());
  });

  it('ends the cycle on Cancel while Save is disabled', () => {
    setup();
    type(urlField(), '');
    cancel().focus();
    fireEvent.keyDown(cancel(), { key: 'Tab' });
    expect(document.activeElement).toBe(nameField());
    fireEvent.keyDown(nameField(), { key: 'Tab', shiftKey: true });
    expect(document.activeElement).toBe(cancel());
  });

  it('keeps the focus when the scrim or its text is pressed', () => {
    setup();
    const scrim = document.querySelector('.dialog-scrim')!;
    const press = new MouseEvent('pointerdown', { bubbles: true, cancelable: true });
    scrim.dispatchEvent(press);
    expect(press.defaultPrevented).toBe(true);
    const title = screen.getByText('Edit Pinned Tab');
    const onTitle = new MouseEvent('pointerdown', { bubbles: true, cancelable: true });
    title.dispatchEvent(onTitle);
    expect(onTitle.defaultPrevented).toBe(true);
    const onField = new MouseEvent('pointerdown', { bubbles: true, cancelable: true });
    urlField().dispatchEvent(onField);
    expect(onField.defaultPrevented).toBe(false);
  });
});

describe('Editor Save', () => {
  it('is disabled while a required field is blank after trimming', () => {
    setup();
    expect(save().disabled).toBe(false);
    type(nameField(), '   ');
    expect(save().disabled).toBe(true);
    type(nameField(), 'Mail');
    expect(save().disabled).toBe(false);
    type(urlField(), ' \t');
    expect(save().disabled).toBe(true);
    type(urlField(), 'example.com');
    expect(save().disabled).toBe(false);
  });

  it('does not wait for a field that is not required', () => {
    setup({ panes: [PANE, { ...PANE, name: '', nameRequired: false }] });
    expect(save().disabled).toBe(false);
  });

  it('answers every pane trimmed, from the button and from Return in a field', () => {
    const first = setup();
    type(nameField(), '  Mail ');
    type(urlField(), ' 127.0.0.1:8000/c.html ');
    fireEvent.click(save());
    expect(first.onSave).toHaveBeenCalledExactlyOnceWith([
      { name: 'Mail', url: '127.0.0.1:8000/c.html' },
    ]);
    first.unmount();
    const second = setup();
    fireEvent.keyDown(urlField(), { key: 'Enter' });
    expect(second.onSave).toHaveBeenCalledExactlyOnceWith([
      { name: 'Work', url: 'http://127.0.0.1:8000/a.html' },
    ]);
    expect(second.onDismiss).not.toHaveBeenCalled();
  });

  it('does nothing on Return while it is disabled', () => {
    const { onSave, onDismiss } = setup();
    type(urlField(), '');
    fireEvent.keyDown(nameField(), { key: 'Enter' });
    expect(onSave).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('leaves Return during a composition to the input method', () => {
    const { onSave } = setup();
    fireEvent.keyDown(nameField(), { key: 'Enter', isComposing: true });
    expect(onSave).not.toHaveBeenCalled();
  });
});

describe('Editor Cancel', () => {
  it('closes without an answer on Cancel and on Escape', () => {
    const first = setup();
    type(nameField(), 'Changed');
    fireEvent.click(cancel());
    expect(first.onDismiss).toHaveBeenCalledOnce();
    expect(first.onSave).not.toHaveBeenCalled();
    first.unmount();
    const second = setup();
    fireEvent.keyDown(urlField(), { key: 'Escape' });
    expect(second.onDismiss).toHaveBeenCalledOnce();
    expect(second.onSave).not.toHaveBeenCalled();
  });
});

// A bookmark's folder choice (Mac EV:670-690, :1029-1063), a native select
// (it opens its list inside the overlay window).
const FOLDERS: Partial<OpenEditorMessage> = {
  title: 'Edit Bookmark',
  folderLabel: 'Folder',
  folders: [
    { id: '', text: 'Bookmarks Bar', depth: 0 },
    { id: 'F1', text: 'Reading', depth: 1 },
    { id: 'F2', text: 'Deep', depth: 2 },
    { id: 'F3', text: 'Work', depth: 1 },
  ],
  folder: 'F1',
};
const folderChoice = () => screen.getByLabelText<HTMLSelectElement>('Folder');

describe('Editor folder choice', () => {
  it('is drawn only with a list', () => {
    setup();
    expect(screen.queryByRole('combobox')).toBeNull();
    expect(screen.queryByText('Folder')).toBeNull();
  });

  it('lists the entries in order, indented by depth, under the address, the given one selected', () => {
    setup(FOLDERS);
    const select = folderChoice();
    expect(Array.from(select.options).map((option) => [option.value, option.textContent])).toEqual([
      ['', 'Bookmarks Bar'],
      ['F1', '\u00a0\u00a0\u00a0Reading'],
      ['F2', '\u00a0\u00a0\u00a0\u00a0\u00a0\u00a0Deep'],
      ['F3', '\u00a0\u00a0\u00a0Work'],
    ]);
    expect(select.value).toBe('F1');
    // After the address field, before the buttons.
    expect(
      urlField().compareDocumentPosition(select) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
    expect(
      select.compareDocumentPosition(cancel()) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });

  it("answers Save with the chosen entry, also the root's", () => {
    const first = setup(FOLDERS);
    fireEvent.change(folderChoice(), { target: { value: 'F2' } });
    fireEvent.click(save());
    expect(first.onSave).toHaveBeenCalledExactlyOnceWith(
      [{ name: 'Work', url: 'http://127.0.0.1:8000/a.html' }],
      'F2',
    );
    first.unmount();
    const second = setup(FOLDERS);
    fireEvent.change(folderChoice(), { target: { value: '' } });
    fireEvent.keyDown(folderChoice(), { key: 'Enter' });
    expect(second.onSave).toHaveBeenCalledExactlyOnceWith(
      [{ name: 'Work', url: 'http://127.0.0.1:8000/a.html' }],
      '',
    );
  });

  it('answers Save without a folder when there is no choice', () => {
    const { onSave } = setup();
    fireEvent.click(save());
    expect(onSave).toHaveBeenCalledExactlyOnceWith([
      { name: 'Work', url: 'http://127.0.0.1:8000/a.html' },
    ]);
  });

  it('takes a press, and Escape on it is Cancel', () => {
    const { onDismiss, onSave } = setup(FOLDERS);
    const press = new MouseEvent('pointerdown', { bubbles: true, cancelable: true });
    folderChoice().dispatchEvent(press);
    expect(press.defaultPrevented).toBe(false);
    fireEvent.keyDown(folderChoice(), { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledOnce();
    expect(onSave).not.toHaveBeenCalled();
  });
});

// The folder choice ends with "New Folder..." (Mac EV:1049-1056, :1072-1083);
// choosing it leaves the choice where it was and shows the folder's page in the same dialog
// (EV:405-413, :875-946).
const NEW_FOLDER: Partial<OpenEditorMessage> = {
  ...FOLDERS,
  newFolder: {
    entry: 'New Folder\u2026',
    title: 'New Folder',
    subtitle: 'Enter a name for the new folder.',
    label: 'Name',
    placeholder: 'Folder Name',
  },
};
const NEW = '\u0001new-folder';
const chooseNew = () => {
  fireEvent.change(folderChoice(), { target: { value: NEW } });
};
const folderPage = () => screen.queryByRole('heading', { name: 'New Folder' });

describe('Editor new folder page', () => {
  it('ends the list with the entry, and has none without the texts', () => {
    const first = setup(NEW_FOLDER);
    const options = Array.from(folderChoice().options);
    expect(options.map((option) => option.textContent)).toEqual([
      'Bookmarks Bar',
      '\u00a0\u00a0\u00a0Reading',
      '\u00a0\u00a0\u00a0\u00a0\u00a0\u00a0Deep',
      '\u00a0\u00a0\u00a0Work',
      'New Folder\u2026',
    ]);
    // A separator stands before it.
    expect(folderChoice().querySelector('hr')).not.toBeNull();
    first.unmount();
    setup(FOLDERS);
    expect(folderChoice().querySelector('hr')).toBeNull();
    expect(Array.from(folderChoice().options).map((option) => option.textContent)).not.toContain(
      'New Folder\u2026',
    );
  });

  it('shows the folder page and leaves the choice where it was', () => {
    setup(NEW_FOLDER);
    fireEvent.change(folderChoice(), { target: { value: 'F2' } });
    chooseNew();
    expect(folderPage()).not.toBeNull();
    expect(screen.getByText('Enter a name for the new folder.')).not.toBeNull();
    expect(screen.getByRole('dialog', { name: 'New Folder' })).not.toBeNull();
    const field = screen.getByLabelText<HTMLInputElement>('Name');
    expect(field.value).toBe('');
    expect(field.placeholder).toBe('Folder Name');
    expect(document.activeElement).toBe(field);
    expect(screen.queryByLabelText('Folder')).toBeNull();
    expect(screen.queryByLabelText('URL')).toBeNull();
    expect(screen.getAllByRole('button').map((button) => button.textContent)).toEqual([
      'Cancel',
      'Save',
    ]);
  });

  it('keeps the choice when the editor comes back', () => {
    const { onSave, onDismiss } = setup(NEW_FOLDER);
    fireEvent.change(folderChoice(), { target: { value: 'F2' } });
    chooseNew();
    expect(folderChoice).toThrow();
    fireEvent.click(cancel());
    expect(folderChoice().value).toBe('F2');
    expect(onSave).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('disables Save while the name is blank after trimming', () => {
    const { onSave } = setup(NEW_FOLDER);
    chooseNew();
    expect(save().disabled).toBe(true);
    type(screen.getByLabelText<HTMLInputElement>('Name'), '  \t ');
    expect(save().disabled).toBe(true);
    fireEvent.keyDown(screen.getByLabelText('Name'), { key: 'Enter' });
    fireEvent.click(save());
    expect(onSave).not.toHaveBeenCalled();
    type(screen.getByLabelText<HTMLInputElement>('Name'), ' Later ');
    expect(save().disabled).toBe(false);
  });

  it('goes back with Cancel and with Escape, the editor kept and the name emptied', () => {
    const { onSave, onDismiss } = setup(NEW_FOLDER);
    type(nameField(), 'Changed');
    type(urlField(), 'http://127.0.0.1:8000/b.html');
    chooseNew();
    type(screen.getByLabelText<HTMLInputElement>('Name'), 'Later');
    fireEvent.click(cancel());
    expect(folderPage()).toBeNull();
    expect(nameField().value).toBe('Changed');
    expect(urlField().value).toBe('http://127.0.0.1:8000/b.html');
    chooseNew();
    expect(screen.getByLabelText<HTMLInputElement>('Name').value).toBe('');
    type(screen.getByLabelText<HTMLInputElement>('Name'), 'Later');
    fireEvent.keyDown(screen.getByLabelText('Name'), { key: 'Escape' });
    expect(folderPage()).toBeNull();
    expect(nameField().value).toBe('Changed');
    chooseNew();
    expect(screen.getByLabelText<HTMLInputElement>('Name').value).toBe('');
    expect(onDismiss).not.toHaveBeenCalled();
    expect(onSave).not.toHaveBeenCalled();
    // On the editor's page, Escape still closes the dialog.
    fireEvent.click(cancel());
    fireEvent.keyDown(nameField(), { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledOnce();
  });

  it('puts the keyboard on the folder choice when the editor comes back', () => {
    setup(NEW_FOLDER);
    chooseNew();
    fireEvent.click(cancel());
    expect(document.activeElement).toBe(folderChoice());
  });

  it('answers Save and Return once, with the fields, the choice and the trimmed name', () => {
    const first = setup(NEW_FOLDER);
    type(nameField(), ' Mail ');
    fireEvent.change(folderChoice(), { target: { value: 'F3' } });
    chooseNew();
    type(screen.getByLabelText<HTMLInputElement>('Name'), '  Later ');
    fireEvent.click(save());
    expect(first.onSave).toHaveBeenCalledExactlyOnceWith(
      [{ name: 'Mail', url: 'http://127.0.0.1:8000/a.html' }],
      'F3',
      'Later',
    );
    first.unmount();
    const second = setup(NEW_FOLDER);
    chooseNew();
    type(screen.getByLabelText<HTMLInputElement>('Name'), 'Later');
    fireEvent.keyDown(screen.getByLabelText('Name'), { key: 'Enter' });
    expect(second.onSave).toHaveBeenCalledExactlyOnceWith(
      [{ name: 'Work', url: 'http://127.0.0.1:8000/a.html' }],
      'F1',
      'Later',
    );
  });

  // Mac passes no onValidate for a bookmark (EV:936, BMS:468-498): the editor's own refusal of a
  // blank name or address does not apply on this page.
  it('does not look at the editor fields on the folder page', () => {
    const { onSave } = setup(NEW_FOLDER);
    type(nameField(), '');
    type(urlField(), '');
    expect(save().disabled).toBe(true);
    chooseNew();
    type(screen.getByLabelText<HTMLInputElement>('Name'), 'Later');
    fireEvent.click(save());
    expect(onSave).toHaveBeenCalledExactlyOnceWith([{ name: '', url: '' }], 'F1', 'Later');
  });

  it('keeps Tab inside the folder page', () => {
    setup(NEW_FOLDER);
    chooseNew();
    type(screen.getByLabelText<HTMLInputElement>('Name'), 'Later');
    save().focus();
    const tab = new KeyboardEvent('keydown', { key: 'Tab', bubbles: true, cancelable: true });
    save().dispatchEvent(tab);
    expect(tab.defaultPrevented).toBe(true);
    expect(document.activeElement).toBe(screen.getByLabelText('Name'));
  });
});
