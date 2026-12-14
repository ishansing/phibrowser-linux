// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/default_browser.h"

#include <fcntl.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "client/ui_channel.h"

extern char** environ;

namespace phi_client {

namespace {

// More is not an answer of xdg-settings check; the rest is read and dropped.
constexpr size_t kMaxOutput = 4096;

// Runs one command to its end; its standard output when it exited with 0.
std::optional<std::string> RunOne(const ProgramArgs& command) {
  if (command.empty()) {
    return std::nullopt;
  }
  int fds[2] = {-1, -1};
  if (pipe2(fds, O_CLOEXEC) != 0) {
    return std::nullopt;
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null",
                                   O_RDONLY, 0);
  // dup2 clears the close-on-exec flag of the copy.
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
  std::vector<char*> argv;
  argv.reserve(command.size() + 1);
  for (const std::string& arg : command) {
    argv.push_back(const_cast<char*>(arg.c_str()));
  }
  argv.push_back(nullptr);
  pid_t pid = 0;
  const int spawned =
      posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (spawned != 0) {
    close(fds[0]);
    return std::nullopt;
  }
  std::string out;
  char buffer[512];
  for (;;) {
    const ssize_t got = read(fds[0], buffer, sizeof(buffer));
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got <= 0) {
      break;
    }
    if (out.size() < kMaxOutput) {
      out.append(buffer, static_cast<size_t>(got));
    }
  }
  close(fds[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      return std::nullopt;
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    return std::nullopt;
  }
  return out;
}

// xdg-settings check prints "yes" or "no"; only a yes is the default.
bool SaysYes(const std::optional<std::string>& out) {
  if (!out) {
    return false;
  }
  const size_t begin = out->find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return false;
  }
  const size_t end = out->find_last_not_of(" \t\r\n");
  return out->compare(begin, end - begin + 1, "yes") == 0;
}

}  // namespace

CommandRunner SpawnCommands() {
  return [](const std::vector<ProgramArgs>& commands)
             -> std::optional<std::string> {
    std::optional<std::string> out;
    for (const ProgramArgs& command : commands) {
      out = RunOne(command);
    }
    return out;
  };
}

OffUiThread WorkerThreadPostingTo(const std::shared_ptr<UiChannel>& channel) {
  return [channel](std::function<void()> work, std::function<void()> done) {
    channel->Retain();
    std::thread([channel, work = std::move(work),
                 done = std::move(done)]() mutable {
      work();
      // Dropped with the channel at shutdown: nothing is left to release.
      channel->Post([channel, done = std::move(done)] {
        done();
        channel->Release();
      });
    }).detach();
  };
}

// What a read in flight shares with the card: the answer lands here on the
// UI thread, and nothing happens once the card is gone.
struct DefaultBrowser::Shared {
  std::string desktop;
  CommandRunner run;
  OffUiThread off_ui;
  std::function<void()> changed;
  DefaultBrowserState state = DefaultBrowserState::kUnknown;
  bool reading = false;
  // Asked for while a read runs: one more read, or a set and its read.
  bool again = false;
  bool set_again = false;
  bool alive = true;
};

// static
void DefaultBrowser::SetState(Shared& shared, DefaultBrowserState state) {
  if (state != shared.state) {
    shared.state = state;
    if (shared.changed) {
      shared.changed();
    }
  }
}

DefaultBrowser::DefaultBrowser(std::string desktop,
                               CommandRunner run,
                               OffUiThread off_ui)
    : shared_(std::make_shared<Shared>()) {
  shared_->desktop = std::move(desktop);
  shared_->run = std::move(run);
  shared_->off_ui = std::move(off_ui);
}

DefaultBrowser::~DefaultBrowser() {
  shared_->alive = false;
  shared_->changed = nullptr;
}

void DefaultBrowser::SetOnChanged(std::function<void()> changed) {
  shared_->changed = std::move(changed);
}

DefaultBrowserState DefaultBrowser::state() const {
  return shared_->state;
}

void DefaultBrowser::Set() {
  Ask(/*set=*/true);
}

void DefaultBrowser::Check() {
  Ask(/*set=*/false);
}

void DefaultBrowser::Ask(bool set) {
  Shared& shared = *shared_;
  if (shared.desktop.empty()) {
    SetState(shared, DefaultBrowserState::kCannotSet);
    return;
  }
  if (shared.reading) {
    (set ? shared.set_again : shared.again) = true;
    return;
  }
  Start(shared_, set);
}

// static
void DefaultBrowser::Start(const std::shared_ptr<Shared>& shared, bool set) {
  shared->reading = true;
  shared->again = false;
  shared->set_again = false;
  std::vector<ProgramArgs> commands;
  if (set) {
    commands.push_back(
        {"xdg-settings", "set", "default-web-browser", shared->desktop});
  }
  commands.push_back(
      {"xdg-settings", "check", "default-web-browser", shared->desktop});
  auto answer = std::make_shared<std::optional<std::string>>();
  CommandRunner run = shared->run;
  shared->off_ui([run = std::move(run), commands = std::move(commands),
                  answer] { *answer = run(commands); },
                 [shared, answer] {
                   shared->reading = false;
                   if (!shared->alive) {
                     return;
                   }
                   SetState(*shared, SaysYes(*answer)
                                         ? DefaultBrowserState::kDefault
                                         : DefaultBrowserState::kNotDefault);
                   if (!shared->alive) {
                     return;
                   }
                   if (shared->set_again) {
                     Start(shared, /*set=*/true);
                   } else if (shared->again) {
                     Start(shared, /*set=*/false);
                   }
                 });
}

}  // namespace phi_client
