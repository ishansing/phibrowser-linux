// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell controller's agent Spaces: an agent task's pip in
// its host window's Space strip, and leaving it when the task ends. The
// switch into one is SelectSpace's.

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_drive_table.h"
#include "client/agent_handoff.h"
#include "client/agent_notifications.h"
#include "client/agent_page_theme.h"
#include "client/agent_pill.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_tasks.h"
#include "client/agent_user_tab_cover.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

struct PostedAgentGone {
  LinuxShellController* controller;
  phi_framework::ShellId shell;
  std::string space;
};

}  // namespace

void LinuxShellController::OnAgentSpacesChanged() {
  std::vector<SpaceModel::AgentSpace> spaces;
  for (const AgentPip& pip : agent_spaces_.Pips()) {
    const auto host = instance_shell_.find(pip.window);
    if (host == instance_shell_.end() ||
        agent_instances_.count(pip.window) == 0) {
      continue;
    }
    SpaceModel::AgentSpace space;
    space.info.id = pip.space_id;
    space.info.name = pip.name;
    space.info.color = pip.color;
    // The robot (Mac AgentSpaceManager.swift:316) stays the Space's icon,
    // which the user may change; a known agent's brand image is drawn over
    // it (Mac pipIcon, SpacesStripView.swift:1372-1402).
    space.info.icon = "emoji:1F916";
    space.info.agent_image = pip.agent_image;
    space.info.profile_id = pip.profile_id;
    const auto name = profile_names_.find(pip.profile_id);
    space.info.profile_name = name == profile_names_.end() ? "" : name->second;
    space.info.badge = pip.badge;
    space.host = host->second;
    space.window = pip.window;
    space.agent_controls = pip.agent_controls;
    space.pill = pip.pill;
    space.finished = pip.finished;
    space.handoff_serial = pip.handoff_serial;
    space.handoff_message = pip.handoff_message;
    // What the user changed of it lasts as long as the task:
    // no task change touches the name, icon or theme.
    if (const SpaceModel::AgentSpace* before =
            space_model_.FindAgentSpace(pip.space_id)) {
      space.info.name = before->info.name;
      space.info.icon = before->info.icon;
      space.info.theme = before->info.theme;
    }
    spaces.push_back(std::move(space));
  }
  if (spaces == space_model_.agent_spaces()) {
    return;
  }
  // A task completed and kept now: the window that shows it leaves it, as
  // its watch ends (Windows CompleteTask, phi_agent_space_manager.cc:
  // 489-492; Mac closes its window, AgentSpaceManager.swift:1436-1438).
  std::set<std::string> finished_now;
  for (const SpaceModel::AgentSpace& space : spaces) {
    const SpaceModel::AgentSpace* before =
        space_model_.FindAgentSpace(space.info.id);
    if (space.finished && before && !before->finished) {
      finished_now.insert(space.info.id);
    }
  }
  space_model_.SetAgentSpaces(std::move(spaces));
  UpdateAgentPageTheme();
  UpdateHandoffCard();
  // The operating tab's row badge follows who holds control
  // (Mac takeControl :976, handBack :1115, :1143); only a changed slice is
  // sent.
  RefreshTabsStates();
  if (!SpacesEnabled()) {
    return;
  }
  SendSpaceList();
  for (auto& [shell, entry] : windows_) {
    if (IsAgentSpaceId(entry->current_space) &&
        (!space_model_.FindAgentSpace(entry->current_space) ||
         finished_now.count(entry->current_space) != 0)) {
      host_->PostTask(&LinuxShellController::RunAgentGoneTask,
                      new PostedAgentGone{this, shell, entry->current_space},
                      0);
    }
  }
}

void LinuxShellController::OnAgentNotificationsChanged() {
  AgentNotificationsView view;
  const AgentNotifications& model = agent_spaces_.notifications();
  for (const AgentNotificationCard& card : model.cards()) {
    view.cards.push_back(
        {card.id, card.title, card.message, card.button_title});
  }
  view.current = model.current_index();
  view.shown = model.shown();
  if (base_state_.has_agent_notifications &&
      base_state_.agent_notifications == view) {
    return;
  }
  base_state_.has_agent_notifications = true;
  base_state_.agent_notifications = view;
  for (auto& [shell, window] : windows_) {
    window->state.has_agent_notifications = true;
    window->state.agent_notifications = view;
    SendState(*window, StateSlices::kAgentNotifications);
  }
}

