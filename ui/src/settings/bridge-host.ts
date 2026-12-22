// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { PageBridge } from '../bridge/page-bridge';
import type { SettingsPageMessage } from '../bridge/settings-protocol';
import {
  INITIAL_STATE,
  type AppearanceChoice,
  type LayoutMode,
  type PeekPanelSize,
  type ArchiveInterval,
  type ContentBlockingCategory,
  type CustomListSource,
  type DataPage,
  type NewSpace,
  type NewTabBehaviour,
  type PinScope,
  type SettingsHost,
  type SettingsState,
  type ShortcutKey,
  type SyncPairingAccountChoice,
  type UrlRuleSaveRow,
} from './host';

/**
 * The settings host over the framework's bridge: the page's intents become
 * messages for the client, and the client's state, which it sends after
 * every change, is what the page shows.
 */
export class BridgeSettingsHost implements SettingsHost {
  private state: SettingsState = INITIAL_STATE;
  private readonly listeners = new Set<() => void>();

  constructor(private readonly bridge: PageBridge<SettingsState, SettingsPageMessage>) {
    bridge.subscribe((state) => {
      this.state = state;
      for (const listener of [...this.listeners]) listener();
    });
    // After the subscription: the client answers 'ready' with its state.
    bridge.ready();
  }

