// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space actions behind the menus and the page: rename, icon, theme, the
// Space list, delete, and the
// profile list and deletion. Mac: AppController+Menu.swift:2244-2335 and
// :2757-2863, SpaceManager.swift:6496-6660 (delete). Moved out of
// linux_shell_menus.cc.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/downloads_page.h"
#include "client/i18n.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/pin_scope_texts.h"
#include "client/profile_list.h"
#include "client/settings_window.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/trim.h"

namespace phi_client {

namespace {

DialogButton Button(const char* id,
                    std::string_view label,
                    bool is_default,
                    bool destructive) {
  DialogButton button;
  button.id = id;
  button.label = std::string(label);
  button.is_default = is_default;
  button.destructive = destructive;
  return button;
}

}  // namespace

void LinuxShellController::AskDeleteProfile(phi_framework::ShellId shell,
                                            const std::string& profile_id) {
  const Window* window = FindWindow(shell);
  const auto name = profile_names_.find(profile_id);
  // Gone since the menu opened, or the default profile, which is never
  // deleted (Mac SyncedDeletionConfirmation.swift:79).
  if (!window || name == profile_names_.end() ||
      profile_id == kDefaultProfileId) {
    return;
  }
  DialogSpec dialog;
  dialog.title =
      i18n::Tf("settings.profiles.deleteConfirmation.title", {name->second});
  dialog.body =
      std::string(i18n::T("linux.profiles.deleteConfirmation.message"));
  // Mac's first button, the default one, is Delete (as Delete Space's).
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("delete",
             i18n::T("settings.spaces.deleteConfirmation.deleteButton"), true,
             true)};
  if (const SpaceInfo* space =
          space_model_.Find(SpacesOf(*window).current.id)) {
    dialog.theme = space->theme;
  }
  overlay_manager_.OpenDialog(
      shell, std::move(dialog),
      [this, shell, profile_id](const OverlayResult& result) {
        if (result.kind == OverlayResult::Kind::kButton &&
            result.id == "delete" && profile_deleter_) {
          profile_deleter_(shell, profile_id);
        }
      });
}

void LinuxShellController::ProfileDeletionFailed(
    phi_framework::ShellId shell,
    SettingsView::DeleteFailure why) {
  const Window* window = FindWindow(shell);
  if (!window) {
    return;
  }
  DialogSpec dialog;
  dialog.title = std::string(i18n::T("settings.profiles.deleteFailure.title"));
  dialog.body = why == SettingsView::DeleteFailure::kInUse
                    ? i18n::T("settings.profiles.deleteFailure.inUseBySpace")
                    : i18n::T("settings.profiles.deleteFailure.unknownError");
  dialog.buttons = {
      Button("ok", i18n::T("localData.compatibilityAlert.dismissButton"), true,
             false)};
  if (const SpaceInfo* space =
          space_model_.Find(SpacesOf(*window).current.id)) {
    dialog.theme = space->theme;
  }
  overlay_manager_.OpenDialog(shell, std::move(dialog),
                              [](const OverlayResult&) {});
}

bool LinuxShellController::ListsProfile(const std::string& profile_id) const {
  for (const ProfileInfo& profile : base_state_.profiles) {
    if (profile.id == profile_id) {
      return true;
    }
  }
  return false;
}

void LinuxShellController::ProfileCreatedFor(phi_framework::ShellId shell,
                                             const std::string& profile_id) {
  if (FindWindow(shell)) {
    host_->PostToShellPage(shell, MakeSpaceProfileMessage(profile_id).c_str());
  }
}

void LinuxShellController::OpenCreateFormIn(phi_framework::ShellId shell) {
  host_->PostToShellPage(shell, MakeOpenCreateFormMessage().c_str());
}

// --- Rename, icon, theme -------------------------------------------------

void LinuxShellController::AskRenameSpace(phi_framework::ShellId shell,
                                          const std::string& space_id) {
  // A stored Space only (or an agent Space the user holds): an Incognito
  // Space's name is derived (Mac AppController+Menu.swift:3862-3877).
  const SpaceInfo* space = EditableSpace(space_id);
  if (!space) {
    return;
  }
  DialogSpec dialog;
  dialog.title = std::string(i18n::T("app.renameSpaceDialog.title"));
  dialog.body = std::string(i18n::T("app.renameSpaceDialog.message"));
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("rename", i18n::T("app.renameSpaceDialog.renameButton"), true,
             false)};
  dialog.field = DialogField{space->name, true, ""};
  dialog.theme = space->theme;
  overlay_manager_.OpenDialog(
      shell, std::move(dialog), [this, space_id](const OverlayResult& result) {
        if (result.kind == OverlayResult::Kind::kButton &&
            result.id == "rename") {
          RenameSpace(space_id, result.text);
        }
      });
}

