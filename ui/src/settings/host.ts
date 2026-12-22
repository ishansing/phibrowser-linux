// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { LayoutMode } from '../bridge/protocol';

/**
 * What the settings page needs of the client. The
 * page is a view (phi-linux-ui): the client owns the state and the page
 * sends intent. Built against this interface and tested with
 * `FakeSettingsHost`; in the browser the bridge host implements it over
 * chrome://phi-shell/settings.html.
 */

/** Who uses Phi: Mac's Account pane differs for a guest (AccountSettingViewController.swift:331-347). */
export type AccountKind = 'signedIn' | 'guest';

/** "New tab behavior" (Mac GeneralSettingView.swift:22-36, NewTabBehaviour). */
export type NewTabBehaviour = 'ntp' | 'omnibox';
/** The Peek card's widths (Mac PeekPanelSize, PhiPreferences.swift:75-102). */
export type PeekPanelSize = 'large' | 'medium' | 'small';

/** "Layout mode" (Mac LayoutMode, PhiPreferences.swift:30-45). */
export type { LayoutMode };

/** "Color appearance" (Mac UserAppearanceChoice, ThemeManager.swift:20-35). */
export type AppearanceChoice = 'system' | 'light' | 'dark';

/** A search engine the framework offers (its keyword is its id). */
export interface SearchEngine {
  readonly keyword: string;
  readonly name: string;
}

/** The Chromium settings pages a profile's card links to (Mac ProfileDetailSettingsView.swift:253-265). */
export type DataPage = 'privacy' | 'notifications' | 'clearBrowserData';

/**
 * A profile the framework knows (the client's one list, with its own count of
 * Spaces; Mac ProfilesSettingsView.swift:170-190). The page never makes a name up.
 */
export interface ProfileSummary {
  readonly id: string;
  readonly name: string;
  readonly isDefault: boolean;
  /** How many Spaces are bound to it (0: "Not used"). */
  readonly spaceCount: number;
}

/**
 * A stored Space as the Spaces pane lists it (Mac
 * SpacesSettingsView.swift:133-139, :224-235): never an Incognito or agent
 * Space. `theme` and `deletable` are read by later slices.
 */
export interface SettingsSpace {
  readonly id: string;
  readonly name: string;
  /** The stored icon value ("phi:phi-icon-<n>", "emoji:..."), "" for none. */
  readonly icon: string;
  /** The id of its theme, "" when none is pinned. */
  readonly theme: string;
  readonly profileId: string;
  /** The strip's Delete rule: it is not the only stored Space. */
  readonly deletable: boolean;
  /** Its profile cannot change (the client's rule: the literal default Space, Mac SpacesSettingsView.swift:239-242). */
  readonly profileLocked: boolean;
}

/** The answer to a new Space the page asked for: made (`ok`) or refused. */
export interface SpaceCreateAnswer {
  /** The token the page sent with the ask. */
  readonly request: string;
  readonly ok: boolean;
}

/** Where a custom filter list comes from: an address, or rules as typed. */
export type CustomListSource = { readonly url: string } | { readonly rules: string };

/** The answer to a custom filter list the page asked to add. */
export interface ContentBlockingAddAnswer {
  /** The token the page sent with the ask. */
  readonly request: string;
  readonly ok: boolean;
  /** Why it was not added, in English, to show as it is; "" when `ok`. */
  readonly error: string;
}

/** What the new Space dialog asks for (the client checks all of it again). */
export interface NewSpace {
  /** A token of this ask alone: the answer carries it back. */
  readonly request: string;
  /** As typed; the client trims it and names an empty one. */
  readonly name: string;
  readonly profileId: string;
  /** The stored icon value. */
  readonly icon: string;
  /** A built-in theme's id, and the colour the strip's form sends with it. */
  readonly theme: string;
  readonly color: string;
}

/** Why a deletion the user confirmed did not happen (Mac SyncedDeletionConfirmation.swift:110-132). */
export type DeleteFailure = 'inUse' | 'unknown';

/**
 * "Pinned tab scope" (Mac PinnedTabScope, LocalStore+PinnedTabScope.swift:9-22):
 * who shares a set of pinned tabs, from the narrowest.
 */
export type PinScope = 'space' | 'profile' | 'app';
/** Every pinned tab scope, narrowest first (Mac PinnedTabScope.allCases). */
export const PIN_SCOPES: readonly PinScope[] = ['space', 'profile', 'app'];
/** What came of a change of the pinned tab scope. */
export type PinScopeResult = 'changed' | 'unchanged' | 'unavailable' | 'failed' | 'blocked';

/**
 * "Archive tabs after" in minutes (Mac TabArchivePreference.Interval,
 * TabArchiveRecord.swift:91-103, without the developer-only values): 0
 * is Off.
 */
export type ArchiveInterval = 0 | 720 | 1440 | 4320 | 10080 | 43200;
/** Every choice, in Mac's order (Interval.allCases). */
export const ARCHIVE_INTERVALS: readonly ArchiveInterval[] = [0, 720, 1440, 4320, 10080, 43200];

/** A switch of content blocking (Mac ContentBlockingCategory). */
export type ContentBlockingCategory = 'ads' | 'cookie_banners' | 'trackers';

/**
 * What the profile's rule set does: in use, being built, not built
 * (`statusDetail` says why), no switch on, or a switch on with none of its
 * lists on disk.
 */
export type ContentBlockingStatus = 'active' | 'building' | 'degraded' | 'disabled' | 'no_lists';
export const CONTENT_BLOCKING_STATUSES: readonly ContentBlockingStatus[] = [
  'active',
  'building',
  'degraded',
  'disabled',
  'no_lists',
];

/** A filter list, as the framework has it. */
export interface ContentBlockingList {
  readonly id: string;
  /** `ads`, `trackers`, `cookies`, `regional`, `phi` or `custom`. */
  readonly category: string;
  /** The user's name of a custom list; "" for a catalog list, which the page names by its id. */
  readonly name: string;
  readonly custom: boolean;
  /** Its own tick, whatever the three switches say. */
  readonly checked: boolean;
  /** Its text is on disk. */
  readonly available: boolean;
  /** From the request on; false again when the download ended, failed or was not started. */
  readonly downloading: boolean;
  /** Why the last download failed; "" for no failure. */
  readonly lastError: string;
  /** A custom list's address; "" for a catalog list and for pasted rules. */
  readonly sourceUrl: string;
  /** A catalog list's home page; "" for none. */
  readonly homepage: string;
  /** The catalog's licence text; "" for none. */
  readonly license: string;
  /** Bytes received so far; 0 when not downloading. */
  readonly downloadedBytes: number;
  /** The announced size; -1 when the server gave none. */
  readonly totalBytes: number;
  /** When it was last fetched or confirmed (pasted rules: added), ms since 1970; 0 for never. */
  readonly fetchedAt: number;
}

