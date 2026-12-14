// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_bookmarks.h"

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/bookmark_store.h"
#include "client/edited_url.h"
#include "client/space_model.h"
#include "client/trim.h"

namespace phi_client {

namespace {

constexpr std::string_view kPrefix = "agentSpace.bookmarks.";
constexpr std::string_view kVerbs[] = {"list",   "add",  "addFolder",
                                       "update", "move", "remove"};

AgentVerbResult Invalid() {
  return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
}
// The names Mac answers with that the closed code table has no row for go
// out as invalid_payload with the name as the reason.
AgentVerbResult Refuse(const char* reason) {
  return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                         reason);
}

// The (profile, Space) a tree is keyed by, and its nodes.
struct Scope {
  std::string space_id;
  std::string profile_id;
  std::vector<BookmarkNode> nodes;
};

// The user's own Spaces: neither an agent Space nor an Incognito Space.
bool IsUserSpace(const SpaceInfo& space) {
  return !IsAgentSpaceId(space.id) && !IsIncognitoSpaceId(space.id);
}

// Mac bookmarkScope (MM:1352-1358): the named Space, or the default one when
// none (or an empty one) is named. Fails with the answer's error.
std::optional<Scope> ResolveScope(AgentBookmarkHost* host,
                                  BookmarkStore* store,
                                  const std::optional<std::string>& requested,
                                  AgentVerbResult* error) {
  *error = Refuse("unknown_space");
  const std::string space_id = requested && !requested->empty()
                                   ? *requested
                                   : host->AgentBookmarkDefaultSpace();
  if (IsAgentSpaceId(space_id)) {
    *error = Refuse("agent_space");
    return std::nullopt;
  }
  const std::vector<SpaceInfo> spaces = host->AgentBookmarkSpaces();
  const auto found =
      std::find_if(spaces.begin(), spaces.end(), [&](const SpaceInfo& space) {
        return space.id == space_id && IsUserSpace(space);
      });
  if (found == spaces.end()) {
    return std::nullopt;
  }
  return Scope{space_id, found->profile_id,
               store->Nodes(found->profile_id, space_id)};
}

const BookmarkNode* FindNode(const std::vector<BookmarkNode>& nodes,
                             const std::string& guid) {
  const auto found =
      std::find_if(nodes.begin(), nodes.end(),
                   [&](const BookmarkNode& node) { return node.guid == guid; });
  return found == nodes.end() ? nullptr : &*found;
}

// The scope whose tree holds `guid` among the user's Spaces (update and move
// check no Space, MM:1480-1484, :1507-1512); the hidden root is in no tree.
std::optional<Scope> ScopeOfRow(AgentBookmarkHost* host,
                                BookmarkStore* store,
                                const std::string& guid) {
  for (const SpaceInfo& space : host->AgentBookmarkSpaces()) {
    if (!IsUserSpace(space)) {
      continue;
    }
    Scope scope{space.id, space.profile_id,
                store->Nodes(space.profile_id, space.id)};
    if (FindNode(scope.nodes, guid)) {
      return scope;
    }
  }
  return std::nullopt;
}

// A parent given: a folder of `scope`'s tree (MM:1423-1428; of that tree,
// Mac takes a folder anywhere).
bool IsFolderOf(const Scope& scope, const std::optional<std::string>& parent) {
  if (!parent) {
    return true;
  }
  const BookmarkNode* node = FindNode(scope.nodes, *parent);
  return node && node->folder;
}

// Whether `guid` is `ancestor` or under it in `nodes`.
bool IsWithin(const std::vector<BookmarkNode>& nodes,
              std::string guid,
              const std::string& ancestor) {
  std::set<std::string> seen;
  while (!guid.empty() && seen.insert(guid).second) {
    if (guid == ancestor) {
      return true;
    }
    const BookmarkNode* node = FindNode(nodes, guid);
    guid = node ? node->parent : std::string();
  }
  return false;
}

// Mac normalizedURL (LocalStore+Bookmark.swift:2414-2423) by the editor's
// rule; "" when it is no URL.
std::string StoredUrl(const std::string& url) {
  const std::optional<std::string> normalized = NormalizeEditedUrl(url);
  return normalized ? ForFrameworkUrl(*normalized) : std::string();
}

// The answer once a write landed: the bookmark areas follow (as after a
// write by hand); a write the store refused is write_failed, as the
// other agent writes name it.
AgentVerbResult AnswerWrite(AgentBookmarkHost* host,
                            bool written,
                            std::string fields_json) {
  if (!written) {
    return Refuse("write_failed");
  }
  host->AgentBookmarksChanged();
  return AgentVerbResult::Ok(std::move(fields_json));
}

// bookmarks.add (MM:1412-1438) and bookmarks.addFolder (MM:1442-1469), the
// payload's own fields checked; the store puts the row at the end of its
// parent (`index` ignored).
AgentVerbResult Add(AgentBookmarkHost* host,
                    BookmarkStore* store,
                    const AgentBookmarkPayload& payload,
                    bool folder,
                    std::string* resolved) {
  AgentVerbResult error;
  const std::optional<Scope> scope =
      ResolveScope(host, store, payload.space_id, &error);
  if (!scope) {
    return error;
  }
  // Windows' addFolder names no Space (phi_verb_registry.cc:1676).
  if (resolved && !folder) {
    *resolved = scope->space_id;
  }
  std::string url;
  if (!folder) {
    url = StoredUrl(payload.url.value_or(""));
    if (url.empty()) {
      return Refuse("invalid_url");
    }
  }
  if (!IsFolderOf(*scope, payload.parent_guid)) {
    return Refuse("unknown_folder");
  }
  const std::string parent = payload.parent_guid.value_or("");
  const std::string guid =
      folder ? store->CreateFolder(scope->profile_id, scope->space_id, parent,
                                   TrimSpaces(payload.title.value_or("")))
             : store->CreateBookmark(scope->profile_id, scope->space_id, parent,
                                     url, payload.title.value_or(""), nullptr);
  return AnswerWrite(host, !guid.empty(), AgentBookmarkGuidJson(guid));
}

// bookmarks.update (MM:1473-1496): the title of any row, the URL of a
// bookmark; an empty title is no change of title (LocalStore+Bookmark.swift:
// 1305-1308). A bound open tab is not navigated: Mac's agent path writes the
// store, not BookmarkModel's editor path (BookmarkModel.swift:597-613).
AgentVerbResult Update(AgentBookmarkHost* host,
                       BookmarkStore* store,
                       const AgentBookmarkPayload& payload) {
  const std::string guid = payload.guid.value_or("");
  const std::optional<Scope> scope = ScopeOfRow(host, store, guid);
  if (!scope) {
    return Refuse("unknown_bookmark");
  }
  const BookmarkNode& node = *FindNode(scope->nodes, guid);
  const std::string title = payload.title.value_or("");
  bool written = true;
  if (payload.url.has_value()) {
    if (node.folder) {
      return Refuse("not_a_bookmark");
    }
    const std::string url = StoredUrl(payload.url.value_or(""));
    if (url.empty()) {
      return Refuse("invalid_url");
    }
    written = store->Update(node.guid, title, url);
  } else if (!title.empty()) {
    written = store->Rename(node.guid, title);
  } else {
    return AgentVerbResult::Ok(AgentBookmarkSpaceJson(scope->space_id));
  }
  return AnswerWrite(host, written, AgentBookmarkSpaceJson(scope->space_id));
}

// bookmarks.move (MM:1500-1526): into a folder of the row's own Space, or
// its top level; at the end (`index` ignored). Not into
// itself (MM:1514) nor into its own subtree.
AgentVerbResult Move(AgentBookmarkHost* host,
                     BookmarkStore* store,
                     const AgentBookmarkPayload& payload) {
  const std::string guid = payload.guid.value_or("");
  const std::optional<Scope> scope = ScopeOfRow(host, store, guid);
  if (!scope) {
    return Refuse("unknown_bookmark");
  }
  const std::string parent = payload.parent_guid.value_or("");
  if (!IsFolderOf(*scope, payload.parent_guid) ||
      (!parent.empty() && IsWithin(scope->nodes, parent, guid))) {
    return Refuse("unknown_folder");
  }
  return AnswerWrite(host, store->Move(scope->profile_id, guid, parent),
                     AgentBookmarkSpaceJson(scope->space_id));
}

// bookmarks.remove (MM:1528-1546): a bookmark of the user's Spaces, found by
// guid without a Space, removed by the store call the user's own "Remove"
// makes (bookmark_actions.cc BookmarkActions::Delete); answered once the
// store wrote (Mac answers first). A folder is refused, empty or not
// (as Windows: phi_verb_registry.cc:1692-1697,
// phi_control_dispatcher.cc:1030-1037); Mac deletes it with its contents.
AgentVerbResult Remove(AgentBookmarkHost* host,
                       BookmarkStore* store,
                       const AgentBookmarkPayload& payload) {
  const std::string guid = payload.guid.value_or("");
  const std::optional<Scope> scope = ScopeOfRow(host, store, guid);
  if (!scope) {
    return Refuse("unknown_bookmark");
  }
  if (FindNode(scope->nodes, guid)->folder) {
    return AgentVerbResult::Fail(AgentErrorCode::kTestRigOnly);
  }
  return AnswerWrite(host, store->Delete(guid),
                     AgentBookmarkSpaceJson(scope->space_id));
}

}  // namespace

