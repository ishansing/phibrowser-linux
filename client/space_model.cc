// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/space_model.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/emoji_catalog.h"
#include "client/i18n.h"

namespace phi_client {

bool IsBuiltInThemeId(const std::string& id) {
  for (const ThemeOverlay& theme : kThemeOverlays) {
    if (id == theme.id) {
      return true;
    }
  }
  return false;
}

const char* ThemeOverlayColor(const std::string& id, bool dark) {
  const ThemeOverlay* found = &kThemeOverlays[0];
  for (const ThemeOverlay& theme : kThemeOverlays) {
    if (id == theme.id) {
      found = &theme;
    }
  }
  return dark ? found->dark : found->light;
}

bool IsPhiIconValue(const std::string& icon) {
  constexpr char kPrefix[] = "phi:phi-icon-";
  if (icon.rfind(kPrefix, 0) != 0 || icon.size() == sizeof(kPrefix) - 1 ||
      icon.size() > 64) {
    return false;
  }
  for (size_t i = sizeof(kPrefix) - 1; i < icon.size(); ++i) {
    const char c = icon[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      return false;
    }
  }
  return true;
}

bool IsSpaceIconValue(const std::string& icon) {
  if (icon.rfind(kEmojiPrefix, 0) == 0) {
    return !EmojiTextForId(std::string_view(icon).substr(kEmojiPrefix.size()))
                .empty();
  }
  return IsPhiIconValue(icon);
}

namespace {

const SpaceInfo* FindIn(const std::vector<SpaceInfo>& spaces,
                        const std::string& space_id) {
  for (const SpaceInfo& info : spaces) {
    if (info.id == space_id) {
      return &info;
    }
  }
  return nullptr;
}

}  // namespace

void SpaceModel::SetSpaces(std::vector<SpaceInfo> spaces) {
  spaces_ = std::move(spaces);
  Relist();
}

size_t StoredSpaceCount(const std::vector<SpaceInfo>& spaces) {
  size_t count = 0;
  for (const SpaceInfo& space : spaces) {
    count += IsIncognitoSpaceId(space.id) || IsAgentSpaceId(space.id) ? 0 : 1;
  }
  return count;
}

const SpaceInfo* SpaceModel::Find(const std::string& space_id) const {
  return FindIn(listed_, space_id);
}

const SpaceInfo* SpaceModel::FindStored(const std::string& space_id) const {
  return FindIn(spaces_, space_id);
}

std::string SpaceModel::AddIncognitoSpace() {
  // The lowest number not in use (incognito_ is kept by number).
  int number = 1;
  auto at = incognito_.begin();
  while (at != incognito_.end() && at->number == number) {
    ++number;
    ++at;
  }
  std::string id =
      "space.incognito." + base::NumberToString(++incognito_serial_);
  // Mac incognitoSpaceDefaultIcon (SpaceManager.swift:164).
  incognito_.insert(at, IncognitoSpace{id, number, "emoji:1F977"});
  Relist();
  return id;
}

bool SpaceModel::RemoveIncognitoSpace(const std::string& space_id) {
  const auto removed = std::erase_if(
      incognito_,
      [&](const IncognitoSpace& space) { return space.id == space_id; });
  Relist();
  return removed != 0;
}

bool SpaceModel::SetIncognitoSpaceIcon(const std::string& space_id,
                                       const std::string& icon) {
  for (IncognitoSpace& space : incognito_) {
    if (space.id == space_id) {
      space.icon = icon;
      Relist();
      return true;
    }
  }
  return false;
}

void SpaceModel::ClearIncognitoSpaces() {
  incognito_.clear();
  Relist();
}

void SpaceModel::Relist() {
  listed_ = spaces_;
  for (const IncognitoSpace& space : incognito_) {
    SpaceInfo info;
    info.id = space.id;
    info.name =
        incognito_.size() > 1
            ? i18n::Tf("spaces.builtIn.incognito.numberedName",
                       {base::NumberToString(space.number)})
            : std::string(i18n::T("spaces.builtIn.incognito.singleSpaceName"));
    info.color = "#5F6368";  // SpaceManager.swift:367.
    info.icon = space.icon;
    info.profile_id = kIncognitoSpaceProfileId;
    // No profile name; no theme: an Incognito Space has none.
    listed_.push_back(std::move(info));
  }
}

std::string IdAtPosition(const std::vector<SpaceInfo>& spaces, int index) {
  if (index < 0 || static_cast<size_t>(index) >= spaces.size()) {
    return std::string();
  }
  return spaces[static_cast<size_t>(index)].id;
}

std::string NextId(const std::vector<SpaceInfo>& spaces,
                   const std::string& current) {
  if (spaces.empty()) {
    return std::string();
  }
  for (size_t i = 0; i < spaces.size(); ++i) {
    if (spaces[i].id == current) {
      return spaces[(i + 1) % spaces.size()].id;
    }
  }
  return spaces.front().id;
}

std::string PreviousId(const std::vector<SpaceInfo>& spaces,
                       const std::string& current) {
  if (spaces.empty()) {
    return std::string();
  }
  for (size_t i = 0; i < spaces.size(); ++i) {
    if (spaces[i].id == current) {
      return spaces[(i + spaces.size() - 1) % spaces.size()].id;
    }
  }
  return spaces.back().id;
}

std::string SpaceModel::IdAtPosition(int index) const {
  return phi_client::IdAtPosition(listed_, index);
}

std::string SpaceModel::NextId(const std::string& current) const {
  return phi_client::NextId(listed_, current);
}

std::string SpaceModel::PreviousId(const std::string& current) const {
  return phi_client::PreviousId(listed_, current);
}

void SpaceModel::SetAgentSpaces(std::vector<AgentSpace> spaces) {
  agent_ = std::move(spaces);
}

const SpaceModel::AgentSpace* SpaceModel::FindAgentSpace(
    const std::string& space_id) const {
  for (const AgentSpace& space : agent_) {
    if (space.info.id == space_id) {
      return &space;
    }
  }
  return nullptr;
}

bool SpaceModel::EditAgentSpace(const std::string& space_id,
                                const std::optional<std::string>& name,
                                const std::optional<std::string>& icon,
                                const std::optional<std::string>& theme) {
  for (AgentSpace& space : agent_) {
    if (space.info.id == space_id) {
      space.info.name = name.value_or(space.info.name);
      space.info.icon = icon.value_or(space.info.icon);
      space.info.theme = theme.value_or(space.info.theme);
      return true;
    }
  }
  return false;
}

std::vector<SpaceInfo> SpaceModel::ListedIn(int64_t shell) const {
  std::vector<SpaceInfo> spaces = listed_;
  for (const AgentSpace& space : agent_) {
    if (space.host == shell) {
      spaces.push_back(space.info);
    }
  }
  return spaces;
}

int64_t SpaceModel::InstanceOf(int64_t shell,
                               const std::string& space_id) const {
  auto it = instances_.find({shell, space_id});
  return it == instances_.end() ? 0 : it->second;
}

bool SpaceModel::AddInstance(int64_t shell,
                             const std::string& space_id,
                             int64_t window_id) {
  return instances_.emplace(std::make_pair(shell, space_id), window_id).second;
}

std::string SpaceModel::RemoveInstance(int64_t window_id) {
  for (auto it = instances_.begin(); it != instances_.end(); ++it) {
    if (it->second == window_id) {
      std::string space = it->first.second;
      instances_.erase(it);
      return space;
    }
  }
  return std::string();
}

std::string SpaceModel::SpaceOfWindow(int64_t window_id) const {
  for (const auto& [key, window] : instances_) {
    if (window == window_id) {
      return key.second;
    }
  }
  return std::string();
}

void SpaceModel::RemoveShell(int64_t shell) {
  for (auto it = instances_.begin(); it != instances_.end();) {
    it = it->first.first == shell ? instances_.erase(it) : std::next(it);
  }
}

}  // namespace phi_client
