// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_USER_SPACE_OPEN_H_
#define CLIENT_AGENT_USER_SPACE_OPEN_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "client/agent_task_host.h"
#include "client/agent_user_space_open_json.h"
#include "client/agent_verbs.h"

namespace phi_client {

// agentSpace.spaces.openTab and agentSpace.spaces.activate: an agent opens a
// tab in one of the user's Spaces, or brings a Space to the front of the user's
// window, while "Allow agents to operate your Spaces" is on. Mac
// AgentSpaceRouter+Management.swift:344-452. UI thread.

// What the two verbs ask of the Phi windows: the shell controller.
class UserSpaceWindows {
 public:
  enum class SpaceKind {
    kUnknown,    // No such Space.
    kUser,       // A stored Space of the user.
    kAgent,      // An agent task's Space.
    kIncognito,  // An Incognito Space.
  };
  using Opened = std::function<void(int64_t browser, bool fresh)>;

  virtual ~UserSpaceWindows() = default;
  virtual SpaceKind KindOfSpace(const std::string& space_id) const = 0;
  // The Browser of the user Space `space_id` in a normal Phi window (Mac
  // spaceWindow, AgentSpaceRouter+Management.swift:889-903): with `window`
  // set, that Browser when it is one, else 0; otherwise the one in the Phi
  // window used last, else any. 0 for none.
  virtual int64_t UserSpaceBrowser(const std::string& space_id,
                                   std::optional<int64_t> window) const = 0;
  // Gives the user Space `space_id`, which has no Browser, one (Mac
  // SpaceManager.openWindow(forSpaceId:activate:), SpaceManager.swift:
  // 6081-6156): `activate` switches the Phi window used last to the Space,
  // otherwise its Browser waits there unshown; with no normal Phi window a
  // new one opens, shown with the keyboard only for `activate`. `done` once,
  // from a later task: the Browser and whether it was made fresh (false: a
  // parked window rebuilt), or 0 when none comes.
  virtual void OpenUserSpaceBrowser(const std::string& space_id,
                                    bool activate,
                                    Opened done) = 0;
  // Whether any normal Phi window is open (Mac keySlot ?? slots.first).
  virtual bool HasUserWindow() const = 0;
  // Switches the Phi window used last to the Space (Mac
  // activateInFocusedWindow, SpaceManager.swift:6026-6046).
  virtual void ActivateUserSpace(const std::string& space_id) = 0;
};

// What the two verbs ask of the framework and the settings.
class UserSpaceTabs {
 public:
  virtual ~UserSpaceTabs() = default;
  // agent_user_space.h AgentUserSpaceOperationsRefusal, read now.
  virtual std::optional<AgentErrorCode> UserSpaceRefusal() = 0;
  // PhiFramework::SetAgentDriveContext (phi_framework_api.h:1773-1811); ""
  // ends it.
  virtual void SetAgentDriveContext(const std::string& tag) = 0;
  // PhiFramework::OpenTabBypassingSpaceRouting (:1292-1298): a foreground
  // tab.
  virtual void OpenTabBypassingRouting(int64_t browser,
                                       const std::string& url) = 0;
  // The active tab of `browser` (PhiFramework::Snapshot, a read); -1 for
  // none.
  virtual int32_t ActiveTab(int64_t browser) = 0;
  // PhiFramework::ActivateTabById (:1665).
  virtual bool ActivateTab(int64_t browser, int32_t tab) = 0;
};

// Mac's default for `activate` on spaces.openTab (AgentSpaceRouter+
// Management.swift:368; Windows phi_verbs_spaces.cc the same): the tab is
// opened for the user to see. A different choice is a change of this
// constant.
inline constexpr bool kOpenTabActivatesByDefault = true;

class AgentUserSpaceOpen {
 public:
  explicit AgentUserSpaceOpen(UserSpaceWindows& windows);
  AgentUserSpaceOpen(const AgentUserSpaceOpen&) = delete;
  AgentUserSpaceOpen& operator=(const AgentUserSpaceOpen&) = delete;

  // Null: none (every request is refused as with the switch off).
  void set_tabs(UserSpaceTabs* tabs) { tabs_ = tabs; }
  // Told, before the answer, of the user Space a spaces.openTab named for
  // the agent's debugging scope: one that had a Browser when
  // the request came (Windows' scope is valid only then,
  // phi_control_dispatcher.cc:929-941, :1013-1015). Empty: nobody.
  using Named =
      std::function<void(const AgentPrincipal& principal, const std::string&)>;
  void set_named(Named named) { named_ = std::move(named); }

  // Whether `type` is one of the two verbs.
  static bool Handles(std::string_view type);
  // Answers one of them; `reply` once, now or later.
  void Run(const AgentPrincipal& principal,
           const std::string& type,
           const std::string& payload_json,
           const AgentTaskHost::Reply& reply);

 private:
  void OpenTab(const AgentPrincipal& principal,
               const std::string& payload_json,
               const AgentTaskHost::Reply& reply);
  void Activate(const AgentPrincipal& principal,
                const std::string& payload_json,
                const AgentTaskHost::Reply& reply);
  // Opens `url` in `browser` under the connection's drive context.
  void OpenTabIn(const AgentPrincipal& principal,
                 int64_t browser,
                 const std::string& url,
                 bool activate);

  UserSpaceWindows& windows_;
  UserSpaceTabs* tabs_ = nullptr;
  Named named_;
};

// The drive context's tag for a connection (a number of the connection).
std::string AgentDriveTag(const AgentPrincipal& principal);

// The drive context for the span of one framework call (Windows
// AgentDriveContext, phi_control_dispatcher.cc:646-679): set on
// construction, ended when it goes, whichever way the caller leaves.
class AgentDriveContext {
 public:
  AgentDriveContext(UserSpaceTabs& tabs, const std::string& tag) : tabs_(tabs) {
    tabs_.SetAgentDriveContext(tag);
  }
  ~AgentDriveContext() { tabs_.SetAgentDriveContext(""); }
  AgentDriveContext(const AgentDriveContext&) = delete;
  AgentDriveContext& operator=(const AgentDriveContext&) = delete;

 private:
  UserSpaceTabs& tabs_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_USER_SPACE_OPEN_H_
