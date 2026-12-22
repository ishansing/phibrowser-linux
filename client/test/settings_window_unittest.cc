// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings window: a shell of kind
// settings, one for the application, raised when opened again; the page's
// bridge (validated here) and its intents.

#include "client/settings_window.h"
#include "client/profile_list.h"

#include <stdlib.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/content_blocking.h"
#include "client/default_browser.h"
#include "client/json_write.h"
#include "client/layout_mode.h"
#include "client/peek.h"
#include "client/pin_store.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
#include "client/space_model.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/sync_pane.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

// A setup of sync that counts what reaches it; it shows
// |page|.
class CountingSyncSetup final : public SyncSetupSource {
 public:
  CountingSyncSetup(std::vector<std::string>* calls, std::string page)
      : calls_(calls), page_(std::move(page)) {}
  ~CountingSyncSetup() override { calls_->push_back("setup_gone"); }
  SyncSetupSnapshot Snapshot() const override {
    SyncSetupSnapshot snapshot;
    snapshot.page = page_;
    // The method page offers starting over.
    snapshot.offers_start_over = page_ == "join_method";
    if (page_ == "pairing") {
      // The review step, complete, with one row of each kind.
      snapshot.step = "review";
      SyncPairingRows rows;
      rows.profiles = {{"P1", "Work", false, "", true, {"a1"}}};
      rows.account_profiles = {{"a1", "Main"}, {"a2", "Home"}};
      rows.account_rows = {{"a2", "none", "", true, {"P1"}}};
      rows.spaces = {{"s1", "Alpha", "", false, {"x1"}}};
      rows.account_spaces = {{"x1", "Alpha"}};
      rows.complete = true;
      snapshot.pairing = rows;
    }
    if (page_ == "method" || page_ == "confirm_replace") {
      // An offer that can replace.
      snapshot.offer = SyncReplaceOffer();
      snapshot.offer->replaceable = true;
    }
    return snapshot;
  }
  std::string_view RecoveryCode() const override { return {}; }
  void Start() override { calls_->push_back("setup_start"); }
  void Begin() override {}
  void CodeSaved() override {}
  void ShowCodeAgain() override {}
  void Confirm(std::string_view code) override {
    calls_->push_back("setup_confirm:" + std::string(code));
  }
  void Retry() override {}
  void Cancel() override { calls_->push_back("setup_cancel"); }
  void ChooseRecoveryCode() override { calls_->push_back("setup_choose_code"); }
  void RequestApproval() override {
    calls_->push_back("setup_request_approval");
  }
  void UseRecoveryCode() override { calls_->push_back("setup_use_code"); }
  void Join(std::string_view code) override {
    calls_->push_back("setup_join:" + std::string(code));
  }
  void Tick() override { calls_->push_back("setup_tick"); }
  void ChooseProfile(const std::string& local,
                     const std::string& account_profile) override {
    calls_->push_back("setup_choose_profile:" + local + ":" + account_profile);
  }
  void ChooseAccountProfile(const std::string& account,
                            std::string_view choice,
                            const std::string& adopted_by) override {
    calls_->push_back("setup_choose_account_profile:" + account + ":" +
                      std::string(choice) + ":" + adopted_by);
  }
  void ChooseSpace(const std::string& local,
                   const std::string& account_space) override {
    calls_->push_back("setup_choose_space:" + local + ":" + account_space);
  }
  void PairingContinue() override {
    calls_->push_back("setup_pairing_continue");
  }
  void PairingBack() override { calls_->push_back("setup_pairing_back"); }
  void FinishPairing() override { calls_->push_back("setup_finish"); }
  void ChooseMerge() override { calls_->push_back("setup_merge"); }
  void ChooseAccountData() override { calls_->push_back("setup_use_account"); }
  void BackToMethod() override { calls_->push_back("setup_back_to_method"); }
  void ConfirmReplace() override { calls_->push_back("setup_replace"); }
  void RetryReplace() override { calls_->push_back("setup_replace_retry"); }
  void ShowStartOver() override { calls_->push_back("setup_start_over"); }
  void LeaveStartOver() override { calls_->push_back("setup_start_over_back"); }
  void StartOverAgain() override {
    calls_->push_back("setup_start_over_again");
  }
  void ContinueStartOver() override {
    calls_->push_back("setup_start_over_continue");
  }
  void CancelStartOverSignIn() override {
    calls_->push_back("setup_start_over_sign_in_cancel");
  }
  void CancelStartOverRequest() override {
    calls_->push_back("setup_start_over_cancel_request");
  }
  void FinishStartOver() override {
    calls_->push_back("setup_start_over_finish");
  }
  void SetListener(std::function<void()>) override {}
  void SetEnded(std::function<void()>) override {}

 private:
  std::vector<std::string>* const calls_;
  const std::string page_;
};

// A Sync pane source that counts what reaches it. With
// |setup_page| it answers the keyring usable at once and opens setups that
// show that page.
class CountingSyncSource final : public SyncPaneSource {
 public:
  CountingSyncSource(std::vector<std::string>* calls,
                     std::string setup_page,
                     SyncPaneSnapshot snapshot = SyncPaneSnapshot())
      : calls_(calls),
        setup_page_(std::move(setup_page)),
        snapshot_(std::move(snapshot)) {}
  ~CountingSyncSource() override { calls_->push_back("sync_source_gone"); }
  SyncPaneSnapshot Snapshot() const override { return snapshot_; }
  void Tick() override { calls_->push_back("sync_tick"); }
  void SyncNow() override { calls_->push_back("sync_now"); }
  void RetryKeyStore() override {}
  void CheckKeyStore(std::function<void(bool)> done) override {
    if (!setup_page_.empty()) {
      done(true);
    }
  }
  std::unique_ptr<SyncSetupSource> OpenSetup() override {
    if (setup_page_.empty()) {
      return nullptr;
    }
    calls_->push_back("setup_open");
    return std::make_unique<CountingSyncSetup>(calls_, setup_page_);
  }
  void RunCleanup(SyncCleanupAction action) override {
    calls_->push_back("sync_cleanup:" +
                      std::to_string(static_cast<int>(action)));
  }
  void RetryPendingCleanup() override {
    calls_->push_back("sync_cleanup_retry");
  }
  void Approve(std::string_view request_id,
               std::string_view verification_code) override {
    calls_->push_back("sync_approve " + std::string(request_id) + " " +
                      std::string(verification_code));
  }
  void Deny(std::string_view request_id) override {
    calls_->push_back("sync_deny " + std::string(request_id));
  }
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code) override {
    calls_->push_back("sync_start_over_approve " +
                      std::string(join_request_id) + " " +
                      std::string(verification_code));
  }
  void DeclineStartOver() override {
    calls_->push_back("sync_start_over_decline");
  }
  void DismissStartOverAnswer() override {
    calls_->push_back("sync_start_over_dismiss");
  }
  void SetListener(std::function<void()>) override {}
  void SetEnded(std::function<void()>) override {}

 private:
  std::vector<std::string>* const calls_;
  const std::string setup_page_;
  const SyncPaneSnapshot snapshot_;
};

class FakeSettingsActions final : public SettingsActions {
 public:
  void SignOut() override { calls.push_back("sign_out"); }
  bool SignedIn() const override { return signed_in; }
  bool SyncOffered() const override { return sync_offered; }
  std::unique_ptr<SyncPaneSource> OpenSyncPane() override {
    calls.push_back("sync_open");
    return std::make_unique<CountingSyncSource>(&calls, setup_page,
                                                sync_snapshot);
  }
  void RequestSignIn() override { calls.push_back("sync_sign_in"); }
  bool NewTabOpensOmnibox() const override { return omnibox; }
  void SetNewTabOpensOmnibox(bool value) override {
    calls.push_back(value ? "new_tab:omnibox" : "new_tab:ntp");
    omnibox = value;
  }
  std::vector<SettingsSearchEngine> SearchEngines(
      const std::string& of,
      std::string* selected) const override {
    reads.push_back(of);
    if (of != "Default" && other_unloaded) {
      selected->clear();
      return {};
    }
    *selected = of == "Default" ? engine : other_engine;
    return engines;
  }
  bool SetDefaultSearchEngine(const std::string& of,
                              const std::string& keyword) override {
    calls.push_back("engine:" + of + ":" + keyword);
    const bool took = engine_set_succeeds && engine_set_refusals == 0;
    if (engine_set_refusals > 0) {
      --engine_set_refusals;
    }
    if (took) {
      (of == "Default" ? engine : other_engine) = keyword;
    }
    return took;
  }
  void OpenDataPage(const std::string& of, const std::string& url) override {
    calls.push_back("open:" + of + ":" + url);
  }
  void OpenAccountPage() override { calls.push_back("account_page"); }
  std::string SettingsProfile() const override { return profile; }
  std::string DownloadDirectory(const std::string& of) const override {
    if (of != "Default" && other_unloaded) {
      return "";
    }
    return of == "Default" ? download_dir : other_dir;
  }
  bool SetDownloadDirectory(const std::string& of,
                            const std::string& dir) override {
    calls.push_back("download:" + of + ":" + dir);
    if (!download_set_succeeds) {
      return false;
    }
    (of == "Default" ? download_dir : other_dir) = dir;
    return true;
  }

  std::vector<ProfileEntry> Profiles() const override { return profiles; }
  std::vector<SpaceInfo> StoredSpaces() const override { return spaces; }
  std::vector<SettingsShortcutGroup> ShortcutGroups() const override {
    return shortcut_groups;
  }
  void SetShortcut(int id,
                   const std::optional<ShortcutOverride>& state) override {
    std::string call = "shortcut:" + std::to_string(id) + ":";
    if (!state) {
      call += "default";
    } else if (state->kind == ShortcutOverride::Kind::kDisabled) {
      call += "disabled";
    } else {
      call += std::to_string(state->key.vk) + "/" +
              std::to_string(state->key.modifiers);
    }
    calls.push_back(call);
  }
  std::string DefaultSpaceId() const override { return default_space; }
  void CreateProfile(const std::string& name) override {
    calls.push_back("create_profile:" + name);
  }
  void RenameProfile(const std::string& id, const std::string& name) override {
    calls.push_back("rename_profile:" + id + ":" + name);
  }
  void DeleteProfile(const std::string& id) override {
    calls.push_back("delete_profile:" + id);
  }
  void SetSpaceIcon(const std::string& id, const std::string& icon) override {
    calls.push_back("space_icon:" + id + ":" + icon);
  }
  void SetSpaceTheme(const std::string& id, const std::string& theme) override {
    calls.push_back("space_theme:" + id + ":" + theme);
  }
  void RenameSpace(const std::string& id, const std::string& name) override {
    calls.push_back("rename_space:" + id + ":" + name);
  }
  void DeleteSpace(const std::string& id) override {
    calls.push_back("delete_space:" + id);
  }
  bool CreateSpace(const std::string& name,
                   const std::string& profile_id,
                   const std::string& icon,
                   const std::string& theme,
                   const std::string& color) override {
    calls.push_back("create_space:" + name + ":" + profile_id + ":" + icon +
                    ":" + theme + ":" + color);
    return create_succeeds;
  }
  bool create_succeeds = true;
  PinnedTabScope PinScope() const override { return pin_scope; }
  PinScopeChange ChangePinScope(PinnedTabScope scope,
                                const std::string& selected) override {
    calls.push_back("pin_scope:" + std::to_string(static_cast<int>(scope)) +
                    ":" + selected);
    if (pin_result == PinScopeChange::kChanged) {
      pin_scope = scope;
    }
    return pin_result;
  }
  PinnedTabScope pin_scope = PinnedTabScope::kProfile;
  PinScopeChange pin_result = PinScopeChange::kChanged;
  void ChangeSpaceProfile(const std::string& id,
                          const std::string& profile_id) override {
    calls.push_back("space_profile:" + id + ":" + profile_id);
  }
  bool DeveloperMode() const override { return developer_mode; }
  void SetDeveloperMode(bool on) override {
    calls.push_back(on ? "developer:on" : "developer:off");
    developer_mode = on;
    if (!on) {
      agent_access = false;
    }
  }
  bool RestoreLastSession() const override { return restore_last_session; }
  void SetRestoreLastSession(bool on) override {
    calls.push_back(on ? "restore:on" : "restore:off");
    restore_last_session = on;
  }
  bool restore_last_session = true;
  bool GroupTabsOpenedFromLinks() const override { return group_from_links; }
  void SetGroupTabsOpenedFromLinks(bool on) override {
    calls.push_back(on ? "group_links:on" : "group_links:off");
    group_from_links = on;
  }
  bool DoubleClickToCloseTabs() const override { return double_click_close; }
  void SetDoubleClickToCloseTabs(bool on) override {
    calls.push_back(on ? "double_click:on" : "double_click:off");
    double_click_close = on;
  }
  bool NewTabsAtTop() const override { return new_tabs_at_top; }
  void SetNewTabsAtTop(bool at_top) override {
    calls.push_back(at_top ? "new_tabs_at_top:on" : "new_tabs_at_top:off");
    new_tabs_at_top = at_top;
  }
  LayoutMode LayoutModeSetting() const override { return layout_mode; }
  void SetLayoutMode(LayoutMode mode) override {
    calls.push_back(std::string("layout_mode:") + LayoutModeName(mode));
    layout_mode = mode;
  }
  int Appearance() const override { return appearance; }
  void SetAppearance(int choice) override {
    calls.push_back("appearance:" + std::to_string(choice));
    appearance = choice;
  }
  bool AlwaysShowUrlPath() const override { return always_show_url_path; }
  void SetAlwaysShowUrlPath(bool always) override {
    calls.push_back(always ? "url_path:on" : "url_path:off");
    always_show_url_path = always;
  }
  bool ShowOpenTabIndicators() const override { return open_indicators; }
  void SetShowOpenTabIndicators(bool on) override {
    calls.push_back(on ? "open_indicators:on" : "open_indicators:off");
    open_indicators = on;
  }
  bool ShowUnloadedTabIndicators() const override {
    return unloaded_indicators;
  }
  void SetShowUnloadedTabIndicators(bool on) override {
    calls.push_back(on ? "unloaded_indicators:on" : "unloaded_indicators:off");
    unloaded_indicators = on;
  }
  bool PeekViewEnabled() const override { return peek_view; }
  void SetPeekViewEnabled(bool on) override {
    calls.push_back(on ? "peek_view:on" : "peek_view:off");
    peek_view = on;
  }
  bool AutoPeekViewEnabled() const override { return auto_peek_view; }
  void SetAutoPeekViewEnabled(bool on) override {
    calls.push_back(on ? "auto_peek_view:on" : "auto_peek_view:off");
    auto_peek_view = on;
  }
  bool AutoPeekSameSiteLinks() const override { return auto_peek_same_site; }
  void SetAutoPeekSameSiteLinks(bool on) override {
    calls.push_back(on ? "auto_peek_same_site:on" : "auto_peek_same_site:off");
    auto_peek_same_site = on;
  }
  PeekSize PeekPanelSize() const override {
    return PeekSizeFromName(peek_size);
  }
  void SetPeekPanelSize(PeekSize size) override {
    peek_size = PeekSizeName(size);
    calls.push_back("peek_size:" + peek_size);
  }
  bool KeepPinnedTabsLoaded() const override { return keep_pinned_loaded; }
  void SetKeepPinnedTabsLoaded(bool on) override {
    calls.push_back(on ? "keep_pinned_loaded:on" : "keep_pinned_loaded:off");
    keep_pinned_loaded = on;
  }
  bool AutoPictureInPicture() const override { return auto_pip; }
  void SetAutoPictureInPicture(bool on) override {
    calls.push_back(on ? "auto_pip:on" : "auto_pip:off");
    auto_pip = on;
  }
  DefaultBrowserState DefaultBrowserStatus() const override {
    return default_browser;
  }
  void CheckDefaultBrowser() override {
    calls.push_back("default_browser:check");
  }
  void SetAsDefaultBrowser() override {
    calls.push_back("default_browser:request");
  }
  bool UnstyledOperatingPage() const override { return unstyled_page; }
  bool UserSpaceOperations() const override { return user_space_operations; }
  void SetUserSpaceOperations(bool on) override {
    calls.push_back(on ? "user_spaces:on" : "user_spaces:off");
    user_space_operations = on;
  }
  void SetUnstyledOperatingPage(bool on) override {
    calls.push_back(on ? "unstyled_page:on" : "unstyled_page:off");
    unstyled_page = on;
  }
  bool AgentAccess() const override { return agent_access; }
  void SetAgentAccess(bool on) override {
    calls.push_back(on ? "agents:on" : "agents:off");
    agent_access = on;
  }
  std::vector<std::string> AgentDisallowedProfiles() const override {
    return disallowed;
  }
  void SetAgentProfileAllowed(const std::string& id, bool allowed) override {
    calls.push_back("agent_profile:" + id + (allowed ? ":on" : ":off"));
  }
  // The store's rules, and a write that lands or is refused.
  std::vector<UrlRule> UrlRules() const override { return url_rules; }
  bool ApplyUrlRuleEdits(const std::vector<UrlRuleEdit>& upserts,
                         const std::vector<std::string>& deleted) override {
    std::string call = "url_rules:";
    for (const UrlRuleEdit& edit : upserts) {
      call += "[" + edit.id + "|" + edit.space_id + "|" + edit.host + "|" +
              edit.path_prefix.value_or("-") + (edit.ask ? "|ask" : "") + "]";
    }
    for (const std::string& id : deleted) {
      call += " del:" + id;
    }
    calls.push_back(call);
    return url_rules_write_ok;
  }
  std::vector<UrlRule> url_rules;
  bool url_rules_write_ok = true;
  // "Archive tabs after": the store's minutes per
  // profile (Off when absent); nothing at all while it is not usable.
  std::optional<int> ArchiveAfterMinutes(const std::string& of) const override {
    if (!archive_usable) {
      return std::nullopt;
    }
    const auto it = archive.find(of);
    return it == archive.end() ? 0 : it->second;
  }
  bool SetArchiveAfterMinutes(const std::string& of, int minutes) override {
    calls.push_back("archive:" + of + ":" + std::to_string(minutes));
    if (!archive_usable || !archive_set_succeeds) {
      return false;
    }
    archive[of] = minutes;
    return true;
  }
  // Content blocking: the state of each profile that was read.
  std::optional<SettingsContentBlocking> ContentBlockingOf(
      const std::string& of) const override {
    blocking_reads.push_back(of);
    const auto it = blocking.find(of);
    return it == blocking.end()
               ? std::nullopt
               : std::optional<SettingsContentBlocking>(it->second);
  }
  void RefreshContentBlocking(const std::string& of) override {
    blocking_refreshes.push_back(of);
  }
  void SetContentBlockingCategory(const std::string& of,
                                  ContentBlockingCategory category,
                                  bool on) override {
    const std::string name =
        category == ContentBlockingCategory::kAds             ? "ads"
        : category == ContentBlockingCategory::kCookieBanners ? "cookies"
                                                              : "trackers";
    calls.push_back("blocking:" + of + ":" + name + (on ? ":on" : ":off"));
  }
  void SetContentBlockingList(const std::string& of,
                              const std::string& list_id,
                              bool checked) override {
    calls.push_back("blocking_list:" + of + ":" + list_id +
                    (checked ? ":on" : ":off"));
  }
  void DownloadContentBlockingList(const std::string& of,
                                   const std::string& list_id) override {
    calls.push_back("blocking_download:" + of + ":" + list_id);
  }
  struct AddedList {
    std::string profile;
    std::string name;
    std::string url;
    std::string rules;
    std::string request;
    bool operator==(const AddedList&) const = default;
  };
  void AddContentBlockingCustomList(const std::string& of,
                                    const std::string& name,
                                    const std::string& url,
                                    const std::string& rules,
                                    const std::string& request) override {
    added_lists.push_back({of, name, url, rules, request});
  }
  void RemoveContentBlockingCustomList(const std::string& of,
                                       const std::string& list_id) override {
    calls.push_back("blocking_remove:" + of + ":" + list_id);
  }
  std::vector<AddedList> added_lists;
  std::map<std::string, SettingsContentBlocking> blocking;
  mutable std::vector<std::string> blocking_reads;
  std::vector<std::string> blocking_refreshes;
  std::map<std::string, int> archive;
  bool archive_usable = true;
  bool archive_set_succeeds = true;
  std::vector<std::string> calls;
  bool developer_mode = false;
  bool double_click_close = false;
  bool group_from_links = false;
  bool new_tabs_at_top = false;  // Mac's default: at the bottom.
  LayoutMode layout_mode = LayoutMode::kPerformance;
  bool peek_view = true;
  bool auto_peek_view = true;  // Mac's defaults.
  bool auto_peek_same_site = false;
  std::string peek_size = "large";
  int appearance = 0;  // System, Mac's default.
  bool always_show_url_path = false;
  bool open_indicators = false;  // Mac's defaults.
  bool unloaded_indicators = true;
  bool keep_pinned_loaded = true;
  bool auto_pip = true;
  DefaultBrowserState default_browser = DefaultBrowserState::kUnknown;
  bool unstyled_page = false;
  bool user_space_operations = false;
  bool agent_access = false;
  std::vector<std::string> disallowed;
  std::vector<ProfileEntry> profiles = {{"Default", "Person 1", true, true, 3}};
  std::vector<SpaceInfo> spaces;
  std::vector<SettingsShortcutGroup> shortcut_groups;
  std::string default_space;
  bool signed_in = true;
  bool sync_offered = false;
  // The page the pane's setups show; "" opens none.
  std::string setup_page;
  // What the pane's sources show (the waiting requests).
  SyncPaneSnapshot sync_snapshot;
  bool omnibox = false;
  std::vector<SettingsSearchEngine> engines = {{"google.com", "Google"},
                                               {"bing.com", "Bing"}};
  std::string engine = "google.com";
  bool engine_set_succeeds = true;
  int engine_set_refusals = 0;  // Refuse this many sets, then take them.
  std::string profile = "Default";
  std::string download_dir = "/home/u/Downloads";
  std::string other_dir = "/other";
  std::string other_engine = "bing.com";
  // A profile other than Default is not loaded: no engines, no folder.
  bool other_unloaded = false;
  mutable std::vector<std::string> reads;  // Profiles asked for engines.
  bool download_set_succeeds = true;
};

