// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_peer_identity.h"

#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <filesystem>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// A process table the test writes. A process not in it is gone.
class FakeTable final : public ProcessTable {
 public:
  struct Process {
    pid_t parent = 1;
    std::optional<std::string> exe;  // Missing: another user's process.
    std::vector<std::string> argv;
    std::vector<std::string> environ;
  };

  void Add(pid_t pid, Process process) { table_[pid] = std::move(process); }
  void Remove(pid_t pid) { table_.erase(pid); }
  void AddFile(std::string path) { files_.insert(std::move(path)); }
  // A working directory; a process without one has none readable.
  void SetCwd(pid_t pid, std::string cwd) { cwds_[pid] = std::move(cwd); }

  std::optional<pid_t> Parent(pid_t pid) const override {
    const auto it = table_.find(pid);
    return it == table_.end() ? std::nullopt
                              : std::optional<pid_t>(it->second.parent);
  }
  std::optional<std::string> Executable(pid_t pid) const override {
    const auto it = table_.find(pid);
    return it == table_.end() ? std::nullopt : it->second.exe;
  }
  std::optional<std::vector<std::string>> Argv(pid_t pid) const override {
    const auto it = table_.find(pid);
    return it == table_.end()
               ? std::nullopt
               : std::optional<std::vector<std::string>>(it->second.argv);
  }
  bool EnvironHas(pid_t pid, std::string_view entry) const override {
    const auto it = table_.find(pid);
    if (it == table_.end()) {
      return false;
    }
    for (const std::string& e : it->second.environ) {
      if (e == entry) {
        return true;
      }
    }
    return false;
  }
  std::optional<std::string> WorkingDirectory(pid_t pid) const override {
    const auto it = cwds_.find(pid);
    return it == cwds_.end() ? std::nullopt
                             : std::optional<std::string>(it->second);
  }
  // As /proc does: a relative path from the process's working directory.
  bool FileExists(pid_t pid, std::string_view path) const override {
    std::string resolved(path);
    if (!path.starts_with("/")) {
      const std::optional<std::string> cwd = WorkingDirectory(pid);
      if (cwd) {
        resolved = *cwd + "/" + resolved;
      }
    }
    return files_.count(resolved) > 0 || files_.count(std::string(path)) > 0;
  }

 private:
  std::map<pid_t, Process> table_;
  std::set<std::string> files_;
  std::map<pid_t, std::string> cwds_;
};

constexpr char kRunner[] = "/opt/phi/phi-browser-skill/scripts/runner.mjs";

// A chain seen in a virtual machine: node runner.mjs, bash, claude, bash,
// sshd-session, sshd, systemd.
FakeTable VmChain(std::optional<std::string> claude_exe) {
  FakeTable t;
  t.AddFile(kRunner);
  t.Add(1, {0, "/usr/lib/systemd/systemd", {"/sbin/init"}, {}});
  t.Add(500, {1, std::nullopt, {"sshd: /usr/sbin/sshd -D"}, {}});
  t.Add(600, {500, "/usr/lib/openssh/sshd-session", {"sshd-session: u"}, {}});
  t.Add(700, {600, "/usr/bin/bash", {"-bash"}, {}});
  t.Add(800, {700, std::move(claude_exe), {"claude"}, {}});
  t.Add(900, {800, "/usr/bin/bash", {"/bin/bash", "-c", "node ..."}, {}});
  t.Add(1000, {900, "/usr/bin/node", {"node", kRunner}, {}});
  return t;
}

// Mac: a non-passthrough executable is the responsible process
// (AgentPeerIdentity.swift:1707-1721); the skill's runner below it is its own
// plumbing (:1330-1337) and the shell a passthrough (:515-520).
TEST(AgentPeerIdentityTest, TheAgentAboveTheRunnerAndItsShellIsFound) {
  const FakeTable t = VmChain("/home/u/.local/share/claude/versions/2.1.332");
  EXPECT_EQ(std::optional<pid_t>(800), ResolveAgentPid(1000, t));
}

// Mac: a chain of passthroughs up to init leaves the peer as the responsible
// process; the peer being an interpreter, the whole chain is searched for a
// script that names an agent, and one that finds only the skill's own runner
// resolves to no pid (AgentPeerIdentity.swift:1144-1148, :1246-1251,
// :134-139).
TEST(AgentPeerIdentityTest, AChainThatEndsAtInitResolvesNone) {
  FakeTable t;
  t.AddFile(kRunner);
  t.Add(1, {0, "/usr/lib/systemd/systemd", {"/sbin/init"}, {}});
  t.Add(40, {1, "/usr/bin/bash", {"bash"}, {}});
  t.Add(41, {40, "/usr/bin/node", {"node", kRunner}, {}});
  EXPECT_EQ(std::nullopt, ResolveAgentPid(41, t));
}

