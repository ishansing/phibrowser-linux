// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/settings_window.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/build_capabilities.h"
#include "client/content_blocking.h"
#include "client/default_browser.h"
#include "client/i18n.h"
#include "client/json_write.h"
#include "client/layout_mode.h"
#include "client/peek.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
#include "client/skill_installer.h"
#include "client/space_model.h"
#include "client/store/sync_pane_source.h"
#include "client/store/tab_archive_store.h"
#include "client/url_routing_table.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"

namespace phi_client {

// An intent of the page, run from a later task: signing out closes and opens
// windows, which a callback may not do (shell interface rule 7). It belongs
// to the window it came from and is dropped once that window is gone.
struct SettingsWindow::Posted {
  SettingsWindow* window = nullptr;
  phi_framework::ShellId shell = 0;
  Intent intent = Intent::kClose;
  // kSyncRequestApprove: the code the row showed.
  std::string text;
  std::string profile_id;
  // kSpaceIcon, kSpaceTheme, kRenameSpace, kDeleteSpace, kSpaceProfile.
  std::string space_id;
  int generation = 0;  // kReread only.
  // kCreateSpace (with `text` and `profile_id`).
  std::string icon;
  std::string theme;
  std::string color;
  // kCreateSpace: the page's token; kSyncRequestApprove, kSyncRequestDeny:
  // the request's id.
  std::string request;
  // kSaveUrlRules.
  std::vector<UrlRuleRow> rows;
  std::vector<std::string> removed_ids;
  // kContentBlockingAdd (with `text`, `profile_id` and `request`): the one of
  // the two that is not empty.
  struct ListSource {
    std::string url;
    std::string rules;
  };
  std::optional<ListSource> source = std::nullopt;
  // kSetShortcut: the command and its new state, nullopt for its defaults.
  int command_id = 0;
  std::optional<ShortcutOverride> shortcut = std::nullopt;
};

namespace {

// The longest typed rules of a custom filter list: what the framework takes
// of a downloaded one (content_blocking/list_store.h kMaxListBytes). It sets
// no bound on typed ones, nor does Mac; this only stops a message of hundreds
// of megabytes from being copied on.
constexpr size_t kMaxFilterRulesBytes = size_t{50} * 1024 * 1024;

// The members of a Posted that only kSaveUrlRules fills.
std::vector<UrlRuleRow> NoRows() {
  return {};
}
std::vector<std::string> NoIds() {
  return {};
}

// The state's word for the default-browser card ("" while not read).
std::string DefaultBrowserText(DefaultBrowserState state) {
  switch (state) {
    case DefaultBrowserState::kUnknown:
      return "";
    case DefaultBrowserState::kDefault:
      return "default";
    case DefaultBrowserState::kNotDefault:
      return "not_default";
    case DefaultBrowserState::kCannotSet:
      return "cannot_set";
  }
  return "";
}

// The page's word for a "Color appearance" choice as kUserAppearanceChoice's
// number (Mac UserAppearanceChoice, ThemeManager.swift:20-35); -1 for any
// other text.
int AppearanceChoice(const std::string& text) {
  return text == "system" ? 0 : text == "light" ? 1 : text == "dark" ? 2 : -1;
}

// The index of the skill target with this id in SkillTargets(), or the
// table's size when there is none.
size_t SkillTargetIndex(const std::string& id) {
  const std::span<const SkillTarget> targets = SkillTargets();
  size_t at = 0;
  while (at < targets.size() && id != targets[at].id) {
    ++at;
  }
  return at;
}

// The pages of Chromium's settings a profile's card links to, by Mac's page
// key (ProfileDetailSettingsView.swift:253-265) and the framework's mapping
// to a sub-page (phi_profile_settings.cc:63-83). "" for any other page: no
// other may be asked for.
std::string DataPageUrl(const std::string& page) {
  if (page == "privacy" || page == "clearBrowserData") {
    return "chrome://settings/" + page;
  }
  if (page == "notifications") {
    return "chrome://settings/content/notifications";
  }
  return std::string();
}

bool IsWebAddress(std::string_view url) {
  return url.starts_with("https://") || url.starts_with("http://");
}

// The page's word for a pinned tab scope (Mac PinnedTabScope's raw values,
// LocalStore+PinnedTabScope.swift:9-12), and back. The core's
// store::PinScopeName says the same, but only client/store/ sees the core.
const char* PinScopeName(PinnedTabScope scope) {
  switch (scope) {
    case PinnedTabScope::kSpace:
      return "space";
    case PinnedTabScope::kApp:
      return "app";
    case PinnedTabScope::kProfile:
      break;
  }
  return "profile";
}

std::optional<PinnedTabScope> PinScopeOf(const std::string& text) {
  for (const PinnedTabScope scope :
       {PinnedTabScope::kSpace, PinnedTabScope::kProfile,
        PinnedTabScope::kApp}) {
    if (text == PinScopeName(scope)) {
      return scope;
    }
  }
  return std::nullopt;
}

// The minutes of an "Archive tabs after" choice the page sends: the decimal
// digits of one of kTabArchiveIntervals and nothing else.
std::optional<int> ArchiveMinutes(const std::string& text) {
  for (const int minutes : kTabArchiveIntervals) {
    if (text == std::to_string(minutes)) {
      return minutes;
    }
  }
  return std::nullopt;
}

// The switch of content blocking the page names.
std::optional<ContentBlockingCategory> ContentBlockingCategoryOf(
    const std::string& text) {
  if (text == "ads") {
    return ContentBlockingCategory::kAds;
  }
  if (text == "cookie_banners") {
    return ContentBlockingCategory::kCookieBanners;
  }
  if (text == "trackers") {
    return ContentBlockingCategory::kTrackers;
  }
  return std::nullopt;
}

const char* PinScopeChangeName(PinScopeChange change) {
  switch (change) {
    case PinScopeChange::kChanged:
      return "changed";
    case PinScopeChange::kUnchanged:
      return "unchanged";
    case PinScopeChange::kUnavailable:
      return "unavailable";
    case PinScopeChange::kBlocked:
      return "blocked";
    case PinScopeChange::kFailed:
      break;
  }
  return "failed";
}

}  // namespace

SettingsWindow::SettingsWindow(phi_framework::PhiLinuxShellHost* host)
    : host_(host),
      one_(host, phi_framework::kShellKindSettings, kWidth, kHeight),
      sync_(host, [this] { Send(); }) {}

void SettingsWindow::Open() {
  one_.Open();
}

void SettingsWindow::OpenUrlRules() {
  open_url_rules_ = true;
  Open();
  Send();  // Nothing while the page is not ready: its first state says it.
}

void SettingsWindow::Close() {
  one_.Close();
  Forget();
}

void SettingsWindow::UserClose() {
  // While the setup's layer shows the window stays, as a Mac
  // sheet holds its window (shell interface rule 10 lets the client leave
  // the user's close unanswered). Undo: Close() here, or Cancel the setup.
  if (sync_.SetupOpen()) {
    return;
  }
  Close();
}

void SettingsWindow::OnPageReady(phi_framework::ShellId shell) {
  if (one_.PageReady(shell)) {
    recording_ = false;  // A reloaded page is not recording.
    Send();
  }
}

void SettingsWindow::Send() {
  if (!one_.ready()) {
    return;
  }
  SettingsView view;
  if (actions_) {
    view.signed_in = actions_->SignedIn();
    view.sign_in_supported = kSupportsAuthentication;
    view.new_tab_omnibox = actions_->NewTabOpensOmnibox();
    view.new_tabs_at_top = actions_->NewTabsAtTop();
    view.layout_mode = actions_->LayoutModeSetting();
    view.settings_profile = CardProfile();
    // Only this profile is read: asking for a profile's engines loads it
    // (phi_framework_api.h:973-978), and Mac too loads only the profile
    // whose settings are on screen (ProfileDetailSettingsView.swift:78-86).
    if (!view.settings_profile.empty()) {
      view.download_dir = actions_->DownloadDirectory(view.settings_profile);
      view.archive_after = actions_->ArchiveAfterMinutes(view.settings_profile);
      view.archive_error =
          !view.archive_after || archive_failed_ == view.settings_profile;
      view.content_blocking =
          actions_->ContentBlockingOf(view.settings_profile);
      view.engines =
          actions_->SearchEngines(view.settings_profile, &view.engine);
      // The framework gives nothing of a profile that is not loaded (:973,
      // :983); its load ends in OnProfileLoaded, which sends the state again.
      view.settings_loading = view.download_dir.empty() && view.engines.empty();
    }
    view.profiles = actions_->Profiles();
    // Delete needs a second stored Space, as on the strip (Mac
    // canDeleteSpace, SpaceManager.swift:1249-1254); the profile is locked
    // on the literal default Space id (Mac SpacesSettingsView.swift:239-242).
    const std::vector<SpaceInfo> spaces = actions_->StoredSpaces();
    for (const SpaceInfo& space : spaces) {
      view.spaces.push_back({space.id, space.name, space.icon, space.theme,
                             space.profile_id, spaces.size() > 1,
                             space.id == kDefaultSpaceId});
    }
    view.default_space = actions_->DefaultSpaceId();
    view.shortcuts = actions_->ShortcutGroups();
    view.pin_scope = PinScopeName(actions_->PinScope());
    view.developer_mode = actions_->DeveloperMode();
    view.double_click_close = actions_->DoubleClickToCloseTabs();
    view.group_tabs_from_links = actions_->GroupTabsOpenedFromLinks();
    view.restore_last_session = actions_->RestoreLastSession();
    view.always_show_url_path = actions_->AlwaysShowUrlPath();
    view.open_tab_indicators = actions_->ShowOpenTabIndicators();
    view.unloaded_tab_indicators = actions_->ShowUnloadedTabIndicators();
    view.keep_pinned_tabs_loaded = actions_->KeepPinnedTabsLoaded();
    view.auto_picture_in_picture = actions_->AutoPictureInPicture();
    view.peek_view = actions_->PeekViewEnabled();
    view.auto_peek_view = actions_->AutoPeekViewEnabled();
    view.auto_peek_same_site = actions_->AutoPeekSameSiteLinks();
    view.peek_panel_size = actions_->PeekPanelSize();
    view.default_browser = DefaultBrowserText(actions_->DefaultBrowserStatus());
    view.appearance = actions_->Appearance();
    view.agent_access = actions_->AgentAccess();
    view.unstyled_operating_page = actions_->UnstyledOperatingPage();
    view.user_space_operations = actions_->UserSpaceOperations();
    // One row per listed profile; stored ids that are not listed any more
    // stay in the store and are not shown.
    const std::vector<std::string> disallowed =
        actions_->AgentDisallowedProfiles();
    for (const ProfileEntry& profile : view.profiles) {
      view.agent_profiles.push_back(
          {profile.id, profile.name,
           std::find(disallowed.begin(), disallowed.end(), profile.id) ==
               disallowed.end()});
    }
  }
  for (const SkillTarget& target : SkillTargets()) {
    view.skill_targets.push_back(
        {target.id, target.name, SkillDisplayFolder(target),
         !skill_home_.empty() &&
             SkillInstalled(skill_home_, skill_dir_, target),
         target.image});
  }
  view.skill_question = skill_question_;
  view.skill_installed = notice_installed_;
  view.skill_failed = notice_failed_;
  // A pick waiting for its retry belongs to its card alone.
  if (retry_profile_ != view.settings_profile) {
    DropRetry();
  } else if (!retry_profile_.empty()) {
    view.engine = retry_keyword_;  // The pick stays while it is tried.
  }
  view.created = created_;
  view.space_create_request = space_create_request_;
  view.space_create_ok = space_create_ok_;
  view.content_blocking_add = content_blocking_add_;
  view.shortcut_key = shortcut_key_;
  view.shortcut_save_failed = shortcut_save_failed_;
  view.rename_failed = rename_failed_;
  view.delete_failed = delete_failed_;
  view.pin_scope_result = pin_scope_result_;
  view.sync = sync_.View();
  std::string json = MakeSettingsState(view);
  // The URL rules editor's members, added to the same state object (the
  // state's other members are client/shell_json's).
  if (std::optional<base::DictValue> state =
          base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC)) {
    base::DictValue& members = *state;
    std::vector<std::string> order;
    if (actions_) {
      for (const SpaceInfo& space : actions_->StoredSpaces()) {
        order.push_back(space.id);
      }
    }
    // The rules are UrlRulesJson's, read back: its text is a list.
    if (std::optional<base::Value> rules = base::JSONReader::Read(
            UrlRulesJson(UrlRulesInEditorOrder(
                actions_ ? actions_->UrlRules() : std::vector<UrlRule>(),
                order)),
            base::JSON_PARSE_RFC)) {
      members.Set("url_rules", std::move(*rules));
    }
    if (open_url_rules_) {
      members.Set("url_rules_open", true);
    }
    if (!url_rules_result_.empty()) {
      members.Set("url_rules_result", url_rules_result_);
    }
    std::string rewritten = WriteJson(members);
    WipeSecret(&json);  // It may carry the setup's recovery code.
    json = std::move(rewritten);
  }
  open_url_rules_ = false;
  host_->PostToShellPage(one_.shell(), json.c_str());
  // The state carried the setup's recovery code: the client's copies go
  // (base::Value's own buffers are not wiped).
  if (view.sync && view.sync->setup &&
      !view.sync->setup->recovery_code.empty()) {
    WipeSecret(&view.sync->setup->recovery_code);
    WipeSecret(&json);
  }
  if (view.settings_loading) {
    reread_for_.clear();  // Its data, when it comes, is its first.
  } else if (view.settings_profile != reread_for_) {
    reread_for_ = view.settings_profile;
    ++reread_generation_;
    rereads_left_ = std::size(kRereadMs);
    for (const int32_t delay_ms : kRereadMs) {
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, one_.shell(), Intent::kReread, std::string(),
                     view.settings_profile, std::string(), reread_generation_,
                     std::string(), std::string(), std::string(), std::string(),
                     NoRows(), NoIds()},
          delay_ms);
    }
  }
}

