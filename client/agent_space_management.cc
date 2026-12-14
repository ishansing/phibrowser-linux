// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_space_management.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/emoji_catalog.h"
#include "client/phi_icons.generated.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/trim.h"

// The Mac lines are of phibrowser-mac f616b194:
// MM = Sources/States/AgentSpace/AgentSpaceRouter+Management.swift.

namespace phi_client {

namespace {

constexpr char kCreateVerb[] = "agentSpace.spaces.create";
constexpr char kUpdateVerb[] = "agentSpace.spaces.update";
constexpr char kDeleteVerb[] = "agentSpace.spaces.delete";

// Mac's Theme.default (the page's DEFAULT_THEME_ID, ui/src/app/themes.ts:54):
// what a Space without a pinned theme shows. Linux has no global theme, so
// it also stands in for Mac's ThemeManager.currentTheme (MM:137).
constexpr char kDefaultThemeId[] = "pure";

// Mac IconPickerSelection.defaultPhiIconId (IconPickerSelection.swift:16-17).
constexpr char kDefaultIcon[] = "phi:phi-icon-view-grid-add";

std::string Lower(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

// The value of a hex digit, -1 for any other character.
int HexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// "#RRGGBB" or "RRGGBB" (Mac's ^#?[0-9A-Fa-f]{6}$, MM:218): its channels in
// 0..1; nullopt for anything else.
std::optional<std::vector<double>> Channels(std::string_view hex) {
  if (!hex.empty() && hex.front() == '#') {
    hex.remove_prefix(1);
  }
  if (hex.size() != 6) {
    return std::nullopt;
  }
  std::vector<double> channels;
  for (size_t i = 0; i < 6; i += 2) {
    const int high = HexDigit(hex[i]);
    const int low = HexDigit(hex[i + 1]);
    if (high < 0 || low < 0) {
      return std::nullopt;
    }
    channels.push_back((high * 16 + low) / 255.0);
  }
  return channels;
}

struct Hsb {
  double hue = 0;  // 0..1, as NSColor's.
  double saturation = 0;
  double brightness = 0;
};

Hsb ToHsb(const std::vector<double>& rgb) {
  const double max = std::max({rgb[0], rgb[1], rgb[2]});
  const double min = std::min({rgb[0], rgb[1], rgb[2]});
  const double delta = max - min;
  Hsb out;
  out.brightness = max;
  out.saturation = max > 0 ? delta / max : 0;
  if (delta > 0) {
    double hue = 0;
    if (max == rgb[0]) {
      hue = (rgb[1] - rgb[2]) / delta;
    } else if (max == rgb[1]) {
      hue = 2 + (rgb[2] - rgb[0]) / delta;
    } else {
      hue = 4 + (rgb[0] - rgb[1]) / delta;
    }
    hue /= 6;
    out.hue = hue < 0 ? hue + 1 : hue;
  }
  return out;
}

// The theme a payload asks to pin, "" for none named, or the Mac error name
// in `error` (MM:208-226).
std::string RequestedTheme(const AgentSpacePayload& payload,
                           std::string* error) {
  std::string theme = Lower(TrimSpaces(payload.theme_id.value_or("")));
  if (!theme.empty()) {
    // Mac matches the id or the display name without case; every built-in
    // theme's name is its id capitalised (ThemedColors.swift:199-312).
    if (!IsBuiltInThemeId(theme)) {
      *error = "unknown_theme";
      return "";
    }
    return theme;
  }
  const std::string color = TrimSpaces(payload.color_hex.value_or(""));
  if (!color.empty()) {
    if (!Channels(color)) {
      *error = "invalid_color";
      return "";
    }
    return NearestThemeId(color);
  }
  return "";
}

constexpr std::string_view kAssetPrefix = "phi-icon-";

// The slug of the catalog icon an asset name or a legacy asset name names
// ("phi-icon-mail", "phi-icon-47"), "" for none: Mac
// PhiIconCatalog.canonicalId (PhiIconCatalog.swift:192-197), exact and
// case-sensitive.
std::string SlugOfAssetName(std::string_view asset_name) {
  if (asset_name.substr(0, kAssetPrefix.size()) != kAssetPrefix) {
    return "";
  }
  const std::string_view rest = asset_name.substr(kAssetPrefix.size());
  for (const PhiIconEntry& icon : kPhiIcons) {
    if (rest == icon.slug) {
      return icon.slug;
    }
  }
  for (const PhiIconEntry& icon : kPhiIcons) {
    if (icon.legacy != 0 && rest == base::NumberToString(icon.legacy)) {
      return icon.slug;
    }
  }
  return "";
}

// The slug of the catalog icon named `name` ("mail", "A"), "" for none: Mac
// PhiIconCatalog.icon(named:) (PhiIconCatalog.swift:183-185).
std::string SlugOfLabel(std::string_view name) {
  for (const PhiIconEntry& icon : kPhiIcons) {
    if (name == icon.label) {
      return icon.slug;
    }
  }
  return "";
}

// The payload's icon as the stored value, "" for none named, or the error
// "invalid_icon" for a value no catalog icon answers to (MM:228-271, Mac
// normalizedIconStorageValue, lookup by lookup). The catalogs are Mac's
// (client/phi_icons.generated.h, client/emoji_catalog.generated.h).
std::string RequestedIcon(const AgentSpacePayload& payload,
                          std::string* error) {
  const std::string value = TrimSpaces(payload.icon_name.value_or(""));
  if (value.empty()) {
    return "";
  }
  constexpr std::string_view kPhiPrefix = "phi:";
  // The storage form (IconPickerSelection.fromStorageValue, :40-46).
  std::string slug;
  if (value.rfind(kPhiPrefix, 0) == 0) {
    slug = SlugOfAssetName(std::string_view(value).substr(kPhiPrefix.size()));
  }
  std::string_view body = value;
  if (slug.empty()) {
    for (std::string_view prefix : {kPhiPrefix, kEmojiPrefix}) {
      if (body.substr(0, prefix.size()) == prefix) {
        body.remove_prefix(prefix.size());
      }
    }
    slug = SlugOfAssetName(body);
    if (slug.empty()) {
      slug = SlugOfLabel(body);
    }
    if (slug.empty()) {
      slug = SlugOfAssetName(std::string(kAssetPrefix) + std::string(body));
    }
  }
  if (!slug.empty()) {
    return std::string(kPhiPrefix) + std::string(kAssetPrefix) + slug;
  }
  // An emoji by its code points in any case (MM:263-266; this also takes
  // the emoji storage form, IconPickerSelection.swift:48-53), then by its
  // text (MM:267-269). Mac looks in its catalog as filtered by what the
  // system font draws (EmojiCatalog.swift:63-117); the client knows no
  // font, so it takes the whole catalog.
  std::string upper(body);
  for (char& c : upper) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  if (!EmojiTextForId(upper).empty()) {
    return std::string(kEmojiPrefix) + upper;
  }
  const std::string emoji = EmojiIdForText(body);
  if (!emoji.empty()) {
    return std::string(kEmojiPrefix) + emoji;
  }
  *error = "invalid_icon";
  return "";
}

// The profile a create names (by id or display name, MM:120-124), or the
// default one (MM:125-132): the active Space's unless it is an Incognito
// Space or there is none, then the first profile. "" when a named one is
// unknown.
std::string ProfileFor(const AgentUserSpaceHost& host,
                       const AgentSpacePayload& payload) {
  const std::vector<ProfileInfo> profiles = host.SpaceProfiles();
  const std::string requested = payload.profile_id.value_or("");
  if (!requested.empty()) {
    for (const ProfileInfo& profile : profiles) {
      if (profile.id == requested || profile.name == requested) {
        return profile.id;
      }
    }
    return "";
  }
  const std::string active = host.ActiveSpace();
  if (!active.empty() && !IsIncognitoSpaceId(active)) {
    const std::string profile = host.ProfileOfUserSpace(active);
    if (!profile.empty()) {
      return profile;
    }
  }
  // Mac's last resort is LocalStore.defaultProfileId.
  return profiles.empty() ? std::string(kDefaultProfileId) : profiles[0].id;
}

AgentVerbResult Refuse(const char* reason) {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         reason);
}

AgentVerbResult Create(AgentUserSpaceHost& host,
                       const AgentSpacePayload& payload) {
  const std::string name = TrimSpaces(payload.name.value_or(""));
  if (name.empty()) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  std::string error;
  const std::string theme = RequestedTheme(payload, &error);
  const std::string icon = error.empty() ? RequestedIcon(payload, &error) : "";
  if (!error.empty()) {
    return Refuse(error.c_str());
  }
  const std::string profile = ProfileFor(host, payload);
  if (profile.empty()) {
    return Refuse("unknown_profile");
  }
  SpaceInfo space;
  space.name = name;
  space.theme = theme.empty() ? kDefaultThemeId : theme;
  // The stored colour follows the theme (Mac overlayHex, MM:138-140).
  space.color = ThemeOverlayColor(space.theme, false);
  space.icon = icon.empty() ? kDefaultIcon : icon;
  space.profile_id = profile;
  const std::string id = host.CreateUserSpace(space, payload.activate);
  if (id.empty()) {
    return Refuse("no_account");  // MM:141-144.
  }
  return AgentVerbResult::Ok(
      AgentSpaceCreatedJson(id, profile, space.theme, space.icon));
}

AgentVerbResult Update(AgentUserSpaceHost& host,
                       const AgentSpacePayload& payload) {
  if (!payload.space_id) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  const std::string& space_id = *payload.space_id;
  switch (host.KindOfSpace(space_id)) {
    case AgentUserSpaceHost::SpaceKind::kAgent:
      return Refuse("agent_space");  // MM:166.
    case AgentUserSpaceHost::SpaceKind::kStored:
      break;
    // MM:162-164; an Incognito Space too, stricter than Mac.
    case AgentUserSpaceHost::SpaceKind::kIncognito:
    case AgentUserSpaceHost::SpaceKind::kNone:
      return Refuse("unknown_space");
  }
  // Every field is checked before anything is written (MM:167-178).
  std::string error;
  const std::string theme = RequestedTheme(payload, &error);
  const std::string icon = error.empty() ? RequestedIcon(payload, &error) : "";
  if (!error.empty()) {
    return Refuse(error.c_str());
  }
  const std::string name = TrimSpaces(payload.name.value_or(""));
  host.UpdateUserSpace(
      space_id, name.empty() ? std::nullopt : std::optional<std::string>(name),
      icon.empty() ? std::nullopt : std::optional<std::string>(icon),
      theme.empty() ? std::nullopt : std::optional<std::string>(theme));
  // The theme the Space has now (Mac resolvedThemeId, SpaceManager.swift:
  // 7491-7496).
  const SpaceInfo* space = host.StoredSpace(space_id);
  const std::string landed =
      space && !space->theme.empty() ? space->theme : kDefaultThemeId;
  return AgentVerbResult::Ok(AgentSpaceUpdatedJson(
      landed, icon.empty() ? std::nullopt : std::optional<std::string>(icon)));
}

}  // namespace

bool IsAgentSpaceManagementVerb(std::string_view type) {
  return type == kCreateVerb || type == kUpdateVerb || type == kDeleteVerb;
}

AgentVerbResult RunAgentSpaceManagementVerb(
    AgentUserSpaceHost* host,
    const GlobalPreferences* preferences,
    std::string_view type,
    std::string_view payload_json) {
  // The switch first, before the payload (Mac
  // ExtensionMessageRouter.swift:65-80, MM:40-48).
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    return AgentVerbResult::Fail(*refusal);
  }
  // An agent does not delete the user's Spaces: Windows's answer for a verb
  // that needs kDestructive
  // (phi_verb_registry.cc:1519-1523, phi_control_dispatcher.cc:636-644).
  // Mac deletes (MM:273-298).
  if (type == kDeleteVerb) {
    return AgentVerbResult::Fail(AgentErrorCode::kTestRigOnly);
  }
  const AgentSpacePayload payload = ReadAgentSpacePayload(payload_json);
  if (!payload.valid) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  if (!host) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  return type == kCreateVerb ? Create(*host, payload) : Update(*host, payload);
}