  getState = (): SettingsState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  setShortcutRecording(on: boolean): void {
    this.bridge.send({ type: 'set_shortcut_recording', text: on ? 'on' : 'off' });
  }
  setShortcut(commandId: number, key: ShortcutKey | null): void {
    this.bridge.send({ type: 'set_shortcut', command_id: commandId, key });
  }
  resetShortcut(commandId: number): void {
    this.bridge.send({ type: 'set_shortcut_reset', command_id: commandId });
  }
  signOut(): void {
    this.bridge.send({ type: 'set_sign_out' });
  }
  close(): void {
    this.bridge.send({ type: 'set_close' });
  }
  setNewTab(behaviour: NewTabBehaviour): void {
    this.bridge.send({ type: 'set_new_tab', text: behaviour });
  }
  setNewTabsAtTop(atTop: boolean): void {
    this.bridge.send({ type: 'set_new_tabs_at_top', text: atTop ? 'on' : 'off' });
  }
  setLayoutMode(mode: LayoutMode): void {
    this.bridge.send({ type: 'set_layout_mode', text: mode });
  }
  showProfile(id: string): void {
    this.bridge.send({ type: 'set_profile_show', profile_id: id });
  }
  hideProfile(id: string): void {
    this.bridge.send({ type: 'set_profile_hide', profile_id: id });
  }
  setEngine(profileId: string, keyword: string): void {
    this.bridge.send({ type: 'set_engine', profile_id: profileId, text: keyword });
  }
  openPage(profileId: string, page: DataPage): void {
    this.bridge.send({ type: 'set_open', profile_id: profileId, text: page });
  }
  openSettings(): void {
    this.bridge.send({ type: 'set_open_settings' });
  }
  checkDefaultBrowser(): void {
    this.bridge.send({ type: 'set_default_browser_check' });
  }
  requestDefaultBrowser(): void {
    this.bridge.send({ type: 'set_default_browser' });
  }
  chooseFolder(profileId: string): void {
    this.bridge.send({ type: 'set_folder', profile_id: profileId });
  }
  setArchiveAfter(profileId: string, minutes: ArchiveInterval): void {
    this.bridge.send({ type: 'set_archive_after', profile_id: profileId, text: String(minutes) });
  }
  setContentBlocking(profileId: string, category: ContentBlockingCategory, on: boolean): void {
    this.bridge.send({
      type: on ? 'set_content_blocking_on' : 'set_content_blocking_off',
      profile_id: profileId,
      text: category,
    });
  }
  setContentBlockingList(profileId: string, listId: string, checked: boolean): void {
    this.bridge.send({
      type: checked ? 'set_content_blocking_list_on' : 'set_content_blocking_list_off',
      profile_id: profileId,
      text: listId,
    });
  }
  downloadContentBlockingList(profileId: string, listId: string): void {
    this.bridge.send({
      type: 'set_content_blocking_download',
      profile_id: profileId,
      text: listId,
    });
  }
  openContentBlockingSource(profileId: string, listId: string): void {
    this.bridge.send({
      type: 'set_content_blocking_open_source',
      profile_id: profileId,
      text: listId,
    });
  }
  addContentBlockingCustomList(
    profileId: string,
    request: string,
    name: string,
    source: CustomListSource,
  ): void {
    this.bridge.send({
      type: 'set_content_blocking_add',
      profile_id: profileId,
      request,
      text: name,
      ...source,
    });
  }
  removeContentBlockingCustomList(profileId: string, listId: string): void {
    this.bridge.send({
      type: 'set_content_blocking_remove',
      profile_id: profileId,
      text: listId,
    });
  }
  createProfile(name: string): void {
    this.bridge.send({ type: 'set_profile_create', text: name });
  }
  renameProfile(id: string, name: string): void {
    this.bridge.send({ type: 'set_profile_rename', profile_id: id, text: name });
  }
  renameSpace(id: string, name: string): void {
    this.bridge.send({ type: 'set_space_rename', space_id: id, text: name });
  }
  deleteSpace(id: string): void {
    this.bridge.send({ type: 'set_space_delete', space_id: id });
  }
  createSpace(space: NewSpace): void {
    this.bridge.send({
      type: 'set_space_create',
      text: space.name,
      profile_id: space.profileId,
      icon: space.icon,
      theme: space.theme,
      color: space.color,
      request: space.request,
    });
  }
  changeSpaceProfile(spaceId: string, profileId: string): void {
    this.bridge.send({ type: 'set_space_profile', space_id: spaceId, profile_id: profileId });
  }
  setPinScope(scope: PinScope, spaceId: string): void {
    this.bridge.send({ type: 'set_pin_scope', text: scope, space_id: spaceId });
  }
  deleteProfile(id: string): void {
    this.bridge.send({ type: 'set_profile_delete', profile_id: id });
  }
  setSpaceIcon(spaceId: string, icon: string): void {
    this.bridge.send({ type: 'set_space_icon', space_id: spaceId, text: icon });
  }
  setSpaceTheme(spaceId: string, theme: string): void {
    this.bridge.send({ type: 'set_space_theme', space_id: spaceId, text: theme });
  }
  setDeveloperMode(on: boolean): void {
    this.bridge.send({ type: 'set_developer_mode', text: on ? 'on' : 'off' });
  }
  setGroupTabsOpenedFromLinks(on: boolean): void {
    this.bridge.send({ type: 'set_group_tabs_from_links', text: on ? 'on' : 'off' });
  }

  setRestoreLastSession(on: boolean): void {
    this.bridge.send({ type: 'set_restore_last_session', text: on ? 'on' : 'off' });
  }
  setDoubleClickToCloseTabs(on: boolean): void {
    this.bridge.send({ type: 'set_double_click_close', text: on ? 'on' : 'off' });
  }
  setAlwaysShowUrlPath(on: boolean): void {
    this.bridge.send({ type: 'set_always_show_url_path', text: on ? 'on' : 'off' });
  }

  setOpenTabIndicators(on: boolean): void {
    this.bridge.send({ type: 'set_open_tab_indicators', text: on ? 'on' : 'off' });
  }
  setUnloadedTabIndicators(on: boolean): void {
    this.bridge.send({ type: 'set_unloaded_tab_indicators', text: on ? 'on' : 'off' });
  }
  setKeepPinnedTabsLoaded(on: boolean): void {
    this.bridge.send({ type: 'set_keep_pinned_tabs_loaded', text: on ? 'on' : 'off' });
  }

  setAutoPictureInPicture(on: boolean): void {
    this.bridge.send({ type: 'set_auto_picture_in_picture', text: on ? 'on' : 'off' });
  }

