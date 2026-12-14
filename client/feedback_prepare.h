// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_PREPARE_H_
#define CLIENT_FEEDBACK_PREPARE_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "client/feedback_job.h"
#include "client/feedback_outbox.h"

namespace phi_client {

// The attachments of a report, prepared as Mac prepares them (Mac
// FeedbackOutbox.swift prepareAttachments :474-504,
// prepareImageAttachments :506-542, prepareUserFileAttachments :824-839,
// makeZipAttachments :1075-1147, bucketArchiveItems :1150-1170). A pure
// plan: what is to be uploaded and the bytes of the archives to write; the
// uploader writes them.

// Mac FeedbackV2Limits (FV2:8-11) and FeedbackOutbox (:207-214).
struct FeedbackPrepareLimits {
  int64_t max_attachment_bytes = int64_t{20} * 1024 * 1024;
  // What an archive's items may add up to: the limit less 512 KiB.
  int64_t zip_planning_bytes = int64_t{20} * 1024 * 1024 - int64_t{512} * 1024;
  size_t max_submit = 10;
  size_t max_logs = 5;
};

// An attachment of the plan: its manifest record, and the bytes to write at
// record.relative_path of the job's directory. No bytes: the file is there
// already (the copy of an image the user attached, which is sent as it is).
struct FeedbackPlannedAttachment {
  FeedbackPreparedAttachment record;
  std::optional<std::string> bytes;
};

// How the plan sees the job's saved copies of the user's files.
struct FeedbackSourceAccess {
  // The copy is there and has the size the manifest records.
  std::function<bool(const FeedbackSourceEntry&)> exists;
  // The copy's bytes; nullopt when it is missing or has another size.
  std::function<std::optional<std::string>(const FeedbackSourceEntry&)> read;
};

// Mac prepareAttachments: `logs` (cut to limits.max_logs), then the images,
// then the files, the whole list cut to limits.max_submit. Returns "" and
// fills `out`, or the failure's text: an image over the limit (Mac encodes it
// again as JPEG, :584-602; no image of this size can be attached on Linux,
// so it fails like Mac's failed re-encoding, :194), a copy that is missing.
// What Mac logs as a warning goes to `warnings`. An archive that is cut is
// never written: it is not in `out`. `now`: the archives' time stamp.
std::string PlanFeedbackAttachments(
    std::vector<FeedbackPlannedAttachment> logs,
    const std::vector<FeedbackSourceEntry>& images,
    const std::vector<FeedbackSourceEntry>& files,
    const FeedbackSourceAccess& access,
    int64_t now,
    const FeedbackPrepareLimits& limits,
    std::vector<FeedbackPlannedAttachment>* out,
    std::vector<std::string>* warnings);

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_PREPARE_H_