// Mac: an interpreter that renamed its argv[0] to a bare name is the agent
// (AgentPeerIdentity.swift:1285-1290), found below the responsible process:
// claude installed by npm runs as node and calls itself "claude".
TEST(AgentPeerIdentityTest, AnInterpreterThatNamedItselfIsTheAgent) {
  FakeTable t = VmChain(std::nullopt);
  t.Add(800, {700, "/usr/bin/node", {"claude"}, {}});
  EXPECT_EQ(std::optional<pid_t>(800), ResolveAgentPid(1000, t));
}

// Mac: else the script an interpreter runs names it (:1292-1295): the
// verify tool's python above the runner in a scenario, with a relative path.
TEST(AgentPeerIdentityTest, AnInterpreterRunningAScriptIsTheAgent) {
  FakeTable t;
  t.AddFile(kRunner);
  t.Add(1, {0, "/usr/lib/systemd/systemd", {"/sbin/init"}, {}});
  t.Add(10,
        {1, "/home/u/.local/share/claude/versions/2.1.332", {"claude"}, {}});
  t.Add(20, {10, "/usr/bin/zsh", {"/usr/bin/zsh", "-c", "python3 ..."}, {}});
  t.Add(30, {20, "/usr/bin/python3.12", {"python3", "tools/verify.py"}, {}});
  t.Add(40, {30, "/usr/bin/node", {"/usr/bin/node", kRunner}, {}});
  EXPECT_EQ(std::optional<pid_t>(30), ResolveAgentPid(40, t));
}

// One step more than Mac, whose isOwnRunner matches the argument as it
// stands (AgentPeerIdentity.swift:1404-1407): the runner started by a relative
// path from inside the skill directory ("cd <skill>; node scripts/runner.mjs")
// is the skill's own script, so the agent above it is found.
TEST(AgentPeerIdentityTest, ARunnerStartedByARelativePathIsTheSkillsOwn) {
  for (const char* script : {"scripts/runner.mjs", "./scripts/runner.mjs"}) {
    FakeTable t = VmChain("/home/u/.local/share/claude/versions/2.1.332");
    t.Add(1000, {900, "/usr/bin/node", {"node", script}, {}});
    t.SetCwd(1000, "/opt/phi/phi-browser-skill");
    EXPECT_EQ(std::optional<pid_t>(800), ResolveAgentPid(1000, t)) << script;
  }
  // From a sibling directory, through "..".
  FakeTable t = VmChain("/home/u/.local/share/claude/versions/2.1.332");
  t.Add(1000, {900,
               "/usr/bin/node",
               {"node", "../phi-browser-skill/scripts/runner.mjs"},
               {}});
  t.SetCwd(1000, "/opt/phi/other");
  EXPECT_EQ(std::optional<pid_t>(800), ResolveAgentPid(1000, t));
}

// A relative script that is not under a skill directory still names the
// interpreter running it (Mac :1292-1295), as do the absolute ones above.
TEST(AgentPeerIdentityTest, ARelativeScriptElsewhereNamesItsInterpreter) {
  FakeTable t = VmChain("/home/u/.local/share/claude/versions/2.1.332");
  t.AddFile("/home/u/work/scripts/runner.mjs");
  t.Add(1000, {900, "/usr/bin/node", {"node", "scripts/runner.mjs"}, {}});
  t.SetCwd(1000, "/home/u/work");
  EXPECT_EQ(std::optional<pid_t>(1000), ResolveAgentPid(1000, t));
}

// Mac: a module run names it too (:1296-1300), and the walk stops below the
// responsible process, so a launcher's own scripts above it are not looked
// at (:1144-1148).
TEST(AgentPeerIdentityTest, TheScriptWalkStopsBelowTheResponsibleProcess) {
  FakeTable t;
  t.Add(1, {0, "/usr/lib/systemd/systemd", {"/sbin/init"}, {}});
  t.Add(5, {1, "/usr/bin/python3", {"python3", "-m", "hermes_cli.main"}, {}});
  t.Add(10, {5, "/usr/bin/tmux", {"tmux"}, {}});
  t.Add(20, {10, "/usr/bin/bash", {"bash"}, {}});
  t.Add(30, {20, "/usr/bin/python3", {"python3", "-m", "agent.cli"}, {}});
  t.Add(40, {30, "/usr/bin/curl", {"curl", "--unix-socket", "s"}, {}});
  EXPECT_EQ(std::optional<pid_t>(30), ResolveAgentPid(40, t));
  t.Add(30, {20, "/usr/bin/bash", {"bash"}, {}});
  EXPECT_EQ(std::optional<pid_t>(10), ResolveAgentPid(40, t));
}

