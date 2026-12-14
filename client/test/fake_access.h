// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_ACCESS_H_
#define CLIENT_TEST_FAKE_ACCESS_H_

#include <map>
#include <string>
#include <vector>

#include "client/access_controller.h"

namespace phi_client {

class FakePreferences : public GlobalPreferences {
 public:
  bool GuestModeEnabled() const override { return guest; }
  void SetGuestModeEnabled(bool enabled) override {
    guest = enabled;
    log.push_back(std::string("guest=") + (enabled ? "1" : "0"));
  }
  int LoginPhase(const std::string& sub) const override {
    auto it = phases.find(sub);
    return it == phases.end() ? 0 : it->second;
  }
  void SetLoginPhase(const std::string& sub, int phase) override {
    phases[sub] = phase;
    log.push_back("phase=" + std::to_string(phase));
  }
  void SetAnalyticsEnabled(bool enabled) override {
    analytics = enabled;
    log.push_back(std::string("analytics=") + (enabled ? "1" : "0"));
  }

  bool Setting(const BoolSettingKey& key) const override {
    auto it = settings.find(key.name);
    return it == settings.end() ? key.fallback : it->second;
  }
  void SetSetting(const BoolSettingKey& key, bool value) override {
    settings[key.name] = value;
    log.push_back(std::string(key.name) + "=" + (value ? "1" : "0"));
  }

  int IntSetting(const IntSettingKey& key) const override {
    auto it = ints.find(key.name);
    return it == ints.end() || it->second < key.min || it->second > key.max
               ? key.fallback
               : it->second;
  }
  void SetIntSetting(const IntSettingKey& key, int value) override {
    ints[key.name] = value;
    log.push_back(std::string(key.name) + "=" + std::to_string(value));
  }

  std::vector<std::string> StringList(
      const StringListSettingKey& key) const override {
    auto it = lists.find(key.name);
    return it == lists.end() ? std::vector<std::string>() : it->second;
  }
  void SetStringList(const StringListSettingKey& key,
                     const std::vector<std::string>& value) override {
    lists[key.name] = value;
    log.push_back(std::string(key.name) + "=" + std::to_string(value.size()));
  }

  std::string StringSetting(const StringSettingKey& key) const override {
    auto it = strings.find(key.name);
    return it == strings.end() ? std::string() : it->second;
  }
  void SetStringSetting(const StringSettingKey& key,
                        const std::string& value) override {
    strings[key.name] = value;
    log.push_back(std::string(key.name) + "=" + value);
  }

  bool guest = false;
  bool analytics = false;
  std::map<std::string, bool> settings;
  std::map<std::string, int> ints;
  std::map<std::string, std::string> strings;
  std::map<std::string, std::vector<std::string>> lists;
  std::map<std::string, int> phases;
  std::vector<std::string> log;
};

// Records every effect in order, and keeps the Phi windows the effects open
// and close, so a test can see how many are up at each step.
class FakeEffects : public AccessEffects {
 public:
  SessionView Session() const override { return session; }
  void DiscardSession() override {
    log.push_back("discard-session");
    session = SessionView();
  }
  void ClearCredentials() override {
    log.push_back("clear-credentials");
    session = SessionView();
  }
  void OpenDataAccount(const std::string& account_id) override {
    log.push_back("data-account=" + account_id);
    data_account = account_id;
  }
  void ShowOnboarding(OnboardingPage page) override {
    log.push_back("onboarding=" + std::to_string(static_cast<int>(page)));
    onboarding_open = true;
  }
  void RaiseOnboarding() override { log.push_back("raise-onboarding"); }
  void AbandonSignIn() override { log.push_back("abandon-sign-in"); }
  void PrefillName() override { log.push_back("prefill-name"); }
  void CloseOnboarding() override {
    log.push_back("close-onboarding");
    onboarding_open = false;
  }
  void OnboardingCompleted(bool guest) override {
    log.push_back(guest ? "onboarding-completed=guest"
                        : "onboarding-completed=account");
  }
  void OpenPhiWindow() override {
    log.push_back("open-phi-window");
    ++phi_windows;
  }
  void CloseAllPhiWindows() override {
    log.push_back("close-all-phi-windows");
    phi_windows = 0;
  }
  void WaitForClosedPhiWindows() override {
    log.push_back("wait-phi-windows-closed");
  }
  void MarkSignOutSessionDiscard() override { log.push_back("mark-discard"); }
  void ConsumeSignOutSessionDiscard() override {
    log.push_back("consume-discard");
  }
  void SetMetricsReporting(bool enabled) override {
    log.push_back(std::string("metrics=") + (enabled ? "1" : "0"));
  }
  void QuitApplication() override { log.push_back("quit"); }
  void SettingsChanged() override { log.push_back("settings-changed"); }
  void CaptureAccountEvent(const char* event) override {
    log.push_back(std::string("event=") + event);
  }
  void SyncTelemetryIdentity(Access access) override {
    log.push_back("telemetry-identity=" +
                  std::to_string(static_cast<int>(access)));
  }

  // True when `a` was logged before `b` (both must be there).
  bool Before(const std::string& a, const std::string& b) const {
    int ia = -1;
    int ib = -1;
    for (int i = 0; i < static_cast<int>(log.size()); ++i) {
      if (ia < 0 && log[i] == a) {
        ia = i;
      }
      if (ib < 0 && log[i] == b) {
        ib = i;
      }
    }
    return ia >= 0 && ib >= 0 && ia < ib;
  }
  int Count(const std::string& entry) const {
    int n = 0;
    for (const std::string& e : log) {
      n += e == entry;
    }
    return n;
  }

  SessionView session;
  std::string data_account;
  bool onboarding_open = false;
  int phi_windows = 0;
  std::vector<std::string> log;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_ACCESS_H_
