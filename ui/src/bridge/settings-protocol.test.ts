// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  encodeSettingsMessage,
  parseSettingsState,
  type SettingsPageMessage,
} from './settings-protocol';

const STATE = (members: string) =>
  `{"v":1,"type":"set_state","account":"guest","new_tab":"ntp","settings_profile":"","engines":[],"engine":"","download_dir":"","profiles":[]${members}}`;

describe('parseSettingsState', () => {
  it('reads the account, the new-tab behaviour and the engines', () => {
    expect(
      parseSettingsState(
        '{"v":1,"type":"set_state","account":"signedIn","new_tab":"omnibox",' +
          '"settings_profile":"P 1","engines":[{"keyword":"a.com","name":"A"}],"engine":"a.com",' +
          '"download_dir":"/home/u/Downloads","profiles":[{"id":"Default",' +
          '"name":"Person 1","default":true,"spaces":2},{"id":"P 1","name":"Work",' +
          '"default":false,"spaces":0}]}',
      ),
    ).toEqual({
      account: 'signedIn',
      signInSupported: true,
      newTab: 'omnibox',
      settingsProfile: 'P 1',
      settingsLoading: false,
      engines: [{ keyword: 'a.com', name: 'A' }],
      engine: 'a.com',
      downloadDir: '/home/u/Downloads',
      archiveAfter: null,
      archiveError: false,
      contentBlocking: null,
      contentBlockingAdd: null,
      shortcuts: [],
      shortcutKey: null,
      shortcutSaveFailed: false,
      profiles: [
        { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
        { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
      ],
      spaces: [],
      defaultSpace: '',
      pinScope: 'profile',
      pinScopeResult: null,
      spaceCreate: null,
      createdProfile: '',
      renameFailed: false,
      deleteFailed: null,
      developerMode: false,
      doubleClickToCloseTabs: false,
      groupTabsOpenedFromLinks: false,
      restoreLastSession: true,
      newTabsAtTop: false,
      layoutMode: 'performance',
      alwaysShowUrlPath: false,
      openTabIndicators: false,
      unloadedTabIndicators: true,
      keepPinnedTabsLoaded: true,
      autoPictureInPicture: true,
      peekView: true,
      autoPeekView: true,
      autoPeekSameSite: false,
      peekPanelSize: 'large',
      appearance: 'system',
      agentAccess: false,
      unstyledOperatingPage: false,
      userSpaceOperations: false,
      defaultBrowser: 'unknown',
      urlRules: [],
      urlRulesOpen: false,
      urlRulesResult: null,
      sync: null,
      agentProfiles: [],
      skillTargets: [],
      skillQuestion: '',
      skillNotice: null,
    });
    expect(parseSettingsState(STATE(''))).toEqual({
      account: 'guest',
      signInSupported: true,
      newTab: 'ntp',
      settingsProfile: '',
      settingsLoading: false,
      engines: [],
      engine: '',
      downloadDir: '',
      archiveAfter: null,
      archiveError: false,
      contentBlocking: null,
      contentBlockingAdd: null,
      shortcuts: [],
      shortcutKey: null,
      shortcutSaveFailed: false,
      profiles: [],
      spaces: [],
      defaultSpace: '',
      pinScope: 'profile',
      pinScopeResult: null,
      spaceCreate: null,
      createdProfile: '',
      renameFailed: false,
      deleteFailed: null,
      developerMode: false,
      doubleClickToCloseTabs: false,
      groupTabsOpenedFromLinks: false,
      restoreLastSession: true,
      newTabsAtTop: false,
      layoutMode: 'performance',
      alwaysShowUrlPath: false,
      openTabIndicators: false,
      unloadedTabIndicators: true,
      keepPinnedTabsLoaded: true,
      autoPictureInPicture: true,
      peekView: true,
      autoPeekView: true,
      autoPeekSameSite: false,
      peekPanelSize: 'large',
      appearance: 'system',
      agentAccess: false,
      unstyledOperatingPage: false,
      userSpaceOperations: false,
      defaultBrowser: 'unknown',
      urlRules: [],
      urlRulesOpen: false,
      urlRulesResult: null,
      sync: null,
      agentProfiles: [],
      skillTargets: [],
      skillQuestion: '',
      skillNotice: null,
    });
  });

  // Developer mode, the agents' switch and the profiles list
  // (Windows phi_settings_window.cc:1939-1947, :4016-4075).
  it('reads Developer mode, the agents\u2019 switch and the agent profiles', () => {
    const state = parseSettingsState(
      STATE(
        ',"developer_mode":true,"agent_access":true,"agent_profiles":[' +
          '{"id":"Default","name":"Person 1","allowed":true},' +
          '{"id":"P 1","name":"Work","allowed":false}]',
      ),
    );
    expect(state?.developerMode).toBe(true);
    expect(state?.agentAccess).toBe(true);
    expect(state?.agentProfiles).toEqual([
      { id: 'Default', name: 'Person 1', allowed: true },
      { id: 'P 1', name: 'Work', allowed: false },
    ]);
  });

  // Settings Advanced: left out of the state while off.
  it('reads "Double-click to close tabs", off when left out', () => {
    expect(parseSettingsState(STATE(''))?.doubleClickToCloseTabs).toBe(false);
    expect(parseSettingsState(STATE(',"double_click_close":true'))?.doubleClickToCloseTabs).toBe(
      true,
    );
    expect(parseSettingsState(STATE(',"double_click_close":"on"'))).toBeNull();
  });

  // Settings Advanced: "Open new tabs" is left out while "At the bottom"
  // (Mac default, PhiPreferences.swift:185-186).
  it('reads "Open new tabs", at the bottom when left out', () => {
    expect(parseSettingsState(STATE(''))?.newTabsAtTop).toBe(false);
    expect(parseSettingsState(STATE(',"new_tabs_at_top":true'))?.newTabsAtTop).toBe(true);
    expect(parseSettingsState(STATE(',"new_tabs_at_top":"top"'))).toBeNull();
  });

  // Balanced layout: "Layout mode" is left out while Performance; any
  // other value than Mac's two raw values Linux builds makes the state
  // unreadable.
  it('reads "Layout mode", Performance when left out', () => {
    expect(parseSettingsState(STATE(''))?.layoutMode).toBe('performance');
    expect(parseSettingsState(STATE(',"layout_mode":"balanced"'))?.layoutMode).toBe('balanced');
    expect(parseSettingsState(STATE(',"layout_mode":"performance"'))?.layoutMode).toBe(
      'performance',
    );
    expect(parseSettingsState(STATE(',"layout_mode":"comfortable"'))).toBeNull();
    expect(parseSettingsState(STATE(',"layout_mode":true'))).toBeNull();
  });

  it('writes the "Open new tabs" message as the client reads it', () => {
    expect(encodeSettingsMessage({ type: 'set_new_tabs_at_top', text: 'on' })).toBe(
      '{"v":1,"type":"set_new_tabs_at_top","text":"on"}',
    );
  });

  // Settings Advanced: "Show open tab indicators" is left out while off,
  // "Show unloaded tab indicators" while on (Mac defaults PhiPreferences.swift:
  // 229-234).
  it('reads the two tab indicator switches, off and on when left out', () => {
    const plain = parseSettingsState(STATE(''));
    expect(plain?.openTabIndicators).toBe(false);
    expect(plain?.unloadedTabIndicators).toBe(true);
    const set = parseSettingsState(
      STATE(',"open_tab_indicators":true,"unloaded_tab_indicators":false'),
    );
    expect(set?.openTabIndicators).toBe(true);
    expect(set?.unloadedTabIndicators).toBe(false);
    expect(parseSettingsState(STATE(',"open_tab_indicators":"on"'))).toBeNull();
    expect(parseSettingsState(STATE(',"unloaded_tab_indicators":1'))).toBeNull();
  });

  // "Always show full URL" is left out while off (Mac default
  // PhiPreferences.swift:203-204).
  it('reads "Always show full URL", off when left out', () => {
    expect(parseSettingsState(STATE(''))?.alwaysShowUrlPath).toBe(false);
    expect(parseSettingsState(STATE(',"always_show_url_path":true'))?.alwaysShowUrlPath).toBe(true);
    expect(parseSettingsState(STATE(',"always_show_url_path":"on"'))).toBeNull();
    expect(encodeSettingsMessage({ type: 'set_always_show_url_path', text: 'on' })).toBe(
      '{"v":1,"type":"set_always_show_url_path","text":"on"}',
    );
  });

  // "Show operated pages exactly as rendered", left out while
  // off, Mac's default (PhiPreferences.swift:617-623).
  it('reads "Show operated pages exactly as rendered", off when left out', () => {
    expect(parseSettingsState(STATE(''))?.unstyledOperatingPage).toBe(false);
    expect(
      parseSettingsState(STATE(',"unstyled_operating_page":true'))?.unstyledOperatingPage,
    ).toBe(true);
    expect(parseSettingsState(STATE(',"unstyled_operating_page":"on"'))).toBeNull();
  });

  // "Allow agents to operate your Spaces", left out while off
  // (Linux's default; Mac's is on, PhiPreferences.swift:563-566).
  it('reads "Allow agents to operate your Spaces", off when left out', () => {
    expect(parseSettingsState(STATE(''))?.userSpaceOperations).toBe(false);
    expect(parseSettingsState(STATE(',"user_space_operations":true'))?.userSpaceOperations).toBe(
      true,
    );
    expect(parseSettingsState(STATE(',"user_space_operations":"on"'))).toBeNull();
  });

  // The default-browser card, left out until the client has read
  // it (Mac's loading state, AccountSettingViewController.swift:1067-1080).
  it('reads the default-browser card, unknown when left out', () => {
    expect(parseSettingsState(STATE(''))?.defaultBrowser).toBe('unknown');
    expect(parseSettingsState(STATE(',"default_browser":"default"'))?.defaultBrowser).toBe(
      'default',
    );
    expect(parseSettingsState(STATE(',"default_browser":"not_default"'))?.defaultBrowser).toBe(
      'notDefault',
    );
    expect(parseSettingsState(STATE(',"default_browser":"cannot_set"'))?.defaultBrowser).toBe(
      'cannotSet',
    );
    expect(parseSettingsState(STATE(',"default_browser":"yes"'))).toBeNull();
    expect(parseSettingsState(STATE(',"default_browser":true'))).toBeNull();
  });

  // Auto picture-in-picture: left out while on, Mac's default
  // (PhiPreferences.swift:325-333).
  it('reads "Auto picture-in-picture", on when left out', () => {
    expect(parseSettingsState(STATE(''))?.autoPictureInPicture).toBe(true);
    expect(
      parseSettingsState(STATE(',"auto_picture_in_picture":false'))?.autoPictureInPicture,
    ).toBe(false);
    expect(parseSettingsState(STATE(',"auto_picture_in_picture":"off"'))).toBeNull();
  });

  // Keep pinned tabs loaded: left out while on, Mac's default
  // (PhiPreferences.swift:235-236).
  it('reads "Keep pinned tabs loaded", on when left out', () => {
    expect(parseSettingsState(STATE(''))?.keepPinnedTabsLoaded).toBe(true);
    expect(
      parseSettingsState(STATE(',"keep_pinned_tabs_loaded":false'))?.keepPinnedTabsLoaded,
    ).toBe(false);
    expect(parseSettingsState(STATE(',"keep_pinned_tabs_loaded":"off"'))).toBeNull();
  });

  // The Peek settings: left out at Mac's defaults, on and Large
  // (PhiPreferences.swift:243-244, :283-288).
  it('reads the Peek settings, on and Large when left out', () => {
    expect(parseSettingsState(STATE(''))?.peekView).toBe(true);
    expect(parseSettingsState(STATE(''))?.peekPanelSize).toBe('large');
    expect(parseSettingsState(STATE(',"peek_view":false'))?.peekView).toBe(false);
    expect(parseSettingsState(STATE(',"peek_panel_size":"medium"'))?.peekPanelSize).toBe('medium');
    expect(parseSettingsState(STATE(',"peek_panel_size":"small"'))?.peekPanelSize).toBe('small');
    expect(parseSettingsState(STATE(',"peek_view":"off"'))).toBeNull();
    expect(parseSettingsState(STATE(',"peek_panel_size":"huge"'))).toBeNull();
  });

  // The automatic Peek switches: left out at Mac's defaults, on and off
  // (PhiPreferences.swift:245-248).
  it('reads the automatic Peek switches, on and off when left out', () => {
    expect(parseSettingsState(STATE(''))?.autoPeekView).toBe(true);
    expect(parseSettingsState(STATE(''))?.autoPeekSameSite).toBe(false);
    expect(parseSettingsState(STATE(',"auto_peek_view":false'))?.autoPeekView).toBe(false);
    expect(parseSettingsState(STATE(',"auto_peek_same_site":true'))?.autoPeekSameSite).toBe(true);
    expect(parseSettingsState(STATE(',"auto_peek_view":"off"'))).toBeNull();
    expect(parseSettingsState(STATE(',"auto_peek_same_site":1'))).toBeNull();
  });

  // Settings Advanced: "Color appearance" is left out at System (Mac's
  // default, ThemeManager.swift:20-35).
  it('reads the appearance, System when left out', () => {
    expect(parseSettingsState(STATE(''))?.appearance).toBe('system');
    expect(parseSettingsState(STATE(',"appearance":"light"'))?.appearance).toBe('light');
    expect(parseSettingsState(STATE(',"appearance":"dark"'))?.appearance).toBe('dark');
    expect(parseSettingsState(STATE(',"appearance":"system"'))).toBeNull();
    expect(parseSettingsState(STATE(',"appearance":2'))).toBeNull();
  });

  it('writes the appearance message as the client reads it', () => {
    expect(encodeSettingsMessage({ type: 'set_appearance', text: 'dark' })).toBe(
      '{"v":1,"type":"set_appearance","text":"dark"}',
    );
  });

  it('writes the two tab indicator messages as the client reads them', () => {
    expect(encodeSettingsMessage({ type: 'set_open_tab_indicators', text: 'on' })).toBe(
      '{"v":1,"type":"set_open_tab_indicators","text":"on"}',
    );
    expect(encodeSettingsMessage({ type: 'set_unloaded_tab_indicators', text: 'off' })).toBe(
      '{"v":1,"type":"set_unloaded_tab_indicators","text":"off"}',
    );
  });

  it.each([
    ['developer_mode that is not a boolean', ',"developer_mode":1'],
    ['agent_access that is not a boolean', ',"agent_access":"on"'],
    ['agent_profiles that is not a list', ',"agent_profiles":{}'],
    ['an agent profile that is not an object', ',"agent_profiles":[3]'],
    ['an agent profile without a name', ',"agent_profiles":[{"id":"a","allowed":true}]'],
    [
      'an agent profile whose allowed is not a boolean',
      ',"agent_profiles":[{"id":"a","name":"A","allowed":1}]',
    ],
  ])('drops a state with %s', (_why, members) => {
    expect(parseSettingsState(STATE(members))).toBeNull();
  });

  // The stored Spaces and the default one's id.
  it('reads the Spaces in order, and the default Space', () => {
    const state = parseSettingsState(
      STATE(
        ',"spaces":[{"id":"a","name":"A","icon":"phi:phi-icon-1","theme":"pure",' +
          '"profile_id":"Default","deletable":true,"profile_locked":true},' +
          '{"id":"b","name":"B","icon":"","theme":"","profile_id":"P 1","deletable":false,' +
          '"profile_locked":false}],' +
          '"default_space":"a"',
      ),
    );
    expect(state?.spaces).toEqual([
      {
        id: 'a',
        name: 'A',
        icon: 'phi:phi-icon-1',
        theme: 'pure',
        profileId: 'Default',
        deletable: true,
        profileLocked: true,
      },
      {
        id: 'b',
        name: 'B',
        icon: '',
        theme: '',
        profileId: 'P 1',
        deletable: false,
        profileLocked: false,
      },
    ]);
    expect(state?.defaultSpace).toBe('a');
  });

  it.each([
    ['spaces that is not a list', ',"spaces":{}'],
    ['a Space that is not an object', ',"spaces":[3]'],
    [
      'a Space without a name',
      ',"spaces":[{"id":"a","icon":"","theme":"","profile_id":"","deletable":true,"profile_locked":false}]',
    ],
    [
      'a Space whose deletable is not a boolean',
      ',"spaces":[{"id":"a","name":"A","icon":"","theme":"","profile_id":"","deletable":1,"profile_locked":false}]',
    ],
    [
      'a Space without profile_locked',
      ',"spaces":[{"id":"a","name":"A","icon":"","theme":"","profile_id":"","deletable":true}]',
    ],
    [
      'a Space whose profile_locked is not a boolean',
      ',"spaces":[{"id":"a","name":"A","icon":"","theme":"","profile_id":"","deletable":true,"profile_locked":"no"}]',
    ],
    ['a default_space that is not text', ',"default_space":3'],
  ])('drops a state with %s', (_why, members) => {
    expect(parseSettingsState(STATE(members))).toBeNull();
  });

  // "Install the phi-browser skill" (Mac
  // DeveloperSettingsView.swift:604-883).
  it('reads the skill targets, the open question and the notice', () => {
    const state = parseSettingsState(
      STATE(
        ',"skill_targets":[{"id":"pi","name":"Pi","folder":"~/.pi/agent/skills","installed":true}],' +
          '"skill_question":"/h/.pi/agent/skills/phi-browser","skill_notice":{"installed":["Pi"]}',
      ),
    );
    expect(state?.skillTargets).toEqual([
      { id: 'pi', name: 'Pi', folder: '~/.pi/agent/skills', installed: true },
    ]);
    expect(state?.skillQuestion).toBe('/h/.pi/agent/skills/phi-browser');
    expect(state?.skillNotice).toEqual({ kind: 'installed', names: ['Pi'] });
    expect(parseSettingsState(STATE(',"skill_notice":{"failed":["x"]}'))?.skillNotice).toEqual({
      kind: 'failed',
      lines: ['x'],
    });
  });

  it("reads a target's image", () => {
    const state = parseSettingsState(
      STATE(
        ',"skill_targets":[{"id":"pi","name":"Pi","folder":"~","installed":false,"image":"agent-pi"}]',
      ),
    );
    expect(state?.skillTargets[0]?.image).toBe('agent-pi');
  });

  it.each([
    [
      'a skill target whose image is not text',
      ',"skill_targets":[{"id":"a","name":"A","folder":"~","installed":true,"image":3}]',
    ],
    ['skill_targets that is not a list', ',"skill_targets":{}'],
    [
      'a skill target without a folder',
      ',"skill_targets":[{"id":"a","name":"A","installed":true}]',
    ],
    [
      'a skill target whose installed is not a boolean',
      ',"skill_targets":[{"id":"a","name":"A","folder":"~","installed":1}]',
    ],
    ['a skill question that is not text', ',"skill_question":3'],
    ['a skill notice that is neither', ',"skill_notice":{}'],
    ['a skill notice with an empty list', ',"skill_notice":{"installed":[]}'],
    ['a skill notice with both', ',"skill_notice":{"installed":["a"],"failed":["b"]}'],
    ['a skill notice with a line that is not text', ',"skill_notice":{"failed":[3]}'],
  ])('drops a state with %s', (_why, members) => {
    expect(parseSettingsState(STATE(members))).toBeNull();
  });

  it('reads the profile just created when the client names one', () => {
    expect(parseSettingsState(STATE(',"created":"Profile 3"'))?.createdProfile).toBe('Profile 3');
  });

  it('reads that a rename failed when the client says so, and only then', () => {
    expect(parseSettingsState(STATE(',"rename_failed":true'))?.renameFailed).toBe(true);
    expect(parseSettingsState(STATE(''))?.renameFailed).toBe(false);
  });

  it('reads why a deletion failed when the client says so, and only then', () => {
    expect(parseSettingsState(STATE(',"delete_failed":"in_use"'))?.deleteFailed).toBe('inUse');
    expect(parseSettingsState(STATE(',"delete_failed":"unknown"'))?.deleteFailed).toBe('unknown');
    expect(parseSettingsState(STATE(''))?.deleteFailed).toBeNull();
  });

  // Pinned tab scope: the store's scope, always sent (Profile from an
  // older client), and the answer to a change in the one state after it.
  it('reads the pinned tab scope and the answer to a change of it', () => {
    expect(parseSettingsState(STATE(',"pin_scope":"app"'))?.pinScope).toBe('app');
    expect(parseSettingsState(STATE(',"pin_scope":"space"'))?.pinScope).toBe('space');
    expect(parseSettingsState(STATE(''))?.pinScope).toBe('profile');
    for (const result of ['changed', 'unchanged', 'unavailable', 'failed', 'blocked'] as const) {
      expect(parseSettingsState(STATE(`,"pin_scope_result":"${result}"`))?.pinScopeResult).toBe(
        result,
      );
    }
    expect(parseSettingsState(STATE(''))?.pinScopeResult).toBeNull();
  });

  it('drops a state whose pinned tab scope or its answer is not one of the words', () => {
    expect(parseSettingsState(STATE(',"pin_scope":"window"'))).toBeNull();
    expect(parseSettingsState(STATE(',"pin_scope":2'))).toBeNull();
    expect(parseSettingsState(STATE(',"pin_scope":"toString"'))).toBeNull();
    expect(parseSettingsState(STATE(',"pin_scope_result":"later"'))).toBeNull();
    expect(parseSettingsState(STATE(',"pin_scope_result":true'))).toBeNull();
    expect(parseSettingsState(STATE(',"pin_scope_result":"constructor"'))).toBeNull();
  });

  it('drops a state whose "delete_failed" is not one of the reasons', () => {
    expect(parseSettingsState(STATE(',"delete_failed":"later"'))).toBeNull();
    expect(parseSettingsState(STATE(',"delete_failed":true'))).toBeNull();
    // Not a key of Object.prototype either.
    expect(parseSettingsState(STATE(',"delete_failed":"toString"'))).toBeNull();
    expect(parseSettingsState(STATE(',"delete_failed":"constructor"'))).toBeNull();
  });

  it('drops a state whose "rename_failed" is not a boolean', () => {
    expect(parseSettingsState(STATE(',"rename_failed":"yes"'))).toBeNull();
  });

  // Multiple profiles: whose settings the state carries, and whether that
  // profile is still loading.
  it('reads that the profile of the settings is loading only when it says so', () => {
    expect(parseSettingsState(STATE(',"settings_loading":true'))?.settingsLoading).toBe(true);
    expect(parseSettingsState(STATE(''))?.settingsLoading).toBe(false);
  });

  it('drops a state whose "settings_loading" is not a boolean', () => {
    expect(parseSettingsState(STATE(',"settings_loading":"yes"'))).toBeNull();
  });

  it('drops a state that does not say whose settings it carries', () => {
    expect(parseSettingsState(STATE('').replace('"settings_profile":"",', ''))).toBeNull();
    expect(
      parseSettingsState(STATE('').replace('"settings_profile":""', '"settings_profile":3')),
    ).toBeNull();
  });

  it('drops a state whose "created" is not text', () => {
    expect(parseSettingsState(STATE(',"created":3'))).toBeNull();
  });

  it.each([
    ['not a string', 42],
    ['not JSON', '{'],
    ['an array', '[]'],
    ['no version', '{"type":"set_state","account":"guest"}'],
    ['another version', '{"v":2,"type":"set_state","account":"guest"}'],
    ['another type', '{"v":1,"type":"onb_state","account":"guest"}'],
    ['an unknown account', '{"v":1,"type":"set_state","account":"admin"}'],
    ['no account', '{"v":1,"type":"set_state"}'],
    ['an unknown new-tab behaviour', STATE('').replace('"ntp"', '"tab"')],
    ['engines that are not a list', STATE('').replace('"engines":[]', '"engines":{}')],
    ['an engine without a name', STATE('').replace('"engines":[]', '"engines":[{"keyword":"a"}]')],
    ['an engine that is not an object', STATE('').replace('"engines":[]', '"engines":[3]')],
    ['no selected engine', STATE('').replace(',"engine":""', '')],
    ['no download folder', STATE('').replace(',"download_dir":""', '')],
    [
      'a download folder that is not text',
      STATE('').replace('"download_dir":""', '"download_dir":3'),
    ],
    ['no profiles', STATE('').replace(',"profiles":[]', '')],
    ['profiles that are not a list', STATE('').replace('"profiles":[]', '"profiles":{}')],
    ['a profile that is not an object', STATE('').replace('"profiles":[]', '"profiles":[3]')],
    [
      'a profile without a name',
      STATE('').replace('"profiles":[]', '"profiles":[{"id":"a","default":true,"spaces":1}]'),
    ],
    [
      'a profile with a count that is not a whole number',
      STATE('').replace(
        '"profiles":[]',
        '"profiles":[{"id":"a","name":"A","default":true,"spaces":1.5}]',
      ),
    ],
    [
      'a profile with a negative count',
      STATE('').replace(
        '"profiles":[]',
        '"profiles":[{"id":"a","name":"A","default":true,"spaces":-1}]',
      ),
    ],
    [
      'a profile whose default flag is not a boolean',
      STATE('').replace(
        '"profiles":[]',
        '"profiles":[{"id":"a","name":"A","default":1,"spaces":1}]',
      ),
    ],
  ])('drops %s', (_why, raw) => {
    expect(parseSettingsState(raw)).toBeNull();
  });
});

// URL rules: the store's rules as the editor lists them (always sent;
// none from an older client), the one state that opens the editor, and the
// answer to a Save (protocol/README.md, "Settings window").
describe('the URL rules', () => {
  const RULE =
    '{"id":"r1","kind":"url","value":"github.com/x","space_id":"s2","ask":true,"locked":false}';

  it('reads the rules in order with their kind, value, target, ask and lock', () => {
    const state = parseSettingsState(
      STATE(
        `,"url_rules":[${RULE},{"id":"r2","kind":"app","value":"com.example",` +
          '"space_id":"s2","ask":false,"locked":true}]',
      ),
    );
    expect(state?.urlRules).toEqual([
      { id: 'r1', kind: 'url', value: 'github.com/x', spaceId: 's2', ask: true, locked: false },
      { id: 'r2', kind: 'app', value: 'com.example', spaceId: 's2', ask: false, locked: true },
    ]);
    expect(parseSettingsState(STATE(''))?.urlRules).toEqual([]);
  });

  it('reads that the editor is to open, and the answer to a save, only when said', () => {
    expect(parseSettingsState(STATE(''))?.urlRulesOpen).toBe(false);
    expect(parseSettingsState(STATE(',"url_rules_open":true'))?.urlRulesOpen).toBe(true);
    expect(parseSettingsState(STATE(''))?.urlRulesResult).toBeNull();
    expect(parseSettingsState(STATE(',"url_rules_result":"saved"'))?.urlRulesResult).toBe('saved');
    expect(parseSettingsState(STATE(',"url_rules_result":"failed"'))?.urlRulesResult).toBe(
      'failed',
    );
  });

  it('drops a state whose rules or answers are not well formed', () => {
    for (const bad of [
      ',"url_rules":{}',
      ',"url_rules":[1]',
      `,"url_rules":[${RULE.replace('"url"', '"Domain"')}]`,
      `,"url_rules":[${RULE.replace('"url"', '"toString"')}]`,
      `,"url_rules":[${RULE.replace('"ask":true', '"ask":1')}]`,
      `,"url_rules":[${RULE.replace(',"locked":false', '')}]`,
      `,"url_rules":[${RULE.replace('"s2"', '2')}]`,
      ',"url_rules_open":"yes"',
      ',"url_rules_result":"later"',
      ',"url_rules_result":"constructor"',
    ]) {
      expect(parseSettingsState(STATE(bad)), bad).toBeNull();
    }
  });

  it('writes a save as the client reads it', () => {
    expect(
      encodeSettingsMessage({
        type: 'set_url_rules',
        rows: [
          {
            id: '',
            kind: 'domain_suffix',
            value: 'localhost',
            space_id: 's2',
            ask: false,
            touched: ['value', 'target'],
          },
        ],
        removed: ['r9'],
      }),
    ).toBe(
      '{"v":1,"type":"set_url_rules","rows":[{"id":"","kind":"domain_suffix",' +
        '"value":"localhost","space_id":"s2","ask":false,"touched":["value","target"]}],' +
        '"removed":["r9"]}',
    );
  });
});

describe('encodeSettingsMessage', () => {
  it('puts the version first', () => {
    expect(encodeSettingsMessage({ type: 'set_sign_out' })).toBe('{"v":1,"type":"set_sign_out"}');
    expect(encodeSettingsMessage({ type: 'set_close' })).toBe('{"v":1,"type":"set_close"}');
    expect(encodeSettingsMessage({ type: 'set_new_tab', text: 'omnibox' })).toBe(
      '{"v":1,"type":"set_new_tab","text":"omnibox"}',
    );
  });

  // Tab groups: left out of the state while off.
  it('reads "Group tabs opened from links", off when left out', () => {
    expect(parseSettingsState(STATE(''))?.groupTabsOpenedFromLinks).toBe(false);
    expect(
      parseSettingsState(STATE(',"group_tabs_from_links":true'))?.groupTabsOpenedFromLinks,
    ).toBe(true);
    expect(parseSettingsState(STATE(',"group_tabs_from_links":"on"'))).toBeNull();
  });

  // Session restore: the switch is on by default, so the
  // state leaves it out while on and says false while off.
  it('reads "Restore last session", on when left out', () => {
    expect(parseSettingsState(STATE(''))?.restoreLastSession).toBe(true);
    expect(parseSettingsState(STATE(',"restore_last_session":false'))?.restoreLastSession).toBe(
      false,
    );
    expect(parseSettingsState(STATE(',"restore_last_session":"off"'))).toBeNull();
  });

  it('writes the restore message as the client reads it', () => {
    expect(encodeSettingsMessage({ type: 'set_restore_last_session', text: 'off' })).toBe(
      '{"v":1,"type":"set_restore_last_session","text":"off"}',
    );
  });

  it('writes the group links message as the client reads it', () => {
    expect(encodeSettingsMessage({ type: 'set_group_tabs_from_links', text: 'on' })).toBe(
      '{"v":1,"type":"set_group_tabs_from_links","text":"on"}',
    );
  });

  it('writes the double click message as the client reads it', () => {
    expect(encodeSettingsMessage({ type: 'set_double_click_close', text: 'on' })).toBe(
      '{"v":1,"type":"set_double_click_close","text":"on"}',
    );
  });

  it('writes the three developer messages as the client reads them', () => {
    expect(encodeSettingsMessage({ type: 'set_developer_mode', text: 'on' })).toBe(
      '{"v":1,"type":"set_developer_mode","text":"on"}',
    );
    expect(encodeSettingsMessage({ type: 'set_agent_access', text: 'off' })).toBe(
      '{"v":1,"type":"set_agent_access","text":"off"}',
    );
    expect(
      encodeSettingsMessage({ type: 'set_agent_profile', profile_id: 'P 1', text: 'off' }),
    ).toBe('{"v":1,"type":"set_agent_profile","profile_id":"P 1","text":"off"}');
  });

  it('writes the two skill messages as the client reads them', () => {
    expect(encodeSettingsMessage({ type: 'set_skill_install', text: 'all' })).toBe(
      '{"v":1,"type":"set_skill_install","text":"all"}',
    );
    expect(encodeSettingsMessage({ type: 'set_skill_answer', text: 'cancel' })).toBe(
      '{"v":1,"type":"set_skill_answer","text":"cancel"}',
    );
  });
});

describe('parseSettingsState, content_blocking', () => {
  const parse = (member: string) =>
    parseSettingsState(STATE(`,"content_blocking":${member}`))?.contentBlocking;

  it('gives a missing or odd member its default and skips a list without an id', () => {
    expect(
      parse(
        '{"block_ads":true,"block_trackers":"yes","status":"new","later":1,"lists":[' +
          '{"id":"a","custom":1,"last_error":null,"later":true},{"name":"no id"},{"id":7},"b",null]}',
      ),
    ).toEqual({
      blockAds: true,
      blockCookieBanners: false,
      blockTrackers: false,
      status: 'disabled',
      statusDetail: '',
      lists: [
        {
          id: 'a',
          category: '',
          name: '',
          custom: false,
          checked: false,
          available: false,
          downloading: false,
          lastError: '',
          sourceUrl: '',
          homepage: '',
          license: '',
          downloadedBytes: 0,
          totalBytes: -1,
          fetchedAt: 0,
        },
      ],
    });
    expect(parse('{"status":"no_lists"}')).toMatchObject({ status: 'no_lists', lists: [] });
    expect(parse('{"status":"building","lists":{}}')).toMatchObject({
      status: 'building',
      lists: [],
    });
  });

  it('reads where a list comes from and how far its download is', () => {
    const [list] = parse(
      '{"lists":[{"id":"a","source_url":"http://127.0.0.1/l.txt","homepage":"https://a.example",' +
        '"license":"GPL","downloaded_bytes":1200000,"total_bytes":52428800,"fetched_at":1765871999123}]}',
    )!.lists;
    expect(list).toMatchObject({
      sourceUrl: 'http://127.0.0.1/l.txt',
      homepage: 'https://a.example',
      license: 'GPL',
      downloadedBytes: 1200000,
      totalBytes: 52428800,
      fetchedAt: 1765871999123,
    });
  });

  it('takes the none value of a member of another type', () => {
    const [list] = parse(
      '{"lists":[{"id":"a","source_url":1,"homepage":null,"license":[],' +
        '"downloaded_bytes":"12","total_bytes":null,"fetched_at":true}]}',
    )!.lists;
    expect(list).toMatchObject({
      sourceUrl: '',
      homepage: '',
      license: '',
      downloadedBytes: 0,
      totalBytes: -1,
      fetchedAt: 0,
    });
  });

  it('is none when it is no object, and the rest of the state stands', () => {
    for (const odd of ['null', '[]', '"on"', '1']) expect(parse(odd)).toBeNull();
  });
});

// The shared samples (protocol/fixtures); the client's side is
// client/test/protocol_fixtures_unittest.cc.
function fixtures(modules: Record<string, string>): Map<string, string> {
  return new Map(
    Object.entries(modules).map(([path, text]) => [
      path.replace(/^.*\//, '').replace(/\.json$/, ''),
      text,
    ]),
  );
}
const TO_PAGE = fixtures(
  import.meta.glob('../../../protocol/fixtures/client-to-settings/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/settings-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared settings fixtures', () => {
  it('are the ones this test knows about, and no others', () => {
    expect([...TO_PAGE.keys()].sort()).toEqual([
      'state',
      'state-content-blocking',
      'state-content-blocking-add-failed',
      'state-content-blocking-add-ok',
      'state-content-blocking-degraded',
      'state-no-sign-in',
      'state-shortcut-key',
      'state-shortcut-save-failed',
      'state-shortcuts',
      'state-skill-failed',
      'state-sync',
      'state-sync-cleanup',
      'state-sync-join-code',
      'state-sync-join-waiting',
      'state-sync-requests',
      'state-sync-setup-code',
      'state-sync-setup-confirm',
      'state-sync-setup-confirm-replace',
      'state-sync-setup-method',
      'state-sync-setup-pairing-profiles',
      'state-sync-setup-pairing-review',
      'state-sync-setup-pairing-spaces',
      'state-sync-setup-problem',
      'state-sync-setup-replace-refused',
      'state-sync-setup-replace-retry',
      'state-sync-setup-replacing',
      'state-sync-start-over-answer',
      'state-sync-start-over-banner',
      'state-sync-start-over-ended',
      'state-sync-start-over-explanation',
      'state-sync-start-over-offered',
      'state-sync-start-over-problem',
      'state-sync-start-over-ready',
      'state-sync-start-over-waiting',
    ]);
    expect([...TO_CLIENT.keys()].sort()).toEqual([
      'agent-access',
      'agent-profile',
      'always-show-url-path',
      'appearance',
      'archive-after',
      'auto-picture-in-picture',
      'close',
      'content-blocking-add-rules',
      'content-blocking-add-url',
      'content-blocking-download',
      'content-blocking-list-off',
      'content-blocking-list-on',
      'content-blocking-off',
      'content-blocking-on',
      'content-blocking-open-source',
      'content-blocking-remove',
      'default-browser',
      'default-browser-check',
      'developer-mode',
      'double-click-close',
      'engine',
      'folder',
      'group-tabs-from-links',
      'keep-pinned-tabs-loaded',
      'layout-mode',
      'new-tab',
      'new-tabs-at-top',
      'open',
      'open-settings',
      'open-tab-indicators',
      'peek-auto',
      'peek-auto-same-site',
      'peek-panel-size',
      'peek-view',
      'pin-scope',
      'profile-create',
      'profile-delete',
      'profile-hide',
      'profile-rename',
      'profile-show',
      'restore-last-session',
      'shortcut-clear',
      'shortcut-recording-off',
      'shortcut-recording-on',
      'shortcut-reset',
      'shortcut-set',
      'sign-out',
      'skill-answer',
      'skill-install',
      'space-create',
      'space-delete',
      'space-icon',
      'space-profile',
      'space-rename',
      'space-theme',
      'sync-cleanup-retry',
      'sync-join',
      'sync-join-choose-code',
      'sync-join-request-approval',
      'sync-join-use-code',
      'sync-key-retry',
      'sync-now',
      'sync-open-account-page',
      'sync-pane-hide',
      'sync-pane-show',
      'sync-remove-this-device',
      'sync-request-approve',
      'sync-request-deny',
      'sync-reset',
      'sync-set-up',
      'sync-set-up-again',
      'sync-setup-back-to-method',
      'sync-setup-begin',
      'sync-setup-cancel',
      'sync-setup-choose-account-profile',
      'sync-setup-choose-profile',
      'sync-setup-choose-space',
      'sync-setup-code-saved',
      'sync-setup-confirm',
      'sync-setup-done',
      'sync-setup-finish',
      'sync-setup-merge',
      'sync-setup-pairing-back',
      'sync-setup-pairing-continue',
      'sync-setup-replace',
      'sync-setup-replace-retry',
      'sync-setup-retry',
      'sync-setup-show-again',
      'sync-setup-start-over',
      'sync-setup-start-over-again',
      'sync-setup-start-over-back',
      'sync-setup-start-over-cancel-request',
      'sync-setup-start-over-continue',
      'sync-setup-start-over-finish',
      'sync-setup-start-over-sign-in-cancel',
      'sync-setup-use-account',
      'sync-sign-in',
      'sync-start-over-answer-seen',
      'sync-start-over-approve',
      'sync-start-over-decline',
      'unloaded-tab-indicators',
      'unstyled-operating-page',
      'user-space-operations',
    ]);
  });

  it('read the client state', () => {
    expect(parseSettingsState(TO_PAGE.get('state')!)).toEqual({
      account: 'guest',
      signInSupported: true,
      newTab: 'omnibox',
      settingsProfile: 'Profile 1',
      settingsLoading: true,
      engines: [
        { keyword: 'google.com', name: 'Google' },
        { keyword: 'bing.com', name: 'Microsoft Bing' },
      ],
      engine: 'bing.com',
      downloadDir: '/home/user/Downloads',
      archiveAfter: 4320,
      archiveError: true,
      contentBlocking: null,
      contentBlockingAdd: null,
      shortcuts: [],
      shortcutKey: null,
      shortcutSaveFailed: false,
      profiles: [
        { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
        { id: 'Profile 1', name: 'Work', isDefault: false, spaceCount: 0 },
      ],
      spaces: [
        {
          id: 'default-space',
          name: 'Home',
          icon: 'phi:phi-icon-3',
          theme: 'pure',
          profileId: 'Default',
          deletable: true,
          profileLocked: true,
        },
        {
          id: 'space-2',
          name: 'Work',
          icon: 'emoji:1F600',
          theme: '',
          profileId: 'Profile 1',
          deletable: true,
          profileLocked: false,
        },
      ],
      defaultSpace: 'default-space',
      pinScope: 'space',
      pinScopeResult: 'failed',
      spaceCreate: null,
      createdProfile: 'Profile 1',
      renameFailed: true,
      deleteFailed: 'inUse',
      developerMode: true,
      doubleClickToCloseTabs: true,
      groupTabsOpenedFromLinks: true,
      restoreLastSession: false,
      newTabsAtTop: true,
      layoutMode: 'balanced',
      alwaysShowUrlPath: true,
      openTabIndicators: true,
      unloadedTabIndicators: false,
      keepPinnedTabsLoaded: false,
      autoPictureInPicture: false,
      peekView: false,
      autoPeekView: false,
      autoPeekSameSite: true,
      peekPanelSize: 'medium',
      appearance: 'dark',
      agentAccess: true,
      unstyledOperatingPage: true,
      userSpaceOperations: true,
      defaultBrowser: 'notDefault',
      urlRules: [],
      urlRulesOpen: false,
      urlRulesResult: null,
      agentProfiles: [
        { id: 'Default', name: 'Person 1', allowed: true },
        { id: 'Profile 1', name: 'Work', allowed: false },
      ],
      skillTargets: [
        {
          id: 'claude',
          name: 'Claude Code',
          folder: '~/.claude/skills',
          installed: true,
          image: 'agent-claude',
        },
        {
          id: 'codex',
          name: 'Codex',
          folder: '~/.codex/skills',
          installed: false,
          image: 'agent-openai',
        },
      ],
      skillQuestion: '/home/user/.codex/skills/phi-browser',
      skillNotice: { kind: 'installed', names: ['Claude Code', 'Codex'] },
      sync: null,
    });
  });

  it('read a build without sign-in, and a build with it by default', () => {
    expect(parseSettingsState(TO_PAGE.get('state-no-sign-in')!)?.signInSupported).toBe(false);
    expect(parseSettingsState(TO_PAGE.get('state-skill-failed')!)?.signInSupported).toBe(true);
  });

  it('read the failed skill notice', () => {
    expect(parseSettingsState(TO_PAGE.get('state-skill-failed')!)?.skillNotice).toEqual({
      kind: 'failed',
      lines: ['Claude Code: Permission denied', 'Codex: Not a directory'],
    });
  });

  // The Sync pane's samples (the wire format).
  it('read the Sync pane', () => {
    expect(parseSettingsState(TO_PAGE.get('state-sync')!)?.sync).toEqual({
      state: 'needsJoin',
      report: {
        problem: 'unnamedFailure',
        status: 'none',
        failedRounds: 3,
        lastSuccessMs: 1765584000000,
      },
      syncNow: false,
      setUp: 'enabled',
      keyring: 'usable',
      keyStoreLocked: true,
      devices: 'listed',
      deviceList: [
        {
          name: 'Seed Device',
          platform: 'macos',
          status: 'active',
          createdMs: 1765000000000,
          revokedMs: null,
          thisDevice: false,
        },
        {
          name: 'Old Laptop',
          platform: 'linux',
          status: 'revoked',
          createdMs: 1764000000000,
          revokedMs: 1765500000000,
          thisDevice: true,
        },
      ],
      requests: [],
      requestNote: null,
      setup: null,
      cleanup: null,
      startOver: null,
      startOverAnswering: false,
      startOverAnswer: null,
      startOverAnswerNote: null,
    });
    expect(parseSettingsState(TO_PAGE.get('state')!)?.sync).toBeNull();
  });

  it('are the Sync pane messages the page sends', () => {
    for (const [name, type] of [
      ['sync-pane-show', 'set_sync_pane_show'],
      ['sync-pane-hide', 'set_sync_pane_hide'],
      ['sync-now', 'set_sync_now'],
      ['sync-set-up', 'set_sync_set_up'],
      ['sync-sign-in', 'set_sync_sign_in'],
      ['sync-key-retry', 'set_sync_key_retry'],
      ['sync-remove-this-device', 'set_sync_remove_this_device'],
      ['sync-reset', 'set_sync_reset'],
      ['sync-set-up-again', 'set_sync_set_up_again'],
      ['sync-cleanup-retry', 'set_sync_cleanup_retry'],
    ] as const) {
      expect(JSON.parse(encodeSettingsMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
  });

  // Starting sync over (the
  // wire format).
  it('read the start-over pages of the asking device', () => {
    const setup = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.sync?.setup;
    expect(setup('state-sync-start-over-offered')).toMatchObject({
      page: 'joinMethod',
      offersStartOver: true,
    });
    expect(setup('state-sync-start-over-explanation')).toMatchObject({
      page: 'startOverExplanation',
      startOverNote: 'wrongAccount',
    });
    expect(setup('state-sync-start-over-waiting')).toMatchObject({
      page: 'startOverWaiting',
      verificationCode: '7K2M-QX9P',
      executeAfterMs: 1765612800000,
    });
    expect(setup('state-sync-start-over-ready')).toMatchObject({
      page: 'startOverReady',
      verificationCode: '7K2M-QX9P',
      executeAfterMs: null,
    });
    expect(setup('state-sync-start-over-ended')).toMatchObject({
      page: 'startOverEnded',
      startOverEnd: 'requestExists',
      executeAfterMs: 1765612800000,
      lastActiveMs: null,
    });
    expect(setup('state-sync-start-over-problem')).toMatchObject({
      page: 'problem',
      problem: 'staleSignIn',
    });
  });

  it('read the banner and the answer of the answering device', () => {
    expect(parseSettingsState(TO_PAGE.get('state-sync-start-over-banner')!)?.sync).toMatchObject({
      startOver: {
        joinRequestId: 'join-1',
        name: 'Work Laptop',
        platform: 'linux',
        verificationCode: '7K2M-QX9P',
        createdMs: 1765440000000,
        executeAfterMs: 1765612800000,
        approvable: true,
      },
      startOverAnswering: true,
      startOverAnswer: null,
    });
    expect(parseSettingsState(TO_PAGE.get('state-sync-start-over-answer')!)?.sync).toMatchObject({
      startOver: null,
      startOverAnswering: false,
      startOverAnswer: 'failed',
      startOverAnswerNote: 'expired',
    });
  });

  it('are the start-over messages the page sends', () => {
    for (const [name, type] of [
      ['sync-setup-start-over', 'set_sync_setup_start_over'],
      ['sync-setup-start-over-back', 'set_sync_setup_start_over_back'],
      ['sync-setup-start-over-again', 'set_sync_setup_start_over_again'],
      ['sync-setup-start-over-continue', 'set_sync_setup_start_over_continue'],
      ['sync-setup-start-over-sign-in-cancel', 'set_sync_setup_start_over_sign_in_cancel'],
      ['sync-setup-start-over-cancel-request', 'set_sync_setup_start_over_cancel_request'],
      ['sync-setup-start-over-finish', 'set_sync_setup_start_over_finish'],
      ['sync-start-over-answer-seen', 'set_sync_start_over_answer_seen'],
      ['sync-open-account-page', 'set_sync_open_account_page'],
    ] as const) {
      expect(JSON.parse(encodeSettingsMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_sync_start_over_approve',
          join_request_id: 'join-1',
          verification_code: '7K2M-QX9P',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-start-over-approve')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_sync_start_over_decline', join_request_id: 'join-1' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-start-over-decline')!));
  });

  // The requests' sample (the wire format).
  it('read the requests of other devices', () => {
    const sync = parseSettingsState(TO_PAGE.get('state-sync-requests')!)?.sync;
    expect(sync?.requests).toEqual([
      {
        requestId: 'req-1',
        name: 'Work Laptop',
        platform: 'linux',
        verificationCode: '7K2M-QX9P',
        expiresMs: 1765613700000,
        busy: false,
      },
      {
        requestId: 'req-2',
        name: 'Seed Device',
        platform: 'macos',
        verificationCode: '0A1B-2C3D',
        expiresMs: 1765614000000,
        busy: true,
      },
    ]);
    expect(sync?.requestNote).toBe('changed');
    expect(parseSettingsState(TO_PAGE.get('state-sync')!)?.sync?.requests).toEqual([]);
    expect(parseSettingsState(TO_PAGE.get('state-sync')!)?.sync?.requestNote).toBeNull();
  });

  it('are the decisions on requests the page sends', () => {
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_sync_request_approve',
          request_id: 'req-1',
          verification_code: '7K2M-QX9P',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-request-approve')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_sync_request_deny', request_id: 'req-1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-request-deny')!));
  });

  // The join's samples (the wire format).
  it('read the join pages', () => {
    const setup = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.sync?.setup;
    expect(setup('state-sync-join-waiting')).toEqual({
      page: 'waitingForApproval',
      wrongCode: false,
      verificationCode: '7K2M-QX9P',
      expiresMs: 1765613700000,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(setup('state-sync-join-code')).toEqual({
      page: 'joinCode',
      wrongCode: true,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
  });

  it('are the join messages the page sends', () => {
    for (const [name, type] of [
      ['sync-join-request-approval', 'set_sync_setup_request_approval'],
      ['sync-join-choose-code', 'set_sync_setup_choose_code'],
      ['sync-join-use-code', 'set_sync_setup_use_code'],
    ] as const) {
      expect(JSON.parse(encodeSettingsMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_sync_setup_join', code: 'TYPED-JOIN-1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-join')!));
  });

  // The cleanup's sample (the wire format).
  it('read the cleanup', () => {
    expect(parseSettingsState(TO_PAGE.get('state-sync-cleanup')!)?.sync?.cleanup).toEqual({
      removeAndReset: true,
      setUpAgain: true,
      pending: true,
      running: true,
      message: 'lastActiveDevice',
    });
    expect(parseSettingsState(TO_PAGE.get('state-sync')!)?.sync?.cleanup).toBeNull();
  });

  // The setup's samples (the wire format).
  it('read the setup', () => {
    const setup = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.sync?.setup;
    expect(setup('state-sync-setup-code')).toEqual({
      page: 'recoveryCode',
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: 'MADE-UP-CODE-0000',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(setup('state-sync-setup-confirm')).toEqual({
      page: 'confirmCode',
      wrongCode: true,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: true,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(setup('state-sync-setup-problem')).toEqual({
      page: 'problem',
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: 'unavailable',
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(parseSettingsState(TO_PAGE.get('state-sync')!)?.sync?.setup).toBeNull();
  });

  it('are the setup messages the page sends', () => {
    for (const [name, type] of [
      ['sync-setup-begin', 'set_sync_setup_begin'],
      ['sync-setup-code-saved', 'set_sync_setup_code_saved'],
      ['sync-setup-show-again', 'set_sync_setup_show_again'],
      ['sync-setup-retry', 'set_sync_setup_retry'],
      ['sync-setup-cancel', 'set_sync_setup_cancel'],
      ['sync-setup-done', 'set_sync_setup_done'],
    ] as const) {
      expect(JSON.parse(encodeSettingsMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_sync_setup_confirm', code: 'TYPED-CODE-1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('sync-setup-confirm')!));
  });

  // The pairing's samples (the wire format).
  it('read the pairing pages', () => {
    const setup = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.sync?.setup;
    const personal = {
      id: 'Default',
      name: 'Personal',
      fixed: true,
      selection: 'acct-default',
      options: ['acct-default'],
    };
    const none = {
      skipped: 0,
      profiles: [personal],
      accountProfiles: [{ id: 'acct-default', name: 'Personal' }],
      accountRows: [],
      spaces: [],
      accountSpaces: [],
      overwrites: [],
      unassignedAccountSpaces: 0,
      complete: false,
    };
    const base = {
      page: 'pairing',
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    };
    expect(setup('state-sync-setup-pairing-profiles')).toEqual({
      ...base,
      pairing: {
        step: 'profiles',
        note: 'incomplete',
        evaluating: true,
        rows: {
          ...none,
          skipped: 2,
          profiles: [
            personal,
            {
              id: 'Profile 1',
              name: 'Work',
              fixed: false,
              selection: null,
              options: ['acct-work'],
            },
            {
              id: 'Profile 2',
              name: 'Travel',
              fixed: false,
              selection: null,
              options: [],
            },
          ],
          accountProfiles: [
            { id: 'acct-default', name: 'Personal' },
            { id: 'acct-work', name: 'Work' },
            { id: 'acct-hidden', name: null },
            { id: 'acct-school', name: 'School' },
          ],
          accountRows: [
            {
              accountProfile: 'acct-work',
              choice: 'create',
              creatable: true,
              adopters: ['Profile 1', 'Profile 2'],
            },
            { accountProfile: 'acct-hidden', choice: 'none', creatable: false, adopters: [] },
            {
              accountProfile: 'acct-school',
              choice: { adoptedBy: 'Profile 2' },
              creatable: true,
              adopters: ['Profile 2'],
            },
          ],
        },
      },
    });
    expect(setup('state-sync-setup-pairing-spaces')).toEqual({
      ...base,
      pairing: {
        step: 'spaces',
        note: null,
        evaluating: false,
        rows: {
          ...none,
          spaces: [
            {
              id: 'space-a',
              name: 'Alpha',
              accountSpace: 'acct-space-a',
              addAsNew: false,
              options: ['acct-space-a'],
            },
            {
              id: 'space-g',
              name: 'Gamma',
              accountSpace: null,
              addAsNew: false,
              options: ['acct-space-a'],
            },
            { id: 'space-n', name: 'Notes', accountSpace: null, addAsNew: true, options: [] },
          ],
          accountSpaces: [{ id: 'acct-space-a', name: 'Alpha' }],
        },
      },
    });
    expect(setup('state-sync-setup-pairing-review')).toEqual({
      ...base,
      pairing: {
        step: 'review',
        note: 'reviewedAgain',
        evaluating: false,
        rows: {
          ...none,
          spaces: [
            {
              id: 'space-a',
              name: 'Alpha',
              accountSpace: 'acct-space-a',
              addAsNew: false,
              options: ['acct-space-a'],
            },
          ],
          accountSpaces: [
            { id: 'acct-space-a', name: 'Alpha' },
            { id: 'acct-space-b', name: 'Beta' },
          ],
          overwrites: [
            {
              space: 'space-a',
              name: 'Alpha',
              changes: [
                {
                  field: 'name',
                  local: { kind: 'text', text: 'Alpha' },
                  account: { kind: 'text', text: 'Alpha (work)' },
                },
                {
                  field: 'icon',
                  local: { kind: 'icon', text: 'star' },
                  account: { kind: 'icon', text: 'leaf' },
                },
                {
                  field: 'color',
                  local: { kind: 'text', text: '#00A0A0' },
                  account: { kind: 'text', text: '#E04040' },
                },
                {
                  field: 'theme',
                  local: { kind: 'default' },
                  account: { kind: 'text', text: 'mint' },
                },
                {
                  field: 'opacityLight',
                  local: { kind: 'percent', percent: 80 },
                  account: { kind: 'default' },
                },
                {
                  field: 'opacityDark',
                  local: { kind: 'default' },
                  account: { kind: 'percent', percent: 65 },
                },
              ],
            },
          ],
          unassignedAccountSpaces: 1,
          complete: true,
        },
      },
    });
  });

  // The replace pages' samples (the wire format).
  it('read the replace pages', () => {
    const setup = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.sync?.setup;
    const base = {
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    };
    expect(setup('state-sync-setup-method')).toEqual({
      ...base,
      page: 'method',
      offer: {
        replaceable: true,
        defaultUnavailable: false,
        device: { profiles: 2, spaces: 3, bookmarks: 0, pins: 4, rules: 1 },
        account: { profiles: 1, spaces: 2, items: { bookmarks: 5, pins: 0, rules: 2 } },
        removedProfiles: ['Home'],
      },
    });
    expect(setup('state-sync-setup-confirm-replace')).toEqual({
      ...base,
      page: 'confirmReplace',
      offer: {
        replaceable: false,
        defaultUnavailable: true,
        device: { profiles: 3, spaces: 1, bookmarks: 7, pins: 0, rules: 0 },
        account: { profiles: 1, spaces: 4, items: null },
        removedProfiles: ['Home', 'Travel'],
      },
      planChanged: true,
    });
    expect(setup('state-sync-setup-replacing')).toEqual({ ...base, page: 'replacing' });
    expect(setup('state-sync-setup-replace-retry')).toEqual({ ...base, page: 'replaceRetry' });
    expect(setup('state-sync-setup-replace-refused')).toEqual({
      ...base,
      page: 'replaceRefused',
      refusal: 'windowsStayed',
    });
  });

  it('are the replace messages the page sends', () => {
    for (const [name, type] of [
      ['sync-setup-merge', 'set_sync_setup_merge'],
      ['sync-setup-use-account', 'set_sync_setup_use_account'],
      ['sync-setup-back-to-method', 'set_sync_setup_back_to_method'],
      ['sync-setup-replace', 'set_sync_setup_replace'],
      ['sync-setup-replace-retry', 'set_sync_setup_replace_retry'],
    ] as const) {
      expect(JSON.parse(encodeSettingsMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
  });

  it('are the pairing messages the page sends', () => {
    const sample = (name: string) => JSON.parse(TO_CLIENT.get(name)!) as unknown;
    const sent = (message: SettingsPageMessage) =>
      JSON.parse(encodeSettingsMessage(message)) as unknown;
    expect(
      sent({
        type: 'set_sync_setup_choose_profile',
        profile: 'Profile 1',
        account_profile: 'acct-work',
      }),
    ).toEqual(sample('sync-setup-choose-profile'));
    expect(
      sent({
        type: 'set_sync_setup_choose_account_profile',
        account_profile: 'acct-school',
        choice: 'adopt',
        adopted_by: 'Profile 2',
      }),
    ).toEqual(sample('sync-setup-choose-account-profile'));
    expect(
      sent({ type: 'set_sync_setup_choose_space', space: 'space-n', add_as_new: true }),
    ).toEqual(sample('sync-setup-choose-space'));
    for (const [name, type] of [
      ['sync-setup-pairing-continue', 'set_sync_setup_pairing_continue'],
      ['sync-setup-pairing-back', 'set_sync_setup_pairing_back'],
      ['sync-setup-finish', 'set_sync_setup_finish'],
    ] as const) {
      expect(sent({ type })).toEqual(sample(name));
    }
  });

  it('read the content blocking of the card\u2019s profile', () => {
    const list = {
      name: '',
      custom: false,
      checked: false,
      available: false,
      downloading: false,
      lastError: '',
      sourceUrl: '',
      homepage: '',
      license: '',
      downloadedBytes: 0,
      totalBytes: -1,
      fetchedAt: 0,
    };
    const easylist = { homepage: 'https://easylist.to', license: 'GPL-3.0 / CC BY-SA 3.0' };
    const address = {
      ...list,
      category: 'custom',
      custom: true,
      checked: true,
      downloading: true,
      downloadedBytes: 4096,
    };
    expect(parseSettingsState(TO_PAGE.get('state-content-blocking')!)?.contentBlocking).toEqual({
      blockAds: true,
      blockCookieBanners: false,
      blockTrackers: true,
      status: 'active',
      statusDetail: '',
      lists: [
        {
          ...list,
          ...easylist,
          id: 'easylist',
          category: 'ads',
          checked: true,
          downloading: true,
          downloadedBytes: 1200000,
          totalBytes: 3000000,
        },
        { ...list, ...easylist, id: 'easyprivacy', category: 'trackers', lastError: 'http 500' },
        { ...list, id: 'easylist-cookie', category: 'cookies' },
        {
          ...list,
          id: 'custom-1',
          category: 'custom',
          name: 'My rules',
          custom: true,
          checked: true,
          available: true,
          fetchedAt: 1765871999123,
        },
        {
          ...address,
          id: 'custom-2',
          name: 'From an address',
          sourceUrl: 'https://lists.example/custom-2.txt',
          totalBytes: 52428800,
        },
        {
          ...address,
          id: 'custom-3',
          name: 'Size unknown',
          sourceUrl: 'https://lists.example/custom-3.txt',
        },
      ],
    });
    expect(
      parseSettingsState(TO_PAGE.get('state-content-blocking-degraded')!)?.contentBlocking,
    ).toEqual({
      blockAds: false,
      blockCookieBanners: true,
      blockTrackers: false,
      status: 'degraded',
      statusDetail: 'rules not compiled',
      lists: [
        {
          ...list,
          id: 'easylist-cookie',
          category: 'cookies',
          checked: true,
          available: true,
          homepage: 'https://secure.fanboy.co.nz',
          license: 'CC BY 3.0',
          fetchedAt: 1765871999123,
        },
      ],
    });
  });

  it('read the answer to an added custom list', () => {
    const answer = (name: string) => parseSettingsState(TO_PAGE.get(name)!)?.contentBlockingAdd;
    expect(answer('state-content-blocking-add-ok')).toEqual({
      request: 'r1k2-1-ab12cd',
      ok: true,
      error: '',
    });
    expect(answer('state-content-blocking-add-failed')).toEqual({
      request: 'r1k2-1-ab12cd',
      ok: false,
      error: 'the URL must start with http(s)',
    });
  });

  it('are the content blocking messages the page sends', () => {
    const messages: Record<string, SettingsPageMessage> = {
      'content-blocking-on': {
        type: 'set_content_blocking_on',
        profile_id: 'Profile 1',
        text: 'cookie_banners',
      },
      'content-blocking-off': {
        type: 'set_content_blocking_off',
        profile_id: 'Profile 1',
        text: 'ads',
      },
      'content-blocking-list-on': {
        type: 'set_content_blocking_list_on',
        profile_id: 'Profile 1',
        text: 'easylist',
      },
      'content-blocking-list-off': {
        type: 'set_content_blocking_list_off',
        profile_id: 'Profile 1',
        text: 'custom-1',
      },
      'content-blocking-download': {
        type: 'set_content_blocking_download',
        profile_id: 'Profile 1',
        text: 'easylist',
      },
      'content-blocking-open-source': {
        type: 'set_content_blocking_open_source',
        profile_id: 'Profile 1',
        text: 'easylist',
      },
      'content-blocking-add-url': {
        type: 'set_content_blocking_add',
        profile_id: 'Profile 1',
        request: 'r1k2-1-ab12cd',
        text: 'My filter',
        url: 'https://lists.example/filters.txt',
      },
      'content-blocking-add-rules': {
        type: 'set_content_blocking_add',
        profile_id: 'Profile 1',
        request: 'r1k2-1-ab12cd',
        text: 'Typed',
        rules: '||ads.example^\n@@||allowed.example^\n\n! a comment\n',
      },
      'content-blocking-remove': {
        type: 'set_content_blocking_remove',
        profile_id: 'Profile 1',
        text: 'custom-1',
      },
    };
    for (const [name, message] of Object.entries(messages)) {
      expect(JSON.parse(encodeSettingsMessage(message))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
    }
  });

  it('are what the page sends', () => {
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_archive_after', profile_id: 'Profile 1', text: '4320' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('archive-after')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_skill_install', text: 'claude' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('skill-install')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_skill_answer', text: 'replace' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('skill-answer')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_developer_mode', text: 'on' }))).toEqual(
      JSON.parse(TO_CLIENT.get('developer-mode')!),
    );
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_double_click_close', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('double-click-close')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_group_tabs_from_links', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('group-tabs-from-links')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_restore_last_session', text: 'off' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('restore-last-session')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_open_tab_indicators', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('open-tab-indicators')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_unloaded_tab_indicators', text: 'off' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('unloaded-tab-indicators')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_keep_pinned_tabs_loaded', text: 'off' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('keep-pinned-tabs-loaded')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_auto_picture_in_picture', text: 'off' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('auto-picture-in-picture')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_peek_view', text: 'off' }))).toEqual(
      JSON.parse(TO_CLIENT.get('peek-view')!),
    );
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_peek_panel_size', text: 'medium' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('peek-panel-size')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_auto_peek_view', text: 'off' }))).toEqual(
      JSON.parse(TO_CLIENT.get('peek-auto')!),
    );
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_auto_peek_same_site', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('peek-auto-same-site')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_appearance', text: 'dark' }))).toEqual(
      JSON.parse(TO_CLIENT.get('appearance')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_agent_access', text: 'off' }))).toEqual(
      JSON.parse(TO_CLIENT.get('agent-access')!),
    );
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_unstyled_operating_page', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('unstyled-operating-page')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_user_space_operations', text: 'on' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('user-space-operations')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_agent_profile', profile_id: 'Profile 1', text: 'off' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('agent-profile')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_sign_out' }))).toEqual(
      JSON.parse(TO_CLIENT.get('sign-out')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_default_browser' }))).toEqual(
      JSON.parse(TO_CLIENT.get('default-browser')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_default_browser_check' }))).toEqual(
      JSON.parse(TO_CLIENT.get('default-browser-check')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_close' }))).toEqual(
      JSON.parse(TO_CLIENT.get('close')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_new_tab', text: 'omnibox' }))).toEqual(
      JSON.parse(TO_CLIENT.get('new-tab')!),
    );
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_new_tabs_at_top', text: 'on' }))).toEqual(
      JSON.parse(TO_CLIENT.get('new-tabs-at-top')!),
    );
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_layout_mode', text: 'balanced' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('layout-mode')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_engine', profile_id: 'Profile 1', text: 'bing.com' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('engine')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_folder', profile_id: 'Profile 1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('folder')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_profile_show', profile_id: 'Profile 1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('profile-show')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_profile_hide', profile_id: 'Profile 1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('profile-hide')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_profile_create', text: 'Work' }))).toEqual(
      JSON.parse(TO_CLIENT.get('profile-create')!),
    );
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_profile_rename',
          profile_id: 'Profile 1',
          text: 'Projects',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('profile-rename')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_space_create',
          text: 'Travel',
          profile_id: 'Profile 1',
          icon: 'phi:phi-icon-mail',
          theme: 'mint',
          color: '#8AE25A',
          request: 'r1k2-1-ab12cd',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-create')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_space_delete', space_id: 'space-2' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-delete')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_space_profile',
          space_id: 'space-2',
          profile_id: 'Profile 1',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-profile')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_pin_scope', text: 'space', space_id: 'space-2' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('pin-scope')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({ type: 'set_space_rename', space_id: 'space-2', text: 'Play' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-rename')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_space_icon',
          space_id: 's2',
          text: 'phi:phi-icon-camera',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-icon')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_space_theme', space_id: 's2', text: 'coral' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('space-theme')!));
    expect(
      JSON.parse(encodeSettingsMessage({ type: 'set_profile_delete', profile_id: 'Profile 1' })),
    ).toEqual(JSON.parse(TO_CLIENT.get('profile-delete')!));
    expect(
      JSON.parse(
        encodeSettingsMessage({
          type: 'set_open',
          profile_id: 'Profile 1',
          text: 'clearBrowserData',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('open')!));
    expect(JSON.parse(encodeSettingsMessage({ type: 'set_open_settings' }))).toEqual(
      JSON.parse(TO_CLIENT.get('open-settings')!),
    );
  });
});

// The answer to the last new Space, kept in the states after it.
describe('parseSettingsState: space_create', () => {
  it('is null when the client has not answered one', () => {
    expect(parseSettingsState(STATE(''))?.spaceCreate).toBeNull();
  });

  it('reads the token and the verdict', () => {
    expect(
      parseSettingsState(STATE(',"space_create":{"request":"r1","ok":true}'))?.spaceCreate,
    ).toEqual({ request: 'r1', ok: true });
    expect(
      parseSettingsState(STATE(',"space_create":{"request":"r1","ok":false}'))?.spaceCreate,
    ).toEqual({ request: 'r1', ok: false });
  });

  it('refuses a state whose answer is malformed', () => {
    for (const bad of [
      '"space_create":{"request":"","ok":true}',
      '"space_create":{"request":"r","ok":"yes"}',
      '"space_create":{"ok":true}',
      '"space_create":"r"',
    ]) {
      expect(parseSettingsState(STATE(`,${bad}`))).toBeNull();
    }
  });
});

// The answer to the last custom list added, kept in the states after it.
describe('parseSettingsState: recording a shortcut', () => {
  it('reads the taken key and the failed save, each absent from other states', () => {
    const taken = parseSettingsState(TO_PAGE.get('state-shortcut-key')!);
    expect(taken?.shortcutKey).toEqual({ vk: 84, ctrl: true, shift: false, alt: false });
    expect(taken?.shortcutSaveFailed).toBe(false);
    const failed = parseSettingsState(TO_PAGE.get('state-shortcut-save-failed')!);
    expect(failed?.shortcutKey).toBeNull();
    expect(failed?.shortcutSaveFailed).toBe(true);
  });

  it('takes nothing that is not a key', () => {
    for (const member of ['"Ctrl+T"', '{"vk":"84","ctrl":true,"shift":false,"alt":false}', '{}']) {
      expect(parseSettingsState(STATE(`,"shortcut_key":${member}`))?.shortcutKey).toBeNull();
    }
    expect(parseSettingsState(STATE(',"shortcut_save_failed":1'))?.shortcutSaveFailed).toBe(false);
  });

  it('writes the messages as the fixtures', () => {
    const wire = (message: SettingsPageMessage) =>
      JSON.parse(encodeSettingsMessage(message)) as unknown;
    const fixture = (name: string) => JSON.parse(TO_CLIENT.get(name)!) as unknown;
    expect(wire({ type: 'set_shortcut_recording', text: 'on' })).toEqual(
      fixture('shortcut-recording-on'),
    );
    expect(wire({ type: 'set_shortcut_recording', text: 'off' })).toEqual(
      fixture('shortcut-recording-off'),
    );
    expect(
      wire({
        type: 'set_shortcut',
        command_id: 34014,
        key: { vk: 120, ctrl: true, shift: true, alt: false },
      }),
    ).toEqual(fixture('shortcut-set'));
    expect(wire({ type: 'set_shortcut', command_id: 40010, key: null })).toEqual(
      fixture('shortcut-clear'),
    );
    expect(wire({ type: 'set_shortcut_reset', command_id: 34014 })).toEqual(
      fixture('shortcut-reset'),
    );
  });
});

describe('parseSettingsState: shortcuts', () => {
  const parse = (member: string) => parseSettingsState(STATE(`,"shortcuts":${member}`))?.shortcuts;
  const cap = '{"vk":82,"ctrl":true,"shift":false,"alt":false,"key":"R"}';
  const R = { vk: 82, ctrl: true, shift: false, alt: false, key: 'R' };

  it('reads the shared fixture', () => {
    const groups = parseSettingsState(TO_PAGE.get('state-shortcuts')!)?.shortcuts;
    expect(groups?.map((group) => group.id)).toEqual(['edit', 'view', 'spaces']);
    expect(groups?.[0]?.rows).toEqual([
      { commandId: 90020, key: null, aliases: [], overridden: false, spaceName: '' },
    ]);
    expect(groups?.[1]?.rows[0]).toEqual({
      commandId: 33002,
      key: R,
      aliases: [{ vk: 116, ctrl: false, shift: false, alt: false, key: 'F5' }],
      overridden: false,
      spaceName: '',
    });
    expect(groups?.[1]?.rows[1]?.overridden).toBe(true);
    expect(groups?.[2]?.rows[0]?.spaceName).toBe('Work');
  });

  it('is empty when absent or not an array', () => {
    expect(parseSettingsState(STATE(''))?.shortcuts).toEqual([]);
    expect(parse('{"id":"app"}')).toEqual([]);
    expect(parse('null')).toEqual([]);
  });

  it('skips a group without an id and a row without a numeric command id', () => {
    expect(
      parse(
        `[{"rows":[]},"x",null,{"id":"app","rows":[{"key":${cap}},{"command_id":"1"},7,` +
          `{"command_id":2,"key":${cap},"aliases":[]}]},{"id":"file"}]`,
      ),
    ).toEqual([
      {
        id: 'app',
        rows: [{ commandId: 2, key: R, aliases: [], overridden: false, spaceName: '' }],
      },
      { id: 'file', rows: [] },
    ]);
  });

  it('drops a key or alias that is not a keycap and ignores unknown members', () => {
    expect(
      parse(
        `[{"id":"app","later":1,"rows":[{"command_id":3,"key":{"vk":"82","ctrl":true,` +
          `"shift":false,"alt":false,"key":"R"},"aliases":[${cap},{"vk":1},"F5",null,` +
          `{"vk":1,"ctrl":0,"shift":false,"alt":false,"key":"A"},` +
          `{"vk":1,"ctrl":true,"shift":0,"alt":false,"key":"A"},` +
          `{"vk":1,"ctrl":true,"shift":true,"alt":0,"key":"A"},` +
          `{"vk":1,"ctrl":true,"shift":true,"alt":true,"key":5}],"overridden":"yes",` +
          `"space_name":4,"later":true}]}]`,
      ),
    ).toEqual([
      {
        id: 'app',
        rows: [{ commandId: 3, key: null, aliases: [R], overridden: false, spaceName: '' }],
      },
    ]);
  });

  it('gives a row without aliases or a key their defaults', () => {
    expect(parse('[{"id":"app","rows":[{"command_id":4,"aliases":5}]}]')).toEqual([
      {
        id: 'app',
        rows: [{ commandId: 4, key: null, aliases: [], overridden: false, spaceName: '' }],
      },
    ]);
  });
});

describe('parseSettingsState: content_blocking_add', () => {
  it('is null when the client has not answered one', () => {
    expect(parseSettingsState(STATE(''))?.contentBlockingAdd).toBeNull();
  });

  it('refuses a state whose answer is malformed', () => {
    for (const bad of [
      '{"request":"","ok":true,"error":""}',
      '{"request":"r","ok":"yes","error":""}',
      '{"request":"r","ok":false}',
      '{"request":"r","ok":false,"error":3}',
      '{"ok":true,"error":""}',
      '"r"',
      'null',
    ]) {
      expect(parseSettingsState(STATE(`,"content_blocking_add":${bad}`))).toBeNull();
    }
  });
});

// The Sync pane's member (protocol/README.md
// "Settings window"; Mac DataCoreSyncPaneView.swift).
describe('parseSettingsState: sync', () => {
  const SYNC = (sync: string) => STATE(`,"sync":${sync}`);
  const MINIMAL =
    '{"state":"not_started","set_up":"hidden","keyring":"checking","devices":"loading","device_list":[]}';

  it('is null while the client leaves it out (no Sync pane)', () => {
    expect(parseSettingsState(STATE(''))?.sync).toBeNull();
  });

  it('reads the least the client sends', () => {
    expect(parseSettingsState(SYNC(MINIMAL))?.sync).toEqual({
      state: 'notStarted',
      report: null,
      syncNow: false,
      setUp: 'hidden',
      keyring: 'checking',
      keyStoreLocked: false,
      devices: 'loading',
      deviceList: [],
      requests: [],
      requestNote: null,
      setup: null,
      cleanup: null,
      startOver: null,
      startOverAnswering: false,
      startOverAnswer: null,
      startOverAnswerNote: null,
    });
  });

  it('reads every state word', () => {
    const words: Record<string, string> = {
      not_started: 'notStarted',
      unlocking: 'unlocking',
      resolving: 'resolving',
      ready: 'ready',
      waiting: 'waiting',
      needs_join: 'needsJoin',
      not_signed_in: 'notSignedIn',
      device_key_missing: 'deviceKeyMissing',
      stopped: 'stopped',
    };
    for (const [wire, page] of Object.entries(words)) {
      const sync = MINIMAL.replace('"not_started"', `"${wire}"`);
      expect(parseSettingsState(SYNC(sync))?.sync?.state).toBe(page);
    }
  });

  it('reads the report, its problem, its status, the rounds and the last success', () => {
    const problems: Record<string, string> = {
      none: 'none',
      offline: 'offline',
      service_error: 'serviceError',
      not_signed_in: 'notSignedIn',
      device_removed: 'deviceRemoved',
      device_key_missing: 'deviceKeyMissing',
      reset_required: 'resetRequired',
      local_state_missing: 'localStateMissing',
      unnamed_failure: 'unnamedFailure',
    };
    for (const [wire, page] of Object.entries(problems)) {
      const sync = MINIMAL.replace(
        '{',
        `{"report":{"problem":"${wire}","status":"none","failed_rounds":3},`,
      );
      expect(parseSettingsState(SYNC(sync))?.sync?.report).toEqual({
        problem: page,
        status: 'none',
        failedRounds: 3,
        lastSuccessMs: null,
      });
    }
    const statuses: Record<string, string> = {
      none: 'none',
      syncing: 'syncing',
      up_to_date: 'upToDate',
    };
    for (const [wire, page] of Object.entries(statuses)) {
      const sync = MINIMAL.replace(
        '{',
        `{"report":{"problem":"none","status":"${wire}","failed_rounds":0,"last_success_ms":1765584000000},`,
      );
      expect(parseSettingsState(SYNC(sync))?.sync?.report).toEqual({
        problem: 'none',
        status: page,
        failedRounds: 0,
        lastSuccessMs: 1765584000000,
      });
    }
  });

  it('reads the flags, the setup row, the keyring and the listing', () => {
    const sync =
      '{"state":"ready","sync_now":true,"set_up":"enabled","keyring":"usable",' +
      '"key_store_locked":true,"devices":"unavailable","device_list":[]}';
    expect(parseSettingsState(SYNC(sync))?.sync).toEqual({
      state: 'ready',
      report: null,
      syncNow: true,
      setUp: 'enabled',
      keyring: 'usable',
      keyStoreLocked: true,
      devices: 'unavailable',
      deviceList: [],
      requests: [],
      requestNote: null,
      setup: null,
      cleanup: null,
      startOver: null,
      startOverAnswering: false,
      startOverAnswer: null,
      startOverAnswerNote: null,
    });
    for (const [wire, page] of [
      ['loading', 'loading'],
      ['listed', 'listed'],
      ['not_signed_in', 'notSignedIn'],
      ['unavailable', 'unavailable'],
    ] as const) {
      expect(
        parseSettingsState(SYNC(MINIMAL.replace('"loading"', `"${wire}"`)))?.sync?.devices,
      ).toBe(page);
    }
    for (const word of ['hidden', 'disabled', 'enabled']) {
      expect(parseSettingsState(SYNC(MINIMAL.replace('"hidden"', `"${word}"`)))?.sync?.setUp).toBe(
        word,
      );
    }
    for (const word of ['checking', 'usable', 'unusable']) {
      expect(
        parseSettingsState(SYNC(MINIMAL.replace('"checking"', `"${word}"`)))?.sync?.keyring,
      ).toBe(word);
    }
  });

  it('reads the devices in the order sent, the service strings unchanged', () => {
    const sync = MINIMAL.replace('"loading"', '"listed"').replace(
      '"device_list":[]',
      '"device_list":[{"name":"Seed \\"Mac\\" \u00e9","platform":"macos","status":"revoked",' +
        '"created_ms":1765000000000,"revoked_ms":1765500000000},' +
        '{"name":"Here","platform":"linux","status":"active","created_ms":1765100000000,"this_device":true},' +
        '{"name":"Odd","platform":"","status":"other","created_ms":0}]',
    );
    expect(parseSettingsState(SYNC(sync))?.sync?.deviceList).toEqual([
      {
        name: 'Seed "Mac" \u00e9',
        platform: 'macos',
        status: 'revoked',
        createdMs: 1765000000000,
        revokedMs: 1765500000000,
        thisDevice: false,
      },
      {
        name: 'Here',
        platform: 'linux',
        status: 'active',
        createdMs: 1765100000000,
        revokedMs: null,
        thisDevice: true,
      },
      {
        name: 'Odd',
        platform: '',
        status: 'other',
        createdMs: 0,
        revokedMs: null,
        thisDevice: false,
      },
    ]);
  });

  // Choice: a malformed "sync" drops the member only, so the rest of
  // the page keeps following the client and the Sync pane goes away.
  it('is null for a member it cannot read, and the rest of the state stays', () => {
    for (const bad of [
      '"on"',
      '[]',
      MINIMAL.replace('"not_started"', '"paused"'),
      MINIMAL.replace('"hidden"', '"shown"'),
      MINIMAL.replace('"checking"', '"locked"'),
      MINIMAL.replace('"loading"', '"listing"'),
      MINIMAL.replace('"device_list":[]', '"device_list":{}'),
      MINIMAL.replace('{', '{"sync_now":"yes",'),
      MINIMAL.replace('{', '{"key_store_locked":1,'),
      MINIMAL.replace('{', '{"report":{"problem":"lost","status":"none","failed_rounds":0},'),
      MINIMAL.replace('{', '{"report":{"problem":"none","status":"done","failed_rounds":0},'),
      MINIMAL.replace('{', '{"report":{"problem":"none","status":"none","failed_rounds":-1},'),
      MINIMAL.replace('{', '{"report":{"problem":"none","status":"none"},'),
      MINIMAL.replace(
        '{',
        '{"report":{"problem":"none","status":"none","failed_rounds":0,"last_success_ms":"x"},',
      ),
      MINIMAL.replace('{', '{"report":"none",'),
      MINIMAL.replace('"device_list":[]', '"device_list":[{"name":"A"}]'),
      MINIMAL.replace(
        '"device_list":[]',
        '"device_list":[{"name":"A","platform":"p","status":"gone","created_ms":1}]',
      ),
      MINIMAL.replace(
        '"device_list":[]',
        '"device_list":[{"name":"A","platform":"p","status":"active","created_ms":1,"revoked_ms":"x"}]',
      ),
      MINIMAL.replace(
        '"device_list":[]',
        '"device_list":[{"name":"A","platform":"p","status":"active","created_ms":1,"this_device":1}]',
      ),
      MINIMAL.replace(',"device_list":[]', ''),
    ]) {
      const state = parseSettingsState(SYNC(bad));
      expect(state).not.toBeNull();
      expect(state?.sync).toBeNull();
    }
  });
});

describe('encodeSettingsMessage: sync', () => {
  it('writes the Sync pane messages as the client reads them', () => {
    for (const type of [
      'set_sync_pane_show',
      'set_sync_pane_hide',
      'set_sync_now',
      'set_sync_set_up',
      'set_sync_sign_in',
      'set_sync_key_retry',
      'set_sync_remove_this_device',
      'set_sync_reset',
      'set_sync_set_up_again',
      'set_sync_cleanup_retry',
    ] as const) {
      expect(encodeSettingsMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
    }
  });

  // Approve carries the code the row showed (Mac
  // DataCoreSyncPaneView.swift:193-198).
  it('writes the decisions on a request', () => {
    expect(
      encodeSettingsMessage({
        type: 'set_sync_request_approve',
        request_id: 'req-1',
        verification_code: '7K2M-QX9P',
      }),
    ).toBe(
      '{"v":1,"type":"set_sync_request_approve","request_id":"req-1","verification_code":"7K2M-QX9P"}',
    );
    expect(encodeSettingsMessage({ type: 'set_sync_request_deny', request_id: 'req-1' })).toBe(
      '{"v":1,"type":"set_sync_request_deny","request_id":"req-1"}',
    );
  });
});

// The setup's member (protocol/README.md
// "Settings window"; Mac DataCoreSetupView.swift) and its seven
// messages.
describe('parseSettingsState: sync.setup', () => {
  const SYNC =
    '{"state":"not_started","set_up":"enabled","keyring":"usable","devices":"loading","device_list":[]';
  const SETUP = (setup: string) => STATE(`,"sync":${SYNC},"setup":${setup}}`);
  const setupOf = (setup: string) => parseSettingsState(SETUP(setup))?.sync?.setup;

  it('is null while the client leaves it out (no setup open)', () => {
    expect(parseSettingsState(STATE(`,"sync":${SYNC}}`))?.sync?.setup).toBeNull();
  });

  it('reads every page the page draws', () => {
    const words: Record<string, string> = {
      checking: 'checking',
      introduction: 'introduction',
      recovery_code: 'recoveryCode',
      confirm_code: 'confirmCode',
      working: 'working',
      done: 'done',
      cancelled: 'cancelled',
      problem: 'problem',
    };
    for (const [wire, page] of Object.entries(words)) {
      expect(setupOf(`{"page":"${wire}"}`)?.page).toBe(page);
    }
  });

  it('reads the flags, left out as false (sent only when true)', () => {
    expect(setupOf('{"page":"confirm_code"}')).toEqual({
      page: 'confirmCode',
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(setupOf('{"page":"confirm_code","wrong_code":true,"can_show_again":true}')).toEqual({
      page: 'confirmCode',
      wrongCode: true,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: true,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
    expect(setupOf('{"page":"cancelled","device_stays":true}')?.deviceStays).toBe(true);
  });

  it('reads the recovery code on its page only', () => {
    expect(setupOf('{"page":"recovery_code","recovery_code":"MADE-UP-1"}')?.recoveryCode).toBe(
      'MADE-UP-1',
    );
    expect(setupOf('{"page":"confirm_code","recovery_code":"MADE-UP-1"}')?.recoveryCode).toBe('');
  });

  it('reads every problem word on the problem page', () => {
    const words: Record<string, string> = {
      not_signed_in: 'notSignedIn',
      unavailable: 'unavailable',
      device_key_missing: 'deviceKeyMissing',
      device_key_changed: 'deviceKeyChanged',
      busy: 'busy',
      too_many_pending: 'tooManyPending',
      not_joinable: 'notJoinable',
      profiles_unavailable: 'profilesUnavailable',
      profile_unresolved: 'profileUnresolved',
      failed: 'failed',
    };
    for (const [wire, problem] of Object.entries(words)) {
      expect(setupOf(`{"page":"problem","problem":"${wire}"}`)?.problem).toBe(problem);
    }
    expect(setupOf('{"page":"done","problem":"busy"}')?.problem).toBeNull();
  });

  // The client keeps its setup open and refuses the
  // window's close, so the page never drops the layer for a word it does not
  // know (later client slices send new words before their page slices).
  it('shows a page word it does not draw as the progress page', () => {
    for (const word of ['choices_required', 'new_word']) {
      expect(setupOf(`{"page":"${word}"}`)?.page).toBe('other');
    }
  });

  it('reads the join page words', () => {
    const words: Record<string, string> = {
      join_method: 'joinMethod',
      join_code: 'joinCode',
      waiting_for_approval: 'waitingForApproval',
      approval_denied: 'approvalDenied',
      approval_expired: 'approvalExpired',
    };
    for (const [wire, page] of Object.entries(words)) {
      expect(setupOf(`{"page":"${wire}"}`)?.page).toBe(page);
    }
  });

  // Only on the waiting
  // page; a code left out is '' (Mac still shows the box, VIEW:298-303), an
  // expiry left out or not a whole number is none (no Expires line, VIEW:305).
  it('reads the verification code and the expiry on the waiting page only', () => {
    const waiting = setupOf(
      '{"page":"waiting_for_approval","verification_code":"7K2M-QX9P","expires_ms":1765613700000}',
    );
    expect(waiting?.verificationCode).toBe('7K2M-QX9P');
    expect(waiting?.expiresMs).toBe(1765613700000);
    const bare = setupOf('{"page":"waiting_for_approval"}');
    expect(bare?.verificationCode).toBe('');
    expect(bare?.expiresMs).toBeNull();
    const bad = setupOf(
      '{"page":"waiting_for_approval","verification_code":7,"expires_ms":"soon"}',
    );
    expect(bad?.verificationCode).toBe('');
    expect(bad?.expiresMs).toBeNull();
    expect(setupOf('{"page":"waiting_for_approval","expires_ms":1.5}')?.expiresMs).toBeNull();
    const other = setupOf('{"page":"join_code","verification_code":"7K2M-QX9P","expires_ms":5}');
    expect(other?.verificationCode).toBe('');
    expect(other?.expiresMs).toBeNull();
  });

  it('reads the pairing page word (it was never an unknown word)', () => {
    expect(setupOf('{"page":"pairing"}')?.page).toBe('pairing');
  });

  it('reads an unknown or missing problem word as failed', () => {
    expect(setupOf('{"page":"problem","problem":"new_problem"}')?.problem).toBe('failed');
    expect(setupOf('{"page":"problem"}')?.problem).toBe('failed');
  });

  it('ignores members it does not know and flags that are not true', () => {
    expect(
      setupOf('{"page":"working","verification_code":"123456","expires_ms":5,"wrong_code":"yes"}'),
    ).toEqual({
      page: 'working',
      wrongCode: false,
      verificationCode: '',
      expiresMs: null,
      canShowAgain: false,
      problem: null,
      deviceStays: false,
      recoveryCode: '',
      pairing: null,
      offer: null,
      planChanged: false,
      refusal: null,
      offersStartOver: false,
      startOverNote: null,
      executeAfterMs: null,
      startOverEnd: null,
      lastActiveMs: null,
    });
  });

  it('is null for a setup that is no object or has no page word, and the Sync pane stays', () => {
    for (const bad of ['"on"', '[]', '{}', '{"page":3}', 'null']) {
      const state = parseSettingsState(SETUP(bad));
      expect(state?.sync).not.toBeNull();
      expect(state?.sync?.setup).toBeNull();
    }
  });
});

describe('encodeSettingsMessage: sync.setup', () => {
  it('writes the six setup messages without fields', () => {
    for (const type of [
      'set_sync_setup_begin',
      'set_sync_setup_code_saved',
      'set_sync_setup_show_again',
      'set_sync_setup_retry',
      'set_sync_setup_cancel',
      'set_sync_setup_done',
    ] as const) {
      expect(encodeSettingsMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
    }
  });

  // The join's four messages.
  it('writes the join messages, the code as typed', () => {
    for (const type of [
      'set_sync_setup_request_approval',
      'set_sync_setup_choose_code',
      'set_sync_setup_use_code',
    ] as const) {
      expect(encodeSettingsMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
    }
    expect(encodeSettingsMessage({ type: 'set_sync_setup_join', code: ' ab-1 ' })).toBe(
      '{"v":1,"type":"set_sync_setup_join","code":" ab-1 "}',
    );
  });

  it('writes the confirmation with the code as typed', () => {
    expect(encodeSettingsMessage({ type: 'set_sync_setup_confirm', code: ' ab-1 ' })).toBe(
      '{"v":1,"type":"set_sync_setup_confirm","code":" ab-1 "}',
    );
  });
});

// The pairing page's members (the wire format,
// protocol/README.md "Settings window"; Mac DataCoreSetupView.swift, VIEW).
// Read leniently as the rest of the setup: nothing here makes `sync` or
// `setup` null.
describe('parseSettingsState: sync.setup on the pairing page', () => {
  const SYNC =
    '{"state":"not_started","set_up":"enabled","keyring":"usable","devices":"loading","device_list":[]';
  const ROWS = {
    skipped: 0,
    profiles: [] as unknown[],
    account_profiles: [] as unknown[],
    account_rows: [] as unknown[],
    spaces: [] as unknown[],
    account_spaces: [] as unknown[],
    overwrites: [] as unknown[],
    unassigned_account_spaces: 0,
    complete: false,
  };
  const parsed = (setup: Record<string, unknown>) =>
    parseSettingsState(STATE(`,"sync":${SYNC},"setup":${JSON.stringify(setup)}}`));
  const pairingOf = (setup: Record<string, unknown>) => {
    const state = parsed(setup);
    expect(state?.sync).not.toBeNull();
    expect(state?.sync?.setup).not.toBeNull();
    return state?.sync?.setup?.pairing;
  };
  const withRows = (rows: Record<string, unknown>, extra: Record<string, unknown> = {}) =>
    pairingOf({ page: 'pairing', step: 'profiles', pairing: { ...ROWS, ...rows }, ...extra });

  it('reads each step', () => {
    for (const step of ['profiles', 'spaces', 'review']) {
      expect(pairingOf({ page: 'pairing', step, pairing: ROWS })?.step).toBe(step);
    }
  });

  it('shows the progress page for an unknown step or rows it cannot read (Mac VIEW:220-225)', () => {
    for (const setup of [
      { page: 'pairing', step: 'later', pairing: ROWS },
      { page: 'pairing', pairing: ROWS },
      { page: 'pairing', step: 'profiles' },
      { page: 'pairing', step: 'profiles', pairing: 'rows' },
      { page: 'pairing', step: 'profiles', pairing: { ...ROWS, profiles: 'none' } },
      { page: 'pairing', step: 'profiles', pairing: { ...ROWS, spaces: [{ id: 'a' }] } },
      { page: 'pairing', step: 'profiles', pairing: { ...ROWS, skipped: -1 } },
      { page: 'pairing', step: 'profiles', pairing: { ...ROWS, account_rows: [3] } },
    ]) {
      const state = parsed(setup);
      expect(state?.sync?.setup?.page).toBe('pairing');
      expect(state?.sync?.setup?.pairing).toBeNull();
    }
  });

  it('reads the pairing member on the pairing page only', () => {
    expect(pairingOf({ page: 'working', step: 'profiles', pairing: ROWS })).toBeNull();
  });

  it('reads each note, and no note for a word it does not know', () => {
    const words: Record<string, string> = {
      incomplete: 'incomplete',
      refused: 'refused',
      reviewed_again: 'reviewedAgain',
      profile_not_created: 'profileNotCreated',
    };
    for (const [wire, note] of Object.entries(words)) {
      expect(withRows({}, { note: wire })?.note).toBe(note);
    }
    expect(withRows({}, { note: 'later' })?.note).toBeNull();
    expect(withRows({})?.note).toBeNull();
  });

  it('reads evaluating as sent only when true', () => {
    expect(withRows({}, { evaluating: true })?.evaluating).toBe(true);
    expect(withRows({}, { evaluating: 'yes' })?.evaluating).toBe(false);
    expect(withRows({})?.evaluating).toBe(false);
  });

  it('reads a selection it does not know as none ("Register as new", VIEW:645)', () => {
    const row = { id: 'Default', name: 'Personal', fixed: false, options: [] };
    const read = (selection: unknown) =>
      withRows({ profiles: [{ ...row, selection }] })?.rows.profiles[0];
    expect(read({ account_profile: 'a' })).toMatchObject({ selection: 'a' });
    expect(read({ register_new: true })).toMatchObject({ selection: null });
    for (const odd of [undefined, 'a', { register_new: false }, { account_profile: '' }, {}]) {
      expect(read(odd)).toMatchObject({ selection: null });
    }
  });

  it('reads an account row\u2019s choice it does not know as "Not on this device" (VIEW:688-690)', () => {
    const read = (choice: unknown) =>
      withRows({ account_rows: [{ account_profile: 'a', choice, creatable: false, adopters: [] }] })
        ?.rows.accountRows[0]?.choice;
    expect(read('none')).toBe('none');
    expect(read('create')).toBe('create');
    expect(read({ adopted_by: 'Profile 1' })).toEqual({ adoptedBy: 'Profile 1' });
    for (const odd of [undefined, 'adopt', { adopted_by: '' }, 3]) {
      expect(read(odd)).toBe('none');
    }
  });

  it('reads a Space row\u2019s choice it does not know as none ("Choose...", VIEW:745-746)', () => {
    const read = (choice: unknown) =>
      withRows({ spaces: [{ id: 's', name: 'Alpha', choice, options: [] }] })?.rows.spaces[0];
    expect(read({ account_space: 'x' })).toMatchObject({ accountSpace: 'x', addAsNew: false });
    expect(read({ add_as_new: true })).toMatchObject({ accountSpace: null, addAsNew: true });
    for (const odd of [undefined, { add_as_new: 1 }, 'x']) {
      expect(read(odd)).toMatchObject({ accountSpace: null, addAsNew: false });
    }
  });

  it('leaves out a change of a field it does not know (Mac shows no name, VIEW:801)', () => {
    const change = (field: string) => ({ field, local: { text: 'a' }, account: { text: 'b' } });
    const rows = withRows({
      overwrites: [{ space: 's', name: 'Alpha', changes: [change('later'), change('color')] }],
    })?.rows;
    expect(rows?.overwrites[0]?.changes.map((c) => c.field)).toEqual(['color']);
  });

  it('reads a value of a kind it does not know as the default (VIEW:810)', () => {
    const read = (local: unknown) =>
      withRows({
        overwrites: [
          { space: 's', name: 'Alpha', changes: [{ field: 'name', local, account: {} }] },
        ],
      })?.rows.overwrites[0]?.changes[0];
    expect(read({ text: 'Alpha' })?.local).toEqual({ kind: 'text', text: 'Alpha' });
    expect(read({ icon: 'star' })?.local).toEqual({ kind: 'icon', text: 'star' });
    expect(read({ percent: 40 })?.local).toEqual({ kind: 'percent', percent: 40 });
    expect(read({ default: true })?.local).toEqual({ kind: 'default' });
    for (const odd of [{ colour: 'red' }, { percent: 'x' }, 'Alpha', null]) {
      expect(read(odd)?.local).toEqual({ kind: 'default' });
    }
    expect(read({ text: 'Alpha' })?.account).toEqual({ kind: 'default' });
  });

  it('reads an unreadable account Profile\u2019s name as null', () => {
    expect(withRows({ account_profiles: [{ id: 'a' }] })?.rows.accountProfiles).toEqual([
      { id: 'a', name: null },
    ]);
  });
});

describe('encodeSettingsMessage: the pairing pages', () => {
  it('writes the menus with their row and one target', () => {
    expect(
      encodeSettingsMessage({
        type: 'set_sync_setup_choose_profile',
        profile: 'P',
        register_new: true,
      }),
    ).toBe('{"v":1,"type":"set_sync_setup_choose_profile","profile":"P","register_new":true}');
    expect(
      encodeSettingsMessage({
        type: 'set_sync_setup_choose_space',
        space: 's',
        account_space: 'a',
      }),
    ).toBe('{"v":1,"type":"set_sync_setup_choose_space","space":"s","account_space":"a"}');
  });
});

// The cleanup's member (protocol/README.md
// "Settings window"; Mac DataCoreSyncPaneView.swift:576-613). Read
// leniently, never making "sync" null.
// The requests of other devices and the note of
// the last decision (Mac DataCoreSyncPaneView.swift:508-539,
// :637-679). Read leniently: nothing here makes
// `sync` null.
describe('parseSettingsState: sync.requests and sync.request_note', () => {
  const SYNC =
    '{"state":"ready","set_up":"hidden","keyring":"usable","devices":"loading","device_list":[]';
  const syncWith = (members: string) =>
    parseSettingsState(STATE(`,"sync":${SYNC}${members}}`))?.sync;
  const ROW =
    '{"request_id":"r1","name":"N","platform":"linux","verification_code":"C","expires_ms":5}';

  it('reads none while the client leaves them out', () => {
    expect(syncWith('')?.requests).toEqual([]);
    expect(syncWith('')?.requestNote).toBeNull();
  });

  it('reads a request that is not an array as none, and the Sync pane stays', () => {
    for (const bad of ['"r1"', '{}', '3', 'null']) {
      const sync = syncWith(`,"requests":${bad}`);
      expect(sync).not.toBeNull();
      expect(sync?.requests).toEqual([]);
    }
  });

  it('leaves out a row it cannot read and shows the others', () => {
    const bad = [
      '"r1"',
      '{"name":"N","platform":"linux","verification_code":"C","expires_ms":5}',
      '{"request_id":"r2","platform":"linux","verification_code":"C","expires_ms":5}',
      '{"request_id":"r2","name":"N","verification_code":"C","expires_ms":5}',
      '{"request_id":"r2","name":"N","platform":"linux","expires_ms":5}',
      '{"request_id":"r2","name":"N","platform":"linux","verification_code":"C"}',
      '{"request_id":"r2","name":"N","platform":"linux","verification_code":"C","expires_ms":1.5}',
      '{"request_id":7,"name":"N","platform":"linux","verification_code":"C","expires_ms":5}',
    ];
    const sync = syncWith(`,"requests":[${bad.join(',')},${ROW}]`);
    expect(sync?.requests).toEqual([
      {
        requestId: 'r1',
        name: 'N',
        platform: 'linux',
        verificationCode: 'C',
        expiresMs: 5,
        busy: false,
      },
    ]);
  });

  it('reads busy only when sent as true', () => {
    const busy = (value: string) =>
      syncWith(`,"requests":[${ROW.slice(0, -1)},"busy":${value}}]`)?.requests[0]?.busy;
    expect(busy('true')).toBe(true);
    expect(busy('false')).toBe(false);
    expect(busy('"yes"')).toBe(false);
  });

  it('reads every note word, and a word it does not know as failed (Mac PANE:533-535)', () => {
    const words: Record<string, string> = {
      expired: 'expired',
      changed: 'changed',
      not_ready: 'notReady',
      not_enrolled: 'notEnrolled',
      not_signed_in: 'notSignedIn',
      failed: 'failed',
      new_word: 'failed',
    };
    for (const [wire, note] of Object.entries(words)) {
      expect(syncWith(`,"request_note":"${wire}"`)?.requestNote).toBe(note);
    }
    expect(syncWith(',"request_note":3')?.requestNote).toBe('failed');
  });
});

describe('parseSettingsState: sync.cleanup', () => {
  const SYNC =
    '{"state":"ready","set_up":"hidden","keyring":"usable","devices":"loading","device_list":[]';
  const cleanupOf = (cleanup: string) =>
    parseSettingsState(STATE(`,"sync":${SYNC},"cleanup":${cleanup}}`))?.sync?.cleanup;

  it('is null while the client leaves it out (no pane source)', () => {
    expect(parseSettingsState(STATE(`,"sync":${SYNC}}`))?.sync?.cleanup).toBeNull();
  });

  it('reads an empty object as nothing offered and no message', () => {
    expect(cleanupOf('{}')).toEqual({
      removeAndReset: false,
      setUpAgain: false,
      pending: false,
      running: false,
      message: null,
    });
  });

  it('reads every message word (Mac DataCoreSyncCleanup.swift:316-371)', () => {
    const words: Record<string, string> = {
      device_removed: 'deviceRemoved',
      account_sync_data_deleted: 'accountSyncDataDeleted',
      reconfigured: 'reconfigured',
      last_active_device: 'lastActiveDevice',
      not_last_device: 'notLastDevice',
      device_not_found: 'deviceNotFound',
      operation_conflict: 'operationConflict',
      not_registered: 'notRegistered',
      not_signed_in: 'notSignedIn',
      pending: 'pending',
      other_pending: 'otherPending',
      busy: 'busy',
      save_failed: 'saveFailed',
      blocked: 'blocked',
      unavailable: 'unavailable',
    };
    for (const [wire, message] of Object.entries(words)) {
      expect(cleanupOf(`{"message":"${wire}"}`)?.message).toBe(message);
    }
  });

  // Mac shows sync.setup.saveFailed for an outcome it
  // does not recognize (DataCoreSyncCleanup.swift:367-369).
  it('reads a message word it does not know as saveFailed', () => {
    expect(cleanupOf('{"message":"new_outcome"}')?.message).toBe('saveFailed');
    expect(cleanupOf('{"message":7}')?.message).toBe('saveFailed');
  });

  it('reads a flag as true only when it is true, and ignores members it does not know', () => {
    expect(
      cleanupOf('{"remove_and_reset":"yes","set_up_again":1,"pending":false,"running":true,"x":3}'),
    ).toEqual({
      removeAndReset: false,
      setUpAgain: false,
      pending: false,
      running: true,
      message: null,
    });
  });

  it('is null for a cleanup that is no object, and the Sync pane stays', () => {
    for (const bad of ['"on"', '[]', 'null', '3']) {
      const state = parseSettingsState(STATE(`,"sync":${SYNC},"cleanup":${bad}}`));
      expect(state?.sync).not.toBeNull();
      expect(state?.sync?.cleanup).toBeNull();
    }
  });
});

// The replace pages' members (the wire
// format, protocol/README.md "Settings window"; Mac DataCoreSetupView.swift
// :226-257, :836-1104 on the data-core branch). Read leniently as the rest of
// the setup; an offer that cannot be read whole is none,
// so the page shows progress rather than a part of what is deleted
// (Choice).
describe('parseSettingsState: sync.setup on the replace pages', () => {
  const SYNC =
    '{"state":"not_started","set_up":"enabled","keyring":"usable","devices":"loading","device_list":[]';
  const OFFER = {
    replaceable: true,
    default_unavailable: false,
    device: { profiles: 2, spaces: 3, bookmarks: 0, pins: 4, rules: 1 },
    account: { profiles: 1, spaces: 2, items: { bookmarks: 5, pins: 0, rules: 2 } },
    removed_profiles: ['Home'],
  };
  const setupOf = (setup: Record<string, unknown>) => {
    const state = parseSettingsState(STATE(`,"sync":${SYNC},"setup":${JSON.stringify(setup)}}`));
    expect(state?.sync).not.toBeNull();
    expect(state?.sync?.setup).not.toBeNull();
    return state?.sync?.setup;
  };

  it('reads the five page words (they were unknown words before)', () => {
    const words: Record<string, string> = {
      method: 'method',
      confirm_replace: 'confirmReplace',
      replacing: 'replacing',
      replace_retry: 'replaceRetry',
      replace_refused: 'replaceRefused',
    };
    for (const [wire, page] of Object.entries(words)) {
      expect(setupOf({ page: wire })?.page).toBe(page);
    }
  });

  it('reads the offer whole on the method and confirmation pages', () => {
    const offer = {
      replaceable: true,
      defaultUnavailable: false,
      device: { profiles: 2, spaces: 3, bookmarks: 0, pins: 4, rules: 1 },
      account: { profiles: 1, spaces: 2, items: { bookmarks: 5, pins: 0, rules: 2 } },
      removedProfiles: ['Home'],
    };
    expect(setupOf({ page: 'method', offer: OFFER })?.offer).toEqual(offer);
    expect(setupOf({ page: 'confirm_replace', offer: OFFER })?.offer).toEqual(offer);
    expect(
      setupOf({
        page: 'method',
        offer: { ...OFFER, replaceable: 'yes', default_unavailable: true },
      })?.offer,
    ).toEqual({ ...offer, replaceable: false, defaultUnavailable: true });
  });

  it('reads the account items as unknown when left out or unreadable (Mac VIEW:842, :891-903)', () => {
    for (const items of [
      undefined,
      'none',
      { bookmarks: 1, pins: 2 },
      { bookmarks: 1.5, pins: 0, rules: 0 },
    ]) {
      const account = { profiles: 1, spaces: 2, ...(items === undefined ? {} : { items }) };
      expect(setupOf({ page: 'method', offer: { ...OFFER, account } })?.offer?.account).toEqual({
        profiles: 1,
        spaces: 2,
        items: null,
      });
    }
  });

  it('shows no offer for one it cannot read whole', () => {
    const bad: unknown[] = [
      undefined,
      'offer',
      [],
      { ...OFFER, device: undefined },
      { ...OFFER, device: { ...OFFER.device, spaces: -1 } },
      { ...OFFER, device: { ...OFFER.device, rules: 1.5 } },
      { ...OFFER, device: { ...OFFER.device, pins: '4' } },
      { ...OFFER, account: { spaces: 2 } },
      { ...OFFER, account: 'all' },
      { ...OFFER, removed_profiles: undefined },
      { ...OFFER, removed_profiles: ['Home', 3] },
    ];
    for (const offer of bad) {
      const setup = setupOf({ page: 'method', offer });
      expect(setup?.page).toBe('method');
      expect(setup?.offer).toBeNull();
    }
  });

  it('reads the offer, the plan note and the refusal on their own pages only', () => {
    expect(setupOf({ page: 'replacing', offer: OFFER })?.offer).toBeNull();
    expect(setupOf({ page: 'pairing', offer: OFFER })?.offer).toBeNull();
    expect(
      setupOf({ page: 'confirm_replace', offer: OFFER, plan_changed: true })?.planChanged,
    ).toBe(true);
    expect(setupOf({ page: 'confirm_replace', offer: OFFER, plan_changed: 1 })?.planChanged).toBe(
      false,
    );
    expect(setupOf({ page: 'method', offer: OFFER, plan_changed: true })?.planChanged).toBe(false);
    expect(setupOf({ page: 'method', refusal: 'history' })?.refusal).toBeNull();
    expect(setupOf({ page: 'replace_retry', refusal: 'history' })?.refusal).toBeNull();
  });

  it('reads every refusal word on the refused page', () => {
    const words: Record<string, string> = {
      not_current: 'notCurrent',
      importing: 'importing',
      agent_running: 'agentRunning',
      default_space: 'defaultSpace',
      windows_stayed: 'windowsStayed',
      unknown: 'unknown',
      history: 'history',
      pending_work: 'pendingWork',
      imported_data: 'importedData',
      profile_not_deletable: 'profileNotDeletable',
    };
    for (const [wire, refusal] of Object.entries(words)) {
      expect(setupOf({ page: 'replace_refused', refusal: wire })?.refusal).toBe(refusal);
    }
  });

  // Choice: every refusal ends "Nothing was changed."
  it('reads an unknown or missing refusal word as unknown', () => {
    expect(setupOf({ page: 'replace_refused', refusal: 'new_reason' })?.refusal).toBe('unknown');
    expect(setupOf({ page: 'replace_refused' })?.refusal).toBe('unknown');
  });
});

describe('encodeSettingsMessage: the replace pages', () => {
  it('writes the five messages without fields', () => {
    for (const type of [
      'set_sync_setup_merge',
      'set_sync_setup_use_account',
      'set_sync_setup_back_to_method',
      'set_sync_setup_replace',
      'set_sync_setup_replace_retry',
    ] as const) {
      expect(encodeSettingsMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
    }
  });
});

// Starting sync over (the wire
// format, protocol/README.md "Settings window"; Mac's data-core branch
// DataCoreSetupView.swift, VIEW, and DataCoreSyncPaneView.swift, PANE). Read
// leniently: nothing here
// makes `sync` or `setup` null.
describe('parseSettingsState: sync.setup on the start-over pages', () => {
  const SYNC =
    '{"state":"not_started","set_up":"enabled","keyring":"usable","devices":"loading","device_list":[]';
  const setupOf = (setup: Record<string, unknown>) => {
    const state = parseSettingsState(STATE(`,"sync":${SYNC},"setup":${JSON.stringify(setup)}}`));
    expect(state?.sync).not.toBeNull();
    expect(state?.sync?.setup).not.toBeNull();
    return state?.sync?.setup;
  };

  it('reads the five page words (they were unknown words before)', () => {
    const words: Record<string, string> = {
      start_over_explanation: 'startOverExplanation',
      start_over_signing_in: 'startOverSigningIn',
      start_over_waiting: 'startOverWaiting',
      start_over_ready: 'startOverReady',
      start_over_ended: 'startOverEnded',
    };
    for (const [wire, page] of Object.entries(words)) {
      expect(setupOf({ page: wire })?.page).toBe(page);
    }
  });

  it('reads the four problem words (VIEW:533-540)', () => {
    const words: Record<string, string> = {
      start_over_not_sent: 'startOverNotSent',
      stale_sign_in: 'staleSignIn',
      start_over_not_finished: 'startOverNotFinished',
      start_over_not_cancelled: 'startOverNotCancelled',
    };
    for (const [wire, problem] of Object.entries(words)) {
      expect(setupOf({ page: 'problem', problem: wire })?.problem).toBe(problem);
    }
  });

  it('reads the offer of the third choice on the method page only (VIEW:166-169)', () => {
    expect(setupOf({ page: 'join_method', offers_start_over: true })?.offersStartOver).toBe(true);
    expect(setupOf({ page: 'join_method' })?.offersStartOver).toBe(false);
    expect(setupOf({ page: 'join_method', offers_start_over: 'yes' })?.offersStartOver).toBe(false);
    expect(setupOf({ page: 'join_code', offers_start_over: true })?.offersStartOver).toBe(false);
  });

  it('reads the note on the explanation only; an unknown word is sign_in_failed', () => {
    expect(
      setupOf({ page: 'start_over_explanation', start_over_note: 'sign_in_failed' })?.startOverNote,
    ).toBe('signInFailed');
    expect(
      setupOf({ page: 'start_over_explanation', start_over_note: 'wrong_account' })?.startOverNote,
    ).toBe('wrongAccount');
    expect(
      setupOf({ page: 'start_over_explanation', start_over_note: 'new_note' })?.startOverNote,
    ).toBe('signInFailed');
    expect(setupOf({ page: 'start_over_explanation' })?.startOverNote).toBeNull();
    expect(
      setupOf({ page: 'start_over_waiting', start_over_note: 'wrong_account' })?.startOverNote,
    ).toBeNull();
  });

  it('reads the code and the date on the waiting and ready pages', () => {
    const waiting = setupOf({
      page: 'start_over_waiting',
      verification_code: '7K2M-QX9P',
      execute_after_ms: 1765613700000,
    });
    expect(waiting?.verificationCode).toBe('7K2M-QX9P');
    expect(waiting?.executeAfterMs).toBe(1765613700000);
    const bare = setupOf({ page: 'start_over_waiting' });
    expect(bare?.verificationCode).toBe('');
    expect(bare?.executeAfterMs).toBeNull();
    expect(
      setupOf({ page: 'start_over_waiting', execute_after_ms: 'soon' })?.executeAfterMs,
    ).toBeNull();
    const ready = setupOf({ page: 'start_over_ready', verification_code: '7K2M-QX9P' });
    expect(ready?.verificationCode).toBe('7K2M-QX9P');
    expect(ready?.executeAfterMs).toBeNull();
    expect(
      setupOf({ page: 'start_over_explanation', verification_code: '7K2M-QX9P' })?.verificationCode,
    ).toBe('');
  });

  it('reads every end word and its date on the ended page only', () => {
    const words: Record<string, string> = {
      devices_active: 'devicesActive',
      blocked: 'blocked',
      request_exists: 'requestExists',
      denied: 'denied',
      expired: 'expired',
    };
    for (const [wire, end] of Object.entries(words)) {
      expect(setupOf({ page: 'start_over_ended', start_over_end: wire })?.startOverEnd).toBe(end);
    }
    const exists = setupOf({
      page: 'start_over_ended',
      start_over_end: 'request_exists',
      execute_after_ms: 1765613700000,
    });
    expect(exists?.executeAfterMs).toBe(1765613700000);
    expect(exists?.lastActiveMs).toBeNull();
    const active = setupOf({
      page: 'start_over_ended',
      start_over_end: 'devices_active',
      last_active_ms: 1765000000000,
    });
    expect(active?.lastActiveMs).toBe(1765000000000);
    expect(
      setupOf({ page: 'start_over_ended', start_over_end: 'new_end' })?.startOverEnd,
    ).toBeNull();
    expect(setupOf({ page: 'start_over_ended' })?.startOverEnd).toBeNull();
    expect(
      setupOf({ page: 'start_over_waiting', start_over_end: 'denied', last_active_ms: 5 }),
    ).toMatchObject({ startOverEnd: null, lastActiveMs: null });
  });
});

describe('parseSettingsState: sync.start_over and the answer', () => {
  const SYNC =
    '{"state":"ready","set_up":"hidden","keyring":"usable","devices":"loading","device_list":[]';
  const syncOf = (members: Record<string, unknown>) => {
    const extra = JSON.stringify(members).slice(1, -1);
    const sync = parseSettingsState(
      STATE(`,"sync":${SYNC}${extra === '' ? '' : ','}${extra}}`),
    )?.sync;
    expect(sync).not.toBeNull();
    return sync;
  };
  const REQUEST = {
    join_request_id: 'join-1',
    name: 'Work Laptop',
    platform: 'linux',
    verification_code: '7K2M-QX9P',
    created_ms: 1765440000000,
    execute_after_ms: 1765612800000,
    approvable: true,
  };

  it('is no banner and no answer while the client leaves them out', () => {
    expect(syncOf({})).toMatchObject({
      startOver: null,
      startOverAnswering: false,
      startOverAnswer: null,
      startOverAnswerNote: null,
    });
  });

  it('reads the request (PANE:683-707)', () => {
    expect(syncOf({ start_over: REQUEST, start_over_answering: true })).toMatchObject({
      startOver: {
        joinRequestId: 'join-1',
        name: 'Work Laptop',
        platform: 'linux',
        verificationCode: '7K2M-QX9P',
        createdMs: 1765440000000,
        executeAfterMs: 1765612800000,
        approvable: true,
      },
      startOverAnswering: true,
    });
    const noCode: Record<string, unknown> = { ...REQUEST, approvable: 'yes' };
    delete noCode['verification_code'];
    expect(syncOf({ start_over: noCode })?.startOver).toMatchObject({
      verificationCode: '',
      approvable: false,
    });
  });

  it('reads a request it cannot read as no banner, and the Sync pane stays', () => {
    for (const bad of [
      'on',
      [],
      { ...REQUEST, join_request_id: 7 },
      { ...REQUEST, name: null },
      { ...REQUEST, platform: undefined },
      { ...REQUEST, created_ms: 'today' },
      { ...REQUEST, execute_after_ms: -1 },
    ]) {
      expect(syncOf({ start_over: bad })?.startOver).toBeNull();
    }
  });

  it('reads the answer words; an unknown word is failed, the note only with failed', () => {
    expect(syncOf({ start_over_answer: 'approved' })?.startOverAnswer).toBe('approved');
    expect(syncOf({ start_over_answer: 'declined' })?.startOverAnswer).toBe('declined');
    expect(syncOf({ start_over_answer: 'new_answer' })?.startOverAnswer).toBe('failed');
    expect(
      syncOf({ start_over_answer: 'failed', start_over_answer_note: 'expired' }),
    ).toMatchObject({ startOverAnswer: 'failed', startOverAnswerNote: 'expired' });
    expect(
      syncOf({ start_over_answer: 'failed', start_over_answer_note: 'new_note' })
        ?.startOverAnswerNote,
    ).toBe('failed');
    expect(syncOf({ start_over_answer: 'failed' })?.startOverAnswerNote).toBeNull();
    expect(
      syncOf({ start_over_answer: 'approved', start_over_answer_note: 'expired' })
        ?.startOverAnswerNote,
    ).toBeNull();
  });
});

describe('encodeSettingsMessage: starting sync over', () => {
  it('writes the seven setup messages and the two pane messages without fields', () => {
    for (const type of [
      'set_sync_setup_start_over',
      'set_sync_setup_start_over_back',
      'set_sync_setup_start_over_again',
      'set_sync_setup_start_over_continue',
      'set_sync_setup_start_over_sign_in_cancel',
      'set_sync_setup_start_over_cancel_request',
      'set_sync_setup_start_over_finish',
      'set_sync_start_over_answer_seen',
      'set_sync_open_account_page',
    ] as const) {
      expect(encodeSettingsMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
    }
  });

  it('writes Approve with the request and the code, Decline with the request', () => {
    expect(
      encodeSettingsMessage({
        type: 'set_sync_start_over_approve',
        join_request_id: 'join-1',
        verification_code: '7K2M-QX9P',
      }),
    ).toBe(
      '{"v":1,"type":"set_sync_start_over_approve","join_request_id":"join-1","verification_code":"7K2M-QX9P"}',
    );
    expect(
      encodeSettingsMessage({ type: 'set_sync_start_over_decline', join_request_id: 'join-1' }),
    ).toBe('{"v":1,"type":"set_sync_start_over_decline","join_request_id":"join-1"}');
  });
});
