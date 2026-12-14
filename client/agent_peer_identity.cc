// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_peer_identity.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "base/strings/string_number_conversions.h"

namespace phi_client {

namespace {

// Mac's bound on every walk (AgentPeerIdentity.swift:1693).
constexpr int kMaxHops = 32;

// Tools that only carry an agent's work (Mac passthroughNames, :515-520).
constexpr std::array<std::string_view, 30> kPassthrough = {
    "node", "deno",    "bun",  "npm",   "npx",     "pnpm", "yarn", "corepack",
    "tsx",  "ts-node", "uv",   "uvx",   "python",  "ruby", "perl", "php",
    "sh",   "bash",    "zsh",  "fish",  "dash",    "ksh",  "csh",  "tcsh",
    "env",  "login",   "sudo", "xargs", "timeout", "curl",
};

bool Contains(std::span<const std::string_view> names, std::string_view name) {
  return std::find(names.begin(), names.end(), name) != names.end();
}

std::string_view BaseName(std::string_view path) {
  const size_t slash = path.rfind('/');
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string LowerAscii(std::string_view text) {
  std::string lower;
  for (char c : text) {
    lower.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a')
                                         : c);
  }
  return lower;
}

// "python3.11" is "python", "node18" is "node" (Mac canonicalToolName,
// :537-543).
std::string CanonicalToolName(std::string_view name) {
  const std::string lower = LowerAscii(name);
  size_t end = lower.size();
  while (end > 0 && ((lower[end - 1] >= '0' && lower[end - 1] <= '9') ||
                     lower[end - 1] == '.')) {
    --end;
  }
  return end == 0 ? lower : lower.substr(0, end);
}

// Mac isPassthroughName (:545-555), with Homebrew's "g" prefix.
bool IsPassthrough(std::string_view name) {
  const std::string canonical = CanonicalToolName(name);
  if (Contains(kPassthrough, canonical)) {
    return true;
  }
  return canonical.starts_with("g") &&
         Contains(kPassthrough, std::string_view(canonical).substr(1));
}

// Interpreters that run a script as their first real argument (Mac
// scriptInterpreters, :527-530).
constexpr std::array<std::string_view, 11> kScriptInterpreters = {
    "node", "deno", "bun", "tsx", "ts-node", "python",
    "ruby", "perl", "php", "uv",  "uvx",
};

bool IsScriptInterpreter(std::string_view name) {
  return Contains(kScriptInterpreters, CanonicalToolName(name));
}

// The nearest process from `peer` up that is not a passthrough, else `peer`
// itself (Mac responsiblePID, :1688-1721; an unreadable executable is passed
// over, and init is never looked at). The .app and helper-bundle rules are
// macOS's own.
pid_t ResponsiblePid(pid_t peer, const ProcessTable& table) {
  pid_t pid = peer;
  for (int hops = 0; pid > 1 && hops < kMaxHops; ++hops) {
    const std::optional<std::string> exe = table.Executable(pid);
    if (exe && !IsPassthrough(BaseName(*exe))) {
      return pid;
    }
    const std::optional<pid_t> parent = table.Parent(pid);
    if (!parent || *parent == pid) {
      break;
    }
    pid = *parent;
  }
  return peer;
}

// Mac scriptFileExtensions (:1389-1391), matched in any case.
bool HasScriptExtension(std::string_view path) {
  static constexpr std::array<std::string_view, 11> kExtensions = {
      "js", "mjs", "cjs", "ts",  "mts",   "cts",
      "py", "rb",  "pl",  "php", "bundle"};
  const std::string_view base = BaseName(path);
  const size_t dot = base.rfind('.');
  if (dot == std::string_view::npos || dot == 0) {
    return false;
  }
  return Contains(kExtensions, LowerAscii(base.substr(dot + 1)));
}

// Mac looksLikeScriptPath (:1374-1387), for an argument not on disk.
bool LooksLikeScriptPath(std::string_view argument) {
  if (argument.empty()) {
    return false;
  }
  if (HasScriptExtension(argument)) {
    return true;
  }
  return argument.find('/') != std::string_view::npos &&
         argument.find_first_of(" \t\n\r\v\f") == std::string_view::npos;
}

// The script an interpreter runs: its first non-option argument that
// exists, else the first that reads as a script path (Mac scriptArgument,
// :1357-1364). Existence is judged from the process's own working
// directory.
std::optional<std::string> ScriptArgument(pid_t pid,
                                          const std::vector<std::string>& argv,
                                          const ProcessTable& table) {
  std::optional<std::string> vanished;
  for (size_t i = 1; i < argv.size(); ++i) {
    const std::string& arg = argv[i];
    if (arg.starts_with("-")) {
      continue;
    }
    if (table.FileExists(pid, arg)) {
      return arg;
    }
    if (!vanished && LooksLikeScriptPath(arg)) {
      vanished = arg;
    }
  }
  return vanished;
}

// `-m`'s value when no positional argument comes before it (Mac
// moduleArgument, :1303-1312).
bool HasModuleArgument(const std::vector<std::string>& argv) {
  bool expect_module = false;
  for (size_t i = 1; i < argv.size(); ++i) {
    if (expect_module) {
      return !argv[i].empty();
    }
    if (argv[i] == "-m") {
      expect_module = true;
      continue;
    }
    if (argv[i].starts_with("-")) {
      continue;
    }
    return false;
  }
  return false;
}

// An absolute path with "." and ".." folded, by its text only (no link is
// followed, nothing is read).
std::string FoldPath(std::string_view path) {
  std::vector<std::string_view> parts;
  size_t at = 0;
  while (at <= path.size()) {
    size_t end = path.find('/', at);
    if (end == std::string_view::npos) {
      end = path.size();
    }
    const std::string_view part = path.substr(at, end - at);
    if (part == "..") {
      if (!parts.empty()) {
        parts.pop_back();
      }
    } else if (!part.empty() && part != ".") {
      parts.push_back(part);
    }
    at = end + 1;
  }
  std::string folded;
  for (const std::string_view part : parts) {
    folded.push_back('/');
    folded.append(part);
  }
  return folded.empty() ? "/" : folded;
}

// `script` as a path from the root: a relative one is joined with the
// process's working directory as it is now, and "." and ".." are folded
// without reading the disk. Unchanged when the directory cannot be read.
std::string FromRoot(pid_t pid,
                     const std::string& script,
                     const ProcessTable& table) {
  if (script.starts_with("/")) {
    return script;
  }
  const std::optional<std::string> cwd = table.WorkingDirectory(pid);
  if (!cwd || !cwd->starts_with("/")) {
    return script;
  }
  return FoldPath(*cwd + "/" + script);
}

// The phi-browser skill's own scripts act for whoever drives them (Mac
// isOwnPlumbing :1330-1337, ownBrandNames :1342-1344, isOwnRunner
// :1404-1407). A relative script is taken from the process's working
// directory first (one step more than Mac, which
// matches the argument as it stands; identification only), so the runner
// started as "cd <skill>; node scripts/runner.mjs" is the skill's own.
bool IsOwnPlumbing(pid_t pid,
                   const std::vector<std::string>& argv,
                   const ProcessTable& table) {
  if (!argv.empty()) {
    const std::string_view arg0 = BaseName(argv[0]);
    if (arg0 == "phi-mirror-tailer" || arg0 == "phibrowser-cli") {
      return true;
    }
  }
  const std::optional<std::string> found = ScriptArgument(pid, argv, table);
  if (!found) {
    return false;
  }
  const std::string script = FromRoot(pid, *found, table);
  return script.find("/phi-browser/scripts/") != std::string::npos ||
         script.find("/phi-browser-skill/scripts/") != std::string::npos;
}

// Whether one interpreter process that is not the skill's own plumbing
// names an agent: by a bare argv[0] of its own, the script it runs, or the
// module it runs (Mac interpreterIdentity, :1271-1301; its phi-agent bundle
// rule is macOS's own).
bool NamesAnAgent(pid_t pid,
                  const std::string& exe,
                  const std::vector<std::string>& argv,
                  const ProcessTable& table) {
  if (argv.empty()) {
    return false;
  }
  const std::string& arg0 = argv[0];
  const std::string_view arg0_name = BaseName(arg0);
  if (arg0.find('/') == std::string::npos && !arg0_name.empty() &&
      arg0_name != BaseName(exe) && !IsScriptInterpreter(arg0_name)) {
    return true;
  }
  return ScriptArgument(pid, argv, table).has_value() ||
         HasModuleArgument(argv);
}

struct ScriptWalk {
  std::optional<pid_t> agent;
  bool own_plumbing_only = false;
};

// From `peer` up to `boundary` (exclusive; none: to init), the nearest
// interpreter that names an agent. Without a boundary, a walk that saw only
// the skill's own scripts says so (Mac scriptIdentity, :1224-1252).
ScriptWalk WalkScripts(pid_t peer,
                       std::optional<pid_t> boundary,
                       const ProcessTable& table) {
  ScriptWalk walk;
  bool saw_own = false;
  pid_t pid = peer;
  for (int hops = 0; pid > 1 && hops < kMaxHops; ++hops) {
    if (boundary && pid == *boundary) {
      break;
    }
    const std::optional<std::string> exe = table.Executable(pid);
    if (exe && IsScriptInterpreter(BaseName(*exe))) {
      if (const std::optional<std::vector<std::string>> argv =
              table.Argv(pid)) {
        if (IsOwnPlumbing(pid, *argv, table)) {
          saw_own = true;
        } else if (NamesAnAgent(pid, *exe, *argv, table)) {
          walk.agent = pid;
          return walk;
        }
      }
    }
    const std::optional<pid_t> parent = table.Parent(pid);
    if (!parent || *parent == pid) {
      break;
    }
    pid = *parent;
  }
  walk.own_plumbing_only = !boundary && saw_own;
  return walk;
}

// Pi under a launcher the walks stop on: the nearest interpreter ancestor
// branded argv[0] "pi", when the peer inherited pi's session marker (Mac
// piIdentity :1188-1197, piBrandedAncestor :1200-1211, isPiBranded
// :1464-1470).
std::optional<pid_t> PiAncestor(pid_t peer, const ProcessTable& table) {
  pid_t pid = peer;
  for (int hops = 0; pid > 1 && hops < kMaxHops; ++hops) {
    const std::optional<std::string> exe = table.Executable(pid);
    const std::optional<std::vector<std::string>> argv = table.Argv(pid);
    if (exe && IsScriptInterpreter(BaseName(*exe)) && argv && !argv->empty() &&
        (*argv)[0] == "pi") {
      return table.EnvironHas(peer, "PI_CODING_AGENT=true")
                 ? std::optional<pid_t>(pid)
                 : std::nullopt;
    }
    const std::optional<pid_t> parent = table.Parent(pid);
    if (!parent || *parent == pid) {
      break;
    }
    pid = *parent;
  }
  return std::nullopt;
}

std::string ProcPath(pid_t pid, std::string_view leaf) {
  std::string path = "/proc/" + base::NumberToString(pid) + "/";
  path.append(leaf);
  return path;
}

// A whole /proc file, read in one go; nothing when it cannot be read.
std::optional<std::string> ReadProcFile(pid_t pid, std::string_view leaf) {
  if (pid <= 0) {
    return std::nullopt;
  }
  const int fd = open(ProcPath(pid, leaf).c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return std::nullopt;
  }
  // Bounded: an environment or a command line is at most a few MiB; a
  // longer one is not read at all rather than read in part.
  constexpr size_t kMaxBytes = 8u << 20;
  std::string out;
  std::array<char, 4096> chunk = {};
  ssize_t got = 0;
  while (out.size() <= kMaxBytes &&
         ((got = read(fd, chunk.data(), chunk.size())) > 0 ||
          (got < 0 && errno == EINTR))) {
    if (got > 0) {
      out.append(chunk.data(), static_cast<size_t>(got));
    }
  }
  close(fd);
  if (got < 0 || out.size() > kMaxBytes) {
    return std::nullopt;
  }
  return out;
}

std::vector<std::string> SplitNul(std::string_view data) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < data.size()) {
    size_t end = data.find('\0', at);
    if (end == std::string_view::npos) {
      end = data.size();
    }
    out.emplace_back(data.substr(at, end - at));
    at = end + 1;
  }
  return out;
}

}  // namespace

