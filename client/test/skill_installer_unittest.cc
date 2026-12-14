// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/skill_installer.h"

#include <fcntl.h>
#include <pwd.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Returns to the working directory it was made in when the scope ends, also
// when an ASSERT leaves the scope early.
class ScopedWorkingDirectory {
 public:
  ScopedWorkingDirectory() = default;
  ScopedWorkingDirectory(const ScopedWorkingDirectory&) = delete;
  ScopedWorkingDirectory& operator=(const ScopedWorkingDirectory&) = delete;
  ~ScopedWorkingDirectory() {
    EXPECT_EQ(0, fchdir(previous_));
    close(previous_);
  }

 private:
  const int previous_ = open(".", O_PATH | O_DIRECTORY | O_CLOEXEC);
};

// Every test works in its own temporary directory: the home directory, the
// package's skill directory and anything outside both are made under it. The
// real home directory is never named.
class SkillInstallerTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-skill-installer-XXXXXX";
    std::error_code error;
    working_directory_ = std::filesystem::current_path(error);
    ASSERT_FALSE(error) << "the working directory cannot be read: "
                        << error.message();
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    home_ = root_ + "/home";
    skill_ = root_ + "/package/phi-browser-skill";
    std::filesystem::create_directories(home_);
    std::filesystem::create_directories(skill_);
    Write(skill_ + "/SKILL.md", "skill");
  }
  void TearDown() override {
    // Every test leaves the process where it found it: root_ is removed here,
    // and a removed working directory would stay for the tests after.
    std::error_code error;
    EXPECT_EQ(working_directory_, std::filesystem::current_path(error));
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  static void Write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
  }
  static bool Exists(const std::string& path) {
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0;
  }
  static bool IsLink(const std::string& path) {
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
  }
  static bool IsRealDirectory(const std::string& path) {
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
  }
  static std::string LinkTarget(const std::string& path) {
    std::error_code error;
    return std::filesystem::read_symlink(path, error).string();
  }

  static const SkillTarget& Target(const std::string& id) {
    for (const SkillTarget& target : SkillTargets()) {
      if (target.id == id) {
        return target;
      }
    }
    static const SkillTarget kNone = {"", "", ""};
    ADD_FAILURE() << "no target " << id;
    return kNone;
  }
  std::string Link(const std::string& id) const {
    return home_ + "/" + Target(id).folder + "/phi-browser";
  }

  std::filesystem::path working_directory_;
  std::string root_;
  std::string home_;
  std::string skill_;
};

// Mac DeveloperSettingsView.swift:633-680; Windows
// phi_skill_installer.cc:35-53.
TEST_F(SkillInstallerTest, TheFourteenTargetsInMacsOrder) {
  struct Row {
    std::string id, name, folder;
  };
  const std::vector<Row> expected = {
      {"claude", "Claude Code", ".claude/skills"},
      {"codex", "Codex", ".codex/skills"},
      {"cursor", "Cursor", ".cursor/skills"},
      {"hermes", "Hermes", ".hermes/skills"},
      {"openclaw", "OpenClaw", ".openclaw/skills"},
      {"pi", "Pi", ".pi/agent/skills"},
      {"grok", "Grok Build", ".grok/skills"},
      {"grokbot", "Grok Bot", ".agents/skills"},
      {"antigravity", "Antigravity", ".gemini/skills"},
      {"copilot", "GitHub Copilot", ".copilot/skills"},
      {"opencode", "OpenCode", ".config/opencode/skills"},
      {"qwen", "Qwen Code", ".qwen/skills"},
      {"codebuddy", "CodeBuddy", ".codebuddy/skills"},
      {"agents", "Common agents", ".agents/skills"},
  };
  const std::span<const SkillTarget> targets = SkillTargets();
  ASSERT_EQ(expected.size(), targets.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected[i].id, targets[i].id) << i;
    EXPECT_EQ(expected[i].name, targets[i].name) << i;
    EXPECT_EQ(expected[i].folder, targets[i].folder) << i;
  }
}

// Mac's iconAsset per target, in order
// (DeveloperSettingsView.swift:634-678). Common agents has none here: Mac's
// agent-generic is cut from an Apple SF Symbol, so the page
// draws its own terminal glyph.
TEST_F(SkillInstallerTest, EveryTargetHasMacsImage) {
  const char* const kImages[] = {
      "agent-claude",      "agent-openai",
      "agent-cursor",      "agent-hermes",
      "agent-openclaw",    "agent-pi",
      "agent-grok",        "agent-grokbot",
      "agent-antigravity", "agent-copilot",
      "agent-opencode",    "agent-qwen",
      "agent-codebuddy",   "",
  };
  const std::span<const SkillTarget> targets = SkillTargets();
  ASSERT_EQ(std::size(kImages), targets.size());
  for (size_t i = 0; i < targets.size(); ++i) {
    EXPECT_EQ(std::string(kImages[i]), targets[i].image) << targets[i].id;
  }
}

