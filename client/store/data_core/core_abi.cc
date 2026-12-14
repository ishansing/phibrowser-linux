// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/core_abi.h"

#include "phi_core.h"

namespace phi_client::data_core {

const CoreAbi& RealCoreAbi() {
  static const CoreAbi kCore = {
      &phi_core_abi_version,
      &phi_core_merge_v1,
      &phi_core_reset_operation_path_v1,
      &phi_core_reset_operation_body_v1,
      &phi_core_reset_operation_classify_v1,
      &phi_core_info_v1,
      &phi_core_planned_ids_v1,
      &phi_core_open_v1,
      &phi_core_submit_v1,
      &phi_core_submit_secret_v1,
      &phi_core_take_secret_v1,
      &phi_core_complete_effect_v1,
      &phi_core_complete_effect_secret_v1,
      &phi_core_poll_v1,
      &phi_core_cancel_v1,
      &phi_core_cancel_mount_v1,
      &phi_core_begin_close_v1,
      &phi_core_join_close_v1,
      &phi_core_buffer_free_v1,
      &phi_core_secret_buffer_free_v1,
  };
  return kCore;
}

}  // namespace phi_client::data_core
