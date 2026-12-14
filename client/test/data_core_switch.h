// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_DATA_CORE_SWITCH_H_
#define CLIENT_TEST_DATA_CORE_SWITCH_H_

#include <stdlib.h>

#include <string>

#include "client/store/data_core_host.h"

namespace phi_client {

// Sets kPhiDataCoreSwitch to |value| (nullptr: clears it, which is the data
// core) while it lives and puts the earlier value back. A test about the
// old store itself holds one with "0", so that it opens the old store
// whatever the run's environment says.
class DataCoreSwitch {
 public:
  explicit DataCoreSwitch(const char* value) {
    const char* before = getenv(kPhiDataCoreSwitch);
    if (before) {
      before_ = before;
    }
    had_ = before != nullptr;
    if (value) {
      setenv(kPhiDataCoreSwitch, value, 1);
    } else {
      unsetenv(kPhiDataCoreSwitch);
    }
  }
  ~DataCoreSwitch() {
    if (had_) {
      setenv(kPhiDataCoreSwitch, before_.c_str(), 1);
    } else {
      unsetenv(kPhiDataCoreSwitch);
    }
  }
  DataCoreSwitch(const DataCoreSwitch&) = delete;
  DataCoreSwitch& operator=(const DataCoreSwitch&) = delete;

 private:
  bool had_ = false;
  std::string before_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_DATA_CORE_SWITCH_H_