/** A profile's content blocking (Mac ContentBlockingState, ContentBlockingSettings.swift). */
export interface ContentBlockingState {
  readonly blockAds: boolean;
  readonly blockCookieBanners: boolean;
  readonly blockTrackers: boolean;
  readonly status: ContentBlockingStatus;
  readonly statusDetail: string;
  /** In the framework's order. */
  readonly lists: readonly ContentBlockingList[];
}

/** A key as the Shortcuts pane shows it. */
export interface ShortcutKeycap {
  /** The Windows virtual key code. */
  readonly vk: number;
  readonly ctrl: boolean;
  readonly shift: boolean;
  readonly alt: boolean;
  /** The key's name as the Linux menus write it ("R", "F5", "Left", ","). */
  readonly key: string;
}

/** A recorded key as the client stores it. */
export type ShortcutKey = Omit<ShortcutKeycap, 'key'>;

/** A command's row of the Shortcuts pane. */
export interface ShortcutRow {
  /** Mac's command id (Chromium's number for a Chromium command, 90000 and up for Phi's own). */
  readonly commandId: number;
  /** The main key; null for none. */
  readonly key: ShortcutKeycap | null;
  /** The other keys that run the command, never the main key. */
  readonly aliases: readonly ShortcutKeycap[];
  /** The user changed the command's key or disabled it. */
  readonly overridden: boolean;
  /** On a "Go to Space" row, the Space's name; "" on any other. */
  readonly spaceName: string;
}

/** A group of the Shortcuts pane: Mac's group in lower case ("app", "file", ...). */
export interface ShortcutGroup {
  readonly id: string;
  readonly rows: readonly ShortcutRow[];
}

/**
 * What the page knows of one profile's settings (its card's two rows, Mac
 * ProfileDetailSettingsView.swift:52-74).
 */
export interface ProfileSettings {
  /** Null until the client has said (a spinner); empty when it has none ("Unavailable"). */
  readonly engines: readonly SearchEngine[] | null;
  /** The default engine's keyword. */
  readonly engine: string;
  /** The profile's download folder, an absolute path; "" when it has none (Mac downloadPath). */
  readonly downloadDir: string;
  /** The profile is not loaded yet: spinners, nothing to change (Mac isLoadingDetail). */
  readonly loading: boolean;
  /** "Archive tabs after"; null while the client has none to give (the row disabled). */
  readonly archiveAfter: ArchiveInterval | null;
  /** The archive setting could not be loaded or the last choice was not saved. */
  readonly archiveError: boolean;
  /** Null until the client has read it (the switches disabled). */
  readonly contentBlocking: ContentBlockingState | null;
}

/**
 * A profile in "Profiles agents can use" (Mac DeveloperSettingsView.swift:521-535,
 * Windows phi_settings_window.cc:4056-4075): the client's own list, with
 * whether agents may use it.
 */
export interface AgentProfile {
  readonly id: string;
  readonly name: string;
  readonly allowed: boolean;
}

/**
 * An agent the phi-browser skill can be linked into (Mac
 * DeveloperSettingsView.swift:633-680), as the client lists it.
 */
export interface SkillTarget {
  readonly id: string;
  readonly name: string;
  /** Its skills folder as shown: "~/.claude/skills". */
  readonly folder: string;
  /** Its folder links to this package's skill (Mac isLinked, :785-793). */
  readonly installed: boolean;
  /** Its brand image (Mac's iconAsset, :634-678). Absent: the terminal glyph. */
  readonly image?: string;
}

/** What came of the install that has just ended (Mac :746-768, :833-848). */
export type SkillNotice =
  | { readonly kind: 'installed'; readonly names: readonly string[] }
  | { readonly kind: 'failed'; readonly lines: readonly string[] };

/**
 * A URL rule's match kind (Mac MatchType, SpaceURLRulesEditor.swift:504-531):
 * Linux offers the first four; an App rule (links opened from another app)
 * is only shown, greyed.
 */
export type UrlRuleKind = 'domain_suffix' | 'domain' | 'domain_contains' | 'url' | 'app';
/** Every kind, in Mac's order. */
export const URL_RULE_KINDS: readonly UrlRuleKind[] = [
  'domain_suffix',
  'domain',
  'domain_contains',
  'url',
  'app',
];
/**
 * A stored URL rule as the editor shows it: the client decodes
 * the stored host and path into Mac's kind and text (MatchType.decode,
 * :632-647).
 */
export interface UrlRule {
  readonly id: string;
  readonly kind: UrlRuleKind;
  readonly value: string;
  /** A stored Space's id, "space.incognito", or a target Linux does not offer. */
  readonly spaceId: string;
  /** "Ask every time": a hit asks for a Space; `spaceId` stays the target. */
  readonly ask: boolean;
  /** An App rule or a Kiosk target: shown greyed, never changed here. */
  readonly locked: boolean;
}
/** The controls of a row the user touched since the editor opened (Mac RowDirty, :62-72). */
export type UrlRuleTouch = 'value' | 'kind' | 'ask' | 'target';
/** One row of the editor's Save. `id` "" for a row added in the editor. */
export interface UrlRuleSaveRow {
  readonly id: string;
  readonly kind: UrlRuleKind;
  readonly value: string;
  readonly spaceId: string;
  readonly ask: boolean;
  readonly touched: readonly UrlRuleTouch[];
}
/**
 * The Account pane's default-browser card (Mac
 * DefaultBrowserViewModel, AccountSettingViewController.swift:370-429):
 * 'unknown' until the client has read it (Mac's loading state: no text, no
 * button); 'cannotSet' without the launcher's desktop file name, shown as
 * not the default with the button disabled (Choice).
 */
export type DefaultBrowserStatus = 'unknown' | 'default' | 'notDefault' | 'cannotSet';

// The Sync pane (Mac's data-core branch
// DataCoreSyncPaneView.swift). The client sends states and flags, never
// words (protocol/README.md "Settings window").
/** The core's sync state (Mac DataCoreSyncState, DataCoreSyncStatus.swift:15-25). */
export type SyncState =
  | 'notStarted'
  | 'unlocking'
  | 'resolving'
  | 'ready'
  | 'waiting'
  | 'needsJoin'
  | 'notSignedIn'
  | 'deviceKeyMissing'
  | 'stopped';
