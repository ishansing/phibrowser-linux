// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DISTILLER_QUEUE_H_
#define CLIENT_DISTILLER_QUEUE_H_

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>

namespace phi_client {

// How long one framework extraction may take, counted from its own start
// (measured: 1 to 25 ms, 7.9 s on a page
// still loading, none while the page shows a JavaScript dialog).
inline constexpr int kDistillerExtractionLimitMs = 10 * 1000;

// What one extraction came to.
struct Distilled {
  enum class Outcome {
    // The framework answered: `json` is OnReaderArticleExtracted's text.
    kAnswered,
    // `start` said the framework will not answer (no such tab).
    kNotStarted,
    // No answer within kDistillerExtractionLimitMs of its start.
    kTimedOut,
  };
  Outcome outcome = Outcome::kNotStarted;
  std::string json;
};

// The framework's Reader extractions (PhiFramework::StartReaderExtraction,
// phi_framework_api.h:1553-1561), ONE at a time in the whole client, the
// others waiting in the order they came. The framework's distiller merges
// the requests for one
// URL into one task (dom_distiller_service.cc:79-101): two at once hand one
// page's article to the other, and one whose page went away leaves the next
// one for that URL unanswered for ever. Hence also: the place is given up
// only when the framework has answered, never when a limit runs out, and
// only two posted tasks after that answer: the framework calls back BEFORE
// it posts the deletion of its request (phi_framework_impl.cc:1555-1559),
// whose viewer handle keeps the merged task alive until then; a task the
// callback posts runs before that deletion, the one it posts in turn after.
//
// A state machine without a clock or a task runner of its own: the caller
// says what time it is, calls Pump from a freshly posted task whenever
// NeedsPump, and Expire at NextDeadline. UI thread.
class DistillerQueue {
 public:
  // Called when the job's turn comes, with the framework request id to use;
  // false when the framework will not call back (nothing was started).
  // May answer through OnExtracted before it returns.
  using Start = std::function<bool(int request_id)>;
  using Done = std::function<void(const Distilled&)>;

  DistillerQueue();
  ~DistillerQueue();
  DistillerQueue(const DistillerQueue&) = delete;
  DistillerQueue& operator=(const DistillerQueue&) = delete;

  // Queues a job at the end; nothing starts here. `done` is called exactly
  // once (maybe from inside `start`), unless Withdraw comes first. Returns
  // the job's id (never 0).
  uint64_t Add(Start start, Done done);
  // The job's caller has answered by itself: one still waiting leaves the
  // queue and never starts; the one under way keeps the place until the
  // framework answers, and `done` is not called. Nothing for an unknown id.
  void Withdraw(uint64_t job);
  // The framework's OnReaderArticleExtracted. Only the request under way is
  // taken; any other id (unknown, old, repeated) is ignored.
  void OnExtracted(int request_id, const std::string& json);
  // From a task posted for it: counts down the wait after an answer, and
  // starts the next job when the place is free.
  void Pump(int64_t now_ms);
  // The request under way that has run over its limit is answered kTimedOut;
  // it keeps the place.
  void Expire(int64_t now_ms);
  // Whether a Pump from a new task is due.
  bool NeedsPump() const;
  // When Expire is next due; none when no answer is owed under way.
  std::optional<int64_t> NextDeadline() const;

 private:
  struct Job {
    uint64_t id = 0;
    Start start;
    Done done;
  };

  std::deque<Job> waiting_;
  // The request under way: its framework id, its job, its answer (empty
  // once answered or withdrawn) and its limit.
  bool under_way_ = false;
  int request_id_ = 0;
  uint64_t job_under_way_ = 0;
  Done done_;
  int64_t deadline_ms_ = 0;
  // Pumps still to come after an answer before the place is free.
  int settling_ = 0;
  uint64_t next_job_ = 1;
  int last_request_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_DISTILLER_QUEUE_H_
