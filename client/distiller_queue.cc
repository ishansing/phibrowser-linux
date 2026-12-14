// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/distiller_queue.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace phi_client {

namespace {

// The tasks after an answer before the next extraction may start: the
// framework's callback runs before it posts the deletion of its request
// (phi_framework_impl.cc:1555-1559), so a task the callback posts runs
// before that deletion and the one that task posts after it.
constexpr int kTasksAfterAnAnswer = 2;

}  // namespace

DistillerQueue::DistillerQueue() = default;
DistillerQueue::~DistillerQueue() = default;

uint64_t DistillerQueue::Add(Start start, Done done) {
  const uint64_t id = next_job_++;
  waiting_.push_back({id, std::move(start), std::move(done)});
  return id;
}

void DistillerQueue::Withdraw(uint64_t job) {
  if (under_way_ && job == job_under_way_) {
    done_ = nullptr;
    return;
  }
  const auto it = std::find_if(waiting_.begin(), waiting_.end(),
                               [job](const Job& j) { return j.id == job; });
  if (it != waiting_.end()) {
    waiting_.erase(it);
  }
}

void DistillerQueue::OnExtracted(int request_id, const std::string& json) {
  if (!under_way_ || request_id != request_id_) {
    return;
  }
  under_way_ = false;
  settling_ = kTasksAfterAnAnswer;
  const Done done = std::move(done_);
  done_ = nullptr;
  if (done) {
    done({Distilled::Outcome::kAnswered, json});
  }
}

void DistillerQueue::Pump(int64_t now_ms) {
  if (settling_ > 0) {
    --settling_;
    if (settling_ > 0) {
      return;
    }
  }
  if (under_way_ || waiting_.empty()) {
    return;
  }
  Job job = std::move(waiting_.front());
  waiting_.pop_front();
  // A request id the framework has not been given in this run (one
  // extraction at a time, a few a minute at most: it does not wrap).
  last_request_ =
      last_request_ == std::numeric_limits<int>::max() ? 1 : last_request_ + 1;
  const int request_id = last_request_;
  under_way_ = true;
  request_id_ = request_id;
  job_under_way_ = job.id;
  done_ = std::move(job.done);
  deadline_ms_ = now_ms + kDistillerExtractionLimitMs;
  // The framework may answer (OnExtracted) before Start returns.
  const bool started = job.start(request_id);
  if (started || !under_way_ || request_id_ != request_id) {
    return;
  }
  // Nothing will call back: answered, and the place is free at once.
  under_way_ = false;
  const Done done = std::move(done_);
  done_ = nullptr;
  if (done) {
    done({Distilled::Outcome::kNotStarted, ""});
  }
}

void DistillerQueue::Expire(int64_t now_ms) {
  if (!under_way_ || !done_ || now_ms < deadline_ms_) {
    return;
  }
  // The place stays taken until the framework answers.
  const Done done = std::move(done_);
  done_ = nullptr;
  done({Distilled::Outcome::kTimedOut, ""});
}

bool DistillerQueue::NeedsPump() const {
  return settling_ > 0 || (!under_way_ && !waiting_.empty());
}

std::optional<int64_t> DistillerQueue::NextDeadline() const {
  if (!under_way_ || !done_) {
    return std::nullopt;
  }
  return deadline_ms_;
}

}  // namespace phi_client
