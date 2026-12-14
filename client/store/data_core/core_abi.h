// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_CORE_ABI_H_
#define CLIENT_STORE_DATA_CORE_CORE_ABI_H_

#include <cstddef>
#include <cstdint>

// The data core's buffer types (phi_core.h of the datacore.lock source,
// which only this directory's sources and the tests include).
struct PhiBuffer;
struct PhiSecretBuffer;

namespace phi_client::data_core {

// The data core's whole C interface, one pointer per function of phi_core.h, so
// that the library carries all of it and a test can stand in for one call. The
// runtime kernel (datacore/runtime) makes its own calls; this table keeps the
// whole interface in the library (build-client.py check_data_core_linked).
struct CoreAbi {
  uint32_t (*abi_version)();
  uint32_t (*merge)(const uint8_t* local,
                    size_t local_len,
                    const uint8_t* remote,
                    size_t remote_len,
                    PhiBuffer* out);
  uint32_t (*reset_operation_path)(const uint8_t* operation, PhiBuffer* out);
  uint32_t (*reset_operation_body)(const uint8_t* device,
                                   size_t device_len,
                                   PhiBuffer* out);
  uint32_t (*reset_operation_classify)(uint32_t status,
                                       const uint8_t* body,
                                       size_t body_len,
                                       const uint8_t* operation,
                                       const uint8_t* device,
                                       size_t device_len,
                                       uint32_t* outcome);
  uint32_t (*info)(PhiBuffer* out);
  uint32_t (*planned_ids)(const uint8_t* submission,
                          size_t submission_len,
                          PhiBuffer* out);
  uint32_t (*open)(const uint8_t* request,
                   size_t request_len,
                   uint64_t* handle);
  uint32_t (*submit)(uint64_t handle,
                     const uint8_t* submission,
                     size_t submission_len,
                     uint64_t* ticket);
  uint32_t (*submit_secret)(uint64_t handle,
                            const uint8_t* submission,
                            size_t submission_len,
                            const uint8_t* secret,
                            size_t secret_len,
                            uint64_t* ticket);
  uint32_t (*take_secret)(uint64_t handle,
                          uint64_t ticket,
                          PhiSecretBuffer* out);
  uint32_t (*complete_effect)(uint64_t handle,
                              const uint8_t* completion,
                              size_t completion_len);
  uint32_t (*complete_effect_secret)(uint64_t handle,
                                     uint64_t mount,
                                     uint64_t serial,
                                     const uint8_t* key,
                                     size_t key_len);
  uint32_t (*poll)(uint64_t handle, uint32_t wait_ms, PhiBuffer* out);
  uint32_t (*cancel)(uint64_t handle, uint64_t ticket, uint32_t* cancelled);
  uint32_t (*cancel_mount)(uint64_t handle);
  uint32_t (*begin_close)(uint64_t handle, uint32_t deadline_ms);
  uint32_t (*join_close)(uint64_t handle, uint32_t wait_ms, PhiBuffer* out);
  void (*buffer_free)(PhiBuffer* buffer);
  void (*secret_buffer_free)(PhiSecretBuffer* buffer);
};

// The linked data core's functions.
const CoreAbi& RealCoreAbi();

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_CORE_ABI_H_