/** A report's problem (Mac DataCoreSyncReport.swift:47-81); 'none' when there is none. */
export type SyncProblem =
  | 'none'
  | 'offline'
  | 'serviceError'
  | 'notSignedIn'
  | 'deviceRemoved'
  | 'deviceKeyMissing'
  | 'resetRequired'
  | 'localStateMissing'
  | 'unnamedFailure';
/** A report's status line without a problem (Mac DataCoreSyncReport.swift:35-41). */
export type SyncReportStatus = 'none' | 'syncing' | 'upToDate';
/** The core's last report (Mac Phi_Host_V1_SyncReport as DataCoreSyncReportLines reads it). */
export interface SyncReport {
  readonly problem: SyncProblem;
  readonly status: SyncReportStatus;
  /** Rounds that failed in a row (the unnamed failure's count). */
  readonly failedRounds: number;
  /** The host's wall time of the last success in this launch, in ms; null before the first. */
  readonly lastSuccessMs: number | null;
}
/** The setup row (Mac DataCoreSyncPaneView.swift:450-463): left out, disabled or enabled. */
export type SyncSetUp = 'hidden' | 'disabled' | 'enabled';
/** Whether a keyring can hold the device key: 'checking' until the client knows. */
export type SyncKeyring = 'checking' | 'usable' | 'unusable';
/** The device list's read (Mac DataCoreSyncPaneView.swift:561-575). */
export type SyncDeviceListing = 'loading' | 'listed' | 'notSignedIn' | 'unavailable';
/** A device's status as the service says it (Mac :717-723). */
export type SyncDeviceStatus = 'active' | 'revoked' | 'other';
/** One device of the account, as the service lists it (Mac :616-635). */
export interface SyncDevice {
  readonly name: string;
  readonly platform: string;
  readonly status: SyncDeviceStatus;
  readonly createdMs: number;
  /** When it was removed; null when it was not. */
  readonly revokedMs: number | null;
  readonly thisDevice: boolean;
}
/**
 * A page of the setup of sync on this device (Mac
 * DataCoreSetupView.swift). 'other' is a page word this page does not
 * draw (a newer client's word):
 * the progress page with Cancel.
 */
export type SyncSetupPage =
  | 'checking'
  | 'introduction'
  | 'recoveryCode'
  | 'confirmCode'
  | 'joinMethod'
  | 'joinCode'
  | 'waitingForApproval'
  | 'approvalDenied'
  | 'approvalExpired'
  | 'working'
  | 'done'
  | 'cancelled'
  | 'problem'
  | 'pairing'
  | 'method'
  | 'confirmReplace'
  | 'replacing'
  | 'replaceRetry'
  | 'replaceRefused'
  | 'startOverExplanation'
  | 'startOverSigningIn'
  | 'startOverWaiting'
  | 'startOverReady'
  | 'startOverEnded'
  | 'other';
/** Why the setup stopped (Mac DataCoreSetupProblem, DataCoreSetupView.swift:510-552). */
export type SyncSetupProblem =
  | 'notSignedIn'
  | 'unavailable'
  | 'deviceKeyMissing'
  | 'deviceKeyChanged'
  | 'busy'
  | 'tooManyPending'
  | 'notJoinable'
  | 'profilesUnavailable'
  | 'profileUnresolved'
  | 'startOverNotSent'
  | 'staleSignIn'
  | 'startOverNotFinished'
  | 'startOverNotCancelled'
  | 'failed';
/**
 * Why the fresh sign-in before starting over did not go through (Mac
 * DataCoreStartOverNote, DataCoreSetupView.swift:
 * 1158-1168); 'signInFailed' also for a word this page does not know.
 */
export type SyncStartOverNote = 'signInFailed' | 'wrongAccount';
/** Why a request to start over ended (Mac DataCoreStartOverEnd, VIEW:1230-1283). */
export type SyncStartOverEnd = 'devicesActive' | 'blocked' | 'requestExists' | 'denied' | 'expired';
/** The open setup (protocol/README.md "Settings window"). */
export interface SyncSetupState {
  readonly page: SyncSetupPage;
  /** The code typed last opened nothing (Mac confirmCode(wrongCode:), joinCode(wrongCode:)). */
  readonly wrongCode: boolean;
  /**
   * Only on the waitingForApproval, startOverWaiting and startOverReady pages,
   * else '': the code to compare (no secret).
   */
  readonly verificationCode: string;
  /** Only on the waitingForApproval page: when the request stops waiting; null when not known. */
  readonly expiresMs: number | null;
  /** Back can show the code again (Mac confirmCode(canShowAgain:)). */
  readonly canShowAgain: boolean;
  /** Only on the problem page; 'failed' for a word this page does not know. */
  readonly problem: SyncSetupProblem | null;
  /** On the cancelled page: the service keeps this device in its list. */
  readonly deviceStays: boolean;
  /** Only on the recoveryCode page, else ''. A secret: kept in no storage or attribute. */
  readonly recoveryCode: string;
  /** Only on the pairing page; null there while the rows cannot be read. */
  readonly pairing: SyncPairingState | null;
  /**
   * Only on the method and confirmReplace pages; null there
   * while the offer cannot be read whole (the page then shows progress).
   */
  readonly offer: SyncReplaceOffer | null;
  /** Only on the confirmReplace page: the core's plan changed since it was shown. */
  readonly planChanged: boolean;
  /** Only on the replaceRefused page; 'unknown' for a word this page does not know. */
  readonly refusal: SyncReplaceRefusal | null;
  /** Only on the joinMethod page: the third choice, starting over (VIEW:166-169). */
  readonly offersStartOver: boolean;
  /** Only on the startOverExplanation page: the note in the error colour; null for none. */
  readonly startOverNote: SyncStartOverNote | null;
  /**
   * In ms since 1970: on the startOverWaiting page from when this device may
   * finish; on the startOverEnded page requestExists the other request's
   * date. Null elsewhere and when not sent.
   */
  readonly executeAfterMs: number | null;
  /** Only on the startOverEnded page; null when its word cannot be read (progress then). */
  readonly startOverEnd: SyncStartOverEnd | null;
  /** Only on the startOverEnded page devicesActive / blocked: the last use; null when not sent. */
  readonly lastActiveMs: number | null;
}
/**
 * How the last cleanup of this account ended (Mac
 * DataCoreSyncCleanup.swift:316-371): an answer of the core, or
 * 'blocked' / 'unavailable' when there was none. 'saveFailed' also stands for
 * a word this page does not know.
 */
