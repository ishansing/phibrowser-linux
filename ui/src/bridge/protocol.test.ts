// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The page's side of the protocol, checked against the shared samples in
// protocol/fixtures/ (the client's side is
// client/test/protocol_fixtures_unittest.cc). A protocol change starts in
// protocol/fixtures/ and protocol/README.md; both tests go red until both
// sides follow.
import { describe, expect, it } from 'vitest';
import { encodePageMessage, parseClientMessage, type PageMessage } from './protocol';

function fixtures(modules: Record<string, string>): Map<string, string> {
  return new Map(
    Object.entries(modules).map(([path, text]) => [
      path.replace(/^.*\//, '').replace(/\.json$/, ''),
      text,
    ]),
  );
}

const CLIENT_TO_PAGE = fixtures(
  import.meta.glob('../../../protocol/fixtures/client-to-page/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const PAGE_TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/page-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

/** The three slices of the agent-mark fixtures, as the tests edit them. */
interface AgentSlices {
  state: {
    tabs: { items: Record<string, unknown>[] };
    pinned: { items: (Record<string, unknown> & { panes: Record<string, unknown>[] })[] };
    bookmarks: { items: (Record<string, unknown> & { panes: Record<string, unknown>[] })[] };
  };
}

describe('client -> page fixtures', () => {
  it('has the fixtures this test knows about, and no others', () => {
    expect([...CLIENT_TO_PAGE.keys()].sort()).toEqual([
      'address_panel_closed_by_press',
      'address_panel_state',
      'bookmark_edit',
      'copy_url',
      'extensions_popup',
      'focus_address_bar',
      'icon_picker_state',
      'open_create_form',
      'open_downloads',
      'open_icon_picker',
      'open_pin_icon_picker',
      'open_profile_dialog',
      'open_theme_picker',
      'overlay_open',
      'pin_icon_picker_state',
      'pointer_zone',
      'site_menu_open',
      'space_create_result',
      'space_profile',
      'state',
      'state-agent-notifications',
      'state-always-show-url-path',
      'state-bookmarks',
      'state-bookmarks-agent',
      'state-download-indicator',
      'state-extensions',
      'state-footer-buttons',
      'state-frame',
      'state-incognito',
      'state-layout-mode',
      'state-nav-only',
      'state-new-tabs-at-top',
      'state-pinned',
      'state-pinned-agent',
      'state-pinned-split',
      'state-pinned-split-wide',
      'state-placeholder',
      'state-sidebar-hidden',
      'state-sidebar-min-width',
      'state-sidebar-only',
      'state-spaces',
      'state-tab-indicators',
      'state-tabs',
      'state-tabs-agent',
      'state-tabs-empty',
      'state-tabs-groups',
      'state-tabs-splits',
      'state-unknown-slice',
    ]);
  });

  it('reads the group of a tab and the groups of the window', () => {
    const parsed = parseClientMessage(CLIENT_TO_PAGE.get('state-tabs-groups')!);
    expect(parsed).toMatchObject({
      type: 'state',
      state: {
        tabs: {
          groups: [{ id: 'g-one', title: '', color: 'cyan', collapsed: false }],
          overview: 'g-one',
        },
      },
    });
    const items = (
      parsed as unknown as { state: { tabs: { items: { id: number; group?: string }[] } } }
    ).state.tabs.items;
    expect(items.map((t) => t.group)).toEqual([undefined, 'g-one', 'g-one']);
  });

  // protocol/README.md "Slices tabs and nav": a tab says what it is showing.
  it('refuses a tab without a visible_url string', () => {
    const base = JSON.parse(CLIENT_TO_PAGE.get('state-tabs-groups')!) as {
      state: { tabs: { items: Record<string, unknown>[] } };
    };
    for (const visible of [undefined, 1]) {
      const message = structuredClone(base);
      message.state.tabs.items[0]!['visible_url'] = visible;
      expect(parseClientMessage(JSON.stringify(message))).toBeNull();
    }
  });

  it('refuses a group with an unknown colour or a tab with a non-string group', () => {
    const base = JSON.parse(CLIENT_TO_PAGE.get('state-tabs-groups')!) as {
      state: { tabs: { items: { group?: unknown }[]; groups: { color: string }[] } };
    };
    const badColour = structuredClone(base);
    badColour.state.tabs.groups[0]!.color = 'teal';
    expect(parseClientMessage(JSON.stringify(badColour))).toBeNull();
    const badGroup = structuredClone(base);
    badGroup.state.tabs.items[1]!.group = 7;
    expect(parseClientMessage(JSON.stringify(badGroup))).toBeNull();
  });

  // A tab an agent drives carries `agent: true` on its tab row,
  // pinned cell (and pinned pane) and bookmark row (and bound pane); the
  // member is absent otherwise.
  it('reads the agent mark of tab rows, pinned cells and bookmark rows', () => {
    const tabs = parseClientMessage(CLIENT_TO_PAGE.get('state-tabs-agent')!);
    expect(tabs?.type === 'state' && tabs.state.tabs?.items.map((t) => t.agent)).toEqual([
      undefined,
      true,
      true,
    ]);
    const pinned = parseClientMessage(CLIENT_TO_PAGE.get('state-pinned-agent')!);
    const cells = pinned?.type === 'state' ? pinned.state.pinned?.items : undefined;
    expect(cells?.map((c) => c.agent)).toEqual([true, undefined]);
    expect(cells?.[1]?.panes?.[0]?.agent).toBe(true);
    const bookmarks = parseClientMessage(CLIENT_TO_PAGE.get('state-bookmarks-agent')!);
    const rows = bookmarks?.type === 'state' ? bookmarks.state.bookmarks?.items : undefined;
    expect(rows?.map((r) => r.agent)).toEqual([true, undefined]);
    expect(rows?.[1]?.panes?.[0]?.live?.agent).toBe(true);
  });

  it('drops a message whose agent mark is not a boolean', () => {
    const edit = (name: string, change: (message: Record<string, unknown>) => void) => {
      const message = JSON.parse(CLIENT_TO_PAGE.get(name)!) as Record<string, unknown>;
      change(message);
      return parseClientMessage(JSON.stringify(message));
    };
    const at = (message: Record<string, unknown>) => message as unknown as AgentSlices;
    expect(
      edit('state-tabs-agent', (m) => {
        at(m).state.tabs.items[1]!['agent'] = 1;
      }),
    ).toBeNull();
    expect(
      edit('state-pinned-agent', (m) => {
        at(m).state.pinned.items[0]!['agent'] = 'yes';
      }),
    ).toBeNull();
    expect(
      edit('state-pinned-agent', (m) => {
        at(m).state.pinned.items[1]!.panes[0]!['agent'] = 0;
      }),
    ).toBeNull();
    expect(
      edit('state-bookmarks-agent', (m) => {
        at(m).state.bookmarks.items[0]!['agent'] = null;
      }),
    ).toBeNull();
    expect(
      edit('state-bookmarks-agent', (m) => {
        at(m).state.bookmarks.items[1]!.panes[0]!['agent'] = 'no';
      }),
    ).toBeNull();
  });

  it('reads the split of a tab and the splits of the window', () => {
    const parsed = parseClientMessage(CLIENT_TO_PAGE.get('state-tabs-splits')!);
    expect(parsed).toMatchObject({
      type: 'state',
      state: { tabs: { splits: [{ id: 's-one', layout: 'vertical', tabs: [301, 302] }] } },
    });
    const items = (
      parsed as unknown as { state: { tabs: { items: { id: number; split?: string }[] } } }
    ).state.tabs.items;
    expect(items.map((t) => t.split)).toEqual(['s-one', 's-one', undefined]);
  });

  it('refuses a malformed split or a tab with a non-string split', () => {
    const base = JSON.parse(CLIENT_TO_PAGE.get('state-tabs-splits')!) as {
      state: {
        tabs: {
          items: { split?: unknown }[];
          splits: { id: unknown; layout: unknown; tabs: unknown }[];
        };
      };
    };
    const bad = (edit: (copy: typeof base) => void) => {
      const copy = structuredClone(base);
      edit(copy);
      return parseClientMessage(JSON.stringify(copy));
    };
    expect(bad((c) => (c.state.tabs.items[0]!.split = 7))).toBeNull();
    expect(bad((c) => (c.state.tabs.items[0]!.split = ''))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.id = ''))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.layout = 'diagonal'))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.tabs = [301]))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.tabs = [1, 2, 3, 4, 5]))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.tabs = [301, 'x']))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits = {} as never))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0] = 3 as never))).toBeNull();
    expect(bad((c) => (c.state.tabs.splits[0]!.layout = 'horizontal'))).not.toBeNull();
  });

  it.each(['open_icon_picker', 'open_theme_picker', 'open_create_form'])(
    'reads the %s event',
    (name) => {
      expect(parseClientMessage(CLIENT_TO_PAGE.get(name)!)).toEqual({ type: name });
    },
  );

  it('reads the frame slice: the window state and the buttons of each side', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-frame')!)).toEqual({
      type: 'state',
      state: {
        frame: {
          maximized: true,
          fullscreen: false,
          active: true,
          tiled: false,
          system: true,
          leading: ['close'],
          trailing: ['minimize', 'maximize'],
        },
      },
    });
  });

  it('drops a malformed frame slice', () => {
    const good = {
      maximized: false,
      fullscreen: false,
      active: true,
      tiled: false,
      system: false,
      leading: [],
      trailing: ['close'],
    };
    const frame = (value: unknown) => ({ v: 1, type: 'state', state: { frame: value } });
    expect(parseClientMessage(JSON.stringify(frame(good)))).not.toBeNull();
    for (const bad of [
      3,
      { ...good, maximized: 1 },
      { ...good, fullscreen: null },
      { ...good, active: 'yes' },
      { ...good, tiled: undefined },
      { ...good, system: undefined },
      { ...good, system: 1 },
      { ...good, leading: 'close' },
      { ...good, trailing: ['close', 3] },
      { ...good, trailing: ['close', 'resize'] },
      { ...good, leading: ['close'], trailing: ['close'] },
    ]) {
      expect(parseClientMessage(JSON.stringify(frame(bad)))).toBeNull();
    }
  });

  // The footer's downloads indicator.
  it('reads the download_indicator slice and drops a malformed one', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-download-indicator')!)).toEqual({
      type: 'state',
      state: { download_indicator: { active: true, permille: 250, started: 2 } },
    });
    const slice = (value: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { download_indicator: value } });
    const good = { active: false, permille: 1000, started: 0 };
    expect(parseClientMessage(slice(good))).not.toBeNull();
    for (const bad of [
      null,
      { ...good, active: 1 },
      { ...good, permille: 1001 },
      { ...good, permille: -1 },
      { ...good, permille: 2.5 },
      { ...good, started: -1 },
      { active: true, permille: 1 },
    ]) {
      expect(parseClientMessage(slice(bad))).toBeNull();
    }
  });

  // Which buttons the bottom bar draws.
  it('reads the footer_buttons slice and drops a malformed one', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-footer-buttons')!)).toEqual({
      type: 'state',
      state: {
        footer_buttons: {
          profile: false,
          downloads: true,
          feedback: false,
          signedIn: true,
          avatar: 3,
        },
      },
    });
    const ok = { profile: true, downloads: true, feedback: true, account: 'guest', avatar: 0 };
    for (const bad of [
      null,
      {},
      { profile: true },
      { ...ok, profile: 1 },
      { ...ok, feedback: 'yes' },
      { ...ok, account: 'admin' },
      { profile: true, downloads: true, feedback: true },
      // The picture's number is a whole number, 0 or more.
      { profile: true, downloads: true, feedback: true, account: 'guest' },
      { ...ok, avatar: -1 },
      { ...ok, avatar: 1.5 },
      { ...ok, avatar: '2' },
    ]) {
      const json = JSON.stringify({ v: 1, type: 'state', state: { footer_buttons: bad } });
      expect(parseClientMessage(json)).toBeNull();
    }
  });

  // Balanced layout: the layout mode, Mac's two raw values Linux builds.
  it('reads the layout_mode slice and drops one that is not a mode', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-layout-mode')!)).toEqual({
      type: 'state',
      state: { layout_mode: 'balanced' },
    });
    const slice = (value: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { layout_mode: value } });
    expect(parseClientMessage(slice('performance'))).toEqual({
      type: 'state',
      state: { layout_mode: 'performance' },
    });
    for (const bad of ['comfortable', 'Balanced', '', true, 1, null, {}]) {
      expect(parseClientMessage(slice(bad))).toBeNull();
    }
  });

  // Balanced layout: "Always Show URL Path", a bool, sent only while on.
  it('reads the always_show_url_path slice and drops one that is not a bool', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-always-show-url-path')!)).toEqual({
      type: 'state',
      state: { always_show_url_path: true },
    });
    const slice = (value: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { always_show_url_path: value } });
    expect(parseClientMessage(slice(false))).toEqual({
      type: 'state',
      state: { always_show_url_path: false },
    });
    for (const bad of [1, 'on', null, {}]) {
      expect(parseClientMessage(slice(bad))).toBeNull();
    }
  });

  // Settings Advanced: "Open new tabs", a bool.
  it('reads the new_tabs_at_top slice and drops one that is not a bool', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-new-tabs-at-top')!)).toEqual({
      type: 'state',
      state: { new_tabs_at_top: true },
    });
    const slice = (value: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { new_tabs_at_top: value } });
    expect(parseClientMessage(slice(false))).toEqual({
      type: 'state',
      state: { new_tabs_at_top: false },
    });
    for (const bad of [1, 'top', null, {}]) {
      expect(parseClientMessage(slice(bad))).toBeNull();
    }
  });

  // The agents' notification cards, newest first, and the one shown.
  it('reads the agent_notifications slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-agent-notifications')!)).toEqual({
      type: 'state',
      state: {
        agent_notifications: {
          cards: [
            {
              id: 'agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF',
              title: 'Ready <b>to</b> review',
              message: 'The report is done.\nOpen it?',
              button: 'Review',
            },
            {
              id: 'agent-notification:00112233-4455-4677-8899-AABBCCDDEEFF',
              title: 'Trip ideas',
              message: 'I can compare prices.',
              button: 'Run',
            },
          ],
          current: 1,
          shown: true,
        },
      },
    });
  });

  it('drops a malformed agent_notifications slice', () => {
    const slice = (value: unknown) => ({
      v: 1,
      type: 'state',
      state: { agent_notifications: value },
    });
    const card = { id: 'a', title: 't', message: 'm', button: 'b' };
    // Whether the stack is shown, always.
    const flags = { shown: false };
    expect(
      parseClientMessage(JSON.stringify(slice({ cards: [], current: 0, ...flags }))),
    ).not.toBeNull();
    for (const bad of [
      null,
      [],
      { cards: [], ...flags },
      { current: 0, ...flags },
      { cards: {}, current: 0, ...flags },
      { cards: [card], current: -1, ...flags },
      { cards: [card], current: 0.5, ...flags },
      { cards: [card], current: 1, ...flags },
      { cards: [{ ...card, id: '' }], current: 0, ...flags },
      { cards: [{ ...card, title: 1 }], current: 0, ...flags },
      { cards: [{ ...card, message: null }], current: 0, ...flags },
      { cards: [{ id: 'a', title: 't', message: 'm' }], current: 0, ...flags },
      { cards: [card], current: 0 },
      { cards: [card], current: 0, shown: 1 },
      { cards: [card], current: 0, shown: 'yes' },
    ]) {
      expect(parseClientMessage(JSON.stringify(slice(bad)))).toBeNull();
    }
  });

  // Settings Advanced: the two tab-indicator switches, always both.
  it('reads the tab_indicators slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-tab-indicators')!)).toEqual({
      type: 'state',
      state: { tab_indicators: { open: true, unloaded: false } },
    });
  });

  it('drops a malformed tab_indicators slice', () => {
    const slice = (value: unknown) => ({ v: 1, type: 'state', state: { tab_indicators: value } });
    expect(
      parseClientMessage(JSON.stringify(slice({ open: false, unloaded: true }))),
    ).not.toBeNull();
    for (const bad of [
      3,
      null,
      {},
      { open: true },
      { unloaded: true },
      { open: 1, unloaded: true },
      { open: true, unloaded: 'yes' },
    ]) {
      expect(parseClientMessage(JSON.stringify(slice(bad)))).toBeNull();
    }
  });

  it('reads the spaces slice with the current Space', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-spaces')!)).toEqual({
      type: 'state',
      state: {
        spaces: {
          items: [
            {
              id: 'default-space',
              name: 'Default',
              color: '#3A6FF8',
              icon: 'phi:phi-icon-view-grid-add',
              theme: '',
              profile: 'Person 1',
              profile_id: 'Default',
            },
            {
              id: 's-2',
              name: 'Play "time"',
              color: '#FF8800',
              icon: '',
              theme: 'coral',
              profile: '',
              profile_id: 'Default::incognito',
            },
            {
              id: 'space.incognito.1',
              name: 'Incognito',
              color: '#5F6368',
              icon: 'emoji:1F977',
              theme: '',
              profile: '',
              profile_id: 'PhiIncognitoSpace',
              kind: 'incognito',
            },
            {
              id: 'agentspace-1',
              name: 'R1',
              color: '#8E8E93',
              icon: 'emoji:1F916',
              theme: '',
              profile: 'Person 1',
              profile_id: 'Default',
              kind: 'agent',
              badge: 'working',
              agent_image: 'agent-claude',
            },
          ],
          current: 's-2',
          profiles: [
            { id: 'Default', name: 'Person 1' },
            { id: 'Profile 1', name: 'Work "B"' },
          ],
        },
      },
    });
  });

  it('drops a malformed spaces slice', () => {
    const spaces = (value: unknown) => ({ v: 1, type: 'state', state: { spaces: value } });
    const item = {
      id: 'a',
      name: 'A',
      color: '#000',
      icon: '',
      theme: '',
      profile: '',
      profile_id: 'Default',
    };
    const profiles = [{ id: 'Default', name: 'P' }];
    expect(
      parseClientMessage(JSON.stringify(spaces({ items: [item], current: 'a', profiles }))),
    ).not.toBeNull();
    for (const bad of [
      3,
      { items: [item], profiles },
      { items: [item], current: 'a' },
      { items: [item], current: 'a', profiles: 3 },
      { items: [item], current: 'a', profiles: ['Default'] },
      { items: [item], current: 'a', profiles: [{ id: 'Default' }] },
      { items: [item], current: 'a', profiles: [{ id: 1, name: 'P' }] },
      { items: [{ ...item, profile_id: 3 }], current: 'a', profiles },
      { items: [item], current: 3, profiles },
      { items: [{ ...item, id: 1 }], current: 'a', profiles },
      { items: [{ ...item, name: null }], current: 'a', profiles },
      { items: ['a'], current: 'a', profiles },
      { items: [{ ...item, theme: 3 }], current: 'a', profiles },
      { items: [{ ...item, profile: 3 }], current: 'a', profiles },
      { items: [{ ...item, kind: 3 }], current: 'a', profiles },
      { items: [{ ...item, badge: 3 }], current: 'a', profiles },
      { items: [{ ...item, agent_image: 3 }], current: 'a', profiles },
    ]) {
      expect(parseClientMessage(JSON.stringify(spaces(bad)))).toBeNull();
    }
  });

  it("reads an agent Space's kind and badge", () => {
    const item = {
      id: 'agentspace-1',
      name: 'R1',
      color: '#8E8E93',
      icon: 'emoji:1F916',
      theme: '',
      profile: 'Person 1',
      profile_id: 'Default',
      kind: 'agent',
      badge: 'working',
    };
    expect(
      parseClientMessage(
        JSON.stringify({
          v: 1,
          type: 'state',
          state: { spaces: { items: [item], current: 'a', profiles: [] } },
        }),
      ),
    ).toEqual({
      type: 'state',
      state: { spaces: { items: [item], current: 'a', profiles: [] } },
    });
  });

  it('keeps a kind it does not know, for a later kind of Space', () => {
    const item = {
      id: 'space.agent.1',
      name: 'A',
      color: '#000',
      icon: '',
      theme: '',
      profile: '',
      profile_id: 'Default',
      kind: 'agent',
    };
    expect(
      parseClientMessage(
        JSON.stringify({
          v: 1,
          type: 'state',
          state: { spaces: { items: [item], current: 'a', profiles: [] } },
        }),
      ),
    ).toEqual({
      type: 'state',
      state: { spaces: { items: [item], current: 'a', profiles: [] } },
    });
  });

  it('reads the New Space form\u2019s profile events', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('space_profile')!)).toEqual({
      type: 'space_profile',
      profile: 'Profile 1',
    });
    expect(parseClientMessage(CLIENT_TO_PAGE.get('open_profile_dialog')!)).toEqual({
      type: 'open_profile_dialog',
    });
    expect(parseClientMessage('{"v":1,"type":"space_profile"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"space_profile","profile":""}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"space_profile","profile":2}')).toBeNull();
  });

  it('reads the space_create_result event', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('space_create_result')!)).toEqual({
      type: 'space_create_result',
      ok: false,
    });
    expect(parseClientMessage('{"v":1,"type":"space_create_result","ok":true}')).toEqual({
      type: 'space_create_result',
      ok: true,
    });
  });

  it('drops a space_create_result without a boolean ok', () => {
    expect(parseClientMessage('{"v":1,"type":"space_create_result"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"space_create_result","ok":1}')).toBeNull();
  });

  // The Space icon picker opened or closed in the overlay.
  it('reads the icon_picker_state event and drops one without a boolean', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('icon_picker_state')!)).toEqual({
      type: 'icon_picker_state',
      open: true,
    });
    expect(parseClientMessage('{"v":1,"type":"icon_picker_state","open":false}')).toEqual({
      type: 'icon_picker_state',
      open: false,
    });
    expect(parseClientMessage('{"v":1,"type":"icon_picker_state"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"icon_picker_state","open":"yes"}')).toBeNull();
  });

  it('reads the address_panel_state event and drops one without a boolean', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('address_panel_state')!)).toEqual({
      type: 'address_panel_state',
      open: true,
    });
    expect(parseClientMessage('{"v":1,"type":"address_panel_state","open":false}')).toEqual({
      type: 'address_panel_state',
      open: false,
    });
    expect(parseClientMessage('{"v":1,"type":"address_panel_state"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"address_panel_state","open":1}')).toBeNull();
  });

  it('reads the extensions_popup event and drops one without a boolean', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('extensions_popup')!)).toEqual({
      type: 'extensions_popup',
      open: true,
    });
    expect(parseClientMessage('{"v":1,"type":"extensions_popup"}')).toBeNull();
  });

  it('reads the overlay_open event and drops one without a boolean', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('overlay_open')!)).toEqual({
      type: 'overlay_open',
      open: true,
    });
    expect(parseClientMessage('{"v":1,"type":"overlay_open","open":1}')).toBeNull();
  });

  it('reads the pointer_zone event in each zone and drops an unknown one', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('pointer_zone')!)).toEqual({
      type: 'pointer_zone',
      zone: 'left_edge',
    });
    for (const zone of ['elsewhere', 'beside_cover', 'past_left']) {
      expect(parseClientMessage(JSON.stringify({ v: 1, type: 'pointer_zone', zone }))).toEqual({
        type: 'pointer_zone',
        zone,
      });
    }
    expect(parseClientMessage('{"v":1,"type":"pointer_zone","zone":"right_edge"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"pointer_zone"}')).toBeNull();
  });

  it('reads the site_menu_open event and drops one without a boolean', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('site_menu_open')!)).toEqual({
      type: 'site_menu_open',
      open: true,
    });
    expect(parseClientMessage('{"v":1,"type":"site_menu_open","open":false}')).toEqual({
      type: 'site_menu_open',
      open: false,
    });
    expect(parseClientMessage('{"v":1,"type":"site_menu_open"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"site_menu_open","open":1}')).toBeNull();
  });

  it('reads the open_downloads event and drops one of another version', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('open_downloads')!)).toEqual({
      type: 'open_downloads',
    });
    expect(parseClientMessage('{"v":2,"type":"open_downloads"}')).toBeNull();
  });

  it('reads the address_panel_closed_by_press event', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('address_panel_closed_by_press')!)).toEqual({
      type: 'address_panel_closed_by_press',
    });
    expect(parseClientMessage('{"v":2,"type":"address_panel_closed_by_press"}')).toBeNull();
    expect(parseClientMessage('{"type":"address_panel_closed_by_press"}')).toBeNull();
  });

  it('reads the focus_address_bar event', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('focus_address_bar')!)).toEqual({
      type: 'focus_address_bar',
    });
  });

  it('reads the copy_url event', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('copy_url')!)).toEqual({
      type: 'copy_url',
      text: 'https://example.com/a?q=1',
    });
  });

  it('drops a copy_url of another version, without a text, or with an empty one', () => {
    expect(parseClientMessage('{"v":2,"type":"copy_url","text":"https://a.test/"}')).toBeNull();
    expect(parseClientMessage('{"type":"copy_url","text":"https://a.test/"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"copy_url"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"copy_url","text":""}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"copy_url","text":7}')).toBeNull();
  });

  it('drops a focus_address_bar of another version or without one', () => {
    expect(parseClientMessage('{"v":2,"type":"focus_address_bar"}')).toBeNull();
    expect(parseClientMessage('{"type":"focus_address_bar"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"focus_address_bar"')).toBeNull();
  });

  it('reads the full state', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state')!)).toEqual({
      type: 'state',
      state: {
        versions: { framework_abi: 10, shell_abi: 3 },
        sidebar: { width: 260 },
        placeholder: { active: false },
      },
    });
  });

  it('reads the window slice of an incognito window', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-incognito')!)).toEqual({
      type: 'state',
      state: {
        versions: { framework_abi: 11, shell_abi: 21 },
        window: { mode: 'incognito' },
        sidebar: { width: 260 },
        placeholder: { active: false },
      },
    });
  });

  // Linux-differs: the fresh sign-in's window; Choice: it is told
  // its mode, and reports sign_in_area with content_rect's members.
  it('SignInStrip parses window mode sign_in', () => {
    expect(
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { window: { mode: 'sign_in' } } }),
      ),
    ).toEqual({ type: 'state', state: { window: { mode: 'sign_in' } } });
  });

  it('SignInStrip writes sign_in_area as the client reads it', () => {
    expect(
      JSON.parse(encodePageMessage({ type: 'sign_in_area', x: 0, y: 28, width: 640, height: 772 })),
    ).toEqual({ v: 1, type: 'sign_in_area', x: 0, y: 28, width: 640, height: 772 });
  });

  it('refuses a window slice with an unknown mode', () => {
    expect(
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { window: { mode: 'private' } } }),
      ),
    ).toBeNull();
  });

  it('reads the content_fullscreen slice', () => {
    expect(
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { content_fullscreen: { active: true } } }),
      ),
    ).toEqual({ type: 'state', state: { content_fullscreen: { active: true } } });
  });

  it('refuses a content_fullscreen slice without a boolean active', () => {
    expect(
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { content_fullscreen: { active: 'yes' } } }),
      ),
    ).toBeNull();
    expect(
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { content_fullscreen: {} } }),
      ),
    ).toBeNull();
  });

  it('reads the placeholder slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-placeholder')!)).toEqual({
      type: 'state',
      state: { placeholder: { active: true } },
    });
  });

  it('reads a state that carries one slice only', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-sidebar-only')!)).toEqual({
      type: 'state',
      state: { sidebar: { width: 320 } },
    });
  });

  // Choice (the slice's form): `hidden` true is kept; any other
  // value reads shown and is dropped, the slice stays.
  it('keeps a hidden sidebar and drops a hidden that is not true', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-sidebar-hidden')!)).toEqual({
      type: 'state',
      state: { sidebar: { width: 320, hidden: true } },
    });
    for (const hidden of ['yes', 1, false, null]) {
      expect(
        parseClientMessage(
          JSON.stringify({ v: 1, type: 'state', state: { sidebar: { width: 320, hidden } } }),
        ),
      ).toEqual({ type: 'state', state: { sidebar: { width: 320 } } });
    }
  });

  it('reads the narrowest width the client names for the sidebar', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-sidebar-min-width')!)).toEqual({
      type: 'state',
      state: { sidebar: { width: 230, min_width: 230 } },
    });
  });

  it('reads the tabs and nav slices', () => {
    const tab = {
      title: '',
      url: '',
      active: false,
      loading: false,
      unloaded: false,
      audible: false,
      muted: false,
      favicon: 0,
    };
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-tabs')!)).toEqual({
      type: 'state',
      state: {
        tabs: {
          items: [
            {
              ...tab,
              id: 101,
              title: 'Example Domain',
              url: 'https://example.com/',
              visible_url: 'https://example.com/',
              active: true,
              favicon: 3,
            },
            {
              ...tab,
              id: 102,
              title: 'Playing',
              url: 'https://example.org/video',
              visible_url: 'https://example.org/next',
              loading: true,
              audible: true,
            },
            {
              ...tab,
              id: 103,
              url: 'https://example.net/dormant',
              visible_url: 'https://example.net/dormant',
              unloaded: true,
              muted: true,
              favicon: 1,
            },
          ],
        },
        nav: {
          url: 'https://example.com/',
          copy_url: 'https://example.com/',
          title: 'Example Domain',
          not_secure: '',
          can_go_back: true,
          can_go_forward: false,
          loading: false,
          reader: false,
          page_color: '',
          progress: 1,
        },
      },
    });
  });

  it('reads the pinned slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-pinned')!)).toEqual({
      type: 'state',
      state: {
        pinned: {
          items: [
            {
              guid: '4F2A-1',
              title: 'Saved title',
              url: 'https://example.com/',
              icon: '',
              tab: 101,
              active: true,
              unloaded: false,
              favicon: 3,
              stored: 0,
            },
            {
              guid: '9C07-2',
              title: 'Saved',
              url: 'https://example.org/',
              icon: 'phi:phi-icon-mail',
              tab: 0,
              active: false,
              unloaded: false,
              favicon: 0,
              stored: 2718,
            },
          ],
        },
      },
    });
  });

  it('reads a pinned split as one item with its second pane', () => {
    const parsed = parseClientMessage(CLIENT_TO_PAGE.get('state-pinned-split')!);
    expect(parsed).toMatchObject({
      type: 'state',
      state: {
        pinned: {
          items: [
            { guid: '9C07-2' },
            {
              guid: '5B1E-3',
              tab: 101,
              active: false,
              panes: [{ guid: '5B1E-4', title: 'Right', tab: 102, active: true, favicon: 4 }],
            },
          ],
        },
      },
    });
    expect(parsed?.type === 'state' && parsed.state.pinned?.items[0]?.panes).toBe(undefined);
  });

  it('reads a pinned split of three or four as one item with its other panes', () => {
    const parsed = parseClientMessage(CLIENT_TO_PAGE.get('state-pinned-split-wide')!);
    const items = parsed?.type === 'state' ? parsed.state.pinned?.items : undefined;
    expect(items?.map((item) => item.guid)).toEqual(['U3-1', 'U4-1']);
    expect(items?.[0]?.panes?.map((pane) => pane.guid)).toEqual(['U3-2', 'U3-3']);
    expect(items?.[0]?.panes?.[0]?.active).toBe(true);
    expect(items?.[1]?.panes?.map((pane) => pane.guid)).toEqual(['U4-2', 'U4-3', 'U4-4']);
  });

  it('drops a pinned slice whose panes are malformed', () => {
    const pane = {
      guid: 'r',
      title: '',
      url: '',
      icon: '',
      tab: 0,
      active: false,
      unloaded: false,
      favicon: 0,
      stored: 0,
    };
    const cell = { ...pane, guid: 'l' };
    const msg = (panes: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { pinned: { items: [{ ...cell, panes }] } } });
    const others = (n: number) =>
      Array.from({ length: n }, (_, i) => ({ ...pane, guid: `p${String(i)}` }));
    // One to three panes after the first: a split of two to four.
    expect(parseClientMessage(msg(others(1)))).not.toBeNull();
    expect(parseClientMessage(msg(others(2)))).not.toBeNull();
    expect(parseClientMessage(msg(others(3)))).not.toBeNull();
    expect(parseClientMessage(msg([]))).toBeNull();
    expect(parseClientMessage(msg(others(4)))).toBeNull();
    expect(parseClientMessage(msg([pane, { ...pane, guid: '' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...pane, guid: '' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...pane, panes: [pane] }]))).toBeNull();
    expect(parseClientMessage(msg('r'))).toBeNull();
  });

  it('drops a pinned slice with a malformed cell', () => {
    const cell = {
      guid: 'g',
      title: '',
      url: '',
      icon: '',
      tab: 0,
      active: false,
      unloaded: false,
      favicon: 0,
      stored: 0,
    };
    const msg = (items: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { pinned: { items } } });
    expect(parseClientMessage(msg([cell]))).not.toBeNull();
    expect(parseClientMessage(msg([{ ...cell, guid: '' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...cell, tab: -1 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...cell, active: 1 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...cell, stored: -1 }]))).toBeNull();
    expect(parseClientMessage(msg('x'))).toBeNull();
  });

  // The presented instance's extensions.
  it('reads the extensions slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-extensions')!)).toEqual({
      type: 'state',
      state: {
        extensions: {
          items: [
            {
              id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
              name: 'Exp Popup',
              pinned: true,
              pinned_index: 0,
              badge_text: '7',
              badge_background: '#FFFF0000',
              badge_text_color: '#FF202124',
              visible: true,
              enabled: true,
              grayscale: false,
              icon: '/exticon/3/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/2718.png',
            },
            {
              id: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
              name: 'Exp "Cmd"',
              pinned: false,
              pinned_index: -1,
              badge_text: '',
              badge_background: '',
              badge_text_color: '',
              visible: false,
              enabled: false,
              grayscale: true,
              icon: '',
            },
          ],
        },
      },
    });
  });

  it('drops an extensions slice with a malformed item', () => {
    const item = {
      id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
      name: 'N',
      pinned: false,
      pinned_index: -1,
      badge_text: '',
      badge_background: '',
      badge_text_color: '',
      visible: true,
      enabled: true,
      grayscale: false,
      icon: '',
    };
    const msg = (items: unknown) =>
      JSON.stringify({ v: 1, type: 'state', state: { extensions: { items } } });
    expect(parseClientMessage(msg([item]))).not.toBeNull();
    expect(parseClientMessage(msg([{ ...item, id: 'short' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, id: 'z'.repeat(32) }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, name: 3 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, pinned: 'yes' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, pinned_index: 1.5 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, pinned_index: -2 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, badge_text: null }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, badge_background: 'red' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, badge_text_color: '#FFF' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, visible: 0 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, enabled: 0 }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, grayscale: 0 }]))).toBeNull();
    // The icon is the client's resource or nothing.
    expect(parseClientMessage(msg([{ ...item, icon: 'https://x/i.png' }]))).toBeNull();
    expect(parseClientMessage(msg([{ ...item, icon: 7 }]))).toBeNull();
    expect(parseClientMessage(msg(['x']))).toBeNull();
    expect(parseClientMessage(msg('x'))).toBeNull();
  });

  it('reads the open_pin_icon_picker event', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('open_pin_icon_picker')!)).toEqual({
      type: 'open_pin_icon_picker',
      guid: '4F2A-1',
    });
    expect(parseClientMessage('{"v":1,"type":"open_pin_icon_picker"}')).toBeNull();
  });

  it('reads the pin_icon_picker_state event and drops one without its members', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('pin_icon_picker_state')!)).toEqual({
      type: 'pin_icon_picker_state',
      open: true,
      guid: '4F2A-1',
    });
    expect(
      parseClientMessage('{"v":1,"type":"pin_icon_picker_state","open":false,"guid":"a"}'),
    ).toEqual({
      type: 'pin_icon_picker_state',
      open: false,
      guid: 'a',
    });
    for (const bad of [
      '{"v":1,"type":"pin_icon_picker_state","guid":"a"}',
      '{"v":1,"type":"pin_icon_picker_state","open":true}',
      '{"v":1,"type":"pin_icon_picker_state","open":true,"guid":""}',
      '{"v":1,"type":"pin_icon_picker_state","open":"yes","guid":"a"}',
    ]) {
      expect(parseClientMessage(bad)).toBeNull();
    }
  });

  it('reads an empty tab list and a nav without a tab', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-tabs-empty')!)).toEqual({
      type: 'state',
      state: {
        tabs: { items: [] },
        nav: {
          url: '',
          copy_url: '',
          title: '',
          not_secure: '',
          can_go_back: false,
          can_go_forward: false,
          loading: false,
          reader: false,
          page_color: '',
          progress: 1,
        },
      },
    });
  });

  it('reads a state that carries nav only', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-nav-only')!)).toEqual({
      type: 'state',
      state: {
        nav: {
          url: 'https://example.com/a?q=1',
          copy_url: 'https://example.com/a?q=1',
          title: 'A page',
          not_secure: 'http',
          can_go_back: false,
          can_go_forward: true,
          loading: true,
          reader: false,
          page_color: '#1e3a5f',
          progress: 0.4,
        },
      },
    });
  });

  // The page colour and the load progress (README "Slices tabs and nav").
  it('rejects a nav slice whose page colour or progress is of the wrong kind', () => {
    const nav = {
      url: '',
      copy_url: '',
      title: '',
      not_secure: '',
      can_go_back: false,
      can_go_forward: false,
      loading: false,
      reader: false,
    };
    const parse = (extra: Record<string, unknown>) =>
      parseClientMessage(
        JSON.stringify({ v: 1, type: 'state', state: { nav: { ...nav, ...extra } } }),
      );
    expect(parse({ page_color: '#1e3a5f', progress: 0.5 })).not.toBeNull();
    expect(parse({})).not.toBeNull(); // An older client: neither member.
    expect(parse({ page_color: 3 })).toBeNull();
    expect(parse({ page_color: '1e3a5f' })).toBeNull();
    expect(parse({ progress: '0.5' })).toBeNull();
    expect(parse({ progress: Number.NaN })).toBeNull();
  });

  it('ignores a slice a later client adds', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-unknown-slice')!)).toEqual({
      type: 'state',
      state: { sidebar: { width: 300 } },
    });
  });
});

