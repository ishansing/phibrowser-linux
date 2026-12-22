// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/core_space_source.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/bookmark_store.h"
#include "client/phi_local_store.h"
#include "client/session_restore/restore_record.h"
#include "client/space_host.h"
#include "client/store/account_defaults.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core_host.h"
#include "client/url_rule_store.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

SpaceInfo BuiltInDefaultSpace() {
  SpaceInfo info;
  info.id = store::kDefaultSpaceId;
  info.name = store::kDefaultSpaceName;
  info.color = store::kDefaultSpaceColorHex;
  info.icon = store::kDefaultSpaceIconName;
  info.profile_id = store::kDefaultProfileId;
  return info;
}

class CoreSpaceSource final : public SpaceSource,
                              public PinStore,
                              public BookmarkStore,
                              public UrlRuleStore {
 public:
  CoreSpaceSource(const std::string& user_data_dir,
                  const std::string& account_id) {
    const store::LocalStore::OpenResult result = port::OpenAccountStore(
        store_, user_data_dir + "/Phi",
        account_id.empty() ? std::string(port::kGuestAccountId) : account_id,
        &account_dir_);
    if (result != store::LocalStore::OpenResult::kOk) {
      failure_ = result == store::LocalStore::OpenResult::kRequiresNewerApp
                     ? StoreOpenFailure::kNewerApp
                     : StoreOpenFailure::kOther;
      // The window still comes up, on the built-in default Space.
      std::fprintf(stderr,
                   "[PhiClient] the local store could not be opened (%s%s); "
                   "using the built-in default Space\n",
                   result == store::LocalStore::OpenResult::kRequiresNewerApp
                       ? "needs a newer Phi"
                       : "failed",
                   store_.last_error().empty()
                       ? ""
                       : (": " + store_.last_error()).c_str());
      store_.Close();
      return;
    }
    if (store_.Spaces().empty()) {
      store_.EnsureDefaultSpace(store::kDefaultProfileId);
    }
    defaults_ = AccountDefaults(account_dir_);
  }

  StoreOpenFailure OpenFailure() const override { return failure_; }

  // PinStore and BookmarkStore.
  bool Usable() const override { return store_.is_open(); }

  PinStore* Pins() override { return this; }
  BookmarkStore* Bookmarks() override { return this; }
  UrlRuleStore* UrlRules() override { return this; }

  // UrlRuleStore.
  std::vector<UrlRule> Rules() override {
    std::vector<UrlRule> result;
    if (!store_.is_open()) {
      return result;
    }
    for (const store::UrlRule& row : store_.UrlRules()) {
      UrlRule rule;
      rule.id = row.id;
      rule.sync_id = row.sync_id.value_or(std::string());
      rule.space_id = row.space_id;
      rule.host = row.host;
      rule.path_prefix = row.path_prefix;
      rule.ask = row.ask;
      rule.sort_order = row.sort_order;
      result.push_back(std::move(rule));
    }
    return result;
  }
  bool ApplyEdits(const std::vector<UrlRuleEdit>& upserts,
                  const std::vector<std::string>& deleted_ids) override {
    if (!store_.is_open()) {
      return false;
    }
    std::vector<store::UrlRuleDraft> drafts;
    for (const UrlRuleEdit& edit : upserts) {
      store::UrlRuleDraft draft;
      draft.id = edit.id;
      draft.content =
          store::UrlRuleDraft::Content{edit.host, edit.path_prefix, edit.ask};
      draft.space_id = edit.space_id;
      draft.sort_order = edit.sort_order;
      drafts.push_back(std::move(draft));
    }
    return store_.ApplyUrlRuleEdits(
               drafts,
               std::set<std::string>(deleted_ids.begin(), deleted_ids.end())) ==
           store::WriteError::kNone;
  }

  // PinStore. Which rows a (profile, space) sees is the store's own scope rule;
  // nothing here picks a scope.
  std::vector<PinRecord> Pins(const std::string& profile_id,
                              const std::string& space_id) override {
    std::vector<PinRecord> result;
    if (!store_.is_open()) {
      return result;
    }
    // The core's cells (PinUnits: the Mac's pinnedItems pairing): a pinned
    // split's two rows come together, its first pane first.
    const auto add = [&result](const store::Tab* row,
                               const store::LocalStore::PinUnit& unit) {
      PinRecord record;
      record.guid = row->guid;
      record.url = row->url;
      record.title = row->title;
      record.icon = row->icon == store::kDefaultFolderIcon ? "" : row->icon;
      if (unit.secondary) {
        record.unit = {unit.primary->guid, unit.secondary->guid};
        record.layout = row->layout.value_or(std::string());
      }
      result.push_back(std::move(record));
    };
    for (const store::LocalStore::PinUnit& unit :
         store_.PinUnits(profile_id, space_id)) {
      add(unit.primary, unit);
      if (unit.secondary) {
        add(unit.secondary, unit);
      }
    }
    return result;
  }
  std::string CreatePin(const std::string& profile_id,
                        const std::string& space_id,
                        const std::string& url,
                        const std::string& title) override {
    if (!store_.is_open()) {
      return std::string();
    }
    store::LocalStore::PinCreate in;
    in.url = url;
    in.title = title;
    in.profile_id = profile_id;
    in.space_id = space_id;
    return store_.CreatePin(in);
  }
  // This store holds a pinned split of two panes only (PinUnit has two
  // rows): a wider one is refused. The pair is two rows and a link, the
  // first row at `index` and the second after it (CreatePin's index is a
  // row index); a step that fails takes back what was written.
  size_t MaxPinUnitPanes() const override { return 2; }
  std::vector<std::string> CreatePinUnit(const std::string& profile_id,
                                         const std::string& space_id,
                                         const std::vector<PinPane>& panes,
                                         const std::string& layout,
                                         std::optional<size_t> index) override {
    if (!store_.is_open() || panes.size() != MaxPinUnitPanes()) {
      return {};
    }
    std::vector<std::string> guids;
    for (size_t i = 0; i < panes.size(); ++i) {
      store::LocalStore::PinCreate in;
      in.url = panes[i].url;
      in.title = panes[i].title;
      in.profile_id = profile_id;
      in.space_id = space_id;
      if (index) {
        in.index = static_cast<int>(*index + i);
      }
      const std::string guid = store_.CreatePin(in);
      if (!guid.empty()) {
        guids.push_back(guid);
      }
    }
    if (guids.size() == 2 &&
        store_.SetPinSplitPair(guids[0], guids[1], layout)) {
      return guids;
    }
    for (const std::string& guid : guids) {
      store_.RemovePin(guid, profile_id, space_id);
    }
    return {};
  }
  bool RemovePinUnit(const std::string& guid,
                     const std::string& profile_id,
                     const std::string& space_id) override {
    std::vector<std::string> members = {guid};
    for (const PinRecord& record : Pins(profile_id, space_id)) {
      if (record.guid == guid && !record.unit.empty()) {
        members = record.unit;
      }
    }
    bool removed = true;
    for (const std::string& member : members) {
      removed = RemovePin(member, profile_id, space_id) && removed;
    }
    return removed;
  }
  // The store counts cells (a row or a pair), without the moving one.
  bool MovePinUnit(const std::string& guid,
                   const std::string& before,
                   const std::string& profile_id,
                   const std::string& space_id) override {
    if (!store_.is_open()) {
      return false;
    }
    const auto holds = [](const store::LocalStore::PinUnit& unit,
                          const std::string& one) {
      return unit.primary->guid == one ||
             (unit.secondary && unit.secondary->guid == one);
    };
    int index = 0;
    bool known = false;
    bool placed = false;
    for (const store::LocalStore::PinUnit& unit :
         store_.PinUnits(profile_id, space_id)) {
      if (holds(unit, guid)) {
        known = !holds(unit, before);
        continue;
      }
      placed = placed || holds(unit, before);
      index += placed ? 0 : 1;
    }
    return known && (placed || before.empty()) &&
           store_.MovePinUnit(guid, index);
  }
  bool RemovePin(const std::string& guid,
                 const std::string& profile_id,
                 const std::string& space_id) override {
    return store_.is_open() && store_.RemovePin(guid, profile_id, space_id);
  }
  // This store's unit is a pair: both rows take the layout.
  bool SetPinUnitLayout(const std::string& guid,
                        const std::string& layout) override {
    const std::optional<ActivePinRecord> found = ActivePin(guid);
    if (!found || found->record.unit.size() != 2) {
      return false;
    }
    const std::vector<std::string>& unit = found->record.unit;
    return store_.SetPinSplitLayout(unit[0], unit[1], layout);
  }
  // The row's own owner: it is of the current scope exactly when it is one
  // of that owner's records now (a row of another level, or a backup a
  // change of scope left, is not; the core's BelongsTo is its own).
  std::optional<ActivePinRecord> ActivePin(const std::string& guid) override {
    const store::Tab* row = store_.is_open() ? store_.FindTab(guid) : nullptr;
    if (!row || row->type != store::RowType::kPinnedTab) {
      return std::nullopt;
    }
    ActivePinRecord found;
    found.profile_id = row->profile_id.value_or(std::string());
    found.space_id = row->space_id.value_or(std::string());
    for (PinRecord& record : Pins(found.profile_id, found.space_id)) {
      if (record.guid == guid) {
        found.record = std::move(record);
        return found;
      }
    }
    return std::nullopt;
  }
  bool UpdatePinUrl(const std::string& guid, const std::string& url) override {
    return store_.is_open() && store_.UpdatePin(guid, url, std::nullopt);
  }
  bool UpdatePin(const std::string& guid,
                 const std::string& url,
                 const std::string& title) override {
    return store_.is_open() && store_.UpdatePin(guid, url, title);
  }
  bool UpdatePinIcon(const std::string& guid,
                     const std::string& icon) override {
    return store_.is_open() && store_.UpdatePinIcon(guid, icon);
  }
  bool Favicon(const std::string& guid, FaviconBitmap* out) override {
    const store::Tab* row = store_.is_open() ? store_.FindTab(guid) : nullptr;
    // A bookmark's icon is read the same way.
    if (!row || (row->type != store::RowType::kPinnedTab &&
                 row->type != store::RowType::kBookmark)) {
      return false;
    }
    // A stored favicon comes from disk: one that is not exactly
    // width * height * 4 bytes is dropped (Windows phi_sidebar_view.cc:2110).
    FaviconBitmap bitmap;
    bitmap.width = row->favicon_width;
    bitmap.height = row->favicon_height;
    bitmap.bgra.assign(row->favicon.begin(), row->favicon.end());
    if (!bitmap.Valid()) {
      return false;
    }
    *out = std::move(bitmap);
    return true;
  }
  bool SetFavicon(const std::string& guid,
                  const FaviconBitmap& bitmap) override {
    return store_.is_open() && bitmap.Valid() &&
           store_.SetFavicon(
               guid, /*pane_b=*/false,
               std::string(bitmap.bgra.begin(), bitmap.bgra.end()),
               bitmap.width, bitmap.height);
  }
  bool SetLastSeen(const std::string& guid) override {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    return store_.is_open() && store_.SetLastSeen(guid, now);
  }
  // The two enums have the same values (Mac's hierarchy levels,
  // LocalStore+PinnedTabScope.swift:16-22).
  PinnedTabScope Scope() const override {
    return static_cast<PinnedTabScope>(store_.pin_scope());
  }
  PinScopeChange ChangeScope(PinnedTabScope scope,
                             const std::string& preferred_profile_id,
                             const std::string& preferred_space_id) override {
    if (!store_.is_open()) {
      return PinScopeChange::kUnavailable;
    }
    // The core's false is also "already that scope": that is asked first.
    if (Scope() == scope) {
      return PinScopeChange::kUnchanged;
    }
    return store_.ChangePinScope(static_cast<store::PinScope>(scope),
                                 preferred_profile_id, preferred_space_id)
               ? PinScopeChange::kChanged
               : PinScopeChange::kFailed;
  }
  bool SaveProfileNames(
      const std::map<std::string, std::string>& names) override {
    return store_.is_open() && store_.UpsertProfileDisplayNames(names);
  }
  bool ForgetProfile(const std::string& profile_id) override {
    return store_.DeleteProfileRowCascade(profile_id);
  }
  // The fields of the core's merge signature (phi_local_store.cc
  // VariantSignature, LineageOf: a row without a lineage is its own).
  std::vector<PinVariant> Variants(const std::string& profile_id,
                                   const std::string& space_id) override {
    std::vector<PinVariant> result;
    if (!store_.is_open()) {
      return result;
    }
    for (const store::Tab* row : store_.ActivePins(profile_id, space_id)) {
      PinVariant variant;
      variant.guid = row->guid;
      variant.lineage = row->pin_lineage_id.value_or(row->guid);
      variant.url = row->url;
      variant.title = row->title;
      variant.layout = row->layout.value_or(std::string());
      const store::Tab* partner = row->split_partner_guid
                                      ? store_.FindTab(*row->split_partner_guid)
                                      : nullptr;
      if (partner) {
        variant.partner_lineage =
            partner->pin_lineage_id.value_or(partner->guid);
        variant.partner_url = partner->url;
        variant.partner_title = partner->title;
      }
      result.push_back(std::move(variant));
    }
    return result;
  }
  std::string ResolvePin(const std::string& guid,
                         const std::string& profile_id,
                         const std::string& space_id) override {
    const store::Tab* row =
        store_.is_open() ? store_.ResolveActivePin(guid, profile_id, space_id)
                         : nullptr;
    return row ? row->guid : std::string();
  }
  // The old store keeps no map of a change: its records are paired by
  // Variants (pinned_rebind.h PairAfterScopeChange).
  std::optional<std::map<std::string, std::string>> ScopeIdChanges(
      const std::string& /*profile_id*/,
      const std::string& /*space_id*/) override {
    return std::nullopt;
  }

  // BookmarkStore. The tree of a Space is read from the store's hidden root
  // down; parents come before their children.
  std::vector<BookmarkNode> Nodes(const std::string& profile_id,
                                  const std::string& space_id) override {
    std::vector<BookmarkNode> nodes;
    if (!store_.is_open()) {
      return nodes;
    }
    const std::string root = store_.ExistingBookmarkRoot(profile_id, space_id);
    if (!root.empty()) {
      AppendChildren(root, std::string(), 0, &nodes);
    }
    return nodes;
  }
  std::string CreateBookmark(const std::string& profile_id,
                             const std::string& space_id,
                             const std::string& parent,
                             const std::string& url,
                             const std::string& title,
                             const FaviconBitmap* favicon) override {
    if (!store_.is_open()) {
      return std::string();
    }
    store::LocalStore::BookmarkCreate in;
    in.profile_id = profile_id;
    in.space_id = space_id;
    if (!parent.empty()) {
      in.parent_guid = parent;
    }
    in.url = url;
    in.title = title;
    if (favicon && favicon->Valid()) {
      in.favicon.assign(favicon->bgra.begin(), favicon->bgra.end());
      in.favicon_width = favicon->width;
      in.favicon_height = favicon->height;
    }
    return store_.CreateBookmark(in);
  }
  std::string CreateSplitBookmark(const std::string& profile_id,
                                  const std::string& space_id,
                                  const BookmarkNode& node,
                                  const FaviconBitmap* favicon) override {
    if (!store_.is_open() || node.panes.empty()) {
      return std::string();
    }
    store::LocalStore::BookmarkCreate in;
    in.profile_id = profile_id;
    in.space_id = space_id;
    if (!node.parent.empty()) {
      in.parent_guid = node.parent;
    }
    in.url = node.url;
    in.title = node.title;
    // One row (Mac BrowserState+Bookmark.swift:163-178): the second pane in
    // its own columns, the others as splitExtraPanes' JSON {url, title?}.
    in.secondary_url = node.panes[0].url;
    if (!node.panes[0].title.empty()) {
      in.secondary_title = node.panes[0].title;
    }
    if (node.panes.size() > 1) {
      base::ListValue extra;
      for (size_t i = 1; i < node.panes.size(); ++i) {
        base::DictValue pane;
        pane.Set("url", node.panes[i].url);
        if (!node.panes[i].title.empty()) {
          pane.Set("title", node.panes[i].title);
        }
        extra.Append(std::move(pane));
      }
      std::string json;
      if (!base::JSONWriter::Write(extra, &json)) {
        return std::string();
      }
      in.split_extra_panes = json;
    }
    in.layout = node.layout;
    if (favicon && favicon->Valid()) {
      in.favicon.assign(favicon->bgra.begin(), favicon->bgra.end());
      in.favicon_width = favicon->width;
      in.favicon_height = favicon->height;
    }
    return store_.CreateBookmark(in);
  }
  std::string CreateFolder(const std::string& profile_id,
                           const std::string& space_id,
                           const std::string& parent,
                           const std::string& title) override {
    if (!store_.is_open()) {
      return std::string();
    }
    return store_.CreateFolder(
        profile_id, space_id,
        parent.empty() ? std::nullopt : std::optional<std::string>(parent),
        std::nullopt, title);
  }
  bool Rename(const std::string& guid, const std::string& title) override {
    if (!store_.is_open() || title.empty()) {
      return false;
    }
    store::LocalStore::BookmarkUpdate update;
    update.title = title;
    return store_.UpdateBookmark(guid, update);
  }
  bool UpdateUrl(const std::string& guid, const std::string& url) override {
    if (!store_.is_open()) {
      return false;
    }
    store::LocalStore::BookmarkUpdate update;
    update.url = url;
    return store_.UpdateBookmark(guid, update);
  }
  bool Update(const std::string& guid,
              const std::string& title,
              const std::string& url) override {
    if (!store_.is_open()) {
      return false;
    }
    store::LocalStore::BookmarkUpdate update;
    if (!title.empty()) {
      update.title = title;
    }
    update.url = url;
    return store_.UpdateBookmark(guid, update);
  }
  bool SetSplitLayout(const std::string& guid,
                      const std::string& layout) override {
    return store_.is_open() && store_.SetBookmarkSplitLayout(guid, layout);
  }
  bool Move(const std::string& profile_id,
            const std::string& guid,
            const std::string& parent) override {
    // An unknown parent or none is the row's own Space's root, and an index
    // past the end is the end (Mac moveBookmark with Int.max).
    return store_.is_open() &&
           store_.MoveBookmark(guid, profile_id,
                               parent.empty()
                                   ? std::nullopt
                                   : std::optional<std::string>(parent),
                               std::numeric_limits<int>::max());
  }
  bool Delete(const std::string& guid) override {
    return store_.is_open() && store_.DeleteBookmark(guid);
  }
  bool RootCollapsed(const std::string& space_id) override {
    return defaults_.RootCollapsed(space_id);
  }
  bool SetRootCollapsed(const std::string& space_id, bool collapsed) override {
    return defaults_.SetRootCollapsed(space_id, collapsed);
  }
  std::set<std::string> ExpandedFolders() override {
    return defaults_.ExpandedFolders();
  }
  bool SetFolderExpanded(const std::string& guid, bool expanded) override {
    return defaults_.SetFolderExpanded(guid, expanded);
  }
  std::map<std::string, std::string> SplitBookmarkBindings() override {
    return defaults_.SplitBookmarkBindings();
  }
  bool SetSplitBookmarkBindings(
      const std::map<std::string, std::string>& bindings) override {
    return defaults_.SetSplitBookmarkBindings(bindings);
  }

  std::vector<SpaceInfo> LoadSpaces() override {
    std::vector<SpaceInfo> result;
    if (store_.is_open()) {
      for (const store::Space& space : store_.Spaces()) {
        SpaceInfo info;
        info.id = space.space_id;
        info.name = space.name;
        info.color = space.color_hex;
        info.icon = space.icon_name;
        info.theme = defaults_.SpaceTheme(space.space_id);
        info.profile_id = space.profile_id;
        result.push_back(std::move(info));
      }
    }
    if (result.empty()) {
      result.push_back(BuiltInDefaultSpace());
    }
    return result;
  }

  std::string LastActiveSpace() override { return defaults_.LastActiveSpace(); }

  std::string CreateSpace(const SpaceInfo& space,
                          const std::string& after_space_id) override {
    if (!store_.is_open() || space.profile_id.empty()) {
      return std::string();
    }
    const std::string id = store::NewUppercaseUuid();
    if (!store_.CreateSpace(id, space.profile_id, space.name, space.color,
                            space.icon)) {
      return std::string();
    }
    // The store appends; Mac puts it after the Space it was made from
    // (createSpaceBody afterSpaceId, LocalStore+Space.swift:121-133), as
    // Windows does with ReorderSpace (phi_coordinator.cc:6176-6196).
    std::vector<std::string> order;
    for (const store::Space& existing : store_.Spaces()) {
      if (existing.space_id != id) {
        order.push_back(existing.space_id);
      }
    }
    auto anchor = std::find(order.begin(), order.end(), after_space_id);
    order.insert(anchor == order.end() ? order.end() : anchor + 1, id);
    if (!store_.ReorderSpaces(order)) {
      std::fprintf(stderr,
                   "[PhiClient] the new Space could not be put after its "
                   "source; it is at the end\n");
    }
    if (!space.theme.empty()) {
      // The session shows what the disk has: a theme that could not be
      // written is not shown. Windows keeps it in memory and logs
      // (phi_account_storage.cc:237-243); Mac applies nothing when its
      // persist of a theme map fails (SpaceManager.swift:7276, `guard ...
      // else { return }`), which this follows.
      if (!defaults_.SetSpaceTheme(id, space.theme)) {
        std::fprintf(stderr,
                     "[PhiClient] the theme of the new Space is not kept\n");
      }
    }
    return id;
  }

  bool UpdateSpace(const std::string& space_id,
                   const std::optional<std::string>& name,
                   const std::optional<std::string>& icon) override {
    return store_.is_open() &&
           store_.UpdateSpace(space_id, name, std::nullopt, icon);
  }

  bool ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id) override {
    return store_.is_open() && store_.ChangeSpaceProfile(space_id, profile_id);
  }

  bool SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    // As for a new Space: the session shows what the disk has.
    if (!store_.is_open() || store_.FindSpace(space_id) == nullptr) {
      return false;
    }
    return defaults_.SetSpaceTheme(space_id, theme);
  }

  bool DeleteSpace(const std::string& space_id,
                   const std::string& new_default_space) override {
    if (!store_.is_open() ||
        !store_.DeleteSpaceCascade(space_id, /*user_intent=*/true)) {
      return false;
    }
    // The rows are gone. Mac then clears the Space's theme record and, when
    // it held the default role, hands the role on (SpaceManager.swift:6578-
    // 6590). A defaults write that fails leaves the Space deleted and the old
    // pointers, which the readers already ignore when they name no Space.
    // The next launch must not start on a Space that is gone (ForgetSpace).
    if (!defaults_.ForgetSpace(space_id, new_default_space)) {
      std::fprintf(stderr,
                   "[PhiClient] the deleted Space's defaults were not "
                   "updated\n");
    }
    return true;
  }

  std::string DefaultSpace() override { return defaults_.DefaultSpace(); }

  int32_t LastSidebarWidth() override { return defaults_.LastSidebarWidth(); }

  void SaveSidebarWidth(int32_t width) override {
    defaults_.SaveSidebarWidth(width);
  }

  session_restore::RestoreRecord LoadRestoreRecord() override {
    return defaults_.LoadRestoreRecord();
  }

  bool SaveRestoreRecord(
      const session_restore::RestoreRecord& record) override {
    return defaults_.SaveRestoreRecord(record);
  }

  void SaveLastActiveSpace(const std::string& space_id) override {
    defaults_.SaveLastActiveSpace(space_id);
  }

 private:
  // The panes after the first of a split bookmark's row. The extra panes'
  // JSON is read as the core reads it (phi_tab_store.cc DecodeExtraPanes):
  // an entry without a url, or text that is no list, is no extra pane, and
  // a split holds four panes.
  static std::vector<SplitPane> SplitPanesOf(const store::Tab& row) {
    std::vector<SplitPane> panes = {
        {*row.secondary_url, row.secondary_title.value_or(std::string())}};
    if (!row.split_extra_panes || row.split_extra_panes->empty()) {
      return panes;
    }
    const std::optional<base::Value> parsed =
        base::JSONReader::Read(*row.split_extra_panes, base::JSON_PARSE_RFC);
    if (!parsed || !parsed->is_list()) {
      return panes;
    }
    std::vector<SplitPane> extra;
    for (const base::Value& entry : parsed->GetList()) {
      const base::DictValue* dict = entry.GetIfDict();
      const std::string* url = dict ? dict->FindString("url") : nullptr;
      if (!url || url->empty()) {
        return panes;
      }
      const std::string* title = dict->FindString("title");
      extra.push_back({*url, title ? *title : std::string()});
      if (extra.size() == 2) {
        break;
      }
    }
    panes.insert(panes.end(), extra.begin(), extra.end());
    return panes;
  }

  void AppendChildren(const std::string& parent,
                      const std::string& parent_for_node,
                      int depth,
                      std::vector<BookmarkNode>* nodes) {
    // A tree is never this deep; the bound keeps a damaged store (a cycle)
    // from recursing for ever.
    constexpr int kMaxDepth = 200;
    if (depth > kMaxDepth) {
      return;
    }
    for (const store::Tab* row : store_.Children(parent)) {
      BookmarkNode node;
      node.guid = row->guid;
      node.parent = parent_for_node;
      node.title = row->title;
      node.folder = row->type == store::RowType::kBookmarkFolder;
      node.url = node.folder ? std::string() : row->url;
      if (!node.folder && row->secondary_url && !row->secondary_url->empty()) {
        node.panes = SplitPanesOf(*row);
        node.layout = row->layout.value_or(std::string());
      }
      const bool folder = node.folder;
      const std::string guid = node.guid;
      nodes->push_back(std::move(node));
      if (folder) {
        AppendChildren(guid, guid, depth + 1, nodes);
      }
    }
  }

  // The account's defaults file; empty and refusing writes while the store
  // is not open.
  AccountDefaults defaults_;
  StoreOpenFailure failure_ = StoreOpenFailure::kNone;
  store::LocalStore store_;
  std::string account_dir_;
};

}  // namespace

