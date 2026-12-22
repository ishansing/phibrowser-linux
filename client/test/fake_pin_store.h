// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_PIN_STORE_H_
#define CLIENT_TEST_FAKE_PIN_STORE_H_

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/pin_store.h"

namespace phi_client {

// A PinStore in memory, one list for every (profile, space) and failing on
// demand. Records every call as text.
class FakePinStore : public PinStore {
 public:
  bool Usable() const override { return usable; }
  std::vector<PinRecord> Pins(const std::string& profile,
                              const std::string& space) override {
    const auto it = by_owner.find(profile + "|" + space);
    return it == by_owner.end() ? records : it->second;
  }
  std::string CreatePin(const std::string& profile,
                        const std::string& space,
                        const std::string& url,
                        const std::string& title) override {
    calls.push_back("create " + profile + " " + space + " " + url);
    if (!succeed) {
      return "";
    }
    PinRecord r;
    r.guid = "G" + std::to_string(++counter);
    r.url = url;
    r.title = title;
    records.push_back(r);
    return r.guid;
  }
  // One call for the whole unit ("unit <layout> <url>...", then " at <index>"
  // when one is given); refused with `succeed` or `unit_succeeds` false,
  // writing nothing then. The records go in at `index` of `records`.
  std::vector<std::string> CreatePinUnit(const std::string& profile,
                                         const std::string& space,
                                         const std::vector<PinPane>& panes,
                                         const std::string& layout,
                                         std::optional<size_t> index) override {
    std::string line = "unit " + profile + " " + space + " " + layout;
    for (const PinPane& pane : panes) {
      line += " " + pane.url;
    }
    if (index) {
      line += " at " + std::to_string(*index);
    }
    calls.push_back(line);
    if (!succeed || !unit_succeeds || panes.size() < 2 || panes.size() > 4) {
      return {};
    }
    std::vector<std::string> guids;
    for (size_t i = 0; i < panes.size(); ++i) {
      guids.push_back("G" + std::to_string(++counter));
    }
    size_t at = index ? std::min(*index, records.size()) : records.size();
    for (size_t i = 0; i < panes.size(); ++i) {
      PinRecord r;
      r.guid = guids[i];
      r.url = panes[i].url;
      r.title = panes[i].title;
      r.unit = guids;
      r.layout = layout;
      records.insert(records.begin() + static_cast<std::ptrdiff_t>(at++), r);
    }
    return guids;
  }
  size_t MaxPinUnitPanes() const override { return max_unit_panes; }
  // As the core's DeletePin of a whole unit.
  bool RemovePinUnit(const std::string& guid,
                     const std::string&,
                     const std::string&) override {
    calls.push_back("remove unit " + guid);
    if (!succeed || remove_refused.count(guid) != 0) {
      return false;
    }
    std::vector<std::string> gone = {guid};
    for (const PinRecord& r : records) {
      if (r.guid == guid && !r.unit.empty()) {
        gone = r.unit;
      }
    }
    const size_t before = records.size();
    std::erase_if(records, [&gone](const PinRecord& r) {
      return std::find(gone.begin(), gone.end(), r.guid) != gone.end();
    });
    return records.size() != before;
  }
  // As the stores: the records of `guid`'s unit go before the first record
  // of `before`'s unit, "" for the end.
  bool MovePinUnit(const std::string& guid,
                   const std::string& before,
                   const std::string& profile_id,
                   const std::string& space_id) override {
    calls.push_back("move unit " + guid + " before " + before);
    moved_in = {profile_id, space_id};
    const auto unit_of = [this](const std::string& of) {
      for (const PinRecord& r : records) {
        if (r.guid == of) {
          return r.unit.empty() ? std::vector<std::string>{of} : r.unit;
        }
      }
      return std::vector<std::string>();
    };
    const auto has = [](const std::vector<std::string>& unit,
                        const std::string& one) {
      return std::find(unit.begin(), unit.end(), one) != unit.end();
    };
    const std::vector<std::string> moving = unit_of(guid);
    const std::vector<std::string> anchor = unit_of(before);
    if (!succeed || moving.empty() || has(moving, before) ||
        (!before.empty() && anchor.empty())) {
      return false;
    }
    std::vector<PinRecord> moved;
    std::vector<PinRecord> rest;
    for (const PinRecord& r : records) {
      (has(moving, r.guid) ? moved : rest).push_back(r);
    }
    const auto at =
        std::find_if(rest.begin(), rest.end(),
                     [&](const PinRecord& r) { return has(anchor, r.guid); });
    rest.insert(at, moved.begin(), moved.end());
    records = std::move(rest);
    return true;
  }
  bool RemovePin(const std::string& guid,
                 const std::string&,
                 const std::string&) override {
    calls.push_back("remove " + guid);
    if (!succeed) {
      return false;
    }
    for (auto it = records.begin(); it != records.end(); ++it) {
      if (it->guid == guid) {
        records.erase(it);
        // As the core (only_this_pane): the rest of its unit stays, a
        // pane alone with no link or layout.
        for (PinRecord& r : records) {
          std::erase(r.unit, guid);
          if (r.unit.size() < 2) {
            r.unit.clear();
            r.layout.clear();
          }
        }
        return true;
      }
    }
    return false;
  }
  // As the core's SetPinSplit of the unit as it stands: every member takes
  // `layout`. Refused with `succeed` or `layout_succeeds` false, and for a
  // record in no unit.
  bool SetPinUnitLayout(const std::string& guid,
                        const std::string& layout) override {
    calls.push_back("layout " + guid + " " + layout);
    if (!succeed || !layout_succeeds) {
      return false;
    }
    std::vector<std::string> unit;
    for (const PinRecord& r : records) {
      if (r.guid == guid) {
        unit = r.unit;
      }
    }
    if (unit.size() < 2) {
      return false;
    }
    for (PinRecord& r : records) {
      if (std::find(unit.begin(), unit.end(), r.guid) != unit.end()) {
        r.layout = layout;
      }
    }
    return true;
  }
  bool UpdatePinUrl(const std::string& guid, const std::string& url) override {
    calls.push_back("url " + guid + " " + url);
    for (PinRecord& r : records) {
      if (r.guid == guid && succeed) {
        r.url = url;
        return true;
      }
    }
    return false;
  }
  bool UpdatePin(const std::string& guid,
                 const std::string& url,
                 const std::string& title) override {
    calls.push_back("pin " + guid + " " + url + " " + title);
    for (PinRecord& r : records) {
      if (r.guid == guid && succeed) {
        r.url = url;
        r.title = title;
        return true;
      }
    }
    return false;
  }
  bool UpdatePinIcon(const std::string& guid,
                     const std::string& icon) override {
    calls.push_back("icon " + guid + " " + icon);
    for (PinRecord& r : records) {
      if (r.guid == guid && succeed) {
        r.icon = icon == "default" ? "" : icon;
        return true;
      }
    }
    return false;
  }
  bool Favicon(const std::string& guid, FaviconBitmap* out) override {
    ++favicon_reads;
    const auto it = favicons.find(guid);
    if (it == favicons.end()) {
      return false;
    }
    *out = it->second;
    return true;
  }
  bool SetFavicon(const std::string& guid,
                  const FaviconBitmap& bitmap) override {
    calls.push_back("favicon " + guid);
    if (!succeed) {
      return false;
    }
    favicons[guid] = bitmap;
    if (on_favicon_written) {
      on_favicon_written();
    }
    return true;
  }
  bool SetLastSeen(const std::string& guid) override {
    calls.push_back("seen " + guid);
    return succeed;
  }
  PinnedTabScope Scope() const override { return scope; }
  // Answers `change_result`; a kChanged answer takes the new scope.
  PinScopeChange ChangeScope(PinnedTabScope to,
                             const std::string& profile,
                             const std::string& space) override {
    calls.push_back("scope " + std::to_string(static_cast<int>(to)) + " " +
                    profile + " " + space);
    if (change_result == PinScopeChange::kChanged) {
      scope = to;
      if (on_change) {
        on_change();  // The migration: the test swaps the records.
      }
    }
    return change_result;
  }
  bool SaveProfileNames(
      const std::map<std::string, std::string>& names) override {
    std::string line = "names";
    for (const auto& [id, name] : names) {
      line.append(" ").append(id).append("=").append(name);
    }
    calls.push_back(line);
    return succeed;
  }
  bool ForgetProfile(const std::string& profile_id) override {
    calls.push_back("forget " + profile_id);
    return succeed;
  }
  // The records of the owner (`by_owner` under "profile|space", else
  // `records`), each of the lineage `lineage` names (else its guid).
  std::vector<PinVariant> Variants(const std::string& profile,
                                   const std::string& space) override {
    std::vector<PinVariant> out;
    for (const PinRecord& r : Pins(profile, space)) {
      PinVariant v;
      v.guid = r.guid;
      const auto it = lineage.find(r.guid);
      v.lineage = it == lineage.end() ? r.guid : it->second;
      v.url = r.url;
      v.title = r.title;
      out.push_back(v);
    }
    return out;
  }
  // `resolves[guid]` for an old guid; a record of the owner resolves to
  // itself.
  std::string ResolvePin(const std::string& guid,
                         const std::string& profile,
                         const std::string& space) override {
    for (const PinRecord& r : Pins(profile, space)) {
      if (r.guid == guid) {
        return guid;
      }
    }
    const auto it = resolves.find(guid);
    return it == resolves.end() ? std::string() : it->second;
  }
  // `id_changes["profile|space"]` (an owner not in it: no id changed); none
  // while `keeps_id_changes` is false, as the old store.
  std::optional<std::map<std::string, std::string>> ScopeIdChanges(
      const std::string& profile,
      const std::string& space) override {
    if (!keeps_id_changes) {
      return std::nullopt;
    }
    const auto it = id_changes.find(profile + "|" + space);
    return it == id_changes.end() ? std::map<std::string, std::string>()
                                  : it->second;
  }

