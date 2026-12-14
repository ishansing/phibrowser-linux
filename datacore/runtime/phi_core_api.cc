// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/runtime/phi_core_api.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "datacore/runtime/core_api.h"
#include "phi_core.h"

namespace phi_datacore::runtime {

namespace {

// CoreStatus repeats phi_core.h's numbers.
constexpr bool Same(CoreStatus status, uint32_t core) {
  return static_cast<uint32_t>(status) == core;
}
static_assert(Same(CoreStatus::kOk, PHI_CORE_OK));
static_assert(Same(CoreStatus::kInvalidArgument, PHI_CORE_INVALID_ARGUMENT));
static_assert(Same(CoreStatus::kInvalidPayload, PHI_CORE_INVALID_PAYLOAD));
static_assert(Same(CoreStatus::kIncompatibleEntity,
                   PHI_CORE_INCOMPATIBLE_ENTITY));
static_assert(Same(CoreStatus::kInternalError, PHI_CORE_INTERNAL_ERROR));
static_assert(Same(CoreStatus::kTooLarge, PHI_CORE_TOO_LARGE));
static_assert(Same(CoreStatus::kInvalidHandle, PHI_CORE_INVALID_HANDLE));
static_assert(Same(CoreStatus::kNotMounted, PHI_CORE_NOT_MOUNTED));
static_assert(Same(CoreStatus::kBusy, PHI_CORE_BUSY));
static_assert(Same(CoreStatus::kRetired, PHI_CORE_RETIRED));
static_assert(Same(CoreStatus::kPoisoned, PHI_CORE_POISONED));
static_assert(Same(CoreStatus::kExhausted, PHI_CORE_EXHAUSTED));
static_assert(Same(CoreStatus::kUnknownEffect, PHI_CORE_UNKNOWN_EFFECT));

CoreStatus ToStatus(uint32_t core) {
  return static_cast<CoreStatus>(core);
}

const uint8_t* Data(std::string_view bytes) {
  return reinterpret_cast<const uint8_t*>(bytes.data());
}

// Copies the core's answer into |out| and frees it (phi_core.h: "copy/read
// the result before freeing"); on an error |out| stays as it was. An
// answer with no bytes clears |out|.
CoreStatus Take(uint32_t core, PhiBuffer* buffer, std::string* out) {
  if (core == PHI_CORE_OK) {
    out->clear();
    if (buffer->data) {
      out->assign(reinterpret_cast<const char*>(buffer->data), buffer->len);
    }
  }
  phi_core_buffer_free_v1(buffer);
  return ToStatus(core);
}

class PhiCoreApi final : public CoreApi {
 public:
  CoreStatus Info(std::string* out) override {
    PhiBuffer buffer = {};
    return Take(phi_core_info_v1(&buffer), &buffer, out);
  }

  CoreStatus PlannedIds(std::string_view submission,
                        std::string* out) override {
    PhiBuffer buffer = {};
    return Take(
        phi_core_planned_ids_v1(Data(submission), submission.size(), &buffer),
        &buffer, out);
  }

  CoreStatus Open(std::string_view request, uint64_t* handle) override {
    return ToStatus(phi_core_open_v1(Data(request), request.size(), handle));
  }

  CoreStatus Submit(uint64_t handle,
                    std::string_view submission,
                    uint64_t* ticket) override {
    return ToStatus(phi_core_submit_v1(handle, Data(submission),
                                       submission.size(), ticket));
  }

  CoreStatus CompleteEffect(uint64_t handle,
                            std::string_view completion) override {
    return ToStatus(phi_core_complete_effect_v1(handle, Data(completion),
                                                completion.size()));
  }

  CoreStatus Poll(uint64_t handle,
                  uint32_t wait_ms,
                  std::string* out) override {
    PhiBuffer buffer = {};
    return Take(phi_core_poll_v1(handle, wait_ms, &buffer), &buffer, out);
  }

  CoreStatus Cancel(uint64_t handle,
                    uint64_t ticket,
                    bool* cancelled) override {
    uint32_t written = 0;
    const uint32_t core = phi_core_cancel_v1(handle, ticket, &written);
    if (core == PHI_CORE_OK) {
      *cancelled = written == 1;
    }
    return ToStatus(core);
  }

  CoreStatus CancelMount(uint64_t handle) override {
    return ToStatus(phi_core_cancel_mount_v1(handle));
  }

  CoreStatus BeginClose(uint64_t handle, uint32_t deadline_ms) override {
    return ToStatus(phi_core_begin_close_v1(handle, deadline_ms));
  }

  CoreStatus JoinClose(uint64_t handle,
                       uint32_t wait_ms,
                       std::string* out) override {
    PhiBuffer buffer = {};
    return Take(phi_core_join_close_v1(handle, wait_ms, &buffer), &buffer, out);
  }

  CoreStatus CompleteEffectSecret(uint64_t handle,
                                  uint64_t mount,
                                  uint64_t serial,
                                  std::span<const uint8_t> key) override {
    return ToStatus(phi_core_complete_effect_secret_v1(handle, mount, serial,
                                                       key.data(), key.size()));
  }

  CoreStatus TakeSecret(
      uint64_t handle,
      uint64_t ticket,
      const std::function<void(std::span<const uint8_t>)>& use) override {
    // phi_core.h, take_secret: |out| starts as {NULL, 0}; OK with it still
    // empty means that nothing waits. The buffer is wiped and freed by
    // phi_core_secret_buffer_free_v1 whatever |use| did.
    PhiSecretBuffer buffer = {};
    const uint32_t core = phi_core_take_secret_v1(handle, ticket, &buffer);
    if (core == PHI_CORE_OK && buffer.data && buffer.len > 0) {
      use(std::span<const uint8_t>(buffer.data, buffer.len));
    }
    phi_core_secret_buffer_free_v1(&buffer);
    return ToStatus(core);
  }

  CoreStatus SubmitSecret(uint64_t handle,
                          std::string_view submission,
                          std::string_view secret,
                          uint64_t* ticket) override {
    return ToStatus(phi_core_submit_secret_v1(handle, Data(submission),
                                              submission.size(), Data(secret),
                                              secret.size(), ticket));
  }
};

}  // namespace

CoreApi& RealCoreApi() {
  // Never destroyed: other threads may still call it while the process
  // exits.
  static PhiCoreApi* const kApi = new PhiCoreApi();
  return *kApi;
}

}  // namespace phi_datacore::runtime
