// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/profile_list.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace phi_client {

namespace {

bool IsDigit(char c) {
  return c >= '0' && c <= '9';
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// Compares two ids as people read them: a run of digits by its number, so
// "Profile 2" comes before "Profile 10" (chromium ids carry no leading
// zeros: a longer run is the bigger number, equal lengths compare as text).
bool NaturalLess(const std::string& a, const std::string& b) {
  size_t i = 0;
  size_t j = 0;
  while (i < a.size() && j < b.size()) {
    if (!IsDigit(a[i]) || !IsDigit(b[j])) {
      if (a[i] != b[j]) {
        return a[i] < b[j];
      }
      ++i;
      ++j;
      continue;
    }
    size_t end_a = i;
    size_t end_b = j;
    while (end_a < a.size() && IsDigit(a[end_a])) {
      ++end_a;
    }
    while (end_b < b.size() && IsDigit(b[end_b])) {
      ++end_b;
    }
    if (end_a - i != end_b - j) {
      return end_a - i < end_b - j;
    }
    const int order = a.compare(i, end_a - i, b, j, end_b - j);
    if (order != 0) {
      return order < 0;
    }
    i = end_a;
    j = end_b;
  }
  return a.size() - i < b.size() - j;
}

}  // namespace

bool ProfileList::Update(const char* json) {
  std::vector<ProfileInfo> next;
  std::optional<base::Value> value;
  if (json) {
    value = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  }
  if (value && value->is_list()) {
    for (const base::Value& entry : value->GetList()) {
      if (!entry.is_dict()) {
        continue;
      }
      const std::string* id = entry.GetDict().FindString("id");
      const std::string* name = entry.GetDict().FindString("name");
      if (!id || !name || id->empty() || name->empty()) {
        continue;
      }
      next.push_back(
          {*id, *name, entry.GetDict().FindBool("loaded").value_or(false)});
    }
  }
  if (next.empty()) {
    std::fprintf(stderr,
                 "[PhiClient] the framework's profile list could not be read: "
                 "keeping the last one (%zu profiles)\n",
                 profiles_.size());
    return false;
  }
  // The framework lists profiles in hash order and Mac does not sort
  // (ProfileManager.swift:132-149): Linux shows Default first, then the others
  // by id as read naturally, which is the order they were created in.
  std::stable_sort(next.begin(), next.end(),
                   [](const ProfileInfo& a, const ProfileInfo& b) {
                     if (a.IsDefault() != b.IsDefault()) {
                       return a.IsDefault();
                     }
                     return NaturalLess(a.id, b.id);
                   });
  profiles_ = std::move(next);
  return true;
}

void ProfileList::MarkLoaded(const std::string& profile_id) {
  for (ProfileInfo& profile : profiles_) {
    if (profile.id == profile_id) {
      profile.loaded = true;
    }
  }
}

std::string ProfileList::TrimName(const std::string& name) {
  constexpr char kSpace[] = " \t\n\v\f\r";
  const size_t first = name.find_first_not_of(kSpace);
  if (first == std::string::npos) {
    return std::string();
  }
  return name.substr(first, name.find_last_not_of(kSpace) - first + 1);
}

ProfileList::NameCheck ProfileList::CheckName(
    const std::string& name,
    const std::string& except_id) const {
  const std::string trimmed = TrimName(name);
  if (trimmed.empty()) {
    return NameCheck::kEmpty;
  }
  const std::string lower = LowerAscii(trimmed);
  for (const ProfileInfo& profile : profiles_) {
    if (profile.id != except_id && LowerAscii(profile.name) == lower) {
      return NameCheck::kDuplicate;
    }
  }
  return NameCheck::kOk;
}

bool ProfileList::SameName(const std::string& one, const std::string& other) {
  return LowerAscii(TrimName(one)) == LowerAscii(TrimName(other));
}

const ProfileInfo* ProfileList::Find(const std::string& profile_id) const {
  for (const ProfileInfo& profile : profiles_) {
    if (profile.id == profile_id) {
      return &profile;
    }
  }
  return nullptr;
}

std::vector<ProfileEntry> ProfileList::Entries(
    const std::vector<SpaceInfo>& spaces) const {
  std::vector<ProfileEntry> entries;
  for (const ProfileInfo& profile : profiles_) {
    ProfileEntry entry{profile.id, profile.name, profile.loaded,
                       profile.IsDefault(), 0};
    for (const SpaceInfo& space : spaces) {
      if (space.profile_id == profile.id) {
        ++entry.space_count;
      }
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

}  // namespace phi_client
