// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/runtime/fake_core_api.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

FakeCoreApi::FakeCoreApi() = default;
FakeCoreApi::~FakeCoreApi() = default;

void FakeCoreApi::SetStatus(std::string_view name, CoreStatus status) {
  statuses_[std::string(name)] = status;
}

void FakeCoreApi::QueuePoll(Answer answer) {
  polls_.push_back(std::move(answer));
}

void FakeCoreApi::QueueJoin(Answer answer) {
  joins_.push_back(std::move(answer));
}

void FakeCoreApi::QueueSecret(uint64_t ticket, std::string secret) {
  secrets_[ticket] = std::move(secret);
}

std::vector<FakeCoreApi::Call> FakeCoreApi::CallsOf(
    std::string_view name) const {
  std::vector<Call> found;
  for (const Call& call : calls_) {
    if (call.name == name) {
      found.push_back(call);
    }
  }
  return found;
}

CoreStatus FakeCoreApi::Record(Call call) {
  const auto status = statuses_.find(call.name);
  calls_.push_back(std::move(call));
  return status == statuses_.end() ? CoreStatus::kOk : status->second;
}

CoreStatus FakeCoreApi::Next(std::deque<Answer>* queue, std::string* out) {
  if (queue->empty()) {
    out->clear();
    return CoreStatus::kOk;
  }
  Answer answer = std::move(queue->front());
  queue->pop_front();
  if (answer.status == CoreStatus::kOk) {
    *out = std::move(answer.bytes);
  }
  return answer.status;
}

CoreStatus FakeCoreApi::Info(std::string* out) {
  const CoreStatus status = Record({"Info", 0, "", 0});
  if (status == CoreStatus::kOk) {
    *out = info;
  }
  return status;
}

CoreStatus FakeCoreApi::PlannedIds(std::string_view submission,
                                   std::string* out) {
  const CoreStatus status =
      Record({"PlannedIds", 0, std::string(submission), 0});
  if (status == CoreStatus::kOk) {
    *out = planned;
  }
  return status;
}

CoreStatus FakeCoreApi::Open(std::string_view request, uint64_t* out) {
  const CoreStatus status = Record({"Open", 0, std::string(request), 0});
  if (status == CoreStatus::kOk) {
    *out = handle;
  }
  return status;
}

CoreStatus FakeCoreApi::Submit(uint64_t on,
                               std::string_view submission,
                               uint64_t* ticket) {
  const CoreStatus status = Record({"Submit", on, std::string(submission), 0});
  if (on_submit) {
    on_submit();
  }
  if (status == CoreStatus::kOk) {
    *ticket = next_ticket_++;
  }
  return status;
}

CoreStatus FakeCoreApi::CompleteEffect(uint64_t on,
                                       std::string_view completion) {
  const CoreStatus status =
      Record({"CompleteEffect", on, std::string(completion), 0});
  if (on_complete_effect) {
    on_complete_effect(completion);
  }
  return status;
}

CoreStatus FakeCoreApi::Poll(uint64_t on, uint32_t wait_ms, std::string* out) {
  const CoreStatus status = Record({"Poll", on, "", wait_ms});
  if (on_poll) {
    on_poll();
  }
  if (status != CoreStatus::kOk) {
    return status;
  }
  return Next(&polls_, out);
}

CoreStatus FakeCoreApi::Cancel(uint64_t on, uint64_t ticket, bool* out) {
  const CoreStatus status = Record({"Cancel", on, "", ticket});
  if (status == CoreStatus::kOk) {
    *out = cancelled;
  }
  return status;
}

CoreStatus FakeCoreApi::CancelMount(uint64_t on) {
  return Record({"CancelMount", on, "", 0});
}

CoreStatus FakeCoreApi::BeginClose(uint64_t on, uint32_t deadline_ms) {
  return Record({"BeginClose", on, "", deadline_ms});
}

CoreStatus FakeCoreApi::JoinClose(uint64_t on,
                                  uint32_t wait_ms,
                                  std::string* out) {
  const CoreStatus status = Record({"JoinClose", on, "", wait_ms});
  if (status != CoreStatus::kOk) {
    return status;
  }
  return Next(&joins_, out);
}

CoreStatus FakeCoreApi::RecordSecret(SecretCall call) {
  const auto status = statuses_.find(call.name);
  secret_calls_.push_back(std::move(call));
  return status == statuses_.end() ? CoreStatus::kOk : status->second;
}

CoreStatus FakeCoreApi::CompleteEffectSecret(uint64_t on,
                                             uint64_t mount,
                                             uint64_t serial,
                                             std::span<const uint8_t> key) {
  SecretCall call;
  call.name = "CompleteEffectSecret";
  call.handle = on;
  call.mount = mount;
  call.serial = serial;
  call.bytes.assign(key.begin(), key.end());
  return RecordSecret(std::move(call));
}

CoreStatus FakeCoreApi::TakeSecret(
    uint64_t on,
    uint64_t ticket,
    const std::function<void(std::span<const uint8_t>)>& use) {
  SecretCall call;
  call.name = "TakeSecret";
  call.handle = on;
  call.ticket = ticket;
  const CoreStatus status = RecordSecret(std::move(call));
  const auto secret = secrets_.find(ticket);
  if (status != CoreStatus::kOk || secret == secrets_.end()) {
    return status;
  }
  const std::string taken = std::move(secret->second);
  secrets_.erase(secret);
  use(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(taken.data()),
                               taken.size()));
  SecretCall free;
  free.name = "FreeSecret";
  free.handle = on;
  free.ticket = ticket;
  secret_calls_.push_back(std::move(free));
  return status;
}

CoreStatus FakeCoreApi::SubmitSecret(uint64_t on,
                                     std::string_view submission,
                                     std::string_view secret,
                                     uint64_t* ticket) {
  SecretCall call;
  call.name = "SubmitSecret";
  call.handle = on;
  call.bytes = std::string(submission);
  call.secret = std::string(secret);
  const auto status = statuses_.find(call.name);
  const CoreStatus answer =
      status == statuses_.end() ? CoreStatus::kOk : status->second;
  if (answer == CoreStatus::kOk) {
    call.ticket = next_ticket_++;
    *ticket = call.ticket;
  }
  secret_calls_.push_back(std::move(call));
  return answer;
}

}  // namespace phi_datacore::runtime