std::optional<pid_t> ProcProcessTable::Parent(pid_t pid) const {
  // "pid (comm) state ppid ...": comm may hold spaces and parentheses, so
  // the fields are counted after the last ')'.
  const std::optional<std::string> stat = ReadProcFile(pid, "stat");
  if (!stat) {
    return std::nullopt;
  }
  const size_t close_paren = stat->rfind(')');
  if (close_paren == std::string::npos) {
    return std::nullopt;
  }
  // " S 1234 ...": the state, then the parent.
  const std::string_view rest = std::string_view(*stat).substr(close_paren + 1);
  const size_t state = rest.find_first_not_of(' ');
  if (state == std::string_view::npos) {
    return std::nullopt;
  }
  const size_t digits = rest.find_first_not_of(' ', state + 1);
  if (digits == std::string_view::npos) {
    return std::nullopt;
  }
  pid_t parent = -1;
  const auto [end, error] =
      std::from_chars(rest.data() + digits, rest.data() + rest.size(), parent);
  if (error != std::errc() || parent < 0 ||
      (end != rest.data() + rest.size() && *end != ' ')) {
    return std::nullopt;
  }
  return parent;
}

std::optional<std::string> ProcProcessTable::Executable(pid_t pid) const {
  if (pid <= 0) {
    return std::nullopt;
  }
  std::array<char, 4096> path = {};
  const ssize_t got =
      readlink(ProcPath(pid, "exe").c_str(), path.data(), path.size());
  if (got <= 0 || static_cast<size_t>(got) >= path.size()) {
    return std::nullopt;
  }
  std::string exe(path.data(), static_cast<size_t>(got));
  // A binary replaced on disk still names what was run (Mac reads the
  // recorded path for the same reason, :1443-1450).
  constexpr std::string_view kDeleted = " (deleted)";
  if (exe.ends_with(kDeleted)) {
    exe.resize(exe.size() - kDeleted.size());
  }
  return exe;
}