constexpr char kRecordingOn[] =
    R"({"v":1,"type":"set_shortcut_recording","text":"on"})";

class SettingsWindowTest : public testing::Test {
 protected:
  static std::string OpenPage(const std::string& id, const std::string& page) {
    return R"({"v":1,"type":"set_open","profile_id":")" + id + R"(","text":")" +
           page + "\"}";
  }
  SettingsWindowTest() : window_(&host_) { window_.SetActions(&actions_); }
  // The delayed re-reads still posted are run, which frees them, as the
  // framework would run them.
  void TearDown() override { host_.RunTasks(); }

  ShellId Up() {
    window_.Open();
    window_.OnPageReady(window_.shell());
    return window_.shell();
  }
  // Member `key` of every Space in the last state, as "<id>=<value>".
  std::vector<std::string> SpaceFlags(std::string_view key) const {
    std::vector<std::string> flags;
    for (const std::string& space : Items(LastPost(), "spaces")) {
      flags.push_back(Member(space, "id") + "=" + Member(space, key));
    }
    return flags;
  }
  std::string LastPost() const {
    return host_.posts.empty() ? "" : host_.posts.back().json;
  }

  FakeShellHost host_;
  FakeSettingsActions actions_;
  SettingsWindow window_;
};

TEST_F(SettingsWindowTest, OpenMakesASettingsShellOfMacsContentSize) {
  window_.Open();
  const ShellId shell = window_.shell();
  ASSERT_NE(shell, 0);
  EXPECT_EQ(host_.kinds[shell], phi_framework::kShellKindSettings);
  // Mac GeneralSettingView.swift:63.
  EXPECT_EQ(host_.last_width, 680);
  EXPECT_EQ(host_.last_height, 561);
  ASSERT_EQ(host_.shows, std::vector<ShellId>{shell});
  EXPECT_TRUE(host_.last_activate);
}

TEST_F(SettingsWindowTest, TheStateCarriesTheProfilesTheActionsGive) {
  Up();
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":3}])",
                     Member(LastPost(), "profiles")));
  actions_.profiles.push_back({"Profile 1", "Work", true, false, 0});
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":3},{"id":"Profile 1","name":"Work",)"
                     R"("default":false,"spaces":0}])",
                     Member(LastPost(), "profiles")));
}

SpaceInfo StoredSpace(const std::string& id,
                      const std::string& name,
                      const std::string& profile) {
  SpaceInfo space;
  space.id = id;
  space.name = name;
  space.icon = "phi:phi-icon-" + id;
  space.theme = "pure";
  space.profile_id = profile;
  return space;
}

// The state carries the stored Spaces in the strip's
// order (the actions' list), each with the fields the Spaces pane and the
// later slices read, and the default Space's id.
TEST_F(SettingsWindowTest,
       TheStateCarriesTheStoredSpacesInOrderWithTheDefault) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default"),
                     StoredSpace("space-2", "Work", "Profile 1")};
  actions_.default_space = "default-space";
  Up();
  EXPECT_TRUE(JsonEq(
      R"([{"id":"default-space","name":"Home",)"
      R"("icon":"phi:phi-icon-default-space","theme":"pure",)"
      R"("profile_id":"Default","deletable":true,"profile_locked":true},)"
      R"({"id":"space-2","name":"Work","icon":"phi:phi-icon-space-2",)"
      R"("theme":"pure","profile_id":"Profile 1","deletable":true,)"
      R"("profile_locked":false}])",
      Member(LastPost(), "spaces")));
  EXPECT_TRUE(JsonEq(R"("default-space")", Member(LastPost(), "default_space")))
      << LastPost();
}

// The state carries the Shortcuts pane's list as the actions give it, and no
// member while there is none.
TEST_F(SettingsWindowTest, TheStateCarriesTheShortcutListWhenThereIsOne) {
  Up();
  EXPECT_EQ(LastPost().find("\"shortcuts\""), std::string::npos) << LastPost();
  SettingsShortcutRow row;
  row.command_id = 33002;
  actions_.shortcut_groups = {{"view", {row}}};
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"([{"id":"view","rows":[{"command_id":33002,"key":null,)"
                     R"("aliases":[],"overridden":false}]}])",
                     Member(LastPost(), "shortcuts")))
      << LastPost();
}

// The page's icon and colour messages reach the actions
// from a task, with the Space's id; a Space the window does not list (an
// Incognito or agent Space, one that is gone, an id never seen) is dropped
// before the actions, as is another shell's message.
TEST_F(SettingsWindowTest, ASpaceIconAndThemeRequestReachTheActionsFromATask) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default"),
                     StoredSpace("space-2", "Work", "Default")};
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_space_icon","space_id":"space-2",)"
             R"("text":"phi:phi-icon-camera"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_space_theme","space_id":"space-2",)"
             R"("text":"coral"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"space_icon:space-2:phi:phi-icon-camera",
                                      "space_theme:space-2:coral"}));
}

TEST_F(SettingsWindowTest, ASpaceRequestForAnUnlistedSpaceIsDropped) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  const ShellId shell = Up();
  for (const char* id :
       {"nowhere", "space.incognito-1", "agentspace-1", "Default"}) {
    window_.OnPageMessage(
        shell, (std::string(R"({"v":1,"type":"set_space_icon","space_id":")") +
                id + R"(","text":"phi:phi-icon-camera"})")
                   .c_str());
    window_.OnPageMessage(
        shell, (std::string(R"({"v":1,"type":"set_space_theme","space_id":")") +
                id + R"(","text":"coral"})")
                   .c_str());
  }
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest,
       ASpaceRequestForASpaceThatWentSinceThePressIsDropped) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default"),
                     StoredSpace("space-2", "Work", "Default")};
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_space_theme","space_id":"space-2","text":"coral"})");
  actions_.spaces.pop_back();  // Deleted before the task runs.
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, ASpaceRequestFromAnotherShellIsDropped) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_space_icon","space_id":"default-space",)"
      R"("text":"phi:phi-icon-camera"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The strip's Delete rule: a second stored Space is needed (Mac
// canDeleteSpace, SpaceManager.swift:1249-1254).
TEST_F(SettingsWindowTest, ALoneStoredSpaceIsNotDeletable) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  actions_.default_space = "default-space";
  Up();
  EXPECT_EQ(SpaceFlags("deletable"),
            (std::vector<std::string>{R"("default-space"=false)"}))
      << LastPost();
}

// The profile picker is locked on the row of the
// literal default Space id, not on the Space holding the default role (Mac
// SpacesSettingsView.swift:239-242, the client's refusal).
TEST_F(SettingsWindowTest, OnlyTheLiteralDefaultSpacesProfileIsLocked) {
  actions_.spaces = {StoredSpace("space-2", "Work", "Profile 1"),
                     StoredSpace("default-space", "Home", "Default")};
  actions_.default_space = "space-2";  // The role moved.
  Up();
  EXPECT_EQ(SpaceFlags("profile_locked"),
            (std::vector<std::string>{R"("space-2"=false)",
                                      R"("default-space"=true)"}))
      << LastPost();
}

// Mac SpacesSettingsView.swift:845: the
// page asks to change a Space's profile; the actions decide (the client's
// refusal), from a later task, and only the settings window's own page.
TEST_F(SettingsWindowTest, ASpaceProfileRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_space_profile","space_id":"space-2",)"
             R"("profile_id":"Profile 1"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"space_profile:space-2:Profile 1"});
}

TEST_F(SettingsWindowTest, ASpaceProfileRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_space_profile","space_id":"space-2",)"
      R"("profile_id":"Profile 1"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The state always carries the store's scope (Mac
// SpacesSettingsView.swift:479-531; the core's default is Profile).
TEST_F(SettingsWindowTest, TheStateCarriesThePinnedTabScope) {
  Up();
  EXPECT_TRUE(JsonEq(R"("profile")", Member(LastPost(), "pin_scope")))
      << LastPost();
  actions_.pin_scope = PinnedTabScope::kSpace;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"("space")", Member(LastPost(), "pin_scope")));
  actions_.pin_scope = PinnedTabScope::kApp;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"("app")", Member(LastPost(), "pin_scope")));
}

// The page's confirmed change reaches the actions from a later task with the
// Space selected in the pane; the state that follows carries the new scope
// and the answer, which only that one state carries.
TEST_F(SettingsWindowTest, APinScopeRequestIsAnsweredInTheNextStateOnly) {
  const ShellId shell = Up();
  const size_t before = host_.posts.size();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_pin_scope","text":"space","space_id":"space-2"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"pin_scope:0:space-2"});
  ASSERT_GT(host_.posts.size(), before);
  EXPECT_TRUE(JsonEq(R"("space")", Member(LastPost(), "pin_scope")));
  EXPECT_TRUE(JsonEq(R"("changed")", Member(LastPost(), "pin_scope_result")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "pin_scope_result"), "(absent)");
}

// Every outcome is answered, so that the page ends its wait: the scope it
// had ("already that scope" opens nothing), a store that is not open, a
// failed write (the scope stays), a change the core held back.
TEST_F(SettingsWindowTest, EveryPinScopeOutcomeIsAnswered) {
  const ShellId shell = Up();
  const std::pair<PinScopeChange, const char*> cases[] = {
      {PinScopeChange::kUnchanged, R"("unchanged")"},
      {PinScopeChange::kUnavailable, R"("unavailable")"},
      {PinScopeChange::kFailed, R"("failed")"},
      {PinScopeChange::kBlocked, R"("blocked")"}};
  for (const auto& [result, text] : cases) {
    actions_.pin_result = result;
    window_.OnPageMessage(
        shell, R"({"v":1,"type":"set_pin_scope","text":"app","space_id":"s"})");
    host_.RunTasks();
    EXPECT_TRUE(JsonEq(text, Member(LastPost(), "pin_scope_result")))
        << LastPost();
    EXPECT_TRUE(JsonEq(R"("profile")", Member(LastPost(), "pin_scope")));
  }
}

// Without actions (no client behind the window) the request is still
// answered, so that the page's picker does not wait for good.
TEST_F(SettingsWindowTest,
       APinScopeRequestWithoutActionsIsAnsweredUnavailable) {
  SettingsWindow bare(&host_);
  bare.Open();
  bare.OnPageReady(bare.shell());
  bare.OnPageMessage(
      bare.shell(),
      R"({"v":1,"type":"set_pin_scope","text":"app","space_id":"s"})");
  host_.RunTasks();
  EXPECT_TRUE(
      JsonEq(R"("unavailable")", Member(LastPost(), "pin_scope_result")))
      << LastPost();
  bare.Close();
}

TEST_F(SettingsWindowTest, APinScopeRequestOfAnUnknownScopeIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_pin_scope","text":"window","space_id":"s"})");
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_pin_scope","text":"app","space_id":"s"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// A change of the Spaces ends in Refresh, which sends the whole state again.
TEST_F(SettingsWindowTest, RefreshSendsTheSpacesAgain) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  Up();
  actions_.spaces.push_back(StoredSpace("space-2", "Work", "Default"));
  window_.Refresh();
  EXPECT_EQ(SpaceFlags("deletable"),
            (std::vector<std::string>{R"("default-space"=true)",
                                      R"("space-2"=true)"}))
      << LastPost();
  EXPECT_EQ(SpaceFlags("name"),
            (std::vector<std::string>{R"("default-space"="Home")",
                                      R"("space-2"="Work")"}));
}

// The page asks for a profile with the name it typed; the
// client's actions decide (name rule, framework). It runs from a later task.
TEST_F(SettingsWindowTest, AProfileCreateRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_profile_create","text":"  Work "})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"create_profile:  Work "});
}

TEST_F(SettingsWindowTest, AProfileCreateRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(window_.shell() + 99,
                        R"({"v":1,"type":"set_profile_create","text":"Work"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The page selects the new row from the one state that names it; the next
// state does not, so the user's own later choice stays.
TEST_F(SettingsWindowTest, TheCreatedProfileIsNamedInOneStateOnly) {
  Up();
  actions_.profiles.push_back({"Profile 1", "Work", true, false, 0});
  window_.ProfileCreated("Profile 1");
  EXPECT_TRUE(JsonEq(R"("Profile 1")", Member(LastPost(), "created")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "created"), "(absent)") << LastPost();
}

// The page asks to rename a Space; the actions decide
// (the name as typed), from a later task.
TEST_F(SettingsWindowTest, ASpaceRenameRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_space_rename","space_id":"space-2","text":" New "})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"rename_space:space-2: New "});
}

TEST_F(SettingsWindowTest, ASpaceRenameRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_space_rename","space_id":"space-2","text":"New"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The page asks to delete a Space; the actions decide
// (the client's rule), from a later task.
TEST_F(SettingsWindowTest, ASpaceDeleteRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_space_delete","space_id":"space-2"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"delete_space:space-2"});
}

TEST_F(SettingsWindowTest, ASpaceDeleteRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_space_delete","space_id":"space-2"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The page asks for a new Space; the actions decide, and
// the answer comes back in the state, named by the page's request.
constexpr char kCreateJson[] =
    R"({"v":1,"type":"set_space_create","text":"Work","profile_id":"P 1","icon":"phi:phi-icon-mail","theme":"mint","color":"#8AE25A","request":"req-1"})";

TEST_F(SettingsWindowTest, ASpaceCreateRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kCreateJson);
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{
                "create_space:Work:P 1:phi:phi-icon-mail:mint:#8AE25A"});
}

TEST_F(SettingsWindowTest, AMadeSpaceIsAnsweredOkInTheNextStatesToo) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kCreateJson);
  host_.RunTasks();
  EXPECT_TRUE(JsonEq(R"({"request":"req-1","ok":true})",
                     Member(LastPost(), "space_create")))
      << LastPost();
  // Any later state still says so (no one-shot field to lose).
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_new_tab","text":"ntp"})");
  host_.RunTasks();
  EXPECT_TRUE(JsonEq(R"({"request":"req-1","ok":true})",
                     Member(LastPost(), "space_create")));
}

