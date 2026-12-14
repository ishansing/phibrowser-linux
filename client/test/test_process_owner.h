// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_TEST_PROCESS_OWNER_H_
#define CLIENT_TEST_TEST_PROCESS_OWNER_H_

#include <string>
#include <vector>

namespace phi_client {

// The tests of how a helper class's process ends with its owner
// (test_process_unittest.cc) run this test binary again as the owner: the
// "middle" process. It starts the helper class that the environment variable
// kOwnedHelperVariable names, then a later child, and aborts.

// "<kOwnedHelperVariable>=<kind>" in the middle's environment picks the
// helper class. "http" is HttpTestServer; other kinds are added with
// AddOwnedHelper.
inline constexpr char kOwnedHelperVariable[] = "PHI_TEST_PROCESS_CHILD_HELPER";

// The exit code of a middle whose helper cannot run here (a program it needs
// is missing): the test then skips.
inline constexpr int kOwnedHelperUnavailable = 5;

// Starts a helper in the middle and leaks its owner (no destructor may stop
// it); the helper must be the calling thread's only child. Returns 0 when it
// runs, kOwnedHelperUnavailable, or another code when it failed.
using OwnedHelperStart = int (*)();

// Adds the helper class `kind` for the middle to own. Call it before main
// (from the initializer of a variable); returns true.
bool AddOwnedHelper(const std::string& kind, OwnedHelperStart start);

// Runs the middle with `extra_env` added and expects the helper to end when
// the middle aborts while the later child still runs; skips when the middle
// says kOwnedHelperUnavailable.
void ExpectTheHelperToEndWithoutItsOwner(
    const std::vector<std::string>& extra_env);

}  // namespace phi_client

#endif  // CLIENT_TEST_TEST_PROCESS_OWNER_H_