// static
void LinuxShellController::RunAgentGoneTask(void* context) {
  std::unique_ptr<PostedAgentGone> posted(
      static_cast<PostedAgentGone*>(context));
  posted->controller->LeaveGoneAgentSpace(posted->shell, posted->space);
}

void LinuxShellController::LeaveGoneAgentSpace(phi_framework::ShellId shell,
                                               const std::string& space_id) {
  // Not while quitting: every Browser goes, and a switch would ask for one
  // and save the Space as the last active one (as the Incognito Space's
  // path, OnBrowserWindowClosing).
  Window* window = FindWindow(shell);
  const SpaceModel::AgentSpace* agent = space_model_.FindAgentSpace(space_id);
  if (!window || window->closing || quitting_ ||
      window->current_space != space_id || (agent && !agent->finished)) {
    return;
  }
  const std::string before = window->previous_space;
  SelectSpace(shell, !before.empty() && space_model_.Find(before)
                         ? before
                         : DefaultSpaceId());
}

namespace {

// Whether `window` shows the agent Space `space_id` with the agent in
// control: where the cursor and the effects are drawn (Mac hides them while
// the user holds control, AgentSpaceOverlayView.swift:642-650, and mounts
// them only in the window that shows the Space).
bool ShowsAgentAtWork(const SpaceModel& model,
                      const std::string& space_id,
                      int64_t shell,
                      const std::string& current_space) {
  const SpaceModel::AgentSpace* agent = model.FindAgentSpace(space_id);
  return agent && current_space == space_id && agent->host == shell &&
         agent->agent_controls && !agent->finished;
}

}  // namespace

void LinuxShellController::OnAgentCursorMoved(const std::string& space_id,
                                              double x,
                                              double y) {
  for (auto& [shell, entry] : windows_) {
    if (ShowsAgentAtWork(space_model_, space_id, shell, entry->current_space)) {
      overlay_manager_.SetAgentCursor(shell, x, y);
    }
  }
}

void LinuxShellController::OnAgentEffectPlayed(const std::string& space_id,
                                               const AgentEffectSpec& effect) {
  for (auto& [shell, entry] : windows_) {
    if (ShowsAgentAtWork(space_model_, space_id, shell, entry->current_space)) {
      overlay_manager_.PlayAgentEffect(shell, effect);
    }
  }
}

bool LinuxShellController::AgentLocked(const Window& window) const {
  // Mac CommandDispatcher.isWindowAgentLocked (CommandDispatcher.swift:
  // 88-94): the window shows an agent Space whose agent holds control.
  const SpaceModel::AgentSpace* agent =
      space_model_.FindAgentSpace(window.current_space);
  return agent && agent->host == window.shell && agent->agent_controls;
}

void LinuxShellController::UpdateAgentFog(const Window& window) {
  if (!IsAgentSpaceId(window.current_space)) {
    // One of the user's own Spaces: no agent task, no lock.
    UpdateUserTabCover(window);
    UpdateHandoffCard();
    return;
  }
  // Mac mounts the fog over the page of the agent Space while the agent
  // drives it and takes it away when the user holds control or the window
  // shows another Space (EdgeFogOverlayView.swift:9-17; AgentSpaceManager.
  // swift:963-984).
  const SpaceModel::AgentSpace* agent =
      space_model_.FindAgentSpace(window.current_space);
  const bool had_fog = overlay_manager_.HasFog(window.shell);
  if (AgentLocked(window)) {
    // The Developer switch takes the wash and the edge light
    // only; the fog stays the input barrier (EdgeFogOverlayView.swift:
    // 133-141).
    overlay_manager_.SetFog(window.shell,
                            {agent->info.theme, unstyled_operating_page_});
    // The cursor where the agent last said it was: the user who comes to
    // look, or the agent who gets the page back, finds it there (Mac
    // WebContentViewController.swift:4077-4090).
    if (!had_fog) {
      if (const auto* at = agent_spaces_.CursorOf(agent->info.id)) {
        overlay_manager_.SetAgentCursor(window.shell, at->first, at->second);
      }
    }
  } else {
    overlay_manager_.ClearFog(window.shell);
  }
  // The pill is over the page of the agent Space whoever holds control,
  // for as long as its task lives (Mac WebContentViewController.swift:
  // 457-460: mounted while the Space has a live agent task); a kept
  // completed task has none (Windows PhiAgentOverlay::Hide in CompleteTask).
  if (agent && agent->host == window.shell && !agent->finished) {
    const std::string space_id = agent->info.id;
    AgentPillSpec pill = agent->pill;
    pill.minimised = unstyled_operating_page_;
    overlay_manager_.SetAgentPill(
        window.shell, std::move(pill),
        [this, space_id](phi_framework::ShellId, const std::string& button) {
          // From a task, after the overlay's own work: the press changes the
          // pill it came from.
          PostAgentPillPress(space_id, button);
        });
  } else {
    overlay_manager_.ClearAgentPill(window.shell);
  }
  // The user took control of the agent Space the window still shows: the
  // page gets the keyboard, as Mac's restoreFocusForCurrentTab after the
  // fog's hide (WebContentViewController.swift:4258-4268, :713-735). The
  // overlay's hide gave it back to where it was when the fog took it,
  // which is the shell page after a press on the pip. Leaving the Space is
  // SelectSpace's.
  if (had_fog && agent && agent->host == window.shell && !agent->finished &&
      !overlay_manager_.HasFog(window.shell)) {
    host_->FocusPresentedInstance(window.shell);
  }
  // What the window shows decides whether a handoff still needs a card.
  UpdateHandoffCard();
}