  // A record of `records` (or of an owner's list) unless its guid is in
  // `out_of_scope`, with the owner `active_owners` names (else "Default",
  // "default-space").
  std::optional<ActivePinRecord> ActivePin(const std::string& guid) override {
    calls.push_back("active " + guid);
    if (!usable || out_of_scope.count(guid) != 0) {
      return std::nullopt;
    }
    const auto owner = active_owners.find(guid);
    ActivePinRecord found;
    found.profile_id =
        owner == active_owners.end() ? "Default" : owner->second.first;
    found.space_id =
        owner == active_owners.end() ? "default-space" : owner->second.second;
    for (const PinRecord& r : Pins(found.profile_id, found.space_id)) {
      if (r.guid == guid) {
        found.record = r;
        return found;
      }
    }
    return std::nullopt;
  }

  std::vector<PinRecord> records;
  std::set<std::string> out_of_scope;
  std::map<std::string, std::pair<std::string, std::string>> active_owners;
  // Records of one owner ("profile|space"), where it has its own.
  std::map<std::string, std::vector<PinRecord>> by_owner;
  std::map<std::string, std::string> lineage;   // guid -> lineage.
  std::map<std::string, std::string> resolves;  // old guid -> guid.
  // What ScopeIdChanges answers (old guid -> new guid by "profile|space"),
  // when `keeps_id_changes`.
  bool keeps_id_changes = false;
  std::map<std::string, std::map<std::string, std::string>> id_changes;
  std::map<std::string, FaviconBitmap> favicons;
  bool succeed = true;
  // CreatePinUnit alone refuses.
  bool unit_succeeds = true;
  // SetPinUnitLayout alone refuses.
  bool layout_succeeds = true;
  // RemovePinUnit of these guids refuses.
  std::set<std::string> remove_refused;
  // What MaxPinUnitPanes answers.
  size_t max_unit_panes = 4;
  bool usable = true;
  PinnedTabScope scope = PinnedTabScope::kProfile;
  PinScopeChange change_result = PinScopeChange::kChanged;
  std::function<void()> on_change;
  // Called inside SetFavicon, as the store's change notice may be.
  std::function<void()> on_favicon_written;
  int counter = 0;
  int favicon_reads = 0;
  std::vector<std::string> calls;
  // The profile and the Space of the last MovePinUnit.
  std::pair<std::string, std::string> moved_in;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_PIN_STORE_H_
