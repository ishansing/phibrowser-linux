// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/account_defaults.h"

#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "client/session_restore/restore_record.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

// Mac keeps the last Space in the account's UserDefaults under this key
// (AccountUserDefaults.swift:316 activeSpaceId); Windows keeps the account's
// defaults in defaults/account_defaults.json under the Mac's key names
// (phi_account_storage.h:64-68). The Linux equivalent is that file.
constexpr char kActiveSpaceKey[] = "activeSpaceId";
// The account's Space -> theme id map: Mac AccountUserDefaults.swift:328,
// Windows phi_account_storage.h:107.
constexpr char kThemeIdsKey[] = "spaceThemeIds";
// The Space that holds the default role: Mac AccountUserDefaults defaultSpaceId
// (SpaceManager.swift:1150), Windows phi_account_storage.h:106.
constexpr char kDefaultSpaceKey[] = "defaultSpaceId";
// The Spaces whose bookmark section is collapsed: Mac's standard defaults key
// (BrowserState.swift:570-588), Windows' PhiPreferences.json key
// (phi_app_model.cc:135-139), the same name here.
constexpr char kCollapsedRootsKey[] = "SidebarCollapsedBookmarkRootSpaceIds";
// The folders the user has expanded. Mac keeps them in AppKit's outline
// autosave (no portable format) and Windows not at all, so there is no name to
// follow: this one is Linux's own.
constexpr char kExpandedFoldersKey[] = "SidebarExpandedBookmarkFolderIds";
// The split bookmarks' bindings, split id -> bookmark guid: Mac's key
// (BrowserState+Bookmark.swift:519), in the account defaults as Mac's.
constexpr char kSplitBindingsKey[] = "splitBookmarkBindingsBySplitId";
// The sidebar width the account last kept: Mac AccountUserDefaults.swift:311,
// Windows phi_account_storage.h:115. A number, as Mac's Double.
constexpr char kSidebarWidthKey[] = "lastKnownSidebarWidth";
// The session restore record: Mac AccountUserDefaults.swift:343-353
// slotsRestoreSnapshot, an array of one dictionary per Phi window with the
// keys Mac writes (SpaceManager.swift:5301-5480).
constexpr char kRestoreRecordKey[] = "slotsRestoreSnapshot";
constexpr char kWindowMapKey[] = "windowMap";
constexpr char kEntryActiveSpaceKey[] = "activeSpaceId";
constexpr char kSpaceProfilesKey[] = "spaceProfileIds";
constexpr char kLandingEntryKey[] = "isLandingEntry";
constexpr char kParkedOnlyEntryKey[] = "isParkedOnlyEntry";
// Mac's key (SpaceManager.swift:5213-5215, read :5678) and Linux's own (Mac has
// no maximized); written only when true.
constexpr char kFullScreenEntryKey[] = "isFullScreen";
constexpr char kMaximizedEntryKey[] = "isMaximized";
// Linux's own key for the windowed rectangle. Mac's `frame` is an AppKit
// string, bottom-left origin (SpaceManager.swift:5216-5218), and cannot say "no
// position", so it is neither read nor written.
constexpr char kWindowRectKey[] = "windowRect";
// The data core's open Space deletions, Space id -> the deletion's operation as
// 32 lowercase hex digits (a deletion the core left UNKNOWN is resolved only by
// the same operation, phi_host.proto SpaceDeletion, also after a restart).
// Linux's own key: Mac and Windows do not delete through the data core.
constexpr char kSpaceDeletionsKey[] = "linuxSpaceDeletionOperations";
// The themes of spaceThemeIds were sent to the data core: a boolean, set once.
// Linux's own key: Mac reads no old record either (docs/phi-data-core.md, "The
// Space themes").
constexpr char kThemesCarriedKey[] = "linuxSpaceThemesInCore";
constexpr char kDefaultsRelativePath[] = "/defaults/account_defaults.json";

