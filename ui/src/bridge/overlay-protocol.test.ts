// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The overlay page's side of the protocol, checked against the shared samples
// in protocol/fixtures/client-to-overlay and overlay-to-client (the client's
// side is client/test/protocol_fixtures_unittest.cc).
import { describe, expect, it } from 'vitest';
import { encodeOverlayMessage, parseOverlayClientMessage } from './overlay-protocol';
import { parseExtensionItems } from './protocol';

function fixtures(modules: Record<string, string>): Map<string, string> {
  return new Map(
    Object.entries(modules).map(([path, text]) => [
      path.replace(/^.*\//, '').replace(/\.json$/, ''),
      text,
    ]),
  );
}

const TO_OVERLAY = fixtures(
  import.meta.glob('../../../protocol/fixtures/client-to-overlay/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/overlay-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

/** A chain of `levels` menu items, each in the submenu of the one before. */
function nested(levels: number): Record<string, unknown> {
  let item: Record<string, unknown> = { id: `n${String(levels)}`, label: 'N' };
  for (let level = levels - 1; level >= 1; level--) {
    item = { id: `n${String(level)}`, label: 'N', items: [item] };
  }
  return item;
}

describe('client -> overlay fixtures', () => {
  it('has the fixtures this test knows about, and no others', () => {
    expect([...TO_OVERLAY.keys()].sort()).toEqual([
      'agent-cursor',
      'agent-effect-click',
      'agent-effect-scroll',
      'agent-effect-type',
      'close',
      'downloads-rows',
      'extensions-list',
      'extensions-site',
      'feedback-attachments',
      'feedback-state',
      'layout',
      'omnibox-results',
      'open-agent-pill',
      'open-dialog',
      'open-dialog-checkbox',
      'open-dialog-field',
      'open-downloads',
      'open-downloads-above',
      'open-editor',
      'open-editor-folders',
      'open-editor-new-folder',
      'open-extensions',
      'open-extensions-site',
      'open-feedback',
      'open-fog',
      'open-group-overview',
      'open-handoff-card',
      'open-icon-picker',
      'open-icon-picker-reset',
      'open-input',
      'open-menu',
      'open-menu-detail',
      'open-menu-over',
      'open-menu-pages',
      'open-notice',
      'open-notice-action',
      'open-space-card',
      'open-space-chooser',
      'open-tab-search',
      'open-tab-search-anchored',
      'open-theme-picker',
      'open-toasts',
      'shell',
      'shell-incognito',
      'shell-incognito-space',
      'tab-search-closed',
    ]);
  });

  it('reads the grey detail of a menu row, and none as absent', () => {
    const message = parseOverlayClientMessage(TO_OVERLAY.get('open-menu-detail')!);
    expect(message?.type).toBe('open_menu');
    if (message?.type !== 'open_menu') return;
    expect(message.items.map((entry) => entry.detail)).toEqual(['Person 1', undefined]);
    expect(message.items.map((entry) => entry.shortcut)).toEqual(['Ctrl+1', 'Ctrl+2']);
    const bad = JSON.stringify({
      v: 1,
      type: 'open',
      id: 1,
      kind: 'menu',
      x: 0,
      y: 0,
      items: [{ id: 'a', label: 'A', detail: 3 }],
    });
    expect(parseOverlayClientMessage(bad)).toBeNull();
  });

  it('reads the popup a menu lies over, and none as absent', () => {
    const message = parseOverlayClientMessage(TO_OVERLAY.get('open-menu-over')!);
    expect(message).toMatchObject({ type: 'open_menu', id: 9, x: 333, y: 364, over: 8 });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-menu')!)).not.toHaveProperty('over');
    const bad = JSON.stringify({
      v: 1,
      type: 'open',
      id: 1,
      kind: 'menu',
      x: 0,
      y: 0,
      items: [],
      over: 'popup',
    });
    expect(parseOverlayClientMessage(bad)).toBeNull();
  });

  it('reads the page and the tooltip of a menu row', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-menu-pages')!)).toEqual({
      type: 'open_menu',
      id: 8,
      x: 10,
      y: 20,
      items: [
        {
          id: 'head',
          label: 'Recently Closed',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: false,
          checked: false,
          separator: false,
          items: [],
        },
        {
          id: 'closed:56',
          label: 'Alpha',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: true,
          checked: false,
          separator: false,
          items: [],
          pageUrl: 'https://a.example/p?q=1',
          tooltip: 'Alpha\nhttps://a.example/p?q=1',
          critical: true,
        },
      ],
    });
  });

  it('reads the critical mark of a row and drops a menu whose mark is not a boolean', () => {
    const json = (member: string) =>
      `{"v":1,"type":"open","id":1,"kind":"menu","x":0,"y":0,"items":[{"id":"a","label":"A"${member}}]}`;
    const first = (member: string) => {
      const read = parseOverlayClientMessage(json(member));
      return read?.type === 'open_menu' ? read.items[0] : null;
    };
    expect(first('')).not.toHaveProperty('critical');
    expect(first(',"critical":true')?.critical).toBe(true);
    expect(first(',"critical":false')).not.toHaveProperty('critical');
    expect(parseOverlayClientMessage(json(',"critical":"true"'))).toBeNull();
    expect(parseOverlayClientMessage(json(',"critical":1'))).toBeNull();
  });

  it('reads a swatch and drops a menu whose swatch is not a string', () => {
    const json = (member: string) =>
      `{"v":1,"type":"open","id":1,"kind":"menu","x":0,"y":0,"items":[{"id":"a","label":"A",${member}}]}`;
    const read = parseOverlayClientMessage(json('"swatch":"pink"'));
    expect(read?.type === 'open_menu' && read.items[0]?.swatch).toBe('pink');
    expect(parseOverlayClientMessage(json('"swatch":7'))).toBeNull();
  });

  it('drops a menu whose page_url or tooltip is not a string', () => {
    for (const bad of ['"page_url":5', '"tooltip":false']) {
      const json = `{"v":1,"type":"open","id":1,"kind":"menu","x":0,"y":0,"items":[{"id":"a","label":"A",${bad}}]}`;
      expect(parseOverlayClientMessage(json)).toBeNull();
    }
  });

  // The Space icon picker, placed by the client.
  it('reads the icon picker and drops one with a member of the wrong kind', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-icon-picker')!)).toEqual({
      type: 'open_icon_picker_panel',
      id: 21,
      x: 40,
      y: 66,
      selected: 'phi:phi-icon-bell',
      reset: false,
    });
    // The pinned cell's picker has the Reset Icon button.
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-icon-picker-reset')!)).toEqual({
      type: 'open_icon_picker_panel',
      id: 22,
      x: 12,
      y: 108,
      selected: 'phi:phi-icon-bell',
      reset: true,
    });
    const open = JSON.parse(TO_OVERLAY.get('open-icon-picker')!) as Record<string, unknown>;
    for (const bad of [
      { x: 1.5 },
      { y: 'a' },
      { selected: 3 },
      { selected: undefined },
      { id: 0 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // Tab search: the panel over the client area, its rows as the client's JSON text.
  it('reads tab search and drops one with a member of the wrong kind', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-tab-search')!)).toEqual({
      type: 'open_tab_search',
      id: 25,
      hint: 'Ctrl+Shift+A',
      json: '[{"kind":"open","tabId":12,"windowId":34,"index":0,"title":"Docs","url":"https://d.test/","active":true,"hostWindow":true,"lastActiveText":""},{"kind":"closed","sessionId":56,"title":"News","url":"https://n.test/","lastActiveText":"2 mins ago"}]',
    });
    const open = JSON.parse(TO_OVERLAY.get('open-tab-search')!) as Record<string, unknown>;
    for (const bad of [{ hint: 3 }, { hint: undefined }, { json: [] }, { json: undefined }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // The head row's button hangs the panel under its box (Mac's attached presentation);
  // without an anchor it is the centred panel, as above.
  it('reads the anchor of tab search hung under a button, and drops a malformed one', () => {
    const message = parseOverlayClientMessage(TO_OVERLAY.get('open-tab-search-anchored')!);
    expect(message).toMatchObject({
      type: 'open_tab_search',
      id: 27,
      hint: 'Ctrl+Shift+A',
      anchor: { x: 209, y: 8, width: 24, height: 24 },
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-tab-search')!)).not.toHaveProperty(
      'anchor',
    );
    const open = JSON.parse(TO_OVERLAY.get('open-tab-search-anchored')!) as Record<string, unknown>;
    for (const anchor of [
      null,
      [209, 8, 24, 24],
      { x: 209, y: 8, width: 24 },
      { x: 209, y: 8, width: 24, height: '24' },
      { x: 209.5, y: 8, width: 24, height: 24 },
      { x: -1, y: 8, width: 24, height: 24 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, anchor }))).toBeNull();
    }
  });

  // The bookmark editor (Mac EditPinnedTabView.swift).
  it('reads the editor, and drops bad ones', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-editor')!)).toEqual({
      type: 'open_editor',
      id: 26,
      iconUrl: 'http://127.0.0.1:8000/a.html',
      title: 'Edit Pinned Tab',
      subtitle: 'Edit the name and address for this pinned tab.',
      panes: [
        {
          name: 'Work',
          url: 'http://127.0.0.1:8000/a.html',
          nameLabel: 'Name',
          urlLabel: 'URL',
          namePlaceholder: 'Tab Name',
          urlPlaceholder: 'https://example.com',
          nameRequired: true,
          urlRequired: true,
        },
      ],
      cancel: 'Cancel',
      save: 'Save',
    });
    const open = JSON.parse(TO_OVERLAY.get('open-editor')!) as Record<string, unknown>;
    const pane = (open['panes'] as Record<string, unknown>[])[0]!;
    for (const bad of [
      { id: 0 },
      { icon_url: 1 },
      { title: undefined },
      { subtitle: null },
      { panes: undefined },
      { panes: [] },
      { panes: ['a'] },
      { panes: [{ ...pane, name: 1 }] },
      { panes: [{ ...pane, url_label: undefined }] },
      { panes: [{ ...pane, url_required: 'yes' }] },
      { cancel: 2 },
      { save: undefined },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // A bookmark's editor has a folder choice; without one the editor is as above.
  it('reads the folder choice of an editor, and drops bad ones', () => {
    const parsed = parseOverlayClientMessage(TO_OVERLAY.get('open-editor-folders')!);
    expect(parsed).toMatchObject({
      type: 'open_editor',
      id: 27,
      title: 'Edit Bookmark',
      folderLabel: 'Folder',
      folders: [
        { id: '', text: 'Bookmarks Bar', depth: 0 },
        { id: 'F1', text: 'Reading', depth: 1 },
        { id: 'F2', text: 'Deep', depth: 2 },
      ],
      folder: 'F1',
    });
    const plain = parseOverlayClientMessage(TO_OVERLAY.get('open-editor')!);
    expect(plain).not.toHaveProperty('folders');
    const open = JSON.parse(TO_OVERLAY.get('open-editor-folders')!) as Record<string, unknown>;
    for (const bad of [
      { folder_label: 1 },
      { folder_label: undefined },
      { folders: [] },
      { folders: {} },
      { folders: [{ id: 'a', text: 'A' }] },
      { folders: [{ id: 1, text: 'A', depth: 0 }] },
      { folders: [{ id: 'a', text: 'A', depth: -1 }] },
      { folders: [{ id: 'a', text: 'A', depth: 1.5 }] },
      { folder: undefined },
      { folder: 'not listed' },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // The folder choice ends with "New Folder..." and its page's texts; whole or
  // the message is dropped, and an editor without it has none.
  it("reads the new folder entry and its page's texts, and drops bad ones", () => {
    const parsed = parseOverlayClientMessage(TO_OVERLAY.get('open-editor-new-folder')!);
    expect(parsed).toMatchObject({
      type: 'open_editor',
      id: 28,
      folder: 'F1',
      newFolder: {
        entry: 'New Folder\u2026',
        title: 'New Folder',
        subtitle: 'Enter a name for the new folder.',
        label: 'Name',
        placeholder: 'Folder Name',
      },
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-editor-folders')!)).not.toHaveProperty(
      'newFolder',
    );
    const open = JSON.parse(TO_OVERLAY.get('open-editor-new-folder')!) as Record<string, unknown>;
    const page = open['new_folder'] as Record<string, unknown>;
    for (const bad of [
      { new_folder: 'New Folder' },
      { new_folder: null },
      { new_folder: {} },
      { new_folder: { ...page, entry: 1 } },
      { new_folder: { ...page, title: undefined } },
      { new_folder: { ...page, subtitle: undefined } },
      { new_folder: { ...page, label: [] } },
      { new_folder: { ...page, placeholder: undefined } },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // The feedback form and its state.
  it('reads the feedback form and its state, and drops bad ones', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-feedback')!)).toEqual({
      type: 'open_feedback',
      id: 25,
      description: 'It froze',
      url: 'http://127.0.0.1:8000/a.html',
      attachments: [
        { id: '1', name: 'notes.txt', image: false, show: true },
        { id: '2', name: 'image-1.png', image: true, show: false },
      ],
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('feedback-attachments')!)).toEqual({
      type: 'feedback_attachments',
      id: 25,
      attachments: [{ id: '1', name: 'notes.txt', image: false, show: true }],
      error: 'big.bin: big.bin is larger than 10 MB.',
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('feedback-state')!)).toEqual({
      type: 'feedback_state',
      id: 25,
      submitting: false,
      error: 'No account is available for feedback submission.',
    });
    const open = JSON.parse(TO_OVERLAY.get('open-feedback')!) as Record<string, unknown>;
    for (const bad of [
      { description: 1 },
      { url: null },
      { id: 0 },
      { attachments: undefined },
      { attachments: [{ id: '', name: 'a', image: false, show: true }] },
      { attachments: [{ id: '1', name: 'a', image: 'no', show: true }] },
      { attachments: ['a'] },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
    const rows = JSON.parse(TO_OVERLAY.get('feedback-attachments')!) as Record<string, unknown>;
    for (const bad of [{ error: 1 }, { id: 0 }, { attachments: [{ id: '1' }] }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...rows, ...bad }))).toBeNull();
    }
    const state = JSON.parse(TO_OVERLAY.get('feedback-state')!) as Record<string, unknown>;
    for (const bad of [{ submitting: 'no' }, { error: undefined }, { id: -1 }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...state, ...bad }))).toBeNull();
    }
  });

  it("writes the feedback form's Send as the fixture has it", () => {
    expect(
      encodeOverlayMessage({
        type: 'feedback',
        id: 25,
        action: 'send',
        text: 'It froze',
        url: 'http://127.0.0.1:8000/a.html',
      }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('feedback-send')!)));
    // A row's button and a pasted image.
    expect(
      encodeOverlayMessage({
        type: 'feedback',
        id: 25,
        action: 'remove',
        text: '',
        url: '',
        attachment: '2',
      }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('feedback-remove')!)));
    expect(
      encodeOverlayMessage({
        type: 'feedback',
        id: 25,
        action: 'paste',
        text: '',
        url: '',
        data: 'iVBORw0KGgphYmM=',
      }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('feedback-paste')!)));
  });

  // URL rules: the Space chooser of an "ask every time" rule.
  it('reads the space chooser and drops one with a bad row', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-space-chooser')!)).toEqual({
      type: 'open_space_chooser',
      id: 24,
      theme: 'mint',
      items: [
        { id: 's1', name: 'Work', icon: 'emoji:1F4BC', theme: 'mint', current: true },
        { id: 's2', name: 'Play', icon: '', theme: '', current: false },
        {
          id: 'space.incognito',
          name: 'Incognito',
          icon: 'emoji:1F977',
          theme: '',
          current: false,
        },
      ],
    });
    const open = JSON.parse(TO_OVERLAY.get('open-space-chooser')!) as Record<string, unknown>;
    const row = { id: 's1', name: 'Work', icon: '', theme: '', current: false };
    for (const bad of [
      { theme: 3 },
      { items: 'x' },
      { items: [] },
      { items: [{ ...row, id: '' }] },
      { items: [{ ...row, name: 1 }] },
      { items: [{ ...row, icon: undefined }] },
      { items: [{ ...row, theme: null }] },
      { items: [{ ...row, current: 'yes' }] },
      { items: [row, row] },
      { id: 0 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  // The Edit Theme strip, placed by the client.
  it('reads the theme strip and drops one with a member of the wrong kind', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-theme-picker')!)).toEqual({
      type: 'open_theme_picker_panel',
      id: 23,
      x: 55,
      y: 66,
      selected: 'mint',
    });
    const open = JSON.parse(TO_OVERLAY.get('open-theme-picker')!) as Record<string, unknown>;
    for (const bad of [
      { x: 1.5 },
      { y: 'a' },
      { selected: 3 },
      { selected: undefined },
      { id: 0 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  it('reads the downloads popup and its new rows, the rows as a string', () => {
    const open = parseOverlayClientMessage(TO_OVERLAY.get('open-downloads')!);
    expect(open).toMatchObject({
      type: 'open_downloads_panel',
      id: 14,
      x: 12,
      y: 52,
      maxHeight: 640,
    });
    expect(JSON.parse((open as { json: string }).json)).toMatchObject([
      { id: 3, name: 'report.pdf' },
    ]);
    expect(open).toMatchObject({ fill: false });
    // Above the sidebar footer's button: Mac's fixed height.
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-downloads-above')!)).toEqual({
      type: 'open_downloads_panel',
      id: 15,
      x: 16,
      y: 341,
      maxHeight: 317,
      fill: true,
      json: '[]',
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('downloads-rows')!)).toEqual({
      type: 'downloads_rows',
      id: 14,
      json: '[]',
    });
  });

  it('drops a downloads popup or rows message with a member of the wrong kind', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-downloads')!) as Record<string, unknown>;
    for (const bad of [
      { x: 1.5 },
      { y: 'a' },
      { json: 3 },
      { json: undefined },
      { id: 0 },
      { max_height: -1 },
      { max_height: undefined },
      { fill: 1 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
    const rows = JSON.parse(TO_OVERLAY.get('downloads-rows')!) as Record<string, unknown>;
    for (const bad of [{ json: [] }, { id: -1 }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...rows, ...bad }))).toBeNull();
    }
  });

  it('reads the extensions popup and its new list, the list as a string', () => {
    const open = parseOverlayClientMessage(TO_OVERLAY.get('open-extensions')!);
    expect(open).toMatchObject({
      type: 'open_extensions_panel',
      id: 14,
      x: 119,
      y: 78,
      maxHeight: 614,
      site: '',
      certificate: '',
      contentBlocking: '',
    });
    const list = parseOverlayClientMessage(TO_OVERLAY.get('extensions-list')!);
    expect(list).toMatchObject({ type: 'extensions_list', id: 14 });
    // The list is the shell page's items (protocol/README.md).
    const json = (list as { json: string }).json;
    expect(parseExtensionItems(json).map((item) => item.name)).toEqual(['Alpha']);
    expect(parseExtensionItems('[{"id":1}]')).toEqual([]);
    expect(parseExtensionItems('nonsense')).toEqual([]);
  });

  it('reads the downloads toasts, the rows as a string', () => {
    const open = parseOverlayClientMessage(TO_OVERLAY.get('open-toasts')!);
    expect(open).toMatchObject({ type: 'open_toasts', id: 21, x: 664, y: 520 });
    expect(JSON.parse((open as { json: string }).json)).toMatchObject([
      { id: 3, name: 'report.pdf' },
    ]);
  });

  it('drops a toasts message with a member of the wrong kind', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-toasts')!) as Record<string, unknown>;
    for (const bad of [{ x: 1.5 }, { y: 'a' }, { json: 3 }, { json: undefined }, { id: 0 }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  it('reads the fog over the content area and its theme', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-fog')!)).toEqual({
      type: 'open_fog',
      id: 31,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      theme: 'mint',
      transparent: true,
    });
  });

  it('reads the group overview: the content area, the header and the cards', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-group-overview')!)).toEqual({
      type: 'open_group_overview',
      id: 41,
      x: 260,
      y: 40,
      width: 740,
      height: 560,
      group: 'g1',
      name: 'Work',
      title: 'Work',
      color: 'blue',
      cards: [
        {
          tab: 1,
          title: 'First page',
          url: 'http://127.0.0.1/a',
          favicon: 7,
          picture: 9,
          split: '',
        },
        { tab: 2, title: '', url: 'http://127.0.0.1/b', favicon: 0, picture: 0, split: '' },
        {
          tab: 3,
          title: 'Left pane',
          url: 'http://127.0.0.1/c',
          favicon: 0,
          picture: 4,
          split: 's1',
        },
        {
          tab: 4,
          title: 'Right pane',
          url: 'http://127.0.0.1/d',
          favicon: 8,
          picture: 0,
          split: 's1',
        },
      ],
    });
  });

  it('drops a group overview with an unknown colour or a malformed card', () => {
    const base = JSON.parse(TO_OVERLAY.get('open-group-overview')!) as {
      color: string;
      cards: { tab: unknown; picture?: unknown; split?: unknown }[];
    };
    expect(parseOverlayClientMessage(JSON.stringify({ ...base, color: 'teal' }))).toBeNull();
    const badPicture = structuredClone(base);
    badPicture.cards[0]!.picture = -1;
    expect(parseOverlayClientMessage(JSON.stringify(badPicture))).toBeNull();
    const badSplit = structuredClone(base);
    badSplit.cards[0]!.split = 7;
    expect(parseOverlayClientMessage(JSON.stringify(badSplit))).toBeNull();
    const badCard = structuredClone(base);
    badCard.cards[0]!.tab = 'one';
    expect(parseOverlayClientMessage(JSON.stringify(badCard))).toBeNull();
    expect(parseOverlayClientMessage(JSON.stringify({ ...base, cards: 3 }))).toBeNull();
  });

  it("reads the agent's cursor and its input effects", () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('agent-cursor')!)).toEqual({
      type: 'agent_cursor',
      x: 120.5,
      y: 40,
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('agent-effect-click')!)).toEqual({
      type: 'agent_effect',
      kind: 'click',
      x: 120.5,
      y: 40,
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('agent-effect-type')!)).toEqual({
      type: 'agent_effect',
      kind: 'type',
      x: 300,
      y: 200,
      w: 240,
      h: 28,
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('agent-effect-scroll')!)).toEqual({
      type: 'agent_effect',
      kind: 'scroll',
      x: 300,
      y: 200,
      dy: -120,
    });
  });

  it.each([
    ['a cursor without y', { v: 1, type: 'agent_cursor', x: 1 }],
    ['a cursor with a text x', { v: 1, type: 'agent_cursor', x: '1', y: 2 }],
    ['an effect of an unknown kind', { v: 1, type: 'agent_effect', kind: 'swipe', x: 1, y: 2 }],
    ['an effect without a point', { v: 1, type: 'agent_effect', kind: 'click' }],
    ['a size of one number', { v: 1, type: 'agent_effect', kind: 'type', x: 1, y: 2, w: 3 }],
    ['a text dy', { v: 1, type: 'agent_effect', kind: 'scroll', x: 1, y: 2, dy: 'up' }],
  ])('drops %s', (_name, message) => {
    expect(parseOverlayClientMessage(JSON.stringify(message))).toBeNull();
  });

  it('reads the agent pill', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-agent-pill')!)).toEqual({
      type: 'open_agent_pill',
      id: 32,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      name: 'Claude Code',
      mark: 'agent-claude',
      caption: 'Agent paused',
      error: false,
      user: true,
      minimised: true,
    });
  });

  it("reads an item's agent image and drops a malformed one", () => {
    const open = (agentImage: unknown) =>
      parseOverlayClientMessage(
        JSON.stringify({
          v: 1,
          type: 'open',
          id: 5,
          kind: 'menu',
          x: 0,
          y: 0,
          items: [{ id: 'a', label: 'A', agent_image: agentImage }],
        }),
      );
    expect(open('agent-claude')).toMatchObject({ items: [{ agentImage: 'agent-claude' }] });
    expect(open(3)).toBeNull();
  });

  it('reads the terminal mark', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-agent-pill')!) as Record<string, unknown>;
    expect(parseOverlayClientMessage(JSON.stringify({ ...open, mark: 'terminal' }))).toMatchObject({
      mark: 'terminal',
    });
  });

  it('reads the handoff card', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-handoff-card')!)).toEqual({
      type: 'open_handoff_card',
      id: 33,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      body: 'Sign in to the shop, then press Switch.',
    });
  });

  it('drops a handoff card message with a member of the wrong kind', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-handoff-card')!) as Record<string, unknown>;
    for (const bad of [{ x: 1.5 }, { width: -1 }, { body: 3 }, { body: undefined }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  it('drops a pill message with a member of the wrong kind', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-agent-pill')!) as Record<string, unknown>;
    for (const bad of [
      { x: 1.5 },
      { width: -1 },
      { name: 3 },
      { mark: 'robot' },
      { mark: 'code' },
      { mark: 'agent-phi' },
      { caption: undefined },
      { error: 'no' },
      { user: 1 },
      { minimised: 'yes' },
      { minimised: undefined },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  it('drops a fog message with a member of the wrong kind', () => {
    const open = JSON.parse(TO_OVERLAY.get('open-fog')!) as Record<string, unknown>;
    for (const bad of [
      { x: 1.5 },
      { y: 'a' },
      { width: -1 },
      { height: undefined },
      { theme: 3 },
      { theme: undefined },
      { transparent: 1 },
      { transparent: undefined },
      { id: 0 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...bad }))).toBeNull();
    }
  });

  it('reads a result set as the string it came as', () => {
    const message = parseOverlayClientMessage(TO_OVERLAY.get('omnibox-results')!);
    expect(message).toMatchObject({ type: 'omnibox_results', id: 12 });
    const json = (message as { json: string }).json;
    expect(JSON.parse(json)).toMatchObject({ input: 'goo', matches: [{ line: 0 }] });
  });

  it('drops a result set without an id or a string', () => {
    const base = JSON.parse(TO_OVERLAY.get('omnibox-results')!) as Record<string, unknown>;
    for (const bad of [{ id: 0 }, { id: 'x' }, { json: 3 }, { json: undefined }]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...base, ...bad }))).toBeNull();
    }
  });

  it('reads a menu with every item member and one level of submenu', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-menu')!)).toEqual({
      type: 'open_menu',
      id: 7,
      x: 120,
      y: 80,
      items: [
        {
          id: 'close',
          label: 'Close',
          icon: 'close',
          shortcut: 'Ctrl+W',
          copy: '',
          enabled: true,
          checked: false,
          separator: false,
          items: [],
        },
        {
          id: 'pin',
          label: 'Pin',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: true,
          checked: true,
          separator: false,
          items: [],
        },
        {
          id: 'copy_link',
          label: 'Copy Link',
          icon: '',
          shortcut: '',
          copy: 'https://example.com/a?b=1',
          enabled: true,
          checked: false,
          separator: false,
          items: [],
        },
        {
          id: 'others',
          label: 'Close Other Tabs',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: false,
          checked: false,
          separator: false,
          items: [],
        },
        {
          id: '',
          label: '',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: false,
          checked: false,
          separator: true,
          items: [],
        },
        {
          id: 'move',
          label: 'Move to Space',
          icon: '',
          shortcut: '',
          copy: '',
          enabled: true,
          checked: false,
          separator: false,
          items: [
            {
              id: 'move:work',
              label: 'Work "A"',
              icon: '',
              shortcut: '',
              copy: '',
              enabled: true,
              checked: false,
              separator: false,
              items: [],
            },
            {
              id: 'move:home',
              label: 'Home',
              icon: '',
              shortcut: '',
              copy: '',
              enabled: true,
              checked: false,
              separator: false,
              items: [],
            },
          ],
        },
      ],
    });
  });

  it('reads a dialog with default and destructive buttons', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-dialog')!)).toEqual({
      type: 'open_dialog',
      id: 8,
      title: 'Delete Space?',
      body: 'This cannot be undone.',
      buttons: [
        { id: 'cancel', label: 'Cancel', isDefault: false, destructive: false },
        { id: 'delete', label: 'Delete', isDefault: true, destructive: true },
      ],
      theme: null,
      field: null,
      checkbox: null,
    });
  });

  it('reads a dialog with a checkbox', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-dialog-checkbox')!)).toMatchObject({
      type: 'open_dialog',
      id: 11,
      theme: '',
      field: null,
      checkbox: { label: 'Do not ask again' },
    });
  });

  it('drops a dialog whose checkbox has no label', () => {
    const dialog = JSON.parse(TO_OVERLAY.get('open-dialog-checkbox')!) as Record<string, unknown>;
    expect(parseOverlayClientMessage(JSON.stringify({ ...dialog, checkbox: {} }))).toBeNull();
    expect(parseOverlayClientMessage(JSON.stringify({ ...dialog, checkbox: 'x' }))).toBeNull();
  });

  it('reads a dialog with a text field', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-dialog-field')!)).toMatchObject({
      type: 'open_dialog',
      id: 9,
      theme: 'coral',
      field: { value: 'Work', selectAll: true },
    });
  });

  it('reads the input panel', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-input')!)).toEqual({
      type: 'open_input',
      id: 12,
      text: 'phi://settings',
      placeholder: 'Search or Enter URL',
      x: 270,
      y: 80,
      width: 460,
      keywordSpace: true,
    });
  });

  it('reads an input panel without keyword_space as one where Space does not choose an engine', () => {
    const base = JSON.parse(TO_OVERLAY.get('open-input')!) as Record<string, unknown>;
    delete base['keyword_space'];
    expect(parseOverlayClientMessage(JSON.stringify(base))).toMatchObject({ keywordSpace: false });
  });

  it('drops an input panel with a member of the wrong kind', () => {
    const base = JSON.parse(TO_OVERLAY.get('open-input')!) as Record<string, unknown>;
    for (const bad of [
      { text: 1 },
      { width: -1 },
      { x: 'a' },
      { placeholder: 3 },
      { keyword_space: 'yes' },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...base, ...bad }))).toBeNull();
    }
  });

  it('reads the window the page belongs to', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('shell')!)).toEqual({
      type: 'shell',
      shell: 3,
    });
  });

  // Incognito 03: the overlay of an incognito window is told so.
  it('reads the mode of an incognito window, and refuses one it does not know', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('shell-incognito')!)).toEqual({
      type: 'shell',
      shell: 3,
      mode: 'incognito',
    });
    const unknown = JSON.stringify({ v: 1, type: 'shell', shell: 3, mode: 'shadow' });
    expect(parseOverlayClientMessage(unknown)).toBeNull();
  });

  // The window's current Space is an Incognito Space.
  it('reads that the current Space is an Incognito Space, and refuses a kind it does not know', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('shell-incognito-space')!)).toEqual({
      type: 'shell',
      shell: 3,
      space: 'incognito',
    });
    const unknown = JSON.stringify({ v: 1, type: 'shell', shell: 3, space: 'shadow' });
    expect(parseOverlayClientMessage(unknown)).toBeNull();
  });

  it('reads a notice, a close and a layout', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-notice')!)).toEqual({
      type: 'open_notice',
      id: 10,
      text: 'Saved',
      timeoutMs: 4000,
      x: 700,
      y: 12,
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-notice-action')!)).toEqual({
      type: 'open_notice',
      id: 10,
      text: '2 tabs auto archived.',
      action: 'View Archive',
      timeoutMs: 3000,
      x: 700,
      y: 12,
    });
    for (const action of ['', 3, null]) {
      const bad = { v: 1, type: 'open', id: 10, kind: 'notice', text: 't', action };
      const raw = JSON.stringify({ ...bad, timeout_ms: 0, x: 0, y: 0 });
      expect(parseOverlayClientMessage(raw)).toBeNull();
    }
    expect(parseOverlayClientMessage(TO_OVERLAY.get('close')!)).toEqual({ type: 'close', id: 7 });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('layout')!)).toEqual({
      type: 'layout',
      x: 700,
      y: 12,
    });
  });
});