std::optional<ProfileEntry> SettingsWindow::Find(
    const std::string& profile) const {
  if (actions_) {
    for (const ProfileEntry& entry : actions_->Profiles()) {
      if (entry.id == profile) {
        return entry;
      }
    }
  }
  return std::nullopt;
}

bool SettingsWindow::Listed(const std::string& profile) const {
  return Find(profile).has_value();
}

bool SettingsWindow::HasSpace(const std::string& profile) const {
  const std::optional<ProfileEntry> entry = Find(profile);
  return entry && entry->space_count > 0;
}

bool SettingsWindow::HasStoredSpace(const std::string& id) const {
  if (!actions_) {
    return false;
  }
  for (const SpaceInfo& space : actions_->StoredSpaces()) {
    if (space.id == id) {
      return true;
    }
  }
  return false;
}

std::optional<SettingsContentBlockingList> SettingsWindow::FilterList(
    const std::string& profile,
    const std::string& list_id) const {
  if (!Listed(profile)) {
    return std::nullopt;
  }
  const std::optional<SettingsContentBlocking> blocking =
      actions_->ContentBlockingOf(profile);
  if (!blocking) {
    return std::nullopt;
  }
  const auto list = std::ranges::find(blocking->lists, list_id,
                                      &SettingsContentBlockingList::id);
  if (list == blocking->lists.end()) {
    return std::nullopt;
  }
  return *list;
}

