// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SPACE_MODEL_H_
#define CLIENT_SPACE_MODEL_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/overlay_content.h"

namespace phi_client {

// The built-in themes, in Mac's order (Mac Theme.builtInThemes,
// ThemedColors.swift:303-312), and the overlay colour each draws in a light
// and a dark appearance (ThemedColors.swift:199-312
// windowOverlayBackground, as the page keeps them,
// ui/src/app/themes.ts:47-56).
struct ThemeOverlay {
  const char* id;
  const char* light;
  const char* dark;
};
inline constexpr ThemeOverlay kThemeOverlays[] = {
    {"pure", "#FFFFFF", "#383838"},  {"mint", "#8AE25A", "#1B380B"},
    {"mist", "#66CCFF", "#0B2938"},  {"aqua", "#5BDEE3", "#0B3738"},
    {"iris", "#7566FF", "#100B38"},  {"petal", "#D966FF", "#2D0B38"},
    {"coral", "#FF6666", "#380B0B"}, {"amber", "#FFD966", "#382D0B"},
};

// Whether `id` names a built-in theme. A theme the page names that is not one
// of these is refused.
bool IsBuiltInThemeId(const std::string& id);

// The overlay colour of the built-in theme `id` in a light or `dark`
// appearance; the first theme's (Mac's default, "pure") for another id.
const char* ThemeOverlayColor(const std::string& id, bool dark);

// A Phi icon as a stored value (Mac IconPickerSelection). The page knows which
// of the 158; the client only keeps out what is not shaped like one.
bool IsPhiIconValue(const std::string& icon);

// What a Space or a pinned tab may store as its icon (both pickers' gate, and
// the pinned tab's "chosen icon" test): a Phi icon value (IsPhiIconValue) or
// "emoji:" and an id of the emoji catalog (Mac IconPickerSelection.swift:
// 40-56; client/emoji_catalog.h).
bool IsSpaceIconValue(const std::string& icon);

// The icon of a Space made without a valid one (Mac IconPickerSelection.
// defaultPhiIconId, IconPickerSelection.swift:12-17: the default Space's).
inline constexpr char kDefaultSpaceIcon[] = "phi:phi-icon-view-grid-add";

// The first Space's id (Mac LocalStore.defaultSpaceId).
inline constexpr char kDefaultSpaceId[] = "default-space";

// Whether `space_id` names an Incognito Space (Mac
// SpaceManager.isIncognitoSpaceId, SpaceManager.swift:147-152: the
// "space.incognito" prefix).
inline bool IsIncognitoSpaceId(const std::string& space_id) {
  return space_id.rfind("space.incognito", 0) == 0;
}

// The profile id every Incognito Space is bound to: the shared off-the-record
// session has no profile of its own on disk (Mac incognitoProfileId,
// SpaceManager.swift:155-160). No profile the client lists has it.
inline constexpr char kIncognitoSpaceProfileId[] = "PhiIncognitoSpace";

// Whether `space_id` names an agent task's Space: the
// "agentspace-N" id the task model gives it (agent_tasks.h AgentTask::
// space_id, Windows's form). Never stored.
inline bool IsAgentSpaceId(const std::string& space_id) {
  return space_id.rfind("agentspace-", 0) == 0;
}

struct SpaceInfo;
// Ctrl+1..9 and Ctrl+Alt+Right / Left over a list of Spaces (a window's own,
// SpaceModel::ListedIn): the Space at 0-based `index`, "" when there is none;
// the next and previous one, wrapping at the ends, from an unknown Space the
// first (next) or last (previous), "" for an empty list.
std::string IdAtPosition(const std::vector<SpaceInfo>& spaces, int index);
std::string NextId(const std::vector<SpaceInfo>& spaces,
                   const std::string& current);
std::string PreviousId(const std::vector<SpaceInfo>& spaces,
                       const std::string& current);
// How many of `spaces` are stored ones (not Incognito or agent Spaces):
// Delete needs two (Mac canDeleteSpace counts userSpaces,
// SpaceManager.swift:1249-1254).
size_t StoredSpaceCount(const std::vector<SpaceInfo>& spaces);

// One Space as the client keeps it: a record of the local
// store, in list order. `profile_id` is the profile its instances' Browsers
// are created in; it is never dropped or defaulted here.
struct SpaceInfo {
  std::string id;
  std::string name;
  std::string color;
  std::string icon;
  // The id of the Space's theme (the data core's row; the account's
  // spaceThemeIds on the old store); "" when none is pinned, which the page
  // shows as the default theme.
  std::string theme;
  std::string profile_id;
  // The display name of that profile for the Space strip, "" when the client's
  // profile list has none (an Incognito Space's off-the-record profile, an
  // unlisted one). Not stored: the shell controller fills it in.
  std::string profile_name;
  // An agent Space's corner badge for the strip (Mac
  // SpacesStripView.swift:1336-1368): "working", "idle", "error",
  // "completed" or "user"; "" for none and for every other Space. Not
  // stored.
  std::string badge;
  // The brand image of the agent of an agent Space with a live task, such
  // as "agent-claude" (Mac SpacesStripView.swift:1377-1392): the
  // strip and the Spaces menus draw it instead of `icon`, which stays what
  // the user picked. "" for none and for every other Space. Not stored.
  std::string agent_image;
  bool operator==(const SpaceInfo&) const = default;
};

// The Space list and the instance table. An instance is the Browser
// a window shows for a Space; the table is keyed by (window, Space) and holds
// the Browser's window id (at most one per key). A window here is a shell
// id. No framework type is used: a unit test drives it directly.
class SpaceModel {
 public:
  // The stored Spaces: what the store gave, in its order. Everything that
  // writes to the store or counts its Spaces reads this list only.
  void SetSpaces(std::vector<SpaceInfo> spaces);
  const std::vector<SpaceInfo>& spaces() const { return spaces_; }
  // The Spaces as the windows show them: the stored ones, then the Incognito
  // Spaces by number (Mac SpaceManager.swift:9004-9012). The page's list, the
  // position and neighbour keys and Find read it.
  const std::vector<SpaceInfo>& listed() const { return listed_; }
  // A Space of the combined list, null for none.
  const SpaceInfo* Find(const std::string& space_id) const;
  // A stored Space, null for none (an Incognito Space is never one).
  const SpaceInfo* FindStored(const std::string& space_id) const;