describe('malformed client -> overlay messages', () => {
  const open = (extra: object) =>
    JSON.stringify({ v: 1, type: 'open', id: 1, kind: 'menu', x: 0, y: 0, items: [], ...extra });

  it.each([
    ['not a string', 5],
    ['not JSON', '{'],
    ['not an object', '[]'],
    ['no version', JSON.stringify({ type: 'close', id: 1 })],
    ['another version', JSON.stringify({ v: 2, type: 'close', id: 1 })],
    ['an unknown type', JSON.stringify({ v: 1, type: 'other' })],
    ['a close without an id', JSON.stringify({ v: 1, type: 'close' })],
    ['a close with a fractional id', JSON.stringify({ v: 1, type: 'close', id: 1.5 })],
    ['a close with id 0', JSON.stringify({ v: 1, type: 'close', id: 0 })],
    ['a layout without y', JSON.stringify({ v: 1, type: 'layout', x: 1 })],
    ['a shell without its id', JSON.stringify({ v: 1, type: 'shell' })],
    ['a shell of id 0', JSON.stringify({ v: 1, type: 'shell', shell: 0 })],
    ['a shell of a fractional id', JSON.stringify({ v: 1, type: 'shell', shell: 2.5 })],
    ['an open of an unknown kind', open({ kind: 'toast' })],
    ['a menu without items', open({ items: undefined })],
    ['a menu with a bad anchor', open({ x: 'a' })],
    ['a menu item without an id', open({ items: [{ label: 'A' }] })],
    ['a menu item without a label', open({ items: [{ id: 'a' }] })],
    ['a menu item with a bad flag', open({ items: [{ id: 'a', label: 'A', enabled: 1 }] })],
    ['a menu item with a bad icon', open({ items: [{ id: 'a', label: 'A', icon: 3 }] })],
    ['a menu item with a bad submenu', open({ items: [{ id: 'a', label: 'A', items: [5] }] })],
    ['a submenu nested 17 levels', open({ items: [nested(18)] })],
    [
      'a dialog without buttons',
      JSON.stringify({ v: 1, type: 'open', id: 1, kind: 'dialog', title: 'T', body: 'B' }),
    ],
    [
      'a dialog button without a label',
      JSON.stringify({
        v: 1,
        type: 'open',
        id: 1,
        kind: 'dialog',
        title: 'T',
        body: 'B',
        buttons: [{ id: 'a' }],
      }),
    ],
    [
      'a dialog with a bad field',
      JSON.stringify({
        v: 1,
        type: 'open',
        id: 1,
        kind: 'dialog',
        title: 'T',
        body: 'B',
        buttons: [],
        field: { value: 3 },
      }),
    ],
    [
      'a notice with a negative timeout',
      JSON.stringify({
        v: 1,
        type: 'open',
        id: 1,
        kind: 'notice',
        text: 'x',
        timeout_ms: -1,
        x: 0,
        y: 0,
      }),
    ],
  ])('drops %s', (_name, raw) => {
    expect(parseOverlayClientMessage(raw)).toBeNull();
  });
});