std::string SettingsWindow::CardProfile() const {
  return !shown_.empty() && Listed(shown_) ? shown_
                                           : actions_->SettingsProfile();
}

void SettingsWindow::ProfileCreated(const std::string& profile_id) {
  created_ = profile_id;
  Send();
  created_.clear();
}

void SettingsWindow::ContentBlockingAdded(const std::string& request,
                                          bool ok,
                                          const std::string& error) {
  if (one_.shell() == 0) {
    return;
  }
  content_blocking_add_ = {.request = request, .ok = ok, .error = error};
  Send();
}

void SettingsWindow::ShortcutKeyTaken(phi_framework::PhiShellChord chord) {
  shortcut_key_ = chord;
  Send();
  shortcut_key_.reset();
}

void SettingsWindow::ShortcutSaveFailed() {
  shortcut_save_failed_ = true;
  Send();
  shortcut_save_failed_ = false;
}

void SettingsWindow::RenameFailed() {
  rename_failed_ = true;
  Send();
  rename_failed_ = false;
}

void SettingsWindow::DeleteFailed(SettingsView::DeleteFailure why) {
  delete_failed_ = why;
  Send();
  delete_failed_ = SettingsView::DeleteFailure::kNone;
}

void SettingsWindow::OnPageMessage(phi_framework::ShellId shell,
                                   const char* json) {
  if (!Owns(shell) || !json) {
    return;
  }
  std::vector<UrlRuleRow> rows;
  std::vector<std::string> removed_ids;
  if (ParseUrlRulesSave(json, &rows, &removed_ids)) {
    host_->PostTask(
        &SettingsWindow::RunPosted,
        new Posted{this, shell, Intent::kSaveUrlRules, std::string(),
                   std::string(), std::string(), 0, std::string(),
                   std::string(), std::string(), std::string(), std::move(rows),
                   std::move(removed_ids)},
        0);
    return;
  }
  SettingsMessage message;
  if (!ParseSettingsMessage(json, &message)) {
    return;
  }
  Intent intent = Intent::kClose;
  switch (message.type) {
    case SettingsMessage::Type::kSignOut:
      intent = Intent::kSignOut;
      break;
    case SettingsMessage::Type::kClose:
      intent = Intent::kClose;
      break;
    case SettingsMessage::Type::kLayoutMode:
      if (!LayoutModeFromName(message.text)) {
        return;
      }
      intent = Intent::kLayoutMode;
      break;
    case SettingsMessage::Type::kNewTabsAtTop:
      if (message.text != "on" && message.text != "off") {
        return;
      }
      intent = Intent::kNewTabsAtTop;
      break;
    case SettingsMessage::Type::kNewTab:
      if (message.text != "ntp" && message.text != "omnibox") {
        return;
      }
      intent = Intent::kNewTab;
      break;
    case SettingsMessage::Type::kEngine:
      intent = Intent::kEngine;
      ++picks_posted_;
      break;
    case SettingsMessage::Type::kOpenPage:
      message.text = DataPageUrl(message.text);
      if (message.text.empty()) {
        return;
      }
      intent = Intent::kOpenPage;
      break;
    case SettingsMessage::Type::kOpenSettings:
      intent = Intent::kOpenSettings;
      break;
    case SettingsMessage::Type::kSetDefaultBrowser:
      intent = Intent::kSetDefaultBrowser;
      break;
    case SettingsMessage::Type::kCheckDefaultBrowser:
      intent = Intent::kCheckDefaultBrowser;
      break;
    case SettingsMessage::Type::kChooseFolder:
      intent = Intent::kChooseFolder;
      break;
    case SettingsMessage::Type::kCreateProfile:
      intent = Intent::kCreateProfile;
      break;
    case SettingsMessage::Type::kRenameProfile:
      intent = Intent::kRenameProfile;
      break;
    case SettingsMessage::Type::kDeleteProfile:
      intent = Intent::kDeleteProfile;
      break;
    case SettingsMessage::Type::kRenameSpace:
      intent = Intent::kRenameSpace;
      break;
    case SettingsMessage::Type::kDeleteSpace:
      intent = Intent::kDeleteSpace;
      break;
    case SettingsMessage::Type::kCreateSpace:
      intent = Intent::kCreateSpace;
      break;
    case SettingsMessage::Type::kSpaceProfile:
      intent = Intent::kSpaceProfile;
      break;
    case SettingsMessage::Type::kShowProfile:
      intent = Intent::kShowProfile;
      break;
    case SettingsMessage::Type::kHideProfile:
      intent = Intent::kHideProfile;
      break;
    case SettingsMessage::Type::kPeekPanelSize:
      if (message.text != PeekSizeName(PeekSizeFromName(message.text))) {
        return;
      }
      intent = Intent::kPeekPanelSize;
      break;
    case SettingsMessage::Type::kPeekView:
    case SettingsMessage::Type::kAutoPeekView:
    case SettingsMessage::Type::kAutoPeekSameSite:
    case SettingsMessage::Type::kDeveloperMode:
    case SettingsMessage::Type::kDoubleClickClose:
    case SettingsMessage::Type::kGroupTabsFromLinks:
    case SettingsMessage::Type::kRestoreLastSession:
    case SettingsMessage::Type::kAlwaysShowUrlPath:
    case SettingsMessage::Type::kOpenTabIndicators:
    case SettingsMessage::Type::kUnloadedTabIndicators:
    case SettingsMessage::Type::kKeepPinnedTabsLoaded:
    case SettingsMessage::Type::kAutoPictureInPicture:
    case SettingsMessage::Type::kAgentAccess:
    case SettingsMessage::Type::kUnstyledOperatingPage:
    case SettingsMessage::Type::kUserSpaceOperations:
    case SettingsMessage::Type::kAgentProfile:
      if (message.text != "on" && message.text != "off") {
        return;
      }
      intent = message.type == SettingsMessage::Type::kDeveloperMode
                   ? Intent::kDeveloperMode
               : message.type == SettingsMessage::Type::kDoubleClickClose
                   ? Intent::kDoubleClickClose
               : message.type == SettingsMessage::Type::kGroupTabsFromLinks
                   ? Intent::kGroupTabsFromLinks
               : message.type == SettingsMessage::Type::kRestoreLastSession
                   ? Intent::kRestoreLastSession
               : message.type == SettingsMessage::Type::kAlwaysShowUrlPath
                   ? Intent::kAlwaysShowUrlPath
               : message.type == SettingsMessage::Type::kOpenTabIndicators
                   ? Intent::kOpenTabIndicators
               : message.type == SettingsMessage::Type::kUnloadedTabIndicators
                   ? Intent::kUnloadedTabIndicators
               : message.type == SettingsMessage::Type::kKeepPinnedTabsLoaded
                   ? Intent::kKeepPinnedTabsLoaded
               : message.type == SettingsMessage::Type::kAutoPictureInPicture
                   ? Intent::kAutoPictureInPicture
               : message.type == SettingsMessage::Type::kPeekView
                   ? Intent::kPeekView
               : message.type == SettingsMessage::Type::kAutoPeekView
                   ? Intent::kAutoPeekView
               : message.type == SettingsMessage::Type::kAutoPeekSameSite
                   ? Intent::kAutoPeekSameSite
               : message.type == SettingsMessage::Type::kAgentAccess
                   ? Intent::kAgentAccess
               : message.type == SettingsMessage::Type::kUnstyledOperatingPage
                   ? Intent::kUnstyledOperatingPage
               : message.type == SettingsMessage::Type::kUserSpaceOperations
                   ? Intent::kUserSpaceOperations
                   : Intent::kAgentProfile;
      break;
    case SettingsMessage::Type::kAppearance:
      if (AppearanceChoice(message.text) < 0) {
        return;
      }
      intent = Intent::kAppearance;
      break;
    case SettingsMessage::Type::kSkillInstall:
      if (message.text != "all" &&
          SkillTargetIndex(message.text) == SkillTargets().size()) {
        return;
      }
      intent = Intent::kSkillInstall;
      break;
    case SettingsMessage::Type::kSpaceIcon:
      intent = Intent::kSpaceIcon;
      break;
    case SettingsMessage::Type::kSpaceTheme:
      intent = Intent::kSpaceTheme;
      break;
    case SettingsMessage::Type::kSkillAnswer:
      if (message.text != "replace" && message.text != "cancel") {
        return;
      }
      intent = Intent::kSkillAnswer;
      break;
    case SettingsMessage::Type::kArchiveAfter:
      if (!ArchiveMinutes(message.text)) {
        return;
      }
      intent = Intent::kArchiveAfter;
      break;
    case SettingsMessage::Type::kContentBlockingOn:
    case SettingsMessage::Type::kContentBlockingOff:
      if (!ContentBlockingCategoryOf(message.text)) {
        return;
      }
      intent = message.type == SettingsMessage::Type::kContentBlockingOn
                   ? Intent::kContentBlockingOn
                   : Intent::kContentBlockingOff;
      break;
    // The list's id is checked when it runs.
    case SettingsMessage::Type::kContentBlockingListOn:
      intent = Intent::kContentBlockingListOn;
      break;
    case SettingsMessage::Type::kContentBlockingListOff:
      intent = Intent::kContentBlockingListOff;
      break;
    case SettingsMessage::Type::kContentBlockingDownload:
      intent = Intent::kContentBlockingDownload;
      break;
    case SettingsMessage::Type::kContentBlockingOpenSource:
      intent = Intent::kContentBlockingOpenSource;
      break;
    case SettingsMessage::Type::kContentBlockingAdd:
      // Checked again when it runs; here so that no long text waits for that.
      if (!Listed(message.profile_id)) {
        return;
      }
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, shell, Intent::kContentBlockingAdd, message.text,
                     message.profile_id, std::string(), 0, std::string(),
                     std::string(), std::string(), message.request, NoRows(),
                     NoIds(),
                     Posted::ListSource{std::move(message.url),
                                        std::move(message.rules)}},
          0);
      return;
    case SettingsMessage::Type::kContentBlockingRemove:
      intent = Intent::kContentBlockingRemove;
      break;
    case SettingsMessage::Type::kPinScope:
      if (!PinScopeOf(message.text)) {
        return;
      }
      intent = Intent::kPinScope;
      break;
    case SettingsMessage::Type::kSyncPaneShow:
      intent = Intent::kSyncPaneShow;
      break;
    case SettingsMessage::Type::kSyncPaneHide:
      intent = Intent::kSyncPaneHide;
      break;
    case SettingsMessage::Type::kSyncNow:
      intent = Intent::kSyncNow;
      break;
    case SettingsMessage::Type::kSyncSetUp:
      intent = Intent::kSyncSetUp;
      break;
    case SettingsMessage::Type::kSyncSignIn:
      intent = Intent::kSyncSignIn;
      break;
    case SettingsMessage::Type::kSyncKeyRetry:
      intent = Intent::kSyncKeyRetry;
      break;
    case SettingsMessage::Type::kSyncRemoveThisDevice:
      intent = Intent::kSyncRemoveThisDevice;
      break;
    case SettingsMessage::Type::kSyncReset:
      intent = Intent::kSyncReset;
      break;
    case SettingsMessage::Type::kSyncSetUpAgain:
      intent = Intent::kSyncSetUpAgain;
      break;
    case SettingsMessage::Type::kSyncCleanupRetry:
      intent = Intent::kSyncCleanupRetry;
      break;
    case SettingsMessage::Type::kSyncRequestApprove:
    case SettingsMessage::Type::kSyncRequestDeny:
      // The request's id travels as `request`, the code its
      // row showed as `text` (no secret).
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, shell,
                     message.type == SettingsMessage::Type::kSyncRequestApprove
                         ? Intent::kSyncRequestApprove
                         : Intent::kSyncRequestDeny,
                     message.verification_code, std::string(), std::string(), 0,
                     std::string(), std::string(), std::string(),
                     message.request_id, NoRows(), NoIds()},
          0);
      return;
    case SettingsMessage::Type::kSyncStartOverApprove:
    case SettingsMessage::Type::kSyncStartOverDecline:
      // The join row's id travels as `request`, the code the
      // step showed as `text` (no secret).
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{
              this, shell,
              message.type == SettingsMessage::Type::kSyncStartOverApprove
                  ? Intent::kSyncStartOverApprove
                  : Intent::kSyncStartOverDecline,
              message.verification_code, std::string(), std::string(), 0,
              std::string(), std::string(), std::string(), message.request_id,
              NoRows(), NoIds()},
          0);
      return;
    case SettingsMessage::Type::kSyncStartOverAnswerSeen:
      intent = Intent::kSyncStartOverAnswerSeen;
      break;
    case SettingsMessage::Type::kSyncOpenAccountPage:
      intent = Intent::kSyncOpenAccountPage;
      break;
    case SettingsMessage::Type::kSyncSetupBegin:
      intent = Intent::kSyncSetupBegin;
      break;
    case SettingsMessage::Type::kSyncSetupCodeSaved:
      intent = Intent::kSyncSetupCodeSaved;
      break;
    case SettingsMessage::Type::kSyncSetupShowAgain:
      intent = Intent::kSyncSetupShowAgain;
      break;
    case SettingsMessage::Type::kSyncSetupConfirm:
      // The code travels as the posted intent's text, which RunPosted wipes;
      // the parsed copy is wiped here.
      host_->PostTask(&SettingsWindow::RunPosted,
                      new Posted{this, shell, Intent::kSyncSetupConfirm,
                                 message.code, std::string(), std::string(), 0,
                                 std::string(), std::string(), std::string(),
                                 std::string(), NoRows(), NoIds()},
                      0);
      WipeSecret(&message.code);
      return;
    case SettingsMessage::Type::kSyncSetupRetry:
      intent = Intent::kSyncSetupRetry;
      break;
    case SettingsMessage::Type::kSyncSetupCancel:
      intent = Intent::kSyncSetupCancel;
      break;
    case SettingsMessage::Type::kSyncSetupDone:
      intent = Intent::kSyncSetupDone;
      break;
    // The pairing pages' menus' members travel in the Posted's strings
    // (settings_window.h, Intent).
    case SettingsMessage::Type::kSyncSetupChooseProfile:
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, shell, Intent::kSyncSetupChooseProfile,
                     message.account_profile, message.profile_id, std::string(),
                     0, std::string(), std::string(), std::string(),
                     std::string(), NoRows(), NoIds()},
          0);
      return;
    case SettingsMessage::Type::kSyncSetupChooseAccountProfile:
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, shell, Intent::kSyncSetupChooseAccountProfile,
                     message.text, message.account_profile, std::string(), 0,
                     std::string(), std::string(), std::string(),
                     message.adopted_by, NoRows(), NoIds()},
          0);
      return;
    case SettingsMessage::Type::kSyncSetupChooseSpace:
      host_->PostTask(
          &SettingsWindow::RunPosted,
          new Posted{this, shell, Intent::kSyncSetupChooseSpace,
                     message.account_space, std::string(), message.space_id, 0,
                     std::string(), std::string(), std::string(), std::string(),
                     NoRows(), NoIds()},
          0);
      return;
    case SettingsMessage::Type::kShortcutRecording:
      // Set here, not from a task: a chord the shell takes comes from the
      // next task and must find it.
      if (message.text == "on" || message.text == "off") {
        recording_ = message.text == "on";
      }
      return;
    case SettingsMessage::Type::kSetShortcut:
    case SettingsMessage::Type::kResetShortcut: {
      auto posted = std::make_unique<Posted>();
      posted->window = this;
      posted->shell = shell;
      posted->intent = Intent::kSetShortcut;
      posted->command_id = message.command_id;
      if (message.type == SettingsMessage::Type::kSetShortcut) {
        ShortcutOverride state;  // Disabled, the page's null.
        if (message.shortcut_key) {
          state.kind = ShortcutOverride::Kind::kCustom;
          state.key = *message.shortcut_key;
        }
        posted->shortcut = state;
      }
      host_->PostTask(&SettingsWindow::RunPosted, posted.release(), 0);
      return;
    }
    case SettingsMessage::Type::kSyncSetupPairingContinue:
      intent = Intent::kSyncSetupPairingContinue;
      break;
    case SettingsMessage::Type::kSyncSetupPairingBack:
      intent = Intent::kSyncSetupPairingBack;
      break;
    case SettingsMessage::Type::kSyncSetupFinish:
      intent = Intent::kSyncSetupFinish;
      break;
    case SettingsMessage::Type::kSyncSetupMerge:
      intent = Intent::kSyncSetupMerge;
      break;
    case SettingsMessage::Type::kSyncSetupUseAccount:
      intent = Intent::kSyncSetupUseAccount;
      break;
    case SettingsMessage::Type::kSyncSetupBackToMethod:
      intent = Intent::kSyncSetupBackToMethod;
      break;
    case SettingsMessage::Type::kSyncSetupReplace:
      intent = Intent::kSyncSetupReplace;
      break;
    case SettingsMessage::Type::kSyncSetupReplaceRetry:
      intent = Intent::kSyncSetupReplaceRetry;
      break;
    case SettingsMessage::Type::kSyncSetupRequestApproval:
      intent = Intent::kSyncSetupRequestApproval;
      break;
    case SettingsMessage::Type::kSyncSetupChooseCode:
      intent = Intent::kSyncSetupChooseCode;
      break;
    case SettingsMessage::Type::kSyncSetupUseCode:
      intent = Intent::kSyncSetupUseCode;
      break;
    // Starting sync over: checked against the page by the
    // pane.
    case SettingsMessage::Type::kSyncSetupStartOver:
      intent = Intent::kSyncSetupStartOver;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverBack:
      intent = Intent::kSyncSetupStartOverBack;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverAgain:
      intent = Intent::kSyncSetupStartOverAgain;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverContinue:
      intent = Intent::kSyncSetupStartOverContinue;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverSignInCancel:
      intent = Intent::kSyncSetupStartOverSignInCancel;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverCancelRequest:
      intent = Intent::kSyncSetupStartOverCancelRequest;
      break;
    case SettingsMessage::Type::kSyncSetupStartOverFinish:
      intent = Intent::kSyncSetupStartOverFinish;
      break;
    case SettingsMessage::Type::kSyncSetupJoin:
      // As kSyncSetupConfirm: the code travels as
      // the posted intent's text, which RunPosted wipes; the parsed copy is
      // wiped here.
      host_->PostTask(&SettingsWindow::RunPosted,
                      new Posted{this, shell, Intent::kSyncSetupJoin,
                                 message.code, std::string(), std::string(), 0,
                                 std::string(), std::string(), std::string(),
                                 std::string(), NoRows(), NoIds()},
                      0);
      WipeSecret(&message.code);
      return;
  }
  host_->PostTask(
      &SettingsWindow::RunPosted,
      new Posted{this, shell, intent, message.text, message.profile_id,
                 message.space_id, 0, message.icon, message.theme,
                 message.color, message.request, NoRows(), NoIds()},
      0);
}

