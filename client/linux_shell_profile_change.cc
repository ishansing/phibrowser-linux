// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Change Profile of a Space (Mac confirmSpaceProfileChange,
// AppController+Menu.swift:2757-2863). Moved out of linux_shell_menus.cc.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/i18n.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/pin_scope_texts.h"
#include "client/pinned_actions.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/session_restore/lazy_restore.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

bool StartsWith(const std::string& text, const char* prefix) {
  return text.rfind(prefix, 0) == 0;
}

// A blank tab or a new-tab page (Mac String.isNTP, Tab.swift:1191-1193).
bool IsBlankOrNewTabPage(const std::string& url) {
  return url.empty() || StartsWith(url, "chrome://newtab") ||
         StartsWith(url, "phi://newtab");
}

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

// --- Change Profile --------------------------------------------------------

const char* LinuxShellController::ChangeProfileRefusal(
    phi_framework::ShellId shell,
    const std::string& space_id,
    const std::string& profile_id) const {
  if (const char* why = SpaceProfileRefusal(space_id, profile_id)) {
    return why;
  }
  const auto window = windows_.find(shell);
  if (window == windows_.end() ||
      SpacesOf(*window->second).current.id != space_id ||
      window->second->presented == 0 ||
      window->second->presented != space_model_.InstanceOf(shell, space_id)) {
    return "the window does not show the Space's Browser";
  }
  return nullptr;
}

const char* LinuxShellController::SpaceProfileRefusal(
    const std::string& space_id,
    const std::string& profile_id) const {
  // Mac confirmSpaceProfileChange (AppController+Menu.swift:2824-2828) and
  // prepareProfileChange (SpaceManager.swift:7121-7170).
  if (!SpacesEnabled()) {
    return "no Spaces";
  }
  if (profile_change_ || change_rebuild_) {
    return "another change is under way";
  }
  const SpaceInfo* space = space_model_.Find(space_id);
  if (!space) {
    return "unknown Space";
  }
  if (space_id == kDefaultSpaceId) {
    return "the default Space keeps its profile";
  }
  if (IsIncognitoSpaceId(space_id)) {
    return "an Incognito Space keeps its profile";
  }
  if (space->profile_id == profile_id) {
    return "it is on that profile already";
  }
  if (!ListsProfile(profile_id)) {
    return "unknown profile";
  }
  for (const auto& [token, request] : pending_) {
    if (request.space == space_id) {
      return "a Browser of the Space is still coming";
    }
  }
  // A switch rebuilding a parked window of the Space: the change would
  // otherwise ask for the same parked window again (Choice: Mac's repeat
  // gate is inside the rebuild, SpaceManager.swift:10179-10188).
  for (const auto& [ghost, note] : materializing_) {
    if (note.space == space_id) {
      return "a Browser of the Space is still coming";
    }
  }
  return nullptr;
}

bool LinuxShellController::ChangeProfileAllowed(
    phi_framework::ShellId shell,
    const std::string& space_id,
    const std::string& profile_id) const {
  const char* why = ChangeProfileRefusal(shell, space_id, profile_id);
  if (why) {
    std::fprintf(stderr, "[PhiClient] Change Profile of Space %s refused: %s\n",
                 space_id.c_str(), why);
  }
  return why == nullptr;
}

void LinuxShellController::AskChangeProfile(phi_framework::ShellId shell,
                                            const std::string& space_id,
                                            const std::string& profile_id) {
  if (!ChangeProfileAllowed(shell, space_id, profile_id)) {
    return;
  }
  const auto name = profile_names_.find(profile_id);
  DialogSpec dialog;
  dialog.title =
      i18n::Tf("app.changeSpaceProfileConfirmation.title",
               {name == profile_names_.end() ? profile_id : name->second});
  dialog.body = std::string(i18n::T(
      pin_scope_texts::BodiesFor(PinScopeForSettings()).change_profile));
  // Mac's first button, the default one, is Change Profile; the page puts
  // the default last.
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("change",
             i18n::T("app.changeSpaceProfileConfirmation.confirmButton"), true,
             false)};
  dialog.theme = space_model_.Find(space_id)->theme;
  overlay_manager_.OpenDialog(
      shell, std::move(dialog),
      [this, shell, space_id, profile_id](const OverlayResult& result) {
        if (result.kind == OverlayResult::Kind::kButton &&
            result.id == "change") {
          ChangeProfile(shell, space_id, profile_id);
        }
      });
}

