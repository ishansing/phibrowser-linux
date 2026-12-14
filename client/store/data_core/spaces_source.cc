// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/spaces_source.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/space_model.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/model/spaces_view.h"

namespace phi_client::data_core {

namespace {

// kUserAppearanceChoice's "Dark" (0 System, 1 Light, 2 Dark).
constexpr int64_t kDarkAppearance = 2;

model::Families FamiliesOf(std::initializer_list<host_v1::Family> families) {
  model::Families set;
  for (const host_v1::Family family : families) {
    set.Add(family);
  }
  return set;
}

bool IsIdConflict(const host_v1::Completed& completed) {
  const host_v1::StoreError* error =
      std::get_if<host_v1::Completed::kFailed>(&completed.result);
  return error && error->code == host_v1::StoreErrorCode::kOperationIdConflict;
}

}  // namespace

std::vector<SpaceInfo> SpacesSource::LoadSpaces() const {
  std::vector<SpaceInfo> result;
  const std::shared_ptr<const model::SpacesView> view =
      access_.model().spaces();
  if (access_.usable() && view) {
    result.reserve(view->spaces.size());
    for (const model::SpaceView& space : view->spaces) {
      SpaceInfo info;
      info.id = space.id;
      info.name = space.name;
      info.color = space.color_hex;
      info.icon = space.icon_name;
      info.theme = space.theme;
      info.profile_id = space.profile;
      result.push_back(std::move(info));
    }
  }
  if (result.empty()) {
    result.push_back(built_in_);
  }
  return result;
}

std::string SpacesSource::DefaultSpace() const {
  const std::shared_ptr<const model::SpacesView> view =
      access_.model().spaces();
  return access_.usable() && view ? view->default_space : std::string();
}

std::optional<model::SpaceView> SpacesSource::Listed(
    const std::string& space_id) const {
  const std::shared_ptr<const model::SpacesView> view =
      access_.model().spaces();
  if (!access_.usable() || !view) {
    return std::nullopt;
  }
  for (const model::SpaceView& space : view->spaces) {
    if (space.id == space_id) {
      return space;
    }
  }
  return std::nullopt;
}

std::optional<host_v1::Outcome> SpacesSource::Write(
    const char* call,
    host_v1::Command command,
    const model::Families& reads,
    std::initializer_list<size_t> success) {
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Execute(std::move(command), reads, &why);
  if (!completed) {
    LogUnwritten(call, why);
    return std::nullopt;
  }
  const host_v1::Outcome* outcome =
      std::get_if<host_v1::Completed::kOutcome>(&completed->result);
  if (outcome) {
    for (const size_t kind : success) {
      if (outcome->kind.index() == kind) {
        return *outcome;
      }
    }
  }
  LogUnwritten(call, Unwritten(*completed));
  return std::nullopt;
}

// The old store's refusals without a submission (core_space_source.cc
// CreateSpace: a store that is not open, an empty profile). A profile the core
// does not list as available is not checked here: the core answers
// UNAVAILABLE_OWNER.
std::string SpacesSource::CreateSpace(const SpaceInfo& space,
                                      const std::string& after_space_id) {
  if (!access_.usable() || space.profile_id.empty()) {
    return std::string();
  }
  host_v1::Command command;
  host_v1::CreateSpace& create =
      command.kind.emplace<host_v1::Command::kCreateSpace>();
  create.profile = space.profile_id;
  create.name = space.name;
  create.color_hex = space.color;
  create.icon_name = space.icon;
  create.root_title = root_title_;
  // "Absent, or a Space that cannot take part in the placement: the new
  // Space is appended" (phi_host.proto CreateSpace.after), as the old
  // store does with an anchor it has not got.
  if (!after_space_id.empty()) {
    create.after = after_space_id;
  }
  // The new Space's bookmark root comes with it: BOOKMARKS is read too.
  const std::optional<host_v1::Outcome> outcome =
      Write("CreateSpace", std::move(command),
            FamiliesOf({host_v1::Family::kSpaces, host_v1::Family::kBookmarks}),
            {host_v1::Outcome::kSpaceCreated});
  if (!outcome) {
    return std::string();
  }
  const std::string id =
      std::get<host_v1::Outcome::kSpaceCreated>(outcome->kind).id;
  // A second write (Mac CreateSpacePanel.swift:453). As the old store: a
  // theme that could not be written is not shown, and the Space stays.
  if (!space.theme.empty() &&
      !PinTheme(id, space.theme, /*keep_palette=*/false)) {
    std::fprintf(stderr,
                 "[PhiClient] the theme of the new Space is not kept\n");
  }
  return id;
}

// An unknown Space is false, equal values are true (the old store's
// UpdateSpace; the core answers Unchanged for them, DC
// crates/phi-store/src/data_space_content.rs plan_edit).
bool SpacesSource::UpdateSpace(const std::string& space_id,
                               const std::optional<std::string>& name,
                               const std::optional<std::string>& icon) {
  if (!Listed(space_id)) {
    return false;
  }
  if (!name && !icon) {
    return true;  // Nothing to write (the old store writes only its stamp).
  }
  host_v1::Command command;
  host_v1::EditSpace& edit =
      command.kind.emplace<host_v1::Command::kEditSpace>();
  edit.space = space_id;
  edit.name = name;
  edit.icon_name = icon;
  return Write("UpdateSpace", std::move(command),
               FamiliesOf({host_v1::Family::kSpaces}),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// Incognito and agent Spaces have no row in the core and are refused here
// as unknown (Mac DataCoreSpaceThemes.swift:147-158).
bool SpacesSource::SetSpaceTheme(const std::string& space_id,
                                 const std::string& theme) {
  if (!Listed(space_id)) {
    return false;
  }
  return PinTheme(space_id, theme, /*keep_palette=*/false);
}

// One command pins the theme and sets the Space's colour to the one it
// resolves to; a theme the user chooses also drops the palette (Mac
// SpaceManager.swift:7377-7396).
bool SpacesSource::PinTheme(const std::string& space_id,
                            const std::string& theme,
                            bool keep_palette) {
  host_v1::Command command;
  host_v1::SetSpaceTheme& set =
      command.kind.emplace<host_v1::Command::kSetSpaceTheme>();
  set.space = space_id;
  set.pinned.emplace();
  set.pinned->theme = theme;
  set.pinned->resolved_color_hex =
      ThemeOverlayColor(theme, appearance_() == kDarkAppearance);
  set.keep_palette = keep_palette;
  return Write("SetSpaceTheme", std::move(command),
               FamiliesOf({host_v1::Family::kSpaces}),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// Only a Space the core has no theme for takes the defaults' one, with the
// palette kept: it is not a theme the user chooses now (Mac's launch pins,
// DataCoreSpaceThemes.swift:260-284). The entries stay, unread (Mac
// docs/phi-data-core.md, "The defaults records"). The account is marked only
// when every write was taken: the next open sends the rest.
void SpacesSource::CarryThemesOver() {
  if (defaults_.SpaceThemesCarried()) {
    return;
  }
  // The view of the first load: each write installs a new one.
  const std::shared_ptr<const model::SpacesView> view =
      access_.model().spaces();
  if (!access_.usable() || !view) {
    return;
  }
  bool all_taken = true;
  for (const model::SpaceView& space : view->spaces) {
    const std::string theme = defaults_.SpaceTheme(space.id);
    if (space.theme.empty() && IsBuiltInThemeId(theme) &&
        !PinTheme(space.id, theme, /*keep_palette=*/true)) {
      all_taken = false;
    }
  }
  if (all_taken) {
    defaults_.MarkSpaceThemesCarried();
  }
}

bool SpacesSource::DeleteSpace(const std::string& space_id) {
  // The old store's "already gone" (core_space_source.cc DeleteSpace).
  if (!Listed(space_id)) {
    return false;
  }
  std::string operation = defaults_.SpaceDeletionOperation(space_id);
  const bool again = !operation.empty();
  if (!again) {
    if (!RandomOperation(&operation)) {
      LogUnwritten("DeleteSpace", "no operation id");
      return false;
    }
    // Before the submission: an UNKNOWN answer must find it after a restart
    // too.
    if (!defaults_.SetSpaceDeletionOperation(space_id, operation)) {
      LogUnwritten("DeleteSpace", "its operation could not be kept");
      return false;
    }
  }
  deleting_ = operation;
  hide_seen_ = false;
  std::string why;
  const std::optional<host_v1::Completed> completed = channel_.DeleteSpace(
      operation, space_id,
      FamiliesOf({host_v1::Family::kSpaces, host_v1::Family::kPins,
                  host_v1::Family::kBookmarks, host_v1::Family::kRules}),
      &why);
  // The core writes its record of the deletion before it asks for the
  // hide, and only then (DC data_local_space_deletion.rs
  // finish_local_space_deletion_review); a record still open is looked up
  // with a hide too (worker.rs delete_space). So an answer to a first send
  // that came without a hide of this operation leaves no open record to
  // resolve (an operation sent again: below).
  const bool recorded = hide_seen_;
  deleting_.clear();
  const host_v1::SpaceDeletion* deletion =
      completed
          ? std::get_if<host_v1::Completed::kSpaceDeletion>(&completed->result)
          : nullptr;
  // No answer: not taken (nothing changed: an operation sent again stays
  // needed), or the mount ended after it was taken (the record may be on
  // disk: kept, a later DeleteSpace finds out).
  bool keep = completed ? recorded : again || channel_.submitted();
  // An operation sent again that failed before its lookup's hide (worker.rs
  // delete_space: a store not the session's, an Err of
  // lookup_local_space_deletion) may still have an UNKNOWN record in the core,
  // which only this operation resolves (phi_host.proto SpaceDeletion UNKNOWN).
  // OperationIdConflict is final: the id is another effect's or another Space's
  // (data_local_space_deletion.rs read, request_local_space_deletion, unused),
  // so it is dropped.
  if (completed && !deletion && again && !recorded &&
      !IsIdConflict(*completed)) {
    std::fprintf(stderr,
                 "[PhiClient] data core: the deletion's operation is kept "
                 "for a later deletion\n");
    keep = true;
  }
  if (deletion) {
    switch (deletion->state) {
      case host_v1::SpaceDeletionState::kDeleted:
        // As the old store: the theme record and the active Space go (the
        // operation with them); the role is the core's, so none is named.
        if (!defaults_.ForgetSpace(space_id, std::string())) {
          std::fprintf(stderr,
                       "[PhiClient] the deleted Space's defaults were not "
                       "updated\n");
        }
        return true;
      // "A new deletion needs a new operation" / nothing to resolve.
      case host_v1::SpaceDeletionState::kNotDeleted:
      case host_v1::SpaceDeletionState::kLastSpace:
        keep = false;
        break;
      // "Send the same operation again" (phi_host.proto SpaceDeletion).
      case host_v1::SpaceDeletionState::kImporting:
        // Linux imports nothing into an account.
        std::fprintf(stderr,
                     "[PhiClient] data core: a deletion found an import "
                     "running, which Linux does not start\n");
        keep = true;
        break;
      case host_v1::SpaceDeletionState::kUnknown:
        keep = true;
        break;
      default:
        break;
    }
  }
  LogUnwritten("DeleteSpace", completed ? Unwritten(*completed) : why);
  if (!keep && !defaults_.SetSpaceDeletionOperation(space_id, std::string())) {
    std::fprintf(stderr,
                 "[PhiClient] data core: a finished deletion's operation is "
                 "still kept\n");
  }
  return false;
}

void SpacesSource::NoteHide(const std::string& operation) {
  if (!deleting_.empty() && operation == deleting_) {
    hide_seen_ = true;
  }
}

// The old store's four refusals (phi_local_store.cc ChangeSpaceProfile)
// are answered from the view without a submission: the core would answer
// the same profile with Unchanged, which the old store calls false.
bool SpacesSource::ChangeSpaceProfile(const std::string& space_id,
                                      const std::string& profile_id) {
  if (space_id == kDataCoreDefaultSpaceId || profile_id.empty()) {
    return false;
  }
  const std::optional<model::SpaceView> space = Listed(space_id);
  if (!space || space->profile == profile_id) {
    return false;
  }
  host_v1::Command command;
  host_v1::RebindSpace& rebind =
      command.kind.emplace<host_v1::Command::kRebindSpace>();
  rebind.space = space_id;
  rebind.profile = profile_id;
  // The Space's bookmark rows, and its pins when they are kept per Space,
  // move with it (DC crates/phi-store/src/data_space_binding.rs retag).
  return Write("ChangeSpaceProfile", std::move(command),
               FamiliesOf({host_v1::Family::kSpaces, host_v1::Family::kPins,
                           host_v1::Family::kBookmarks}),
               {host_v1::Outcome::kChanged})
      .has_value();
}

}  // namespace phi_client::data_core