std::optional<std::vector<std::string>> ProcProcessTable::Argv(
    pid_t pid) const {
  const std::optional<std::string> cmdline = ReadProcFile(pid, "cmdline");
  if (!cmdline || cmdline->empty()) {
    return std::nullopt;  // Gone, or a kernel thread.
  }
  return SplitNul(*cmdline);
}

bool ProcProcessTable::EnvironHas(pid_t pid, std::string_view entry) const {
  const std::optional<std::string> environ = ReadProcFile(pid, "environ");
  if (!environ) {
    return false;
  }
  for (const std::string& e : SplitNul(*environ)) {
    if (e == entry) {
      return true;
    }
  }
  return false;
}

std::optional<std::string> ProcProcessTable::WorkingDirectory(pid_t pid) const {
  if (pid <= 0) {
    return std::nullopt;
  }
  // The link's text only: readlink does not reach the directory's file
  // system.
  std::array<char, 4096> path = {};
  const ssize_t got =
      readlink(ProcPath(pid, "cwd").c_str(), path.data(), path.size());
  if (got <= 0 || static_cast<size_t>(got) >= path.size()) {
    return std::nullopt;
  }
  return std::string(path.data(), static_cast<size_t>(got));
}

bool ProcProcessTable::FileExists(pid_t pid, std::string_view path) const {
  if (path.empty() || pid <= 0) {
    return false;
  }
  const std::string resolved = path.starts_with("/")
                                   ? std::string(path)
                                   : ProcPath(pid, "cwd/") + std::string(path);
  struct stat info = {};
  return stat(resolved.c_str(), &info) == 0;
}

std::optional<pid_t> ResolveAgentPid(pid_t peer, const ProcessTable& table) {
  if (peer <= 0) {
    return std::nullopt;
  }
  // Mac resolve(pid:), :1132-1170.
  const pid_t responsible = ResponsiblePid(peer, table);
  const std::optional<std::string> exe = table.Executable(responsible);
  const bool responsible_is_interpreter =
      exe && IsScriptInterpreter(BaseName(*exe));
  const ScriptWalk walk = WalkScripts(peer,
                                      responsible_is_interpreter
                                          ? std::nullopt
                                          : std::optional<pid_t>(responsible),
                                      table);
  if (walk.agent) {
    return walk.agent;
  }
  if (walk.own_plumbing_only) {
    return std::nullopt;
  }
  if (const std::optional<pid_t> pi = PiAncestor(peer, table)) {
    return pi;
  }
  return responsible;
}

}  // namespace phi_client