void LinuxShellController::ChangeSpaceProfileForSettings(
    const std::string& space_id,
    const std::string& profile_id) {
  // Only a stored Space is listed in the pane: an Incognito or agent Space,
  // or an id the client does not know, is refused like the strip's cases.
  const char* why = space_model_.FindStored(space_id)
                        ? SpaceProfileRefusal(space_id, profile_id)
                        : "not a stored Space";
  if (why) {
    std::fprintf(stderr, "[PhiClient] Change Profile of Space %s refused: %s\n",
                 space_id.c_str(), why);
    return;
  }
  if (RebuildBeforeChange(0, space_id, profile_id)) {
    return;
  }
  // (a) A Phi window shows the Space's Browser: the strip's change, from the
  // most recently used such window (Mac's respawn slot, the key slot first,
  // SpaceManager.swift:7327-7335).
  for (const phi_framework::ShellId shell : focus_order_) {
    if (!ChangeProfileRefusal(shell, space_id, profile_id)) {
      ChangeProfile(shell, space_id, profile_id);
      return;
    }
  }
  // (b), (c) No window shows it: the normal tabs of its hidden Browsers, the
  // window used last first (Mac captures every slot's, the key slot's first,
  // SpaceManager.swift:7327-7342).
  const std::string old_profile = space_model_.Find(space_id)->profile_id;
  std::vector<int64_t> held;
  std::vector<std::string> urls;
  for (const phi_framework::ShellId shell : focus_order_) {
    const int64_t instance = space_model_.InstanceOf(shell, space_id);
    if (instance == 0) {
      continue;
    }
    held.push_back(instance);
    PinnedActions::Where where;
    where.instance = instance;
    where.profile_id = old_profile;
    where.space_id = space_id;
    for (std::string& url : NormalTabUrls(where)) {
      urls.push_back(std::move(url));
    }
  }
  // The store: the Space and its bookmarks move (Mac changeProfile,
  // SpaceManager.swift:7177-7186).
  if (!spaces_->ChangeSpaceProfile(space_id, profile_id)) {
    std::fprintf(stderr,
                 "[PhiClient] the local store refused to change the profile "
                 "of Space %s\n",
                 space_id.c_str());
    return;
  }
  // The tabs wait for the next Browser of the Space in the new profile (Mac
  // queues them only when there are some, :7343-7349).
  if (!urls.empty()) {
    waiting_tabs_[space_id] = {profile_id, std::move(urls)};
  }
  // The hidden Browsers leave the table now, so a switch to the Space asks
  // for one of the new profile, and close from a task (Mac finishProfileChange
  // closes a hidden window at once, :7377-7386).
  for (const int64_t instance : held) {
    space_model_.RemoveInstance(instance);
  }
  if (!held.empty()) {
    host_->PostTask(
        &LinuxShellController::RunChangeEndTask,
        new PostedChangeEnd{this, std::move(held), 0, {}, space_id, {}}, 0);
  }
  RefreshSpaces();
}

bool LinuxShellController::RebuildBeforeChange(
    phi_framework::ShellId strip_shell,
    const std::string& space_id,
    const std::string& profile_id) {
  // Any entry's parked window, the lowest id first (Mac parkedGhostWindowId
  // (forSpaceId:), unscoped on purpose, SpaceManager.swift:4030-4044). The
  // change's capture reads live Browsers only: the parked window's tabs are
  // in the old profile's session alone (:7286-7293).
  const session_restore::GhostMap ghosts = restore_.GhostsOfSpace(space_id);
  if (ghosts.empty()) {
    return false;
  }
  const int64_t ghost = ghosts.begin()->first;
  // Mac hosts it in the key slot, else the first (:7299-7300). Here a window
  // holds one Browser of a Space, so the one used last that has none of this
  // Space (Choice: Mac's key slot may already show the Space).
  phi_framework::ShellId host = 0;
  for (const phi_framework::ShellId shell : focus_order_) {
    const Window* window = FindWindow(shell);
    if (window && TakesPartInSpaces(*window) &&
        space_model_.InstanceOf(shell, space_id) == 0) {
      host = shell;
      break;
    }
  }
  if (host == 0) {
    std::fprintf(stderr,
                 "[PhiClient] Change Profile of Space %s refused: no Phi "
                 "window can take its parked window\n",
                 space_id.c_str());
    return true;
  }
  std::fprintf(stderr,
               "[PhiClient] Change Profile of Space %s: its parked window "
               "%lld is rebuilt first\n",
               space_id.c_str(), static_cast<long long>(ghost));
  change_rebuild_ = ChangeRebuild{ghost, space_id, profile_id, strip_shell, 0};
  StartMaterialize(host, space_id, ghost);
  return true;
}