TEST_F(SettingsWindowTest, ARefusedSpaceIsAnsweredNotOkAndTheNextOneReplaces) {
  const ShellId shell = Up();
  actions_.create_succeeds = false;
  window_.OnPageMessage(shell, kCreateJson);
  host_.RunTasks();
  EXPECT_TRUE(JsonEq(R"({"request":"req-1","ok":false})",
                     Member(LastPost(), "space_create")))
      << LastPost();
  actions_.create_succeeds = true;
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P 1","icon":"i","theme":"mint","color":"#8AE25A","request":"req-2"})");
  host_.RunTasks();
  EXPECT_EQ(LastPost().find("req-1"), std::string::npos) << LastPost();
  EXPECT_TRUE(JsonEq(R"({"request":"req-2","ok":true})",
                     Member(LastPost(), "space_create")));
}

TEST_F(SettingsWindowTest, ASpaceCreateRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(window_.shell() + 99, kCreateJson);
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The page asks to rename a profile; the actions decide.
TEST_F(SettingsWindowTest, AProfileRenameRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_profile_rename","profile_id":"P 1","text":" New "})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"rename_profile:P 1: New "});
}

TEST_F(SettingsWindowTest, AProfileRenameRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_profile_rename","profile_id":"P 1","text":"New"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, ARenameFailureIsNamedInOneStateOnly) {
  Up();
  window_.RenameFailed();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "rename_failed")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "rename_failed"), "(absent)") << LastPost();
}

// The flag is set by the message itself, with no task between: a chord the
// shell took is delivered from the next task and must find it.
TEST_F(SettingsWindowTest, RecordingIsSetByTheMessageItself) {
  const ShellId shell = Up();
  EXPECT_FALSE(window_.recording());
  window_.OnPageMessage(shell + 99, kRecordingOn);
  EXPECT_FALSE(window_.recording());
  window_.OnPageMessage(shell, kRecordingOn);
  EXPECT_TRUE(window_.recording());
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_shortcut_recording","text":"maybe"})");
  EXPECT_TRUE(window_.recording());
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_shortcut_recording","text":"off"})");
  EXPECT_FALSE(window_.recording());
}

TEST_F(SettingsWindowTest, RecordingEndsWithThePageAndTheWindow) {
  ShellId shell = Up();
  window_.OnPageMessage(shell, kRecordingOn);
  window_.OnPageReady(shell);  // A reloaded page is not recording.
  EXPECT_FALSE(window_.recording());
  window_.OnPageMessage(shell, kRecordingOn);
  window_.Close();
  EXPECT_FALSE(window_.recording());
  shell = Up();
  window_.OnPageMessage(shell, kRecordingOn);
  ASSERT_TRUE(window_.recording());
  window_.OnShellClosed(shell);
  EXPECT_FALSE(window_.recording());
}

TEST_F(SettingsWindowTest, ATakenShortcutKeyIsInOneStateOnly) {
  Up();
  window_.ShortcutKeyTaken({84, phi_framework::kShellKeyCtrl});
  EXPECT_TRUE(JsonEq(R"({"vk":84,"ctrl":true,"shift":false,"alt":false})",
                     Member(LastPost(), "shortcut_key")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "shortcut_key"), "(absent)") << LastPost();
}

TEST_F(SettingsWindowTest, AShortcutSaveFailureIsNamedInOneStateOnly) {
  Up();
  window_.ShortcutSaveFailed();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "shortcut_save_failed")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "shortcut_save_failed"), "(absent)");
}

TEST_F(SettingsWindowTest, AShortcutChangeReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_shortcut","command_id":34014,)"
             R"("key":{"vk":120,"ctrl":true,"shift":false,"alt":false}})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_shortcut","command_id":40010,"key":null})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_shortcut_reset","command_id":34014})");
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  EXPECT_EQ(
      actions_.calls,
      (std::vector<std::string>{
          "shortcut:34014:120/" + std::to_string(phi_framework::kShellKeyCtrl),
          "shortcut:40010:disabled", "shortcut:34014:default"}));
}

// The page asks to delete a profile; the actions decide.
TEST_F(SettingsWindowTest, AProfileDeleteRequestReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_profile_delete","profile_id":"P 1"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"delete_profile:P 1"});
}

TEST_F(SettingsWindowTest, AProfileDeleteRequestFromAnotherShellIsDropped) {
  Up();
  window_.OnPageMessage(
      window_.shell() + 99,
      R"({"v":1,"type":"set_profile_delete","profile_id":"P 1"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, ADeleteFailureIsNamedInOneStateOnly) {
  Up();
  window_.DeleteFailed(SettingsView::DeleteFailure::kInUse);
  EXPECT_TRUE(JsonEq(R"("in_use")", Member(LastPost(), "delete_failed")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "delete_failed"), "(absent)") << LastPost();
  window_.DeleteFailed(SettingsView::DeleteFailure::kUnknown);
  EXPECT_TRUE(JsonEq(R"("unknown")", Member(LastPost(), "delete_failed")))
      << LastPost();
}

// Developer mode, the agents' switch and "Profiles agents can
// use" (Windows phi_settings_window.cc:1939-1947, :4016-4075).
TEST_F(SettingsWindowTest, TheStateCarriesTheDeveloperSwitchesOffByDefault) {
  Up();
  const std::string json = LastPost();
  EXPECT_EQ(Member(json, "developer_mode"), "(absent)") << json;
  EXPECT_EQ(Member(json, "agent_access"), "(absent)") << json;
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","allowed":true}])",
                     Member(json, "agent_profiles")))
      << json;
}

TEST_F(SettingsWindowTest, TheStateCarriesTheSwitchesAndTheProfilesNotAllowed) {
  actions_.developer_mode = true;
  actions_.agent_access = true;
  actions_.profiles = {{"Default", "Person 1", true, true, 1},
                       {"Profile 1", "Work", true, false, 0},
                       {"Profile 2", "Play", true, false, 0}};
  // "Gone" is a profile that no longer exists: kept by the store, not shown.
  actions_.disallowed = {"Profile 1", "Gone"};
  Up();
  const std::string json = LastPost();
  EXPECT_TRUE(JsonEq(R"(true)", Member(json, "developer_mode"))) << json;
  EXPECT_TRUE(JsonEq(R"(true)", Member(json, "agent_access"))) << json;
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","allowed":true},)"
                     R"({"id":"Profile 1","name":"Work","allowed":false},)"
                     R"({"id":"Profile 2","name":"Play","allowed":true}])",
                     Member(json, "agent_profiles")))
      << json;
  EXPECT_EQ(json.find("Gone"), std::string::npos) << json;
}

// "Double-click to close tabs" (Mac
// AdvancedSettingsView.swift:107-128): left out of the state while off.
TEST_F(SettingsWindowTest, TheStateCarriesTheDoubleClickSwitchOnlyWhileOn) {
  Up();
  EXPECT_EQ(Member(LastPost(), "double_click_close"), "(absent)") << LastPost();
  actions_.double_click_close = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "double_click_close")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheDoubleClickSwitchReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_double_click_close","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_double_click_close","text":"off"})");
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"double_click:on", "double_click:off"}),
            actions_.calls);
}

// "Group tabs opened from links" (Mac
// AdvancedSettingsView.swift:160-174): left out of the state while off.
TEST_F(SettingsWindowTest, TheStateCarriesTheGroupLinksSwitchOnlyWhileOn) {
  Up();
  EXPECT_EQ(Member(LastPost(), "group_tabs_from_links"), "(absent)")
      << LastPost();
  actions_.group_from_links = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "group_tabs_from_links")))
      << LastPost();
}

// "Restore last session", on by default, so the state
// names it only while off.
TEST_F(SettingsWindowTest, TheStateCarriesTheRestoreSwitchOnlyWhileOff) {
  Up();
  EXPECT_EQ(Member(LastPost(), "restore_last_session"), "(absent)")
      << LastPost();
  actions_.restore_last_session = false;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "restore_last_session")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheRestoreSwitchReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_restore_last_session","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_restore_last_session","text":"maybe"})");
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"restore:off"}), actions_.calls);
}

TEST_F(SettingsWindowTest, TheGroupLinksSwitchReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_group_tabs_from_links","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_group_tabs_from_links","text":"off"})");
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"group_links:on", "group_links:off"}),
            actions_.calls);
}

TEST_F(SettingsWindowTest, AGroupLinksSwitchWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_group_tabs_from_links","text":"maybe"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, ADoubleClickSwitchWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_double_click_close","text":"maybe"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Open new tabs", left out at Mac's default (bottom).
TEST_F(SettingsWindowTest, TheStateCarriesNewTabsAtTopWhenTrue) {
  Up();
  EXPECT_EQ(Member(LastPost(), "new_tabs_at_top"), "(absent)") << LastPost();
  actions_.new_tabs_at_top = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "new_tabs_at_top")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheNewTabsAtTopChoiceReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_new_tabs_at_top","text":"on"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_new_tabs_at_top","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{"new_tabs_at_top:on", "new_tabs_at_top:off"}),
      actions_.calls);
}

TEST_F(SettingsWindowTest, ANewTabsAtTopChoiceWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_new_tabs_at_top","text":"top"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Always show full URL" is shown while on, and a press reaches
// the actions from a later task; any other text is dropped.
TEST_F(SettingsWindowTest, TheAlwaysShowFullUrlSwitchIsShownAndTaken) {
  const ShellId shell = Up();
  EXPECT_EQ(Member(LastPost(), "always_show_url_path"), "(absent)")
      << LastPost();
  actions_.always_show_url_path = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "always_show_url_path")))
      << LastPost();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_always_show_url_path","text":"maybe"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_always_show_url_path","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"url_path:off"}), actions_.calls);
}

// Left out at Mac's defaults (open off, unloaded on).
TEST_F(SettingsWindowTest,
       TheStateCarriesTheTabIndicatorSwitchesOffTheirDefaults) {
  Up();
  EXPECT_EQ(Member(LastPost(), "open_tab_indicators"), "(absent)")
      << LastPost();
  EXPECT_EQ(Member(LastPost(), "unloaded_tab_indicators"), "(absent)")
      << LastPost();
  actions_.open_indicators = true;
  actions_.unloaded_indicators = false;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "open_tab_indicators")))
      << LastPost();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "unloaded_tab_indicators")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheTabIndicatorSwitchesReachTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_open_tab_indicators","text":"on"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_unloaded_tab_indicators","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"open_indicators:on",
                                      "unloaded_indicators:off"}),
            actions_.calls);
}

TEST_F(SettingsWindowTest, ATabIndicatorSwitchWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_open_tab_indicators","text":"maybe"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_unloaded_tab_indicators"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Layout mode" (Mac GeneralSettingView.swift:162-173): the
// state names the mode, left out while Performance; a card's message reaches
// the actions from a task; any text but Mac's two raw values is dropped
// (Comfortable is not built).
TEST_F(SettingsWindowTest, TheStateCarriesTheLayoutModeWhenBalanced) {
  Up();
  EXPECT_EQ(Member(LastPost(), "layout_mode"), "(absent)") << LastPost();
  actions_.layout_mode = LayoutMode::kBalanced;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"("balanced")", Member(LastPost(), "layout_mode")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheLayoutModeChoiceReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_layout_mode","text":"balanced"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_layout_mode","text":"performance"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"layout_mode:balanced",
                                      "layout_mode:performance"}),
            actions_.calls);
}

TEST_F(SettingsWindowTest, ALayoutModeChoiceWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_layout_mode","text":"comfortable"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_layout_mode","text":"Balanced"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Enable Peek View" and "Peek panel size": left out of the state while at
// Mac's defaults (on, Large); the messages reach the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesThePeekSettingsOffTheirDefaults) {
  Up();
  EXPECT_EQ(Member(LastPost(), "peek_view"), "(absent)") << LastPost();
  EXPECT_EQ(Member(LastPost(), "peek_panel_size"), "(absent)") << LastPost();
  actions_.peek_view = false;
  actions_.peek_size = "small";
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "peek_view")))
      << LastPost();
  EXPECT_TRUE(JsonEq(R"("small")", Member(LastPost(), "peek_panel_size")))
      << LastPost();
}

TEST_F(SettingsWindowTest, ThePeekSettingsReachTheActionsFromATask) {
  const auto shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_peek_view","text":"off"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_peek_panel_size","text":"medium"})");
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"peek_view:off", "peek_size:medium"}));
}

TEST_F(SettingsWindowTest, APeekSettingWithAnotherTextIsDropped) {
  const auto shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_peek_view","text":"no"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_peek_panel_size","text":"huge"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Automatically peek from pinned tabs and bookmarks" (default on) and "Also
// peek links to the same site" (default off), Mac PhiPreferences.swift:
// 245-248: left out of the state at those defaults; the messages reach the
// actions from a task, any other text is dropped.
TEST_F(SettingsWindowTest, TheStateCarriesTheAutomaticPeekSwitchesOffDefault) {
  Up();
  EXPECT_EQ(Member(LastPost(), "auto_peek_view"), "(absent)") << LastPost();
  EXPECT_EQ(Member(LastPost(), "auto_peek_same_site"), "(absent)")
      << LastPost();
  actions_.auto_peek_view = false;
  actions_.auto_peek_same_site = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "auto_peek_view")))
      << LastPost();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "auto_peek_same_site")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheAutomaticPeekSwitchesReachTheActionsFromATask) {
  const auto shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_auto_peek_view","text":"off"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_auto_peek_same_site","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"auto_peek_view:off",
                                      "auto_peek_same_site:on"}));
}

TEST_F(SettingsWindowTest, AnAutomaticPeekSwitchWithAnotherTextIsDropped) {
  const auto shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_auto_peek_view","text":"no"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_auto_peek_same_site","text":"yes"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The state carries the stored value, left out
// while on (Mac default), and the message reaches the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesKeepPinnedTabsLoadedWhileOff) {
  Up();
  EXPECT_EQ(Member(LastPost(), "keep_pinned_tabs_loaded"), "(absent)")
      << LastPost();
  actions_.keep_pinned_loaded = false;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "keep_pinned_tabs_loaded")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheKeepPinnedTabsLoadedSwitchReachesTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"keep_pinned_loaded:off"}),
            actions_.calls);
}

// The state carries the stored value, left out while on (Mac default), and the
// message reaches the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesAutoPictureInPictureWhileOff) {
  Up();
  EXPECT_EQ(Member(LastPost(), "auto_picture_in_picture"), "(absent)")
      << LastPost();
  actions_.auto_pip = false;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(false)", Member(LastPost(), "auto_picture_in_picture")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheAutoPictureInPictureSwitchReachesTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_auto_picture_in_picture","text":"off"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"auto_pip:off"}), actions_.calls);
}

TEST_F(SettingsWindowTest, AnAutoPictureInPictureWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_auto_picture_in_picture","text":"parked"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, AKeepPinnedTabsLoadedWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"no"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Show operated pages exactly as rendered" in the state, left
// out while off (Mac default, PhiPreferences.swift:617-623), and its message
// reaches the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesTheUnstyledOperatingPageWhileOn) {
  Up();
  EXPECT_EQ(Member(LastPost(), "unstyled_operating_page"), "(absent)")
      << LastPost();
  actions_.unstyled_page = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "unstyled_operating_page")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheUnstyledOperatingPageSwitchReachesTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_unstyled_operating_page","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"unstyled_page:on"}), actions_.calls);
}

TEST_F(SettingsWindowTest, AnUnstyledOperatingPageWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_unstyled_operating_page","text":"no"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// "Allow agents to operate your Spaces" in the state, left out
// while off, and its message reaches the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesTheUserSpaceOperationsWhileOn) {
  Up();
  EXPECT_EQ(Member(LastPost(), "user_space_operations"), "(absent)")
      << LastPost();
  actions_.user_space_operations = true;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"(true)", Member(LastPost(), "user_space_operations")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheUserSpaceOperationsSwitchReachesTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_user_space_operations","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"user_spaces:on"}), actions_.calls);
}

TEST_F(SettingsWindowTest, AUserSpaceOperationsWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_user_space_operations","text":"yes"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// The default-browser card: the state carries what the client
// has read (Mac DefaultBrowserViewModel, AccountSettingViewController.swift:
// 370-429), and both messages reach the actions from a task.
TEST_F(SettingsWindowTest, TheStateCarriesTheDefaultBrowserOnceRead) {
  Up();
  EXPECT_EQ(Member(LastPost(), "default_browser"), "(absent)") << LastPost();
  const std::pair<DefaultBrowserState, const char*> kCases[] = {
      {DefaultBrowserState::kDefault, "default"},
      {DefaultBrowserState::kNotDefault, "not_default"},
      {DefaultBrowserState::kCannotSet, "cannot_set"}};
  for (const auto& [state, text] : kCases) {
    actions_.default_browser = state;
    window_.Refresh();
    EXPECT_TRUE(JsonEq(std::string("\"") + text + "\"",
                       Member(LastPost(), "default_browser")))
        << LastPost();
  }
}

TEST_F(SettingsWindowTest, TheDefaultBrowserMessagesReachTheActions) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_default_browser_check"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_default_browser"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"default_browser:check",
                                      "default_browser:request"}),
            actions_.calls);
}

