// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_socket_files.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#include "base/strings/string_number_conversions.h"

namespace phi_client {

namespace {

constexpr int kListenBacklog = 16;  // Mac listen(fd, 16), :279.

bool WriteAll(int fd, const std::string& data) {
  size_t done = 0;
  while (done < data.size()) {
    const ssize_t wrote = write(fd, data.data() + done, data.size() - done);
    if (wrote < 0 && errno == EINTR) {
      continue;
    }
    if (wrote <= 0) {
      return false;
    }
    done += static_cast<size_t>(wrote);
  }
  return true;
}

}  // namespace

std::string AgentDirectoryHash(std::string_view user_data_dir) {
  uint32_t hash = 0x811C9DC5u;
  for (char c : user_data_dir) {
    hash = (hash ^ static_cast<uint8_t>(c)) * 0x01000193u;
  }
  std::array<char, 9> text = {};
  std::snprintf(text.data(), text.size(), "%08x", hash);
  return text.data();
}

std::optional<AgentSocketPaths> ResolveAgentSocketPaths(
    std::string_view user_data_dir,
    std::string_view xdg_runtime_dir,
    uid_t uid) {
  const std::string hash = AgentDirectoryHash(user_data_dir);
  AgentSocketPaths paths;
  if (!xdg_runtime_dir.empty() && xdg_runtime_dir.front() == '/') {
    paths.directory = std::string(xdg_runtime_dir) + "/phi-cdp." + hash;
  } else {
    paths.directory = "/tmp/phi-cdp-" + base::NumberToString(uid) + "." + hash;
  }
  paths.socket = paths.directory + "/agent.sock";
  paths.pointer = std::string(user_data_dir) + "/CDPAgentSocket";
  if (paths.socket.size() >= sizeof(sockaddr_un::sun_path)) {
    std::fprintf(stderr, "[PhiAgent] socket path too long; no agent channel\n");
    return std::nullopt;
  }
  return paths;
}

bool PrepareSocketDirectory(const std::string& directory, uid_t owner) {
  if (mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
    std::fprintf(stderr, "[PhiAgent] cannot make the socket directory: %s\n",
                 std::strerror(errno));
    return false;
  }
  // Whether new or old, the directory is checked the same way: someone may
  // have put a link or their own directory there first.
  struct stat st = {};
  if (lstat(directory.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) ||
      st.st_uid != owner) {
    std::fprintf(stderr,
                 "[PhiAgent] the socket directory is not the user's own "
                 "directory; no agent channel\n");
    return false;
  }
  if ((st.st_mode & 07777) != 0700 && chmod(directory.c_str(), 0700) != 0) {
    return false;
  }
  return true;
}

int ListenAgentSocket(const std::string& path) {
  sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  if (path.size() >= sizeof(address.sun_path)) {
    return -1;
  }
  path.copy(address.sun_path, path.size());
  unlink(path.c_str());  // A stale socket of an earlier run.
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) {
    return -1;
  }
  if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) !=
          0 ||
      chmod(path.c_str(), 0600) != 0 || listen(fd, kListenBacklog) != 0) {
    std::fprintf(stderr, "[PhiAgent] cannot listen: %s\n",
                 std::strerror(errno));
    close(fd);
    unlink(path.c_str());
    return -1;
  }
  return fd;
}

bool WritePointerFile(const std::string& pointer,
                      const std::string& socket,
                      const std::string& token) {
  unlink(pointer.c_str());
  const int fd =
      open(pointer.c_str(),
           O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0) {
    std::fprintf(stderr, "[PhiAgent] cannot write the pointer file: %s\n",
                 std::strerror(errno));
    return false;
  }
  // The umask can only take bits away; this makes the mode exact.
  const bool ok =
      fchmod(fd, 0600) == 0 && WriteAll(fd, socket + "\n" + token + "\n");
  close(fd);
  if (!ok) {
    unlink(pointer.c_str());
  }
  return ok;
}

void RemoveAgentSocketFiles(const AgentSocketPaths& paths) {
  unlink(paths.pointer.c_str());
  unlink(paths.socket.c_str());
  rmdir(paths.directory.c_str());
}

}  // namespace phi_client