void LinuxShellController::EndChangeRebuild(int64_t ghost,
                                            const std::string& why) {
  if (!change_rebuild_ || change_rebuild_->ghost != ghost) {
    return;
  }
  // Everything as it was: the Space keeps its profile, the parked record is
  // what the rebuild left (Mac :7308-7311).
  std::fprintf(stderr, "[PhiClient] Change Profile of Space %s refused: %s\n",
               change_rebuild_->space.c_str(), why.c_str());
  change_rebuild_.reset();
}

void LinuxShellController::RunChangeRebuiltTask(void* context) {
  std::unique_ptr<PostedChangeRebuilt> posted(
      static_cast<PostedChangeRebuilt*>(context));
  LinuxShellController* controller = posted->controller;
  if (!controller->change_rebuild_ ||
      controller->change_rebuild_->rebuilt != posted->rebuilt) {
    return;
  }
  const ChangeRebuild change = *controller->change_rebuild_;
  controller->change_rebuild_.reset();
  // The change again, from the top (Mac calls changeProfile again, :7312-
  // 7315): the rebuilt Browser is a live one of the Space now, its tabs are
  // taken and it closes like any other; a further parked window is rebuilt
  // first in turn. Choice: a strip's change whose window no longer shows the
  // Space goes on as the settings' (Mac's changeProfile is bound to no
  // window).
  if (change.strip_shell != 0 &&
      !controller->ChangeProfileRefusal(change.strip_shell, change.space,
                                        change.profile)) {
    controller->ChangeProfile(change.strip_shell, change.space, change.profile);
  } else {
    controller->ChangeSpaceProfileForSettings(change.space, change.profile);
  }
}

void LinuxShellController::HandWaitingTabs(const std::string& space_id,
                                           const std::string& profile_id,
                                           int64_t window_id) {
  // Only to a Browser of the profile they wait for, and once (Mac
  // consumePendingProfileChangeReopenURLs, SpaceManager.swift:8506-8516).
  // Taken in the task, not here: the tabs are opened after the Browser's
  // announcement, and a Browser that goes before that leaves them waiting.
  const auto waiting = waiting_tabs_.find(space_id);
  if (waiting == waiting_tabs_.end() ||
      waiting->second.profile_id != profile_id) {
    return;
  }
  host_->PostTask(&LinuxShellController::RunHandOverTask,
                  new PostedHandOver{this, space_id, profile_id, window_id}, 0);
}

void LinuxShellController::RunHandOverTask(void* context) {
  std::unique_ptr<PostedHandOver> posted(static_cast<PostedHandOver*>(context));
  LinuxShellController* controller = posted->controller;
  const auto waiting = controller->waiting_tabs_.find(posted->space);
  if (waiting == controller->waiting_tabs_.end() ||
      waiting->second.profile_id != posted->profile_id ||
      controller->instance_shell_.count(posted->instance) == 0) {
    return;
  }
  std::vector<std::string> urls = std::move(waiting->second.urls);
  controller->waiting_tabs_.erase(waiting);
  // The replay of a change's end (the first tab active, the blank one the
  // Browser came with closed), with nothing to close.
  RunChangeEndTask(new PostedChangeEnd{
      controller, {}, posted->instance, std::move(urls), posted->space, {}});
}

std::vector<std::string> LinuxShellController::NormalTabUrls(
    const PinnedActions::Where& where) {
  TabsSnapshot snapshot;
  if (!tab_backend_ || !tab_backend_->Snapshot(where.instance, &snapshot)) {
    return {};
  }
  std::vector<TabItem> normal = snapshot.items;
  normal = pinned_bookmarks_.LeftAfterViews(where, normal);
  std::vector<std::string> urls;
  for (const TabItem& tab : normal) {
    if (IsBlankOrNewTabPage(tab.url)) {
      continue;
    }
    urls.push_back(tab.url);
  }
  return urls;
}