void SettingsWindow::RunPosted(void* context) {
  std::unique_ptr<Posted> posted(static_cast<Posted*>(context));
  SettingsWindow* window = posted->window;
  if (!window->Owns(posted->shell)) {
    if (posted->intent == Intent::kSyncSetupConfirm ||
        posted->intent == Intent::kSyncSetupJoin) {
      WipeSecret(&posted->text);
    }
    return;
  }
  switch (posted->intent) {
    case Intent::kSignOut:
      if (window->actions_) {
        window->actions_->SignOut();
      }
      break;
    case Intent::kClose:
      // The page's Escape: the user's close.
      window->UserClose();
      break;
    case Intent::kPeekView:
      if (window->actions_) {
        window->actions_->SetPeekViewEnabled(posted->text == "on");
      }
      break;
    case Intent::kAutoPeekView:
      if (window->actions_) {
        window->actions_->SetAutoPeekViewEnabled(posted->text == "on");
      }
      break;
    case Intent::kAutoPeekSameSite:
      if (window->actions_) {
        window->actions_->SetAutoPeekSameSiteLinks(posted->text == "on");
      }
      break;
    case Intent::kPeekPanelSize:
      if (window->actions_) {
        window->actions_->SetPeekPanelSize(PeekSizeFromName(posted->text));
      }
      break;
    case Intent::kLayoutMode:
      if (window->actions_) {
        if (const std::optional<LayoutMode> mode =
                LayoutModeFromName(posted->text)) {
          window->actions_->SetLayoutMode(*mode);
        }
      }
      break;
    case Intent::kNewTabsAtTop:
      if (window->actions_) {
        window->actions_->SetNewTabsAtTop(posted->text == "on");
      }
      break;
    case Intent::kNewTab:
      if (window->actions_) {
        window->actions_->SetNewTabOpensOmnibox(posted->text == "omnibox");
      }
      break;
    case Intent::kEngine:
      --window->picks_posted_;
      window->SetEngine(posted->profile_id, posted->text);
      break;
    case Intent::kOpenPage:
      // Checked when it runs: the page's disabled rows are not the guard, and
      // the last Space of the profile may have gone since the press.
      if (window->HasSpace(posted->profile_id)) {
        window->actions_->OpenDataPage(posted->profile_id, posted->text);
      }
      break;
    case Intent::kSetDefaultBrowser:
      if (window->actions_) {
        window->actions_->SetAsDefaultBrowser();
      }
      break;
    case Intent::kCheckDefaultBrowser:
      if (window->actions_) {
        window->actions_->CheckDefaultBrowser();
      }
      break;
    case Intent::kOpenSettings:
      // Mac AdvancedSettingsView.swift:404-410 opens it in the active
      // window's current Space; here that Space's profile, with the guard
      // of the three rows (a profile no Space uses has no tab to open in).
      if (window->actions_) {
        const std::string profile = window->actions_->SettingsProfile();
        if (window->HasSpace(profile)) {
          window->actions_->OpenDataPage(profile, "chrome://settings");
        }
      }
      break;
    case Intent::kChooseFolder:
      window->ChooseFolder(posted->profile_id);
      break;
    case Intent::kCreateProfile:
      if (window->actions_) {
        window->actions_->CreateProfile(posted->text);
      }
      break;
    case Intent::kSetShortcut:
      if (window->actions_) {
        window->actions_->SetShortcut(posted->command_id, posted->shortcut);
      }
      break;
    case Intent::kRenameProfile:
      if (window->actions_) {
        window->actions_->RenameProfile(posted->profile_id, posted->text);
      }
      break;
    case Intent::kSpaceIcon:
    case Intent::kSpaceTheme:
      // Checked when it runs: only the stored Spaces the page lists (never an
      // Incognito or agent Space), and the Space may have gone since the
      // press. The value's rule is the strip's function's.
      if (window->actions_ && window->HasStoredSpace(posted->space_id)) {
        if (posted->intent == Intent::kSpaceIcon) {
          window->actions_->SetSpaceIcon(posted->space_id, posted->text);
        } else {
          window->actions_->SetSpaceTheme(posted->space_id, posted->text);
        }
      }
      break;
    case Intent::kDeleteProfile:
      if (window->actions_) {
        window->actions_->DeleteProfile(posted->profile_id);
      }
      break;
    case Intent::kRenameSpace:
      if (window->actions_) {
        window->actions_->RenameSpace(posted->space_id, posted->text);
      }
      break;
    case Intent::kDeleteSpace:
      if (window->actions_) {
        window->actions_->DeleteSpace(posted->space_id);
      }
      break;
    case Intent::kCreateSpace:
      if (window->actions_) {
        // The answer is in the state that follows, and in every later one,
        // under the page's own token.
        window->space_create_ok_ = window->actions_->CreateSpace(
            posted->text, posted->profile_id, posted->icon, posted->theme,
            posted->color);
        window->space_create_request_ = posted->request;
        window->Send();
      }
      break;
    case Intent::kSpaceProfile:
      if (window->actions_) {
        window->actions_->ChangeSpaceProfile(posted->space_id,
                                             posted->profile_id);
      }
      break;
    // The Sync pane checks each against what it shows.
    case Intent::kSyncPaneShow:
      window->sync_.Show();
      break;
    case Intent::kSyncPaneHide:
      window->sync_.Hide();
      break;
    case Intent::kSyncNow:
      window->sync_.SyncNow();
      break;
    case Intent::kSyncSetUp:
      window->sync_.SetUp();
      break;
    case Intent::kSyncSignIn:
      window->sync_.SignIn();
      break;
    case Intent::kSyncKeyRetry:
      window->sync_.KeyRetry();
      break;
    // The cleanup: the pane checks each.
    case Intent::kSyncRemoveThisDevice:
      window->sync_.Cleanup(SyncCleanupAction::kRemoveThisDevice);
      break;
    case Intent::kSyncReset:
      window->sync_.Cleanup(SyncCleanupAction::kResetAccountSyncData);
      break;
    case Intent::kSyncSetUpAgain:
      window->sync_.Cleanup(SyncCleanupAction::kSetUpAgain);
      break;
    case Intent::kSyncCleanupRetry:
      window->sync_.CleanupRetry();
      break;
    // The decision on a request to join: the
    // pane checks each against the rows it lists.
    case Intent::kSyncRequestApprove:
      window->sync_.RequestApprove(posted->request, posted->text);
      break;
    case Intent::kSyncRequestDeny:
      window->sync_.RequestDeny(posted->request);
      break;
    // The answer to a request to start sync over: the pane
    // checks each; the account page only after it dismissed
    // a declined answer (Mac DataCoreSyncPaneView.swift:794-798).
    case Intent::kSyncStartOverApprove:
      window->sync_.StartOverApprove(posted->request, posted->text);
      break;
    case Intent::kSyncStartOverDecline:
      window->sync_.StartOverDecline(posted->request);
      break;
    case Intent::kSyncStartOverAnswerSeen:
      window->sync_.StartOverAnswerSeen();
      break;
    case Intent::kSyncOpenAccountPage:
      if (window->sync_.StartOverOpenAccountPage() && window->actions_) {
        window->actions_->OpenAccountPage();
      }
      break;
    // The setup's layer: the pane checks
    // each against the page the setup shows.
    case Intent::kSyncSetupBegin:
      window->sync_.SetupBegin();
      break;
    case Intent::kSyncSetupCodeSaved:
      window->sync_.SetupCodeSaved();
      break;
    case Intent::kSyncSetupShowAgain:
      window->sync_.SetupShowAgain();
      break;
    case Intent::kSyncSetupConfirm:
      // Wipes the text whether it was taken or not.
      window->sync_.SetupConfirm(&posted->text);
      break;
    case Intent::kSyncSetupRetry:
      window->sync_.SetupRetry();
      break;
    case Intent::kSyncSetupCancel:
      window->sync_.SetupCancel();
      break;
    case Intent::kSyncSetupDone:
      window->sync_.SetupDone();
      break;
    // The join: the pane checks each against
    // the page the setup shows.
    case Intent::kSyncSetupChooseProfile:
      window->sync_.SetupChooseProfile(posted->profile_id, posted->text);
      break;
    case Intent::kSyncSetupChooseAccountProfile:
      window->sync_.SetupChooseAccountProfile(posted->profile_id, posted->text,
                                              posted->request);
      break;
    case Intent::kSyncSetupChooseSpace:
      window->sync_.SetupChooseSpace(posted->space_id, posted->text);
      break;
    case Intent::kSyncSetupPairingContinue:
      window->sync_.SetupPairingContinue();
      break;
    case Intent::kSyncSetupPairingBack:
      window->sync_.SetupPairingBack();
      break;
    case Intent::kSyncSetupFinish:
      window->sync_.SetupFinish();
      break;
    case Intent::kSyncSetupMerge:
      window->sync_.SetupMerge();
      break;
    case Intent::kSyncSetupUseAccount:
      window->sync_.SetupUseAccount();
      break;
    case Intent::kSyncSetupBackToMethod:
      window->sync_.SetupBackToMethod();
      break;
    case Intent::kSyncSetupReplace:
      window->sync_.SetupReplace();
      break;
    case Intent::kSyncSetupReplaceRetry:
      window->sync_.SetupReplaceRetry();
      break;
    case Intent::kSyncSetupRequestApproval:
      window->sync_.SetupRequestApproval();
      break;
    case Intent::kSyncSetupChooseCode:
      window->sync_.SetupChooseCode();
      break;
    case Intent::kSyncSetupUseCode:
      window->sync_.SetupUseCode();
      break;
    case Intent::kSyncSetupJoin:
      // Wipes the text whether it was taken or not.
      window->sync_.SetupJoin(&posted->text);
      break;
    case Intent::kSyncSetupStartOver:
      window->sync_.SetupStartOver();
      break;
    case Intent::kSyncSetupStartOverBack:
      window->sync_.SetupStartOverBack();
      break;
    case Intent::kSyncSetupStartOverAgain:
      window->sync_.SetupStartOverAgain();
      break;
    case Intent::kSyncSetupStartOverContinue:
      window->sync_.SetupStartOverContinue();
      break;
    case Intent::kSyncSetupStartOverSignInCancel:
      window->sync_.SetupStartOverSignInCancel();
      break;
    case Intent::kSyncSetupStartOverCancelRequest:
      window->sync_.SetupStartOverCancelRequest();
      break;
    case Intent::kSyncSetupStartOverFinish:
      window->sync_.SetupStartOverFinish();
      break;
    case Intent::kShowProfile:
      if (window->Listed(posted->profile_id)) {
        window->shown_ = posted->profile_id;
        // Mac reads it as the section appears and at a change of profile
        // (ContentBlockingSettingsSection.swift:22-31, :82-83).
        window->actions_->RefreshContentBlocking(posted->profile_id);
        window->Send();
      }
      break;
    case Intent::kHideProfile:
      if (posted->profile_id == window->retry_profile_) {
        window->DropRetry();
        window->Send();
      }
      break;
    case Intent::kDeveloperMode:
      if (window->actions_) {
        window->actions_->SetDeveloperMode(posted->text == "on");
      }
      break;
    case Intent::kDoubleClickClose:
      if (window->actions_) {
        window->actions_->SetDoubleClickToCloseTabs(posted->text == "on");
      }
      break;
    case Intent::kGroupTabsFromLinks:
      if (window->actions_) {
        window->actions_->SetGroupTabsOpenedFromLinks(posted->text == "on");
      }
      break;
    case Intent::kRestoreLastSession:
      if (window->actions_) {
        window->actions_->SetRestoreLastSession(posted->text == "on");
      }
      break;
    case Intent::kAlwaysShowUrlPath:
      if (window->actions_) {
        window->actions_->SetAlwaysShowUrlPath(posted->text == "on");
      }
      break;
    case Intent::kOpenTabIndicators:
      if (window->actions_) {
        window->actions_->SetShowOpenTabIndicators(posted->text == "on");
      }
      break;
    case Intent::kUnloadedTabIndicators:
      if (window->actions_) {
        window->actions_->SetShowUnloadedTabIndicators(posted->text == "on");
      }
      break;
    case Intent::kKeepPinnedTabsLoaded:
      if (window->actions_) {
        window->actions_->SetKeepPinnedTabsLoaded(posted->text == "on");
      }
      break;
    case Intent::kAutoPictureInPicture:
      if (window->actions_) {
        window->actions_->SetAutoPictureInPicture(posted->text == "on");
      }
      break;
    case Intent::kAppearance:
      if (window->actions_) {
        window->actions_->SetAppearance(AppearanceChoice(posted->text));
      }
      break;
    case Intent::kAgentAccess:
      // The switch is on the Developer pane, which exists only while
      // Developer mode is on: turning agents in without it is not a thing
      // the page can ask. Off is always taken.
      if (window->actions_ &&
          (posted->text == "off" || window->actions_->DeveloperMode())) {
        window->actions_->SetAgentAccess(posted->text == "on");
      }
      break;
    case Intent::kUnstyledOperatingPage:
      if (window->actions_) {
        window->actions_->SetUnstyledOperatingPage(posted->text == "on");
      }
      break;
    case Intent::kUserSpaceOperations:
      if (window->actions_) {
        window->actions_->SetUserSpaceOperations(posted->text == "on");
      }
      break;
    case Intent::kAgentProfile:
      if (window->actions_ && window->Listed(posted->profile_id)) {
        window->actions_->SetAgentProfileAllowed(posted->profile_id,
                                                 posted->text == "on");
      }
      break;
    case Intent::kSkillInstall:
      window->StartSkillInstall(posted->text);
      break;
    case Intent::kSkillAnswer:
      window->AnswerSkillQuestion(posted->text == "replace");
      break;
    case Intent::kArchiveAfter:
      // Checked when it runs: the profile may have gone since the press.
      if (const std::optional<int> minutes = ArchiveMinutes(posted->text);
          minutes && window->actions_ && window->Listed(posted->profile_id)) {
        const bool saved = window->actions_->SetArchiveAfterMinutes(
            posted->profile_id, *minutes);
        if (saved) {
          window->archive_failed_.clear();
        } else {
          window->archive_failed_ = posted->profile_id;
        }
        window->Send();
      }
      break;
    // Checked when they run, as kArchiveAfter. The state that follows says
    // what came of it.
    case Intent::kContentBlockingOn:
    case Intent::kContentBlockingOff:
      if (const std::optional<ContentBlockingCategory> category =
              ContentBlockingCategoryOf(posted->text);
          category && window->Listed(posted->profile_id)) {
        window->actions_->SetContentBlockingCategory(
            posted->profile_id, *category,
            posted->intent == Intent::kContentBlockingOn);
      }
      break;
    case Intent::kContentBlockingListOn:
    case Intent::kContentBlockingListOff:
      if (window->FilterList(posted->profile_id, posted->text)) {
        window->actions_->SetContentBlockingList(
            posted->profile_id, posted->text,
            posted->intent == Intent::kContentBlockingListOn);
      }
      break;
    case Intent::kContentBlockingDownload:
      if (window->FilterList(posted->profile_id, posted->text)) {
        window->actions_->DownloadContentBlockingList(posted->profile_id,
                                                      posted->text);
      }
      break;
    case Intent::kContentBlockingOpenSource:
      // The address is the framework's, never the page's, and only a web one
      // is opened; the Space is checked as for set_open.
      if (const std::optional<SettingsContentBlockingList> list =
              window->FilterList(posted->profile_id, posted->text);
          list && IsWebAddress(list->homepage) &&
          window->HasSpace(posted->profile_id)) {
        window->actions_->OpenDataPage(posted->profile_id, list->homepage);
      }
      break;
    case Intent::kContentBlockingAdd:
      if (const std::optional<Posted::ListSource> source =
              std::move(posted->source);
          source && window->Listed(posted->profile_id)) {
        if (source->rules.size() > kMaxFilterRulesBytes) {
          window->ContentBlockingAdded(posted->request, false,
                                       "the rules are too long");
        } else {
          window->actions_->AddContentBlockingCustomList(
              posted->profile_id, posted->text, source->url, source->rules,
              posted->request);
        }
      }
      break;
    case Intent::kContentBlockingRemove:
      // The catalog's lists stay: only the user's own can be removed.
      if (const std::optional<SettingsContentBlockingList> list =
              window->FilterList(posted->profile_id, posted->text);
          list && list->custom) {
        window->actions_->RemoveContentBlockingCustomList(posted->profile_id,
                                                          posted->text);
      }
      break;
    case Intent::kPinScope:
      // Answered in the state that follows, whatever came of it (no actions:
      // no store): the page waits for it, its picker disabled meanwhile (Mac
      // SpacesSettingsView.swift:527).
      {
        // The text was checked when the message came.
        const std::optional<PinnedTabScope> scope = PinScopeOf(posted->text);
        window->pin_scope_result_ = PinScopeChangeName(
            window->actions_ && scope
                ? window->actions_->ChangePinScope(*scope, posted->space_id)
                : PinScopeChange::kUnavailable);
      }
      window->Send();
      window->pin_scope_result_.clear();
      break;
    case Intent::kSaveUrlRules:
      window->url_rules_result_ =
          window->SaveUrlRules(posted->rows, posted->removed_ids) ? "saved"
                                                                  : "failed";
      window->Send();
      window->url_rules_result_.clear();
      break;
    case Intent::kReread:
      window->Reread(posted->profile_id, posted->generation);
      break;
  }
}

