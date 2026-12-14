// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// The framework's Reader extractions one at a time, each with its own
// 10-second limit from its start; the place is given up only when the framework
// has answered, two posted tasks after it (the framework deletes its request,
// and with it the distiller task merged per URL, only after the callback:
// phi_framework_impl.cc:1555-1559). The clock and the tasks are the test's.

#include "client/distiller_queue.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

class DistillerQueueTest : public testing::Test {
 protected:
  // What one job saw.
  struct Seen {
    std::vector<int> started;  // The request ids its start was given.
    std::vector<Distilled> done;
  };

  // Queues job `name`; its start answers `starts` (and, with `answer_inside`,
  // answers through OnExtracted before it returns).
  uint64_t Add(const std::string& name,
               bool starts = true,
               const std::optional<std::string>& answer_inside = std::nullopt) {
    return queue_.Add(
        [this, name, starts, answer_inside](int request_id) {
          seen_[name].started.push_back(request_id);
          order_.push_back(name);
          if (answer_inside) {
            queue_.OnExtracted(request_id, *answer_inside);
          }
          return starts;
        },
        [this, name](const Distilled& result) {
          seen_[name].done.push_back(result);
        });
  }
  // One posted task that pumps, as the caller runs it whenever the queue
  // asks for one; false when it asked for none.
  bool Turn() {
    if (!queue_.NeedsPump()) {
      return false;
    }
    queue_.Pump(now_ms_);
    return true;
  }
  // The request id job `name` was started with (fails when it was not).
  int RequestOf(const std::string& name) {
    EXPECT_EQ(1u, seen_[name].started.size()) << name;
    return seen_[name].started.empty() ? -1 : seen_[name].started.front();
  }

  DistillerQueue queue_;
  std::map<std::string, Seen> seen_;
  std::vector<std::string> order_;
  int64_t now_ms_ = 50'000;
};

// One under way; the others start in the order they came, each after
// the one before it was answered.
TEST_F(DistillerQueueTest, OneAtATimeInTheOrderTheyCame) {
  Add("a");
  Add("b");
  Add("c");
  EXPECT_TRUE(order_.empty());  // Nothing starts inside Add.
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a"}), order_);
  queue_.OnExtracted(RequestOf("a"), R"({"ok":true})");
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a", "b"}), order_);
  queue_.OnExtracted(RequestOf("b"), R"({"ok":true})");
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a", "b", "c"}), order_);
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kAnswered, seen_["a"].done[0].outcome);
  EXPECT_EQ(R"({"ok":true})", seen_["a"].done[0].json);
}

// The framework posts the deletion of its request after its callback: the
// next job starts in the SECOND task after the answer, never in the first
// (which would run before that deletion).
TEST_F(DistillerQueueTest, TheNextStartsTwoTasksAfterTheAnswer) {
  Add("a");
  Add("b");
  ASSERT_TRUE(Turn());
  queue_.OnExtracted(RequestOf("a"), "{}");
  EXPECT_EQ(1u, seen_["a"].done.size());
  ASSERT_TRUE(Turn());
  EXPECT_EQ(1u, order_.size());
  ASSERT_TRUE(Turn());
  EXPECT_EQ((std::vector<std::string>{"a", "b"}), order_);
  EXPECT_FALSE(Turn());
}

// So also for a job that comes after the answer, with nobody waiting then.
TEST_F(DistillerQueueTest, AJobThatComesJustAfterAnAnswerWaitsTooForTheTasks) {
  Add("a");
  ASSERT_TRUE(Turn());
  queue_.OnExtracted(RequestOf("a"), "{}");
  Add("b");
  ASSERT_TRUE(Turn());
  EXPECT_EQ(1u, order_.size());
  ASSERT_TRUE(Turn());
  EXPECT_EQ(2u, order_.size());
}

// A start the framework refused (no such tab: StartReaderExtraction false)
// is answered kNotStarted and frees the place: nothing will call back.
TEST_F(DistillerQueueTest, ARefusedStartIsAnsweredAndTheNextGoes) {
  Add("a", /*starts=*/false);
  Add("b");
  ASSERT_TRUE(Turn());
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kNotStarted, seen_["a"].done[0].outcome);
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a", "b"}), order_);
}

// The framework answers before StartReaderExtraction returns for a page it
// cannot distil (PhiReaderExtractionRequest::Start, Finish(nullptr)): one
// answer, and the place waits for the two tasks all the same.
TEST_F(DistillerQueueTest, AnAnswerFromInsideTheStartIsTakenOnce) {
  Add("a", /*starts=*/true, R"({"ok":false,"error":"no_article_detected"})");
  Add("b");
  ASSERT_TRUE(Turn());
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kAnswered, seen_["a"].done[0].outcome);
  EXPECT_EQ(1u, order_.size());
  ASSERT_TRUE(Turn());
  ASSERT_TRUE(Turn());
  EXPECT_EQ(2u, order_.size());
}