void LinuxShellController::ChangeProfile(phi_framework::ShellId shell,
                                         const std::string& space_id,
                                         const std::string& profile_id) {
  if (!ChangeProfileAllowed(shell, space_id, profile_id) ||
      RebuildBeforeChange(shell, space_id, profile_id)) {
    return;
  }
  const std::string old_profile = space_model_.Find(space_id)->profile_id;
  const int64_t shown = FindWindow(shell)->presented;
  // The Browsers the Space has: this window's first, then the ones other
  // windows hold, shown or hidden, the window used last first (Mac captures
  // every slot's, the key slot's first, SpaceManager.swift:7207-7228).
  std::vector<std::pair<phi_framework::ShellId, int64_t>> held = {
      {shell, shown}};
  for (const phi_framework::ShellId other : focus_order_) {
    const int64_t instance = space_model_.InstanceOf(other, space_id);
    if (other != shell && instance != 0) {
      held.emplace_back(other, instance);
    }
  }
  std::vector<std::string> urls;
  for (const auto& [owner, instance] : held) {
    PinnedActions::Where where;
    where.instance = instance;
    where.profile_id = old_profile;
    where.space_id = space_id;
    for (std::string& url : NormalTabUrls(where)) {
      urls.push_back(std::move(url));
    }
  }
  // The store: the Space and its bookmarks move (Mac :7066-7069).
  if (!spaces_->ChangeSpaceProfile(space_id, profile_id)) {
    std::fprintf(stderr,
                 "[PhiClient] the local store refused to change the profile "
                 "of Space %s\n",
                 space_id.c_str());
    return;
  }
  // The new profile's Browser. Refused: the binding goes back and nothing
  // else has changed, so no tab is lost (no Mac counterpart: its spawn
  // cannot be refused at this point).
  const uint64_t token =
      instances_host_->RequestSpaceBrowser(profile_id.c_str());
  // The host may have re-entered: the window must still show the Space's
  // Browser, else the change does not go on.
  const Window* window = FindWindow(shell);
  const bool still_shown = window && window->presented == shown;
  if (token == 0 || !still_shown) {
    if (token == 0) {
      LogRefusedRequest(space_id, profile_id);
    }
    if (!spaces_->ChangeSpaceProfile(space_id, old_profile)) {
      std::fprintf(stderr,
                   "[PhiClient] the profile of Space %s could not be put "
                   "back\n",
                   space_id.c_str());
      RefreshSpaces();
    }
    return;
  }
  pending_[token] = {shell, space_id, {}};
  // Tabs that waited for the Space in another profile are dropped now that
  // the change goes on: its own capture replaces them (Mac overwrites the
  // Space's pending reopen, :7343-7349).
  waiting_tabs_.erase(space_id);
  // The hidden instances other windows hold leave the table now, so a switch
  // there asks for a Browser of the new profile; they close with the old one
  // when the new Browser is there (Choice: Mac closes them at once,
  // :7246-7277; here a Browser that never comes loses none of their tabs).
  // This window keeps showing the old Browser until then.
  // Another window that shows the Space keeps showing it until then
  // (Choice: Mac switches it right after the store write,
  // :7263-7276, so a Browser that never comes would leave it switched for
  // nothing).
  std::vector<int64_t> others;
  std::vector<std::pair<phi_framework::ShellId, int64_t>> shown_elsewhere;
  for (size_t i = 1; i < held.size(); ++i) {
    const Window* other = FindWindow(held[i].first);
    if (other && SpacesOf(*other).current.id == space_id &&
        other->presented == held[i].second) {
      shown_elsewhere.push_back(held[i]);
      continue;
    }
    space_model_.RemoveInstance(held[i].second);
    others.push_back(held[i].second);
  }
  profile_change_ = ProfileChange{
      shell, space_id, old_profile,       shown,
      token, urls,     std::move(others), std::move(shown_elsewhere)};
  // The strip's hover card and the Profiles pane's counts follow at once.
  RefreshSpaces();
}

void LinuxShellController::FinishProfileChange(phi_framework::ShellId shell,
                                               int64_t window_id) {
  if (!profile_change_) {
    return;
  }
  ProfileChange change = std::move(*profile_change_);
  profile_change_.reset();
  const int64_t held = space_model_.InstanceOf(shell, change.space);
  if (!space_model_.Find(change.space) ||
      (held != 0 && held != change.old_instance)) {
    std::fprintf(stderr,
                 "[PhiClient] the new Browser of Space %s has no place\n",
                 change.space.c_str());
    return;
  }
  // The old Browser leaves the table so the new one takes its key.
  if (held != 0) {
    space_model_.RemoveInstance(held);
  }
  space_model_.AddInstance(shell, change.space, window_id);
  instances_host_->SetWindowSpace(window_id, change.space.c_str());
  Window* window = FindWindow(shell);
  if (window && window->current_space == change.space &&
      (window->presented == change.old_instance || window->presented == 0)) {
    PresentSpaceInstance(shell, change.space, window_id);
    window = FindWindow(shell);
    if (window && window->presented == window_id) {
      host_->FocusPresentedInstance(shell);
    }
  }
  std::vector<int64_t> closing = {change.old_instance};
  closing.insert(closing.end(), change.others.begin(), change.others.end());
  host_->PostTask(&LinuxShellController::RunChangeEndTask,
                  new PostedChangeEnd{this, std::move(closing), window_id,
                                      std::move(change.urls), change.space,
                                      std::move(change.shown_elsewhere)},
                  0);
}