describe('page -> client fixtures', () => {
  const MESSAGES: Record<string, PageMessage> = {
    content_rect: { type: 'content_rect', x: 260, y: 0, width: 1020, height: 800 },
    set_sidebar_width: { type: 'set_sidebar_width', width: 320 },
    split_style: {
      type: 'split_style',
      focus: '#D95757FF',
      background: '#E4A2A0FF',
      divider: '#FAFAFAFF',
      border: '#0000000A',
    },
    island_colors: {
      type: 'island_colors',
      ground: '#B5D896FF',
      glyph: '#000000D9',
      hover: '#00000014',
    },
    tab_select: { type: 'tab_select', id: 101 },
    tab_close: { type: 'tab_close', id: 101 },
    tab_remove_from_split: { type: 'tab_remove_from_split', id: 101 },
    tab_double_click: {
      type: 'tab_double_click',
      id: 101,
      ctrl: false,
      shift: true,
      alt: false,
      meta: false,
    },
    tab_new: { type: 'tab_new' },
    tab_set_muted: { type: 'tab_set_muted', id: 102, muted: true },
    tab_move: { type: 'tab_move', id: 101, before: 103 },
    tab_reopen: { type: 'tab_reopen' },
    toggle_sidebar: { type: 'toggle_sidebar' },
    content_cover: { type: 'content_cover', left: 240, duration_ms: 0 },
    nav_back: { type: 'nav_back' },
    nav_forward: { type: 'nav_forward' },
    nav_reload: { type: 'nav_reload' },
    nav_stop: { type: 'nav_stop' },
    navigate: { type: 'navigate', text: 'hello world' },
    address_panel: { type: 'address_panel', text: 'phi://settings', x: 8, y: 96, width: 460 },
    focus_content: { type: 'focus_content' },
    reader_toggle: { type: 'reader_toggle' },
    space_select: { type: 'space_select', space_id: 's-2' },
    space_card: {
      type: 'space_card',
      name: 'Gamma',
      profile: 'Work',
      index: 2,
      accent: '#3aa4d5',
      dark: false,
      x: 70,
      y: 50,
    },
    space_card_hide: { type: 'space_card_hide' },
    space_create: {
      type: 'space_create',
      name: 'Work "A"',
      icon: 'phi:phi-icon-mail',
      theme: 'mint',
      color: '#8AE25A',
      profile: 'Profile 1',
    },
    space_profile_menu: { type: 'space_profile_menu', x: 180, y: 96 },
    space_profile_create: { type: 'space_profile_create', text: 'Work' },
    tab_menu: { type: 'tab_menu', id: 101, x: 120, y: 340 },
    area_menu: { type: 'area_menu', x: 80, y: 500 },
    space_overflow: { type: 'space_overflow', x: 230, y: 60 },
    app_menu: { type: 'app_menu', x: 250, y: 32, width: 24, height: 24 },
    site_menu: { type: 'site_menu', x: 618, y: 6, width: 24, height: 24 },
    app_menu_right: { type: 'app_menu', x: 708, y: 8, width: 24, height: 24, right: true },
    downloads: {
      type: 'downloads',
      footer: true,
      x: 16,
      y: 660,
      width: 24,
      height: 24,
      view_width: 1000,
      view_height: 700,
    },
    more_press: { type: 'more_press', left: true },
    search_tabs: { type: 'search_tabs', x: 200, y: 8, width: 24, height: 24 },
    search_tabs_press: {
      type: 'search_tabs_press',
      left: true,
      x: 200,
      y: 8,
      width: 24,
      height: 24,
    },
    downloads_button: {
      type: 'downloads_button',
      x: 16,
      y: 660,
      width: 24,
      height: 24,
      view_width: 1000,
      view_height: 700,
    },
    downloads_button_press: { type: 'downloads_button_press', left: true },
    profile_menu: { type: 'profile_menu', x: 8, y: 660, width: 24, height: 24 },
    feedback_button: { type: 'feedback_button' },
    extensions_menu: {
      type: 'extensions_menu',
      x: 228,
      y: 52,
      width: 24,
      height: 24,
      view_width: 1000,
      view_height: 700,
    },
    extensions_press: { type: 'extensions_press', left: true },
    extension_action: {
      type: 'extension_action',
      extension: 'a'.repeat(32),
      x: 180,
      y: 52,
      width: 24,
      height: 24,
      menu_x: 180,
      menu_y: 76,
    },
    extension_context: { type: 'extension_context', extension: 'a'.repeat(32), x: 180, y: 76 },
    extensions_button: {
      type: 'extensions_button',
      x: 228,
      y: 52,
      width: 24,
      height: 24,
    },
    icon_picker: {
      type: 'icon_picker',
      space_id: 's-2',
      x: 159,
      y: 40,
      width: 24,
      height: 24,
      view_width: 1000,
      view_height: 700,
    },
    theme_picker: {
      type: 'theme_picker',
      space_id: 's-2',
      x: 159,
      y: 40,
      width: 24,
      height: 24,
      view_width: 1000,
      view_height: 700,
    },
    pin_click: { type: 'pin_click', guid: '4F2A-1' },
    pin_return: { type: 'pin_return', guid: '4F2A-1' },
    pin_close: { type: 'pin_close', guid: '4F2A-1' },
    pin_menu: { type: 'pin_menu', guid: '4F2A-1', x: 40, y: 120 },
    pin_move: { type: 'pin_move', guid: '4F2A-1', before_guid: '4F2A-2' },
    pin_icon_picker: {
      type: 'pin_icon_picker',
      guid: '4F2A-1',
      x: 12,
      y: 70,
      width: 36,
      height: 36,
      view_width: 1000,
      view_height: 700,
    },
    bm_click: { type: 'bm_click', guid: 'B-1' },
    bm_root_toggle: { type: 'bm_root_toggle' },
    bm_menu: { type: 'bm_menu', guid: 'B-1', x: 40, y: 120 },
    bm_rename: { type: 'bm_rename', guid: 'F-1', text: 'Reading list' },
    bm_edit_end: { type: 'bm_edit_end' },
    window_minimize: { type: 'window_minimize' },
    window_maximize: { type: 'window_maximize' },
    window_restore: { type: 'window_restore' },
    window_close: { type: 'window_close' },
    notification_accept: {
      type: 'notification_accept',
      guid: 'agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF',
    },
    notification_reject: {
      type: 'notification_reject',
      guid: 'agent-notification:6F9619FF-8B86-4011-B42D-00C04FC964FF',
    },
    notification_previous: { type: 'notification_previous' },
    notification_next: { type: 'notification_next' },
    notification_hide: { type: 'notification_hide' },
    notification_show: { type: 'notification_show' },
    notification_menu: { type: 'notification_menu', x: 214, y: 702 },
  };

  it('has the fixtures this test knows about, and no others', () => {
    expect([...PAGE_TO_CLIENT.keys()].sort()).toEqual(Object.keys(MESSAGES).sort());
  });

  it.each(Object.entries(MESSAGES))('encodes %s exactly as its fixture', (name, message) => {
    expect(JSON.parse(encodePageMessage(message))).toEqual(JSON.parse(PAGE_TO_CLIENT.get(name)!));
  });

  it('writes the version first and no whitespace', () => {
    expect(encodePageMessage({ type: 'set_sidebar_width', width: 320 })).toBe(
      '{"v":1,"type":"set_sidebar_width","width":320}',
    );
  });
});