// "Color appearance" in the state ("light" or "dark",
// left out at Mac's default System) and its message (Mac
// GeneralSettingView.swift:211-225; choices ThemeManager.swift:20-35).
TEST_F(SettingsWindowTest, TheStateCarriesTheAppearanceOffSystem) {
  Up();
  EXPECT_EQ(Member(LastPost(), "appearance"), "(absent)") << LastPost();
  actions_.appearance = 1;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"("light")", Member(LastPost(), "appearance")))
      << LastPost();
  actions_.appearance = 2;
  window_.Refresh();
  EXPECT_TRUE(JsonEq(R"("dark")", Member(LastPost(), "appearance")))
      << LastPost();
}

TEST_F(SettingsWindowTest, TheAppearanceReachesTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_appearance","text":"dark"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_appearance","text":"light"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_appearance","text":"system"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"appearance:2", "appearance:1",
                                      "appearance:0"}),
            actions_.calls);
}

TEST_F(SettingsWindowTest, AnAppearanceWithAnotherTextIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_appearance","text":"Dark"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_appearance","text":2})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_appearance"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, NoProfileMeansAnEmptyAgentList) {
  actions_.profiles.clear();
  Up();
  EXPECT_TRUE(JsonEq(R"([])", Member(LastPost(), "agent_profiles")));
}

TEST_F(SettingsWindowTest, TheDeveloperSwitchesReachTheActionsFromATask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_developer_mode","text":"on"})");
  EXPECT_TRUE(actions_.calls.empty());  // A later task, not the callback.
  host_.RunTasks();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_agent_access","text":"on"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_agent_profile","profile_id":"Default",)"
             R"("text":"off"})");
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"developer:on", "agents:on",
                                      "agent_profile:Default:off"}),
            actions_.calls);
}

TEST_F(SettingsWindowTest, ADeveloperSwitchValueOtherThanOnOrOffIsDropped) {
  const ShellId shell = Up();
  actions_.developer_mode = true;
  for (const char* text : {"", "true", "ON", "1"}) {
    window_.OnPageMessage(
        shell, (std::string(R"({"v":1,"type":"set_developer_mode","text":")") +
                text + "\"}")
                   .c_str());
    window_.OnPageMessage(
        shell, (std::string(R"({"v":1,"type":"set_agent_access","text":")") +
                text + "\"}")
                   .c_str());
    window_.OnPageMessage(shell,
                          (std::string(R"({"v":1,"type":"set_agent_profile",)"
                                       R"("profile_id":"Default","text":")") +
                           text + "\"}")
                              .c_str());
  }
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, TheAgentSwitchCannotBeTurnedOnWithoutDeveloperMode) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_agent_access","text":"on"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  // Off is always taken.
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_agent_access","text":"off"})");
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"agents:off"}, actions_.calls);
}

TEST_F(SettingsWindowTest, AnAgentProfileTheListDoesNotHaveIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_agent_profile","profile_id":"Nope",)"
             R"("text":"off"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, ADeveloperRequestFromAnotherShellIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell + 100,
                        R"({"v":1,"type":"set_developer_mode","text":"on"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, OpeningAgainRaisesTheOneWindow) {
  window_.Open();
  const ShellId shell = window_.shell();
  window_.Open();
  EXPECT_EQ(host_.create_calls, 1);
  EXPECT_EQ(window_.shell(), shell);
  EXPECT_EQ(host_.shows, (std::vector<ShellId>{shell, shell}));
  EXPECT_TRUE(host_.last_activate);
}

// The window has no Browser: its page is what takes the keyboard (rule 24),
// so Escape and the page's buttons work without a click first.
TEST_F(SettingsWindowTest, ThePageGetsTheKeyboardWhenReadyAndWhenRaised) {
  auto focuses = [this] {
    return std::count(host_.focus_log.begin(), host_.focus_log.end(),
                      std::string("shell-page"));
  };
  window_.Open();
  EXPECT_EQ(focuses(), 0) << "before the page is ready there is none";
  window_.OnPageReady(window_.shell());
  EXPECT_EQ(focuses(), 1);
  window_.Open();
  EXPECT_EQ(focuses(), 2);
}

TEST_F(SettingsWindowTest, NothingOpensWhenTheHostCannotMakeAShell) {
  host_.create_succeeds = false;
  testing::internal::CaptureStderr();
  window_.Open();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(window_.shell(), 0);
  EXPECT_TRUE(host_.shows.empty());
  EXPECT_NE(log.find("[PhiClient]"), std::string::npos) << log;
}

TEST_F(SettingsWindowTest, TheReadyPageGetsTheAccount) {
  Up();
  EXPECT_TRUE(JsonEq(R"("signedIn")", Member(LastPost(), "account")));
  actions_.signed_in = false;
  window_.OnPageReady(window_.shell());  // A reload.
  EXPECT_TRUE(JsonEq(R"("guest")", Member(LastPost(), "account")));
}

TEST_F(SettingsWindowTest, NothingIsPostedBeforeThePageIsReady) {
  window_.Open();
  window_.Refresh();
  EXPECT_TRUE(host_.posts.empty());
}

// --- The General pane -----------------------------------------------------

TEST_F(SettingsWindowTest, TheStateCarriesTheNewTabBehaviourAndTheEngines) {
  actions_.omnibox = true;
  Up();
  EXPECT_TRUE(JsonEq(R"("omnibox")", Member(LastPost(), "new_tab")));
  EXPECT_TRUE(JsonEq(R"([{"keyword":"google.com","name":"Google"},)"
                     R"({"keyword":"bing.com","name":"Bing"}])",
                     Member(LastPost(), "engines")));
  EXPECT_TRUE(JsonEq(R"("google.com")", Member(LastPost(), "engine")));
}

TEST_F(SettingsWindowTest, TheNewTabChoiceIsAppliedAndShown) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_new_tab","text":"omnibox"})");
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"new_tab:omnibox"});
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_new_tab","text":"ntp"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_new_tab","text":"tab"})");
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"new_tab:omnibox", "new_tab:ntp"}));
}

TEST_F(SettingsWindowTest, AnEngineOfTheListIsSetAndTheStateSentAgain) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_engine","profile_id":"Default","text":"bing.com"})");
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"engine:Default:bing.com"});
  EXPECT_TRUE(JsonEq(R"("bing.com")", Member(LastPost(), "engine")));
}

TEST_F(SettingsWindowTest, AFailedSetShowsTheOldEngineAgain) {
  // Mac ProfileDetailSettingsView.swift:337-350: back to the old value.
  actions_.engine_set_succeeds = false;
  const ShellId shell = Up();
  host_.posts.clear();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_engine","profile_id":"Default","text":"bing.com"})");
  host_.RunTasks();
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_TRUE(JsonEq(R"("google.com")", Member(LastPost(), "engine")));
}

TEST_F(SettingsWindowTest, AnEngineNotInTheListIsNotSet) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell,
      R"({"v":1,"type":"set_engine","profile_id":"Default","text":"evil.com"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, OnlyTheThreeDataPagesOpen) {
  const ShellId shell = Up();
  for (const char* page :
       {"privacy", "notifications", "clearBrowserData", "passwords", ""}) {
    window_.OnPageMessage(shell, OpenPage("Default", page).c_str());
  }
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{
                "open:Default:chrome://settings/privacy",
                "open:Default:chrome://settings/content/notifications",
                "open:Default:chrome://settings/clearBrowserData"}));
}

// The request names the profile, and the page's disabled
// rows are not the guard (Mac ProfileDetailSettingsView.swift:283-285).
TEST_F(SettingsWindowTest, APageIsOpenedOnlyForAListedProfileThatASpaceUses) {
  actions_.profiles.push_back({"Profile 1", "Work", true, false, 0});
  const ShellId shell = Up();
  for (const char* id : {"Profile 1", "Profile 9", ""}) {
    window_.OnPageMessage(shell, OpenPage(id, "privacy").c_str());
  }
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_open","text":"privacy"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  actions_.profiles[1].space_count = 1;
  window_.OnPageMessage(shell, OpenPage("Profile 1", "privacy").c_str());
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{
                                "open:Profile 1:chrome://settings/privacy"});
}

// Advanced "Additional browser settings" (Mac AdvancedSettingsView.swift:
// 404-410): Chromium's settings root, in the profile of the Space the window
// used last shows, with the same guard as the three rows.
TEST_F(SettingsWindowTest,
       TheSettingsRootOpensInTheProfileOfTheWindowUsedLast) {
  actions_.profiles.push_back({"Profile 1", "Work", true, false, 1});
  actions_.profile = "Profile 1";
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_open_settings"})");
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"open:Profile 1:chrome://settings"});
}

TEST_F(SettingsWindowTest, TheSettingsRootOpensNothingWithoutASpace) {
  actions_.profiles[0].space_count = 0;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_open_settings"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, TheLastSpaceGoneBeforeTheTaskOpensNothing) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, OpenPage("Default", "privacy").c_str());
  actions_.profiles[0].space_count = 0;
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// --- Each profile's settings ------------------------------------------------

class ProfileSettingsTest : public SettingsWindowTest {
 protected:
  ProfileSettingsTest() {
    actions_.profiles.push_back({"Profile 1", "Work", true, false, 0});
  }
  void Post(ShellId shell, const std::string& json) {
    window_.OnPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  static std::string Show(const std::string& id) {
    return R"({"v":1,"type":"set_profile_show","profile_id":")" + id + "\"}";
  }
  static std::string Engine(const std::string& id) {
    return R"({"v":1,"type":"set_engine","profile_id":")" + id +
           R"(","text":"google.com"})";
  }
  static std::string Folder(const std::string& id) {
    return R"({"v":1,"type":"set_folder","profile_id":")" + id + "\"}";
  }
  // The last state's member `key` is `value` (JSON text).
  testing::AssertionResult Posted(std::string_view key,
                                  std::string_view value) const {
    return JsonEq(value, Member(LastPost(), key));
  }
};

TEST_F(ProfileSettingsTest, UntilThePageSaysTheSettingsAreTheLastWindows) {
  Up();
  EXPECT_TRUE(Posted("settings_profile", R"("Default")")) << LastPost();
  // Nothing else is asked about: reading a profile loads it.
  EXPECT_EQ(actions_.reads, std::vector<std::string>{"Default"});
}

TEST_F(ProfileSettingsTest, ShowingAProfileSendsThatProfilesSettings) {
  const ShellId shell = Up();
  Post(shell, Show("Profile 1"));
  EXPECT_TRUE(Posted("settings_profile", R"("Profile 1")")) << LastPost();
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
  EXPECT_TRUE(Posted("download_dir", R"("/other")")) << LastPost();
  // The next state, of anything, still is that profile's.
  window_.Refresh();
  EXPECT_TRUE(Posted("settings_profile", R"("Profile 1")")) << LastPost();
}

TEST_F(ProfileSettingsTest, AProfileNotInTheListIsNotShown) {
  const ShellId shell = Up();
  host_.RunTasks();
  actions_.reads.clear();
  Post(shell, Show("Profile 9"));
  EXPECT_TRUE(actions_.reads.empty());
  EXPECT_EQ(LastPost().find("Profile 9"), std::string::npos) << LastPost();
}

TEST_F(ProfileSettingsTest, AProfileThatIsNotLoadedIsMarkedLoading) {
  actions_.other_unloaded = true;
  const ShellId shell = Up();
  EXPECT_EQ(Member(LastPost(), "settings_loading"), "(absent)") << LastPost();
  Post(shell, Show("Profile 1"));
  EXPECT_TRUE(Posted("settings_loading", R"(true)")) << LastPost();
  actions_.other_unloaded = false;  // It loaded (OnProfileLoaded refreshes).
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "settings_loading"), "(absent)") << LastPost();
}

TEST_F(ProfileSettingsTest, AShownProfileThatIsGoneGivesWayToTheLastWindows) {
  const ShellId shell = Up();
  Post(shell, Show("Profile 1"));
  actions_.profiles.pop_back();
  window_.Refresh();
  EXPECT_TRUE(Posted("settings_profile", R"("Default")")) << LastPost();
}

TEST_F(ProfileSettingsTest, AClosedWindowForgetsWhatItShowed) {
  const ShellId shell = Up();
  Post(shell, Show("Profile 1"));
  window_.Close();
  Up();
  EXPECT_TRUE(Posted("settings_profile", R"("Default")")) << LastPost();
}

TEST_F(ProfileSettingsTest, AnEngineIsSetInTheProfileNamed) {
  const ShellId shell = Up();
  Post(shell, Show("Profile 1"));
  Post(shell, Engine("Profile 1"));
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"engine:Profile 1:google.com"});
  EXPECT_EQ(actions_.engine, "google.com") << "the other is untouched";
}

TEST_F(ProfileSettingsTest, AProfileNotInTheListTakesNoRequest) {
  const ShellId shell = Up();
  Post(shell, Engine("Profile 9"));
  Post(shell, Folder("Profile 9"));
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(host_.folder_asks.empty());
}

TEST_F(ProfileSettingsTest, TheFolderDialogIsTheNamedProfiles) {
  const ShellId shell = Up();
  Post(shell, Folder("Profile 1"));
  ASSERT_EQ(host_.folder_asks.size(), 1u);
  EXPECT_EQ(host_.folder_asks[0].start_folder, "/other");
  window_.OnFolderChosen(shell, "/tmp/work");
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"download:Profile 1:/tmp/work"});
  EXPECT_EQ(actions_.download_dir, "/home/u/Downloads");
}

TEST_F(ProfileSettingsTest, AFolderForAProfileDeletedMeanwhileIsDropped) {
  const ShellId shell = Up();
  Post(shell, Folder("Profile 1"));
  actions_.profiles.pop_back();
  window_.OnFolderChosen(shell, "/tmp/work");
  EXPECT_TRUE(actions_.calls.empty());
}

// The framework answers for a profile whose engine service is not loaded yet
// with the country's engines and the fallback as default, and says nothing
// when the service has loaded (phi_framework_impl.cc:3261-3283; the header,
// phi_framework_api.h:975-977, says empty). So a card is read twice more
// after its first data (Windows polls at 700 ms,
// phi_settings_window.cc:3203-3207).
class SettingsRereadTest : public ProfileSettingsTest {
 protected:
  // The delayed tasks posted so far, which stay posted.
  std::vector<int32_t> Delays() const {
    std::vector<int32_t> delays;
    for (const FakeShellHost::Task& task : host_.tasks) {
      if (task.delay_ms > 0) {
        delays.push_back(task.delay_ms);
      }
    }
    return delays;
  }
  // Runs the one task of this delay, as the time passing would.
  void Elapse(int32_t delay_ms) {
    for (size_t i = 0; i < host_.tasks.size(); ++i) {
      if (host_.tasks[i].delay_ms == delay_ms) {
        const FakeShellHost::Task task = host_.tasks[i];
        host_.tasks.erase(host_.tasks.begin() + static_cast<ptrdiff_t>(i));
        task.fn(task.context);
        return;
      }
    }
    FAIL() << "no task of " << delay_ms << " ms";
  }
};

TEST_F(SettingsRereadTest, ACardsFirstDataIsReadTwiceMoreAndNoMore) {
  actions_.engine = "google.com";  // The fallback, until the service loads.
  Up();
  EXPECT_EQ(Delays(), (std::vector<int32_t>{700, 2500}));
  actions_.engine = "bing.com";  // It has loaded: the profile's own.
  Elapse(700);
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
  Elapse(2500);
  EXPECT_TRUE(Delays().empty()) << "no open-ended polling";
  window_.Refresh();
  EXPECT_TRUE(Delays().empty()) << "the same card's data is not new";
}

TEST_F(SettingsRereadTest, TheSecondReadCatchesALoadTheFirstWasTooEarlyFor) {
  Up();
  Elapse(700);
  actions_.engine = "bing.com";
  Elapse(2500);
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
}

TEST_F(SettingsRereadTest, ALoadingProfileIsReadAgainOnlyOnceItHasData) {
  actions_.other_unloaded = true;
  const ShellId shell = Up();
  host_.RunTasks();  // Default's re-reads, out of the way.
  Post(shell, Show("Profile 1"));
  EXPECT_TRUE(Delays().empty()) << "OnProfileLoaded says when it is there";
  actions_.other_unloaded = false;
  window_.Refresh();
  EXPECT_EQ(Delays(), (std::vector<int32_t>{700, 2500}));
}

TEST_F(SettingsRereadTest, ALateReadShowsWhatTheUserChangedMeanwhile) {
  const ShellId shell = Up();
  host_.RunTasks();
  window_.OnPageMessage(shell, Show("Profile 1").c_str());
  Elapse(0);  // The message's task; the re-reads are still to come.
  window_.OnPageMessage(shell, Engine("Profile 1").c_str());
  Elapse(0);
  EXPECT_EQ(actions_.other_engine, "google.com");
  actions_.calls.clear();
  Elapse(700);
  Elapse(2500);
  EXPECT_TRUE(Posted("settings_profile", R"("Profile 1")")) << LastPost();
  EXPECT_TRUE(Posted("engine", R"("google.com")")) << LastPost();
  EXPECT_TRUE(actions_.calls.empty()) << "a re-read writes nothing";
}

TEST_F(SettingsRereadTest, AReadForACardNoLongerShownSendsNothing) {
  const ShellId shell = Up();
  host_.RunTasks();
  Post(shell, Show("Profile 1"));
  window_.OnPageMessage(shell, Show("Default").c_str());
  // The task of the message, not the delayed ones.
  Elapse(0);
  const size_t posts = host_.posts.size();
  const std::vector<int32_t> delays = Delays();
  ASSERT_EQ(delays, (std::vector<int32_t>{700, 2500, 700, 2500}));
  Elapse(700);  // Profile 1's, posted first: its card is gone.
  EXPECT_EQ(host_.posts.size(), posts);
}