void LinuxShellController::UpdateHandoffCard() {
  std::vector<HandoffEntry> entries;
  for (const SpaceModel::AgentSpace& space : space_model_.agent_spaces()) {
    if (space.handoff_serial == 0 || space.finished) {
      continue;
    }
    HandoffEntry entry;
    entry.space = space.info.id;
    entry.host = space.host;
    entry.serial = space.handoff_serial;
    entry.message = space.handoff_message;
    const Window* host = FindWindow(space.host);
    entry.shown = host && host->current_space == space.info.id;
    entries.push_back(std::move(entry));
  }
  const std::optional<HandoffCard>& card =
      handoff_life_.Update(entries, active_shell_);
  for (const auto& [shell, window] : windows_) {
    if (!card || card->window != shell) {
      overlay_manager_.ClearHandoffCard(shell);
      continue;
    }
    const std::string space = card->space;
    const uint64_t serial = card->serial;
    overlay_manager_.SetHandoffCard(
        shell, {card->body},
        [this, space, serial](phi_framework::ShellId,
                              const std::string& button) {
          // From a task, after the overlay's own work: the press clears the
          // card it came from.
          PostHandoffCardPress(space, serial, button);
        });
  }
  UpdateHandoffAttention();
}

void LinuxShellController::UpdateHandoffAttention() {
  // Mac asks for attention when its prompt is shown, a no-op while Phi is
  // active, and withdraws with the prompt (AgentSpaceManager.swift:
  // 1073-1076, :1085-1090); a newer prompt is a new request (:1013). So only
  // a card that no active window could take asks. A closed window is not
  // called (header rule 53).
  std::optional<HandoffCard> card = handoff_life_.card();
  if (card && (!card->away || !FindWindow(card->window))) {
    card.reset();
  }
  if (card == attention_card_) {
    return;
  }
  const std::optional<HandoffCard> before =
      std::exchange(attention_card_, card);
  if (before && FindWindow(before->window)) {
    host_->RequestShellAttention(before->window, false);
  }
  if (card) {
    host_->RequestShellAttention(card->window, true);
  }
}

// static
void LinuxShellController::RunHandoffPlaceTask(void* context) {
  auto* self = static_cast<LinuxShellController*>(context);
  self->handoff_life_.Place(self->active_shell_);
  self->UpdateHandoffCard();
}

namespace {

struct PostedCardPress {
  LinuxShellController* controller;
  std::string space;
  uint64_t serial;
  std::string button;
};

}  // namespace

void LinuxShellController::PostHandoffCardPress(const std::string& space_id,
                                                uint64_t serial,
                                                const std::string& button) {
  host_->PostTask(&LinuxShellController::RunHandoffCardPress,
                  new PostedCardPress{this, space_id, serial, button}, 0);
}

// static
void LinuxShellController::RunHandoffCardPress(void* context) {
  std::unique_ptr<PostedCardPress> posted(
      static_cast<PostedCardPress*>(context));
  LinuxShellController* self = posted->controller;
  // A card that has been replaced or has gone since the press is not this
  // press's.
  const std::optional<HandoffCard> card = self->handoff_life_.card();
  if (!card || card->space != posted->space || card->serial != posted->serial) {
    return;
  }
  // Mac :1024-1044: both buttons take the prompt away.
  self->handoff_life_.Dismiss();
  self->UpdateHandoffCard();
  if (posted->button != "switch") {
    return;
  }
  // Mac :1026-1037: the window switches to the agent Space and is brought
  // forward (the shell's ShowShell with activate un-minimizes, raises and
  // activates it).
  if (self->FindWindow(card->host)) {
    self->SelectSpace(card->host, card->space);
    self->host_->ShowShell(card->host, /*activate=*/true);
  }
}