const SpaceInfo* LinuxShellController::EditableSpace(
    const std::string& space_id) const {
  if (const SpaceModel::AgentSpace* agent =
          space_model_.FindAgentSpace(space_id)) {
    return agent->agent_controls ? nullptr : &agent->info;
  }
  return space_model_.FindStored(space_id);
}

void LinuxShellController::RenameSpace(const std::string& space_id,
                                       const std::string& typed) {
  const SpaceInfo* space = EditableSpace(space_id);
  if (!space) {
    return;
  }
  // Mac: trimmed; empty or unchanged does nothing, silently
  // (AppController+Menu.swift:2774-2776).
  const std::string name = TrimSpaces(typed);
  if (name.empty() || name == space->name) {
    return;
  }
  // An agent Space's name lives on the model for the task's life; nothing is
  // stored.
  if (IsAgentSpaceId(space_id)) {
    space_model_.EditAgentSpace(space_id, name, std::nullopt, std::nullopt);
    SendSpaceList();
    return;
  }
  if (spaces_->UpdateSpace(space_id, name, std::nullopt)) {
    RefreshSpaces();
  } else {
    std::fprintf(stderr, "[PhiClient] rename refused by the local store\n");
  }
}

void LinuxShellController::SetSpaceIcon(const std::string& space_id,
                                        const std::string& icon) {
  if (!SpacesEnabled() || !IsSpaceIconValue(icon)) {
    return;
  }
  // An Incognito Space's icon lives on its runtime record, never in the
  // store (Mac SpaceManager.swift:6660-6662).
  if (space_model_.SetIncognitoSpaceIcon(space_id, icon)) {
    SendSpaceList();
    return;
  }
  // As an agent Space's, once the user holds it.
  if (IsAgentSpaceId(space_id)) {
    if (EditableSpace(space_id)) {
      space_model_.EditAgentSpace(space_id, std::nullopt, icon, std::nullopt);
      SendSpaceList();
    }
    return;
  }
  if (!space_model_.FindStored(space_id)) {
    return;
  }
  if (spaces_->UpdateSpace(space_id, std::nullopt, icon)) {
    RefreshSpaces();
  } else {
    std::fprintf(stderr, "[PhiClient] icon change refused by the store\n");
  }
}

void LinuxShellController::SetSpaceTheme(const std::string& space_id,
                                         const std::string& theme) {
  // A stored Space only: the store never sees an Incognito Space. An agent
  // Space the user holds takes it on the model.
  if (!SpacesEnabled() || !IsBuiltInThemeId(theme)) {
    return;
  }
  if (IsAgentSpaceId(space_id)) {
    if (EditableSpace(space_id)) {
      space_model_.EditAgentSpace(space_id, std::nullopt, std::nullopt, theme);
      SendSpaceList();
    }
    return;
  }
  if (!space_model_.FindStored(space_id)) {
    return;
  }
  if (spaces_->SetSpaceTheme(space_id, theme)) {
    RefreshSpaces();
  } else {
    std::fprintf(stderr, "[PhiClient] theme change was not kept\n");
  }
}

namespace {

// The same profiles, with the same names, in the same order.
bool SameProfiles(const std::vector<ProfileInfo>& a,
                  const std::vector<ProfileInfo>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].id != b[i].id || a[i].name != b[i].name) {
      return false;
    }
  }
  return true;
}

}  // namespace