describe('parseClientMessage rejects what it cannot trust', () => {
  const GOOD_TAB = {
    id: 1,
    title: 't',
    url: 'u',
    active: false,
    loading: false,
    unloaded: false,
    audible: false,
    muted: false,
    favicon: 0,
  };
  const GOOD_NAV = {
    url: '',
    copy_url: '',
    title: '',
    not_secure: '',
    can_go_back: false,
    can_go_forward: false,
    loading: false,
    reader: false,
  };
  const withTabs = (items: unknown) => ({
    v: 1,
    type: 'state',
    state: { tabs: { items } },
  });
  const withNav = (nav: unknown) => ({ v: 1, type: 'state', state: { nav } });
  const GOOD_STATE = { v: 1, type: 'state', state: { sidebar: { width: 260 } } };
  const bad: [string, unknown][] = [
    ['not JSON', '{'],
    ['not an object', '[]'],
    ['no version', { type: 'state', state: {} }],
    ['another version', { ...GOOD_STATE, v: 2 }],
    ['a non-integer version', { ...GOOD_STATE, v: 1.5 }],
    ['an unknown type', { v: 1, type: 'nope' }],
    ['no type', { v: 1 }],
    ['state that is not an object', { v: 1, type: 'state', state: 3 }],
    ['state missing', { v: 1, type: 'state' }],
    ['a sidebar without width', { ...GOOD_STATE, state: { sidebar: {} } }],
    ['a sidebar width that is a string', { ...GOOD_STATE, state: { sidebar: { width: '9' } } }],
    [
      'a sidebar narrowest width that is a string',
      { ...GOOD_STATE, state: { sidebar: { width: 260, min_width: '230' } } },
    ],
    ['a fractional sidebar width', { ...GOOD_STATE, state: { sidebar: { width: 260.5 } } }],
    ['a placeholder without active', { ...GOOD_STATE, state: { placeholder: {} } }],
    [
      'a placeholder whose active is a string',
      { ...GOOD_STATE, state: { placeholder: { active: 'yes' } } },
    ],
    ['sidebar that is null', { ...GOOD_STATE, state: { sidebar: null } }],
    ['versions with a missing member', { ...GOOD_STATE, state: { versions: { shell_abi: 1 } } }],
    [
      'versions with a negative member',
      { ...GOOD_STATE, state: { versions: { framework_abi: -1, shell_abi: 1 } } },
    ],
    ['tabs that is null', { ...GOOD_STATE, state: { tabs: null } }],
    ['tabs without items', { ...GOOD_STATE, state: { tabs: {} } }],
    ['tabs whose items is not an array', withTabs({})],
    ['a tab that is not an object', withTabs([3])],
    ['a tab with a string id', withTabs([{ ...GOOD_TAB, id: '1' }])],
    ['a tab with a fractional id', withTabs([{ ...GOOD_TAB, id: 1.5 }])],
    ['a tab without id', withTabs([{ ...GOOD_TAB, id: undefined }])],
    ['a tab with a numeric title', withTabs([{ ...GOOD_TAB, title: 4 }])],
    ['a tab with a numeric url', withTabs([{ ...GOOD_TAB, url: 4 }])],
    ['a tab with a string active', withTabs([{ ...GOOD_TAB, active: 'yes' }])],
    ['a tab with a string loading', withTabs([{ ...GOOD_TAB, loading: 1 }])],
    ['a tab with a string unloaded', withTabs([{ ...GOOD_TAB, unloaded: 1 }])],
    ['a tab with a string audible', withTabs([{ ...GOOD_TAB, audible: 1 }])],
    ['a tab with a string muted', withTabs([{ ...GOOD_TAB, muted: 1 }])],
    ['a tab with a negative favicon', withTabs([{ ...GOOD_TAB, favicon: -1 }])],
    ['a bad tab after a good one', withTabs([GOOD_TAB, { ...GOOD_TAB, id: 'x' }])],
    ['nav that is null', withNav(null)],
    ['nav with a numeric url', withNav({ ...GOOD_NAV, url: 1 })],
    ['nav with a string can_go_back', withNav({ ...GOOD_NAV, can_go_back: 'y' })],
    ['nav with a string can_go_forward', withNav({ ...GOOD_NAV, can_go_forward: 'y' })],
    ['nav with a string loading', withNav({ ...GOOD_NAV, loading: 'y' })],
    ['nav with a string reader', withNav({ ...GOOD_NAV, reader: 'y' })],
    ['nav without reader', withNav({ ...GOOD_NAV, reader: undefined })],
    ['nav without url', withNav({ ...GOOD_NAV, url: undefined })],
    ['nav without copy_url', withNav({ ...GOOD_NAV, copy_url: undefined })],
    ['nav with a numeric copy_url', withNav({ ...GOOD_NAV, copy_url: 1 })],
    ['nav without title', withNav({ ...GOOD_NAV, title: undefined })],
    ['nav without not_secure', withNav({ ...GOOD_NAV, not_secure: undefined })],
    ['nav with an unknown not_secure', withNav({ ...GOOD_NAV, not_secure: 'yes' })],
  ];

  it.each(bad)('rejects %s', (_name, value) => {
    expect(
      parseClientMessage(typeof value === 'string' ? value : JSON.stringify(value)),
    ).toBeNull();
  });

  it('rejects a message that is not a string', () => {
    expect(parseClientMessage({ v: 1, type: 'state', state: {} })).toBeNull();
    expect(parseClientMessage(undefined)).toBeNull();
  });

  it('accepts an empty state (nothing changed)', () => {
    expect(parseClientMessage(JSON.stringify({ v: 1, type: 'state', state: {} }))).toEqual({
      type: 'state',
      state: {},
    });
  });
});