bool SettingsWindow::SaveUrlRules(const std::vector<UrlRuleRow>& rows,
                                  const std::vector<std::string>& removed_ids) {
  if (!actions_) {
    return false;
  }
  // Compared with the store as it is now (Mac reloads before it computes,
  // SpaceURLRulesEditor.swift:321-326).
  const std::vector<UrlRule> stored = actions_->UrlRules();
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, removed_ids, stored);
  if (edits.empty()) {
    return true;  // Nothing to write: the store is not called (Mac :327-328).
  }
  // A rule goes to a new target only when the editor offers it (a stored
  // Space or the generic Incognito; Mac ruleTargetSpaces, ED:120-123, less
  // Kiosk): the page's menu is not the guard, and the Space may have
  // gone since the pick.
  for (const UrlRuleEdit& edit : edits.upserts) {
    const auto old =
        std::find_if(stored.begin(), stored.end(),
                     [&](const UrlRule& rule) { return rule.id == edit.id; });
    const bool moves = edit.id.empty() ||
                       (old != stored.end() && old->space_id != edit.space_id);
    if (moves && edit.space_id != kIncognitoRuleTarget &&
        !HasStoredSpace(edit.space_id)) {
      return false;
    }
  }
  return actions_->ApplyUrlRuleEdits(edits.upserts, edits.deleted_ids);
}