void LinuxShellController::SetProfiles(
    const std::vector<ProfileInfo>& profiles) {
  std::map<std::string, std::string> names;
  for (const ProfileInfo& profile : profiles) {
    names[profile.id] = profile.name;
  }
  // profile_names_ is made from the same list: the same list, the same names.
  if (SameProfiles(profiles, base_state_.profiles)) {
    return;
  }
  profile_names_ = std::move(names);
  // The New Space form's Profile row offers these, in this order (Mac
  // userAssignableProfiles, ProfileManager.swift:110-115: Linux has no
  // agent profile to leave out). They go out with the spaces slice.
  base_state_.profiles = profiles;
  for (auto& [shell, window] : windows_) {
    if (TakesPartInSpaces(*window)) {  // Else it offers no New Space form.
      window->state.profiles = profiles;
    }
  }
  if (!space_model_.spaces().empty()) {
    ApplySpaces(space_model_.spaces());
  }
  // The downloads pages' filter lists them (AllDownloadsListView.swift:
  // 94-102).
  downloads_pages_->OnProfilesChanged();
}

void LinuxShellController::RefreshSpaces() {
  // The Profiles pane counts the Spaces of each profile and the Shortcuts
  // pane names them: SendSpaceList refreshes the settings window.
  ApplySpaces(spaces_->LoadSpaces());
  // The bookmark section's header carries the current Space's name.
  RefreshTabsStates();
}

// Each part through the path that already shows it.
// The Spaces' path ends in the routing table, the Space menu, the tabs (the
// bookmark header names the Space) and the settings window, so it covers the
// others.
void LinuxShellController::OnStoreChanged(const StoreChange& change) {
  if (!spaces_) {
    return;
  }
  if (change.spaces) {
    RefreshSpaces();
    return;
  }
  if (change.pins || change.bookmarks) {
    RefreshTabsStates();
  }
  if (change.rules) {
    PushRoutingTable();
    // The Space settings list the rules.
    if (settings_) {
      settings_->Refresh();
    }
  }
}

// A Space whose profile the list does not hold gets no name: not the id (Mac
// falls back to it, SpacesStripView.swift:1813-1814; not done on Linux).
std::vector<SpaceInfo> LinuxShellController::NamedSpaces(
    std::vector<SpaceInfo> spaces) const {
  for (SpaceInfo& space : spaces) {
    const auto name = profile_names_.find(space.profile_id);
    space.profile_name = name == profile_names_.end() ? "" : name->second;
  }
  return spaces;
}

void LinuxShellController::ApplySpaces(std::vector<SpaceInfo> spaces) {
  space_model_.SetSpaces(NamedSpaces(std::move(spaces)));
  SendSpaceList();
}

void LinuxShellController::SendSpaceList() {
  base_state_.spaces = space_model_.listed();
  // A post may re-enter and close a window: walk a copy of the ids.
  std::vector<phi_framework::ShellId> shells;
  for (auto& [shell, entry] : windows_) {
    if (!TakesPartInSpaces(*entry)) {
      continue;  // It shows no Space.
    }
    entry->state.spaces = space_model_.ListedIn(shell);
    shells.push_back(shell);
  }
  for (const phi_framework::ShellId shell : shells) {
    if (Window* entry = FindWindow(shell)) {
      SendSpacesState(*entry);
    }
  }
  // A Space added or deleted, an Incognito Space made or gone: the rules
  // that route and the alias follow (Mac reloads the rules when the set of
  // Spaces changes and after a delete, SpaceManager.swift:9117-9122,
  // :6795-6799, and pushes when an Incognito Space is made or removed,
  // :8756, :8858).
  PushRoutingTable();
  PushSpaceMenu();
  // The Spaces pane, the Profiles pane's counts and the Shortcuts pane's
  // "Go to Space" rows follow the list (Mac rebuilds on SpaceManager.$spaces,
  // ShortcutsViewModel.swift:215-220).
  if (settings_) {
    settings_->Refresh();
  }
}

// --- Delete ----------------------------------------------------------------

void LinuxShellController::AskDeleteSpace(phi_framework::ShellId shell,
                                          const std::string& space_id) {
  // A stored Space only: an Incognito Space is closed, not deleted (Mac
  // canDeleteSpace, SpaceManager.swift:1249-1254). An agent Space the user
  // holds is always deletable there; the last stored Space does not matter
  // to it.
  const SpaceInfo* space = EditableSpace(space_id);
  if (!space || !SpacesEnabled() ||
      (!IsAgentSpaceId(space_id) && space_model_.spaces().size() < 2)) {
    return;
  }
  DialogSpec dialog;
  // Mac SyncedDeletionConfirmation.swift:41.
  dialog.title =
      i18n::Tf("settings.spaces.deleteConfirmation.title", {space->name});
  dialog.body = std::string(
      i18n::T(pin_scope_texts::BodiesFor(PinScopeForSettings()).delete_space));
  // Mac's first button, the default one, is Delete; the page puts the default
  // last.
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("delete",
             i18n::T("settings.spaces.deleteConfirmation.deleteButton"), true,
             true)};
  dialog.theme = space->theme;
  overlay_manager_.OpenDialog(
      shell, std::move(dialog), [this, space_id](const OverlayResult& result) {
        if (result.kind == OverlayResult::Kind::kButton &&
            result.id == "delete") {
          DeleteSpace(space_id);
        }
      });
}