// A window map key as Mac reads it (decodedWindowMap,
// SpaceManager.swift:5757-5762): a positive 32-bit id, else nothing.
std::optional<int64_t> WindowIdOf(const std::string& key) {
  int32_t id = 0;
  const char* last = key.data() + key.size();
  const auto [at, error] = std::from_chars(key.data(), last, id);
  if (error != std::errc() || at != last || id <= 0) {
    return std::nullopt;
  }
  return id;
}

// A dictionary of strings as Mac reads one with `as? [String: String]`,
// except that a pair of another type drops only itself.
std::map<std::string, std::string> StringMap(const base::DictValue* dict) {
  std::map<std::string, std::string> result;
  if (dict) {
    for (const auto [key, value] : *dict) {
      if (value.is_string()) {
        result[key] = value.GetString();
      }
    }
  }
  return result;
}

// {width, height[, x, y]}: a size that is no positive integer reads as no
// rectangle; the position is kept only when both coordinates are there.
std::optional<session_restore::WindowRect> DecodeWindowRect(
    const base::DictValue* dict) {
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int> width = dict->FindInt("width");
  const std::optional<int> height = dict->FindInt("height");
  if (!width || !height || *width <= 0 || *height <= 0) {
    return std::nullopt;
  }
  session_restore::WindowRect rect;
  rect.width = *width;
  rect.height = *height;
  const std::optional<int> x = dict->FindInt("x");
  const std::optional<int> y = dict->FindInt("y");
  if (x && y) {
    rect.has_position = true;
    rect.x = *x;
    rect.y = *y;
  }
  return rect;
}

// Mac loadRestoreSnapshot (SpaceManager.swift:5650-5705): an entry that is
// not a dictionary or keeps no window is dropped; a marker that is not a
// boolean reads as false (decodedIsParkedOnlyEntry, :5741-5743).
session_restore::RestoreRecord DecodeRestoreRecord(
    const base::ListValue* list) {
  session_restore::RestoreRecord record;
  if (!list) {
    return record;
  }
  for (const base::Value& value : *list) {
    const base::DictValue* dict = value.GetIfDict();
    if (!dict) {
      continue;
    }
    session_restore::RestoreEntry entry;
    for (const auto& [key, space] : StringMap(dict->FindDict(kWindowMapKey))) {
      if (const std::optional<int64_t> id = WindowIdOf(key)) {
        entry.window_map[*id] = space;
      }
    }
    if (entry.window_map.empty()) {
      continue;
    }
    if (const std::string* active = dict->FindString(kEntryActiveSpaceKey)) {
      entry.active_space = *active;
    }
    entry.space_profiles = StringMap(dict->FindDict(kSpaceProfilesKey));
    entry.landing = dict->FindBool(kLandingEntryKey).value_or(false);
    entry.parked_only = dict->FindBool(kParkedOnlyEntryKey).value_or(false);
    entry.fullscreen = dict->FindBool(kFullScreenEntryKey).value_or(false);
    entry.maximized = dict->FindBool(kMaximizedEntryKey).value_or(false);
    entry.rect = DecodeWindowRect(dict->FindDict(kWindowRectKey));
    record.push_back(std::move(entry));
  }
  return record;
}