// Mac: a parent that cannot be read ends the walk there (:1745-1746): the
// runner's shell exited meanwhile, so nothing above the runner is seen.
TEST(AgentPeerIdentityTest, AProcessGoneMeanwhileEndsTheWalk) {
  FakeTable t = VmChain("/home/u/.local/share/claude/versions/2.1.332");
  t.Remove(900);
  EXPECT_EQ(std::nullopt, ResolveAgentPid(1000, t));
}

// Mac: pi above a launcher the walks stop on is found by its argv[0] brand,
// only when the peer inherited pi's marker (:1188-1197).
TEST(AgentPeerIdentityTest, PiAboveALauncherIsFoundByItsMarker) {
  FakeTable t;
  t.AddFile(kRunner);
  t.Add(1, {0, "/usr/lib/systemd/systemd", {"/sbin/init"}, {}});
  t.Add(10, {1, "/usr/bin/node", {"pi"}, {}});
  t.Add(20, {10, "/usr/local/bin/herdr", {"herdr"}, {}});
  t.Add(30, {20, "/usr/bin/bash", {"bash"}, {}});
  t.Add(40, {30, "/usr/bin/node", {"node", kRunner}, {}});
  EXPECT_EQ(std::optional<pid_t>(20), ResolveAgentPid(40, t));
  t.Add(40, {30, "/usr/bin/node", {"node", kRunner}, {"PI_CODING_AGENT=true"}});
  EXPECT_EQ(std::optional<pid_t>(10), ResolveAgentPid(40, t));
}

// Mac: no peer pid, no identity and no pid (AgentPeerIdentity.swift:564-566,
// :112-114).
TEST(AgentPeerIdentityTest, NoPidResolvesNone) {
  const FakeTable t;
  EXPECT_EQ(std::nullopt, ResolveAgentPid(0, t));
  EXPECT_EQ(std::nullopt, ResolveAgentPid(-5, t));
}

// /proc for this very process.
TEST(ProcProcessTableTest, ReadsThisProcess) {
  const ProcProcessTable table;
  EXPECT_EQ(std::optional<pid_t>(getppid()), table.Parent(getpid()));
  std::array<char, 4096> exe = {};
  const ssize_t got = readlink("/proc/self/exe", exe.data(), exe.size() - 1);
  ASSERT_GT(got, 0);
  EXPECT_EQ(std::optional<std::string>(exe.data()), table.Executable(getpid()));
  const std::vector<std::string> argv =
      table.Argv(getpid()).value_or(std::vector<std::string>());
  ASSERT_FALSE(argv.empty());
  EXPECT_FALSE(argv[0].empty());
  const char* path = getenv("PATH");
  ASSERT_NE(nullptr, path);
  EXPECT_TRUE(table.EnvironHas(getpid(), std::string("PATH=") + path));
  EXPECT_FALSE(table.EnvironHas(getpid(), "PATH="));
  EXPECT_TRUE(table.FileExists(getpid(), exe.data()));
  EXPECT_TRUE(table.FileExists(getpid(), "."));
  EXPECT_FALSE(table.FileExists(getpid(), "no-such-file-a10"));
  EXPECT_EQ(
      std::optional<std::string>(std::filesystem::current_path().string()),
      table.WorkingDirectory(getpid()));
}

TEST(ProcProcessTableTest, AProcessThatIsGoneAnswersNothing) {
  const ProcProcessTable table;
  const pid_t gone = 0x3ffffff0;  // Above any pid_max.
  EXPECT_EQ(std::nullopt, table.Parent(gone));
  EXPECT_EQ(std::nullopt, table.Executable(gone));
  EXPECT_EQ(std::nullopt, table.Argv(gone));
  EXPECT_FALSE(table.EnvironHas(gone, "PATH=/bin"));
  EXPECT_EQ(std::nullopt, table.WorkingDirectory(gone));
}

// Mac: a peer that is no passthrough is its own responsible process and,
// unsigned, the identity's pid (:1707-1721, :1780-1786): the test program.
TEST(ProcProcessTableTest, ThisProgramResolvesToItself) {
  EXPECT_EQ(std::optional<pid_t>(getpid()),
            ResolveAgentPid(getpid(), ProcProcessTable()));
}

}  // namespace
}  // namespace phi_client
