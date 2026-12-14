// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/write_channel.h"

#include <sys/random.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "client/store/data_core/data_core_mount.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/mount.h"

namespace phi_client::data_core {

namespace {

using runtime::CoreStatus;

std::string StatusName(CoreStatus status) {
  switch (status) {
    case CoreStatus::kNotMounted:
      return "NOT_MOUNTED";
    case CoreStatus::kBusy:
      return "BUSY";
    case CoreStatus::kRetired:
      return "RETIRED";
    case CoreStatus::kPoisoned:
      return "POISONED";
    default:
      return std::to_string(static_cast<unsigned>(status));
  }
}

}  // namespace

bool RandomOperation(std::string* operation) {
  std::string bytes(16, '\0');
  size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t got = getrandom(bytes.data() + done, bytes.size() - done, 0);
    if (got <= 0) {
      return false;
    }
    done += static_cast<size_t>(got);
  }
  *operation = std::move(bytes);
  return true;
}

std::string Unwritten(const host_v1::Completed& completed) {
  switch (completed.result.index()) {
    case host_v1::Completed::kOutcome: {
      const host_v1::Outcome& outcome =
          std::get<host_v1::Completed::kOutcome>(completed.result);
      if (const host_v1::Rejection* rejection =
              std::get_if<host_v1::Outcome::kRejected>(&outcome.kind)) {
        return "rejected " +
               std::to_string(static_cast<unsigned>(rejection->code));
      }
      if (outcome.kind.index() == host_v1::Outcome::kUnchanged) {
        return "unchanged";
      }
      return "outcome " + std::to_string(outcome.kind.index());
    }
    case host_v1::Completed::kFailed:
      return "store error " +
             std::to_string(static_cast<unsigned>(
                 std::get<host_v1::Completed::kFailed>(completed.result).code));
    case host_v1::Completed::kCancelled:
      return "cancelled";
    case host_v1::Completed::kInterrupted:
      return "interrupted";
    case host_v1::Completed::kRetired:
      return "retired";
    case host_v1::Completed::kSpaceDeletion:
      switch (std::get<host_v1::Completed::kSpaceDeletion>(completed.result)
                  .state) {
        case host_v1::SpaceDeletionState::kDeleted:
          return "DELETED";
        case host_v1::SpaceDeletionState::kNotDeleted:
          return "NOT_DELETED";
        case host_v1::SpaceDeletionState::kImporting:
          return "IMPORTING";
        case host_v1::SpaceDeletionState::kLastSpace:
          return "LAST_SPACE";
        case host_v1::SpaceDeletionState::kUnknown:
          return "UNKNOWN";
        default:
          return "deletion state unspecified";
      }
    default:
      return "answer " + std::to_string(completed.result.index());
  }
}

void LogUnwritten(const char* call, const std::string& what) {
  std::fprintf(stderr, "[PhiClient] data core: %s was not written (%s)\n", call,
               what.c_str());
}

std::optional<host_v1::Completed> WriteChannel::Execute(
    host_v1::Command command,
    const model::Families& reads,
    std::string* why) {
  host_v1::Submission submission;
  host_v1::ExecuteCommand& execute =
      submission.work.emplace<host_v1::Submission::kExecute>();
  if (!RandomOperation(&execute.operation)) {
    *why = "no operation id";
    return std::nullopt;
  }
  execute.command = std::move(command);
  return Run(std::move(submission), reads, why);
}

std::optional<host_v1::Completed> WriteChannel::DeleteSpace(
    const std::string& operation,
    const std::string& space,
    const model::Families& reads,
    std::string* why) {
  host_v1::Submission submission;
  host_v1::DeleteSpace& deletion =
      submission.work.emplace<host_v1::Submission::kDeleteSpace>();
  deletion.operation = operation;
  deletion.space = space;
  return Run(std::move(submission), reads, why);
}

std::string WriteChannel::store() const {
  return mount_ ? mount_->store() : std::string();
}

std::optional<host_v1::Completed> WriteChannel::Submit(
    host_v1::Submission work,
    const model::Families& reads,
    std::string* why) {
  return Run(std::move(work), reads, why);
}

std::optional<host_v1::Completed> WriteChannel::Run(
    host_v1::Submission submission,
    const model::Families& reads,
    std::string* why) {
  submitted_ = false;
  if (writing_) {
    // Cannot happen from the controller: the source holds its notices while
    // a write waits (data_core_source.cc), so nothing calls in meanwhile.
    *why = "another write is waiting";
    return std::nullopt;
  }
  if (ended_ || !mount_) {
    *why = "the mount ended";
    return std::nullopt;
  }
  if (auto* execute =
          std::get_if<host_v1::Submission::kExecute>(&submission.work)) {
    execute->store = mount_->store();
  } else if (auto* deletion = std::get_if<host_v1::Submission::kDeleteSpace>(
                 &submission.work)) {
    deletion->store = mount_->store();
  } else if (auto* mark = std::get_if<host_v1::Submission::kMarkRowSeen>(
                 &submission.work)) {
    mark->store = mount_->store();
  }
  const runtime::Mount::SubmitResult submitted = mount_->Submit(submission);
  if (submitted.status != CoreStatus::kOk) {
    *why = "not accepted (" + StatusName(submitted.status) + ")";
    return std::nullopt;
  }
  submitted_ = true;
  writing_ = true;
  ticket_ = submitted.ticket;
  answer_.reset();
  mount_->WaitUntil([&] { return answer_ && !model_.Pending(reads); });
  writing_ = false;
  if (!answer_) {
    *why = "the mount ended";
    return std::nullopt;
  }
  std::optional<host_v1::Completed> answer = std::move(answer_);
  answer_.reset();
  return answer;
}

void WriteChannel::OnCompleted(const host_v1::Completed& completed) {
  if (writing_ && !answer_ && completed.ticket == ticket_) {
    answer_ = completed;
  }
}

}  // namespace phi_client::data_core