std::string LinuxShellController::RetreatFrom(
    const std::string& space_id) const {
  std::string role = DefaultSpaceId();
  if (role != space_id) {
    return role;
  }
  for (const SpaceInfo& space : space_model_.spaces()) {
    if (space.id != space_id) {
      return space.id;
    }
  }
  return std::string();
}

void LinuxShellController::DropProfileChange() {
  if (!profile_change_) {
    return;
  }
  ProfileChange change = std::move(*profile_change_);
  profile_change_.reset();
  // The store names the new profile already: the other windows that show
  // the Space leave it and their old Browsers close, as when the Browser
  // comes. Nothing is reopened.
  host_->PostTask(&LinuxShellController::RunChangeEndTask,
                  new PostedChangeEnd{this,
                                      std::move(change.others),
                                      0,
                                      {},
                                      change.space,
                                      std::move(change.shown_elsewhere)},
                  0);
}

void LinuxShellController::RunChangeEndTask(void* context) {
  std::unique_ptr<PostedChangeEnd> posted(
      static_cast<PostedChangeEnd*>(context));
  LinuxShellController* controller = posted->controller;
  // Each other window that shows the Space goes to the default Space by the
  // ordinary switch; its old Browser closes only once it no longer shows the
  // Space, and a window that could not leave keeps what it shows (Mac
  // finishProfileChange, SpaceManager.swift:7239-7278, :7255-7262). A switch
  // that waits for a Browser has hidden the old one already.
  for (const auto& [shell, old] : posted->shown_elsewhere) {
    const Window* window = controller->FindWindow(shell);
    if (window && controller->SpacesOf(*window).current.id == posted->space) {
      controller->SelectSpace(shell, controller->RetreatFrom(posted->space));
      window = controller->FindWindow(shell);
    }
    if (window && controller->SpacesOf(*window).current.id == posted->space) {
      std::fprintf(stderr,
                   "[PhiClient] a Phi window could not leave Space %s; it "
                   "keeps its Browser\n",
                   posted->space.c_str());
      continue;
    }
    if (controller->space_model_.SpaceOfWindow(old) == posted->space) {
      controller->space_model_.RemoveInstance(old);
    }
    posted->closing.push_back(old);
  }
  // The replaced Browsers close, unless one is still the one shown (a present
  // that failed): closing it would close the window. Looked up one by
  // one: a close may call back.
  for (const int64_t old : posted->closing) {
    const auto owner = controller->instance_shell_.find(old);
    if (owner == controller->instance_shell_.end()) {
      continue;
    }
    const phi_framework::ShellId shell = owner->second;
    const Window* window = controller->FindWindow(shell);
    if (window && window->presented == old) {
      std::fprintf(stderr,
                   "[PhiClient] a replaced Browser is still shown; it "
                   "stays\n");
    } else {
      controller->host_->CloseInstanceWithoutUnload(shell, old);
    }
  }
  TabBackend* tabs = controller->tab_backend_;
  const auto alive = [controller, &posted] {
    return controller->instance_shell_.count(posted->instance) != 0;
  };
  if (posted->urls.empty() || !tabs || !alive()) {
    return;
  }
  // The captured tabs, in order, the first one active (Mac replays them with
  // focusAfterCreate for the first and seeds no tab, SpaceManager.swift:
  // 10960-10969): the blank tab the Browser came with goes.
  TabsSnapshot before;
  const bool read = tabs->Snapshot(posted->instance, &before);
  int32_t first = 0;
  for (const std::string& url : posted->urls) {
    if (!alive()) {
      return;  // The Browser went while the tabs were opened.
    }
    const int32_t tab = tabs->OpenTab(posted->instance, url);
    if (first == 0) {
      first = tab;
    }
  }
  if (first == 0 || !alive()) {
    return;
  }
  tabs->ActivateTab(posted->instance, first);
  if (read) {
    for (const TabItem& tab : before.items) {
      if (alive() && IsBlankOrNewTabPage(tab.url)) {
        tabs->CloseTab(posted->instance, tab.id);
      }
    }
  }
}

}  // namespace phi_client
