// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef, useState, useSyncExternalStore } from 'react';
import { AdvancedPane } from './AdvancedPane';
import { DeveloperPane } from './DeveloperPane';
import { GeneralPane } from './GeneralPane';
import { NavigationPane } from './NavigationPane';
import { ProfilesPane } from './ProfilesPane';
import { ShortcutsPane } from './ShortcutsPane';
import { SpacesPane } from './SpacesPane';
import { SyncPane } from './SyncPane';
import { SyncSetupLayer } from './SyncSetupLayer';
import type {
  DefaultBrowserStatus,
  DeleteFailure,
  PinScopeResult,
  ProfileSettings,
  SettingsHost,
  SettingsState,
  SkillNotice,
} from './host';
import { ConfirmSkillReplace } from './SkillInstall';
import { t } from './i18n';
import { UrlRulesEditor } from './UrlRulesEditor';

interface Pane {
  readonly id: string;
  readonly title: string;
}

/**
 * The panes in Mac's order (AppController+Settings.swift:35-52), only those
 * that have something on Linux.
 */
function panesOf(state: SettingsState): readonly Pane[] {
  const panes: Pane[] = [
    {
      id: 'account',
      // Mac: the user's name, else "You"; "Guest" in Guest Mode (:18-41).
      title:
        state.account === 'guest'
          ? t('settings.account.guest.paneTitle')
          : t('settings.account.displayName.fallback'),
    },
    { id: 'general', title: t('settings.navigation.generalTitle') },
    { id: 'profiles', title: t('settings.navigation.profilesTitle') },
    { id: 'spaces', title: t('settings.navigation.spacesTitle') },
    // Mac's Navigation pane, after Spaces (:35-46).
    { id: 'navigation', title: t('settings.navigation.navigationsTitle') },
  ];
  // Mac's Devices (Sync) pane after AI, which
  // Linux has not (:35-46); only while the client offers sync.
  if (state.sync !== null) {
    panes.push({ id: 'sync', title: t('sync.settings.title') });
  }
  // Mac's Shortcuts pane after Devices and before Advanced, for a guest and
  // a signed-in user alike (AppController+Settings.swift:42-44).
  panes.push({ id: 'shortcuts', title: t('settings.navigation.shortcutsTitle') });
  panes.push({ id: 'advanced', title: t('settings.navigation.advancedTitle') });
  // Only while Developer mode is on, and then last (Mac AppController+Settings
  // .swift:35-51; Windows phi_settings_window.cc:766-771; Linux has no About).
  if (state.developerMode) {
    panes.push({ id: 'developer', title: t('settings.navigation.developerTitle') });
  }
  return panes;
}

/** What a state says of the profile whose settings it carries. */
function settingsIn(state: SettingsState): ProfileSettings {
  return {
    engines: state.engines,
    engine: state.engine,
    downloadDir: state.downloadDir,
    loading: state.settingsLoading,
    archiveAfter: state.archiveAfter,
    archiveError: state.archiveError,
    contentBlocking: state.contentBlocking,
  };
}

/** A profile the client has not spoken of yet. */
const NOT_SAID: ProfileSettings = {
  engines: null,
  engine: '',
  downloadDir: '',
  loading: true,
  archiveAfter: null,
  archiveError: false,
  contentBlocking: null,
};

interface ConfirmProps {
  readonly onCancel: () => void;
  readonly onConfirm: () => void;
}

/** Mac's NSAlert for Sign out (:531-539), drawn in the page: Cancel is the default button. */
function ConfirmSignOut({ onCancel, onConfirm }: ConfirmProps) {
  const titleId = useId();
  const messageId = useId();
  const cancel = useRef<HTMLButtonElement>(null);
  useEffect(() => cancel.current?.focus(), []);
  return (
    <div className="scrim">
      <div
        className="dialog"
        role="alertdialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={messageId}
      >
        <h2 id={titleId} className="dialog-title">
          {t('settings.account.logoutConfirmation.title')}
        </h2>
        <p id={messageId} className="dialog-message">
          {t('settings.account.logoutConfirmation.message')}
        </p>
        <div className="dialog-buttons">
          <button type="button" ref={cancel} className="button" onClick={onCancel}>
            {t('settings.account.logoutConfirmation.cancelButton')}
          </button>
          <button type="button" className="button danger" onClick={onConfirm}>
            {t('settings.account.logoutConfirmation.logoutButton')}
          </button>
        </div>
      </div>
    </div>
  );
}

/**
 * A failure alert drawn in the page, Mac's NSAlert with only OK: a refused
 * rename (ProfilesSettingsView.swift:341-349, "Unknown error": the framework
 * gives no reason) or a deletion that did not happen
 * (SyncedDeletionConfirmation.swift:110-132, :170-175); and the skill
 * installer's result, installed or not (Mac
 * DeveloperSettingsView.swift:866-876, the same alert with OK).
 */