// Mac persistSlotsSnapshot's dictionary (SpaceManager.swift:5356-5366): the
// markers only when true, the landing Space only when there is one.
base::ListValue EncodeRestoreRecord(
    const session_restore::RestoreRecord& record) {
  base::ListValue list;
  for (const session_restore::RestoreEntry& entry : record) {
    base::DictValue dict;
    base::DictValue map;
    for (const auto& [id, space] : entry.window_map) {
      map.Set(std::to_string(id), space);
    }
    dict.Set(kWindowMapKey, std::move(map));
    base::DictValue owners;
    for (const auto& [space, profile] : entry.space_profiles) {
      owners.Set(space, profile);
    }
    dict.Set(kSpaceProfilesKey, std::move(owners));
    if (!entry.active_space.empty()) {
      dict.Set(kEntryActiveSpaceKey, entry.active_space);
    }
    if (entry.landing) {
      dict.Set(kLandingEntryKey, true);
    }
    if (entry.parked_only) {
      dict.Set(kParkedOnlyEntryKey, true);
    }
    if (entry.fullscreen) {
      dict.Set(kFullScreenEntryKey, true);
    }
    if (entry.maximized) {
      dict.Set(kMaximizedEntryKey, true);
    }
    if (entry.rect) {
      base::DictValue rect;
      rect.Set("width", entry.rect->width);
      rect.Set("height", entry.rect->height);
      if (entry.rect->has_position) {
        rect.Set("x", entry.rect->x);
        rect.Set("y", entry.rect->y);
      }
      dict.Set(kWindowRectKey, std::move(rect));
    }
    list.Append(std::move(dict));
  }
  return list;
}
// The operation's bytes from their lowercase hex (base::HexEncodeLower):
// "" for anything that is not 32 hex digits.
std::string FromHex(const std::string& hex) {
  constexpr size_t kOperationBytes = 16;
  if (hex.size() != kOperationBytes * 2) {
    return std::string();
  }
  std::string bytes;
  bytes.reserve(kOperationBytes);
  for (size_t i = 0; i < hex.size(); i += 2) {
    unsigned value = 0;
    const char* first = hex.data() + i;
    const auto [at, error] = std::from_chars(first, first + 2, value, 16);
    if (error != std::errc() || at != first + 2) {
      return std::string();
    }
    bytes.push_back(static_cast<char>(value));
  }
  return bytes;
}

}  // namespace

struct AccountDefaults::File {
  // The strings of the list `key`; anything else in it (a number, a null)
  // or a key that is not a list reads as nothing.
  std::set<std::string> Members(const char* key) const {
    std::set<std::string> members;
    const base::ListValue* list = defaults.FindList(key);
    if (list) {
      for (const base::Value& value : *list) {
        if (value.is_string()) {
          members.insert(value.GetString());
        }
      }
    }
    return members;
  }

  // Puts `id` in or out of the list `key` and writes the file; the session
  // takes the change only when the write worked (Persist). No write when the
  // list already says so.
  bool SetMember(const char* key, const std::string& id, bool present) {
    if (!writable || blocked || id.empty()) {
      return false;
    }
    std::set<std::string> members = Members(key);
    if ((members.count(id) > 0) == present) {
      return true;
    }
    if (present) {
      members.insert(id);
    } else {
      members.erase(id);
    }
    base::ListValue list;
    for (const std::string& member : members) {
      list.Append(member);
    }
    base::DictValue next = defaults.Clone();
    next.Set(key, std::move(list));
    return Persist(std::move(next));
  }

  // Writes `next` as the whole file (temp file, fsync, rename:
  // port::WriteFileDurable) and takes it as the session's copy only when
  // that worked, so memory and disk agree. False when saves are off (the
  // file could not be read) or the write failed.
  bool Persist(base::DictValue next) {
    if (blocked) {
      std::fprintf(stderr,
                   "[PhiClient] account defaults cannot be written: the file "
                   "could not be read, so nothing is saved this session\n");
      return false;
    }
    const std::optional<std::string> json = base::WriteJson(next);
    if (!json ||
        !port::WriteFileDurable(account_dir + kDefaultsRelativePath, *json)) {
      std::fprintf(stderr, "[PhiClient] account defaults: write failed\n");
      return false;
    }
    defaults = std::move(next);
    return true;
  }