std::string LinuxShellController::DefaultSpaceId() const {
  // Mac currentDefaultSpaceId (SpaceManager.swift:1150-1180): the recorded
  // holder when the list has it, else the built-in default Space, else the
  // first.
  std::string recorded = spaces_ ? spaces_->DefaultSpace() : "";
  if (!recorded.empty() && space_model_.Find(recorded)) {
    return recorded;
  }
  if (space_model_.Find("default-space")) {
    return "default-space";
  }
  return space_model_.IdAtPosition(0);
}

SpaceHold LinuxShellController::SpaceHoldOf(const std::string& space_id) const {
  for (const auto& [shell, window] : windows_) {
    if (window && SpacesOf(*window).current.id == space_id) {
      return SpaceHold::kHeld;
    }
  }
  return restore_.GhostsOfSpace(space_id).empty() ? SpaceHold::kNone
                                                  : SpaceHold::kHeld;
}

void LinuxShellController::DeleteSpace(const std::string& space_id) {
  // An agent Space: its task ends, as a Finish ends it (the window goes back
  // by OnAgentSpacesChanged's path, LeaveGoneAgentSpace); nothing is stored.
  if (IsAgentSpaceId(space_id)) {
    if (EditableSpace(space_id)) {
      agent_spaces_.EndSpace(space_id);
    }
    return;
  }
  if (!SpacesEnabled() || !space_model_.FindStored(space_id) ||
      space_model_.spaces().size() < 2) {
    return;  // The last Space stays.
  }
  const std::string role = DefaultSpaceId();
  std::string first_remaining;
  for (const SpaceInfo& space : space_model_.spaces()) {
    if (space.id != space_id) {
      first_remaining = space.id;
      break;
    }
  }
  // Step 1: every Phi window showing it goes to its previous Space, else
  // the default one, else the first (Mac SpaceManager.swift:6948-6965).
  if (!TakeWindowsOffSpace(
          space_id,
          [&](const Window& window) {
            std::string retreat = window.previous_space;
            if (retreat == space_id || !space_model_.Find(retreat)) {
              retreat = role;
            }
            if (retreat == space_id || !space_model_.Find(retreat)) {
              retreat = first_remaining;
            }
            return retreat;
          },
          "Space deleted")) {
    std::fprintf(stderr,
                 "[PhiClient] Space %s was not deleted: a window could not "
                 "leave it\n",
                 space_id.c_str());
    return;
  }
  // Step 3: the rows go, and the default role moves on. A store that
  // refuses leaves the Space in the list (Mac: stays in the strip), its
  // windows already elsewhere.
  if (!spaces_->DeleteSpace(space_id,
                            role == space_id ? first_remaining : "")) {
    std::fprintf(stderr,
                 "[PhiClient] the local store refused to delete Space %s\n",
                 space_id.c_str());
  }
  RefreshSpaces();
  // The record no longer names it.
  WriteRestoreRecord();
}

