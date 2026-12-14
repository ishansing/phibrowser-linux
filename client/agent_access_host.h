// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_ACCESS_HOST_H_
#define CLIENT_AGENT_ACCESS_HOST_H_

#include <sys/types.h>

#include <cstdint>
#include <functional>
#include <string>

namespace phi_client {

// A connection that passed the socket's owner and the launch token while
// "Allow agents to control Phi" is off (Windows
// AuthorizeAgentPeerOnUi, phi_control_dispatcher.cc:335-441).
struct AgentAccessRequest {
  // Which wait this is; WithdrawAgentAccess names it.
  uint64_t id = 0;
  // The connecting process (SO_PEERCRED) and its executable
  // (/proc/<pid>/exe), "" when it could not be read. For the user's eyes
  // only: a path names nothing (Windows phi_control_dispatcher.cc:338-346).
  pid_t pid = 0;
  std::string program;
};

enum class AgentAccessAnswer {
  // The user pressed Allow; the switch is on.
  kAllowed,
  // The user said no (Deny, Enter, Escape, the window closed): every later
  // connection is refused without a question until the switch is touched.
  kDenied,
  // Nobody was asked or nobody answered (no Phi window, the dialog could not
  // open, the overlay page reloaded, the request was withdrawn): refused,
  // nothing remembered.
  kRefused,
};

// The UI thread's half of the question. Everything on the UI
// thread.
class AgentAccessHost {
 public:
  using Reply = std::function<void(AgentAccessAnswer answer)>;

  virtual ~AgentAccessHost() = default;

  // Asks the user whether `request` may come in, or adds it to the question
  // already open. `reply` is called exactly once, now or later, also after
  // WithdrawAgentAccess (then with kRefused).
  virtual void AskAgentAccess(const AgentAccessRequest& request,
                              Reply reply) = 0;
  // The request's connection went away or ran out of time: it no longer
  // waits. The question closes when nobody waits for it any more.
  virtual void WithdrawAgentAccess(uint64_t id) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_ACCESS_HOST_H_