  // See the constructor's comment in the header.
  void Load() {
    const std::string path = account_dir + kDefaultsRelativePath;
    std::ifstream in(path, std::ios::binary);
    if (!in && errno == ENOENT) {
      return;  // Absent: empty.
    }
    std::string text;
    if (in) {
      text.assign((std::istreambuf_iterator<char>(in)),
                  std::istreambuf_iterator<char>());
    }
    if (!in) {
      blocked = true;
      std::fprintf(stderr,
                   "[PhiClient] account defaults could not be read; saves "
                   "off\n");
      return;
    }
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
    if (dict) {
      defaults = std::move(*dict);
      return;
    }
    // The name is Windows': <file>.corrupt-<milliseconds since the epoch>.
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    const std::string aside = path + ".corrupt-" + std::to_string(now);
    if (std::rename(path.c_str(), aside.c_str()) == 0) {
      // The base name only: the log goes into feedback reports, and the
      // directories name the user and the account.
      std::fprintf(stderr,
                   "[PhiClient] account defaults are not a JSON object; set "
                   "aside as %s\n",
                   aside.substr(aside.rfind('/') + 1).c_str());
    } else {
      // Windows logs and goes on; the next save then replaces the file.
      std::fprintf(stderr,
                   "[PhiClient] account defaults are not a JSON object and "
                   "could not be set aside\n");
    }
  }

  // False for the defaults of a store that did not open.
  bool writable = false;
  // Set when saving is off: the file could not be read.
  bool blocked = false;
  std::string account_dir;
  base::DictValue defaults;
};

AccountDefaults::AccountDefaults() : file_(std::make_unique<File>()) {}

AccountDefaults::AccountDefaults(const std::string& account_dir)
    : AccountDefaults() {
  file_->writable = true;
  file_->account_dir = account_dir;
  file_->Load();
}

AccountDefaults::~AccountDefaults() = default;
AccountDefaults::AccountDefaults(AccountDefaults&&) noexcept = default;
AccountDefaults& AccountDefaults::operator=(AccountDefaults&&) noexcept =
    default;

bool AccountDefaults::writable() const {
  return file_->writable;
}

std::string AccountDefaults::LastActiveSpace() const {
  const std::string* id = file_->defaults.FindString(kActiveSpaceKey);
  return id ? *id : std::string();
}

void AccountDefaults::SaveLastActiveSpace(const std::string& space_id) {
  if (!file_->writable || file_->blocked || space_id.empty() ||
      LastActiveSpace() == space_id) {
    return;
  }
  base::DictValue next = file_->defaults.Clone();
  next.Set(kActiveSpaceKey, space_id);
  file_->Persist(std::move(next));
}

int32_t AccountDefaults::LastSidebarWidth() const {
  const std::optional<double> width =
      file_->defaults.FindDouble(kSidebarWidthKey);
  // Not a number in range (a damaged file) counts as not stored.
  return width && *width >= 0 && *width <= 100000 ? static_cast<int32_t>(*width)
                                                  : 0;
}

void AccountDefaults::SaveSidebarWidth(int32_t width) {
  if (!file_->writable || file_->blocked || width <= 0 ||
      LastSidebarWidth() == width) {
    return;
  }
  base::DictValue next = file_->defaults.Clone();
  next.Set(kSidebarWidthKey, width);
  file_->Persist(std::move(next));
}

session_restore::RestoreRecord AccountDefaults::LoadRestoreRecord() const {
  return DecodeRestoreRecord(file_->defaults.FindList(kRestoreRecordKey));
}

bool AccountDefaults::SaveRestoreRecord(
    const session_restore::RestoreRecord& record) {
  if (!file_->writable || file_->blocked) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  next.Set(kRestoreRecordKey, EncodeRestoreRecord(record));
  return file_->Persist(std::move(next));
}

bool AccountDefaults::RootCollapsed(const std::string& space_id) const {
  return file_->Members(kCollapsedRootsKey).count(space_id) > 0;
}

bool AccountDefaults::SetRootCollapsed(const std::string& space_id,
                                       bool collapsed) {
  return file_->SetMember(kCollapsedRootsKey, space_id, collapsed);
}

std::set<std::string> AccountDefaults::ExpandedFolders() const {
  return file_->Members(kExpandedFoldersKey);
}

bool AccountDefaults::SetFolderExpanded(const std::string& guid,
                                        bool expanded) {
  return file_->SetMember(kExpandedFoldersKey, guid, expanded);
}