function FailureNotice({
  title,
  message,
  ok,
  onClose,
}: {
  readonly title: string;
  readonly message: string;
  readonly ok: string;
  readonly onClose: () => void;
}) {
  const titleId = useId();
  const messageId = useId();
  const button = useRef<HTMLButtonElement>(null);
  useEffect(() => button.current?.focus(), []);
  return (
    <div className="scrim">
      <div
        className="dialog"
        role="alertdialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={messageId}
      >
        <h2 id={titleId} className="dialog-title">
          {title}
        </h2>
        <p id={messageId} className="dialog-message">
          {message}
        </p>
        <div className="dialog-buttons">
          <button type="button" ref={button} className="button" onClick={onClose}>
            {ok}
          </button>
        </div>
      </div>
    </div>
  );
}

interface AccountProps {
  readonly host: SettingsHost;
  readonly state: SettingsState;
  readonly onSignOut: () => void;
}

/**
 * The default-browser card (Mac DefaultBrowserSectionView,
 * AccountSettingViewController.swift:914-1120): the status on the left, "Set
 * as default" on the right, disabled while Phi is the default (:1052-1057);
 * nothing until the first read (the loading state, :1067-1080). It is read
 * again whenever it appears (Mac viewWillAppear, :117-123) and whenever the
 * window becomes active again while it shows (Windows
 * phi_settings_window.cc WM_ACTIVATE). After the button the client sets it
 * and reads it again (Mac setAsDefault, :405-408), and the
 * card follows that read.
 */
function DefaultBrowserCard({
  host,
  status,
}: {
  readonly host: SettingsHost;
  readonly status: DefaultBrowserStatus;
}) {
  useEffect(() => {
    host.checkDefaultBrowser();
    const onFocus = () => {
      host.checkDefaultBrowser();
    };
    window.addEventListener('focus', onFocus);
    return () => {
      window.removeEventListener('focus', onFocus);
    };
  }, [host]);
  return (
    // A Linux choice: the group's name is for assistive technology
    // only; Mac's card has no title.
    <section
      className="card default-browser"
      role="group"
      aria-label={t('linux.settings.account.defaultBrowser.groupLabel')}
    >
      {status === 'unknown' ? (
        // Mac's spinner while it loads (:1067-1073).
        <span className="spinner" aria-hidden="true" />
      ) : (
        <>
          <p className="default-browser-status">
            {status === 'default'
              ? t('settings.account.defaultBrowser.defaultStatus')
              : t('settings.account.defaultBrowser.notDefaultStatus')}
          </p>
          <button
            type="button"
            className="button"
            disabled={status !== 'notDefault'}
            onClick={() => {
              host.requestDefaultBrowser();
            }}
          >
            {t('settings.account.defaultBrowser.setDefaultButton')}
          </button>
        </>
      )}
    </section>
  );
}

/**
 * The Account pane: what of Mac's has a function on Linux. A build without
 * sign-in has no account card, only the default-browser card (Mac
 * AccountSettingViewController.swift:147-152).
 */
function AccountPane({ host, state, onSignOut }: AccountProps) {
  return (
    <>
      {state.signInSupported &&
        (state.account === 'guest' ? (
          <section className="card">
            <p className="card-title">{t('settings.account.guest.title')}</p>
          </section>
        ) : (
          <section className="card">
            <p className="card-title">{t('settings.account.displayName.fallback')}</p>
            <button type="button" className="button" onClick={onSignOut}>
              {t('settings.account.logoutButton')}
            </button>
          </section>
        ))}
      {/* Below the account card, in a guest's pane too (Mac :186-191, :331-342). */}
      <DefaultBrowserCard host={host} status={state.defaultBrowser} />
    </>
  );
}