export type SyncCleanupMessage =
  | 'deviceRemoved'
  | 'accountSyncDataDeleted'
  | 'reconfigured'
  | 'lastActiveDevice'
  | 'notLastDevice'
  | 'deviceNotFound'
  | 'operationConflict'
  | 'notRegistered'
  | 'notSignedIn'
  | 'pending'
  | 'otherPending'
  | 'busy'
  | 'saveFailed'
  | 'blocked'
  | 'unavailable';
/** Remove this device, reset, set up again (protocol/README.md "Settings window"). */
export interface SyncCleanupState {
  /** "Remove This Device..." and "Reset..." are offered (Mac DataCoreSyncStatus.swift:123-133). */
  readonly removeAndReset: boolean;
  /** "Set Up Again..." is offered (Mac DataCoreSyncStatus.swift:135). */
  readonly setUpAgain: boolean;
  /** The record holds an unfinished cleanup: only "Try again" (Mac PANE:578-581). */
  readonly pending: boolean;
  /** A cleanup runs: the buttons are disabled, the spinner shows (Mac PANE:599-601). */
  readonly running: boolean;
  /** The note above the buttons; null for none (Mac PANE:576). */
  readonly message: SyncCleanupMessage | null;
}
/**
 * A request of another device that waits for this device's approval (Mac
 * DataCoreSyncPaneView.swift:637-679).
 */
export interface SyncJoinRequest {
  readonly requestId: string;
  readonly name: string;
  /** As the asking device sent it, such as 'macos' (shown raw, Mac :647-649). */
  readonly platform: string;
  /** The code to compare, sent back with Approve (Mac :193-198). */
  readonly verificationCode: string;
  readonly expiresMs: number;
  /** A decision on it runs: its buttons are disabled (Mac :672-674). */
  readonly busy: boolean;
}
/**
 * The note of the last decision (Mac DataCoreJoinRequestText, :508-539);
 * 'failed' also for a word this page does not know (Mac's UNRECOGNIZED).
 */
export type SyncRequestNote =
  'expired' | 'changed' | 'notReady' | 'notEnrolled' | 'notSignedIn' | 'failed';
/**
 * Another device's request to start sync over (Mac
 * DataCoreSyncPaneView.swift:680-707).
 */
export interface SyncStartOverRequest {
  /** The request's join row: what Approve and Decline name. */
  readonly joinRequestId: string;
  readonly name: string;
  /** As the asking device sent it, shown raw (PANE:819). */
  readonly platform: string;
  /** The code to compare; '' when the core has none (no Approve then, PANE:695). */
  readonly verificationCode: string;
  readonly createdMs: number;
  /** From then on the asking device may delete the account's sync data. */
  readonly executeAfterMs: number;
  /** Approve is offered (PANE:690-692). */
  readonly approvable: boolean;
}
/**
 * How this device's answer to a request to start over went (Mac
 * DataCoreStartOverAnswer, PANE:870-874); 'failed' also for a word this page
 * does not know.
 */
export type SyncStartOverAnswer = 'approved' | 'declined' | 'failed';
/** Everything the Sync pane shows. */
export interface SyncPaneState {
  readonly state: SyncState;
  /** Null while the core has sent none or the state is notStarted (Mac reportLines, :315-320). */
  readonly report: SyncReport | null;
  /** "Sync Now" is offered (only in ready, Mac :427-432). */
  readonly syncNow: boolean;
  readonly setUp: SyncSetUp;
  readonly keyring: SyncKeyring;
  /** The keyring holding the device key is locked. */
  readonly keyStoreLocked: boolean;
  readonly devices: SyncDeviceListing;
  /** Empty unless `devices` is 'listed'; the service's order. */
  readonly deviceList: readonly SyncDevice[];
  /** The requests that wait for this device's approval, the service's order. */
  readonly requests: readonly SyncJoinRequest[];
  /** The note of the last decision on a request; null for none. */
  readonly requestNote: SyncRequestNote | null;
  /** The open setup of sync on this device; null while none is open. */
  readonly setup: SyncSetupState | null;
  /** The cleanup row; null without a pane source. */
  readonly cleanup: SyncCleanupState | null;
  /** Another device's request to start over: the banner; null for none. */
  readonly startOver: SyncStartOverRequest | null;
  /** An answer to it runs: its buttons are disabled, a spinner shows (PANE:698-700). */
  readonly startOverAnswering: boolean;
  /** The answer's message until it is dismissed; null for none (PANE:787-805). */
  readonly startOverAnswer: SyncStartOverAnswer | null;
  /** Only with 'failed': the note (the requests' words); null for none (the requestFailed text). */
  readonly startOverAnswerNote: SyncRequestNote | null;
}

// The pairing pages of the setup (Mac
// DataCorePairingPages; VIEW = Mac's DataCoreSetupView.swift on the
// data-core branch, :555-834; the wire format in protocol/README.md
// "Settings window").
/** The pairing's step (Mac DataCorePairingStep). */
export type SyncPairingStep = 'profiles' | 'spaces' | 'review';
/** The orange note over the rows (Mac DataCorePairingNote, VIEW:816-833). */
export type SyncPairingNote = 'incomplete' | 'refused' | 'reviewedAgain' | 'profileNotCreated';
/** A Space field an account Space overwrites (Mac VIEW:788-803). */
export type SyncPairingField = 'name' | 'icon' | 'color' | 'theme' | 'opacityLight' | 'opacityDark';
/** A field's value (Mac VIEW:805-814); 'default' also for a kind this page does not know. */
export type SyncPairingValue =
  | { readonly kind: 'text' | 'icon'; readonly text: string }
  | { readonly kind: 'percent'; readonly percent: number }
  | { readonly kind: 'default' };
