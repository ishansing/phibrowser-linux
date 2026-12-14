// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_PEER_IDENTITY_H_
#define CLIENT_AGENT_PEER_IDENTITY_H_

#include <sys/types.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// Which process is the agent behind an agent-channel connection: Mac's
// ancestry walk (phibrowser-mac AgentPeerIdentity.swift resolve(pid:),
// :1132-1170), reduced to the pid it yields and read from /proc. The walk
// starts at the pid the kernel gave for the socket (SO_PEERCRED) and climbs
// by the kernel's parent links; nothing the peer sends is read. It names an
// agent for the peer and the user, nothing more: it authorizes nothing (Mac
// :10-19, "an identification aid, not a security boundary").

// What the walk reads of one process. Every answer may be missing: the
// process is gone, or is another user's.
class ProcessTable {
 public:
  virtual ~ProcessTable() = default;
  virtual std::optional<pid_t> Parent(pid_t pid) const = 0;
  // The executable's path.
  virtual std::optional<std::string> Executable(pid_t pid) const = 0;
  virtual std::optional<std::vector<std::string>> Argv(pid_t pid) const = 0;
  // Whether the process's exec-time environment holds `entry` ("K=V").
  virtual bool EnvironHas(pid_t pid, std::string_view entry) const = 0;
  // The process's working directory as it is now (it may have changed since
  // the process started).
  virtual std::optional<std::string> WorkingDirectory(pid_t pid) const = 0;
  // Whether `path` names a file, a relative one from the process's working
  // directory.
  virtual bool FileExists(pid_t pid, std::string_view path) const = 0;
};

// The table as /proc shows it: stat, exe, cmdline, environ, cwd.
class ProcProcessTable final : public ProcessTable {
 public:
  std::optional<pid_t> Parent(pid_t pid) const override;
  std::optional<std::string> Executable(pid_t pid) const override;
  std::optional<std::vector<std::string>> Argv(pid_t pid) const override;
  bool EnvironHas(pid_t pid, std::string_view entry) const override;
  std::optional<std::string> WorkingDirectory(pid_t pid) const override;
  bool FileExists(pid_t pid, std::string_view path) const override;
};

// The agent process of the connection whose peer is `peer`, or nothing when
// the walk finds none (only the skill's own scripts up to init, as Mac's
// unresolvedOwnPlumbing, :134-139) or `peer` is not a pid. It reads a few
// /proc files per ancestor (at most 32) and stats the script paths the
// ancestors' command lines name; the calling thread waits for all of it.
std::optional<pid_t> ResolveAgentPid(pid_t peer, const ProcessTable& table);

}  // namespace phi_client

#endif  // CLIENT_AGENT_PEER_IDENTITY_H_
