// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { FakeBridge } from '../bridge/fake-page-bridge';
import type { SettingsPageMessage } from '../bridge/settings-protocol';
import { BridgeSettingsHost } from './bridge-host';
import type { SettingsState } from './host';

describe('BridgeSettingsHost', () => {
  it('says ready after subscribing, so the client\u2019s answer is not missed', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    new BridgeSettingsHost(bridge);
    expect(bridge.log).toEqual(['subscribe', 'ready']);
  });

  it('shows what the client sends and tells its listeners', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    expect(host.getState().account).toBe('guest');
    expect(host.getState().engines).toBeNull();
    let told = 0;
    const off = host.subscribe(() => told++);
    const signedIn = {
      account: 'signedIn',
      signInSupported: true,
      newTab: 'ntp',
      settingsProfile: 'Default',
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
      defaultBrowser: 'default',
      agentProfiles: [],
      skillTargets: [],
      skillQuestion: '',
      skillNotice: null,
      urlRules: [],
      urlRulesOpen: false,
      urlRulesResult: null,
      sync: null,
    } as const;
    bridge.deliver(signedIn);
    expect(host.getState()).toEqual(signedIn);
    off();
    bridge.deliver({ ...signedIn, account: 'guest' });
    expect(told).toBe(1);
  });

  it('sends an Archive tabs after choice with its profile', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.setArchiveAfter('P 1', 4320);
    expect(bridge.sent).toEqual([{ type: 'set_archive_after', profile_id: 'P 1', text: '4320' }]);
  });

  it('sends the content blocking intents with their profile', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.setContentBlocking('P 1', 'ads', true);
    host.setContentBlocking('P 1', 'cookie_banners', false);
    host.setContentBlockingList('P 1', 'easylist', true);
    host.setContentBlockingList('P 1', 'custom-1', false);
    host.downloadContentBlockingList('P 1', 'easylist');
    host.openContentBlockingSource('P 1', 'easylist');
    expect(bridge.sent).toEqual([
      { type: 'set_content_blocking_on', profile_id: 'P 1', text: 'ads' },
      { type: 'set_content_blocking_off', profile_id: 'P 1', text: 'cookie_banners' },
      { type: 'set_content_blocking_list_on', profile_id: 'P 1', text: 'easylist' },
      { type: 'set_content_blocking_list_off', profile_id: 'P 1', text: 'custom-1' },
      { type: 'set_content_blocking_download', profile_id: 'P 1', text: 'easylist' },
      { type: 'set_content_blocking_open_source', profile_id: 'P 1', text: 'easylist' },
    ]);
  });

  it('sends a custom list to add with its token and its one source, as typed', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.addContentBlockingCustomList('P 1', 'r1', 'By address', { url: 'https://a.example/l' });
    host.addContentBlockingCustomList('P 1', 'r2', 'Typed', { rules: ' ||a^\n\n! b ' });
    host.removeContentBlockingCustomList('P 1', 'custom-1');
    expect(bridge.sent).toEqual([
      {
        type: 'set_content_blocking_add',
        profile_id: 'P 1',
        request: 'r1',
        text: 'By address',
        url: 'https://a.example/l',
      },
      {
        type: 'set_content_blocking_add',
        profile_id: 'P 1',
        request: 'r2',
        text: 'Typed',
        rules: ' ||a^\n\n! b ',
      },
      { type: 'set_content_blocking_remove', profile_id: 'P 1', text: 'custom-1' },
    ]);
  });

  it('turns the intents into messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.signOut();
    host.close();
    host.setNewTab('omnibox');
    host.setNewTabsAtTop(true);
    host.setNewTabsAtTop(false);
    host.setLayoutMode('balanced');
    host.setLayoutMode('performance');
    host.setEngine('P 1', 'bing.com');
    host.openPage('P 1', 'notifications');
    host.openSettings();
    host.chooseFolder('P 1');
    host.showProfile('P 1');
    host.hideProfile('P 1');
    host.createProfile('Work');
    host.renameProfile('P 1', 'Projects');
    host.deleteProfile('P 1');
    host.setDeveloperMode(true);
    host.setDoubleClickToCloseTabs(true);
    host.setDoubleClickToCloseTabs(false);
    host.setGroupTabsOpenedFromLinks(true);
    host.setRestoreLastSession(false);
    host.setRestoreLastSession(true);
    host.setAlwaysShowUrlPath(true);
    host.setOpenTabIndicators(true);
    host.setUnloadedTabIndicators(false);
    host.setKeepPinnedTabsLoaded(false);
    host.setAutoPictureInPicture(false);
    host.setAutoPictureInPicture(true);
    host.setPeekView(false);
    host.setAutoPeekView(false);
    host.setAutoPeekSameSite(true);
    host.setPeekPanelSize('small');
    host.setAppearance('dark');
    host.setAgentAccess(false);
    host.setUnstyledOperatingPage(true);
    host.setUnstyledOperatingPage(false);
    host.setUserSpaceOperations(true);
    host.setUserSpaceOperations(false);
    host.setAgentProfile('P 1', false);
    host.setAgentProfile('Default', true);
    host.installSkill('claude');
    host.installSkill('all');
    host.answerSkillQuestion(true);
    host.answerSkillQuestion(false);
    host.checkDefaultBrowser();
    host.requestDefaultBrowser();
    expect(bridge.sent).toEqual([
      { type: 'set_sign_out' },
      { type: 'set_close' },
      { type: 'set_new_tab', text: 'omnibox' },
      { type: 'set_new_tabs_at_top', text: 'on' },
      { type: 'set_new_tabs_at_top', text: 'off' },
      { type: 'set_layout_mode', text: 'balanced' },
      { type: 'set_layout_mode', text: 'performance' },
      { type: 'set_engine', profile_id: 'P 1', text: 'bing.com' },
      { type: 'set_open', profile_id: 'P 1', text: 'notifications' },
      { type: 'set_open_settings' },
      { type: 'set_folder', profile_id: 'P 1' },
      { type: 'set_profile_show', profile_id: 'P 1' },
      { type: 'set_profile_hide', profile_id: 'P 1' },
      { type: 'set_profile_create', text: 'Work' },
      { type: 'set_profile_rename', profile_id: 'P 1', text: 'Projects' },
      { type: 'set_profile_delete', profile_id: 'P 1' },
      { type: 'set_developer_mode', text: 'on' },
      { type: 'set_double_click_close', text: 'on' },
      { type: 'set_double_click_close', text: 'off' },
      { type: 'set_group_tabs_from_links', text: 'on' },
      { type: 'set_restore_last_session', text: 'off' },
      { type: 'set_restore_last_session', text: 'on' },
      { type: 'set_always_show_url_path', text: 'on' },
      { type: 'set_open_tab_indicators', text: 'on' },
      { type: 'set_unloaded_tab_indicators', text: 'off' },
      { type: 'set_keep_pinned_tabs_loaded', text: 'off' },
      { type: 'set_auto_picture_in_picture', text: 'off' },
      { type: 'set_auto_picture_in_picture', text: 'on' },
      { type: 'set_peek_view', text: 'off' },
      { type: 'set_auto_peek_view', text: 'off' },
      { type: 'set_auto_peek_same_site', text: 'on' },
      { type: 'set_peek_panel_size', text: 'small' },
      { type: 'set_appearance', text: 'dark' },
      { type: 'set_agent_access', text: 'off' },
      { type: 'set_unstyled_operating_page', text: 'on' },
      { type: 'set_unstyled_operating_page', text: 'off' },
      { type: 'set_user_space_operations', text: 'on' },
      { type: 'set_user_space_operations', text: 'off' },
      { type: 'set_agent_profile', profile_id: 'P 1', text: 'off' },
      { type: 'set_agent_profile', profile_id: 'Default', text: 'on' },
      { type: 'set_skill_install', text: 'claude' },
      { type: 'set_skill_install', text: 'all' },
      { type: 'set_skill_answer', text: 'replace' },
      { type: 'set_skill_answer', text: 'cancel' },
      { type: 'set_default_browser_check' },
      { type: 'set_default_browser' },
    ]);
  });

  it('turns the Spaces pane\u2019s icon and colour intents into messages with the Space\u2019s id', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.setSpaceIcon('s2', 'phi:phi-icon-camera');
    host.setSpaceTheme('s2', 'coral');
    expect(bridge.sent).toEqual([
      { type: 'set_space_icon', space_id: 's2', text: 'phi:phi-icon-camera' },
      { type: 'set_space_theme', space_id: 's2', text: 'coral' },
    ]);
  });

  it('turns a confirmed pinned tab scope into one message with the selected Space', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.setPinScope('app', 's2');
    expect(bridge.sent).toEqual([{ type: 'set_pin_scope', text: 'app', space_id: 's2' }]);
  });

  it('turns the URL rules editor\u2019s Save into one message with the client\u2019s words', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.saveUrlRules(
      [{ id: 'r1', kind: 'url', value: 'a.b/c', spaceId: 's2', ask: true, touched: ['ask'] }],
      ['r2'],
    );
    expect(bridge.sent).toEqual([
      {
        type: 'set_url_rules',
        rows: [
          { id: 'r1', kind: 'url', value: 'a.b/c', space_id: 's2', ask: true, touched: ['ask'] },
        ],
        removed: ['r2'],
      },
    ]);
  });

  it('turns the new Space dialog\u2019s ask into one message with its token', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.createSpace({
      request: 'r1',
      name: 'Travel',
      profileId: 'P 1',
      icon: 'phi:phi-icon-mail',
      theme: 'mint',
      color: '#8AE25A',
    });
    expect(bridge.sent).toEqual([
      {
        type: 'set_space_create',
        text: 'Travel',
        profile_id: 'P 1',
        icon: 'phi:phi-icon-mail',
        theme: 'mint',
        color: '#8AE25A',
        request: 'r1',
      },
    ]);
  });

  // The setup's seven buttons.
  it('turns the setup\u2019s buttons into their messages, the code as typed', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.beginSyncSetup();
    host.syncSetupCodeSaved();
    host.showSyncSetupCodeAgain();
    host.confirmSyncSetup(' AB-1 ');
    host.retrySyncSetup();
    host.cancelSyncSetup();
    host.finishSyncSetup();
    expect(bridge.sent).toEqual([
      { type: 'set_sync_setup_begin' },
      { type: 'set_sync_setup_code_saved' },
      { type: 'set_sync_setup_show_again' },
      { type: 'set_sync_setup_confirm', code: ' AB-1 ' },
      { type: 'set_sync_setup_retry' },
      { type: 'set_sync_setup_cancel' },
      { type: 'set_sync_setup_done' },
    ]);
  });

  // The join's buttons and the
  // decisions on other devices' requests.
  it('turns the join\u2019s buttons and the request rows\u2019 decisions into their messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.requestSyncSetupApproval();
    host.chooseSyncSetupCode();
    host.useSyncSetupCode();
    host.joinSyncSetup(' AB-1 ');
    host.approveSyncRequest('req-1', '7K2M-QX9P');
    host.denySyncRequest('req-2');
    expect(bridge.sent).toEqual([
      { type: 'set_sync_setup_request_approval' },
      { type: 'set_sync_setup_choose_code' },
      { type: 'set_sync_setup_use_code' },
      { type: 'set_sync_setup_join', code: ' AB-1 ' },
      { type: 'set_sync_request_approve', request_id: 'req-1', verification_code: '7K2M-QX9P' },
      { type: 'set_sync_request_deny', request_id: 'req-2' },
    ]);
  });

  // The pairing pages' menus and buttons (the
  // messages, protocol/README.md "Settings window").
  it('turns the pairing pages\u2019 menus and buttons into their messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.chooseSyncPairingProfile('Default', 'acct-1');
    host.chooseSyncPairingProfile('Profile 1', null);
    host.chooseSyncPairingAccountProfile('acct-2', 'none');
    host.chooseSyncPairingAccountProfile('acct-2', 'create');
    host.chooseSyncPairingAccountProfile('acct-2', { adoptedBy: 'Profile 1' });
    host.chooseSyncPairingSpace('space-a', 'acct-space-a');
    host.chooseSyncPairingSpace('space-b', null);
    host.continueSyncPairing();
    host.backSyncPairing();
    host.finishSyncPairing();
    host.finishSyncSetup();
    expect(bridge.sent).toEqual([
      { type: 'set_sync_setup_choose_profile', profile: 'Default', account_profile: 'acct-1' },
      { type: 'set_sync_setup_choose_profile', profile: 'Profile 1', register_new: true },
      { type: 'set_sync_setup_choose_account_profile', account_profile: 'acct-2', choice: 'none' },
      {
        type: 'set_sync_setup_choose_account_profile',
        account_profile: 'acct-2',
        choice: 'create',
      },
      {
        type: 'set_sync_setup_choose_account_profile',
        account_profile: 'acct-2',
        choice: 'adopt',
        adopted_by: 'Profile 1',
      },
      { type: 'set_sync_setup_choose_space', space: 'space-a', account_space: 'acct-space-a' },
      { type: 'set_sync_setup_choose_space', space: 'space-b', add_as_new: true },
      { type: 'set_sync_setup_pairing_continue' },
      { type: 'set_sync_setup_pairing_back' },
      { type: 'set_sync_setup_finish' },
      // Done stays its own message.
      { type: 'set_sync_setup_done' },
    ]);
  });

  it('turns the Shortcuts pane\u2019s calls into their messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    const key = { vk: 120, ctrl: true, shift: true, alt: false };
    host.setShortcutRecording(true);
    host.setShortcutRecording(false);
    host.setShortcut(34014, key);
    host.setShortcut(40010, null);
    host.resetShortcut(34014);
    expect(bridge.sent).toEqual([
      { type: 'set_shortcut_recording', text: 'on' },
      { type: 'set_shortcut_recording', text: 'off' },
      { type: 'set_shortcut', command_id: 34014, key },
      { type: 'set_shortcut', command_id: 40010, key: null },
      { type: 'set_shortcut_reset', command_id: 34014 },
    ]);
  });

  // The replace pages' buttons (the messages,
  // protocol/README.md "Settings window"), each without fields.
  it('turns the replace pages\u2019 buttons into their messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.chooseSyncSetupMerge();
    host.chooseSyncSetupAccountData();
    host.backToSyncSetupMethod();
    host.replaceSyncSetupData();
    host.retrySyncSetupReplace();
    expect(bridge.sent).toEqual([
      { type: 'set_sync_setup_merge' },
      { type: 'set_sync_setup_use_account' },
      { type: 'set_sync_setup_back_to_method' },
      { type: 'set_sync_setup_replace' },
      { type: 'set_sync_setup_replace_retry' },
    ]);
  });

  // Starting sync over (the
  // messages); only Approve and Decline carry fields.
  it('turns the start-over buttons into their messages', () => {
    const bridge = new FakeBridge<SettingsState, SettingsPageMessage>();
    const host = new BridgeSettingsHost(bridge);
    host.showSyncSetupStartOver();
    host.leaveSyncSetupStartOver();
    host.startSyncSetupStartOverAgain();
    host.continueSyncSetupStartOver();
    host.cancelSyncSetupStartOverSignIn();
    host.cancelSyncSetupStartOverRequest();
    host.finishSyncSetupStartOver();
    host.approveSyncStartOver('join-1', '7K2M-QX9P');
    host.declineSyncStartOver('join-1');
    host.dismissSyncStartOverAnswer();
    host.openSyncAccountPage();
    expect(bridge.sent).toEqual([
      { type: 'set_sync_setup_start_over' },
      { type: 'set_sync_setup_start_over_back' },
      { type: 'set_sync_setup_start_over_again' },
      { type: 'set_sync_setup_start_over_continue' },
      { type: 'set_sync_setup_start_over_sign_in_cancel' },
      { type: 'set_sync_setup_start_over_cancel_request' },
      { type: 'set_sync_setup_start_over_finish' },
      {
        type: 'set_sync_start_over_approve',
        join_request_id: 'join-1',
        verification_code: '7K2M-QX9P',
      },
      { type: 'set_sync_start_over_decline', join_request_id: 'join-1' },
      { type: 'set_sync_start_over_answer_seen' },
      { type: 'set_sync_open_account_page' },
    ]);
  });
});
