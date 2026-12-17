// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { SettingsHost, SettingsState } from './host';
import { t } from './i18n';
import { ToggleRow } from './ToggleRow';

/**
 * The Advanced pane (Mac AdvancedSettingsView.swift:91-108). Cards so far:
 * the page card (:184-272) without its tab preview row, tab actions
 * (:110-182) without "Close tabs by position" (only if asked
 * for), the browsing card's first row, "Restore last session" (:276-297; its
 * second row is not there yet), the Developer mode section
 * (:600-645), which moved here from General, and "Additional browser
 * settings" (:380-393, :406-412). Of the media card only "Auto
 * picture-in-picture" is there.
 */
export function AdvancedPane({
  host,
  state,
}: {
  readonly host: SettingsHost;
  readonly state: SettingsState;
}) {
  return (
    <>
      {/* Mac's first card (AdvancedSettingsView.swift:184-272); its first row has no description. */}
      <section className="section">
        <ToggleRow
          title={t('settings.advanced.addressBar.showFullURLToggle')}
          on={state.alwaysShowUrlPath}
          onChange={(on) => {
            host.setAlwaysShowUrlPath(on);
          }}
        />
        <ToggleRow
          title={t('settings.advanced.openTabIndicators.showToggle')}
          description={t('settings.advanced.openTabIndicators.description')}
          on={state.openTabIndicators}
          onChange={(on) => {
            host.setOpenTabIndicators(on);
          }}
        />
        <ToggleRow
          title={t('settings.advanced.unloadedTabIcons.showToggle')}
          description={t('settings.advanced.unloadedTabIcons.description')}
          on={state.unloadedTabIndicators}
          onChange={(on) => {
            host.setUnloadedTabIndicators(on);
          }}
        />
        <ToggleRow
          title={t('settings.advanced.keepPinnedTabsLoaded.toggle')}
          description={t('settings.advanced.keepPinnedTabsLoaded.description')}
          on={state.keepPinnedTabsLoaded}
          onChange={(on) => {
            host.setKeepPinnedTabsLoaded(on);
          }}
        />
      </section>
      <section className="section">
        <ToggleRow
          title={t('settings.advanced.tabs.doubleClickToCloseToggle')}
          description={t('settings.advanced.tabs.doubleClickToCloseDescription')}
          on={state.doubleClickToCloseTabs}
          onChange={(on) => {
            host.setDoubleClickToCloseTabs(on);
          }}
        />
        <ToggleRow
          title={t('settings.advanced.tabs.groupTabsOpenedFromLinksToggle')}
          description={t('linux.settings.advanced.tabs.groupTabsOpenedFromLinksDescription')}
          on={state.groupTabsOpenedFromLinks}
          onChange={(on) => {
            host.setGroupTabsOpenedFromLinks(on);
          }}
        />
      </section>
      {/* Mac's browsing card (AdvancedSettingsView.swift:276-297): the hint follows the switch (:51-55). */}
      <section className="section">
        <ToggleRow
          title={t('settings.advanced.restoreLastSession.toggle')}
          description={
            state.restoreLastSession
              ? t('settings.advanced.restoreLastSession.enabledHint')
              : t('settings.advanced.restoreLastSession.disabledHint')
          }
          on={state.restoreLastSession}
          onChange={(on) => {
            host.setRestoreLastSession(on);
          }}
        />
      </section>
      {/* Mac's media card (AdvancedSettingsView.swift:417-437), without the mini player: on and off only. */}
      <section className="section">
        <ToggleRow
          title={t('settings.advanced.pictureInPicture.title')}
          description={
            state.autoPictureInPicture
              ? t('linux.settings.advanced.pictureInPicture.normalDescription')
              : t('settings.advanced.pictureInPicture.offDescription')
          }
          on={state.autoPictureInPicture}
          onChange={(on) => {
            host.setAutoPictureInPicture(on);
          }}
        />
      </section>
      {/* Windows's words: a section of its own, the description under the switch. */}
      <section className="section">
        <ToggleRow
          title={t('settings.advanced.developerMode.enableToggle')}
          description={
            state.developerMode
              ? t('linux.settings.advanced.developerMode.enabledHintWin')
              : t('linux.settings.advanced.developerMode.disabledHintLinux')
          }
          on={state.developerMode}
          onChange={(on) => {
            host.setDeveloperMode(on);
          }}
        />
      </section>
      <section className="section">
        <div className="link-rows">
          <button
            type="button"
            className="link-row"
            onClick={() => {
              host.openSettings();
            }}
          >
            {t('settings.advanced.additionalBrowserSettings.title')}
          </button>
        </div>
      </section>
    </>
  );
}
