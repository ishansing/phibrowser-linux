// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DEFAULT_BROWSER_H_
#define CLIENT_DEFAULT_BROWSER_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace phi_client {

class UiChannel;

// What the Settings window's default-browser card shows (Mac
// DefaultBrowserViewModel, AccountSettingViewController.swift:370-429).
enum class DefaultBrowserState {
  // Not read yet: Mac's isLoading, no text and no button (:1067-1080).
  kUnknown,
  // xdg-settings answered yes (Mac isPhiBrowserDefault, :388-402).
  kDefault,
  // It answered no, anything else, or could not be run (a Linux choice:
  // shown as not the default, the button usable, no error).
  kNotDefault,
  // No CHROME_DESKTOP, a start from a build directory (a Linux choice):
  // shown as not the default with the button disabled, nothing is run.
  kCannotSet,
};

// A program to run: its argv, argv[0] looked up in PATH.
using ProgramArgs = std::vector<std::string>;

// Runs `commands` one after the other, each after the one before has ended
// (whatever came of it), and gives the standard output of the last; nothing
// when the last could not be started or did not exit with 0. Blocks: never on
// the UI thread.
using CommandRunner =
    std::function<std::optional<std::string>(const std::vector<ProgramArgs>&)>;

// Runs `work` off the UI thread and then `done` on the UI thread.
using OffUiThread =
    std::function<void(std::function<void()> work, std::function<void()> done)>;

// The real runner: posix_spawnp with the standard output through a pipe and
// the standard input from /dev/null, in this process's environment. No time
// limit, as Chromium's own xdg-settings calls (shell_integration_linux.cc
// LaunchXdgUtility): a program that never ends keeps its worker.
CommandRunner SpawnCommands();

// The real thread: one detached thread per call; `done` comes back through
// `channel`, which is retained until it has run.
OffUiThread WorkerThreadPostingTo(const std::shared_ptr<UiChannel>& channel);

// Whether Phi is the system's default browser, read with `xdg-settings check
// default-web-browser <desktop>`, where `desktop` is the desktop file name
// the launcher exports as CHROME_DESKTOP (tools/phi-browser.sh.in). Setting
// it is `xdg-settings set` followed by that check, by the client itself.
// UI thread.
class DefaultBrowser {
 public:
  DefaultBrowser(std::string desktop, CommandRunner run, OffUiThread off_ui);
  ~DefaultBrowser();
  DefaultBrowser(const DefaultBrowser&) = delete;
  DefaultBrowser& operator=(const DefaultBrowser&) = delete;

  // Called on the UI thread when the state has changed.
  void SetOnChanged(std::function<void()> changed);

  DefaultBrowserState state() const;

  // Reads the state again (Mac checkDefaultBrowser). A read asked for while
  // one runs makes one more after it.
  void Check();
  // "Set as default": `xdg-settings set default-web-browser <desktop>` and
  // then the check, on one worker (Mac setAsDefault, set then
  // checkDefaultBrowser, AccountSettingViewController.swift:405-408). Nothing
  // without a desktop file name. Asked for while a read runs, it follows it.
  void Set();

 private:
  struct Shared;
  // Records `state` and calls the change handler when it differs.
  static void SetState(Shared& shared, DefaultBrowserState state);
  void Ask(bool set);
  static void Start(const std::shared_ptr<Shared>& shared, bool set);

  std::shared_ptr<Shared> shared_;
};

}  // namespace phi_client

#endif  // CLIENT_DEFAULT_BROWSER_H_