std::map<std::string, std::string> AccountDefaults::SplitBookmarkBindings()
    const {
  std::map<std::string, std::string> bindings;
  const base::DictValue* saved = file_->defaults.FindDict(kSplitBindingsKey);
  if (saved) {
    for (const auto [split, guid] : *saved) {
      if (!guid.is_string()) {
        return {};
      }
      bindings[split] = guid.GetString();
    }
  }
  return bindings;
}

bool AccountDefaults::SetSplitBookmarkBindings(
    const std::map<std::string, std::string>& bindings) {
  if (!file_->writable || file_->blocked) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  if (bindings.empty()) {
    // Mac sets nil for an empty map (BrowserState+Bookmark.swift:536-538).
    next.Remove(kSplitBindingsKey);
  } else {
    base::DictValue map;
    for (const auto& [split, guid] : bindings) {
      map.Set(split, guid);
    }
    next.Set(kSplitBindingsKey, std::move(map));
  }
  return file_->Persist(std::move(next));
}

std::string AccountDefaults::DefaultSpace() const {
  const std::string* id = file_->defaults.FindString(kDefaultSpaceKey);
  return id ? *id : std::string();
}

std::string AccountDefaults::SpaceTheme(const std::string& space_id) const {
  // "" when the map is not a map of strings: Mac reads it with
  // `as? [String: String]`.
  const base::DictValue* themes = file_->defaults.FindDict(kThemeIdsKey);
  const std::string* theme = themes ? themes->FindString(space_id) : nullptr;
  return theme ? *theme : std::string();
}

bool AccountDefaults::SetSpaceTheme(const std::string& space_id,
                                    const std::string& theme) {
  // Not `blocked` here: Persist refuses that and says so, as the theme and
  // delete paths did before the move (the other writes return silently).
  if (!file_->writable) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  next.EnsureDict(kThemeIdsKey)->Set(space_id, theme);
  return file_->Persist(std::move(next));
}

bool AccountDefaults::SpaceThemesCarried() const {
  return file_->defaults.FindBool(kThemesCarriedKey).value_or(false);
}

bool AccountDefaults::MarkSpaceThemesCarried() {
  if (!file_->writable || file_->blocked) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  next.Set(kThemesCarriedKey, true);
  return file_->Persist(std::move(next));
}

bool AccountDefaults::ForgetSpace(const std::string& space_id,
                                  const std::string& new_default_space) {
  // As SetSpaceTheme: Persist refuses a blocked file and says so.
  if (!file_->writable) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  if (base::DictValue* themes = next.FindDict(kThemeIdsKey)) {
    themes->Remove(space_id);
  }
  if (!new_default_space.empty()) {
    next.Set(kDefaultSpaceKey, new_default_space);
  }
  // The next launch must not start on a Space that is gone.
  const std::string* active = next.FindString(kActiveSpaceKey);
  if (active && *active == space_id) {
    next.Remove(kActiveSpaceKey);
  }
  if (base::DictValue* deletions = next.FindDict(kSpaceDeletionsKey)) {
    deletions->Remove(space_id);
  }
  return file_->Persist(std::move(next));
}

std::string AccountDefaults::SpaceDeletionOperation(
    const std::string& space_id) const {
  const base::DictValue* deletions =
      file_->defaults.FindDict(kSpaceDeletionsKey);
  const std::string* hex =
      deletions ? deletions->FindString(space_id) : nullptr;
  return hex ? FromHex(*hex) : std::string();
}

bool AccountDefaults::SetSpaceDeletionOperation(const std::string& space_id,
                                                const std::string& operation) {
  if (!file_->writable || space_id.empty()) {
    return false;
  }
  base::DictValue next = file_->defaults.Clone();
  if (operation.empty()) {
    base::DictValue* deletions = next.FindDict(kSpaceDeletionsKey);
    if (!deletions || !deletions->Find(space_id)) {
      return true;  // Nothing kept: nothing to write.
    }
    deletions->Remove(space_id);
  } else {
    next.EnsureDict(kSpaceDeletionsKey)
        ->Set(space_id, base::HexEncodeLower(base::as_byte_span(operation)));
  }
  return file_->Persist(std::move(next));
}

}  // namespace phi_client