TEST_F(SettingsRereadTest, AReadOfAClosedWindowSendsNothing) {
  Up();
  window_.Close();
  const size_t posts = host_.posts.size();
  Elapse(700);
  Elapse(2500);
  EXPECT_EQ(host_.posts.size(), posts);
  Up();
  EXPECT_EQ(Delays(), (std::vector<int32_t>{700, 2500})) << "a new window";
}

// The framework refuses a set made before the profile's engine service has
// loaded (phi_framework_impl.cc SetDefaultSearchEngine: "Racing a first
// click; the next one will land"). The client tries it again at the card's
// two re-reads, showing the pick meanwhile (Mac sets the value first and
// goes back on a failure, ProfileDetailSettingsView.swift:336-348).
class SettingsRetryTest : public SettingsRereadTest {
 protected:
  // The window with Profile 1's card up, its re-reads still to come.
  ShellId ShowWork() {
    const ShellId shell = Up();
    host_.RunTasks();
    Message(shell, Show("Profile 1"));
    actions_.other_engine = "bing.com";
    window_.Refresh();
    actions_.calls.clear();
    return shell;
  }
  // A message of the page and its task, not the delayed ones.
  void Message(ShellId shell, const std::string& json) {
    window_.OnPageMessage(shell, json.c_str());
    Elapse(0);
  }
  static std::string Pick(const std::string& id, const std::string& keyword) {
    return R"({"v":1,"type":"set_engine","profile_id":")" + id +
           R"(","text":")" + keyword + "\"}";
  }
  static std::string Hide(const std::string& id) {
    return R"({"v":1,"type":"set_profile_hide","profile_id":")" + id + "\"}";
  }
};

TEST_F(SettingsRetryTest, ARefusedSetIsTriedAgainAtTheNextReadAndTakes) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  EXPECT_TRUE(Posted("engine", R"("google.com")"))
      << "the pick stays while it is tried: " << LastPost();
  Elapse(700);
  EXPECT_EQ(actions_.calls,
            (std::vector<std::string>{"engine:Profile 1:google.com",
                                      "engine:Profile 1:google.com"}));
  EXPECT_EQ(actions_.other_engine, "google.com");
  EXPECT_TRUE(Posted("engine", R"("google.com")")) << LastPost();
  Elapse(2500);
  EXPECT_EQ(actions_.calls.size(), 2u) << "taken: not tried again";
}

TEST_F(SettingsRetryTest, ASetRefusedEveryTimeGoesBackAfterTheLastRead) {
  const ShellId shell = ShowWork();
  actions_.engine_set_succeeds = false;
  Message(shell, Pick("Profile 1", "google.com"));
  Elapse(700);
  EXPECT_TRUE(Posted("engine", R"("google.com")")) << LastPost();
  Elapse(2500);
  EXPECT_EQ(actions_.calls.size(), 3u);
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
  EXPECT_TRUE(Delays().empty()) << "no further timer";
}

TEST_F(SettingsRetryTest, OnlyTheLaterOfTwoPicksIsTriedAgain) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 2;
  Message(shell, Pick("Profile 1", "google.com"));
  Message(shell, Pick("Profile 1", "bing.com"));
  actions_.calls.clear();
  Elapse(700);
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"engine:Profile 1:bing.com"});
}

TEST_F(SettingsRetryTest, APickThatTakesEndsTheEarlierRetry) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  Message(shell, Pick("Profile 1", "bing.com"));
  actions_.calls.clear();
  Elapse(700);
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_EQ(actions_.other_engine, "bing.com");
}

TEST_F(SettingsRetryTest, ARetryIsDroppedWhenAnotherProfileIsShown) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  actions_.calls.clear();
  Message(shell, Show("Default"));
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(Posted("engine", R"("google.com")"))
      << "Default's own: " << LastPost();
  // Back on it: its own engine, not the dropped pick.
  Message(shell, Show("Profile 1"));
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
}

TEST_F(SettingsRetryTest, ARetryIsDroppedWhenTheCardIsLeft) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  actions_.calls.clear();
  Message(shell, Hide("Profile 1"));
  Elapse(700);
  Elapse(2500);
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
}

TEST_F(SettingsRetryTest, ARetryIsDroppedWithTheWindow) {
  const ShellId shell = ShowWork();
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  actions_.calls.clear();
  window_.Close();
  Elapse(700);
  Elapse(2500);
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsRetryTest, AReadBetweenAPickAndItsTaskSendsNothing) {
  const ShellId shell = ShowWork();
  window_.OnPageMessage(shell, Pick("Profile 1", "google.com").c_str());
  const size_t posts = host_.posts.size();
  Elapse(700);  // Due before the pick's own task.
  EXPECT_EQ(host_.posts.size(), posts)
      << "the old engine would replace the pick: " << LastPost();
  actions_.engine_set_refusals = 1;
  Elapse(0);
  Elapse(2500);
  EXPECT_EQ(actions_.other_engine, "google.com");
}

TEST_F(SettingsRetryTest, ARefusalAfterTheReadsGoesBackAtOnce) {
  const ShellId shell = ShowWork();
  Elapse(700);
  Elapse(2500);
  actions_.engine_set_refusals = 1;
  Message(shell, Pick("Profile 1", "google.com"));
  EXPECT_TRUE(Posted("engine", R"("bing.com")")) << LastPost();
}

// --- "Archive tabs after" -------------------------------------------------

class ArchiveSettingsTest : public ProfileSettingsTest {
 protected:
  static std::string Archive(const std::string& id, const std::string& text) {
    return R"({"v":1,"type":"set_archive_after","profile_id":")" + id +
           R"(","text":")" + text + "\"}";
  }
};

TEST_F(ArchiveSettingsTest, TheStateCarriesTheCardProfilesSetting) {
  actions_.archive["Profile 1"] = 4320;
  const ShellId shell = Up();
  // Off, the Mac's default (TabArchiveRecord.swift:114).
  EXPECT_TRUE(Posted("archive_after", "0")) << LastPost();
  EXPECT_EQ(Member(LastPost(), "archive_error"), "(absent)") << LastPost();
  Post(shell, Show("Profile 1"));
  EXPECT_TRUE(Posted("archive_after", "4320")) << LastPost();
}

TEST_F(ArchiveSettingsTest, AnUnusableStoreSendsNoValueAndTheError) {
  // Mac TabArchiveSettingsView.swift:42, :58: no value, the row disabled and
  // the error shown.
  actions_.archive_usable = false;
  Up();
  EXPECT_EQ(Member(LastPost(), "archive_after"), "(absent)") << LastPost();
  EXPECT_TRUE(Posted("archive_error", R"(true)")) << LastPost();
}

TEST_F(ArchiveSettingsTest, AChoiceIsStoredForTheNamedProfileAndShown) {
  const ShellId shell = Up();
  Post(shell, Show("Profile 1"));
  Post(shell, Archive("Profile 1", "4320"));
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"archive:Profile 1:4320"});
  EXPECT_TRUE(Posted("archive_after", "4320")) << LastPost();
  EXPECT_EQ(actions_.archive.count("Default"), 0u) << "the other untouched";
}

TEST_F(ArchiveSettingsTest, OnlyTheOfferedIntervalsOfAListedProfileAreTaken) {
  const ShellId shell = Up();
  // Mac's developer-only values are not offered.
  for (const char* bad : {"-15", "1", "15", "60", "abc", "", "4320x", " 720"}) {
    Post(shell, Archive("Default", bad));
  }
  Post(shell, Archive("Profile 9", "720"));
  EXPECT_TRUE(actions_.calls.empty());
  for (const char* good : {"0", "720", "1440", "4320", "10080", "43200"}) {
    Post(shell, Archive("Default", good));
  }
  EXPECT_EQ(actions_.calls.size(), 6u);
}

TEST_F(ArchiveSettingsTest, ARefusedSaveShowsTheOldValueAndTheError) {
  // Mac TabArchiveSettingsView.swift:91, :95-97.
  actions_.archive["Default"] = 720;
  const ShellId shell = Up();
  actions_.archive_set_succeeds = false;
  host_.posts.clear();
  Post(shell, Archive("Default", "4320"));
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_TRUE(Posted("archive_after", "720")) << LastPost();
  EXPECT_TRUE(Posted("archive_error", R"(true)")) << LastPost();
  // Another profile's card does not carry it.
  Post(shell, Show("Profile 1"));
  EXPECT_EQ(Member(LastPost(), "archive_error"), "(absent)") << LastPost();
  // A save that takes clears it.
  Post(shell, Show("Default"));
  EXPECT_TRUE(Posted("archive_error", R"(true)")) << LastPost();
  actions_.archive_set_succeeds = true;
  Post(shell, Archive("Default", "1440"));
  EXPECT_TRUE(Posted("archive_after", "1440")) << LastPost();
  EXPECT_EQ(Member(LastPost(), "archive_error"), "(absent)") << LastPost();
}

// --- Content blocking ------------------------------------------------------

class ContentBlockingSettingsTest : public ProfileSettingsTest {
 protected:
  ContentBlockingSettingsTest() {
    SettingsContentBlockingList catalog;
    catalog.id = "easylist";
    catalog.category = "ads";
    catalog.available = true;
    catalog.homepage = "https://easylist.to";
    catalog.license = "GPL";
    catalog.downloaded_bytes = 7;
    catalog.total_bytes = 9;
    catalog.fetched_at_ms = 1765871999123;
    SettingsContentBlockingList custom;
    custom.id = "custom-1";
    custom.category = "custom";
    custom.name = "Mine";
    custom.custom = true;
    custom.source_url = "https://lists.example/a.txt";
    actions_.blocking["Profile 1"] = {.block_ads = true,
                                      .status = "active",
                                      .status_detail = "",
                                      .lists = {catalog, custom}};
  }
  static SettingsContentBlockingList WithHomepage(const std::string& id,
                                                  const std::string& homepage) {
    SettingsContentBlockingList list;
    list.id = id;
    list.homepage = homepage;
    return list;
  }
  static std::string Ask(const std::string& type,
                         const std::string& id,
                         const std::string& text) {
    return R"({"v":1,"type":"set_content_blocking_)" + type +
           R"(","profile_id":")" + id + R"(","text":")" + text + "\"}";
  }
};

TEST_F(ContentBlockingSettingsTest, TheStateCarriesTheCardProfilesAlone) {
  const ShellId shell = Up();
  // Nothing read of the card's profile yet; the other's is not shown.
  EXPECT_EQ(Member(LastPost(), "content_blocking"), "(absent)") << LastPost();
  EXPECT_EQ(actions_.blocking_reads, std::vector<std::string>{"Default"});
  Post(shell, Show("Profile 1"));
  EXPECT_TRUE(
      Posted("content_blocking",
             R"({"block_ads":true,"block_cookie_banners":false,)"
             R"("block_trackers":false,"status":"active","status_detail":"",)"
             R"("lists":[{"id":"easylist","category":"ads","name":"",)"
             R"("custom":false,"checked":false,"available":true,)"
             R"("downloading":false,"last_error":"","source_url":"",)"
             R"("homepage":"https://easylist.to","license":"GPL",)"
             R"("downloaded_bytes":7,"total_bytes":9,)"
             R"("fetched_at":1765871999123},)"
             R"({"id":"custom-1","category":"custom","name":"Mine",)"
             R"("custom":true,"checked":false,"available":false,)"
             R"("downloading":false,"last_error":"",)"
             R"("source_url":"https://lists.example/a.txt","homepage":"",)"
             R"("license":"","downloaded_bytes":0,"total_bytes":-1,)"
             R"("fetched_at":0}]})"))
      << LastPost();
}

TEST_F(ContentBlockingSettingsTest, ShowingAProfileReadsItAgain) {
  // Mac ContentBlockingSettingsSection.swift:22-31, :82-83.
  const ShellId shell = Up();
  EXPECT_TRUE(actions_.blocking_refreshes.empty());
  Post(shell, Show("Profile 1"));
  Post(shell, Show("Profile 9"));  // Not in the list.
  EXPECT_EQ(actions_.blocking_refreshes, std::vector<std::string>{"Profile 1"});
}

TEST_F(ContentBlockingSettingsTest, EachMessageIsItsCallFromALaterTask) {
  const ShellId shell = Up();
  const struct {
    std::string message;
    std::string call;
  } kAsks[] = {
      {Ask("on", "Profile 1", "ads"), "blocking:Profile 1:ads:on"},
      {Ask("on", "Profile 1", "cookie_banners"),
       "blocking:Profile 1:cookies:on"},
      {Ask("off", "Profile 1", "trackers"), "blocking:Profile 1:trackers:off"},
      {Ask("list_on", "Profile 1", "easylist"),
       "blocking_list:Profile 1:easylist:on"},
      {Ask("list_off", "Profile 1", "easylist"),
       "blocking_list:Profile 1:easylist:off"},
      {Ask("download", "Profile 1", "easylist"),
       "blocking_download:Profile 1:easylist"},
  };
  for (const auto& ask : kAsks) {
    actions_.calls.clear();
    window_.OnPageMessage(shell, ask.message.c_str());
    EXPECT_TRUE(actions_.calls.empty()) << ask.message;
    host_.RunTasks();
    EXPECT_EQ(actions_.calls, std::vector<std::string>{ask.call});
  }
}

TEST_F(ContentBlockingSettingsTest, WhatIsNotOfferedIsDropped) {
  const ShellId shell = Up();
  for (const char* type : {"on", "off"}) {
    for (const char* bad : {"", "cookies", "Ads", "easylist"}) {
      Post(shell, Ask(type, "Profile 1", bad));
    }
    Post(shell, Ask(type, "", "ads"));
    Post(shell, Ask(type, "Profile 9", "ads"));
  }
  for (const char* type : {"list_on", "list_off", "download"}) {
    Post(shell, Ask(type, "", "easylist"));
    Post(shell, Ask(type, "Profile 1", ""));
    Post(shell, Ask(type, "Profile 1", "unknown"));
    Post(shell, Ask(type, "Default", "easylist"));  // No state read.
    Post(shell, Ask(type, "Profile 9", "easylist"));
  }
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

TEST_F(ContentBlockingSettingsTest, AProfileGoneBeforeTheTaskIsLeftAlone) {
  const ShellId shell = Up();
  for (const char* type : {"on", "off"}) {
    window_.OnPageMessage(shell, Ask(type, "Profile 1", "ads").c_str());
  }
  for (const char* type : {"list_on", "list_off", "download"}) {
    window_.OnPageMessage(shell, Ask(type, "Profile 1", "easylist").c_str());
  }
  actions_.profiles.pop_back();
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

// "Source" of a list's details (Mac
// ContentBlockingListInfoPopover.swift:29-33): the client opens the home page
// it knows of the list, in a tab of the card's profile.
TEST_F(ContentBlockingSettingsTest, SourceOpensTheListsHomePageFromALaterTask) {
  const ShellId shell = Up();
  actions_.profiles[1].space_count = 1;
  window_.OnPageMessage(shell,
                        Ask("open_source", "Profile 1", "easylist").c_str());
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"open:Profile 1:https://easylist.to"});
}

TEST_F(ContentBlockingSettingsTest, SourceOpensOnlyAHomePageOfAWebAddress) {
  const ShellId shell = Up();
  actions_.profiles[1].space_count = 1;
  SettingsContentBlocking& blocking = actions_.blocking["Profile 1"];
  blocking.lists = {WithHomepage("plain", "http://lists.example/")};
  Post(shell, Ask("open_source", "Profile 1", "plain"));
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"open:Profile 1:http://lists.example/"});
  actions_.calls.clear();
  for (const char* homepage :
       {"", "javascript:alert(1)", "file:///etc/passwd", "chrome://settings",
        "easylist.to", "https:easylist.to"}) {
    blocking.lists = {WithHomepage("odd", homepage)};
    Post(shell, Ask("open_source", "Profile 1", "odd"));
  }
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

TEST_F(ContentBlockingSettingsTest, SourceOfWhatIsNotThereIsDropped) {
  const ShellId shell = Up();
  // No Space uses the profile: there is no tab to open in.
  Post(shell, Ask("open_source", "Profile 1", "easylist"));
  actions_.profiles[1].space_count = 1;
  Post(shell, Ask("open_source", "", "easylist"));
  Post(shell, Ask("open_source", "Profile 9", "easylist"));
  Post(shell, Ask("open_source", "Profile 1", ""));
  Post(shell, Ask("open_source", "Profile 1", "unknown"));
  Post(shell, Ask("open_source", "Profile 1", "custom-1"));  // No home page.
  Post(shell, Ask("open_source", "Default", "easylist"));    // No state read.
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

TEST_F(ContentBlockingSettingsTest,
       SourceOfAProfileGoneBeforeTheTaskIsNotOpened) {
  const ShellId shell = Up();
  actions_.profiles[1].space_count = 1;
  window_.OnPageMessage(shell,
                        Ask("open_source", "Profile 1", "easylist").c_str());
  actions_.profiles.pop_back();
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

// A custom list to add: what the page sent reaches the actions, whole.
class ContentBlockingAddTest : public ContentBlockingSettingsTest {
 protected:
  using Lists = std::vector<FakeSettingsActions::AddedList>;

  // `source` is "url" or "rules".
  static std::string Add(const std::string& profile,
                         const std::string& request,
                         const std::string& source,
                         const std::string& value) {
    base::DictValue message = base::DictValue()
                                  .Set("v", 1)
                                  .Set("type", "set_content_blocking_add")
                                  .Set("profile_id", profile)
                                  .Set("request", request)
                                  .Set("text", "Mine")
                                  .Set(source, value);
    return WriteJson(message);
  }
};

TEST_F(ContentBlockingAddTest, AnAddedListIsAskedForFromALaterTask) {
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, Add("Profile 1", "r1", "url", "http://a.example/l.txt").c_str());
  EXPECT_TRUE(actions_.added_lists.empty()) << "not inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.added_lists,
            (Lists{{"Profile 1", "Mine", "http://a.example/l.txt", "", "r1"}}));
  actions_.added_lists.clear();
  Post(shell, Add("Default", "r2", "rules", " ||a^\n\n! b "));
  EXPECT_EQ(actions_.added_lists,
            (Lists{{"Default", "Mine", "", " ||a^\n\n! b ", "r2"}}));
  // Nothing was answered yet.
  EXPECT_EQ(Member(LastPost(), "content_blocking_add"), "(absent)");
}