namespace {

struct PostedPillPress {
  LinuxShellController* controller;
  std::string space;
  std::string button;
};

}  // namespace

void LinuxShellController::PostAgentPillPress(const std::string& space_id,
                                              const std::string& button) {
  host_->PostTask(&LinuxShellController::RunAgentPillPress,
                  new PostedPillPress{this, space_id, button}, 0);
}

// static
void LinuxShellController::RunAgentPillPress(void* context) {
  std::unique_ptr<PostedPillPress> posted(
      static_cast<PostedPillPress*>(context));
  AgentSpacesUi& tasks = posted->controller->agent_spaces_;
  // PILL :854-863: the primary button by who holds control; the secondary
  // is Finish.
  if (posted->button == "take_control") {
    tasks.TakeControl(posted->space);
  } else if (posted->button == "hand_back") {
    tasks.HandBack(posted->space);
  } else if (posted->button == "finish") {
    tasks.Finish(posted->space);
  }
}

void LinuxShellController::SetAgentPageDevTools(AgentDevTools* devtools) {
  agent_page_theme_.reset();
  if (!devtools) {
    return;
  }
  agent_page_theme_ = std::make_unique<AgentPageTheme>(
      devtools, [this](int delay_ms, std::function<void()> task) {
        PostClosure(delay_ms, std::move(task));
      });
  UpdateAgentPageTheme();
}

void LinuxShellController::SetUnstyledOperatingPage(bool on) {
  // Mac posts .agentUnstyledOperatingPageDidChange on every set; its three
  // readers act only on what differs (PhiPreferences.swift:617-623).
  if (on == unstyled_operating_page_) {
    return;
  }
  unstyled_operating_page_ = on;
  // The page theme (Mac AgentSpaceManager.swift:414-425), then the fog and
  // the pill of every window (EdgeFogOverlayView.swift:120-141,
  // AgentSpaceOverlayView.swift:72-84).
  UpdateAgentPageTheme();
  for (auto& [shell, entry] : windows_) {
    UpdateAgentFog(*entry);
  }
}

void LinuxShellController::SetAgentDrives(AgentDriveTable* drives) {
  if (agent_drives_) {
    agent_drives_->SetOnChanged(nullptr);
  }
  agent_drives_ = drives;
  if (drives) {
    drives->SetOnChanged([this](int32_t) { PostDriveRefresh(); });
  }
  for (auto& [shell, entry] : windows_) {
    UpdateAgentFog(*entry);
  }
  RefreshTabsStates();
}

void LinuxShellController::PostDriveRefresh() {
  if (drive_refresh_posted_) {
    return;
  }
  drive_refresh_posted_ = true;
  host_->PostTask(&LinuxShellController::RunDriveRefresh, this, 0);
}

// static
void LinuxShellController::RunDriveRefresh(void* context) {
  auto* self = static_cast<LinuxShellController*>(context);
  self->drive_refresh_posted_ = false;
  for (auto& [shell, entry] : self->windows_) {
    self->UpdateAgentFog(*entry);
  }
  // The rows' agent badges; only a changed slice is sent.
  self->RefreshTabsStates();
}

std::vector<TabItem> LinuxShellController::RowsWithAgentMarks(
    const Window& window) const {
  std::vector<TabItem> rows = window.tabs.state().items;
  if (IsAgentSpaceId(window.current_space)) {
    // Mac refreshOperatingMask (AgentSpaceManager.swift:
    // 1478-1492): while the agent holds control (the fog's condition), the
    // Space's active tab, and only it, wears the badge.
    if (AgentLocked(window)) {
      for (TabItem& row : rows) {
        row.agent = row.active;
      }
    }
    return rows;
  }
  // A user's Space: the tabs the drive table says are driven.
  if (agent_drives_) {
    const AgentDriveTable& drives = *agent_drives_;
    MarkDrivenTabs(rows,
                   [&drives](int32_t tab) { return drives.IsDriven(tab); });
  }
  return rows;
}

