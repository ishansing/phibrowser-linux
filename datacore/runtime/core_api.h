// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_CORE_API_H_
#define DATACORE_RUNTIME_CORE_API_H_

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace phi_datacore::runtime {

// The status of a call of the data core's account runtime: the numbers of
// phi_core.h's PHI_CORE_* constants (phi_core_api.cc asserts each).
enum class CoreStatus : uint32_t {
  kOk = 0,
  kInvalidArgument = 1,
  kInvalidPayload = 2,
  kIncompatibleEntity = 3,
  kInternalError = 4,
  kTooLarge = 5,
  kInvalidHandle = 6,
  kNotMounted = 7,
  kBusy = 8,
  kRetired = 9,
  kPoisoned = 10,
  kExhausted = 11,
  kUnknownEffect = 12,
};

// The account runtime of the data core (phi_core.h), one method per call,
// with the messages as encoded bytes. An answer is copied into |out| (which
// is cleared first) and the core's buffer is freed before the method
// returns; on an error |out| is left as it was. Poll and JoinClose answer
// OK with an empty |out| when nothing arrived or the worker still runs.
// The real one (phi_core_api.h) is thread-safe as the core's calls are.
//
// The secret calls (phi_core.h, "Secrets") carry a secret as bytes beside
// the message, never in it. They are not pure: a CoreApi that does not
// offer them (a test double of the other calls) answers kInvalidArgument
// and calls nothing.
class CoreApi {
 public:
  virtual ~CoreApi() = default;

  virtual CoreStatus Info(std::string* out) = 0;
  virtual CoreStatus PlannedIds(std::string_view submission,
                                std::string* out) = 0;
  virtual CoreStatus Open(std::string_view request, uint64_t* handle) = 0;
  virtual CoreStatus Submit(uint64_t handle,
                            std::string_view submission,
                            uint64_t* ticket) = 0;
  virtual CoreStatus CompleteEffect(uint64_t handle,
                                    std::string_view completion) = 0;
  virtual CoreStatus Poll(uint64_t handle,
                          uint32_t wait_ms,
                          std::string* out) = 0;
  virtual CoreStatus Cancel(uint64_t handle,
                            uint64_t ticket,
                            bool* cancelled) = 0;
  virtual CoreStatus CancelMount(uint64_t handle) = 0;
  virtual CoreStatus BeginClose(uint64_t handle, uint32_t deadline_ms) = 0;
  virtual CoreStatus JoinClose(uint64_t handle,
                               uint32_t wait_ms,
                               std::string* out) = 0;

  // phi_core_complete_effect_secret_v1: answers the device-key effect of
  // token (|mount|, |serial|) with |key|. The caller wipes its own copy.
  virtual CoreStatus CompleteEffectSecret(uint64_t /*handle*/,
                                          uint64_t /*mount*/,
                                          uint64_t /*serial*/,
                                          std::span<const uint8_t> /*key*/) {
    return CoreStatus::kInvalidArgument;
  }
  // phi_core_take_secret_v1: hands the secret that |ticket| announced to
  // |use|, once, while the core's buffer lives, then wipes and frees it
  // (phi_core_secret_buffer_free_v1). kOk without a call of |use| means
  // that nothing waits. |use| must not keep the span.
  virtual CoreStatus TakeSecret(
      uint64_t /*handle*/,
      uint64_t /*ticket*/,
      const std::function<void(std::span<const uint8_t>)>& /*use*/) {
    return CoreStatus::kInvalidArgument;
  }
  // phi_core_submit_secret_v1: Submit for a submission that travels with
  // |secret| (UTF-8 text). The caller wipes its own copy.
  virtual CoreStatus SubmitSecret(uint64_t /*handle*/,
                                  std::string_view /*submission*/,
                                  std::string_view /*secret*/,
                                  uint64_t* /*ticket*/) {
    return CoreStatus::kInvalidArgument;
  }
};

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_CORE_API_H_
