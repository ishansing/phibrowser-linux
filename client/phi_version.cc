// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/phi_version.h"

// build-client.py defines both for this file alone
// (tools/framework_version.py); a build without them says "".
#if !defined(PHI_CLIENT_CHROMIUM_VERSION)
#define PHI_CLIENT_CHROMIUM_VERSION ""
#endif
#if !defined(PHI_CLIENT_FRAMEWORK_COMMIT)
#define PHI_CLIENT_FRAMEWORK_COMMIT ""
#endif

namespace phi_client {

const char* FrameworkChromiumVersion() {
  return PHI_CLIENT_CHROMIUM_VERSION;
}

const char* FrameworkCommit() {
  return PHI_CLIENT_FRAMEWORK_COMMIT;
}

}  // namespace phi_client