void LinuxShellController::UpdateUserTabCover(const Window& window) {
  UserTabCover cover;
  if (agent_drives_ && window.presented != 0) {
    // The one name the live tasks' agents gave themselves.
    std::vector<std::string> names;
    for (const AgentTask& task : agent_spaces_.tasks().All()) {
      if (!task.finished) {
        names.push_back(task.agent_name);
      }
    }
    const AgentDriveTable& drives = *agent_drives_;
    cover = CoverOfShownTabs(
        window.tabs.state(),
        [&drives](int32_t tab) {
          return TabDrive{drives.IsDriven(tab), drives.HasHold(tab)};
        },
        SoleAgentName(names));
  }
  const bool had_keyboard = user_tab_keyboard_.erase(window.shell) > 0;
  if (cover.mask) {
    // The Space's theme and the Developer switch, as an agent Space's fog
    // (Mac shows the same EdgeFogOverlayView, :452, and themes it from the
    // window's Space, applyAgentSpaceOverlayTheme).
    const SpaceInfo* space = space_model_.Find(window.current_space);
    FogSpec fog;
    fog.theme = space ? space->theme : "";
    fog.transparent = unstyled_operating_page_;
    fog.part = cover.part;
    fog.keyboard = cover.focused;
    overlay_manager_.SetFog(window.shell, std::move(fog));
    if (cover.focused) {
      user_tab_keyboard_.insert(window.shell);
    }
  } else {
    overlay_manager_.ClearFog(window.shell);
  }
  // The focused tab's mask is gone: the keyboard goes back to its page, as
  // Mac's hide restores the tab's focus (WebContentViewController.swift:
  // 4350-4359, :726-736); the overlay's hide alone gives it back to where
  // it was when the mask took it.
  if (had_keyboard && !cover.mask) {
    host_->FocusPresentedInstance(window.shell);
  }
  if (cover.tab != 0) {
    AgentPillSpec pill = cover.pill;
    pill.minimised = unstyled_operating_page_;
    const int32_t tab = cover.tab;
    overlay_manager_.SetAgentPill(
        window.shell, std::move(pill),
        [this, tab](phi_framework::ShellId, const std::string& button) {
          PostUserTabPillPress(tab, button);
        });
  } else {
    overlay_manager_.ClearAgentPill(window.shell);
  }
}

bool LinuxShellController::FocusedTabMasked(const Window& window) const {
  if (!agent_drives_ || window.presented == 0 ||
      IsAgentSpaceId(window.current_space)) {
    return false;
  }
  for (const TabItem& item : window.tabs.state().items) {
    if (item.active) {
      return agent_drives_->IsDriven(item.id);
    }
  }
  return false;
}

namespace {

struct PostedUserTabPress {
  LinuxShellController* controller;
  int32_t tab;
  std::string button;
};

}  // namespace

void LinuxShellController::PostUserTabPillPress(int32_t tab,
                                                const std::string& button) {
  host_->PostTask(&LinuxShellController::RunUserTabPillPress,
                  new PostedUserTabPress{this, tab, button}, 0);
}

// static
void LinuxShellController::RunUserTabPillPress(void* context) {
  std::unique_ptr<PostedUserTabPress> posted(
      static_cast<PostedUserTabPress*>(context));
  AgentDriveTable* drives = posted->controller->agent_drives_;
  if (!drives) {
    return;
  }
  // REG:257-305: the table answers each button.
  if (posted->button == "take_control") {
    drives->TakeControl(posted->tab);
  } else if (posted->button == "hand_back") {
    drives->HandBack(posted->tab);
  } else if (posted->button == "finish") {
    drives->Finish(posted->tab);
  }
}

void LinuxShellController::UpdateAgentPageTheme() {
  // Mac refreshOperatingPageTheme (AgentSpaceManager.swift:1494-1509): the
  // task's pages are styled while it wears the mask, the agent holding
  // control (the fog's signal, :1490-1493), watched or not; else cleared.
  // The theme is the agent Space's, which the user can change only while
  // holding control (EditableSpace).
  if (!agent_page_theme_) {
    return;
  }
  std::map<int64_t, std::string> wanted;
  for (const SpaceModel::AgentSpace& space : space_model_.agent_spaces()) {
    // agent_controls is the fog's own condition (AgentLocked); a kept
    // completed task never has it.
    // The Developer switch clears every page (Mac :1496-1500).
    if (space.agent_controls && space.window != 0 &&
        !unstyled_operating_page_) {
      wanted[space.window] = AgentPageThemeSheet(space.info.theme);
    }
  }
  agent_page_theme_->Sync(wanted);
}

bool LinuxShellController::HoldsInstance(const Window& window,
                                         int64_t window_id) const {
  return window.instances.count(window_id) != 0 ||
         (window_id == window.presented &&
          agent_instances_.count(window_id) != 0);
}

}  // namespace phi_client
