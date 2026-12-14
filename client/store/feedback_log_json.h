// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_FEEDBACK_LOG_JSON_H_
#define CLIENT_STORE_FEEDBACK_LOG_JSON_H_

#include <optional>

#include "base/values.h"
#include "client/feedback_job.h"

namespace phi_client {

// A snapshot record as Mac's Codable writes FeedbackLogSnapshot.File
// (FeedbackLogSnapshot.swift:11-20): a nil optional has no key. The capture
// time is a number of Unix seconds (as createdAt) in the job's manifest and an
// ISO 8601 string (JSONEncoder .iso8601, Mac FeedbackOutbox.swift:713) in
// collection-manifest.json.
base::DictValue FeedbackLogFileToDict(const FeedbackLogFile& file,
                                      bool iso_date);

// The record of a manifest's logSnapshot.primary; nullopt when a key Mac's
// decoder needs is missing or of another type.
std::optional<FeedbackLogFile> FeedbackLogFileFromDict(
    const base::DictValue& dict);

}  // namespace phi_client

#endif  // CLIENT_STORE_FEEDBACK_LOG_JSON_H_