std::string NearestThemeId(std::string_view hex) {
  // Mac BrowserMigrationSpaceTheme.nearestThemeID (BrowserMigrationPlanner.
  // swift:351-385): a colour with too little saturation or brightness has no
  // hue worth matching; else the nearest hue (the shorter way round) among
  // the themes but the default, whose white overlay has none.
  constexpr double kNeutralSaturation = 0.15;
  constexpr double kNeutralBrightness = 0.12;
  const std::optional<std::vector<double>> channels = Channels(hex);
  if (!channels) {
    return kDefaultThemeId;
  }
  const Hsb source = ToHsb(*channels);
  if (source.saturation < kNeutralSaturation ||
      source.brightness < kNeutralBrightness) {
    return kDefaultThemeId;
  }
  std::string nearest = kDefaultThemeId;
  double best = std::numeric_limits<double>::max();
  for (const ThemeOverlay& theme : kThemeOverlays) {
    if (std::string_view(theme.id) == kDefaultThemeId) {
      continue;
    }
    const std::optional<std::vector<double>> overlay = Channels(theme.light);
    if (!overlay) {
      continue;
    }
    const double delta = std::abs(source.hue - ToHsb(*overlay).hue);
    const double distance = std::min(delta, 1 - delta);
    if (distance < best) {
      best = distance;
      nearest = theme.id;
    }
  }
  return nearest;
}

}  // namespace phi_client