export interface SyncPairingChange {
  readonly field: SyncPairingField;
  readonly local: SyncPairingValue;
  readonly account: SyncPairingValue;
}
/** What a chosen Space of the account overwrites on a Space of this device. */
export interface SyncPairingOverwrite {
  readonly space: string;
  readonly name: string;
  readonly changes: readonly SyncPairingChange[];
}
/** A Profile of this device (Mac VIEW:639-655). */
export interface SyncPairingProfile {
  readonly id: string;
  readonly name: string;
  /** Its menu is disabled. */
  readonly fixed: boolean;
  /**
   * The account Profile it stands for; null with none or a new Profile: both
   * show "Register as new" (Mac VIEW:645).
   */
  readonly selection: string | null;
  /** The account Profiles it may stand for. */
  readonly options: readonly string[];
}
/** A Profile of the account; `name` null when this device cannot read it. */
export interface SyncPairingAccountProfile {
  readonly id: string;
  readonly name: string | null;
}
/** What an account row chose: not on this device, a new Profile here, or an adopter. */
export type SyncPairingAccountChoice = 'none' | 'create' | { readonly adoptedBy: string };
/** An account Profile no Profile of this device stands for by its own row (Mac VIEW:657-683). */
export interface SyncPairingAccountRow {
  readonly accountProfile: string;
  readonly choice: SyncPairingAccountChoice;
  readonly creatable: boolean;
  /** The Profiles of this device that may adopt it. */
  readonly adopters: readonly string[];
}
/** A Space of this device (Mac VIEW:730-753). */
export interface SyncPairingSpace {
  readonly id: string;
  readonly name: string;
  /** The account Space it takes; null with none ("Choose...") or a new Space (`addAsNew`). */
  readonly accountSpace: string | null;
  readonly addAsNew: boolean;
  readonly options: readonly string[];
}
export interface SyncPairingAccountSpace {
  readonly id: string;
  readonly name: string;
}
/** The rows the client sends with the pairing page. */
export interface SyncPairingRows {
  /** The account's entities this device could not read (Mac VIEW:569). */
  readonly skipped: number;
  readonly profiles: readonly SyncPairingProfile[];
  readonly accountProfiles: readonly SyncPairingAccountProfile[];
  readonly accountRows: readonly SyncPairingAccountRow[];
  readonly spaces: readonly SyncPairingSpace[];
  readonly accountSpaces: readonly SyncPairingAccountSpace[];
  readonly overwrites: readonly SyncPairingOverwrite[];
  readonly unassignedAccountSpaces: number;
  /** The choices are a plan: Finish may be pressed (Mac VIEW:590). */
  readonly complete: boolean;
}
/** The pairing page: its step, note and rows (Mac .pairing(step, note) with a draft). */
export interface SyncPairingState {
  readonly step: SyncPairingStep;
  readonly note: SyncPairingNote | null;
  /** The core is evaluating the latest choice. */
  readonly evaluating: boolean;
  readonly rows: SyncPairingRows;
}

// The replace pages of the setup (Mac
// DataCoreReplaceMethodPage and DataCoreReplaceConfirmPage, VIEW:836-1104;
// the wire format in protocol/README.md "Settings window").
/** What one side holds of the kinds the replace counts (Mac ReplacePlan.device). */
export interface SyncReplaceCounts {
  readonly profiles: number;
  readonly spaces: number;
  readonly bookmarks: number;
  readonly pins: number;
  readonly rules: number;
}
/** The account's items (Mac ReplaceItemCounts). */
export interface SyncReplaceItems {
  readonly bookmarks: number;
  readonly pins: number;
  readonly rules: number;
}
/** The offer of "Use your account's data" (Mac DataCoreReplaceOffer). */
export interface SyncReplaceOffer {
  /** The replace can start: Replace is enabled (Mac VIEW:1023). */
  readonly replaceable: boolean;
  /** The account's default profile cannot be read here (Mac VIEW:1007-1012). */
  readonly defaultUnavailable: boolean;
  readonly device: SyncReplaceCounts;
  readonly account: {
    readonly profiles: number;
    readonly spaces: number;
    /** Null when the core does not know them: the kinds are named (Mac VIEW:842). */
    readonly items: SyncReplaceItems | null;
  };
  /** The names of this device's Profiles the replace removes. */
  readonly removedProfiles: readonly string[];
}
/** Why the replace was not started (Mac DataCoreReplaceRefusal, VIEW:465-508). */
export type SyncReplaceRefusal =
  | 'notCurrent'
  | 'importing'
  | 'agentRunning'
  | 'defaultSpace'
  | 'windowsStayed'
  | 'unknown'
  | 'history'
  | 'pendingWork'
  | 'importedData'
  | 'profileNotDeletable';

