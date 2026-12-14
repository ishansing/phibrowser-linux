// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SYNC_GATE_H_
#define CLIENT_SYNC_GATE_H_

#include <string>
#include <vector>

namespace phi_client {

// The run-time switch of the data core's sync against a real service:
// sync is on, and this process builds a sync host for a signed-in
// account's store, unless the variable is set to "0" at start. The fake
// sync service of a test (--phi-sync-test-origin) does not ask it.
inline constexpr char kPhiLinuxSyncSwitch[] = "PHI_LINUX_SYNC";

// Whether the switch's value (getenv's answer, null when unset) leaves sync
// on: everything but "0".
bool SyncSwitchOn(const char* value);

// Everything "may this process sync" depends on, gathered by
// the caller.
struct SyncGateInputs {
  // PHI_LINUX_SYNC is not "0" (SyncSwitchOn).
  bool switch_on = false;
  // --phi-auth-test-origin was taken (AuthTestConfigFromArgs).
  bool auth_test_origin = false;
  // --phi-sync-test-origin was taken (SyncBaseUrl answers it; it is taken
  // only together with the auth test origin).
  bool sync_test_origin = false;
  // kSupportsAuthentication (client/build_capabilities.h): a build without
  // sign-in never syncs.
  bool supports_authentication = true;
};

// The one predicate: a build without sign-in never syncs (Mac
// PhiChromiumCoordinator.swift:2723-2726); the sync test origin syncs;
// otherwise
// the switch decides, except that a test account (the auth test origin
// without the sync test origin) never syncs, so that it never reaches the
// real service from the build host (a hard rule).
bool SyncOfferedInThisBuild(const SyncGateInputs& inputs);

// OpenRequest.start_over_requests: Canary against its own service (Mac
// DataCoreSyncBackend.swift:27-47 offersStartOver, the staging builds), or
// the sync test origin, whose fake serves the routes
// (phi_host.proto OpenRequest: "Set it only for a service that has them").
// Never a Release library: it takes no test origin (auth_wiring.cc
// AuthTestConfigFromArgs), whatever PHI_LINUX_SYNC says.
bool SyncStartOverRequests(bool canary, bool sync_test_origin);

// What this process does about sync, decided once at start.
struct SyncPlan {
  bool offered = false;
  // SyncBaseUrl(args): the channel's service or the test origin.
  std::string base_url;
  bool start_over_requests = false;
};

// The plan of a process with the command line |args| and the switch's
// value |switch_value| (getenv(kPhiLinuxSyncSwitch), read once by the
// caller at start), in a build that |supports_authentication| or not.
SyncPlan PlanSync(const std::vector<std::string>& args,
                  const char* switch_value,
                  bool supports_authentication);

// A Linux difference (Mac's data-core branch has no sign-in input): a sign-in
// reaches the store that stayed open only when the account was not signed in
// before, is signed in now, and that store's sync inputs are the ones it had
// before (|inputs_now| not null): a sign-in that opened another store unlocks
// through that mount's own start.
bool SignInReachesTheOpenStore(bool signed_in_before,
                               bool signed_in_now,
                               const void* inputs_before,
                               const void* inputs_now);

// The Phi windows' activation, for the sync: the first activation
// after no Phi window was active is a foreground (Mac AccountDataCore.swift:
// 239-243, the app's activation); every activation asks the
// held device-key reads again. UI thread.
class PhiWindowFocus {
 public:
  struct Step {
    bool foreground = false;
    bool retry_keys = false;
  };
  // |active|: a Phi window is the active window now (true at each Phi
  // window's activation; false when none is active any more).
  Step OnPhiWindowActive(bool active);

 private:
  bool active_ = false;
};

}  // namespace phi_client

#endif  // CLIENT_SYNC_GATE_H_