describe('overlay -> client', () => {
  it('writes the omnibox messages as the fixtures have them', () => {
    const compact = (name: string) => JSON.stringify(JSON.parse(TO_CLIENT.get(name)!));
    for (const name of ['omnibox-query', 'omnibox-stop', 'omnibox-delete', 'button-match']) {
      expect(TO_CLIENT.has(name)).toBe(true);
    }
    expect(
      encodeOverlayMessage({ type: 'omnibox_query', id: 12, text: 'goo', prevent_inline: true }),
    ).toBe(compact('omnibox-query'));
    expect(encodeOverlayMessage({ type: 'omnibox_stop', id: 12 })).toBe(compact('omnibox-stop'));
    expect(encodeOverlayMessage({ type: 'omnibox_delete', id: 12, line: 2 })).toBe(
      compact('omnibox-delete'),
    );
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 12,
        button: 'submit',
        text: 'goo',
        line: 2,
        switch_tab: true,
      }),
    ).toBe(compact('button-match'));
  });

  it('reads the answer to a tab search close, and writes the request', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('tab-search-closed')!)).toEqual({
      type: 'tab_search_closed',
      id: 25,
      item: '12',
    });
    expect(parseOverlayClientMessage('{"v":1,"type":"tab_search_closed","id":25}')).toBeNull();
    expect(
      parseOverlayClientMessage('{"v":1,"type":"tab_search_closed","id":0,"item":"1"}'),
    ).toBeNull();
    expect(encodeOverlayMessage({ type: 'tab_search_close', id: 25, item: '12' })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('tab-search-close')!)),
    );
  });

  it('writes an overview card press as the fixture has it', () => {
    expect(encodeOverlayMessage({ type: 'overview_card', id: 41, action: 'select', tab: 2 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('overview-card')!)),
    );
  });

  it("writes the overview editor's messages and the New Tab card's as the fixtures", () => {
    expect(
      encodeOverlayMessage({ type: 'overview_title', id: 41, action: 'commit', text: 'Reading' }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('overview-title')!)));
    expect(encodeOverlayMessage({ type: 'overview_color', id: 41, value: 'red' })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('overview-color')!)),
    );
    expect(encodeOverlayMessage({ type: 'button', id: 41, button: 'new_tab' })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('button-new-tab')!)),
    );
  });

  it('reads the Space card and writes that it is gone as the fixtures have them', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-space-card')!)).toEqual({
      type: 'open_space_card',
      id: 41,
      x: 70,
      y: 50,
      name: 'Gamma',
      profile: 'Work',
      index: 2,
      accent: '#3aa4d5',
      dark: false,
    });
    expect(encodeOverlayMessage({ type: 'space_card_gone', id: 41 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('space-card-gone')!)),
    );
    const open = JSON.parse(TO_OVERLAY.get('open-space-card')!) as Record<string, unknown>;
    // The accent goes into a style: "#rrggbb" only.
    for (const wrong of [
      { accent: 'red' },
      { accent: '#3aa4d' },
      { accent: '#3aa4dz' },
      { accent: '#3aa4d5;x' },
      { dark: 'no' },
      { index: -1 },
      { name: 3 },
      { profile: null },
      { x: 1.5 },
    ]) {
      expect(parseOverlayClientMessage(JSON.stringify({ ...open, ...wrong }))).toBeNull();
    }
  });

  it("writes the pill's box and button as the fixtures have them", () => {
    expect(
      encodeOverlayMessage({ type: 'pill_box', id: 32, x: 650, y: 736, width: 280, height: 40 }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('pill-box')!)));
    expect(encodeOverlayMessage({ type: 'button', id: 32, button: 'take_control' })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('button-pill')!)),
    );
  });

  it('writes the input size as the fixture has it', () => {
    expect(encodeOverlayMessage({ type: 'input_size', id: 12, height: 283 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('input-size')!)),
    );
  });

  it('writes a keyword submit and an engine-site submit as the fixtures have them', () => {
    const compact = (name: string) => JSON.stringify(JSON.parse(TO_CLIENT.get(name)!));
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 12,
        button: 'submit',
        text: 'cats',
        keyword: 'youtube.com',
      }),
    ).toBe(compact('button-keyword'));
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 12,
        button: 'submit',
        text: 'bing.com',
        keyword: 'bing.com',
        site: true,
      }),
    ).toBe(compact('button-site'));
  });

  it('writes the fixtures', () => {
    const compact = (name: string) => JSON.stringify(JSON.parse(TO_CLIENT.get(name)!));
    expect(encodeOverlayMessage({ type: 'choose', id: 7, item: 'move:work' })).toBe(
      compact('choose'),
    );
    expect(encodeOverlayMessage({ type: 'choose', id: 21, item: 'phi:phi-icon-sun' })).toBe(
      compact('choose-icon'),
    );
    expect(encodeOverlayMessage({ type: 'choose', id: 23, item: 'coral' })).toBe(
      compact('choose-theme'),
    );
    expect(encodeOverlayMessage({ type: 'button', id: 8, button: 'delete' })).toBe(
      compact('button'),
    );
    expect(encodeOverlayMessage({ type: 'button', id: 9, button: 'ok', text: 'New name' })).toBe(
      compact('button-text'),
    );
    expect(encodeOverlayMessage({ type: 'button', id: 11, button: 'close', checked: true })).toBe(
      compact('button-checked'),
    );
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 26,
        button: 'save',
        panes: [{ name: 'Mail', url: '127.0.0.1:8000/c.html' }],
      }),
    ).toBe(compact('button-editor-save'));
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 27,
        button: 'save',
        panes: [{ name: 'Mail', url: '127.0.0.1:8000/c.html' }],
        folder: 'F2',
      }),
    ).toBe(compact('button-editor-save-folder'));
    expect(
      encodeOverlayMessage({
        type: 'button',
        id: 28,
        button: 'save',
        panes: [{ name: 'Mail', url: '127.0.0.1:8000/c.html' }],
        folder: 'F1',
        new_folder: 'Later',
      }),
    ).toBe(compact('button-editor-save-new-folder'));
    expect(encodeOverlayMessage({ type: 'dismiss', id: 7, reason: 'outside' })).toBe(
      compact('dismiss-outside'),
    );
    expect(encodeOverlayMessage({ type: 'dismiss', id: 7, reason: 'page' })).toBe(
      compact('dismiss-page'),
    );
    expect(encodeOverlayMessage({ type: 'dismiss', id: 8, reason: 'escape' })).toBe(
      compact('dismiss-escape'),
    );
    expect(encodeOverlayMessage({ type: 'notice_closed', id: 10, reason: 'timeout' })).toBe(
      compact('notice-closed'),
    );
    expect(encodeOverlayMessage({ type: 'notice_closed', id: 10, reason: 'action' })).toBe(
      compact('notice-closed-action'),
    );
  });

  it('reads the Website state of the popup and its new state', () => {
    expect(parseOverlayClientMessage(TO_OVERLAY.get('open-extensions-site')!)).toMatchObject({
      type: 'open_extensions_panel',
      id: 14,
      site: 'insecure',
      certificate: 'invalid',
      contentBlocking: 'on',
    });
    expect(parseOverlayClientMessage(TO_OVERLAY.get('extensions-site')!)).toEqual({
      type: 'extensions_site',
      id: 14,
      site: 'insecure',
      certificate: 'invalid',
      contentBlocking: 'on',
    });
    // "" removes the section; anything but a string is no message.
    expect(parseOverlayClientMessage('{"v":1,"type":"extensions_site","id":14,"site":""}')).toEqual(
      { type: 'extensions_site', id: 14, site: '', certificate: '', contentBlocking: '' },
    );
    expect(parseOverlayClientMessage('{"v":1,"type":"extensions_site","id":14}')).toBeNull();
    expect(
      parseOverlayClientMessage('{"v":1,"type":"extensions_site","id":14,"site":3}'),
    ).toBeNull();
  });

  // The certificate row; "" or no member is no row, anything but
  // a string no message.
  it('reads the certificate row of the popup and of its new state', () => {
    expect(
      parseOverlayClientMessage(
        '{"v":1,"type":"extensions_site","id":14,"site":"secure","certificate":"valid"}',
      ),
    ).toEqual({
      type: 'extensions_site',
      id: 14,
      site: 'secure',
      certificate: 'valid',
      contentBlocking: '',
    });
    expect(
      parseOverlayClientMessage(
        '{"v":1,"type":"extensions_site","id":14,"site":"secure","certificate":1}',
      ),
    ).toBeNull();
    expect(
      parseOverlayClientMessage(
        '{"v":1,"type":"open","id":14,"kind":"extensions","x":1,"y":2,"max_height":3,' +
          '"site":"secure","certificate":true,"json":"[]"}',
      ),
    ).toBeNull();
  });

  // The content blocking row: "on" or "off"; anything else is no row.
  it.each([
    ['"on"', 'on'],
    ['"off"', 'off'],
    ['""', ''],
    ['"maybe"', ''],
    ['true', ''],
  ])('reads the content blocking row %s as "%s"', (value, row) => {
    expect(
      parseOverlayClientMessage(
        `{"v":1,"type":"extensions_site","id":14,"site":"secure","content_blocking":${value}}`,
      ),
    ).toMatchObject({ type: 'extensions_site', contentBlocking: row });
    expect(
      parseOverlayClientMessage(
        '{"v":1,"type":"open","id":14,"kind":"extensions","x":1,"y":2,"max_height":3,' +
          `"site":"secure","content_blocking":${value},"json":"[]"}`,
      ),
    ).toMatchObject({ type: 'open_extensions_panel', contentBlocking: row });
  });

  it('writes a press on the content blocking row as the client reads it', () => {
    expect(encodeOverlayMessage({ type: 'site_content_blocking', id: 14 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('site-content-blocking')!)),
    );
  });

  it('writes a press on the certificate row as the client reads it', () => {
    expect(encodeOverlayMessage({ type: 'site_certificate', id: 14 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('site-certificate')!)),
    );
  });

  it('writes a press on the Settings row as the client reads it', () => {
    expect(encodeOverlayMessage({ type: 'site_settings', id: 14, x: 250, y: 140 })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('site-settings')!)),
    );
  });

  it('writes a toast that ran out as the fixture has it', () => {
    expect(
      encodeOverlayMessage({ type: 'toast_closed', id: 21, download: 3, reason: 'timeout' }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('toast-closed')!)));
  });

  it('writes a pin toggle and Manage Extensions as the client reads them', () => {
    expect(
      encodeOverlayMessage({
        type: 'extension_pin',
        id: 14,
        extension: 'a'.repeat(32),
        pinned: true,
      }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('extension-pin')!)));
    expect(encodeOverlayMessage({ type: 'button', id: 14, button: 'manage' })).toBe(
      '{"v":1,"type":"button","id":14,"button":"manage"}',
    );
  });

  it("writes a cell's click and right press as the fixtures have them", () => {
    const extension = 'a'.repeat(32);
    expect(
      encodeOverlayMessage({ type: 'extension_action', id: 14, extension, x: 130, y: 120 }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('extension-action')!)));
    expect(
      encodeOverlayMessage({ type: 'extension_context', id: 14, extension, x: 130, y: 120 }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('extension-context')!)));
  });

  it('writes the Reset Icon button as the fixture has it', () => {
    expect(encodeOverlayMessage({ type: 'button', id: 22, button: 'reset' })).toBe(
      JSON.stringify(JSON.parse(TO_CLIENT.get('button-reset')!)),
    );
  });

  it('writes a row action as the fixture has it', () => {
    expect(
      encodeOverlayMessage({ type: 'download_action', id: 14, download: 3, action: 'pause' }),
    ).toBe(JSON.stringify(JSON.parse(TO_CLIENT.get('download-action')!)));
  });

  it('has the fixtures this test knows about, and no others', () => {
    expect([...TO_CLIENT.keys()].sort()).toEqual([
      'button',
      'button-checked',
      'button-editor-save',
      'button-editor-save-folder',
      'button-editor-save-new-folder',
      'button-handoff-card',
      'button-keyword',
      'button-match',
      'button-new-tab',
      'button-pill',
      'button-reset',
      'button-site',
      'button-text',
      'choose',
      'choose-icon',
      'choose-theme',
      'dismiss-escape',
      'dismiss-outside',
      'dismiss-page',
      'download-action',
      'extension-action',
      'extension-context',
      'extension-pin',
      'feedback-paste',
      'feedback-remove',
      'feedback-send',
      'input-size',
      'notice-closed',
      'notice-closed-action',
      'omnibox-delete',
      'omnibox-query',
      'omnibox-stop',
      'overview-card',
      'overview-color',
      'overview-title',
      'pill-box',
      'site-certificate',
      'site-content-blocking',
      'site-settings',
      'space-card-gone',
      'tab-search-close',
      'toast-closed',
    ]);
  });
});

