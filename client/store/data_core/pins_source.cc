// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/pins_source.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/pin_store.h"
#include "client/pinned_rebind.h"
#include "client/pinned_tabs.h"
#include "client/png_encode.h"
#include "client/store/data_core/profiles_source.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/tab_backend.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/bookmarks_view.h"
#include "datacore/model/owner.h"
#include "datacore/model/pins_view.h"
#include "datacore/model/read_model.h"

namespace phi_client::data_core {

namespace {

namespace host_v1 = phi_datacore::host_v1;

// The core's scope numbers differ from the client's (phi_host.proto
// PinScope APP=1, PROFILE=2, SPACE=3; pin_store.h kSpace=0, kProfile=1,
// kApp=2): a switch, never the number. An unset scope is the core's
// default, Profile (Mac SpacesSettingsView.swift:705-709).
PinnedTabScope ScopeOf(host_v1::PinScope scope) {
  switch (scope) {
    case host_v1::PinScope::kApp:
      return PinnedTabScope::kApp;
    case host_v1::PinScope::kSpace:
      return PinnedTabScope::kSpace;
    default:
      return PinnedTabScope::kProfile;
  }
}

// The core's number of |scope| (ScopeOf's way back).
host_v1::PinScope CoreScopeOf(PinnedTabScope scope) {
  switch (scope) {
    case PinnedTabScope::kApp:
      return host_v1::PinScope::kApp;
    case PinnedTabScope::kSpace:
      return host_v1::PinScope::kSpace;
    case PinnedTabScope::kProfile:
      break;
  }
  return host_v1::PinScope::kProfile;
}

// The line of a conversion whose id map was not read (the scope did change).
void LogIdsNotRead(const std::string& what) {
  std::fprintf(stderr,
               "[PhiClient] data core: the pin ids of a scope change were "
               "not read (%s)\n",
               what.c_str());
}

// Whose Pins (profile, Space) sees under |scope| (the store's rule).
model::OwnerKey OwnerUnder(PinnedTabScope scope,
                           const std::string& profile_id,
                           const std::string& space_id) {
  switch (scope) {
    case PinnedTabScope::kApp:
      return model::OwnerKey::App();
    case PinnedTabScope::kProfile:
      return model::OwnerKey::Profile(profile_id);
    case PinnedTabScope::kSpace:
      break;
  }
  return SpaceOwnerOf(profile_id, space_id);
}

// The record of |pin|, one of |owned| (its owner's Pins in display order).
// The store's two forms of a pinned split, a pair naming each other as
// partner and a list of three or four panes, are one unit here: its members
// in display order (the model keeps them next to each other).
PinRecord RecordOf(const model::PinView& pin,
                   const std::vector<model::PinView>& owned) {
  PinRecord record;
  record.guid = pin.id;
  record.url = pin.url;
  record.title = pin.title;
  record.icon = pin.icon;
  if (!pin.partner.empty() || !pin.panes.empty()) {
    for (const model::PinView& other : owned) {
      if (other.id == pin.id || other.id == pin.partner ||
          std::find(pin.panes.begin(), pin.panes.end(), other.id) !=
              pin.panes.end()) {
        record.unit.push_back(other.id);
      }
    }
    record.layout = pin.layout;
  }
  return record;
}

// A URL as Mac's data-core branch sends it, as bookmarks: user_text, the text
// as it is (DataCorePins.swift:138-140, :150, :183).
host_v1::UrlInput UserText(const std::string& url) {
  host_v1::UrlInput input;
  input.kind.emplace<host_v1::UrlInput::kUserText>(url);
  return input;
}

model::Families Reads(host_v1::Family family) {
  model::Families reads;
  reads.Add(family);
  return reads;
}

// phi_host.proto SetPinIcon: "1 to 256 UTF-8 bytes, no control character,
// not "default"" (DC crates/phi-store/src/data_pin_icon.rs valid_pin_icon,
// Rust's char::is_control: U+0000-001F, U+007F-009F); anything else is
// refused at the submit (INVALID_ARGUMENT), so such an icon is not sent.
// UTF-8 validity is not checked: the client's icons are ASCII storage
// values ("phi:<id>", pinned_ui.cc).
bool SendableIcon(const std::string& icon) {
  if (icon.empty() || icon.size() > 256 || icon == "default") {
    return false;
  }
  for (size_t i = 0; i < icon.size(); ++i) {
    const auto byte = static_cast<unsigned char>(icon[i]);
    const bool c1 = byte == 0xC2 && i + 1 < icon.size() &&
                    static_cast<unsigned char>(icon[i + 1]) >= 0x80 &&
                    static_cast<unsigned char>(icon[i + 1]) <= 0x9F;
    if (byte < 0x20 || byte == 0x7F || c1) {
      return false;
    }
  }
  return true;
}

// The words of the line of a device-local write (a seen mark, an icon) that
// the core refused: its rejection's code, as Unwritten says it for a
// command.
std::string Refused(const std::optional<host_v1::Rejection>& rejection) {
  return "rejected " + std::to_string(static_cast<unsigned>(
                           rejection.value_or(host_v1::Rejection()).code));
}

// phi_host.proto RowImageWrite: "At most 262144 bytes" (a 256x256 BGRA image,
// DC crates/phi-store/src/data_images.rs MAX_WRITTEN_IMAGE_BYTES). A larger
// favicon is not stored, and not scaled down.
constexpr size_t kMaxImageBytes = 262144;

// The one stderr line of a favicon read the core did not answer with the
// images, as LogUnwritten's for a write.
void LogUnread(const std::string& what) {
  std::fprintf(stderr, "[PhiClient] data core: Favicon was not read (%s)\n",
               what.c_str());
}

// A pane's image as the client's bitmap: a BGRA image whose size matches
// (FaviconBitmap::Valid, the old source's rule for a stored favicon); nullopt
// for none, an encoded image (this client writes BGRA only and decodes
// nothing), one the core would not send (PaneImage too_large) and a malformed
// one. A side over kMaxPngSide is checked before the conversion to int (Valid's
// own bound).
std::optional<FaviconBitmap> BitmapOf(
    const std::optional<host_v1::PaneImage>& pane) {
  const host_v1::LocalAsset* asset =
      pane ? std::get_if<host_v1::PaneImage::kImage>(&pane->kind) : nullptr;
  const host_v1::BgraImage* bgra =
      asset ? std::get_if<host_v1::LocalAsset::kBgra>(&asset->kind) : nullptr;
  if (!bgra || bgra->width > static_cast<uint32_t>(kMaxPngSide) ||
      bgra->height > static_cast<uint32_t>(kMaxPngSide)) {
    return std::nullopt;
  }
  FaviconBitmap bitmap;
  bitmap.width = static_cast<int>(bgra->width);
  bitmap.height = static_cast<int>(bgra->height);
  bitmap.bgra.assign(bgra->pixels.begin(), bgra->pixels.end());
  if (!bitmap.Valid()) {
    return std::nullopt;
  }
  return bitmap;
}

}  // namespace

std::shared_ptr<const model::PinsView> PinsSource::View() const {
  return access_.usable() ? access_.model().pins() : nullptr;
}

bool PinsSource::Has(const std::string& guid) const {
  const std::shared_ptr<const model::PinsView> view = View();
  return view && view->Find(guid);
}

std::optional<host_v1::Completed> PinsSource::Answered(
    const char* call,
    std::optional<host_v1::Completed> completed,
    const std::string& why) {
  if (wrote_) {
    wrote_();
  }
  if (!completed) {
    LogUnwritten(call, why);
  }
  return completed;
}

std::optional<host_v1::Outcome> PinsSource::Write(
    const char* call,
    host_v1::Command command,
    std::initializer_list<size_t> success) {
  std::string why;
  std::optional<host_v1::Completed> answer =
      channel_.Execute(std::move(command), Reads(host_v1::Family::kPins), &why);
  const std::optional<host_v1::Completed> completed =
      Answered(call, std::move(answer), why);
  if (!completed) {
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

std::optional<host_v1::Completed> PinsSource::Submit(
    const char* call,
    host_v1::Submission work,
    const model::Families& reads) {
  std::string why;
  std::optional<host_v1::Completed> answer =
      channel_.Submit(std::move(work), reads, &why);
  return Answered(call, std::move(answer), why);
}

bool PinsSource::Usable() const {
  return access_.usable();
}

std::vector<PinRecord> PinsSource::Pins(const std::string& profile_id,
                                        const std::string& space_id) {
  std::vector<PinRecord> result;
  const std::shared_ptr<const model::PinsView> view = access_.model().pins();
  if (!access_.usable() || !view) {
    return result;
  }
  const std::vector<model::PinView>& pins =
      view->Of(OwnerUnder(ScopeOf(view->scope), profile_id, space_id));
  result.reserve(pins.size());
  for (const model::PinView& pin : pins) {
    result.push_back(RecordOf(pin, pins));
  }
  return result;
}

// The old store (phi_local_store.cc CreatePin): an empty url is refused,
// the owner is the scope's (OwnerFor, here OwnerUnder), the Pin is
// appended. The core's CreatePins with one entry and no index has that
// shape (phi_host.proto CreatePins: "Absent: append").
std::string PinsSource::CreatePin(const std::string& profile_id,
                                  const std::string& space_id,
                                  const std::string& url,
                                  const std::string& title) {
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view || url.empty()) {
    return std::string();
  }
  host_v1::Command command;
  host_v1::CreatePins& create =
      command.kind.emplace<host_v1::Command::kCreatePins>();
  create.owner =
      PinOwnerOf(OwnerUnder(ScopeOf(view->scope), profile_id, space_id));
  create.scope_generation = view->scope_generation;
  host_v1::NewPin& entry = create.entries.emplace_back();
  entry.title = title;
  entry.url = UserText(url);
  const std::optional<host_v1::Outcome> outcome =
      Write("CreatePin", std::move(command), {host_v1::Outcome::kCreated});
  if (!outcome) {
    return std::string();
  }
  const std::vector<std::string>& ids =
      std::get<host_v1::Outcome::kCreated>(outcome->kind).ids;
  if (ids.size() != 1) {
    LogUnwritten("CreatePin", "unexpected answer");
    return std::string();
  }
  return ids.front();
}

// Mac's one write of a unit (DataCorePins.swift entries, :144-175): a pair
// is two entries naming each other's batch position as partner, three or
// four are entries that each state every member's position in pane order
// (DC AccountSession.swift splitPins); every entry has the layout. No index:
// appended, after the last Pin; else at that row of the owner's list. The core
// refuses fewer than two panes and more than four (phi_host.proto
// NewPin.panes), an empty url is the old store's refusal (CreatePin): neither
// is sent.
std::vector<std::string> PinsSource::CreatePinUnit(
    const std::string& profile_id,
    const std::string& space_id,
    const std::vector<PinPane>& panes,
    const std::string& layout,
    std::optional<size_t> index) {
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view || panes.size() < 2 || panes.size() > 4 ||
      std::any_of(panes.begin(), panes.end(),
                  [](const PinPane& pane) { return pane.url.empty(); })) {
    return {};
  }
  host_v1::Command command;
  host_v1::CreatePins& create =
      command.kind.emplace<host_v1::Command::kCreatePins>();
  create.owner =
      PinOwnerOf(OwnerUnder(ScopeOf(view->scope), profile_id, space_id));
  create.scope_generation = view->scope_generation;
  // Absent: append (phi_host.proto CreatePins.index), as Mac sends it
  // (DataCorePins.swift:167-174).
  if (index) {
    create.index = static_cast<int64_t>(*index);
  }
  std::vector<uint32_t> positions;
  for (size_t i = 0; i < panes.size(); ++i) {
    positions.push_back(static_cast<uint32_t>(i));
  }
  for (size_t i = 0; i < panes.size(); ++i) {
    host_v1::NewPin& entry = create.entries.emplace_back();
    entry.title = panes[i].title;
    entry.url = UserText(panes[i].url);
    entry.layout = layout;
    if (panes.size() == 2) {
      entry.partner = static_cast<uint32_t>(1 - i);
    } else {
      entry.panes = positions;
    }
  }
  const std::optional<host_v1::Outcome> outcome =
      Write("CreatePinUnit", std::move(command), {host_v1::Outcome::kCreated});
  if (!outcome) {
    return {};
  }
  const std::vector<std::string>& ids =
      std::get<host_v1::Outcome::kCreated>(outcome->kind).ids;
  if (ids.size() != panes.size()) {
    LogUnwritten("CreatePinUnit", "unexpected answer");
    return {};
  }
  return ids;
}

// Mac's Unpin Split (BrowserState.swift:9038, DataCorePinStore.swift:390-397):
// one DeletePin of the Pin's whole unit, only_this_pane false. |guid| is
// resolved in (profile, Space) as for RemovePin.
bool PinsSource::RemovePinUnit(const std::string& guid,
                               const std::string& profile_id,
                               const std::string& space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  const std::string resolved = ResolvePin(guid, profile_id, space_id);
  const model::PinView* row =
      view && !resolved.empty() ? view->Find(resolved) : nullptr;
  if (!row) {
    return false;
  }
  host_v1::Command command;
  host_v1::DeletePin& remove =
      command.kind.emplace<host_v1::Command::kDeletePin>();
  remove.id = resolved;
  remove.owner = PinOwnerOf(row->owner);
  remove.scope_generation = view->scope_generation;
  remove.only_this_pane = false;
  return Write("RemovePinUnit", std::move(command),
               {host_v1::Outcome::kChanged})
      .has_value();
}

// Mac's one write of a drag in the grid (BrowserState.swift:8599-8656,
// DataCorePinStore.swift:407-416): a TransferPin within the owner takes the
// Pin's whole unit. Its index is a row of the owner's list without the unit's
// rows (index_includes_source false), past the last one for the end. The order
// it already has is Unchanged, true.
bool PinsSource::MovePinUnit(const std::string& guid,
                             const std::string& before,
                             const std::string& profile_id,
                             const std::string& space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  const std::string moving = ResolvePin(guid, profile_id, space_id);
  const std::string anchor =
      before.empty() ? before : ResolvePin(before, profile_id, space_id);
  const model::PinView* row =
      view && !moving.empty() ? view->Find(moving) : nullptr;
  if (!row || (anchor.empty() && !before.empty())) {
    return false;
  }
  const auto in_unit_of = [](const PinRecord& record, const std::string& id) {
    return record.guid == id ||
           std::find(record.unit.begin(), record.unit.end(), id) !=
               record.unit.end();
  };
  int64_t index = 0;
  bool placed = false;
  for (const PinRecord& record : Pins(profile_id, space_id)) {
    const bool at_anchor = !anchor.empty() && in_unit_of(record, anchor);
    if (in_unit_of(record, moving)) {
      if (at_anchor) {
        return false;
      }
      continue;
    }
    placed = placed || at_anchor;
    index += placed ? 0 : 1;
  }
  host_v1::Command command;
  host_v1::TransferPin& transfer =
      command.kind.emplace<host_v1::Command::kTransferPin>();
  transfer.id = moving;
  transfer.source = PinOwnerOf(row->owner);
  transfer.target = transfer.source;
  transfer.index = index;
  transfer.index_includes_source = false;
  transfer.scope_generation = view->scope_generation;
  return Write("MovePinUnit", std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// The old store resolves |guid| in (profile, Space) and deletes that one row; a
// partner stays, its link and layout cleared (phi_local_store.cc RemovePin; Mac
// removeActivePinnedTabBody, LocalStore+PinnedTabScope.swift:502-517). The
// core's DeletePin with only_this_pane: "a pair leaves the other Pin alone". An
// existing Pin is never answered Unchanged: any answer but Changed is a
// refusal.
bool PinsSource::RemovePin(const std::string& guid,
                           const std::string& profile_id,
                           const std::string& space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  const std::string resolved = ResolvePin(guid, profile_id, space_id);
  const model::PinView* row =
      view && !resolved.empty() ? view->Find(resolved) : nullptr;
  if (!row) {
    return false;
  }
  host_v1::Command command;
  host_v1::DeletePin& remove =
      command.kind.emplace<host_v1::Command::kDeletePin>();
  remove.id = resolved;
  remove.owner = PinOwnerOf(row->owner);
  remove.scope_generation = view->scope_generation;
  remove.only_this_pane = true;
  return Write("RemovePin", std::move(command), {host_v1::Outcome::kChanged})
      .has_value();
}

// Mac's Convert (DataCorePinStore.swift:448-458): one SetPinSplit naming the
// unit as it stands, a pair by its partner, three or four by their panes in
// pane order, with the layout set; "under `keep` every member takes the
// layout of `id`; `clear` and `set` apply to every member" (phi_host.proto
// SetPinSplit). A Pin alone is no unit: nothing is sent. The layout it already
// has is Unchanged, true.
bool PinsSource::SetPinUnitLayout(const std::string& guid,
                                  const std::string& layout) {
  const std::shared_ptr<const model::PinsView> view = View();
  const model::PinView* row = view ? view->Find(guid) : nullptr;
  if (!row || (row->partner.empty() && row->panes.empty())) {
    return false;
  }
  host_v1::Command command;
  host_v1::SetPinSplit& split =
      command.kind.emplace<host_v1::Command::kSetPinSplit>();
  split.id = row->id;
  split.owner = PinOwnerOf(row->owner);
  split.scope_generation = view->scope_generation;
  if (row->panes.empty()) {
    split.split.emplace<host_v1::SetPinSplit::kPartner>(row->partner);
  } else {
    split.split.emplace<host_v1::SetPinSplit::kPanes>().ids = row->panes;
  }
  split.layout.emplace().kind.emplace<host_v1::TextPatch::kSet>(layout);
  return Write("SetPinUnitLayout", std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

// UpdatePinUrl and UpdatePin: the old store edits a Pin of the current
// scope (the snapshot lists only those) and refuses an empty url
// (phi_local_store.cc UpdatePin). "An absent member keeps its value"
// (phi_host.proto EditPin); equal values are Unchanged, true.
bool PinsSource::Edit(const char* call,
                      const std::string& guid,
                      const std::string& url,
                      const std::optional<std::string>& title) {
  const std::shared_ptr<const model::PinsView> view = View();
  const model::PinView* row = view ? view->Find(guid) : nullptr;
  if (!row || url.empty()) {
    return false;
  }
  host_v1::Command command;
  host_v1::EditPin& edit = command.kind.emplace<host_v1::Command::kEditPin>();
  edit.id = guid;
  edit.owner = PinOwnerOf(row->owner);
  edit.scope_generation = view->scope_generation;
  edit.title = title;
  edit.url = UserText(url);
  return Write(call, std::move(command),
               {host_v1::Outcome::kChanged, host_v1::Outcome::kUnchanged})
      .has_value();
}

bool PinsSource::UpdatePinUrl(const std::string& guid, const std::string& url) {
  return Edit("UpdatePinUrl", guid, url, std::nullopt);
}

// The title is written also when it is empty (the old store does).
bool PinsSource::UpdatePin(const std::string& guid,
                           const std::string& url,
                           const std::string& title) {
  return Edit("UpdatePin", guid, url, title);
}

// The icon is device-local (phi_host.proto SetPinIcon: no operation; the store
// is filled here, as the profile rows' submissions do, write_channel.h Submit).
// "default" is the reset (the icon absent). The icon the Pin has is UNCHANGED,
// true (the old store answers false, and its one caller ignores the answer,
// pinned_actions.cc ChangeIcon).
bool PinsSource::UpdatePinIcon(const std::string& guid,
                               const std::string& icon) {
  if (!Has(guid) || (icon != "default" && !SendableIcon(icon))) {
    return false;
  }
  host_v1::Submission work;
  host_v1::SetPinIcon& set =
      work.work.emplace<host_v1::Submission::kSetPinIcon>();
  set.store = channel_.store();
  set.pin = guid;
  if (icon != "default") {
    set.icon = icon;
  }
  const std::optional<host_v1::Completed> completed =
      Submit("UpdatePinIcon", std::move(work), Reads(host_v1::Family::kPins));
  if (!completed) {
    return false;
  }
  const host_v1::PinIconSet* answer =
      std::get_if<host_v1::Completed::kPinIconSet>(&completed->result);
  if (answer && (answer->outcome == host_v1::PinIconOutcome::kSet ||
                 answer->outcome == host_v1::PinIconOutcome::kUnchanged)) {
    return true;
  }
  LogUnwritten("UpdatePinIcon",
               answer && answer->outcome == host_v1::PinIconOutcome::kRefused
                   ? Refused(answer->rejection)
                   : Unwritten(*completed));
  return false;
}

// A Pin or a bookmark: the old source reads either row's favicon
// (core_space_source.cc Favicon). A folder holds no image (phi_host.proto
// RowImagesRow: "A folder is none").
std::optional<PinsSource::ImageRowView> PinsSource::ImageRow(
    const std::string& id) const {
  if (!access_.usable()) {
    return std::nullopt;
  }
  if (const std::shared_ptr<const model::PinsView> pins =
          access_.model().pins()) {
    if (const model::PinView* pin = pins->Find(id)) {
      return ImageRowView{pin->revision, pin->image_primary,
                          host_v1::Family::kPins};
    }
  }
  const std::shared_ptr<const model::BookmarksView> marks =
      access_.model().bookmarks();
  const model::BookmarkView* row = marks ? marks->Find(id, nullptr) : nullptr;
  if (!row || row->folder) {
    return std::nullopt;
  }
  return ImageRowView{row->revision, row->image_primary,
                      host_v1::Family::kBookmarks};
}

// A kept image is "dropped when the row's revision moves or the row leaves the
// view". A moved revision is a miss at the lookup; a row that left is dropped
// here, but only when the cache holds more entries than the views have rows
// (then some are surely gone), so a cold pass over n rows does not walk the
// cache n times.
void PinsSource::KeepImage(const std::string& guid,
                           int64_t revision,
                           std::optional<FaviconBitmap> bitmap) {
  size_t rows = 0;
  if (const std::shared_ptr<const model::PinsView> pins =
          access_.model().pins()) {
    for (const auto& [owner, list] : pins->by_owner) {
      rows += list.size();
    }
  }
  if (const std::shared_ptr<const model::BookmarksView> marks =
          access_.model().bookmarks()) {
    for (const auto& [owner, tree] : marks->trees) {
      rows += tree.nodes.size();
    }
  }
  if (images_.size() >= rows) {
    for (auto it = images_.begin(); it != images_.end();) {
      it = ImageRow(it->first) ? std::next(it) : images_.erase(it);
    }
  }
  images_.insert_or_assign(guid, KeptImage{revision, std::move(bitmap)});
}

// A row whose image flag is not set is not read; otherwise the image kept under
// the row's revision, or, on a miss, one synchronous ReadRowImages of that row
// (it always fits one answer: the core sends at most two images of at most 1
// MiB, phi_host.proto RowImages). An answer that is not complete or names no
// row is none, with a line. Kept until the row's revision moves ("Any edit of
// the row moves it", phi_host.proto RowImagesRow) or the row leaves the views;
// a read that was not answered is not kept.
bool PinsSource::Favicon(const std::string& guid, FaviconBitmap* out) {
  const std::optional<ImageRowView> row = ImageRow(guid);
  if (!row || !row->image) {
    return false;
  }
  auto kept = images_.find(guid);
  if (kept == images_.end() || kept->second.revision != row->revision) {
    host_v1::Submission work;
    host_v1::ReadRowImages& read =
        work.work.emplace<host_v1::Submission::kReadRowImages>();
    read.store = channel_.store();
    read.rows.push_back(guid);
    std::string why;
    // A read changes nothing: no family to wait for.
    const std::optional<host_v1::Completed> completed =
        channel_.Submit(std::move(work), model::Families(), &why);
    if (wrote_) {
      // The source holds its notices while the channel waits (also for a
      // read): what came meanwhile is delivered from a later task.
      wrote_();
    }
    if (!completed) {
      LogUnread(why);
      return false;
    }
    const host_v1::RowImages* answer =
        std::get_if<host_v1::Completed::kRowImages>(&completed->result);
    if (!answer) {
      LogUnread(Unwritten(*completed));
      return false;
    }
    std::optional<FaviconBitmap> bitmap;
    if (!answer->complete || answer->rows.size() != 1) {
      LogUnread("unexpected answer");
    } else if (answer->rows.front().found) {
      bitmap = BitmapOf(answer->rows.front().primary);
    }
    KeepImage(guid, row->revision, std::move(bitmap));
    kept = images_.find(guid);
  }
  const std::optional<FaviconBitmap>& bitmap = kept->second.bitmap;
  if (!bitmap.has_value()) {
    return false;
  }
  *out = *bitmap;
  return true;
}

// The old source writes a Valid bitmap into pane 0 of any row
// (core_space_source.cc SetFavicon). One write per call: a batch of up to 100
// images of 256 KiB would pass the 16 MiB a message may have (DC
// crates/phi-runtime/src/host/wire.rs MAX_MESSAGE_BYTES). No expected_url
// (SaveFavicons compares the URLs itself). A bitmap over the core's limit, like
// one that is not Valid or a row that is not there, submits nothing and writes
// no line (SaveFavicons tries again at every send).
bool PinsSource::SetFavicon(const std::string& guid,
                            const FaviconBitmap& bitmap) {
  const std::optional<ImageRowView> row =
      bitmap.Valid() && bitmap.bgra.size() <= kMaxImageBytes ? ImageRow(guid)
                                                             : std::nullopt;
  if (!row) {
    return false;
  }
  host_v1::Submission work;
  host_v1::SetRowImages& set =
      work.work.emplace<host_v1::Submission::kSetRowImages>();
  set.store = channel_.store();
  host_v1::RowImageWrite& write = set.writes.emplace_back();
  write.row = guid;
  write.pane = 0;
  host_v1::BgraImage& pixels =
      write.change.emplace<host_v1::RowImageWrite::kImage>()
          .kind.emplace<host_v1::LocalAsset::kBgra>();
  pixels.pixels.assign(bitmap.bgra.begin(), bitmap.bgra.end());
  pixels.width = static_cast<uint32_t>(bitmap.width);
  pixels.height = static_cast<uint32_t>(bitmap.height);
  const std::optional<host_v1::Completed> completed =
      Submit("SetFavicon", std::move(work), Reads(row->family));
  if (!completed) {
    return false;
  }
  const host_v1::RowImagesWritten* written =
      std::get_if<host_v1::Completed::kRowImagesWritten>(&completed->result);
  if (!written) {
    LogUnwritten("SetFavicon", Unwritten(*completed));
    return false;
  }
  const host_v1::RowImageOutcome outcome =
      written->results.size() == 1 ? written->results.front().outcome
                                   : host_v1::RowImageOutcome::kUnspecified;
  switch (outcome) {
    case host_v1::RowImageOutcome::kChanged:
    case host_v1::RowImageOutcome::kUnchanged:
      // Kept under the revision the re-read shows (no read back).
      if (const std::optional<ImageRowView> written_row = ImageRow(guid)) {
        KeepImage(guid, written_row->revision, bitmap);
      }
      return true;
    case host_v1::RowImageOutcome::kRefused:
      LogUnwritten("SetFavicon", Refused(written->results.front().rejection));
      return false;
    case host_v1::RowImageOutcome::kUrlMismatch:
      LogUnwritten("SetFavicon", "url mismatch");
      return false;
    default:
      LogUnwritten("SetFavicon", "unexpected answer");
      return false;
  }
}

// pin_store.h SetLastSeen: a click stamps the row with the wall clock in ms
// (core_space_source.cc SetLastSeen). The old source's mark is shared with
// BookmarkStore, so a bookmark's id is marked too; a folder or an unknown row
// is false (phi_local_store.cc SetLastSeen). The core keeps the later time: a
// mark that changes nothing is Unchanged, still true (phi_host.proto
// RowSeenOutcome).
bool PinsSource::SetLastSeen(const std::string& guid) {
  model::Families reads = Reads(host_v1::Family::kPins);
  if (!Has(guid)) {
    const std::shared_ptr<const model::BookmarksView> marks =
        access_.usable() ? access_.model().bookmarks() : nullptr;
    const model::BookmarkView* row =
        marks ? marks->Find(guid, nullptr) : nullptr;
    if (!row || row->folder) {
      return false;
    }
    reads = Reads(host_v1::Family::kBookmarks);
  }
  host_v1::Submission work;
  host_v1::MarkRowSeen& mark =
      work.work.emplace<host_v1::Submission::kMarkRowSeen>();
  mark.row = guid;
  mark.seen_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::system_clock::now().time_since_epoch())
                     .count();
  const std::optional<host_v1::Completed> completed =
      Submit("SetLastSeen", std::move(work), reads);
  if (!completed) {
    return false;
  }
  const host_v1::RowSeen* seen =
      std::get_if<host_v1::Completed::kRowSeen>(&completed->result);
  if (seen && (seen->outcome == host_v1::RowSeenOutcome::kMarked ||
               seen->outcome == host_v1::RowSeenOutcome::kUnchanged)) {
    return true;
  }
  LogUnwritten("SetLastSeen",
               seen && seen->outcome == host_v1::RowSeenOutcome::kRefused
                   ? Refused(seen->rejection)
                   : Unwritten(*completed));
  return false;
}

PinnedTabScope PinsSource::Scope() const {
  const std::shared_ptr<const model::PinsView> view = access_.model().pins();
  return access_.usable() && view ? ScopeOf(view->scope)
                                  : PinnedTabScope::kProfile;
}

// The old store converts in one write (phi_local_store.cc ChangePinScope,
// MigratePins). The core takes two steps: ChangePinScope requests the scope
// ("the conversion itself is ApplyPinScope", phi_host.proto), and the call
// waits for both. The scope it has with nothing pending is Unchanged before the
// core, as the old source; a choice pending at entry (a kill between the steps
// left it; the core's follower applies it) fails: kFailed, not kUnavailable,
// which the settings page shows as "Local browser data is unavailable."
// (ui/src/settings/SettingsApp.tsx). An Apply the core refused as
// SCOPE_APPLICATION_BLOCKED is cancelled and is kBlocked.
PinScopeChange PinsSource::ChangeScope(PinnedTabScope scope,
                                       const std::string& preferred_profile_id,
                                       const std::string& preferred_space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view) {
    return PinScopeChange::kUnavailable;
  }
  if (view->pending) {
    LogUnwritten("ChangeScope", "a scope change is pending");
    return PinScopeChange::kFailed;
  }
  if (ScopeOf(view->scope) == scope) {
    return PinScopeChange::kUnchanged;
  }
  changing_scope_ = true;
  const PinScopeChange result =
      RequestAndApply(*view, scope, preferred_profile_id, preferred_space_id);
  changing_scope_ = false;
  // What the steps held (a PinScopeApplied among it) is handled now.
  if (wrote_) {
    wrote_();
  }
  return result;
}

PinScopeChange PinsSource::RequestAndApply(
    const model::PinsView& view,
    PinnedTabScope scope,
    const std::string& preferred_profile_id,
    const std::string& preferred_space_id) {
  const host_v1::PinScope target = CoreScopeOf(scope);
  host_v1::Command request;
  host_v1::ChangePinScope& change =
      request.kind.emplace<host_v1::Command::kChangePinScope>();
  change.source = view.scope;
  change.target = target;
  change.generation = view.scope_generation;
  if (!preferred_profile_id.empty()) {
    change.preferred_profile = preferred_profile_id;
  }
  // The default Space is no preferred Space.
  if (!preferred_space_id.empty() &&
      preferred_space_id != kDataCoreDefaultSpaceId) {
    change.preferred_space = preferred_space_id;
  }
  const std::optional<host_v1::Outcome> requested = Write(
      "ChangeScope", std::move(request),
      {host_v1::Outcome::kPinScopeRequested, host_v1::Outcome::kUnchanged});
  if (!requested) {
    return PinScopeChange::kFailed;
  }
  if (requested->kind.index() == host_v1::Outcome::kUnchanged) {
    return PinScopeChange::kUnchanged;
  }
  // "The core can also apply a requested scope by itself" (phi_host.proto
  // ApplyPinScope): the re-read shows the target and nothing pending then.
  const auto applied = [this, target] {
    const std::shared_ptr<const model::PinsView> now = View();
    return now && now->scope == target && !now->pending;
  };
  std::shared_ptr<const model::PinsView> now = View();
  if (!now || !now->pending) {
    if (!applied()) {
      LogUnwritten("ChangeScope", "no scope choice is pending");
      return PinScopeChange::kFailed;
    }
  } else {
    const host_v1::PendingPinScope pending =
        now->pending.value_or(host_v1::PendingPinScope());
    host_v1::Command apply;
    host_v1::ApplyPinScope& step =
        apply.kind.emplace<host_v1::Command::kApplyPinScope>();
    step.transition = pending.transition;
    step.desired_revision = pending.desired_revision;
    std::string why;
    std::optional<host_v1::Completed> answer =
        channel_.Execute(std::move(apply), Reads(host_v1::Family::kPins), &why);
    const std::optional<host_v1::Completed> completed =
        Answered("ChangeScope", std::move(answer), why);
    // No answer (the mount ended, the core did not take it): the conversion may
    // be on disk; nothing is cancelled.
    if (!completed) {
      return PinScopeChange::kFailed;
    }
    const host_v1::Outcome* outcome =
        std::get_if<host_v1::Completed::kOutcome>(&completed->result);
    const host_v1::Rejection* rejection =
        outcome ? std::get_if<host_v1::Outcome::kRejected>(&outcome->kind)
                : nullptr;
    const bool converted =
        (outcome && outcome->kind.index() == host_v1::Outcome::kChanged) ||
        (rejection && rejection->code == host_v1::RejectionCode::kStaleScope &&
         applied());
    if (!converted) {
      // Back to the scope it had ("the store is as it was before", pin_store.h
      // PinScopeChange); a cancel that fails says so in its own line and leaves
      // the choice pending.
      LogUnwritten("ChangeScope", Unwritten(*completed));
      host_v1::Command cancel;
      host_v1::CancelPinScope& back =
          cancel.kind.emplace<host_v1::Command::kCancelPinScope>();
      back.transition = pending.transition;
      back.desired_revision = pending.desired_revision;
      Write("CancelPinScope", std::move(cancel), {host_v1::Outcome::kChanged});
      // Held back by the core (while a hidden Space still holds pins, among
      // other causes the code does not tell apart) is told apart from a failed
      // write; the cancel is the same.
      return rejection && rejection->code ==
                              host_v1::RejectionCode::kScopeApplicationBlocked
                 ? PinScopeChange::kBlocked
                 : PinScopeChange::kFailed;
    }
  }
  // The scope did change: kChanged also when its map cannot be read (live
  // tabs then stay unresolved, as Mac leaves unpaired ones,
  // linux_shell_pin_scope.cc). The map of the conversion before is no
  // longer the last one: it goes when this one's is not read.
  if (!ReadIdChanges()) {
    KeepIdChanges(std::string(), host_v1::PinIdChanges());
  }
  return PinScopeChange::kChanged;
}

template <size_t Index>
std::optional<
    std::variant_alternative_t<Index, decltype(host_v1::Completed::result)>>
PinsSource::ReadForIds(host_v1::Submission work) {
  std::string why;
  const std::optional<host_v1::Completed> completed =
      channel_.Submit(std::move(work), model::Families(), &why);
  if (!completed) {
    LogIdsNotRead(why);
    return std::nullopt;
  }
  const auto* answer = std::get_if<Index>(&completed->result);
  if (!answer) {
    LogIdsNotRead(Unwritten(*completed));
    return std::nullopt;
  }
  return *answer;
}

// One path for either end of the steps: the last conversion's operation, the
// host's ApplyPinScope or the core's own (phi_host.proto
// LastPinScopeConversion), then its ids.
bool PinsSource::ReadIdChanges() {
  host_v1::Submission last;
  last.work.emplace<host_v1::Submission::kReadLastPinScopeConversion>().store =
      channel_.store();
  const std::optional<host_v1::LastPinScopeConversion> conversion =
      ReadForIds<host_v1::Completed::kLastPinScopeConversion>(std::move(last));
  if (!conversion) {
    return false;
  }
  if (!conversion->converted) {
    LogIdsNotRead("no conversion recorded");
    return false;
  }
  const std::optional<host_v1::PinIdChanges> changes =
      ReadForIds<host_v1::Completed::kPinIdChanges>(
          IdChangesRead(conversion->operation));
  if (!changes) {
    return false;
  }
  if (!changes->converted) {
    LogIdsNotRead("no conversion under its operation");
    return false;
  }
  KeepIdChanges(conversion->operation, *changes);
  return true;
}

host_v1::Submission PinsSource::IdChangesRead(const std::string& operation) {
  host_v1::Submission read;
  read.work.emplace<host_v1::Submission::kReadPinIdChanges>().operation =
      operation;
  return read;
}

// phi_host.proto OwnerPinIdChanges: per owner of the new scope, old id ->
// new id; a narrowing maps one old id to a new id in each owner, a
// widening several old ids to one. A new id carries the lineages of every
// Pin it came from, so that the copies of one pin share a lineage across
// changes as the old store's do (pinned_rebind.h).
void PinsSource::KeepIdChanges(const std::string& operation,
                               const host_v1::PinIdChanges& changes) {
  std::map<model::OwnerKey, std::map<std::string, std::string>> copies;
  std::map<std::string, std::vector<std::string>> lineages;
  for (const host_v1::OwnerPinIdChanges& entry : changes.owners) {
    const std::optional<model::OwnerKey> owner =
        entry.owner ? model::OwnerOf(*entry.owner) : std::nullopt;
    if (!owner) {
      continue;
    }
    std::map<std::string, std::string>& owner_copies =
        copies[owner.value_or(model::OwnerKey())];
    for (const host_v1::PinIdChange& change : entry.changes) {
      owner_copies[change.old_id] = change.new_id;
      std::vector<std::string>& carried = lineages[change.new_id];
      for (const std::string& lineage : LineagesOf(change.old_id)) {
        if (std::find(carried.begin(), carried.end(), lineage) ==
            carried.end()) {
          carried.push_back(lineage);
        }
      }
    }
  }
  converted_by_ = operation;
  copies_ = std::move(copies);
  lineages_ = std::move(lineages);
}

std::vector<std::string> PinsSource::LineagesOf(const std::string& id) const {
  const auto found = lineages_.find(id);
  return found == lineages_.end() ? std::vector<std::string>{id}
                                  : found->second;
}

// pin_store.h: "so that a change to Profile gives each of them its set even
// when no Space uses it": every profile needs its row. The core keeps no name
// (FollowNativeProfiles writes none, the native name stands), so the names are
// not sent: the rows follow the framework's list, and the answer is whether
// each named profile has an available row.
bool PinsSource::SaveProfileNames(
    const std::map<std::string, std::string>& names) {
  if (!access_.usable() || !profiles_) {
    return false;
  }
  profiles_->FollowNativeProfiles();
  std::vector<std::string> ids;
  ids.reserve(names.size());
  for (const auto& [id, name] : names) {
    ids.push_back(id);
  }
  return profiles_->AllAvailable(ids);
}

// The data core's profile deletion removes the rows itself
// (DeleteLocalProfile): the client's deletion does not call this on the data
// core.
bool PinsSource::ForgetProfile(const std::string& /*profile_id*/) {
  access_.Refuse("ForgetProfile");
  return false;
}

// pin_store.h Variants, from the kept map: each Pin of (profile, Space) once
// per lineage it carries (LineagesOf), with the fields of the old store's merge
// signature (core_space_source.cc Variants); a partner's lineage is its first.
// A change of scope on the data core reads only the guids of these (its open
// tabs are paired by ScopeIdChanges, which always answers here); the lineages
// and the other fields keep the store contract the old store shares.
std::vector<PinVariant> PinsSource::Variants(const std::string& profile_id,
                                             const std::string& space_id) {
  std::vector<PinVariant> result;
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view) {
    return result;
  }
  for (const model::PinView& pin :
       view->Of(OwnerUnder(ScopeOf(view->scope), profile_id, space_id))) {
    // A pair only: a split of three or four carries no partner and no layout
    // here.
    PinVariant variant;
    variant.guid = pin.id;
    variant.url = pin.url;
    variant.title = pin.title;
    variant.layout = pin.partner.empty() ? std::string() : pin.layout;
    if (const model::PinView* partner =
            pin.partner.empty() ? nullptr : view->Find(pin.partner)) {
      variant.partner_lineage = LineagesOf(partner->id).front();
      variant.partner_url = partner->url;
      variant.partner_title = partner->title;
    }
    for (const std::string& lineage : LineagesOf(pin.id)) {
      variant.lineage = lineage;
      result.push_back(variant);
    }
  }
  return result;
}

// pin_store.h ResolvePin: the id itself when (profile, Space) lists it;
// else the copy the last conversion made of it in that owner, when listed
// there (the old store's ResolveActivePin; Mac activePinnedTab(resolving:),
// LocalStore+PinnedTabScope.swift:306-356). Another owner's current Pin is
// never redirected: the map names old ids only.
std::string PinsSource::ResolvePin(const std::string& guid,
                                   const std::string& profile_id,
                                   const std::string& space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view) {
    return std::string();
  }
  const model::OwnerKey owner =
      OwnerUnder(ScopeOf(view->scope), profile_id, space_id);
  const std::vector<model::PinView>& pins = view->Of(owner);
  const auto listed = [&pins](const std::string& id) {
    return std::any_of(
        pins.begin(), pins.end(),
        [&id](const model::PinView& pin) { return pin.id == id; });
  };
  if (listed(guid)) {
    return guid;
  }
  const auto copies = copies_.find(owner);
  if (copies == copies_.end()) {
    return std::string();
  }
  const auto copy = copies->second.find(guid);
  return copy != copies->second.end() && listed(copy->second) ? copy->second
                                                              : std::string();
}

// pin_store.h ScopeIdChanges: the kept map of the owner (profile, Space)
// has now (phi_host.proto OwnerPinIdChanges: "Every Pin of the new scope
// that the conversion wrote is listed with each Pin it came from"; its
// members keep their unit in pane order). An owner the map does not list
// had no id changed. A map that could not be read is an empty one: the open
// tabs of replaced records are then left unresolved (ChangeScope), never
// paired by a guess on their variants.
std::optional<std::map<std::string, std::string>> PinsSource::ScopeIdChanges(
    const std::string& profile_id,
    const std::string& space_id) {
  const std::shared_ptr<const model::PinsView> view = View();
  if (!view) {
    return std::nullopt;
  }
  const auto copies =
      copies_.find(OwnerUnder(ScopeOf(view->scope), profile_id, space_id));
  return copies == copies_.end() ? std::map<std::string, std::string>()
                                 : copies->second;
}

// The snapshot lists only the Pins of the actual scope (phi_host.proto
// PinsSnapshot: "a backup of another scope ... never part of it").
std::optional<ActivePinRecord> PinsSource::ActivePin(const std::string& guid) {
  const std::shared_ptr<const model::PinsView> view = access_.model().pins();
  if (!access_.usable() || !view) {
    return std::nullopt;
  }
  for (const auto& [owner, pins] : view->by_owner) {
    for (const model::PinView& pin : pins) {
      if (pin.id == guid) {
        ActivePinRecord found;
        OwnerIds(owner, &found.profile_id, &found.space_id);
        found.record = RecordOf(pin, pins);
        return found;
      }
    }
  }
  return std::nullopt;
}

}  // namespace phi_client::data_core
