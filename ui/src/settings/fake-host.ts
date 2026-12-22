// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  INITIAL_STATE,
  type AppearanceChoice,
  type LayoutMode,
  type ArchiveInterval,
  type ContentBlockingCategory,
  type CustomListSource,
  type DataPage,
  type NewSpace,
  type NewTabBehaviour,
  type PeekPanelSize,
  type PinScope,
  type SettingsHost,
  type SettingsState,
  type ShortcutKey,
  type SyncPairingAccountChoice,
  type UrlRuleSaveRow,
} from './host';

/** "@<id>" of the profile a call names; nothing for a state with no profiles. */
function suffix(profileId: string): string {
  return profileId === '' ? '' : `@${profileId}`;
}

/**
 * A `SettingsHost` for tests and the dev page: it records every call in
 * `calls` and changes state only through `set`, as the client would.
 */
export class FakeSettingsHost implements SettingsHost {
  readonly calls: string[] = [];
  /** The profiles whose settings the page said it shows: a view, not a user's call. */
  readonly shows: string[] = [];
  /** The profiles whose card the page said it took down. */
  readonly hides: string[] = [];
  /** How often the page asked for the default-browser card to be read: a view, not a user's call. */
  defaultBrowserChecks = 0;
  /** How often the page said its Sync pane is shown / taken down: views, not a user's calls. */
  syncShows = 0;
  syncHides = 0;
  private state: SettingsState;
  private readonly listeners = new Set<() => void>();

  constructor(state: Partial<SettingsState> = {}) {
    this.state = { ...INITIAL_STATE, ...state };
  }

  getState = (): SettingsState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The client changes the state. */
  set(change: Partial<SettingsState>): void {
    this.state = { ...this.state, ...change };
    for (const listener of [...this.listeners]) listener();
  }

  setShortcutRecording(on: boolean): void {
    this.calls.push(`shortcutRecording:${on ? 'on' : 'off'}`);
  }
  setShortcut(commandId: number, key: ShortcutKey | null): void {
    this.calls.push(`setShortcut:${String(commandId)}:${JSON.stringify(key)}`);
  }
  resetShortcut(commandId: number): void {
    this.calls.push(`resetShortcut:${String(commandId)}`);
  }
  signOut(): void {
    this.calls.push('signOut');
  }
  close(): void {
    this.calls.push('close');
  }
  setNewTab(behaviour: NewTabBehaviour): void {
    this.calls.push(`setNewTab:${behaviour}`);
  }
  setNewTabsAtTop(atTop: boolean): void {
    this.calls.push(`setNewTabsAtTop:${atTop ? 'on' : 'off'}`);
  }
  setLayoutMode(mode: LayoutMode): void {
    this.calls.push(`setLayoutMode:${mode}`);
  }
  showProfile(id: string): void {
    this.shows.push(id);
  }
  hideProfile(id: string): void {
    this.hides.push(id);
  }
  setEngine(profileId: string, keyword: string): void {
    this.calls.push(`setEngine:${keyword}${suffix(profileId)}`);
  }
  openPage(profileId: string, page: DataPage): void {
    this.calls.push(`openPage:${page}${suffix(profileId)}`);
  }
  openSettings(): void {
    this.calls.push('openSettings');
  }
  checkDefaultBrowser(): void {
    this.defaultBrowserChecks += 1;
  }
  requestDefaultBrowser(): void {
    this.calls.push('requestDefaultBrowser');
  }
  chooseFolder(profileId: string): void {
    this.calls.push(`chooseFolder${suffix(profileId)}`);
  }
  setArchiveAfter(profileId: string, minutes: ArchiveInterval): void {
    this.calls.push(`setArchiveAfter:${String(minutes)}${suffix(profileId)}`);
  }
  setContentBlocking(profileId: string, category: ContentBlockingCategory, on: boolean): void {
    this.calls.push(`setContentBlocking:${category}:${on ? 'on' : 'off'}${suffix(profileId)}`);
  }
  setContentBlockingList(profileId: string, listId: string, checked: boolean): void {
    this.calls.push(
      `setContentBlockingList:${listId}:${checked ? 'on' : 'off'}${suffix(profileId)}`,
    );
  }
  downloadContentBlockingList(profileId: string, listId: string): void {
    this.calls.push(`downloadContentBlockingList:${listId}${suffix(profileId)}`);
  }
  openContentBlockingSource(profileId: string, listId: string): void {
    this.calls.push(`openContentBlockingSource:${listId}${suffix(profileId)}`);
  }
  addContentBlockingCustomList(
    profileId: string,
    request: string,
    name: string,
    source: CustomListSource,
  ): void {
    const from = 'url' in source ? `url|${source.url}` : `rules|${source.rules}`;
    this.calls.push(`addContentBlockingCustomList:${request}|${name}|${from}${suffix(profileId)}`);
  }
  removeContentBlockingCustomList(profileId: string, listId: string): void {
    this.calls.push(`removeContentBlockingCustomList:${listId}${suffix(profileId)}`);
  }
  createProfile(name: string): void {
    this.calls.push(`createProfile:${name}`);
  }
  renameProfile(id: string, name: string): void {
    this.calls.push(`renameProfile:${id}:${name}`);
  }
  deleteProfile(id: string): void {
    this.calls.push(`deleteProfile:${id}`);
  }
  setSpaceIcon(spaceId: string, icon: string): void {
    this.calls.push(`setSpaceIcon:${spaceId}:${icon}`);
  }
  setSpaceTheme(spaceId: string, theme: string): void {
    this.calls.push(`setSpaceTheme:${spaceId}:${theme}`);
  }
  renameSpace(id: string, name: string): void {
    this.calls.push(`renameSpace:${id}:${name}`);
  }
  deleteSpace(id: string): void {
    this.calls.push(`deleteSpace:${id}`);
  }
  createSpace(space: NewSpace): void {
    this.calls.push(
      `createSpace:${space.request}|${space.name}|${space.profileId}|${space.icon}|${space.theme}|${space.color}`,
    );
  }
  changeSpaceProfile(spaceId: string, profileId: string): void {
    this.calls.push(`changeSpaceProfile:${spaceId}:${profileId}`);
  }
  setPinScope(scope: PinScope, spaceId: string): void {
    this.calls.push(`setPinScope:${scope}:${spaceId}`);
  }
  setDeveloperMode(on: boolean): void {
    this.calls.push(`setDeveloperMode:${on ? 'on' : 'off'}`);
  }
  setGroupTabsOpenedFromLinks(on: boolean): void {
    this.calls.push(`setGroupTabsOpenedFromLinks:${on ? 'on' : 'off'}`);
  }