bool LinuxShellController::TakeWindowsOffSpace(
    const std::string& space_id,
    const std::function<std::string(const Window&)>& retreat_of,
    const char* reason) {
  // Step 1: every Phi window showing it goes to |retreat_of|'s Space.
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (auto& [shell, entry] : windows_) {
    shells.push_back(shell);
  }
  for (const phi_framework::ShellId shell : shells) {
    Window* window = FindWindow(shell);
    if (!window || SpacesOf(*window).current.id != space_id) {
      continue;
    }
    SelectSpace(shell, retreat_of(*window));
  }
  // A window that could not leave (its Browser could not be asked for) stops
  // the deletion: closing the Browser it shows would close the window (Mac
  // completion(false), :6903-6933).
  for (const phi_framework::ShellId shell : shells) {
    Window* window = FindWindow(shell);
    if (window && SpacesOf(*window).current.id == space_id) {
      return false;
    }
  }
  // Waiting Browsers, moves and a change of its profile are void.
  if (profile_change_ && profile_change_->space == space_id) {
    DropProfileChange();
  }
  waiting_tabs_.erase(space_id);  // Mac SpaceManager.swift:6746.
  for (auto it = pending_.begin(); it != pending_.end();) {
    it = it->second.space == space_id ? pending_.erase(it) : std::next(it);
  }
  for (const phi_framework::ShellId shell : shells) {
    FailUserSpaceWaits(shell, space_id);  // None will come.
  }
  pending_moves_.erase(
      std::remove_if(
          pending_moves_.begin(), pending_moves_.end(),
          [&](const PendingMove& move) { return move.space == space_id; }),
      pending_moves_.end());
  // Step 2: its Browser in every Phi window, closed without beforeunload.
  // Pairs first: the host may call back.
  std::vector<std::pair<phi_framework::ShellId, int64_t>> instances;
  for (const phi_framework::ShellId shell : shells) {
    if (const int64_t instance = space_model_.InstanceOf(shell, space_id)) {
      instances.emplace_back(shell, instance);
    }
  }
  for (const auto& [shell, instance] : instances) {
    host_->CloseInstanceWithoutUnload(shell, instance);
  }
  // Its parked windows die with it, before the rows go (their profile is
  // read from them), whichever saved entry parked them, and at once: the
  // window close they never got (Mac finishDeletingSpace,
  // SpaceManager.swift:6725-6736). A rebuild in flight for it is void.
  for (auto note = materializing_.begin(); note != materializing_.end();) {
    note = note->second.space == space_id ? materializing_.erase(note)
                                          : std::next(note);
  }
  DropParkedGhosts(restore_.GhostsOfSpace(space_id), reason);
  return true;
}

std::optional<std::string> LinuxShellController::TakeSpacesOffForReplace(
    const std::vector<std::string>& removed_profiles) {
  // The host duties of "Use your account's data" after the account check
  // (Mac DataCoreReplace.swift:219-245 with
  // DataCoreAppBridges.swift:56-117), synchronous: no deadline. The
  // answer is the refusal's wire word, nullopt when every duty is met.
  // (c) The store's Spaces are loaded (Incognito Spaces are never stored).
  if (!SpacesEnabled() || space_model_.spaces().empty()) {
    return std::string("unknown");
  }
  const std::set<std::string> removing(removed_profiles.begin(),
                                       removed_profiles.end());
  // (d) An agent task of a Profile that goes (Linux agent Spaces are never
  // stored, space_model.h: only a task's Profile can tie it to the
  // replace; Mac BRIDGE:86-99).
  for (const auto& [id, task] : agent_spaces_.tasks().Tasks()) {
    if (removing.contains(task.profile_id)) {
      return std::string("agent_running");
    }
  }
  // (e) The Space that stays is default-space (the replace seeds it anew
  // under the same id), on a Profile that stays (REPL:235-238).
  const SpaceInfo* kept = space_model_.FindStored(kDefaultSpaceId);
  if (!kept || removing.contains(kept->profile_id)) {
    return std::string("default_space");
  }
  // (f) Every other stored Space goes: its windows retreat to default-space
  // exactly (Mac retreats there and fails rather than fall back,
  // SpaceManager.swift:15263-15276), its Browsers close without
  // beforeunload, its parked windows go; no row is deleted (the core
  // removes them).
  std::vector<std::string> going;
  for (const SpaceInfo& space : space_model_.spaces()) {
    if (space.id != kDefaultSpaceId && space_model_.FindStored(space.id)) {
      going.push_back(space.id);
    }
  }
  // The first Space whose windows stay ends the duties; the Spaces before
  // it stay taken off, as Mac's loop returns there (REPL:238-243).
  std::optional<std::string> refusal;
  for (const std::string& space_id : going) {
    if (!TakeWindowsOffSpace(
            space_id,
            [](const Window&) { return std::string(kDefaultSpaceId); },
            "Space replaced") ||
        SpaceHoldOf(space_id) != SpaceHold::kNone) {
      refusal = "windows_stayed";
      break;
    }
  }
  // As DeleteSpace: a restart reopens no window on a Space that goes.
  WriteRestoreRecord();
  return refusal;
}

}  // namespace phi_client
