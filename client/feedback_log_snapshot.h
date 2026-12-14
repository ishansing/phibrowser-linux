// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_LOG_SNAPSHOT_H_
#define CLIENT_FEEDBACK_LOG_SNAPSHOT_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "client/feedback_job.h"

namespace phi_client {

// The browser's own log in a feedback report (Mac
// FeedbackOutbox.swift captureLogSnapshot :604-646, collectLatestLogArchive
// Items :774-794 and :911-1004). Written in client/store/feedback_log_
// snapshot.cc, which has the core's directory and file calls.

// The most of a log a report takes (Mac FeedbackSentinelLogCollector.
// perStreamBytes, FeedbackLogSnapshot.swift:27).
inline constexpr int64_t kFeedbackLogBytes = int64_t{5} * 1024 * 1024;

// Mac's texts of a log directory with nothing to take (:919-931, :943-953).
inline constexpr char kFeedbackPhiLogsMissingText[] =
    "PhiLogs directory was not found at feedback submission time.\n";
inline constexpr char kFeedbackPhiLogsEmptyText[] =
    "PhiLogs directory was empty at feedback submission time.\n";

// Which file of the log directory a report takes (Mac :983-1009): the
// regular file with the newest modification time, equal times by name.
struct PhiLogChoice {
  enum class Kind {
    kMissing,     // The directory does not exist.
    kEmpty,       // It has no regular file.
    kFile,        // `name` is the file.
    kUnreadable,  // The directory cannot be listed: `error` is its errno.
  };
  Kind kind = Kind::kMissing;
  std::string name;
  int error = 0;
};
PhiLogChoice ChoosePhiLog(const std::string& directory);

// What a test may do between the choice's file being opened and its bytes
// being read (a log that grows, a rotation).
struct FeedbackLogHooks {
  std::function<void()> after_open;
};

// Takes the snapshot into `job_root`/logs/primary and returns its records,
// the system logs first (when `system_logs` is not empty), then the newest
// log of `phi_logs_dir` or the text that says there is none. A file that
// cannot be read or written is a record with a status and no relative path:
// this never fails the Send. `now`: the records' capture time.
std::vector<FeedbackLogFile> CaptureFeedbackLogs(
    const std::string& phi_logs_dir,
    const std::string& system_logs,
    const std::string& job_root,
    int64_t now,
    const FeedbackLogHooks& hooks = {});

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_LOG_SNAPSHOT_H_