/** What came of a Save. */
export type UrlRulesResult = 'saved' | 'failed';
export interface SettingsState {
  readonly account: AccountKind;
  /**
   * This build can sign in. An open-source build cannot (Mac
   * PhiBuildCapabilities.supportsAuthentication, ApplicationState.swift:8-16):
   * its Account pane holds only the default-browser card.
   */
  readonly signInSupported: boolean;
  readonly newTab: NewTabBehaviour;
  /**
   * The profile whose settings `engines`, `engine` and `downloadDir` are:
   * the one the page said it shows, else that of the Phi window used last.
   */
  readonly settingsProfile: string;
  /** That profile is not loaded yet: there is nothing of it to show. */
  readonly settingsLoading: boolean;
  /** Null until the client has sent its state (a spinner); empty when it has none ("Unavailable"). */
  readonly engines: readonly SearchEngine[] | null;
  /** The default engine's keyword. */
  readonly engine: string;
  /** That profile's download folder, an absolute path; "" when it has none (Mac downloadPath). */
  readonly downloadDir: string;
  /** That profile's "Archive tabs after"; null while the client has none. */
  readonly archiveAfter: ArchiveInterval | null;
  /** Its store cannot be used, or the last choice of that profile was not saved. */
  readonly archiveError: boolean;
  /** That profile's content blocking; null until the client has read it. */
  readonly contentBlocking: ContentBlockingState | null;
  /**
   * The client's answer to the last custom filter list the page asked to add,
   * under the token the page sent with it; it stays in every state after it
   * until the next answer replaces it. Null before the first. The list itself
   * is in `contentBlocking`, maybe only a state later.
   */
  readonly contentBlockingAdd: ContentBlockingAddAnswer | null;
  /** The Shortcuts pane's groups, in Mac's order; empty until the client has said. */
  readonly shortcuts: readonly ShortcutGroup[];
  /**
   * Set in the one state that follows a key the window took before the page
   * saw it, while the page records a shortcut; null in every other state.
   */
  readonly shortcutKey: ShortcutKey | null;
  /** True in the one state that follows a shortcut change that was not saved. */
  readonly shortcutSaveFailed: boolean;
  /** Every profile, in the framework's order. */
  readonly profiles: readonly ProfileSummary[];
  /** Every stored Space, in the Space strip's order. */
  readonly spaces: readonly SettingsSpace[];
  /** The id of the Space holding the default role ("" for none): the pane's first selection. */
  readonly defaultSpace: string;
  /** The store's pinned tab scope (Profile, the default, from an older client). */
  readonly pinScope: PinScope;
  /**
   * Set in the one state that follows a change of the pinned tab scope the
   * page asked for: what came of it; null in every other state.
   */
  readonly pinScopeResult: PinScopeResult | null;
  /**
   * The client's answer to the last new Space the page asked for, under
   * the token the page sent with it; it stays in every state after it until
   * the next ask replaces it. Null before the first.
   */
  readonly spaceCreate: SpaceCreateAnswer | null;
  /**
   * The id of the profile the client has just made for the user: only the one
   * state that follows the framework's answer names it, and the Profiles pane
   * selects it; "" in every other state.
   */
  readonly createdProfile: string;
  /**
   * True in the one state that follows a rename the framework did not take
   * (the row still has its old name); the page tells the user once.
   */
  readonly renameFailed: boolean;
  /**
   * Set in the one state that follows a deletion that did not happen: a Space
   * uses the profile now ('inUse'), or the framework did not take it
   * ('unknown'); null in every other state. The page tells the user once.
   */
  readonly deleteFailed: DeleteFailure | null;
  /** "Developer mode" (Windows phi_settings_window.cc:1939-1947): the Developer pane exists only while it is on. */
  readonly developerMode: boolean;
  /** "Double-click to close tabs" (Mac PhiPreferences doubleClickToCloseTabs, default off). */
  readonly doubleClickToCloseTabs: boolean;
  /** "Group tabs opened from links" (Mac PhiPreferences groupTabsOpenedFromLinks, default off). */
  readonly groupTabsOpenedFromLinks: boolean;
  /** "Restore last session" (Mac SessionRestorePreference.isEnabled, default on). */
  readonly restoreLastSession: boolean;
  /** "Open new tabs" is "At the top" (Mac PhiPreferences newTabsAtTop, default false). */
  readonly newTabsAtTop: boolean;
  /** "Layout mode" (Mac PhiPreferences layoutMode). */
  readonly layoutMode: LayoutMode;
  /** "Always show full URL" (Mac PhiPreferences alwaysShowURLPath, default off). */
  readonly alwaysShowUrlPath: boolean;
  /** "Show open tab indicators" (Mac PhiPreferences showOpenTabIndicators, default off). */
  readonly openTabIndicators: boolean;
  /** "Show unloaded tab indicators" (Mac PhiPreferences showUnloadedTabIndicators, default on). */
  readonly unloadedTabIndicators: boolean;
  /** "Keep pinned tabs loaded" (Mac PhiPreferences keepPinnedTabsLoaded, default on). */
  readonly keepPinnedTabsLoaded: boolean;
  /** "Auto picture-in-picture" (Mac's mode without its parked one, default on). */
  readonly autoPictureInPicture: boolean;
  /** "Enable Peek View" (Mac PhiPreferences peekViewEnabled, default on). */
  readonly peekView: boolean;
  /**
   * "Automatically peek from pinned tabs and bookmarks" (Mac PhiPreferences
   * autoPeekViewEnabled, default on).
   */
  readonly autoPeekView: boolean;
  /**
   * "Also peek links to the same site" (Mac PhiPreferences
   * autoPeekSameSiteLinksEnabled, default off).
   */
  readonly autoPeekSameSite: boolean;
  /** "Peek panel size" (Mac PhiPreferences peekPanelSize, default Large). */
  readonly peekPanelSize: PeekPanelSize;
  /** "Color appearance" (Mac PhiUserAppearanceChoice, default System). */
  readonly appearance: AppearanceChoice;
  /** "Allow agents to control Phi" (Windows :4026-4029). */
  readonly agentAccess: boolean;
  /**
   * "Show operated pages exactly as rendered" (Mac PhiPreferences
   * PhiAgentUnstyledOperatingPage, default off).
   */
  readonly unstyledOperatingPage: boolean;
  /**
   * "Allow agents to operate your Spaces" (Mac PhiPreferences
   * PhiAgentUserSpaceOperationsEnabled; off by default here, where Mac's
   * default is on).
   */
  readonly userSpaceOperations: boolean;
  /** The default-browser card. */
  readonly defaultBrowser: DefaultBrowserStatus;
  /** "Profiles agents can use", in the framework's order; empty when there is no profile. */
  readonly agentProfiles: readonly AgentProfile[];
  /** The "Add skill to\u2026" menu's agents, in Mac's order. */
  readonly skillTargets: readonly SkillTarget[];
  /** The path the client asks about ("Replace the existing skill?"); "" while it asks nothing. */
  readonly skillQuestion: string;
  /** Set in the one state that follows an install that has ended; the page shows it until OK. */
  readonly skillNotice: SkillNotice | null;
  /** The store's URL rules in the editor's order. */
  readonly urlRules: readonly UrlRule[];
  /** Only in the state after the Spaces menu's "URL Rules...": show the editor. */
  readonly urlRulesOpen: boolean;
  /** Only in the state after a Save: what came of it. */
  readonly urlRulesResult: UrlRulesResult | null;
  /** The Sync pane; null while this process offers no sync: no Sync pane. */
  readonly sync: SyncPaneState | null;
}