  // Incognito Spaces (incognito-space 01a): runtime records beside the stored
  // list, never stored (Mac incognitoSpaces, SpaceManager.swift:181-185).
  // Makes one and returns its id ("space.incognito.<n>", never used twice in
  // a run). Its number is the lowest free one and stays while it lives
  // (:8726-8729); alone it is "Incognito", with others "Incognito <number>"
  // (:353-362).
  std::string AddIncognitoSpace();
  // False when `space_id` is no live Incognito Space.
  bool RemoveIncognitoSpace(const std::string& space_id);
  // Its icon for as long as it lives (Mac SpaceManager.swift:6660-6662:
  // kept outside the store); false when `space_id` is no live one.
  bool SetIncognitoSpaceIcon(const std::string& space_id,
                             const std::string& icon);
  // Every Incognito Space goes (sign-out, another store: :8925-8927).
  void ClearIncognitoSpaces();

  // Agent Spaces: one per agent task with a Browser, shown only
  // by the Phi window that hosts that Browser (Mac SpaceWindowSlot.presents,
  // SpaceManager.swift:13729-13753) and never stored. Not in listed() and
  // not found by Find: what reads those is never handed one.
  struct AgentSpace {
    SpaceInfo info;
    int64_t host = 0;    // The shell whose strip shows it.
    int64_t window = 0;  // The task's Browser.
    // The agent holds control (AgentPip::agent_controls).
    bool agent_controls = true;
    // Its pill while it is shown, none for a kept completed
    // task (`finished`).
    AgentPillSpec pill;
    bool finished = false;
    // The pending handoff of its task (AgentPip::handoff_serial), 0: none.
    uint64_t handoff_serial = 0;
    std::string handoff_message;
    bool operator==(const AgentSpace&) const = default;
  };
  // The agent Spaces as the tasks stand now, in the strip's order.
  void SetAgentSpaces(std::vector<AgentSpace> spaces);
  const std::vector<AgentSpace>& agent_spaces() const { return agent_; }
  // An agent Space, null for none.
  const AgentSpace* FindAgentSpace(const std::string& space_id) const;
  // What the user changed of an agent Space: its name, icon or
  // theme, as long as the task lives; nothing is stored. False for no such
  // Space.
  bool EditAgentSpace(const std::string& space_id,
                      const std::optional<std::string>& name,
                      const std::optional<std::string>& icon,
                      const std::optional<std::string>& theme);
  // The Spaces window `shell` shows: listed(), then the agent Spaces it
  // hosts (agent Spaces trail every other kind, Mac SpaceManager.swift:8988,
  // :9000-9011).
  std::vector<SpaceInfo> ListedIn(int64_t shell) const;

  // Ctrl+1..9: the Space at 0-based `index`, "" when there is none.
  std::string IdAtPosition(int index) const;
  // Ctrl+Alt+Right / Left: wraps at the ends. From an unknown Space the
  // first (next) or last (previous) one. "" when the list is empty.
  std::string NextId(const std::string& current) const;
  std::string PreviousId(const std::string& current) const;

  // The Browser window id of the instance, 0 when none exists yet.
  int64_t InstanceOf(int64_t shell, const std::string& space_id) const;
  // Records the instance; false when (shell, space) already has one.
  bool AddInstance(int64_t shell,
                   const std::string& space_id,
                   int64_t window_id);
  // Forgets the instance whose Browser is `window_id` (it closed).
  // Returns its Space id, "" when it is no instance of ours.
  std::string RemoveInstance(int64_t window_id);
  // The Space of an instance's Browser, "" when unknown.
  std::string SpaceOfWindow(int64_t window_id) const;
  // Forgets every instance of a shell.
  void RemoveShell(int64_t shell);

 private:
  struct IncognitoSpace {
    std::string id;
    int number;
    std::string icon;
  };
  // Makes listed_ again from spaces_ and incognito_.
  void Relist();

  std::vector<SpaceInfo> spaces_;
  // By number.
  std::vector<IncognitoSpace> incognito_;
  int incognito_serial_ = 0;
  std::vector<AgentSpace> agent_;
  std::vector<SpaceInfo> listed_;
  std::map<std::pair<int64_t, std::string>, int64_t> instances_;
};

}  // namespace phi_client

#endif  // CLIENT_SPACE_MODEL_H_