export function SettingsApp({ host }: { readonly host: SettingsHost }) {
  const state = useSyncExternalStore(host.subscribe, host.getState);
  const panes = panesOf(state);
  const [selected, setSelected] = useState(state.urlRulesOpen ? 'navigation' : 'account');
  // The URL rules editor's layer: from the Navigation pane's
  // row, or opened by the Spaces menu's "URL Rules..." (the one state that
  // says so).
  const [editingRules, setEditingRules] = useState(state.urlRulesOpen);
  const [confirming, setConfirming] = useState(false);
  // The client says once that a rename did not take; the notice stays until
  // it is closed, whatever the next states say.
  const [renameFailed, setRenameFailed] = useState(false);
  // The same for a deletion that did not happen, with its reason.
  const [deleteFailed, setDeleteFailed] = useState<DeleteFailure | null>(null);
  // The answers to a change of the pinned tab scope the window has had, which
  // end the picker's wait, and the failure to tell.
  const [pinScopeAnswers, setPinScopeAnswers] = useState(0);
  const [pinScopeFailed, setPinScopeFailed] = useState<Extract<
    PinScopeResult,
    'failed' | 'unavailable' | 'blocked'
  > | null>(null);
  // The result of a skill install, said once by the client.
  const [skillNotice, setSkillNotice] = useState<SkillNotice | null>(null);
  // The commands that had no key at all before this page gave them one
  // (ShortcutsPane), kept across panes.
  const customizedFromUnassigned = useRef(new Set<number>());
  const [seenState, setSeenState] = useState(state);
  // The Profiles pane's row, kept across panes; the state that names a new
  // profile selects it, once (Mac ProfilesSettingsView.swift:301-305).
  const [profile, setProfile] = useState<string | null>(state.createdProfile || null);
  // The Spaces pane's row, kept across panes (Mac selectedSpaceId); a Space
  // that is gone is replaced by the entering rule where it is read.
  const [space, setSpace] = useState<string | null>(null);
  // What the client last said of each profile. A card shows its own profile's
  // values only: a profile seen before is there at once, so a switch does not
  // flash (Mac ProfileDetailSettingsView.swift:318-335 keeps the old values
  // instead; here another profile's are never shown).
  const [known, setKnown] = useState<ReadonlyMap<string, ProfileSettings>>(
    () => new Map([[state.settingsProfile, settingsIn(state)]]),
  );
  if (state !== seenState) {
    setSeenState(state);
    if (state.createdProfile !== '') setProfile(state.createdProfile);
    if (state.urlRulesOpen) {
      setSelected('navigation');
      setEditingRules(true);
    }
    setKnown(new Map(known).set(state.settingsProfile, settingsIn(state)));
    if (state.renameFailed) setRenameFailed(true);
    if (state.deleteFailed !== null) setDeleteFailed(state.deleteFailed);
    if (state.skillNotice !== null) setSkillNotice(state.skillNotice);
    if (state.pinScopeResult !== null) {
      setPinScopeAnswers(pinScopeAnswers + 1);
      if (
        state.pinScopeResult === 'failed' ||
        state.pinScopeResult === 'unavailable' ||
        state.pinScopeResult === 'blocked'
      ) {
        setPinScopeFailed(state.pinScopeResult);
      }
    }
  }
  const settingsOf = (profileId: string) => known.get(profileId) ?? NOT_SAID;
  // The Developer pane gone under the user goes to Advanced, where the
  // Developer mode switch lives (Mac AppController+Settings.swift:95-112
  // rebuilds the window on that pane), and stays there when Developer mode
  // comes back.
  if (selected === 'developer' && !state.developerMode) setSelected('advanced');
  // The Sync pane gone under the user (sync no longer offered) goes to the
  // first pane, which is what would show anyway (a Linux choice).
  if (selected === 'sync' && state.sync === null) setSelected('account');
  const pane = panes.find((p) => p.id === selected) ?? panes[0];
  const setup = state.sync?.setup ?? null;
  const panelId = useId();
  const closeRules = () => {
    setEditingRules(false);
  };

  // Escape closes the dialog when one is up, else the window (the client
  // closes it). Ctrl+W reaches the client as a key of its own. A held key's
  // repeats do nothing: its press may have ended something else, a shortcut's
  // recording for one.
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.repeat || event.defaultPrevented) return;
      event.preventDefault();
      if (skillNotice !== null) setSkillNotice(null);
      else if (pinScopeFailed !== null) setPinScopeFailed(null);
      else if (deleteFailed !== null) setDeleteFailed(null);
      else if (renameFailed) setRenameFailed(false);
      else if (confirming) setConfirming(false);
      else host.close();
    };
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('keydown', onKey);
    };
  }, [confirming, renameFailed, deleteFailed, pinScopeFailed, skillNotice, host]);

  return (
    <div className="settings">
      <div className="toolbar" role="tablist" inert={setup !== null}>
        {panes.map((p) => (
          <button
            key={p.id}
            type="button"
            role="tab"
            className="toolbar-item"
            aria-selected={p.id === pane?.id}
            aria-controls={panelId}
            onClick={() => {
              setSelected(p.id);
            }}
          >
            {p.title}
          </button>
        ))}
      </div>
      {/* Keyed by the pane: each pane scrolls on its own and opens at its
          top, as Mac's panes, each in a scroll view of its own
          (Developer/DeveloperSettingHostingViewController.swift:24,
          DeveloperSettingsView.swift:26). */}
      <div
        key={pane?.id}
        className="pane"
        role="tabpanel"
        id={panelId}
        aria-label={pane?.title}
        inert={setup !== null}
      >
        {pane?.id === 'general' && (
          <GeneralPane
            host={host}
            state={state}
            settingsOf={settingsOf}
            onOpenProfiles={() => {
              setSelected('profiles');
            }}
            onOpenSpaces={() => {
              setSelected('spaces');
            }}
          />
        )}
        {pane?.id === 'profiles' && (
          <ProfilesPane
            host={host}
            profiles={state.profiles}
            chosen={profile}
            onChoose={setProfile}
            settingsOf={settingsOf}
          />
        )}
        {pane?.id === 'spaces' && (
          <SpacesPane
            host={host}
            spaces={state.spaces}
            profiles={state.profiles}
            defaultSpace={state.defaultSpace}
            chosen={space}
            onChoose={setSpace}
            pinScope={state.pinScope}
            pinScopeAnswers={pinScopeAnswers}
          />
        )}
        {pane?.id === 'navigation' && (
          <NavigationPane
            host={host}
            state={state}
            onManageUrlRules={() => {
              setEditingRules(true);
            }}
          />
        )}
        {pane?.id === 'sync' && state.sync !== null && (
          <SyncPane host={host} account={state.account} sync={state.sync} />
        )}
        {pane?.id === 'shortcuts' && (
          <ShortcutsPane
            host={host}
            shortcuts={state.shortcuts}
            customizedFromUnassigned={customizedFromUnassigned}
          />
        )}
        {pane?.id === 'advanced' && <AdvancedPane host={host} state={state} />}
        {pane?.id === 'developer' && <DeveloperPane host={host} state={state} />}
        {pane?.id === 'account' && (
          <AccountPane
            host={host}
            state={state}
            onSignOut={() => {
              setConfirming(true);
            }}
          />
        )}
      </div>
      {setup !== null && state.sync !== null && (
        // The setup of sync over the whole window (Mac's
        // sheet, DataCoreSyncPaneView.swift:474-478), outside the
        // pane: the pane under it stays mounted, as its unmount drops the
        // setup.
        <SyncSetupLayer host={host} setup={setup} keyStoreLocked={state.sync.keyStoreLocked} />
      )}
      {editingRules && (
        <UrlRulesEditor
          host={host}
          rules={state.urlRules}
          spaces={state.spaces}
          profiles={state.profiles}
          onClose={closeRules}
        />
      )}
      {renameFailed && (
        <FailureNotice
          title={t('settings.profiles.renameFailure.title')}
          message={t('settings.profiles.renameFailure.unknownError')}
          ok={t('linux.settings.profiles.renameFailure.okButton')}
          onClose={() => {
            setRenameFailed(false);
          }}
        />
      )}
      {deleteFailed !== null && (
        <FailureNotice
          title={t('settings.profiles.deleteFailure.title')}
          message={
            deleteFailed === 'inUse'
              ? t('settings.profiles.deleteFailure.inUseBySpace')
              : t('settings.profiles.deleteFailure.unknownError')
          }
          ok={t('linux.settings.profiles.deleteFailure.okButton')}
          onClose={() => {
            setDeleteFailed(null);
          }}
        />
      )}
      {pinScopeFailed !== null && (
        // Mac SpacesSettingsView.swift:680-703 (critical, OK only).
        <FailureNotice
          title={t('settings.spaces.pinnedTabScopeFailure.title')}
          message={
            pinScopeFailed === 'unavailable'
              ? t('localData.pinnedTabScope.unavailableError')
              : pinScopeFailed === 'blocked'
                ? // Linux only: the core held it back.
                  t('linux.settings.spaces.pinnedTabScopeFailure.blocked')
                : t('linux.settings.spaces.pinnedTabScopeFailure.saveFailed')
          }
          ok={t('settings.spaces.pinnedTabScopeFailure.dismissButton')}
          onClose={() => {
            setPinScopeFailed(null);
          }}
        />
      )}
      {state.skillQuestion !== '' && (
        <ConfirmSkillReplace
          path={state.skillQuestion}
          onAnswer={(replace) => {
            host.answerSkillQuestion(replace);
          }}
        />
      )}
      {skillNotice !== null && (
        // Mac presentSkillAlert (:866-876): one notice for one agent or for all.
        <FailureNotice
          title={
            skillNotice.kind === 'installed'
              ? t('settings.developer.skillInstall.single.successTitle')
              : t('settings.developer.skillInstall.single.failureTitle')
          }
          message={
            skillNotice.kind === 'installed'
              ? t(
                  'settings.developer.skillInstall.single.successMessage',
                  skillNotice.names.join(', '),
                )
              : skillNotice.lines.join('\n')
          }
          ok={t('settings.developer.skillInstall.result.dismissButton')}
          onClose={() => {
            setSkillNotice(null);
          }}
        />
      )}
      {confirming && (
        <ConfirmSignOut
          onCancel={() => {
            setConfirming(false);
          }}
          onConfirm={() => {
            setConfirming(false);
            host.signOut();
          }}
        />
      )}
    </div>
  );
}