void SettingsWindow::StartSkillInstall(const std::string& which) {
  // The row exists only while agents are allowed in (Windows
  // phi_settings_window.cc:4030-4041); the page's rows are not the guard.
  // One install at a time: a pick while a question is open is dropped.
  if (!actions_ || !actions_->AgentAccess() || !skill_queue_.empty()) {
    return;
  }
  skill_all_ = which == "all";
  if (skill_all_) {
    for (size_t i = 0; i < SkillTargets().size(); ++i) {
      skill_queue_.push_back(i);
    }
  } else {
    skill_queue_.push_back(SkillTargetIndex(which));
  }
  ContinueSkillInstall();
}

void SettingsWindow::AnswerSkillQuestion(bool replace) {
  if (skill_question_.empty()) {
    return;  // Nobody asked, or it was answered already.
  }
  skill_question_.clear();
  if (!actions_ || !actions_->AgentAccess()) {
    // The row went with the switch: the install ends, nothing is changed.
    skill_queue_.clear();
    skill_succeeded_.clear();
    skill_failed_.clear();
    Send();
    return;
  }
  const size_t target = skill_queue_.front();
  skill_queue_.erase(skill_queue_.begin());
  if (replace) {
    // Only now is anything removed, and only for this target: the
    // installer looks at the path again with the user's consent.
    const SkillInstallResult result = InstallSkill(
        skill_home_, skill_dir_, SkillTargets()[target], /*replace=*/true);
    RecordSkillResult(target, result.error);
  }
  ContinueSkillInstall();
}

