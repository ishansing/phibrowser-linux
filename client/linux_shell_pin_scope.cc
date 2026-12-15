// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings window's "Pinned tab scope" (Mac
// SpacesSettingsView.swift:479-531, :567-678) and the open pinned tabs that
// follow their records through the change (Mac
// BrowserState+PinnedTabScope.swift:27-90, :157-179).

#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/pin_store.h"
#include "client/pinned_rebind.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/window_spaces.h"

namespace phi_client {

namespace {

// A Space instance whose Space the store knows, and the owner it asks for.
struct OwnedInstance {
  int64_t browser = 0;
  std::string profile_id;
  std::string space_id;
};

std::string OwnerKey(const OwnedInstance& instance) {
  return instance.profile_id + '\n' + instance.space_id;
}

}  // namespace

PinnedTabScope LinuxShellController::PinScopeForSettings() const {
  PinStore* pins = spaces_ ? spaces_->Pins() : nullptr;
  return pins ? pins->Scope() : PinnedTabScope::kProfile;
}

PinScopeChange LinuxShellController::ChangePinScopeForSettings(
    PinnedTabScope scope,
    const std::string& selected_space_id) {
  PinStore* pins = spaces_ ? spaces_->Pins() : nullptr;
  if (!pins) {
    return PinScopeChange::kUnavailable;
  }
  // Mac PhiChromiumCoordinator.swift:1145-1148: the active Space, else the
  // row the pane has selected; its profile. Here the active Space is the one
  // the normal Phi window used last shows, when it is a stored Space (not an
  // Incognito or agent Space, which the store does not know).
  const SpaceInfo* owner = nullptr;
  const auto window = windows_.find(FocusedNormalShell());
  if (window != windows_.end()) {
    owner = space_model_.FindStored(SpacesOf(*window->second).current.id);
  }
  if (!owner) {
    owner = space_model_.FindStored(selected_space_id);
  }
  // Every Space instance of every Phi window, shown or not, and the records
  // each saw before the change (Mac: each BrowserState keeps its runtime
  // set, BrowserState.swift:1089-1100). Incognito and agent Spaces are not
  // the store's and show no pinned tabs.
  std::vector<OwnedInstance> owned;
  for (const auto& [shell, window] : windows_) {
    for (int64_t browser : window->instances) {
      if (const SpaceInfo* space =
              space_model_.FindStored(space_model_.SpaceOfWindow(browser))) {
        owned.push_back({browser, space->profile_id, space->id});
      }
    }
  }
  std::map<std::string, std::vector<PinVariant>> before;
  for (const OwnedInstance& instance : owned) {
    if (!before.count(OwnerKey(instance))) {
      before[OwnerKey(instance)] =
          pins->Variants(instance.profile_id, instance.space_id);
    }
  }
  if (pins->Usable() && pins->Scope() != scope &&
      !pins->SaveProfileNames(profile_names_)) {
    // Mac logs it and goes on (ProfileManager.swift:521-529): a profile not
    // in the store gets no set of its own on a change to Profile.
    std::fprintf(stderr,
                 "[PhiClient] the profile list was not written to the store\n");
  }
  const PinScopeChange result =
      owner ? pins->ChangeScope(scope, owner->profile_id, owner->id)
            : pins->ChangeScope(scope, std::string(), std::string());
  if (result != PinScopeChange::kChanged) {
    return result;
  }
  // Every record has a new guid now (the migration rebuilds them). Each open
  // pinned tab is pointed at its record's copy before any view is worked
  // out, the page untouched (Mac setBinding(newGuid), :175-177): a view in
  // between would take it for an orphan, and the old guid may not resolve
  // later (after X -> Y -> X its row is gone). The copy is the one the
  // store's map of the change names, when it keeps one (Mac
  // handlePinnedTabsChanged rebinds by the scope application's answer first,
  // BrowserState.swift:1103-1107), so that the panes of a split of three or
  // four stay with their own unit; else the one the variants pair.
  std::map<std::string, std::map<std::string, std::string>> pairs;
  std::set<std::string> unpaired;
  for (const OwnedInstance& instance : owned) {
    const std::string key = OwnerKey(instance);
    if (!pairs.count(key)) {
      pairs[key] = PairAfterScopeChange(
          before[key], pins->Variants(instance.profile_id, instance.space_id),
          pins->ScopeIdChanges(instance.profile_id, instance.space_id));
      for (const PinVariant& record : before[key]) {
        if (!pairs[key].count(record.guid)) {
          unpaired.insert(record.guid);
        }
      }
    }
  }
  // A tab left without a copy is an orphan, as Mac leaves it unbound
  // (BrowserState.swift:1112-1117).
  pinned_bookmarks_.LeaveUnresolved(unpaired);
  for (const OwnedInstance& instance : owned) {
    TabsSnapshot snapshot;
    if (!tab_backend_ || !tab_backend_->Snapshot(instance.browser, &snapshot)) {
      continue;
    }
    const std::map<std::string, std::string>& copies =
        pairs[OwnerKey(instance)];
    for (const TabItem& tab : snapshot.items) {
      const auto copy = tab.tag.empty() ? copies.end() : copies.find(tab.tag);
      if (copy != copies.end() && copy->second != tab.tag) {
        tab_backend_->SetTabTag(instance.browser, tab.id, copy->second);
      }
    }
  }
  // Each window reads its tabs again: the kept list still has the old marks
  // until the framework tells of the change (seen in an experiment).
  std::vector<phi_framework::ShellId> shells;
  shells.reserve(windows_.size());
  for (const auto& [shell, window] : windows_) {
    shells.push_back(shell);
  }
  for (phi_framework::ShellId shell : shells) {
    SyncTabs(shell);
  }
  return result;
}

}  // namespace phi_client
