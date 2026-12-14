// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { SettingsHost, SettingsState } from './host';
import { SkillInstallRow } from './SkillInstall';
import { t } from './i18n';
import { ToggleRow } from './ToggleRow';

/**
 * The Developer pane, present only while Developer mode is on (Mac
 * AppController+Settings.swift:35-51, Windows phi_settings_window.cc:766-771).
 * Its "Agent control" section has the switch that lets agents in and the
 * profiles they may use (Windows :4016-4075, Mac DeveloperSettingsView.swift
 * :521-535), while agents may control Phi the skill's install row between
 * the two (Windows :4030-4041), and last, while agents may
 * control Phi, "Show operated pages exactly as rendered" (Mac
 * :96-110 puts its card after the permissions card, :485-505). "Allow agents
 * to operate your Spaces" is the first row of Mac's permissions
 * card, before the profiles (:444-452), shown only while agents may control
 * Phi (:107-108); here it follows the skill's row. The agents' lists are not
 * here yet.
 */
export function DeveloperPane({
  host,
  state,
}: {
  readonly host: SettingsHost;
  readonly state: SettingsState;
}) {
  return (
    <section className="section">
      <h2 className="section-title">{t('settings.developer.agentControl.sectionTitle')}</h2>
      <ToggleRow
        title={t('settings.developer.agentControl.enableToggle')}
        description={t('linux.settings.developer.agentControl.descriptionLinux')}
        on={state.agentAccess}
        onChange={(on) => {
          host.setAgentAccess(on);
        }}
      />
      {state.agentAccess && (
        <SkillInstallRow
          targets={state.skillTargets}
          onInstall={(which) => {
            host.installSkill(which);
          }}
        />
      )}
      {state.agentAccess && (
        <ToggleRow
          title={t('settings.developer.agentBrowsingDataAccess.enableToggle')}
          description={t('linux.settings.developer.agentBrowsingDataAccess.description')}
          on={state.userSpaceOperations}
          onChange={(on) => {
            host.setUserSpaceOperations(on);
          }}
        />
      )}
      <div className="row row-top">
        <div className="toggle-text">
          <span className="subsection-title">
            {t('settings.developer.agentProfileAccess.title')}
          </span>
          <span className="hint">{t('settings.developer.agentProfileAccess.description')}</span>
        </div>
      </div>
      {state.agentProfiles.length === 0 ? (
        <div className="row">
          <span className="hint">{t('settings.developer.agentProfileAccess.emptyMessage')}</span>
        </div>
      ) : (
        state.agentProfiles.map((profile) => (
          <ToggleRow
            key={profile.id}
            title={profile.name}
            on={profile.allowed}
            onChange={(allowed) => {
              host.setAgentProfile(profile.id, allowed);
            }}
          />
        ))
      )}
      {state.agentAccess && (
        <ToggleRow
          title={t('settings.developer.agentPageView.unstyledToggle')}
          description={t('settings.developer.agentPageView.unstyledDescription')}
          on={state.unstyledOperatingPage}
          onChange={(on) => {
            host.setUnstyledOperatingPage(on);
          }}
        />
      )}
    </section>
  );
}