void SettingsWindow::ContinueSkillInstall() {
  while (!skill_queue_.empty()) {
    const size_t target = skill_queue_.front();
    const SkillInstallResult result = InstallSkill(
        skill_home_, skill_dir_, SkillTargets()[target], /*replace=*/false);
    if (result.outcome == SkillInstallResult::Outcome::kNeedsConsent) {
      skill_question_ = result.path;  // Mac confirmSkillOverwrite :850-864.
      Send();
      return;
    }
    skill_queue_.erase(skill_queue_.begin());
    RecordSkillResult(target, result.error);
  }
  // Mac installSkill :833-848 (one target: its name, or the message alone)
  // and installAll :746-768 (the failures as "name: message" when any,
  // else every name; nothing when all were cancelled).
  if (!skill_failed_.empty()) {
    notice_failed_ = std::move(skill_failed_);
  } else {
    notice_installed_ = std::move(skill_succeeded_);
  }
  skill_failed_.clear();
  skill_succeeded_.clear();
  Send();
  notice_installed_.clear();
  notice_failed_.clear();
}

void SettingsWindow::RecordSkillResult(size_t target,
                                       const std::string& error) {
  const char* name = SkillTargets()[target].name;
  if (error.empty()) {
    skill_succeeded_.push_back(name);
  } else {
    skill_failed_.push_back(skill_all_ ? name + (": " + error) : error);
  }
}

