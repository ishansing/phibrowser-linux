// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_SOCKET_FILES_H_
#define CLIENT_AGENT_SOCKET_FILES_H_

#include <sys/types.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// Where the agent control channel listens and how an agent finds it, and
// the file operations around both. UI thread (the channel's Start and Stop).

struct AgentSocketPaths {
  std::string directory;  // 0700, the user's own.
  std::string socket;     // <directory>/agent.sock, 0600.
  std::string pointer;    // <user data dir>/CDPAgentSocket, 0600.
};

// A stable hash of the user data directory (32-bit FNV-1a, eight hex
// digits; Mac AgentCDPListener.swift:990-994), so two Phi instances with
// different data directories never share or unlink each other's socket
// (the comment at :1001-1003).
std::string AgentDirectoryHash(std::string_view user_data_dir);

// $XDG_RUNTIME_DIR/phi-cdp.<hash>/agent.sock, or without an absolute
// XDG_RUNTIME_DIR /tmp/phi-cdp-<uid>.<hash>/agent.sock (Mac's form,
// :999-1016). nullopt when the socket path does not fit sun_path.
std::optional<AgentSocketPaths> ResolveAgentSocketPaths(
    std::string_view user_data_dir,
    std::string_view xdg_runtime_dir,
    uid_t uid);

// Makes `directory` (its parent must exist) a 0700 directory owned by
// `owner`. An existing one must be a real directory (lstat: a symbolic link
// is refused) owned by `owner`; its mode is then set to 0700. False, and
// nothing is served, otherwise (Mac :1018-1040).
bool PrepareSocketDirectory(const std::string& directory, uid_t owner);

// A listening, non-blocking, close-on-exec Unix stream socket at `path`,
// mode 0600, after removing whatever an earlier run left there (Mac :265).
// -1 on failure, with nothing left at `path`.
int ListenAgentSocket(const std::string& path);

// Writes the pointer file: line 1 the socket path, line 2 the token
// (Windows phi_control_server.cc:815-850). Always a new file of mode 0600:
// an existing file or link is removed first, never written through (a
// leftover would keep its old mode, :825-828).
bool WritePointerFile(const std::string& pointer,
                      const std::string& socket,
                      const std::string& token);

// Removes the pointer file, the socket and its directory; each may already
// be gone.
void RemoveAgentSocketFiles(const AgentSocketPaths& paths);

}  // namespace phi_client

#endif  // CLIENT_AGENT_SOCKET_FILES_H_
