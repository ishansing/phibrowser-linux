// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_COMMAND_HOST_H_
#define CLIENT_TEST_FAKE_COMMAND_HOST_H_

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "client/command_host.h"

namespace phi_client {

// Records the calls as text: "exec 100 34015", "new_tab 100 ''" ...
class FakeCommandHost : public CommandHost {
 public:
  bool ExecuteChromiumCommand(int64_t window_id, int command_id) override {
    calls.push_back("exec " + std::to_string(window_id) + " " +
                    std::to_string(command_id));
    return true;
  }
  bool IsChromiumCommandEnabled(int64_t window_id, int command_id) override {
    calls.push_back("enabled " + std::to_string(window_id) + " " +
                    std::to_string(command_id));
    return disabled_commands.count(command_id) == 0;
  }
  void NewTab(int64_t window_id, const char* url) override {
    calls.push_back("new_tab " + std::to_string(window_id) + " '" + url + "'");
  }
  void GoBack(int64_t window_id) override {
    calls.push_back("back " + std::to_string(window_id));
  }
  void GoForward(int64_t window_id) override {
    calls.push_back("forward " + std::to_string(window_id));
  }
  void Reload(int64_t window_id, bool bypass_cache) override {
    calls.push_back("reload " + std::to_string(window_id) +
                    (bypass_cache ? " bypass" : ""));
  }
  void ExitContentFullscreen(int64_t window_id) override {
    calls.push_back("exit_fullscreen " + std::to_string(window_id));
  }
  std::vector<std::string> calls;
  // Command ids IsChromiumCommandEnabled answers false for.
  std::set<int> disabled_commands;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_COMMAND_HOST_H_