void SettingsWindow::SetEngine(const std::string& profile,
                               const std::string& keyword) {
  if (!Listed(profile)) {
    return;
  }
  // Only an engine the framework offers now.
  std::string selected;
  bool offered = false;
  for (const SettingsSearchEngine& engine :
       actions_->SearchEngines(profile, &selected)) {
    offered = offered || engine.keyword == keyword;
  }
  if (!offered) {
    return;
  }
  DropRetry();  // This pick replaces an earlier one.
  if (!actions_->SetDefaultSearchEngine(profile, keyword) &&
      profile == reread_for_ && rereads_left_ > 0) {
    retry_profile_ = profile;
    retry_keyword_ = keyword;
  }
  // What the framework has now: the new default, or the old one after a
  // refusal that will not be tried again (Mac :344-346); a pick still to be
  // tried is shown as picked.
  Send();
}

void SettingsWindow::Reread(const std::string& profile, int generation) {
  // An earlier posting's, or another card's, is of no use.
  if (generation != reread_generation_ || profile != CardProfile()) {
    return;
  }
  --rereads_left_;
  if (picks_posted_ > 0) {
    return;  // The pick's own task sends what comes of it.
  }
  RetryEngine();
  Send();
}

void SettingsWindow::RetryEngine() {
  if (retry_profile_.empty() || retry_profile_ != CardProfile()) {
    return;
  }
  if (actions_->SetDefaultSearchEngine(retry_profile_, retry_keyword_) ||
      rereads_left_ == 0) {
    DropRetry();
  }
}

void SettingsWindow::Forget() {
  // An install waiting for an answer ends here: the target asked about is
  // left as it was.
  skill_queue_.clear();
  skill_question_.clear();
  skill_succeeded_.clear();
  skill_failed_.clear();
  shown_.clear();
  reread_for_.clear();
  DropRetry();
  picks_posted_ = 0;
  folder_shell_ = 0;
  folder_profile_.clear();
  archive_failed_.clear();
  recording_ = false;
  content_blocking_add_.reset();
  // The pane's source and its tick go with the window.
  sync_.Forget();
}

void SettingsWindow::DropRetry() {
  retry_profile_.clear();
  retry_keyword_.clear();
}

void SettingsWindow::ChooseFolder(const std::string& profile) {
  if (!one_.ready() || !Listed(profile)) {
    return;  // Nothing to write the answer to.
  }
  // Mac's panel message (ProfileDetailSettingsView.swift:356), starting in
  // the current folder (:359-361). The framework answers false while this
  // shell's dialog is up (rule 46): the open one stays and keeps its answer.
  // The dialog has no message line, so Mac's message is the title (rule 46).
  const std::string title(
      i18n::T("settings.profiles.downloadLocation.pickerMessage"));
  if (host_->ChooseFolder(one_.shell(), title.c_str(),
                          actions_->DownloadDirectory(profile).c_str())) {
    folder_shell_ = one_.shell();
    folder_profile_ = profile;
  }
}

void SettingsWindow::OnFolderChosen(phi_framework::ShellId shell,
                                    const char* path) {
  if (!Owns(shell) || shell != folder_shell_) {
    return;
  }
  folder_shell_ = 0;
  const std::string profile = std::move(folder_profile_);
  folder_profile_.clear();
  if (!path || !*path || !Listed(profile)) {
    return;  // Cancelled (Mac :363), or the profile is gone by now.
  }
  // Mac shows the path first and undoes it when the write fails (:364-369);
  // the write is synchronous here, so the state read back after it is the new
  // folder or, when refused, the old one.
  if (!actions_->SetDownloadDirectory(profile, path)) {
    std::fprintf(stderr, "[PhiClient] the download folder was not set\n");
  }
  Send();
}

void SettingsWindow::OnShellClosed(phi_framework::ShellId shell) {
  if (!Owns(shell)) {
    return;
  }
  one_.OnClosed(shell);
  Forget();
}

void SettingsWindow::OnCloseRequested(phi_framework::ShellId shell) {
  if (Owns(shell)) {
    UserClose();
  }
}

}  // namespace phi_client