TEST_F(ContentBlockingAddTest, AnAddForAnUnknownProfileIsDroppedAsItComes) {
  const ShellId shell = Up();
  const size_t tasks = host_.tasks.size();
  window_.OnPageMessage(shell,
                        Add("Profile 9", "r1", "url", "http://a/l").c_str());
  EXPECT_EQ(host_.tasks.size(), tasks);
  window_.OnPageMessage(shell + 99,
                        Add("Profile 1", "r1", "url", "http://a/l").c_str());
  EXPECT_EQ(host_.tasks.size(), tasks);
}

TEST_F(ContentBlockingAddTest, AnAddForAProfileGoneBeforeTheTaskIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell,
                        Add("Profile 1", "r1", "url", "http://a/l").c_str());
  actions_.profiles.pop_back();
  host_.RunTasks();
  EXPECT_TRUE(actions_.added_lists.empty());
}

TEST_F(ContentBlockingAddTest, TheAnswerStaysUntilTheNextOneReplacesIt) {
  Up();
  window_.ContentBlockingAdded("r1", true, "");
  EXPECT_TRUE(Posted("content_blocking_add",
                     R"({"request":"r1","ok":true,"error":""})"))
      << LastPost();
  window_.Refresh();
  EXPECT_TRUE(Posted("content_blocking_add",
                     R"({"request":"r1","ok":true,"error":""})"))
      << LastPost();
  window_.ContentBlockingAdded("r2", false, "not added");
  EXPECT_TRUE(Posted("content_blocking_add",
                     R"({"request":"r2","ok":false,"error":"not added"})"))
      << LastPost();
}

TEST_F(ContentBlockingAddTest, TheAnswerGoesWithTheWindowItWasFor) {
  Up();
  window_.ContentBlockingAdded("r1", true, "");
  window_.Close();
  // An answer that comes when no window is open is for nobody.
  const size_t posts = host_.posts.size();
  window_.ContentBlockingAdded("r2", true, "");
  EXPECT_EQ(host_.posts.size(), posts);
  Up();
  EXPECT_EQ(Member(LastPost(), "content_blocking_add"), "(absent)")
      << LastPost();
}

// The framework takes a downloaded list of at most 50 MiB
// (content_blocking/list_store.h kMaxListBytes); typed rules have the same
// bound here.
TEST_F(ContentBlockingAddTest, RulesOverTheBoundAreAnsweredAndNotAskedFor) {
  const ShellId shell = Up();
  std::string rules(size_t{50} * 1024 * 1024, 'a');
  Post(shell, Add("Profile 1", "r1", "rules", rules));
  ASSERT_EQ(actions_.added_lists.size(), 1u);
  EXPECT_EQ(actions_.added_lists[0].rules.size(), rules.size());
  EXPECT_EQ(Member(LastPost(), "content_blocking_add"), "(absent)");
  actions_.added_lists.clear();
  rules += 'a';
  Post(shell, Add("Profile 1", "r2", "rules", rules));
  EXPECT_TRUE(actions_.added_lists.empty());
  EXPECT_TRUE(Posted(
      "content_blocking_add",
      R"({"request":"r2","ok":false,"error":"the rules are too long"})"));
}

TEST_F(ContentBlockingSettingsTest, ACustomListIsRemovedFromALaterTask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, Ask("remove", "Profile 1", "custom-1").c_str());
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"blocking_remove:Profile 1:custom-1"});
}

TEST_F(ContentBlockingSettingsTest, OnlyACustomListOfTheProfileIsRemoved) {
  const ShellId shell = Up();
  Post(shell, Ask("remove", "Profile 1", "easylist"));  // The catalog's.
  Post(shell, Ask("remove", "Profile 1", "unknown"));
  Post(shell, Ask("remove", "Profile 1", ""));
  Post(shell, Ask("remove", "", "custom-1"));
  Post(shell, Ask("remove", "Profile 9", "custom-1"));
  Post(shell, Ask("remove", "Default", "custom-1"));  // No state read.
  window_.OnPageMessage(shell, Ask("remove", "Profile 1", "custom-1").c_str());
  actions_.profiles.pop_back();  // Gone before the task.
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty()) << actions_.calls.front();
}

// --- The download location --------------------------------------------------

constexpr char kFolderMessage[] =
    R"({"v":1,"type":"set_folder","profile_id":"Default"})";

TEST_F(SettingsWindowTest, TheStateCarriesTheDownloadFolder) {
  Up();
  EXPECT_TRUE(
      JsonEq(R"("/home/u/Downloads")", Member(LastPost(), "download_dir")));
}

TEST_F(SettingsWindowTest, APressAsksForTheDialogInTheCurrentFolder) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  EXPECT_TRUE(host_.folder_asks.empty()) << "not inside the page's callback";
  host_.RunTasks();
  ASSERT_EQ(host_.folder_asks.size(), 1u);
  EXPECT_EQ(host_.folder_asks[0].shell, shell);
  // Mac ProfileDetailSettingsView.swift:356, :359-361.
  EXPECT_EQ(host_.folder_asks[0].title,
            "Choose a download location for this profile.");
  EXPECT_EQ(host_.folder_asks[0].start_folder, "/home/u/Downloads");
}

TEST_F(SettingsWindowTest, ASecondPressWhileTheDialogIsUpChangesNothing) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  host_.choose_folder_result = false;  // Rule 46: one dialog per shell.
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  EXPECT_EQ(host_.folder_asks.size(), 2u);
  // The first dialog's answer still counts, for the profile it was asked in.
  actions_.profile = "Other";
  window_.OnFolderChosen(shell, "/tmp/a");
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"download:Default:/tmp/a"});
}

TEST_F(SettingsWindowTest, ACancelledDialogChangesNothing) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  const size_t posts = host_.posts.size();
  window_.OnFolderChosen(shell, "");  // Mac :363.
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_EQ(actions_.download_dir, "/home/u/Downloads");
  EXPECT_EQ(host_.posts.size(), posts);
}

TEST_F(SettingsWindowTest, AChosenFolderIsWrittenAndShown) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  window_.OnFolderChosen(shell, "/tmp/new");
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"download:Default:/tmp/new"});
  EXPECT_TRUE(JsonEq(R"("/tmp/new")", Member(LastPost(), "download_dir")));
}

TEST_F(SettingsWindowTest, ARefusedWriteShowsTheOldFolderAgain) {
  // Mac :364-369.
  actions_.download_set_succeeds = false;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  host_.posts.clear();
  window_.OnFolderChosen(shell, "/tmp/new");
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_TRUE(
      JsonEq(R"("/home/u/Downloads")", Member(LastPost(), "download_dir")));
}

TEST_F(SettingsWindowTest, TheFolderIsWrittenToTheProfileAskedIn) {
  // Mac captures the profile id before the panel (:364).
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  actions_.profile = "Other";
  window_.OnFolderChosen(shell, "/tmp/new");
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"download:Default:/tmp/new"});
}

TEST_F(SettingsWindowTest, AnAnswerNobodyAskedForIsDropped) {
  const ShellId shell = Up();
  window_.OnFolderChosen(shell, "/tmp/new");
  window_.OnFolderChosen(shell + 100, "/tmp/new");
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, AnAnswerIsUsedOnce) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  window_.OnFolderChosen(shell, "/tmp/a");
  window_.OnFolderChosen(shell, "/tmp/b");
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"download:Default:/tmp/a"});
}

TEST_F(SettingsWindowTest, ARefusedDialogLeavesNothingPending) {
  const ShellId shell = Up();
  host_.choose_folder_result = false;
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  window_.OnFolderChosen(shell, "/tmp/a");
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, NoDialogOpensWithoutAProfile) {
  const ShellId shell = Up();
  actions_.profiles.clear();
  window_.OnPageMessage(shell, kFolderMessage);
  host_.RunTasks();
  EXPECT_TRUE(host_.folder_asks.empty());
}

TEST_F(SettingsWindowTest, AnAnswerOfAClosedWindowIsDropped) {
  const ShellId first = Up();
  window_.OnPageMessage(first, kFolderMessage);
  host_.RunTasks();
  window_.Close();  // The dialog goes with it, and no answer comes (rule 46).
  const ShellId second = Up();
  window_.OnFolderChosen(second, "/tmp/a");
  window_.OnFolderChosen(first, "/tmp/a");
  EXPECT_TRUE(actions_.calls.empty());
}

TEST_F(SettingsWindowTest, SignOutRunsFromALaterTask) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sign_out"})");
  // Signing out closes and opens windows: not inside the page's callback
  // (shell interface rule 7).
  EXPECT_TRUE(actions_.calls.empty());
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{"sign_out"});
}

TEST_F(SettingsWindowTest, ThePagesCloseClosesTheWindow) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_close"})");
  host_.RunTasks();
  EXPECT_EQ(host_.closes, std::vector<ShellId>{shell});
  EXPECT_EQ(window_.shell(), 0);
  EXPECT_FALSE(window_.Owns(shell));
}

TEST_F(SettingsWindowTest, TheTitleBarsCloseClosesTheWindow) {
  const ShellId shell = Up();
  window_.OnCloseRequested(shell);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{shell});
  EXPECT_EQ(window_.shell(), 0);
}

TEST_F(SettingsWindowTest, AfterAClosedWindowOpenMakesANewOne) {
  const ShellId first = Up();
  window_.Close();
  window_.Open();
  EXPECT_NE(window_.shell(), 0);
  EXPECT_NE(window_.shell(), first);
  EXPECT_EQ(host_.create_calls, 2);
}

TEST_F(SettingsWindowTest, CloseWithNoWindowDoesNothing) {
  window_.Close();
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(SettingsWindowTest, AnotherShellsEventsAreNotItsOwn) {
  const ShellId shell = Up();
  host_.RunTasks();  // The new card's re-reads, out of the way.
  const size_t posts = host_.posts.size();
  window_.OnPageMessage(shell + 100, R"({"v":1,"type":"set_sign_out"})");
  window_.OnPageReady(shell + 100);
  window_.OnCloseRequested(shell + 100);
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_EQ(host_.posts.size(), posts);
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_FALSE(window_.Owns(0));
}

TEST_F(SettingsWindowTest, AMalformedMessageDoesNothing) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_unknown"})");
  window_.OnPageMessage(shell, nullptr);
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(SettingsWindowTest, ASignOutForAWindowClosedMeanwhileIsDropped) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sign_out"})");
  window_.Close();
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
}

// ---- "Install the phi-browser skill" ------------------------
// Mac DeveloperSettingsView.swift:605-876, Windows phi_settings_window.cc
// :6925-7001. Every test has its own temporary home and package directory;
// the real home is never named.

class SkillWindowTest : public SettingsWindowTest {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-settings-skill-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    home_ = root_ + "/home";
    skill_ = root_ + "/package/phi-browser-skill";
    std::filesystem::create_directories(home_);
    std::filesystem::create_directories(skill_);
    actions_.developer_mode = true;
    actions_.agent_access = true;
    window_.SetSkillLocations(home_, skill_);
  }
  void TearDown() override {
    SettingsWindowTest::TearDown();
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  static std::string Install(const std::string& text) {
    return R"({"v":1,"type":"set_skill_install","text":")" + text + "\"}";
  }
  static std::string Answer(const std::string& text) {
    return R"({"v":1,"type":"set_skill_answer","text":")" + text + "\"}";
  }
  void Send(ShellId shell, const std::string& json) {
    window_.OnPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  std::string Link(const std::string& folder) const {
    return home_ + "/" + folder + "/phi-browser";
  }
  bool IsOurLink(const std::string& folder) const {
    std::error_code error;
    return std::filesystem::is_symlink(Link(folder), error) &&
           std::filesystem::read_symlink(Link(folder), error) == skill_;
  }
  bool IsRealDirectory(const std::string& folder) const {
    std::error_code error;
    return !std::filesystem::is_symlink(Link(folder), error) &&
           std::filesystem::is_directory(Link(folder), error);
  }
  void PlantDirectory(const std::string& folder) const {
    std::filesystem::create_directories(Link(folder));
    std::ofstream(Link(folder) + "/SKILL.md") << "theirs";
  }
  // How many of the posts so far carry a notice.
  size_t Notices() const {
    return static_cast<size_t>(
        std::count_if(host_.posts.begin(), host_.posts.end(), [](auto& post) {
          return post.json.find("\"skill_notice\"") != std::string::npos;
        }));
  }

  std::string root_;
  std::string home_;
  std::string skill_;
};

TEST_F(SkillWindowTest, TheStateListsTheFourteenTargetsWithTheirTicks) {
  std::filesystem::create_directories(home_ + "/.agents/skills");
  std::filesystem::create_directory_symlink(skill_, Link(".agents/skills"));
  Up();
  const std::string state = LastPost();
  const std::vector<std::string> targets = Items(state, "skill_targets");
  ASSERT_EQ(14u, targets.size()) << state;
  EXPECT_TRUE(JsonEq(R"({"id":"claude","name":"Claude Code",)"
                     R"("folder":"~/.claude/skills","image":"agent-claude",)"
                     R"("installed":false})",
                     targets.front()));
  // Grok Bot and Common agents share the folder and tick together (Mac
  // :649-654).
  EXPECT_TRUE(JsonEq(R"({"id":"grokbot","name":"Grok Bot",)"
                     R"("folder":"~/.agents/skills","image":"agent-grokbot",)"
                     R"("installed":true})",
                     Item(state, "skill_targets", "grokbot")));
  EXPECT_TRUE(JsonEq(R"({"id":"agents","name":"Common agents",)"
                     R"("folder":"~/.agents/skills","installed":true})",
                     targets.back()));
  EXPECT_EQ(Member(state, "skill_question"), "(absent)");
  EXPECT_EQ(Member(state, "skill_notice"), "(absent)");
}

TEST_F(SkillWindowTest, PickingOneTargetLinksItFromATaskAndTellsOnce) {
  const ShellId shell = Up();
  window_.OnPageMessage(shell, Install("claude").c_str());
  EXPECT_FALSE(IsOurLink(".claude/skills")) << "not inside the callback";
  host_.RunTasks();
  EXPECT_TRUE(IsOurLink(".claude/skills"));
  // Mac installSkill :833-848: one notice naming the agent; the tick at once.
  EXPECT_TRUE(JsonEq(R"({"id":"claude","name":"Claude Code",)"
                     R"("folder":"~/.claude/skills","image":"agent-claude",)"
                     R"("installed":true})",
                     Item(LastPost(), "skill_targets", "claude")));
  EXPECT_TRUE(JsonEq(R"({"installed":["Claude Code"]})",
                     Member(LastPost(), "skill_notice")))
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(Member(LastPost(), "skill_notice"), "(absent)");
  EXPECT_EQ(1u, Notices());
}

TEST_F(SkillWindowTest, NothingIsInstalledWhileAgentsAreOffOrForAnUnknownId) {
  const ShellId shell = Up();
  actions_.agent_access = false;  // The row exists only while on (Windows).
  Send(shell, Install("claude"));
  actions_.agent_access = true;
  Send(shell, Install("nobody"));
  Send(shell, Install(""));
  EXPECT_FALSE(std::filesystem::exists(home_ + "/.claude"));
  EXPECT_EQ(0u, Notices());
}

TEST_F(SkillWindowTest, ARealDirectoryAsksAndCancelChangesNothing) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Install("codex"));
  // Mac confirmSkillOverwrite :850-864: the path is in the question.
  EXPECT_TRUE(JsonEq("\"" + Link(".codex/skills") + "\"",
                     Member(LastPost(), "skill_question")))
      << LastPost();
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  Send(shell, Answer("cancel"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  EXPECT_TRUE(std::filesystem::exists(Link(".codex/skills") + "/SKILL.md"));
  EXPECT_EQ(Member(LastPost(), "skill_question"), "(absent)");
  EXPECT_EQ(0u, Notices());  // Mac: a cancel shows nothing.
}

TEST_F(SkillWindowTest, ReplaceRemovesThatPathAndLinks) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Install("codex"));
  Send(shell, Answer("replace"));
  EXPECT_TRUE(IsOurLink(".codex/skills"));
  EXPECT_EQ(Member(LastPost(), "skill_question"), "(absent)");
  EXPECT_TRUE(
      JsonEq(R"({"installed":["Codex"]})", Member(LastPost(), "skill_notice")));
}