describe('bookmarks slice and event', () => {
  const ROW = {
    guid: 'B-1',
    title: 'T',
    url: 'https://a/',
    folder: false,
    level: 1,
    expanded: false,
    tab: 0,
    active: false,
    unloaded: false,
    audible: false,
    muted: false,
    favicon: 0,
    stored: 0,
  };
  const message = (bookmarks: unknown) =>
    JSON.stringify({ v: 1, type: 'state', state: { bookmarks } });
  const section = (extra: Record<string, unknown> = {}) => ({
    shown: true,
    title: 'S',
    expanded: true,
    items: [ROW],
    ...extra,
  });

  it('reads the bookmarks slice', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('state-bookmarks')!)).toEqual({
      type: 'state',
      state: {
        bookmarks: {
          shown: true,
          title: 'Work',
          expanded: true,
          items: [
            {
              guid: 'F-1',
              title: 'Reading',
              url: '',
              folder: true,
              level: 1,
              expanded: true,
              tab: 0,
              active: false,
              unloaded: false,
              audible: false,
              muted: false,
              favicon: 0,
              stored: 0,
            },
            {
              guid: 'B-1',
              title: 'Saved title',
              url: 'https://example.com/saved',
              folder: false,
              level: 2,
              expanded: false,
              tab: 101,
              active: true,
              unloaded: false,
              audible: true,
              muted: false,
              favicon: 3,
              stored: 0,
            },
            {
              guid: 'B-2',
              title: 'Closed',
              url: 'https://example.org/',
              folder: false,
              level: 2,
              expanded: false,
              tab: 0,
              active: false,
              unloaded: false,
              audible: false,
              muted: false,
              favicon: 0,
              stored: 2718,
            },
            {
              guid: 'B-3',
              title: 'Left',
              url: 'https://example.com/left',
              folder: false,
              level: 1,
              expanded: false,
              tab: 0,
              active: false,
              unloaded: false,
              audible: false,
              muted: false,
              favicon: 0,
              stored: 0,
              panes: [
                { url: 'https://www.example.net/right', title: '', stored: 5 },
                { url: 'https://example.org/third', title: 'Third', stored: 0 },
              ],
            },
            {
              guid: 'B-4',
              title: 'Open split',
              url: 'https://example.com/one',
              folder: false,
              level: 1,
              expanded: false,
              tab: 201,
              active: false,
              unloaded: false,
              audible: false,
              muted: false,
              favicon: 6,
              stored: 0,
              panes: [
                {
                  url: 'https://example.com/two',
                  title: 'Two',
                  stored: 0,
                  live: { tab: 202, favicon: 4, unloaded: false, audible: true, muted: false },
                },
                {
                  url: 'https://example.com/three',
                  title: '',
                  stored: 8,
                  live: { tab: 203, favicon: 0, unloaded: true, audible: false, muted: false },
                },
              ],
            },
          ],
        },
      },
    });
  });

  it('reads a section that is not shown, with no rows', () => {
    expect(parseClientMessage(message(section({ shown: false, items: [] })))).not.toBeNull();
  });

  it.each([
    ['not an object', 3],
    ['no shown', section({ shown: undefined })],
    ['a title that is not text', section({ title: 1 })],
    ['an expanded that is not boolean', section({ expanded: 'yes' })],
    ['items that are not a list', section({ items: {} })],
    ['a row without a guid', section({ items: [{ ...ROW, guid: '' }] })],
    ['a row with a negative level', section({ items: [{ ...ROW, level: -1 }] })],
    ['a row with level 0', section({ items: [{ ...ROW, level: 0 }] })],
    ['a row whose folder flag is not boolean', section({ items: [{ ...ROW, folder: 1 }] })],
    ['a row with a fractional tab', section({ items: [{ ...ROW, tab: 1.5 }] })],
    ['a row with a muted that is not boolean', section({ items: [{ ...ROW, muted: 0 }] })],
    ['panes that are not a list', section({ items: [{ ...ROW, panes: {} }] })],
    [
      'a pane without a url',
      section({ items: [{ ...ROW, panes: [{ url: '', title: '', stored: 0 }] }] }),
    ],
    [
      'a pane whose title is not text',
      section({ items: [{ ...ROW, panes: [{ url: 'https://b/', title: 1, stored: 0 }] }] }),
    ],
    [
      'a pane with a fractional stored',
      section({ items: [{ ...ROW, panes: [{ url: 'https://b/', title: '', stored: 0.5 }] }] }),
    ],
    [
      'a pane with a tab that is not a count',
      section({
        items: [
          {
            ...ROW,
            panes: [
              {
                url: 'https://b/',
                title: '',
                stored: 0,
                tab: -1,
                favicon: 0,
                unloaded: false,
                audible: false,
                muted: false,
              },
            ],
          },
        ],
      }),
    ],
    [
      'a pane with a tab but no muted flag',
      section({
        items: [
          {
            ...ROW,
            panes: [
              {
                url: 'https://b/',
                title: '',
                stored: 0,
                tab: 4,
                favicon: 0,
                unloaded: false,
                audible: false,
              },
            ],
          },
        ],
      }),
    ],
    [
      'more than three panes',
      section({
        items: [{ ...ROW, panes: Array(4).fill({ url: 'https://b/', title: '', stored: 0 }) }],
      }),
    ],
  ])('drops a bookmarks slice with %s', (_name, bookmarks) => {
    expect(parseClientMessage(message(bookmarks))).toBeNull();
  });

  it('reads the bookmark_edit event and drops one without a guid', () => {
    expect(parseClientMessage(CLIENT_TO_PAGE.get('bookmark_edit')!)).toEqual({
      type: 'bookmark_edit',
      guid: 'F-1',
    });
    expect(parseClientMessage('{"v":1,"type":"bookmark_edit"}')).toBeNull();
    expect(parseClientMessage('{"v":1,"type":"bookmark_edit","guid":""}')).toBeNull();
  });
});