  setRestoreLastSession(on: boolean): void {
    this.calls.push(`setRestoreLastSession:${on ? 'on' : 'off'}`);
  }
  setDoubleClickToCloseTabs(on: boolean): void {
    this.calls.push(`setDoubleClickToCloseTabs:${on ? 'on' : 'off'}`);
  }
  setAlwaysShowUrlPath(on: boolean): void {
    this.calls.push(`setAlwaysShowUrlPath:${on ? 'on' : 'off'}`);
  }

  setOpenTabIndicators(on: boolean): void {
    this.calls.push(`setOpenTabIndicators:${on ? 'on' : 'off'}`);
  }
  setPeekView(on: boolean): void {
    this.calls.push(`setPeekView:${on ? 'on' : 'off'}`);
  }
  setAutoPeekView(on: boolean): void {
    this.calls.push(`setAutoPeekView:${on ? 'on' : 'off'}`);
  }
  setAutoPeekSameSite(on: boolean): void {
    this.calls.push(`setAutoPeekSameSite:${on ? 'on' : 'off'}`);
  }
  setPeekPanelSize(size: PeekPanelSize): void {
    this.calls.push(`setPeekPanelSize:${size}`);
  }
  setAppearance(choice: AppearanceChoice): void {
    this.calls.push(`setAppearance:${choice}`);
  }
  setUnloadedTabIndicators(on: boolean): void {
    this.calls.push(`setUnloadedTabIndicators:${on ? 'on' : 'off'}`);
  }
  setKeepPinnedTabsLoaded(on: boolean): void {
    this.calls.push(`setKeepPinnedTabsLoaded:${on ? 'on' : 'off'}`);
  }