TEST_F(SkillWindowTest, ASecondPickWhileAQuestionIsOpenIsDropped) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Install("codex"));
  Send(shell, Install("claude"));
  Send(shell, Install("all"));
  EXPECT_FALSE(std::filesystem::exists(home_ + "/.claude"));
  EXPECT_TRUE(JsonEq("\"" + Link(".codex/skills") + "\"",
                     Member(LastPost(), "skill_question")));
  Send(shell, Answer("cancel"));
  EXPECT_FALSE(std::filesystem::exists(home_ + "/.claude"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
}

TEST_F(SkillWindowTest, AnAnswerWithoutAQuestionIsDropped) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Answer("replace"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  // A question is answered once.
  Send(shell, Install("codex"));
  Send(shell, Answer("cancel"));
  Send(shell, Answer("replace"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  Send(shell, Install("codex"));
  Send(shell, Answer("other"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  EXPECT_TRUE(JsonEq("\"" + Link(".codex/skills") + "\"",
                     Member(LastPost(), "skill_question")));
}

TEST_F(SkillWindowTest, ClosingTheWindowDropsTheQuestion) {
  PlantDirectory(".codex/skills");
  ShellId shell = Up();
  Send(shell, Install("codex"));
  window_.Close();
  shell = Up();
  EXPECT_EQ(Member(LastPost(), "skill_question"), "(absent)");
  Send(shell, Answer("replace"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
}

TEST_F(SkillWindowTest, AReplaceAfterAgentsWentOffChangesNothing) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Install("codex"));
  actions_.agent_access = false;
  Send(shell, Answer("replace"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  EXPECT_EQ(Member(LastPost(), "skill_question"), "(absent)");
  EXPECT_EQ(0u, Notices());
  // The install has ended: a new one may start.
  actions_.agent_access = true;
  Send(shell, Install("claude"));
  EXPECT_TRUE(IsOurLink(".claude/skills"));
}

// Mac installAll :746-768: each target's question before anything of that
// target changes, a cancelled one skipped, ONE notice with the names.
TEST_F(SkillWindowTest, AllAgentsAsksPerTargetAndTellsOnce) {
  PlantDirectory(".codex/skills");
  const ShellId shell = Up();
  Send(shell, Install("all"));
  // Claude Code comes first and is done; Codex asks; Cursor is not reached.
  EXPECT_TRUE(IsOurLink(".claude/skills"));
  EXPECT_TRUE(JsonEq("\"" + Link(".codex/skills") + "\"",
                     Member(LastPost(), "skill_question")));
  EXPECT_FALSE(std::filesystem::exists(home_ + "/.cursor"));
  EXPECT_EQ(0u, Notices());
  Send(shell, Answer("cancel"));
  EXPECT_TRUE(IsRealDirectory(".codex/skills"));
  for (const char* folder :
       {".claude/skills", ".cursor/skills", ".hermes/skills",
        ".openclaw/skills", ".pi/agent/skills", ".grok/skills",
        ".agents/skills", ".gemini/skills", ".copilot/skills",
        ".config/opencode/skills", ".qwen/skills", ".codebuddy/skills"}) {
    EXPECT_TRUE(IsOurLink(folder)) << folder;
  }
  EXPECT_EQ(1u, Notices());
  EXPECT_TRUE(
      JsonEq(R"({"installed":["Claude Code","Cursor","Hermes","OpenClaw",)"
             R"("Pi","Grok Build","Grok Bot","Antigravity",)"
             R"("GitHub Copilot","OpenCode","Qwen Code","CodeBuddy",)"
             R"("Common agents"]})",
             Member(LastPost(), "skill_notice")))
      << LastPost();
}

TEST_F(SkillWindowTest, AllAgentsCancelledEverywhereTellsNothing) {
  for (const char* folder :
       {".claude/skills", ".codex/skills", ".cursor/skills", ".hermes/skills",
        ".openclaw/skills", ".pi/agent/skills", ".grok/skills",
        ".agents/skills", ".gemini/skills", ".copilot/skills",
        ".config/opencode/skills", ".qwen/skills", ".codebuddy/skills"}) {
    PlantDirectory(folder);
  }
  const ShellId shell = Up();
  Send(shell, Install("all"));
  size_t questions = 0;
  while (Member(LastPost(), "skill_question") != "(absent)" && questions < 20) {
    ++questions;
    Send(shell, Answer("cancel"));
  }
  EXPECT_EQ(14u, questions);  // The shared folder is asked about twice.
  EXPECT_EQ(0u, Notices());
  EXPECT_TRUE(IsRealDirectory(".agents/skills"));
}

TEST_F(SkillWindowTest, WithoutThePackageOneFailsWithMacsSentence) {
  std::filesystem::remove_all(root_ + "/package");
  const ShellId shell = Up();
  Send(shell, Install("claude"));
  // Mac missingResourcesError (:809); single: the message alone.
  EXPECT_TRUE(
      JsonEq(R"({"failed":["This build doesn\u2019t include the phi-browser )"
             R"(skill resources. Rebuild Phi Browser and try again."]})",
             Member(LastPost(), "skill_notice")))
      << LastPost();
  EXPECT_FALSE(std::filesystem::exists(home_ + "/.claude"));
}

TEST_F(SkillWindowTest, AllAgentsFailuresAreNameColonMessageLines) {
  std::filesystem::remove_all(root_ + "/package");
  const ShellId shell = Up();
  Send(shell, Install("all"));
  EXPECT_EQ(1u, Notices());
  const std::string state = LastPost();
  const std::string notice = Member(state, "skill_notice");
  EXPECT_EQ(notice.find(R"({"failed":["Claude Code: This build)"), 0u) << state;
  EXPECT_NE(notice.find(R"(","Common agents: This build doesn)"),
            std::string::npos);
  size_t lines = 0;
  for (size_t at = state.find("This build"); at != std::string::npos;
       at = state.find("This build", at + 1)) {
    ++lines;
  }
  EXPECT_EQ(14u, lines);
}

}  // namespace
}  // namespace phi_client

namespace phi_client {
namespace {

UrlRule StoredRule(const std::string& id,
                   const std::string& space,
                   const std::string& host,
                   std::optional<std::string> path = std::nullopt,
                   bool ask = false) {
  UrlRule rule;
  rule.id = id;
  rule.space_id = space;
  rule.host = host;
  rule.path_prefix = std::move(path);
  rule.ask = ask;
  return rule;
}

// The state always carries the store's rules as the editor
// shows them (Mac Row(from:), ED:679-690: the decoded kind and text), App
// rules and Kiosk targets locked (a Linux choice), grouped by target in
// the strip's order, then Incognito, then any other target (Mac
// rulesInDisplayOrder, the order).
TEST_F(SettingsWindowTest, TheStateCarriesTheUrlRulesInTheEditorsOrder) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default"),
                     StoredSpace("space-2", "Work", "Default")};
  actions_.url_rules = {
      StoredRule("r1", "default-space", "*.home.example"),
      StoredRule("r2", "gone-space", "gone.example"),
      StoredRule("r3", "space-2", "github.com", "/anthropics", true),
      StoredRule("r4", "space.incognito", "*secret*"),
      StoredRule("r5", "__phi_kiosk__", "kiosk.example"),
      StoredRule("r6", "space-2", "app:com.example")};
  Up();
  const std::string post = LastPost();
  EXPECT_TRUE(
      JsonEq("["
             R"({"id":"r1","kind":"domain_suffix","value":"home.example",)"
             R"("space_id":"default-space","ask":false,"locked":false},)"
             R"({"id":"r3","kind":"url","value":"github.com/anthropics",)"
             R"("space_id":"space-2","ask":true,"locked":false},)"
             R"({"id":"r6","kind":"app","value":"com.example",)"
             R"("space_id":"space-2","ask":false,"locked":true},)"
             R"({"id":"r4","kind":"domain_contains","value":"secret",)"
             R"("space_id":"space.incognito","ask":false,"locked":false},)"
             R"({"id":"r5","kind":"domain","value":"kiosk.example",)"
             R"("space_id":"__phi_kiosk__","ask":false,"locked":true},)"
             R"({"id":"r2","kind":"domain","value":"gone.example",)"
             R"("space_id":"gone-space","ask":false,"locked":false}])",
             Member(post, "url_rules")))
      << post;
  EXPECT_EQ(post.find("url_rules_open"), std::string::npos);
  EXPECT_EQ(post.find("url_rules_result"), std::string::npos);
}

// The Spaces menu's "URL Rules..." (Mac AppController+Menu.swift:2652-2662
// opens the editor; on Linux the settings window on that page with the editor
// open): the window opens and only its next state says so, also when the
// page is not ready yet.
TEST_F(SettingsWindowTest, OpenUrlRulesSaysSoInTheNextStateOnly) {
  window_.OpenUrlRules();
  ASSERT_NE(window_.shell(), 0);
  EXPECT_TRUE(host_.posts.empty());
  window_.OnPageReady(window_.shell());
  EXPECT_NE(LastPost().find(R"("url_rules_open":true)"), std::string::npos)
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(LastPost().find("url_rules_open"), std::string::npos);
  // Again on the open window: raised, and told at once.
  const size_t shows = host_.shows.size();
  window_.OpenUrlRules();
  EXPECT_GT(host_.shows.size(), shows);
  EXPECT_NE(LastPost().find(R"("url_rules_open":true)"), std::string::npos);
}

constexpr char kSaveNew[] =
    R"({"v":1,"type":"set_url_rules","rows":[{"id":"","kind":"domain_suffix",)"
    R"("value":"localhost","space_id":"space-2","ask":false,"touched":[]}],)"
    R"("removed":[]})";

// Save (Mac ED:309-336): the edit set of the rows against the store's rules
// now, written once from a task (not inside the page's callback); the state
// that follows says it was saved, and only that one.
TEST_F(SettingsWindowTest, ASaveWritesTheEditSetFromATaskAndIsAnswered) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default"),
                     StoredSpace("space-2", "Work", "Default")};
  actions_.url_rules = {StoredRule("r1", "default-space", "*.a.example"),
                        StoredRule("r2", "default-space", "b.example")};
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_url_rules","rows":[)"
             R"({"id":"r1","kind":"domain_suffix","value":"a.example",)"
             R"("space_id":"space-2","ask":false,"touched":["ask","target"]},)"
             R"({"id":"","kind":"url","value":"https://c.example/p",)"
             R"("space_id":"space.incognito","ask":true,"touched":[]}],)"
             R"("removed":["r2"]})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(actions_.calls, std::vector<std::string>{
                                "url_rules:[r1|space-2|*.a.example|-]"
                                "[|space.incognito|c.example|/p|ask] del:r2"});
  EXPECT_NE(LastPost().find(R"("url_rules_result":"saved")"), std::string::npos)
      << LastPost();
  window_.Refresh();
  EXPECT_EQ(LastPost().find("url_rules_result"), std::string::npos);
}

// Nothing changed: the store is not called at all (Mac ED:327-328), and the
// page is still answered so that it closes the editor.
TEST_F(SettingsWindowTest, ASaveWithNothingToWriteDoesNotCallTheStore) {
  actions_.url_rules = {StoredRule("r1", "default-space", "*.a.example")};
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_url_rules","rows":[)"
             R"({"id":"r1","kind":"domain_suffix","value":"a.example",)"
             R"("space_id":"default-space","ask":false,"touched":["value"]}],)"
             R"("removed":[]})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_NE(LastPost().find(R"("url_rules_result":"saved")"),
            std::string::npos);
}

// A write the store refuses is said. A Linux choice (Mac
// only logs, SpaceURLRulesEditor.swift:332-334): the editor stays open with
// the user's rows.
TEST_F(SettingsWindowTest, ARefusedSaveIsAnsweredFailed) {
  actions_.spaces = {StoredSpace("space-2", "Work", "Default")};
  actions_.url_rules_write_ok = false;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, kSaveNew);
  host_.RunTasks();
  ASSERT_EQ(1u, actions_.calls.size());
  EXPECT_NE(LastPost().find(R"("url_rules_result":"failed")"),
            std::string::npos)
      << LastPost();
}

// A row that would point a rule at a target the editor does not offer (not
// a stored Space and not the generic Incognito: a Space gone since the
// pick, an agent or Incognito Space, Kiosk) fails the save; nothing is
// written.
TEST_F(SettingsWindowTest, ASaveToATargetNotOfferedFails) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  const ShellId shell = Up();
  for (const char* target : {"space-2", "space.incognito.1", "__phi_kiosk__"}) {
    const std::string save =
        std::string(R"({"v":1,"type":"set_url_rules","rows":[)"
                    R"({"id":"","kind":"domain","value":"x.example",)"
                    R"("space_id":")") +
        target + R"(","ask":false,"touched":[]}],"removed":[]})";
    window_.OnPageMessage(shell, save.c_str());
    host_.RunTasks();
    EXPECT_NE(LastPost().find(R"("url_rules_result":"failed")"),
              std::string::npos)
        << target;
  }
  EXPECT_TRUE(actions_.calls.empty());
}

// The same for a stored rule moved to such a target; one that keeps its
// target (even one that is gone) is written as Mac writes it.
TEST_F(SettingsWindowTest, MovingARuleToATargetNotOfferedFails) {
  actions_.spaces = {StoredSpace("default-space", "Home", "Default")};
  actions_.url_rules = {StoredRule("r1", "default-space", "a.example"),
                        StoredRule("r2", "gone-space", "b.example")};
  const ShellId shell = Up();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_url_rules","rows":[)"
             R"({"id":"r1","kind":"domain","value":"a.example",)"
             R"("space_id":"space-2","ask":false,"touched":["ask","target"]}],)"
             R"("removed":[]})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_NE(LastPost().find(R"("url_rules_result":"failed")"),
            std::string::npos);
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_url_rules","rows":[)"
             R"({"id":"r2","kind":"domain","value":"c.example",)"
             R"("space_id":"gone-space","ask":false,"touched":["value"]}],)"
             R"("removed":[]})");
  host_.RunTasks();
  EXPECT_EQ(actions_.calls,
            std::vector<std::string>{"url_rules:[r2|gone-space|c.example|-]"});
  EXPECT_NE(LastPost().find(R"("url_rules_result":"saved")"),
            std::string::npos);
}

// Only this window's page, and only a well-formed save.
TEST_F(SettingsWindowTest, AMalformedOrForeignSaveIsDropped) {
  actions_.spaces = {StoredSpace("space-2", "Work", "Default")};
  const ShellId shell = Up();
  const size_t posts = host_.posts.size();
  window_.OnPageMessage(shell + 99, kSaveNew);
  for (const char* bad : {
           R"({"v":2,"type":"set_url_rules","rows":[],"removed":[]})",
           R"({"v":1,"type":"set_url_rules","removed":[]})",
           R"({"v":1,"type":"set_url_rules","rows":[],"removed":[1]})",
           R"({"v":1,"type":"set_url_rules","rows":[{"id":"","kind":"x",)"
           R"("value":"a","space_id":"space-2","ask":false,"touched":[]}],)"
           R"("removed":[]})",
           R"({"v":1,"type":"set_url_rules","rows":[{"id":"","kind":"url",)"
           R"("value":"a","space_id":"space-2","ask":0,"touched":[]}],)"
           R"("removed":[]})",
           R"({"v":1,"type":"set_url_rules","rows":[{"id":"","kind":"url",)"
           R"("value":"a","space_id":"space-2","ask":false,)"
           R"("touched":["colour"]}],"removed":[]})",
       }) {
    window_.OnPageMessage(shell, bad);
  }
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    EXPECT_EQ(host_.posts[i].json.find("url_rules_result"), std::string::npos);
  }
}

// --- The Sync pane ---

// Without the predicate no "sync" member, and the pane's
// messages open nothing and post no tick.
TEST_F(SettingsWindowTest, WithoutSyncThereIsNoSyncMemberAndNoTick) {
  const ShellId shell = Up();
  EXPECT_EQ("(absent)", Member(LastPost(), "sync"));
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_now"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_EQ("(absent)", Member(LastPost(), "sync"));
}

// The page's show opens the pane's source from a task and starts its tick
// (Mac DataCoreSyncPaneView.swift:93-96, :158-166); the window's close drops
// it and the tick does nothing (3.5).
TEST_F(SettingsWindowTest, TheSyncPaneOpensAtShowAndGoesWithTheWindow) {
  actions_.sync_offered = true;
  const ShellId shell = Up();
  EXPECT_TRUE(
      JsonEq(R"("not_started")", Member(Member(LastPost(), "sync"), "state")));
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"sync_open"}, actions_.calls);
  EXPECT_EQ(1, std::count_if(host_.tasks.begin(), host_.tasks.end(),
                             [](const FakeShellHost::Task& task) {
                               return task.delay_ms == SyncPane::kTickMs;
                             }));
  host_.RunTasks();
  EXPECT_EQ((std::vector<std::string>{"sync_open", "sync_tick"}),
            actions_.calls);
  window_.Close();
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{"sync_open", "sync_tick", "sync_source_gone"}),
      actions_.calls);
  EXPECT_TRUE(host_.tasks.empty());
}

// The cleanup's intents reach the pane's source (the pane
// checks each; here nothing runs and nothing is pending, so Try again
// does nothing).
TEST_F(SettingsWindowTest, TheSyncCleanupIntentsReachThePane) {
  actions_.sync_offered = true;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  host_.RunTasks();
  actions_.calls.clear();
  for (const char* type : {"set_sync_remove_this_device", "set_sync_reset",
                           "set_sync_set_up_again", "set_sync_cleanup_retry"}) {
    window_.OnPageMessage(
        shell, (std::string(R"({"v":1,"type":")") + type + R"("})").c_str());
  }
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  std::erase(actions_.calls, std::string("sync_tick"));
  EXPECT_EQ((std::vector<std::string>{"sync_cleanup:0", "sync_cleanup:1",
                                      "sync_cleanup:2"}),
            actions_.calls);
  window_.Close();
  host_.RunTasks();
}

// Approve and Deny reach the pane's source from a
// task with the page's id and code (the pane checks each); a closed window
// drops them.
TEST_F(SettingsWindowTest, TheSyncRequestIntentsReachThePane) {
  actions_.sync_offered = true;
  SyncPaneRequest request;
  request.request_id = "req-1";
  request.verification_code = "WXYZ-0000";
  actions_.sync_snapshot.requests = {request};
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  host_.RunTasks();
  actions_.calls.clear();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_request_approve",)"
             R"("request_id":"req-1","verification_code":"ABCD-1234"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_request_deny","request_id":"req-1"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  std::erase(actions_.calls, std::string("sync_tick"));
  EXPECT_EQ((std::vector<std::string>{"sync_approve req-1 ABCD-1234",
                                      "sync_deny req-1"}),
            actions_.calls);
  actions_.calls.clear();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_request_deny","request_id":"req-1"})");
  window_.Close();
  host_.RunTasks();
  EXPECT_EQ(0, std::count(actions_.calls.begin(), actions_.calls.end(),
                          std::string("sync_deny req-1")));
}

