// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef PHI_CLIENT_CLIENT_EXIT_FLUSH_GUARD_H_
#define PHI_CLIENT_CLIENT_EXIT_FLUSH_GUARD_H_

#include <sys/types.h>

namespace phi_client {

// Whether an exit handler of the library should act (the one that flushes
// queued token writes; the agent channel's, which removes its socket). It
// acts only in the process that registered it (`registered_pid`, 0 when
// nothing was registered): a forked child that calls exit() runs the handlers
// of its parent, and the worker thread the flush waits for does not exist in
// the child.
inline bool ShouldFlushAtExit(pid_t registered_pid, pid_t current_pid) {
  return registered_pid != 0 && registered_pid == current_pid;
}

}  // namespace phi_client

#endif  // PHI_CLIENT_CLIENT_EXIT_FLUSH_GUARD_H_