  setAutoPictureInPicture(on: boolean): void {
    this.calls.push(`setAutoPictureInPicture:${on ? 'on' : 'off'}`);
  }
  setAgentAccess(on: boolean): void {
    this.calls.push(`setAgentAccess:${on ? 'on' : 'off'}`);
  }
  setUnstyledOperatingPage(on: boolean): void {
    this.calls.push(`setUnstyledOperatingPage:${on ? 'on' : 'off'}`);
  }
  setUserSpaceOperations(on: boolean): void {
    this.calls.push(`setUserSpaceOperations:${on ? 'on' : 'off'}`);
  }
  setAgentProfile(id: string, allowed: boolean): void {
    this.calls.push(`setAgentProfile:${id}:${allowed ? 'on' : 'off'}`);
  }
  installSkill(which: string): void {
    this.calls.push(`installSkill:${which}`);
  }
  /** The rows and removed ids of every Save, in order. */
  readonly urlRuleSaves: {
    readonly rows: readonly UrlRuleSaveRow[];
    readonly removed: readonly string[];
  }[] = [];
  saveUrlRules(rows: readonly UrlRuleSaveRow[], removed: readonly string[]): void {
    this.calls.push('saveUrlRules');
    this.urlRuleSaves.push({ rows, removed });
  }
  answerSkillQuestion(replace: boolean): void {
    this.calls.push(`answerSkillQuestion:${replace ? 'replace' : 'cancel'}`);
  }
  showSyncPane(): void {
    this.syncShows += 1;
  }
  hideSyncPane(): void {
    this.syncHides += 1;
  }
  syncNow(): void {
    this.calls.push('syncNow');
  }
  setUpSync(): void {
    this.calls.push('setUpSync');
  }
  signInForSync(): void {
    this.calls.push('signInForSync');
  }
  retrySyncKeyStore(): void {
    this.calls.push('retrySyncKeyStore');
  }
  removeThisDeviceFromSync(): void {
    this.calls.push('removeThisDeviceFromSync');
  }
  resetSync(): void {
    this.calls.push('resetSync');
  }
  setUpSyncAgain(): void {
    this.calls.push('setUpSyncAgain');
  }
  retrySyncCleanup(): void {
    this.calls.push('retrySyncCleanup');
  }
  approveSyncRequest(requestId: string, verificationCode: string): void {
    this.calls.push(`approveSyncRequest:${requestId}:${verificationCode}`);
  }
  denySyncRequest(requestId: string): void {
    this.calls.push(`denySyncRequest:${requestId}`);
  }
  beginSyncSetup(): void {
    this.calls.push('beginSyncSetup');
  }
  syncSetupCodeSaved(): void {
    this.calls.push('syncSetupCodeSaved');
  }
  showSyncSetupCodeAgain(): void {
    this.calls.push('showSyncSetupCodeAgain');
  }
  /** The codes of every "Submit", in order (the call itself is recorded without it). */
  readonly confirmedCodes: string[] = [];
  confirmSyncSetup(code: string): void {
    this.calls.push('confirmSyncSetup');
    this.confirmedCodes.push(code);
  }
  requestSyncSetupApproval(): void {
    this.calls.push('requestSyncSetupApproval');
  }
  chooseSyncSetupCode(): void {
    this.calls.push('chooseSyncSetupCode');
  }
  useSyncSetupCode(): void {
    this.calls.push('useSyncSetupCode');
  }
  /** The join codes typed, kept out of `calls` as `confirmedCodes`. */
  readonly joinedCodes: string[] = [];
  joinSyncSetup(code: string): void {
    this.calls.push('joinSyncSetup');
    this.joinedCodes.push(code);
  }
  retrySyncSetup(): void {
    this.calls.push('retrySyncSetup');
  }
  cancelSyncSetup(): void {
    this.calls.push('cancelSyncSetup');
  }
  finishSyncSetup(): void {
    this.calls.push('finishSyncSetup');
  }
  chooseSyncPairingProfile(profile: string, accountProfile: string | null): void {
    this.calls.push(`chooseSyncPairingProfile:${profile}:${accountProfile ?? '(new)'}`);
  }
  chooseSyncPairingAccountProfile(accountProfile: string, choice: SyncPairingAccountChoice): void {
    const target = typeof choice === 'string' ? choice : `adopt:${choice.adoptedBy}`;
    this.calls.push(`chooseSyncPairingAccountProfile:${accountProfile}:${target}`);
  }
  chooseSyncPairingSpace(space: string, accountSpace: string | null): void {
    this.calls.push(`chooseSyncPairingSpace:${space}:${accountSpace ?? '(new)'}`);
  }
  continueSyncPairing(): void {
    this.calls.push('continueSyncPairing');
  }
  backSyncPairing(): void {
    this.calls.push('backSyncPairing');
  }
  finishSyncPairing(): void {
    this.calls.push('finishSyncPairing');
  }
  chooseSyncSetupMerge(): void {
    this.calls.push('chooseSyncSetupMerge');
  }
  chooseSyncSetupAccountData(): void {
    this.calls.push('chooseSyncSetupAccountData');
  }
  backToSyncSetupMethod(): void {
    this.calls.push('backToSyncSetupMethod');
  }
  replaceSyncSetupData(): void {
    this.calls.push('replaceSyncSetupData');
  }
  retrySyncSetupReplace(): void {
    this.calls.push('retrySyncSetupReplace');
  }
  showSyncSetupStartOver(): void {
    this.calls.push('showSyncSetupStartOver');
  }
  leaveSyncSetupStartOver(): void {
    this.calls.push('leaveSyncSetupStartOver');
  }
  startSyncSetupStartOverAgain(): void {
    this.calls.push('startSyncSetupStartOverAgain');
  }
  continueSyncSetupStartOver(): void {
    this.calls.push('continueSyncSetupStartOver');
  }
  cancelSyncSetupStartOverSignIn(): void {
    this.calls.push('cancelSyncSetupStartOverSignIn');
  }
  cancelSyncSetupStartOverRequest(): void {
    this.calls.push('cancelSyncSetupStartOverRequest');
  }
  finishSyncSetupStartOver(): void {
    this.calls.push('finishSyncSetupStartOver');
  }
  approveSyncStartOver(joinRequestId: string, verificationCode: string): void {
    this.calls.push(`approveSyncStartOver:${joinRequestId}:${verificationCode}`);
  }
  declineSyncStartOver(joinRequestId: string): void {
    this.calls.push(`declineSyncStartOver:${joinRequestId}`);
  }
  dismissSyncStartOverAnswer(): void {
    this.calls.push('dismissSyncStartOverAnswer');
  }
  openSyncAccountPage(): void {
    this.calls.push('openSyncAccountPage');
  }
}