describe('nested menu levels', () => {
  it('reads submenus several levels deep', () => {
    const json = JSON.stringify({
      v: 1,
      type: 'open',
      id: 3,
      kind: 'menu',
      x: 0,
      y: 0,
      items: [
        {
          id: 'a',
          label: 'A',
          items: [
            {
              id: 'b',
              label: 'B',
              items: [{ id: 'c', label: 'C', items: [{ id: 'd', label: 'D' }] }],
            },
          ],
        },
      ],
    });
    const message = parseOverlayClientMessage(json);
    expect(message?.type).toBe('open_menu');
    if (message?.type !== 'open_menu') return;
    expect(message.items[0]!.items[0]!.items[0]!.items[0]!.id).toBe('d');
  });

  it('still drops a submenu that is not a list', () => {
    const json = JSON.stringify({
      v: 1,
      type: 'open',
      id: 3,
      kind: 'menu',
      x: 0,
      y: 0,
      items: [{ id: 'a', label: 'A', items: 'x' }],
    });
    expect(parseOverlayClientMessage(json)).toBeNull();
  });
});

describe('a dialog field placeholder', () => {
  const dialog = (field: unknown) =>
    JSON.stringify({
      v: 1,
      type: 'open',
      id: 4,
      kind: 'dialog',
      title: 'T',
      body: '',
      buttons: [],
      field,
    });

  it('is read, and is empty when absent', () => {
    expect(
      parseOverlayClientMessage(dialog({ value: '', placeholder: 'Folder Name' })),
    ).toMatchObject({ field: { value: '', placeholder: 'Folder Name' } });
    expect(parseOverlayClientMessage(dialog({ value: '' }))).toMatchObject({
      field: { placeholder: '' },
    });
  });

  it('drops a placeholder that is not text', () => {
    expect(parseOverlayClientMessage(dialog({ value: '', placeholder: 3 }))).toBeNull();
  });
});