  setPeekView(on: boolean): void {
    this.bridge.send({ type: 'set_peek_view', text: on ? 'on' : 'off' });
  }
  setAutoPeekView(on: boolean): void {
    this.bridge.send({ type: 'set_auto_peek_view', text: on ? 'on' : 'off' });
  }
  setAutoPeekSameSite(on: boolean): void {
    this.bridge.send({ type: 'set_auto_peek_same_site', text: on ? 'on' : 'off' });
  }
  setPeekPanelSize(size: PeekPanelSize): void {
    this.bridge.send({ type: 'set_peek_panel_size', text: size });
  }
  setAppearance(choice: AppearanceChoice): void {
    this.bridge.send({ type: 'set_appearance', text: choice });
  }
  setAgentAccess(on: boolean): void {
    this.bridge.send({ type: 'set_agent_access', text: on ? 'on' : 'off' });
  }
  setUnstyledOperatingPage(on: boolean): void {
    this.bridge.send({ type: 'set_unstyled_operating_page', text: on ? 'on' : 'off' });
  }
  setUserSpaceOperations(on: boolean): void {
    this.bridge.send({ type: 'set_user_space_operations', text: on ? 'on' : 'off' });
  }
  setAgentProfile(id: string, allowed: boolean): void {
    this.bridge.send({
      type: 'set_agent_profile',
      profile_id: id,
      text: allowed ? 'on' : 'off',
    });
  }
  installSkill(which: string): void {
    this.bridge.send({ type: 'set_skill_install', text: which });
  }
  saveUrlRules(rows: readonly UrlRuleSaveRow[], removed: readonly string[]): void {
    this.bridge.send({
      type: 'set_url_rules',
      rows: rows.map((row) => ({
        id: row.id,
        kind: row.kind,
        value: row.value,
        space_id: row.spaceId,
        ask: row.ask,
        touched: row.touched,
      })),
      removed,
    });
  }
  answerSkillQuestion(replace: boolean): void {
    this.bridge.send({ type: 'set_skill_answer', text: replace ? 'replace' : 'cancel' });
  }
  showSyncPane(): void {
    this.bridge.send({ type: 'set_sync_pane_show' });
  }
  hideSyncPane(): void {
    this.bridge.send({ type: 'set_sync_pane_hide' });
  }
  syncNow(): void {
    this.bridge.send({ type: 'set_sync_now' });
  }
  setUpSync(): void {
    this.bridge.send({ type: 'set_sync_set_up' });
  }
  signInForSync(): void {
    this.bridge.send({ type: 'set_sync_sign_in' });
  }
  retrySyncKeyStore(): void {
    this.bridge.send({ type: 'set_sync_key_retry' });
  }
  removeThisDeviceFromSync(): void {
    this.bridge.send({ type: 'set_sync_remove_this_device' });
  }
  resetSync(): void {
    this.bridge.send({ type: 'set_sync_reset' });
  }
  setUpSyncAgain(): void {
    this.bridge.send({ type: 'set_sync_set_up_again' });
  }
  retrySyncCleanup(): void {
    this.bridge.send({ type: 'set_sync_cleanup_retry' });
  }
  approveSyncRequest(requestId: string, verificationCode: string): void {
    this.bridge.send({
      type: 'set_sync_request_approve',
      request_id: requestId,
      verification_code: verificationCode,
    });
  }
  denySyncRequest(requestId: string): void {
    this.bridge.send({ type: 'set_sync_request_deny', request_id: requestId });
  }
  beginSyncSetup(): void {
    this.bridge.send({ type: 'set_sync_setup_begin' });
  }
  syncSetupCodeSaved(): void {
    this.bridge.send({ type: 'set_sync_setup_code_saved' });
  }
  showSyncSetupCodeAgain(): void {
    this.bridge.send({ type: 'set_sync_setup_show_again' });
  }
  confirmSyncSetup(code: string): void {
    this.bridge.send({ type: 'set_sync_setup_confirm', code });
  }
  requestSyncSetupApproval(): void {
    this.bridge.send({ type: 'set_sync_setup_request_approval' });
  }
  chooseSyncSetupCode(): void {
    this.bridge.send({ type: 'set_sync_setup_choose_code' });
  }
  useSyncSetupCode(): void {
    this.bridge.send({ type: 'set_sync_setup_use_code' });
  }
  joinSyncSetup(code: string): void {
    this.bridge.send({ type: 'set_sync_setup_join', code });
  }
  retrySyncSetup(): void {
    this.bridge.send({ type: 'set_sync_setup_retry' });
  }
  cancelSyncSetup(): void {
    this.bridge.send({ type: 'set_sync_setup_cancel' });
  }
  finishSyncSetup(): void {
    this.bridge.send({ type: 'set_sync_setup_done' });
  }
  chooseSyncPairingProfile(profile: string, accountProfile: string | null): void {
    this.bridge.send(
      accountProfile === null
        ? { type: 'set_sync_setup_choose_profile', profile, register_new: true }
        : { type: 'set_sync_setup_choose_profile', profile, account_profile: accountProfile },
    );
  }
  chooseSyncPairingAccountProfile(accountProfile: string, choice: SyncPairingAccountChoice): void {
    this.bridge.send(
      typeof choice === 'string'
        ? { type: 'set_sync_setup_choose_account_profile', account_profile: accountProfile, choice }
        : {
            type: 'set_sync_setup_choose_account_profile',
            account_profile: accountProfile,
            choice: 'adopt',
            adopted_by: choice.adoptedBy,
          },
    );
  }
  chooseSyncPairingSpace(space: string, accountSpace: string | null): void {
    this.bridge.send(
      accountSpace === null
        ? { type: 'set_sync_setup_choose_space', space, add_as_new: true }
        : { type: 'set_sync_setup_choose_space', space, account_space: accountSpace },
    );
  }
  continueSyncPairing(): void {
    this.bridge.send({ type: 'set_sync_setup_pairing_continue' });
  }
  backSyncPairing(): void {
    this.bridge.send({ type: 'set_sync_setup_pairing_back' });
  }
  finishSyncPairing(): void {
    this.bridge.send({ type: 'set_sync_setup_finish' });
  }
  chooseSyncSetupMerge(): void {
    this.bridge.send({ type: 'set_sync_setup_merge' });
  }
  chooseSyncSetupAccountData(): void {
    this.bridge.send({ type: 'set_sync_setup_use_account' });
  }
  backToSyncSetupMethod(): void {
    this.bridge.send({ type: 'set_sync_setup_back_to_method' });
  }
  replaceSyncSetupData(): void {
    this.bridge.send({ type: 'set_sync_setup_replace' });
  }
  retrySyncSetupReplace(): void {
    this.bridge.send({ type: 'set_sync_setup_replace_retry' });
  }
  showSyncSetupStartOver(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over' });
  }
  leaveSyncSetupStartOver(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_back' });
  }
  startSyncSetupStartOverAgain(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_again' });
  }
  continueSyncSetupStartOver(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_continue' });
  }
  cancelSyncSetupStartOverSignIn(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_sign_in_cancel' });
  }
  cancelSyncSetupStartOverRequest(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_cancel_request' });
  }
  finishSyncSetupStartOver(): void {
    this.bridge.send({ type: 'set_sync_setup_start_over_finish' });
  }
  approveSyncStartOver(joinRequestId: string, verificationCode: string): void {
    this.bridge.send({
      type: 'set_sync_start_over_approve',
      join_request_id: joinRequestId,
      verification_code: verificationCode,
    });
  }
  declineSyncStartOver(joinRequestId: string): void {
    this.bridge.send({ type: 'set_sync_start_over_decline', join_request_id: joinRequestId });
  }
  dismissSyncStartOverAnswer(): void {
    this.bridge.send({ type: 'set_sync_start_over_answer_seen' });
  }
  openSyncAccountPage(): void {
    this.bridge.send({ type: 'set_sync_open_account_page' });
  }
}
