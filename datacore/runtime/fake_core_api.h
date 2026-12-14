// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_RUNTIME_FAKE_CORE_API_H_
#define DATACORE_RUNTIME_FAKE_CORE_API_H_

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

// A CoreApi for the unit tests (never in the library): it answers what the
// test scripted and records every call with its bytes. One thread only.
class FakeCoreApi final : public CoreApi {
 public:
  // One recorded call: its name (the method's), the handle it named and
  // the bytes or numbers it carried.
  struct Call {
    std::string name;
    uint64_t handle = 0;
    std::string bytes;
    uint64_t number = 0;  // ticket, wait_ms or deadline_ms

    bool operator==(const Call&) const = default;
  };
  // One answer of Poll or JoinClose: a status and, when kOk, the bytes
  // (empty: nothing arrived / still running).
  struct Answer {
    CoreStatus status = CoreStatus::kOk;
    std::string bytes;
  };

  // One recorded secret call (the fields its call carries; the rest stay
  // 0 or empty). A test's secrets are fake values.
  struct SecretCall {
    std::string name;  // CompleteEffectSecret, TakeSecret, FreeSecret (the
                       // free after a handed-over secret), SubmitSecret.
    uint64_t handle = 0;
    uint64_t mount = 0;   // CompleteEffectSecret: the token's.
    uint64_t serial = 0;  // CompleteEffectSecret: the token's.
    uint64_t ticket = 0;  // TakeSecret, FreeSecret; SubmitSecret's answer.
    std::string bytes;    // The key, or SubmitSecret's submission.
    std::string secret;   // SubmitSecret's secret.

    bool operator==(const SecretCall&) const = default;
  };

  FakeCoreApi();
  ~FakeCoreApi() override;

  // The status the named method answers from now on (kOk by default).
  void SetStatus(std::string_view name, CoreStatus status);
  // Queues one answer of Poll / JoinClose; an empty queue answers kOk with
  // nothing.
  void QueuePoll(Answer answer);
  void QueueJoin(Answer answer);

  // Keeps |secret| as the secret that TakeSecret of |ticket| hands over,
  // once.
  void QueueSecret(uint64_t ticket, std::string secret);

  // The calls so far, and those of one name.
  const std::vector<Call>& calls() const { return calls_; }
  std::vector<Call> CallsOf(std::string_view name) const;
  // The secret calls so far, apart from calls().
  const std::vector<SecretCall>& secret_calls() const { return secret_calls_; }

  // Answers of the other calls.
  std::string info;        // Info's bytes.
  std::string planned;     // PlannedIds' bytes.
  uint64_t handle = 7;     // What Open writes.
  bool cancelled = false;  // What Cancel writes.
  // Run inside Poll / Submit before they answer (re-entry tests).
  std::function<void()> on_poll;
  std::function<void()> on_submit;
  // Run inside CompleteEffect with the answer's bytes, after it was
  // recorded (a test's core goes on when the host answered an effect).
  std::function<void(std::string_view completion)> on_complete_effect;

  CoreStatus Info(std::string* out) override;
  CoreStatus PlannedIds(std::string_view submission, std::string* out) override;
  CoreStatus Open(std::string_view request, uint64_t* handle) override;
  CoreStatus Submit(uint64_t handle,
                    std::string_view submission,
                    uint64_t* ticket) override;
  CoreStatus CompleteEffect(uint64_t handle,
                            std::string_view completion) override;
  CoreStatus Poll(uint64_t handle, uint32_t wait_ms, std::string* out) override;
  CoreStatus Cancel(uint64_t handle, uint64_t ticket, bool* cancelled) override;
  CoreStatus CancelMount(uint64_t handle) override;
  CoreStatus BeginClose(uint64_t handle, uint32_t deadline_ms) override;
  CoreStatus JoinClose(uint64_t handle,
                       uint32_t wait_ms,
                       std::string* out) override;
  CoreStatus CompleteEffectSecret(uint64_t handle,
                                  uint64_t mount,
                                  uint64_t serial,
                                  std::span<const uint8_t> key) override;
  CoreStatus TakeSecret(
      uint64_t handle,
      uint64_t ticket,
      const std::function<void(std::span<const uint8_t>)>& use) override;
  CoreStatus SubmitSecret(uint64_t handle,
                          std::string_view submission,
                          std::string_view secret,
                          uint64_t* ticket) override;

 private:
  CoreStatus Record(Call call);
  static CoreStatus Next(std::deque<Answer>* queue, std::string* out);

  // Records |call| among the secret calls and answers its name's status.
  CoreStatus RecordSecret(SecretCall call);

  std::vector<Call> calls_;
  std::vector<SecretCall> secret_calls_;
  std::map<uint64_t, std::string> secrets_;
  std::map<std::string, CoreStatus, std::less<>> statuses_;
  std::deque<Answer> polls_;
  std::deque<Answer> joins_;
  uint64_t next_ticket_ = 1;
};

}  // namespace phi_datacore::runtime

#endif  // DATACORE_RUNTIME_FAKE_CORE_API_H_