TEST_F(SkillInstallerTest, TheDisplayFolderAndTheLinkPath) {
  EXPECT_EQ("~/.claude/skills", SkillDisplayFolder(Target("claude")));
  EXPECT_EQ("~/.pi/agent/skills", SkillDisplayFolder(Target("pi")));
  EXPECT_EQ("/h/.config/opencode/skills/phi-browser",
            SkillLinkPath("/h", Target("opencode")));
}

TEST_F(SkillInstallerTest, NothingThereIsNotInstalled) {
  for (const SkillTarget& target : SkillTargets()) {
    EXPECT_FALSE(SkillInstalled(home_, skill_, target)) << target.id;
  }
}

TEST_F(SkillInstallerTest, OurLinkIsInstalledAndTicksTheSharedFolderTwice) {
  std::filesystem::create_directories(home_ + "/.agents/skills");
  std::filesystem::create_directory_symlink(skill_, Link("agents"));
  EXPECT_TRUE(SkillInstalled(home_, skill_, Target("agents")));
  EXPECT_TRUE(SkillInstalled(home_, skill_, Target("grokbot")));
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, ARelativeLinkToTheSkillIsInstalled) {
  std::filesystem::create_directories(home_ + "/.claude/skills");
  std::filesystem::create_directory_symlink(
      "../../../package/phi-browser-skill", Link("claude"));
  EXPECT_TRUE(SkillInstalled(home_, skill_, Target("claude")));
}

// Mac reads one level of link (destinationOfSymbolicLink, :785-793): a link
// to a link to the skill is not ours.
TEST_F(SkillInstallerTest, ALinkToALinkToTheSkillIsNotInstalled) {
  std::filesystem::create_directory_symlink(skill_, root_ + "/hop");
  std::filesystem::create_directories(home_ + "/.claude/skills");
  std::filesystem::create_directory_symlink(root_ + "/hop", Link("claude"));
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, ALinkElsewhereIsNotInstalled) {
  std::filesystem::create_directories(root_ + "/other-build/phi-browser-skill");
  std::filesystem::create_directories(home_ + "/.claude/skills");
  std::filesystem::create_directory_symlink(
      root_ + "/other-build/phi-browser-skill", Link("claude"));
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, ADanglingLinkIsNotInstalled) {
  std::filesystem::create_directories(home_ + "/.claude/skills");
  std::filesystem::create_directory_symlink(root_ + "/gone", Link("claude"));
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, ARealDirectoryOrAFileIsNotInstalled) {
  std::filesystem::create_directories(Link("claude"));
  std::filesystem::create_directories(home_ + "/.codex/skills");
  Write(Link("codex"), "x");
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("codex")));
}

TEST_F(SkillInstallerTest, WithoutThePackageDirectoryNothingIsInstalled) {
  std::filesystem::create_directories(home_ + "/.claude/skills");
  std::filesystem::create_directory_symlink(skill_, Link("claude"));
  std::filesystem::remove_all(root_ + "/package");
  EXPECT_FALSE(SkillInstalled(home_, skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, InstallOnAnEmptyHomeCreatesTheParents) {
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("pi"), /*replace=*/false);
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled, result.outcome)
      << result.error;
  EXPECT_TRUE(IsLink(Link("pi")));
  EXPECT_EQ(skill_, LinkTarget(Link("pi")));  // Absolute.
  EXPECT_TRUE(SkillInstalled(home_, skill_, Target("pi")));
}

TEST_F(SkillInstallerTest, InstallOverOurOwnLink) {
  ASSERT_EQ(SkillInstallResult::Outcome::kInstalled,
            InstallSkill(home_, skill_, Target("claude"), false).outcome);
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled,
            InstallSkill(home_, skill_, Target("claude"), false).outcome);
  EXPECT_EQ(skill_, LinkTarget(Link("claude")));
}

TEST_F(SkillInstallerTest, AForeignLinkIsReplacedWithoutAskingItsTargetKept) {
  const std::string foreign = root_ + "/foreign";
  std::filesystem::create_directories(foreign);
  Write(foreign + "/keep.txt", "mine");
  std::filesystem::create_directories(home_ + "/.codex/skills");
  std::filesystem::create_directory_symlink(foreign, Link("codex"));
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("codex"), /*replace=*/false);
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled, result.outcome);
  EXPECT_EQ(skill_, LinkTarget(Link("codex")));
  EXPECT_TRUE(Exists(foreign + "/keep.txt"));
}

TEST_F(SkillInstallerTest, ARealDirectoryInTheWayAsksAndChangesNothing) {
  std::filesystem::create_directories(Link("codex"));
  Write(Link("codex") + "/SKILL.md", "theirs");
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("codex"), /*replace=*/false);
  EXPECT_EQ(SkillInstallResult::Outcome::kNeedsConsent, result.outcome);
  EXPECT_EQ(Link("codex"), result.path);
  EXPECT_TRUE(IsRealDirectory(Link("codex")));
  EXPECT_TRUE(Exists(Link("codex") + "/SKILL.md"));
}