static_assert(static_cast<int>(PinnedTabScope::kSpace) ==
                  static_cast<int>(store::PinScope::kSpace) &&
              static_cast<int>(PinnedTabScope::kProfile) ==
                  static_cast<int>(store::PinScope::kProfile) &&
              static_cast<int>(PinnedTabScope::kApp) ==
                  static_cast<int>(store::PinScope::kApp));

std::unique_ptr<SpaceSource> OpenCoreSpaceSource(
    const std::string& user_data_dir,
    const std::string& account_id,
    const DataCoreHost* data_core) {
  if (data_core && PhiDataCoreEnabled(std::getenv(kPhiDataCoreSwitch))) {
    // The old store is not opened. The account directory is made as for it (its
    // localDB/ holds the tab archive).
    const std::string id =
        account_id.empty() ? std::string(port::kGuestAccountId) : account_id;
    DataCoreAccount account;
    account.storage_id = id;
    account.guest = id == port::kGuestAccountId;
    account.root_title = store::kBookmarkRootTitle;
    std::error_code error;
    const std::filesystem::path root =
        std::filesystem::absolute(user_data_dir + "/Phi", error);
    if (!error) {
      account.account_dir = port::EnsureAccountDir(root.string(), id);
    }
    if (account.account_dir.empty()) {
      std::fprintf(stderr,
                   "[PhiClient] the local store could not be opened (data "
                   "core: no account directory); using the built-in default "
                   "Space\n");
      // Mac's `refused` (AccountDataCore.swift:574-584).
      return DataCorePlaceholderSource(BuiltInDefaultSpace(),
                                       StoreOpenFailure::kAccountDataRefused);
    }
    if (data_core->open_for_testing) {
      return data_core->open_for_testing(account, *data_core);
    }
    return OpenDataCoreSpaceSource(account, *data_core, BuiltInDefaultSpace());
  }
  return std::make_unique<CoreSpaceSource>(user_data_dir, account_id);
}

bool PhiDataCoreEnabled(const char* value) {
  return value == nullptr || std::string_view(value) != "0";
}

}  // namespace phi_client