bool IsAgentBookmarkVerb(std::string_view type) {
  if (type.substr(0, kPrefix.size()) != kPrefix) {
    return false;
  }
  return std::find(std::begin(kVerbs), std::end(kVerbs),
                   type.substr(kPrefix.size())) != std::end(kVerbs);
}

AgentVerbResult RunAgentBookmarkVerb(const GlobalPreferences* preferences,
                                     AgentBookmarkHost* host,
                                     std::string_view type,
                                     std::string_view payload_json,
                                     std::string* resolved) {
  if (const std::optional<AgentErrorCode> refusal =
          AgentUserSpaceOperationsRefusal(preferences)) {
    return AgentVerbResult::Fail(*refusal);
  }
  if (!IsAgentBookmarkVerb(type)) {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
  }
  const AgentBookmarkPayload payload = ReadAgentBookmarkPayload(payload_json);
  const std::string_view verb = type.substr(kPrefix.size());
  const bool list = verb == "list";
  const bool folder = verb == "addFolder";
  const bool add = verb == "add" || folder;
  // The payload's own fields before the store, for every verb but list
  // (MM:1413-1414, :1443-1446, :1474-1475, :1501-1502, :1531-1532).
  const bool payload_ok =
      list || (payload.is_object &&
               (folder ? payload.title && !TrimSpaces(*payload.title).empty()
                : add  ? payload.url && !payload.url->empty()
                       : payload.guid.has_value()));
  if (!payload_ok) {
    return Invalid();
  }
  BookmarkStore* store = host ? host->AgentBookmarkStore() : nullptr;
  if (!store || !store->Usable()) {
    return Refuse("no_account");  // MM:1366-1368 and the others.
  }
  if (list) {
    AgentVerbResult error;
    const std::optional<Scope> scope =
        ResolveScope(host, store, payload.space_id, &error);
    if (!scope) {
      return error;
    }
    if (resolved) {
      *resolved = scope->space_id;
    }
    return AgentVerbResult::Ok(AgentBookmarkListJson(
        scope->space_id, scope->profile_id, scope->nodes));
  }
  if (add) {
    return Add(host, store, payload, folder, resolved);
  }
  if (verb == "remove") {
    return Remove(host, store, payload);
  }
  return verb == "update" ? Update(host, store, payload)
                          : Move(host, store, payload);
}

}  // namespace phi_client