export interface SettingsHost {
  /** Both are handed to React detached from the host, so they must not need `this`. */
  readonly getState: () => SettingsState;
  /** Calls `listener` after every change; returns the unsubscribe. */
  readonly subscribe: (listener: () => void) => () => void;
  /** The user confirmed "Sign out" in the page's own dialog. */
  signOut(): void;
  /** Escape outside a dialog: the window closes. */
  close(): void;
  /** A new-tab card was chosen: applied at once. */
  setNewTab(behaviour: NewTabBehaviour): void;
  /** An "Open new tabs" card was chosen (true: "At the top"): applied at once. */
  setNewTabsAtTop(atTop: boolean): void;
  /** A profile's card is on screen: the client sends that profile's settings. */
  showProfile(id: string): void;
  /** That card was taken down (another row, another pane). */
  hideProfile(id: string): void;
  /** An engine was chosen in the pop-up of `profileId`'s card. */
  setEngine(profileId: string, keyword: string): void;
  /** A data link of `profileId`'s card: the client opens Chromium's page in a tab of that profile. */
  openPage(profileId: string, page: DataPage): void;
  /** "Additional browser settings": the client opens chrome://settings in a tab of the window used last. */
  openSettings(): void;
  /**
   * The default-browser card is shown again (the Account pane shown, the
   * window active again): the client reads the state again and sends it.
   */
  checkDefaultBrowser(): void;
  /** "Set as default": the client sets it, reads it again and sends the state. */
  requestDefaultBrowser(): void;
  /** `profileId`'s Download Location was pressed: the client opens the system's folder dialog. */
  chooseFolder(profileId: string): void;
  /** A choice in `profileId`'s "Archive tabs after" (the client stores it and sends the state). */
  setArchiveAfter(profileId: string, minutes: ArchiveInterval): void;
  /** A switch of `profileId`'s content blocking; the state that follows says whether it took. */
  setContentBlocking(profileId: string, category: ContentBlockingCategory, on: boolean): void;
  /** The tick of one of `profileId`'s filter lists. */
  setContentBlockingList(profileId: string, listId: string, checked: boolean): void;
  /**
   * Downloads one filter list now. A state that shows it as downloading
   * follows, and later one that does not, whatever came of it.
   */
  downloadContentBlockingList(profileId: string, listId: string): void;
  /** Opens one filter list's home page in a tab of `profileId`; nothing for a list without one. */
  openContentBlockingSource(profileId: string, listId: string): void;
  /**
   * Adds a custom filter list named `name` (trimmed by the caller) to
   * `profileId`. `request` is a token of this ask alone, of 1 to 128 bytes;
   * the answer is the `contentBlockingAdd` that names it.
   */
  addContentBlockingCustomList(
    profileId: string,
    request: string,
    name: string,
    source: CustomListSource,
  ): void;
  /**
   * Removes one of `profileId`'s custom filter lists. No answer of its own:
   * a state follows without it, or still with it when it was refused. None
   * follows for a list that the client does not have as a custom one.
   */
  removeContentBlockingCustomList(profileId: string, listId: string): void;
  /** The create dialog's Create: a profile named `name` (trimmed here, checked again by the client). */
  createProfile(name: string): void;
  /** Return in a row's name field with a new, valid name (the client checks it again). */
  renameProfile(id: string, name: string): void;
  /** "Delete" in the confirmation of the "-" (the client checks again and deletes). */
  deleteProfile(id: string): void;
  /** An icon of the Spaces pane's grid was pressed: `icon` is the stored value (`phi:phi-icon-<id>`). */
  setSpaceIcon(spaceId: string, icon: string): void;
  /** A swatch of the Spaces pane's Color popup was pressed: a built-in theme's id. */
  setSpaceTheme(spaceId: string, theme: string): void;
  /** Return in a Space row's name field with a new name, trimmed (the client applies the strip's rename rule). */
  renameSpace(id: string, name: string): void;
  /** "Delete" in the confirmation of the Spaces pane's "-" (the client checks again and deletes). */
  deleteSpace(id: string): void;
  /** Create in the Spaces pane's new Space dialog (the client makes it as the strip's form does and answers in the state). */
  createSpace(space: NewSpace): void;
  /** "Change Profile" in the confirmation of a row's profile picker (the client checks again and changes). */
  changeSpaceProfile(spaceId: string, profileId: string): void;
  /**
   * "Change Scope" in the confirmation of the "Pinned tab scope" picker, with
   * the Space selected in the pane (the client answers in the state).
   */
  setPinScope(scope: PinScope, spaceId: string): void;
  /** The Developer mode switch (the client also turns the agents' switch off when it goes off). */
  setDeveloperMode(on: boolean): void;
  /** The "Double-click to close tabs" switch (the client stores it and applies the rule). */
  setDoubleClickToCloseTabs(on: boolean): void;
  setGroupTabsOpenedFromLinks(on: boolean): void;
  /** The "Restore last session" switch (the client stores it and tells the framework). */
  setRestoreLastSession(on: boolean): void;
  /** The "Always show full URL" switch (the value the bar's menu row changes too). */
  setAlwaysShowUrlPath(on: boolean): void;
  /** The "Show open tab indicators" switch. */
  setOpenTabIndicators(on: boolean): void;
  /** The "Show unloaded tab indicators" switch. */
  setUnloadedTabIndicators(on: boolean): void;
  /** The "Keep pinned tabs loaded" switch. */
  setKeepPinnedTabsLoaded(on: boolean): void;
  setAutoPictureInPicture(on: boolean): void;
  /** The "Enable Peek View" switch (the client stores it and tells the framework). */
  setPeekView(on: boolean): void;
  /** The "Automatically peek from pinned tabs and bookmarks" switch. */
  setAutoPeekView(on: boolean): void;
  /** The "Also peek links to the same site" switch. */
  setAutoPeekSameSite(on: boolean): void;
  /** A "Peek panel size" choice (the client stores it and places shown cards again). */
  setPeekPanelSize(size: PeekPanelSize): void;
  /** A "Layout mode" card (the client stores it; every Phi window follows at once). */
  setLayoutMode(mode: LayoutMode): void;
  /** A "Color appearance" card (the client stores it and applies it at once). */
  setAppearance(choice: AppearanceChoice): void;
  /** The "Allow agents to control Phi" switch. */
  setAgentAccess(on: boolean): void;
  /** The "Show operated pages exactly as rendered" switch. */
  setUnstyledOperatingPage(on: boolean): void;
  /** The "Allow agents to operate your Spaces" switch. */
  setUserSpaceOperations(on: boolean): void;
  /** One profile's switch in "Profiles agents can use". */
  setAgentProfile(id: string, allowed: boolean): void;
  /** The Shortcuts pane records a key from now on, or no longer. */
  setShortcutRecording(on: boolean): void;
  /** The command's new key; null for none. */
  setShortcut(commandId: number, key: ShortcutKey | null): void;
  /** The command has its default keys again. */
  resetShortcut(commandId: number): void;
  /** An item of the "Add skill to\u2026" menu: a target's id, or "all". */
  installSkill(which: string): void;
  /** The answer to the client's "Replace the existing skill?". */
  answerSkillQuestion(replace: boolean): void;
  /**
   * The URL rules editor's Save: every row, and the ids of the stored rows
   * deleted in it. The client writes what changed and answers in the state.
   */
  saveUrlRules(rows: readonly UrlRuleSaveRow[], removed: readonly string[]): void;
  /**
   * The Sync pane is shown (mounted), and again when the window comes to the
   * front while it is: the client opens the pane's work and checks the
   * keyring again (Mac .onAppear, DataCoreSyncPaneView.swift:472).
   */
  showSyncPane(): void;
  /** The Sync pane was taken down (Mac .onDisappear, :473). */
  hideSyncPane(): void;
  /** "Sync Now" (Mac syncNow, :255-256). */
  syncNow(): void;
  /** "Set up sync on this device" (Mac setUp, :126-139). */
  setUpSync(): void;
  /** The signed-out card's "Sign in" (Mac :408-411; for a guest). */
  signInForSync(): void;
  /** The keyring-locked card's "Try Again". */
  retrySyncKeyStore(): void;
  // The cleanup (Mac DataCoreSyncPaneView.swift).
  /** "Remove" in the removal confirmation (Mac runCleanup(.removeThisDevice), :604-608). */
  removeThisDeviceFromSync(): void;
  /** "Delete All Sync Data" in the reset confirmation (Mac runCleanup(.resetAccountSyncData)). */
  resetSync(): void;
  /** "Set Up Again" in its confirmation (Mac runCleanup(.reconfigure)). */
  setUpSyncAgain(): void;
  /** "Try again" for a pending cleanup (Mac retryPendingCleanup, :288-293). */
  retrySyncCleanup(): void;
  // The requests of other devices (Mac DataCoreSyncPaneView.swift).
  /** "Approve" on a request's row, with the code the row showed (Mac approve, :193-198). */
  approveSyncRequest(requestId: string, verificationCode: string): void;
  /** "Deny" on a request's row (Mac deny, :200-202). */
  denySyncRequest(requestId: string): void;
  // The setup's buttons (Mac DataCoreSetupView.swift).
  /** "Continue" on the introduction (Mac flow.begin(), :128-131). */
  beginSyncSetup(): void;
  /** "I've saved it" (Mac flow.codeSaved(), :379-381). */
  syncSetupCodeSaved(): void;
  /** "Back" on the confirm page (Mac flow.showCodeAgain(), :423-427). */
  showSyncSetupCodeAgain(): void;
  /** "Submit" with the code as typed (Mac flow.confirm(code), :430-435). */
  confirmSyncSetup(code: string): void;
  // The join of this device (Mac DataCoreSetupView.swift).
  /** "Request approval from another device", and "Try again" on denied / expired (VIEW:156-160, :324-327). */
  requestSyncSetupApproval(): void;
  /** "Enter a recovery code" (Mac flow.chooseRecoveryCode(), VIEW:161-165, :328-332). */
  chooseSyncSetupCode(): void;
  /** "Use a recovery code" on the waiting page (Mac flow.useRecoveryCode(), VIEW:314-317). */
  useSyncSetupCode(): void;
  /** "Submit" on the join page with the code as typed (Mac flow.join(code), VIEW:454-461). */
  joinSyncSetup(code: string): void;
  /** "Try again" on the problem page (Mac flow.retry(), :278-281). */
  retrySyncSetup(): void;
  /** "Cancel" and Escape (Mac flow.cancel(), :40-47). */
  cancelSyncSetup(): void;
  /** "Done" and Escape on the done and cancelled pages (Mac onClose(), :29-34). */
  finishSyncSetup(): void;
  // The pairing pages (Mac DataCoreSetupView.swift).
  /** A device Profile row's menu: an account Profile, or null for "Register as new" (VIEW:646-652). */
  chooseSyncPairingProfile(profile: string, accountProfile: string | null): void;
  /** An account row's menu (VIEW:663-680). */
  chooseSyncPairingAccountProfile(accountProfile: string, choice: SyncPairingAccountChoice): void;
  /** A Space row's menu: an account Space, or null for "Add as new" (VIEW:734-741). */
  chooseSyncPairingSpace(space: string, accountSpace: string | null): void;
  /** "Continue" (VIEW:592-597). */
  continueSyncPairing(): void;
  /** "Back" on the Spaces and review steps (VIEW:578-583). */
  backSyncPairing(): void;
  /** "Finish" on the review step (VIEW:584-591). */
  finishSyncPairing(): void;
  // The replace pages (Mac DataCoreSetupView.swift).
  /** The method page's Merge card (VIEW:936-941). */
  chooseSyncSetupMerge(): void;
  /** The method page's "Use your account's data" card (VIEW:942-947). */
  chooseSyncSetupAccountData(): void;
  /** "Back" on the confirmation and the refused page, Return on the confirmation (VIEW:1025-1030, :252-255). */
  backToSyncSetupMethod(): void;
  /** "Replace this device's data" (VIEW:1019-1023). */
  replaceSyncSetupData(): void;
  /** "Try again" on the retry page (VIEW:243-245). */
  retrySyncSetupReplace(): void;
  // Starting sync over (Mac DataCoreSetupView.swift).
  /** "Start over without the old data" on the method page (VIEW:166-169). */
  showSyncSetupStartOver(): void;
  /** "Back" on the explanation and the ended pages but expired (VIEW:88, :204). */
  leaveSyncSetupStartOver(): void;
  /** "Start over again" on the expired page (VIEW:201). */
  startSyncSetupStartOverAgain(): void;
  /** "Continue" on the explanation, and Return there (VIEW:91-95). */
  continueSyncSetupStartOver(): void;
  /** "Cancel" on the signing-in page (VIEW:176). */
  cancelSyncSetupStartOverSignIn(): void;
  /** "Cancel request" on the waiting and ready pages (VIEW:183, :192). */
  cancelSyncSetupStartOverRequest(): void;
  /** "Continue" on the ready page (VIEW:194). */
  finishSyncSetupStartOver(): void;
  // Answering another device's request to start over (Mac DataCoreSyncPaneView.swift).
  /** "Same code, let it join" in the code step, with the request and code it showed (PANE:782-785). */
  approveSyncStartOver(joinRequestId: string, verificationCode: string): void;
  /** "Decline" on the banner (PANE:701). */
  declineSyncStartOver(joinRequestId: string): void;
  /** "OK", "Close" or Escape on the answer's message (PANE:798-800). */
  dismissSyncStartOverAnswer(): void;
  /** "Open Account Page" on the declined message (PANE:794-797). */
  openSyncAccountPage(): void;
}

export const INITIAL_STATE: SettingsState = {
  account: 'guest',
  signInSupported: true,
  newTab: 'ntp',
  settingsProfile: '',
  settingsLoading: false,
  engines: null,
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
  agentProfiles: [],
  skillTargets: [],
  skillQuestion: '',
  skillNotice: null,
  urlRules: [],
  urlRulesOpen: false,
  urlRulesResult: null,
  sync: null,
};
