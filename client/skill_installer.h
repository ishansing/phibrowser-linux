// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SKILL_INSTALLER_H_
#define CLIENT_SKILL_INSTALLER_H_

#include <span>
#include <string>

namespace phi_client {

// The phi-browser skill installer of Settings > Developer: links
// the skill the package carries beside the executable into a coding agent's
// skills folder as <home>/<folder>/phi-browser (Mac
// DeveloperSettingsView.swift:605-876 SkillInstallRowView, Windows
// client/phi_skill_installer.cc). Pure file operations: the home directory and
// the package's skill directory are parameters, read once by the caller. It
// removes at most one path per call, <home>/<folder>/phi-browser, never its
// parent, and never through a symbolic link (a link is unlinked, its target is
// not touched).

// An agent the skill can be linked into.
struct SkillTarget {
  const char* id;      // Mac's and Windows's id ("claude").
  const char* name;    // What the menu shows ("Claude Code").
  const char* folder;  // The skills folder relative to home (".claude/skills").
  // The brand image the menu draws before the name: Mac's iconAsset
  // (DeveloperSettingsView.swift:634-678). "": the page's terminal glyph.
  const char* image = "";
};

// Every agent, in Mac's order (DeveloperSettingsView.swift:633-680, Windows
// phi_skill_installer.cc:35-53). Grok Bot and Common agents share one folder.
std::span<const SkillTarget> SkillTargets();

// "~/<folder>" (Mac displayPath, :770-775).
std::string SkillDisplayFolder(const SkillTarget& target);

// <home>/<folder>/phi-browser.
std::string SkillLinkPath(const std::string& home, const SkillTarget& target);

// True only when the target's link path is a symbolic link resolving to the
// skill directory, and that directory exists (Mac isLinked :785-793, Windows
// :293-306): a link elsewhere, a dangling link, a real directory or a file
// read as not installed.
bool SkillInstalled(const std::string& home,
                    const std::string& skill_dir,
                    const SkillTarget& target);

struct SkillInstallResult {
  enum class Outcome {
    kInstalled,
    // Something that is not a symbolic link is in the way and `replace` was
    // false: nothing was removed. `path` names it.
    kNeedsConsent,
    kFailed,  // `error` says why, for the user.
  };
  Outcome outcome = Outcome::kFailed;
  std::string path;
  std::string error;
};

// Mac performInstall (:805-831): creates the folder with its parents; a
// symbolic link at the link path is replaced without asking; anything else
// there is removed only when `replace` is true (the user answered "Replace"
// for it); then a symbolic link to `skill_dir` (absolute) is made.
SkillInstallResult InstallSkill(const std::string& home,
                                const std::string& skill_dir,
                                const SkillTarget& target,
                                bool replace);

// The home directory: `env_home` ($HOME) when it is an absolute path, else the
// password database's entry for this user; "" when neither gives one.
std::string HomeDirectory(const char* env_home);

// The package's skill directory: phi-browser-skill beside the running
// executable (/proc/self/exe; the package puts it there). "" when the
// executable's path cannot be read. Whether it exists is not checked here.
std::string BundledSkillDirectory();

// `name` beside the running executable (/proc/self/exe); "" when the
// executable's path cannot be read.
std::string BesideExecutable(const std::string& name);

}  // namespace phi_client

#endif  // CLIENT_SKILL_INSTALLER_H_