// The answer to a request to start
// sync over reaches the pane's source from a task (the pane checks each);
// "Open Account Page" dismisses the declined answer, then opens the page
// (Mac DataCoreSyncPaneView.swift:794-798); a closed window drops them.
TEST_F(SettingsWindowTest, TheSyncStartOverIntentsReachThePane) {
  actions_.sync_offered = true;
  SyncPaneStartOver& request = actions_.sync_snapshot.start_over.emplace();
  request.join_request_id = "join-1";
  request.verification_code = "WXYZ-0000";
  request.approvable = true;
  actions_.sync_snapshot.start_over_answer = "declined";
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  host_.RunTasks();
  actions_.calls.clear();
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_start_over_approve",)"
             R"("join_request_id":"join-1","verification_code":"ABCD-1234"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_start_over_decline",)"
                               R"("join_request_id":"join-1"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_start_over_answer_seen"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_open_account_page"})");
  EXPECT_TRUE(actions_.calls.empty()) << "not from inside the callback";
  host_.RunTasks();
  std::erase(actions_.calls, std::string("sync_tick"));
  EXPECT_EQ((std::vector<std::string>{
                "sync_start_over_approve join-1 ABCD-1234",
                "sync_start_over_decline", "sync_start_over_dismiss",
                "sync_start_over_dismiss", "account_page"}),
            actions_.calls);
  actions_.calls.clear();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_open_account_page"})");
  window_.Close();
  host_.RunTasks();
  EXPECT_EQ(0, std::count(actions_.calls.begin(), actions_.calls.end(),
                          std::string("account_page")));
}

// Without a declined answer the page is not opened.
TEST_F(SettingsWindowTest, TheAccountPageOpensOnlyAfterADecline) {
  actions_.sync_offered = true;
  actions_.sync_snapshot.start_over_answer = "approved";
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  host_.RunTasks();
  actions_.calls.clear();
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_open_account_page"})");
  host_.RunTasks();
  EXPECT_EQ(0, std::count(actions_.calls.begin(), actions_.calls.end(),
                          std::string("account_page")));
  EXPECT_EQ(0, std::count(actions_.calls.begin(), actions_.calls.end(),
                          std::string("sync_start_over_dismiss")));
  window_.Close();
  host_.RunTasks();
}

// The pane's hide drops the source; a new mount reopens a shown pane (Mac
// DataCoreSyncPaneView.swift:97-101, bind() on an account change).
TEST_F(SettingsWindowTest, TheSyncPaneFollowsHideAndANewSyncHost) {
  actions_.sync_offered = true;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  host_.RunTasks();  // The show; the tick is posted.
  window_.SyncHostChanged();
  EXPECT_EQ(
      (std::vector<std::string>{"sync_open", "sync_source_gone", "sync_open"}),
      actions_.calls);
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_hide"})");
  // In posting order: the old chain's tick (nothing), the new chain's tick,
  // the hide; then the tick the new chain posted again (nothing).
  host_.RunTasks();
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{"sync_open", "sync_source_gone", "sync_open",
                                "sync_tick", "sync_source_gone"}),
      actions_.calls);
  EXPECT_TRUE(host_.tasks.empty());
}

// The guest's "Sign in" reaches the actions; a signed-in user's does not
// (the profile menu's sign-in).
TEST_F(SettingsWindowTest, TheSyncPanesSignInIsTheGuestsOnly) {
  actions_.sync_offered = true;
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_sign_in"})");
  host_.RunTasks();
  EXPECT_TRUE(actions_.calls.empty());
  actions_.signed_in = false;
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_sign_in"})");
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"sync_sign_in"}, actions_.calls);
}

// --- The setup of sync ---

// The window with a shown Sync pane and an open setup on |page|.
class SettingsWindowSetupTest : public SettingsWindowTest {
 protected:
  // The window's close ends the pane's tick (a forced close drops the
  // setup); the tasks then post nothing more.
  void TearDown() override {
    window_.Close();
    for (int i = 0; i < 4 && !host_.tasks.empty(); ++i) {
      host_.RunTasks();
    }
    EXPECT_TRUE(host_.tasks.empty()) << "a tick outlived the window";
    SettingsWindowTest::TearDown();
  }
  ShellId UpWithSetup(const std::string& page) {
    actions_.sync_offered = true;
    actions_.setup_page = page;
    const ShellId shell = Up();
    window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
    window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_set_up"})");
    host_.RunTasks();
    actions_.calls.clear();
    return shell;
  }
};

// 1 through the window. Mac: PANE:127-139 (the flow made and started).
TEST_F(SettingsWindowSetupTest, TheSetUpButtonOpensAndStartsTheSetup) {
  actions_.sync_offered = true;
  actions_.setup_page = "introduction";
  const ShellId shell = Up();
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_set_up"})");
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{"sync_open", "setup_open", "setup_start"}),
      actions_.calls);
  EXPECT_TRUE(JsonEq(R"({"page":"introduction"})",
                     Member(Member(LastPost(), "sync"), "setup")));
}

// Mac: VIEW:430-437 (Submit sends what was typed);
// A Linux choice (as typed).
TEST_F(SettingsWindowSetupTest, TheConfirmCarriesTheCode) {
  const ShellId shell = UpWithSetup("confirm_code");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_setup_confirm","code":"TYPED-1"})");
  host_.RunTasks();
  // The pane's tick may run in the same pass.
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_confirm:TYPED-1"));
}

// SHELL:97-104 (rule 10: the user's close may go unanswered); inference
// from Mac's window-modal sheet (VIEW, PANE:474-478); a Linux choice. Every
// user close of the window is refused while the setup shows.
TEST_F(SettingsWindowSetupTest, UserCloseIsRefusedWhileOpen) {
  const struct {
    const char* name;
    std::function<void(SettingsWindow&, ShellId)> close;
  } cases[] = {
      {"the frame's button",
       [](SettingsWindow& window, ShellId shell) {
         window.OnCloseRequested(shell);
       }},
      {"Ctrl+W", [](SettingsWindow& window, ShellId) { window.UserClose(); }},
      {"the page's set_close",
       [](SettingsWindow& window, ShellId shell) {
         window.OnPageMessage(shell, R"({"v":1,"type":"set_close"})");
       }},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    FakeShellHost host;
    FakeSettingsActions actions;
    actions.sync_offered = true;
    actions.setup_page = "recovery_code";
    SettingsWindow window(&host);
    window.SetActions(&actions);
    window.Open();
    const ShellId shell = window.shell();
    window.OnPageReady(shell);
    window.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_show"})");
    window.OnPageMessage(shell, R"({"v":1,"type":"set_sync_set_up"})");
    host.RunTasks();
    c.close(window, shell);
    host.RunTasks();
    EXPECT_TRUE(host.closes.empty());
    EXPECT_TRUE(host.close_requests.empty());
    EXPECT_EQ(shell, window.shell());
    EXPECT_EQ(
        0, std::count(actions.calls.begin(), actions.calls.end(), "setup_gone"))
        << "the setup stays";
    // Without a setup the window closes as before.
    window.OnPageMessage(shell, R"({"v":1,"type":"set_sync_pane_hide"})");
    host.RunTasks();
    c.close(window, shell);
    host.RunTasks();
    EXPECT_EQ(std::vector<ShellId>{shell}, host.closes);
    host.RunTasks();
  }
}

// Linux-differs: the quit closes the window (SHELL:513-521, Mac ends the
// process); a Linux choice. The forced closes (CloseAuxiliaryWindows' Close,
// the framework's OnShellClosed at the quit, rule 40) drop the setup before the
// pane's source; nothing is sent after.
TEST_F(SettingsWindowSetupTest, ForcedClosesDropTheSetup) {
  for (const bool by_framework : {false, true}) {
    SCOPED_TRACE(by_framework ? "OnShellClosed" : "Close");
    host_.posts.clear();
    const ShellId shell = UpWithSetup("confirm_code");
    const size_t posts = host_.posts.size();
    if (by_framework) {
      window_.OnShellClosed(shell);
    } else {
      window_.Close();
    }
    EXPECT_EQ((std::vector<std::string>{"setup_gone", "sync_source_gone"}),
              actions_.calls);
    EXPECT_EQ(posts, host_.posts.size());
    host_.RunTasks();
  }
}

// Mac: FLOW:1315-1325; no log line
// of the client holds a code, from the message to the source.
TEST_F(SettingsWindowSetupTest, NothingOfTheSetupIsLoggedOnTheWay) {
  const ShellId shell = UpWithSetup("confirm_code");
  testing::internal::CaptureStderr();
  for (const char* message : {
           R"({"v":1,"type":"set_sync_setup_confirm","code":"TYPED-CODE"})",
           R"({"v":1,"type":"set_sync_setup_confirm","code":7})",
           R"({"v":1,"type":"set_sync_setup_begin"})",
           R"({"v":1,"type":"set_sync_setup_code_saved"})",
           R"({"v":1,"type":"set_sync_setup_show_again"})",
           R"({"v":1,"type":"set_sync_setup_retry"})",
           R"({"v":1,"type":"set_sync_setup_cancel"})",
           R"({"v":1,"type":"set_sync_setup_done"})",
       }) {
    window_.OnPageMessage(shell, message);
  }
  host_.RunTasks();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("TYPED-CODE")) << log;
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_confirm:TYPED-CODE"));
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_cancel"));
}

// Each join
// intent reaches the pane, which checks it against the page. Mac:
// VIEW:156-165, :314-317, :324-332, :454-461.
TEST_F(SettingsWindowSetupTest, TheJoinIntentsReachThePane) {
  const ShellId shell = UpWithSetup("join_method");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_setup_request_approval"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_setup_choose_code"})");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_setup_use_code"})");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_setup_join","code":"TYPED-JOIN"})");
  host_.RunTasks();
  const auto count = [&](const char* call) {
    return std::count(actions_.calls.begin(), actions_.calls.end(), call);
  };
  EXPECT_EQ(1, count("setup_request_approval"));
  EXPECT_EQ(1, count("setup_choose_code"));
  EXPECT_EQ(0, count("setup_use_code")) << "not on the method page";
  EXPECT_EQ(0, count("setup_join:TYPED-JOIN")) << "not on the method page";
}

// Each pairing intent
// reaches the pane with its members (which checks them against the rows).
// Mac: VIEW:577-598, :639-753.
TEST_F(SettingsWindowSetupTest, ThePairingIntentsReachThePane) {
  const ShellId shell = UpWithSetup("pairing");
  for (const char* message : {
           R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
           R"("account_profile":"a1"})",
           R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
           R"("register_new":true})",
           R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
           R"("account_profile":"a2","choice":"adopt","adopted_by":"P1"})",
           R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
           R"("account_profile":"a2","choice":"create"})",
           R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
           R"("account_space":"x1"})",
           R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
           R"("add_as_new":true})",
           R"({"v":1,"type":"set_sync_setup_pairing_continue"})",
           R"({"v":1,"type":"set_sync_setup_pairing_back"})",
           R"({"v":1,"type":"set_sync_setup_finish"})",
       }) {
    window_.OnPageMessage(shell, message);
  }
  host_.RunTasks();
  std::vector<std::string> pairing;
  for (const std::string& call : actions_.calls) {
    if (call.starts_with("setup_choose") || call.starts_with("setup_pairing") ||
        call == "setup_finish") {
      pairing.push_back(call);
    }
  }
  EXPECT_EQ((std::vector<std::string>{
                "setup_choose_profile:P1:a1",
                "setup_choose_profile:P1:",
                "setup_choose_account_profile:a2:adopt:P1",
                "setup_choose_account_profile:a2:create:",
                "setup_choose_space:s1:x1",
                "setup_choose_space:s1:",
                // Continue is not on the review step.
                "setup_pairing_back",
                "setup_finish",
            }),
            pairing);
}

// Each replace intent
// reaches the pane, which acts on its pages only; no Cancel while the
// replace runs. Mac: FLOW:1011-1056, VIEW:35-37.
class SettingsWindowReplaceTest : public SettingsWindowSetupTest {
 protected:
  std::vector<std::string> ReplaceCallsOn(const std::string& page) {
    const ShellId shell = UpWithSetup(page);
    for (const char* type :
         {"set_sync_setup_merge", "set_sync_setup_use_account",
          "set_sync_setup_back_to_method", "set_sync_setup_replace",
          "set_sync_setup_replace_retry", "set_sync_setup_cancel"}) {
      const std::string message =
          std::string(R"({"v":1,"type":")") + type + R"("})";
      window_.OnPageMessage(shell, message.c_str());
    }
    host_.RunTasks();
    std::vector<std::string> calls;
    for (const std::string& call : actions_.calls) {
      if (call.starts_with("setup_") && call != "setup_gone") {
        calls.push_back(call);
      }
    }
    return calls;
  }
};

TEST_F(SettingsWindowReplaceTest, OnTheMethodPage) {
  EXPECT_EQ((std::vector<std::string>{"setup_merge", "setup_use_account",
                                      "setup_cancel"}),
            ReplaceCallsOn("method"));
}

TEST_F(SettingsWindowReplaceTest, OnTheConfirmation) {
  EXPECT_EQ((std::vector<std::string>{"setup_back_to_method", "setup_replace",
                                      "setup_cancel"}),
            ReplaceCallsOn("confirm_replace"));
}

TEST_F(SettingsWindowReplaceTest, OnTheRefusal) {
  EXPECT_EQ((std::vector<std::string>{"setup_back_to_method", "setup_cancel"}),
            ReplaceCallsOn("replace_refused"));
}

TEST_F(SettingsWindowReplaceTest, OnTheRetryPage) {
  EXPECT_EQ((std::vector<std::string>{"setup_replace_retry", "setup_cancel"}),
            ReplaceCallsOn("replace_retry"));
}

TEST_F(SettingsWindowReplaceTest, NothingWhileReplacing) {
  EXPECT_EQ(std::vector<std::string>{}, ReplaceCallsOn("replacing"));
}

// Mac: VIEW:314-317 (the waiting page's button).
TEST_F(SettingsWindowSetupTest, UseACodeOnTheWaitingPage) {
  const ShellId shell = UpWithSetup("waiting_for_approval");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_setup_use_code"})");
  host_.RunTasks();
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_use_code"));
}

// Mac: VIEW:454-461 (Submit sends what was
// typed); a Linux choice (as typed).
TEST_F(SettingsWindowSetupTest, TheJoinCarriesTheCode) {
  const ShellId shell = UpWithSetup("join_code");
  window_.OnPageMessage(
      shell, R"({"v":1,"type":"set_sync_setup_join","code":"TYPED-JOIN"})");
  host_.RunTasks();
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_join:TYPED-JOIN"));
}

// Mac: FLOW:224-253; no
// log line of the client holds the typed code, from the message to the
// source.
TEST_F(SettingsWindowSetupTest, NothingOfTheJoinIsLoggedOnTheWay) {
  const ShellId shell = UpWithSetup("join_code");
  testing::internal::CaptureStderr();
  for (const char* message : {
           R"({"v":1,"type":"set_sync_setup_join","code":"TYPED-JOIN"})",
           R"({"v":1,"type":"set_sync_setup_join","code":7})",
           R"({"v":1,"type":"set_sync_setup_request_approval"})",
           R"({"v":1,"type":"set_sync_setup_choose_code"})",
           R"({"v":1,"type":"set_sync_setup_use_code"})",
       }) {
    window_.OnPageMessage(shell, message);
  }
  host_.RunTasks();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("TYPED-JOIN")) << log;
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_join:TYPED-JOIN"));
}

// Each start-over
// intent reaches the pane, which checks it against the page. Mac:
// VIEW:166-169, :88-95, :173-205.
TEST_F(SettingsWindowSetupTest, TheStartOverIntentsReachThePane) {
  const char* const messages[] = {
      R"({"v":1,"type":"set_sync_setup_start_over"})",
      R"({"v":1,"type":"set_sync_setup_start_over_back"})",
      R"({"v":1,"type":"set_sync_setup_start_over_again"})",
      R"({"v":1,"type":"set_sync_setup_start_over_continue"})",
      R"({"v":1,"type":"set_sync_setup_start_over_sign_in_cancel"})",
      R"({"v":1,"type":"set_sync_setup_start_over_cancel_request"})",
      R"({"v":1,"type":"set_sync_setup_start_over_finish"})",
  };
  const ShellId shell = UpWithSetup("start_over_ready");
  for (const char* message : messages) {
    window_.OnPageMessage(shell, message);
  }
  host_.RunTasks();
  std::vector<std::string> start_over;
  for (const std::string& call : actions_.calls) {
    if (call.starts_with("setup_start_over")) {
      start_over.push_back(call);
    }
  }
  EXPECT_EQ((std::vector<std::string>{"setup_start_over_cancel_request",
                                      "setup_start_over_finish"}),
            start_over)
      << "the ready page's two buttons only";
}

TEST_F(SettingsWindowSetupTest, TheThirdChoiceOnTheMethodPage) {
  const ShellId shell = UpWithSetup("join_method");
  window_.OnPageMessage(shell, R"({"v":1,"type":"set_sync_setup_start_over"})");
  window_.OnPageMessage(shell,
                        R"({"v":1,"type":"set_sync_setup_start_over_finish"})");
  host_.RunTasks();
  EXPECT_EQ(1, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_start_over"));
  EXPECT_EQ(0, std::count(actions_.calls.begin(), actions_.calls.end(),
                          "setup_start_over_finish"));
}

}  // namespace
}  // namespace phi_client