// 10 s from the extraction's OWN start (not from entering the queue);
// at the limit the job is answered kTimedOut and the place stays taken.
TEST_F(DistillerQueueTest, TheLimitCountsFromTheStartAndKeepsThePlace) {
  Add("a");
  Add("b");
  EXPECT_FALSE(queue_.NextDeadline().has_value());
  now_ms_ += 3000;  // Waiting time is not counted.
  ASSERT_TRUE(Turn());
  ASSERT_EQ(std::optional<int64_t>(now_ms_ + 10'000), queue_.NextDeadline());
  queue_.Expire(now_ms_ + 9'999);
  EXPECT_TRUE(seen_["a"].done.empty());
  now_ms_ += 10'000;
  queue_.Expire(now_ms_);
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kTimedOut, seen_["a"].done[0].outcome);
  EXPECT_FALSE(queue_.NextDeadline().has_value());
  // b still waits: the framework has not answered a.
  while (Turn()) {
  }
  EXPECT_EQ(1u, order_.size());
  queue_.Expire(now_ms_ + 60'000);
  EXPECT_EQ(1u, seen_["a"].done.size());
}

// A callback after its job was answered by the limit gives no second answer
// (the late article goes nowhere) and frees the place.
TEST_F(DistillerQueueTest, ALateAnswerIsDroppedAndFreesThePlace) {
  Add("a");
  Add("b");
  ASSERT_TRUE(Turn());
  now_ms_ += 10'000;
  queue_.Expire(now_ms_);
  queue_.OnExtracted(RequestOf("a"), R"({"ok":true,"title":"late"})");
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kTimedOut, seen_["a"].done[0].outcome);
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a", "b"}), order_);
  // b's limit is its own, from its start now.
  EXPECT_EQ(std::optional<int64_t>(now_ms_ + 10'000), queue_.NextDeadline());
}

// The limit and the callback in the same turn: whichever is handled first
// answers, the other gives nothing.
TEST_F(DistillerQueueTest, TheLimitAndTheAnswerTogetherAnswerOnce) {
  Add("a");
  ASSERT_TRUE(Turn());
  now_ms_ += 10'000;
  queue_.Expire(now_ms_);
  queue_.OnExtracted(RequestOf("a"), "{}");
  ASSERT_EQ(1u, seen_["a"].done.size());
  EXPECT_EQ(Distilled::Outcome::kTimedOut, seen_["a"].done[0].outcome);

  Add("b");
  while (Turn()) {
  }
  now_ms_ += 10'000;
  queue_.OnExtracted(RequestOf("b"), R"({"ok":true})");
  queue_.Expire(now_ms_);
  ASSERT_EQ(1u, seen_["b"].done.size());
  EXPECT_EQ(Distilled::Outcome::kAnswered, seen_["b"].done[0].outcome);
}

// Only the request under way is taken: an unknown id, a repeated one and
// that of a request answered before are ignored.
TEST_F(DistillerQueueTest, OnlyTheRequestUnderWayIsTaken) {
  Add("a");
  Add("b");
  ASSERT_TRUE(Turn());
  const int a = RequestOf("a");
  queue_.OnExtracted(a + 100, R"({"ok":true})");
  queue_.OnExtracted(0, R"({"ok":true})");
  queue_.OnExtracted(-1, R"({"ok":true})");
  EXPECT_TRUE(seen_["a"].done.empty());
  queue_.OnExtracted(a, "{}");
  queue_.OnExtracted(a, "{}");
  EXPECT_EQ(1u, seen_["a"].done.size());
  while (Turn()) {
  }
  const int b = RequestOf("b");
  EXPECT_NE(a, b);
  queue_.OnExtracted(a, "{}");  // An old id, while b is under way.
  EXPECT_TRUE(seen_["b"].done.empty());
  queue_.OnExtracted(b, "{}");
  EXPECT_EQ(1u, seen_["b"].done.size());
}

// Withdraw: a waiting job leaves the queue and never starts; the one under
// way is not answered but keeps the place until the framework answers.
TEST_F(DistillerQueueTest, AWithdrawnJobIsNeverAnswered) {
  const uint64_t a = Add("a");
  const uint64_t b = Add("b");
  Add("c");
  ASSERT_TRUE(Turn());
  queue_.Withdraw(b);
  queue_.Withdraw(a);
  EXPECT_FALSE(queue_.NextDeadline().has_value());
  now_ms_ += 60'000;
  queue_.Expire(now_ms_);
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a"}), order_);
  queue_.OnExtracted(RequestOf("a"), "{}");
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"a", "c"}), order_);
  EXPECT_TRUE(seen_["a"].done.empty());
  EXPECT_TRUE(seen_["b"].done.empty());
  EXPECT_TRUE(seen_["b"].started.empty());
  queue_.Withdraw(12345);  // Unknown: nothing.
}

// An answer may queue or withdraw a job (the caller answers its agent from
// inside `done`).
TEST_F(DistillerQueueTest, AnAnswerMayAddAndWithdraw) {
  uint64_t b = 0;
  queue_.Add(
      [this](int request_id) {
        seen_["a"].started.push_back(request_id);
        return true;
      },
      [this, &b](const Distilled&) {
        queue_.Withdraw(b);
        Add("c");
      });
  b = Add("b");
  ASSERT_TRUE(Turn());
  queue_.OnExtracted(RequestOf("a"), "{}");
  while (Turn()) {
  }
  EXPECT_EQ((std::vector<std::string>{"c"}), order_);
}

// Job ids are never 0 and never repeat; request ids never repeat.
TEST_F(DistillerQueueTest, IdsAreNeverReused) {
  std::vector<uint64_t> jobs;
  jobs.reserve(5);
  for (int i = 0; i < 5; ++i) {
    jobs.push_back(Add("j" + std::to_string(i)));
  }
  std::vector<int> requests;
  requests.reserve(5);
  for (int i = 0; i < 5; ++i) {
    while (Turn()) {
    }
    const int request = RequestOf("j" + std::to_string(i));
    requests.push_back(request);
    queue_.OnExtracted(request, "{}");
  }
  for (size_t i = 0; i < jobs.size(); ++i) {
    EXPECT_NE(0u, jobs[i]);
    EXPECT_GT(requests[i], 0);
    for (size_t j = 0; j < i; ++j) {
      EXPECT_NE(jobs[i], jobs[j]);
      EXPECT_NE(requests[i], requests[j]);
    }
  }
}

}  // namespace
}  // namespace phi_client
