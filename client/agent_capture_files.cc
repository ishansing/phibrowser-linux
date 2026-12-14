// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_capture_files.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/agent_socket_files.h"

namespace phi_client {

namespace {

constexpr std::string_view kPrefix = "window-";
constexpr std::string_view kSuffix = ".png";
constexpr size_t kRandomBytes = 16;

// RememberAgentCapturesForExit's directory, "" for none.
char g_exit_directory[4096] = {};

bool RandomBytes(uint8_t* data, size_t size) {
  size_t done = 0;
  while (done < size) {
    const ssize_t got = getrandom(data + done, size - done, 0);
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got <= 0) {
      return false;
    }
    done += static_cast<size_t>(got);
  }
  return true;
}

bool WriteAll(int fd, std::string_view data) {
  while (!data.empty()) {
    const ssize_t wrote = write(fd, data.data(), data.size());
    if (wrote < 0 && errno == EINTR) {
      continue;
    }
    if (wrote <= 0) {
      return false;
    }
    data.remove_prefix(static_cast<size_t>(wrote));
  }
  return true;
}

bool IsCaptureName(std::string_view name) {
  return name.size() == kPrefix.size() + kRandomBytes * 2 + kSuffix.size() &&
         name.substr(0, kPrefix.size()) == kPrefix &&
         name.substr(name.size() - kSuffix.size()) == kSuffix;
}

}  // namespace

std::string ResolveAgentCaptureDirectory(std::string_view user_data_dir,
                                         std::string_view xdg_runtime_dir,
                                         uid_t uid) {
  // The channel's rule (ResolveAgentSocketPaths), with another name.
  const std::string hash = AgentDirectoryHash(user_data_dir);
  if (!xdg_runtime_dir.empty() && xdg_runtime_dir.front() == '/') {
    return std::string(xdg_runtime_dir) + "/phi-capture." + hash;
  }
  return "/tmp/phi-capture-" + base::NumberToString(uid) + "." + hash;
}

std::optional<std::string> WriteAgentCapture(const std::string& directory,
                                             uid_t owner,
                                             std::string_view png) {
  // Checked on every write: the directory may have been removed (a /tmp
  // cleaner) or replaced since the last one.
  if (!PrepareSocketDirectory(directory, owner)) {
    return std::nullopt;
  }
  std::array<uint8_t, kRandomBytes> random = {};
  if (!RandomBytes(random.data(), random.size())) {
    return std::nullopt;
  }
  std::string name(kPrefix);
  name.append(base::HexEncodeLower(random));
  name.append(kSuffix);
  std::string path = directory + "/" + name;
  const int fd = open(
      path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0) {
    return std::nullopt;
  }
  // The umask can only take bits away; this makes the mode exact.
  const bool ok = fchmod(fd, 0600) == 0 && WriteAll(fd, png);
  if (close(fd) != 0 || !ok) {
    unlink(path.c_str());
    return std::nullopt;
  }
  return path;
}

void ClearAgentCaptures(const std::string& directory) {
  DIR* dir = opendir(directory.c_str());
  if (!dir) {
    return;
  }
  std::vector<std::string> names;
  while (const dirent* entry = readdir(dir)) {
    if (IsCaptureName(entry->d_name)) {
      names.emplace_back(entry->d_name);
    }
  }
  closedir(dir);
  for (const std::string& name : names) {
    // unlink never follows a link: a link of that name goes, not its target.
    std::string path = directory;
    path.append("/").append(name);
    unlink(path.c_str());
  }
}

void RemoveAgentCaptures(const std::string& directory) {
  ClearAgentCaptures(directory);
  rmdir(directory.c_str());
}

void RememberAgentCapturesForExit(const std::string& directory) {
  if (directory.size() >= sizeof(g_exit_directory)) {
    g_exit_directory[0] = '\0';
    return;
  }
  directory.copy(g_exit_directory, directory.size());
  g_exit_directory[directory.size()] = '\0';
}

void RemoveRememberedAgentCaptures() {
  if (g_exit_directory[0] != '\0') {
    RemoveAgentCaptures(g_exit_directory);
  }
}

std::optional<std::string> ReadAgentPagePicture(const std::string& path,
                                                size_t max_bytes) {
  if (path.empty() || path.front() != '/') {
    return std::nullopt;
  }
  const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return std::nullopt;
  }
  struct stat st = {};
  std::optional<std::string> bytes;
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 0 &&
      static_cast<uint64_t>(st.st_size) <= max_bytes) {
    std::string data(static_cast<size_t>(st.st_size), '\0');
    size_t done = 0;
    while (done < data.size()) {
      const ssize_t got = read(fd, data.data() + done, data.size() - done);
      if (got < 0 && errno == EINTR) {
        continue;
      }
      if (got <= 0) {
        break;
      }
      done += static_cast<size_t>(got);
    }
    // A file that shrank meanwhile is what was read; one that grew is not
    // read past the size it had.
    data.resize(done);
    bytes = std::move(data);
  }
  close(fd);
  return bytes;
}

}  // namespace phi_client
