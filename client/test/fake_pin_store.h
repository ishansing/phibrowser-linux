// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_PIN_STORE_H_
#define CLIENT_TEST_FAKE_PIN_STORE_H_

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
  bool SetSplitPair(const std::string& first,
                    const std::string& second,
                    const std::string& layout) override {
    calls.push_back("pair " + first + " " + second + " " + layout);
    if (!succeed || !pair_succeeds) {
      return false;
    }
    for (PinRecord& r : records) {
      if (r.guid == first || r.guid == second) {
        r.partner = r.guid == first ? second : first;
        r.layout = layout;
      }
    }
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
        // As the core: the partner's link goes with it.
        for (PinRecord& r : records) {
          if (r.partner == guid) {
            r.partner.clear();
            r.layout.clear();
          }
        }
        return true;
      }
    }
    return false;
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
  std::map<std::string, FaviconBitmap> favicons;
  bool succeed = true;
  // SetSplitPair alone refuses (a pair write that fails is taken back).
  bool pair_succeeds = true;
  bool usable = true;
  PinnedTabScope scope = PinnedTabScope::kProfile;
  PinScopeChange change_result = PinScopeChange::kChanged;
  std::function<void()> on_change;
  int counter = 0;
  int favicon_reads = 0;
  std::vector<std::string> calls;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_PIN_STORE_H_