TEST_F(SkillInstallerTest, AFileInTheWayAsksAndChangesNothing) {
  std::filesystem::create_directories(home_ + "/.codex/skills");
  Write(Link("codex"), "theirs");
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("codex"), /*replace=*/false);
  EXPECT_EQ(SkillInstallResult::Outcome::kNeedsConsent, result.outcome);
  EXPECT_EQ(Link("codex"), result.path);
  EXPECT_FALSE(IsLink(Link("codex")));
  EXPECT_TRUE(Exists(Link("codex")));
}

TEST_F(SkillInstallerTest, WithConsentADirectoryOrAFileIsReplaced) {
  std::filesystem::create_directories(Link("codex") + "/sub");
  Write(Link("codex") + "/sub/a.txt", "theirs");
  std::filesystem::create_directories(home_ + "/.cursor/skills");
  Write(Link("cursor"), "theirs");
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled,
            InstallSkill(home_, skill_, Target("codex"), true).outcome);
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled,
            InstallSkill(home_, skill_, Target("cursor"), true).outcome);
  EXPECT_EQ(skill_, LinkTarget(Link("codex")));
  EXPECT_EQ(skill_, LinkTarget(Link("cursor")));
}

TEST_F(SkillInstallerTest, ReplacingADirectoryNeverFollowsALinkOutOfIt) {
  const std::string outside = root_ + "/outside";
  std::filesystem::create_directories(outside + "/deep");
  Write(outside + "/deep/keep.txt", "mine");
  std::filesystem::create_directories(Link("codex"));
  std::filesystem::create_directory_symlink(outside, Link("codex") + "/out");
  std::filesystem::create_symlink(outside + "/deep/keep.txt",
                                  Link("codex") + "/file-link");
  EXPECT_EQ(SkillInstallResult::Outcome::kInstalled,
            InstallSkill(home_, skill_, Target("codex"), true).outcome);
  EXPECT_TRUE(Exists(outside + "/deep/keep.txt"));
  EXPECT_EQ(skill_, LinkTarget(Link("codex")));
}

TEST_F(SkillInstallerTest, AFolderThatCannotBeCreatedFailsAndChangesNothing) {
  Write(home_ + "/.claude", "a file where the folder should be");
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("claude"), true);
  EXPECT_EQ(SkillInstallResult::Outcome::kFailed, result.outcome);
  // Windows's linkError ("Couldn't link {0}: {1}", strings-source.json:6684)
  // with the folder and the system's text.
  EXPECT_EQ("Couldn\u2019t link " + home_ + "/.claude/skills: Not a directory",
            result.error);
  EXPECT_FALSE(IsRealDirectory(home_ + "/.claude"));
  EXPECT_TRUE(Exists(home_ + "/.claude"));
}

TEST_F(SkillInstallerTest, TheMissingPackageDirectoryFailsWithMacsSentence) {
  std::filesystem::remove_all(root_ + "/package");
  const SkillInstallResult result =
      InstallSkill(home_, skill_, Target("claude"), true);
  EXPECT_EQ(SkillInstallResult::Outcome::kFailed, result.outcome);
  // Mac missingResourcesError, DeveloperSettingsView.swift:809.
  EXPECT_EQ(
      "This build doesn\u2019t include the phi-browser skill resources. "
      "Rebuild Phi Browser and try again.",
      result.error);
  EXPECT_FALSE(Exists(home_ + "/.claude"));
  const SkillInstallResult empty =
      InstallSkill(home_, "", Target("claude"), true);
  EXPECT_EQ(result.error, empty.error);
}

// A home that is not an absolute path (HomeDirectory found none) is refused:
// nothing is made relative to the working directory or under "/".
TEST_F(SkillInstallerTest, AHomeThatIsNotAbsoluteFailsAndMakesNothing) {
  const ScopedWorkingDirectory back;
  ASSERT_EQ(0, chdir(root_.c_str()));
  for (const char* home : {"", "relative-home"}) {
    const SkillInstallResult result =
        InstallSkill(home, skill_, Target("claude"), true);
    EXPECT_EQ(SkillInstallResult::Outcome::kFailed, result.outcome) << home;
    EXPECT_FALSE(result.error.empty()) << home;
  }
  EXPECT_FALSE(Exists(root_ + "/relative-home"));
  EXPECT_FALSE(Exists(root_ + "/.claude"));
  EXPECT_FALSE(SkillInstalled("", skill_, Target("claude")));
}

TEST_F(SkillInstallerTest, TheHomeIsHomeWhenAbsoluteElseThePasswordEntry) {
  EXPECT_EQ("/some/where", HomeDirectory("/some/where"));
  const struct passwd* entry = getpwuid(getuid());
  ASSERT_NE(nullptr, entry);
  EXPECT_EQ(entry->pw_dir, HomeDirectory("relative/home"));
  EXPECT_EQ(entry->pw_dir, HomeDirectory(""));
  EXPECT_EQ(entry->pw_dir, HomeDirectory(nullptr));
}

TEST_F(SkillInstallerTest, ThePackageDirectoryIsBesideTheExecutable) {
  const std::filesystem::path exe =
      std::filesystem::read_symlink("/proc/self/exe");
  EXPECT_EQ((exe.parent_path() / "phi-browser-skill").string(),
            BundledSkillDirectory());
}

}  // namespace
}  // namespace phi_client
