// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_PHI_CORE_API_H_
#define DATACORE_RUNTIME_PHI_CORE_API_H_

#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

// The data core linked into this binary (phi_core_*_v1), for the life of
// the process. phi_core_api.cc is the only file of datacore/ that includes
// phi_core.h.
CoreApi& RealCoreApi();

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_PHI_CORE_API_H_
