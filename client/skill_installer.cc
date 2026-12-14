// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/skill_installer.h"

#include <ftw.h>
#include <linux/limits.h>
#include <pwd.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "client/i18n.h"

namespace phi_client {

namespace {

constexpr char kLinkName[] = "phi-browser";
constexpr char kBundledName[] = "phi-browser-skill";

// Mac DeveloperSettingsView.swift:633-680 (skillTargets) and Windows
// phi_skill_installer.cc:35-53, in that order. Grok Bot (the desktop app) has
// no folder of its own and reads the common folder, so its row links that
// folder: one link serves it and "Common agents", and both tick together
// (Mac :649-654).
constexpr std::array<SkillTarget, 14> kTargets = {{
    {"claude", "Claude Code", ".claude/skills", "agent-claude"},
    {"codex", "Codex", ".codex/skills", "agent-openai"},
    {"cursor", "Cursor", ".cursor/skills", "agent-cursor"},
    {"hermes", "Hermes", ".hermes/skills", "agent-hermes"},
    {"openclaw", "OpenClaw", ".openclaw/skills", "agent-openclaw"},
    {"pi", "Pi", ".pi/agent/skills", "agent-pi"},
    {"grok", "Grok Build", ".grok/skills", "agent-grok"},
    {"grokbot", "Grok Bot", ".agents/skills", "agent-grokbot"},
    {"antigravity", "Antigravity", ".gemini/skills", "agent-antigravity"},
    {"copilot", "GitHub Copilot", ".copilot/skills", "agent-copilot"},
    // Fixed as on Mac and Windows; XDG_CONFIG_HOME is not read.
    {"opencode", "OpenCode", ".config/opencode/skills", "agent-opencode"},
    {"qwen", "Qwen Code", ".qwen/skills", "agent-qwen"},
    {"codebuddy", "CodeBuddy", ".codebuddy/skills", "agent-codebuddy"},
    // Mac's agent-generic is not used: it is cut from an Apple SF Symbol.
    // The page draws its own terminal glyph.
    {"agents", "Common agents", ".agents/skills"},
}};

// Windows settings.developer.skillInstall.linkError ("Couldn't link {0}:
// {1}", strings-source.json:6682-6684): Mac shows the system's own sentence,
// which names the file; strerror does not.
std::string LinkError(const std::string& path, int error) {
  return i18n::Tf("linux.skillInstall.linkError", {path, std::strerror(error)});
}

bool IsDirectory(const std::string& path) {
  struct stat st = {};
  return !path.empty() && stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// `path` with "." and ".." and repeated slashes taken out, without asking
// the file system (Mac standardizedFileURL). `path` is absolute.
std::string Standardized(const std::string& path) {
  std::vector<std::string> parts;
  size_t at = 0;
  while (at <= path.size()) {
    size_t end = path.find('/', at);
    if (end == std::string::npos) {
      end = path.size();
    }
    const std::string part = path.substr(at, end - at);
    if (part == "..") {
      if (!parts.empty()) {
        parts.pop_back();
      }
    } else if (!part.empty() && part != ".") {
      parts.push_back(part);
    }
    at = end + 1;
  }
  std::string out;
  for (const std::string& part : parts) {
    out += "/" + part;
  }
  return out.empty() ? "/" : out;
}

// The target of the symbolic link at `link`, read one level and made
// absolute against the link's folder; "" when `link` is not a link.
std::string LinkDestination(const std::string& link) {
  char target[PATH_MAX] = {};
  const ssize_t length = readlink(link.c_str(), target, sizeof(target) - 1);
  if (length <= 0) {
    return std::string();
  }
  const std::string dest(target, static_cast<size_t>(length));
  return dest[0] == '/' ? dest : link.substr(0, link.rfind('/') + 1) + dest;
}

bool AbsoluteHome(const std::string& home) {
  return !home.empty() && home[0] == '/';
}

// mkdir -p. 0 or the errno of the step that failed.
int MakeDirectories(const std::string& path) {
  for (size_t at = 1; at <= path.size(); ++at) {
    if (at != path.size() && path[at] != '/') {
      continue;
    }
    const std::string part = path.substr(0, at);
    if (mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) {
      return errno;
    }
  }
  return IsDirectory(path) ? 0 : ENOTDIR;
}

// One entry of a tree being removed, deepest first. FTW_PHYS: a symbolic link
// is reported as itself (FTW_SL) and unlinked; nothing outside the tree is
// reached through it.
int RemoveEntry(const char* path,
                const struct stat* /*st*/,
                int type,
                struct FTW* /*ftw*/) {
  const int result = type == FTW_DP ? rmdir(path) : unlink(path);
  return result == 0 ? 0 : errno;
}

// Removes what is at `path` without following a symbolic link: a link or a
// file is unlinked, a real directory is removed with its contents. 0 or an
// errno.
int RemovePath(const std::string& path) {
  struct stat st = {};
  if (lstat(path.c_str(), &st) != 0) {
    return errno == ENOENT ? 0 : errno;
  }
  if (!S_ISDIR(st.st_mode)) {
    return unlink(path.c_str()) == 0 ? 0 : errno;
  }
  const int result =
      nftw(path.c_str(), RemoveEntry, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
  return result == 0 ? 0 : (result == -1 ? errno : result);
}

}  // namespace

std::span<const SkillTarget> SkillTargets() {
  return kTargets;
}

std::string SkillDisplayFolder(const SkillTarget& target) {
  return std::string("~/") + target.folder;
}

std::string SkillLinkPath(const std::string& home, const SkillTarget& target) {
  return home + "/" + target.folder + "/" + kLinkName;
}

bool SkillInstalled(const std::string& home,
                    const std::string& skill_dir,
                    const SkillTarget& target) {
  if (!AbsoluteHome(home) || !IsDirectory(skill_dir)) {
    return false;
  }
  // Mac isLinked (:785-793): one level of link, compared after
  // standardizing both paths; a link to a link is not ours.
  const std::string dest = LinkDestination(SkillLinkPath(home, target));
  return !dest.empty() && Standardized(dest) == Standardized(skill_dir);
}

SkillInstallResult InstallSkill(const std::string& home,
                                const std::string& skill_dir,
                                const SkillTarget& target,
                                bool replace) {
  SkillInstallResult result;
  if (!IsDirectory(skill_dir)) {
    result.error = std::string(
        i18n::T("settings.developer.skillInstall.missingResourcesError"));
    return result;
  }
  const std::string folder = home + "/" + target.folder;
  if (!AbsoluteHome(home)) {
    // HomeDirectory found none: nothing is made under "/" or the working
    // directory.
    result.error = LinkError(folder, ENOENT);
    return result;
  }
  if (const int error = MakeDirectories(folder)) {
    result.error = LinkError(folder, error);
    return result;
  }
  const std::string link = folder + "/" + kLinkName;
  struct stat st = {};
  if (lstat(link.c_str(), &st) == 0 && !S_ISLNK(st.st_mode) && !replace) {
    // A non-link is never clobbered without asking (Mac :817-820).
    result.outcome = SkillInstallResult::Outcome::kNeedsConsent;
    result.path = link;
    return result;
  }
  if (const int error = RemovePath(link)) {
    result.error = LinkError(link, error);
    return result;
  }
  if (symlink(skill_dir.c_str(), link.c_str()) != 0) {
    result.error = LinkError(link, errno);
    return result;
  }
  result.outcome = SkillInstallResult::Outcome::kInstalled;
  return result;
}

std::string HomeDirectory(const char* env_home) {
  if (env_home && env_home[0] == '/') {
    return env_home;
  }
  std::vector<char> buffer(16384);
  struct passwd entry = {};
  struct passwd* found = nullptr;
  if (getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found) != 0 ||
      !found || !found->pw_dir) {
    return std::string();
  }
  return found->pw_dir;
}

std::string BundledSkillDirectory() {
  return BesideExecutable(kBundledName);
}

std::string BesideExecutable(const std::string& name) {
  char exe[PATH_MAX] = {};
  const ssize_t length = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (length <= 0) {
    return std::string();
  }
  const std::string path(exe, static_cast<size_t>(length));
  const size_t slash = path.rfind('/');
  return slash == std::string::npos ? std::string()
                                    : path.substr(0, slash + 1) + name;
}

}  // namespace phi_client
