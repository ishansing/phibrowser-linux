// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SEED_TOOL_SEED_SPACES_H_
#define CLIENT_SEED_TOOL_SEED_SPACES_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

// The test-only tool phi_seed_spaces (seed_spaces_main.cc), as a function
// the unit tests call. Standard types only: it is compiled with the core's
// flags (as client/store is) and called from the tests, compiled with the
// client's.
//
//   phi_seed_spaces USER_DATA_DIR ID:NAME:PROFILE [ID:NAME:PROFILE ...]
//                   [--pin=PROFILE|SPACE|URL|TITLE ...] [--scope=SCOPE]
//                   [--rule=SPACE|HOST|PATH|ASK ...] [--list-pins=PROFILE ...]
//                   [--rebind=SPACE|PROFILE ...] [--delete=SPACE ...]
//                   [--profile=PROFILE ...]
//
// On the data core (the default; PHI_LINUX_DATA_CORE=0, the browser's switch,
// PhiDataCoreEnabled, is the old store) the Spaces go through the data core,
// which chooses their ids itself: ID is then an alias, and the tool prints the
// id each alias got; every Space of the call is made first, then each --rule,
// whose SPACE may be an alias, then each --pin (SPACE may be an alias; every
// --pin profile is a profile the tool lists to the core) and --scope in
// argument order, then each --rebind (the Space given to PROFILE, which the
// tool lists to the core) and --delete in argument order (a store changed while
// no browser runs; SPACE may be an alias or an id; the core changes a Space
// only while its profile is listed, which
// --profile does), then each --list-pins, which prints "phi_seed_spaces: scope
// SCOPE" and one "phi_seed_spaces: pin TITLE" line per pin a Space-less window
// of PROFILE shows. Without it they go into the old store under the ids given,
// in argument order; --list-pins, --rebind, --delete and
// --profile are then bad arguments.

namespace phi_client::seed_tool {

// Exit codes.
inline constexpr int kOk = 0;
inline constexpr int kWriteFailed = 1;
inline constexpr int kBadArgument = 2;

// The Spaces created so far in one call: alias -> id. A name that was not
// seeded in the call (default-space, an id of an earlier call) is its own id.
// The SPACE field of --rule and of --pin is translated through it on the data
// core's path.
class SpaceAliases {
 public:
  void Add(const std::string& alias, const std::string& id);
  std::string Resolve(const std::string& name) const;

 private:
  std::map<std::string, std::string> ids_;
};

// The native profiles the tool answers the core's observe_profiles with, as its
// JSON: "Default" and then every profile in
// |named| (what the call's arguments name), in first-seen order, once each.
// nullopt when a name is not UTF-8: JSON cannot carry it.
std::optional<std::string> ProfileListJson(
    const std::vector<std::string>& named);

// Runs the tool on |args| (argv without the program name). What it prints
// goes to |*out| and |*err|; the result is the exit code. For every Space
// created, in argument order, one line "phi_seed_spaces: space ALIAS -> ID"
// (on the old store ID is ALIAS), then the summary line. Returns only after
// the data core's mount of the account has ended.
int RunSeedSpaces(const std::vector<std::string>& args,
                  std::string* out,
                  std::string* err);

}  // namespace phi_client::seed_tool

#endif  // CLIENT_SEED_TOOL_SEED_SPACES_H_
