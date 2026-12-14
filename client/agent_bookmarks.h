// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_BOOKMARKS_H_
#define CLIENT_AGENT_BOOKMARKS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_verbs.h"
#include "client/bookmark_store.h"
#include "client/space_model.h"

namespace phi_client {

class GlobalPreferences;

// agentSpace.bookmarks.list / add / addFolder / update / move and remove
// (a single bookmark only, a folder is test_rig_only): an
// agent reads and writes the user's bookmark trees as Mac's router does
// (phibrowser-mac Sources/States/AgentSpace/AgentSpaceRouter+
// Management.swift, "MM" below, :1346-1546).

// What the verbs need of the shell.
class AgentBookmarkHost {
 public:
  virtual ~AgentBookmarkHost() = default;
  // The store the sidebar's bookmark area reads; null when there is none.
  virtual BookmarkStore* AgentBookmarkStore() = 0;
  // Every Space a window can show: the stored ones, the Incognito Spaces
  // and the agent Spaces (Mac SpaceManager.spaces).
  virtual std::vector<SpaceInfo> AgentBookmarkSpaces() = 0;
  // The Space holding the default role (Mac currentDefaultSpaceId,
  // SpaceManager.swift:1179-1209).
  virtual std::string AgentBookmarkDefaultSpace() = 0;
  // A write landed: every Phi window's bookmark area reads the store again,
  // as after a write by hand (ShellFeatureHost::RefreshAllTabs).
  virtual void AgentBookmarksChanged() = 0;
};

// A verb's payload as Mac reads it: each member present only when it has
// Mac's type (`as? String`).
struct AgentBookmarkPayload {
  bool is_object = false;
  std::optional<std::string> space_id;
  std::optional<std::string> url;
  std::optional<std::string> title;
  std::optional<std::string> parent_guid;
  std::optional<std::string> guid;
};
// Defined in client/store/agent_bookmarks_json.cc.
AgentBookmarkPayload ReadAgentBookmarkPayload(std::string_view payload_json);
// bookmarks.list's answer (MM:1371-1407): {spaceId, profileId, bookmarks:
// [{guid, title, index, isFolder, children | url, secondaryUrl?}]}; `nodes`
// is a Space's tree as BookmarkStore::Nodes gives it.
std::string AgentBookmarkListJson(const std::string& space_id,
                                  const std::string& profile_id,
                                  const std::vector<BookmarkNode>& nodes);
// {guid} (add, addFolder) and {spaceId} (update, move, remove).
std::string AgentBookmarkGuidJson(const std::string& guid);
std::string AgentBookmarkSpaceJson(const std::string& space_id);

// Whether `type` is one of the six verbs.
bool IsAgentBookmarkVerb(std::string_view type);

// Runs one of the six verbs for an agent: refused while the switch "Allow
// agents to operate your Spaces" is off, before the payload is read (Mac
// registerUserSpaceManaged, ExtensionMessageRouter.swift:65-80,
// :535-552). `host` null answers as a store that is not open. `resolved`,
// when given, is set to the Space bookmarks.list or bookmarks.add resolved
// to: the two rows of Windows that carry a Space as their scope
// (phi_verb_registry.cc:1659, :1670), which name it for the agent's
// debugging scope; untouched otherwise.
AgentVerbResult RunAgentBookmarkVerb(const GlobalPreferences* preferences,
                                     AgentBookmarkHost* host,
                                     std::string_view type,
                                     std::string_view payload_json,
                                     std::string* resolved = nullptr);

}  // namespace phi_client

#endif  // CLIENT_AGENT_BOOKMARKS_H_
