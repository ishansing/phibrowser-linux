// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_OUTBOX_H_
#define CLIENT_FEEDBACK_OUTBOX_H_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/feedback_job.h"

namespace phi_client {

// The queue's side of the upload (Mac
// FeedbackOutbox.swift): a job's manifest as the uploader reads and rewrites
// it, the account service's request bodies and answers, and the job
// directory's files. Written in client/store/feedback_outbox.cc, which has
// the core's JSON reader and writer and its durable write.

// An entry of the manifest's preparedAttachments (Mac
// FeedbackOutboxUploadAttachment, :1814-1825).
struct FeedbackPreparedAttachment {
  std::string id;
  std::string relative_path;  // In the job's directory.
  std::string filename;
  std::string mime_type;
  int64_t size = 0;
  std::string attachment_type;  // "screenshot", "log" or "other" (FV2:13-17).
  bool required = true;
  std::string status;  // "queued", "uploaded" or "failed".
  int retry_count = 0;
  std::string object_key;  // "" for none.
};

// What the uploader reads of a manifest and writes back. `text` is the
// manifest as read: what the uploader does not change (the metadata, the
// sources, keys it does not know) is written back from it.
struct FeedbackOutboxManifest {
  std::string text;
  std::string id;
  std::string status;
  int retry_count = 0;
  std::string description;
  std::string contact_email;  // "" when the manifest has none.
  std::string last_error;     // "" for none: no lastError key.
  std::optional<int> archive_strategy_version;
  // Unix seconds: when Send stored the job, and when it
  // may be tried next (Mac nextAttemptAt, :1802; none: at once).
  int64_t created_at = 0;
  std::optional<int64_t> next_attempt_at;
  // The copies of the images and files the user attached, in the
  // order of the form.
  std::vector<FeedbackSourceEntry> source_images;
  std::vector<FeedbackSourceEntry> source_files;
  std::optional<FeedbackSourceEntry> system_logs;
  // Mac logSnapshot.primary (FeedbackOutbox.swift:1804): none for a job
  // queued without one, which is packaged from system_logs alone (Mac's
  // legacyLogSnapshot, :650-664).
  std::optional<std::vector<FeedbackLogFile>> log_snapshot;
  std::vector<FeedbackPreparedAttachment> prepared;
};

// Mac FeedbackOutbox.archiveStrategyVersion (:216).
inline constexpr int kFeedbackArchiveStrategyVersion = 7;

// nullopt when the text is not a manifest Mac's decoder would take (Mac
// FeedbackOutboxManifest, :1779-1805: every key that is not optional there).
std::optional<FeedbackOutboxManifest> ParseFeedbackOutboxManifest(
    const std::string& text);

// The manifest `manifest.text` with the status, retryCount, lastError,
// archiveStrategyVersion, nextAttemptAt and preparedAttachments of
// `manifest`, pretty printed with sorted keys (Mac :462-467).
std::string FeedbackOutboxManifestJson(const FeedbackOutboxManifest& manifest);

// collection-manifest.json of a job that has only saved sources (Mac
// legacyLogSnapshot :650-664, collectionManifestItem :710-716): one record of
// the saved system logs, captured at `captured_at` (Unix seconds).
std::string FeedbackCollectionManifestJson(const FeedbackSourceEntry& logs,
                                           int64_t captured_at);

// collection-manifest.json of a job with a snapshot (Mac collectionManifestItem
// :710-716): the records, as they are in the manifest, the dates ISO 8601.
std::string FeedbackCollectionManifestJson(
    const std::vector<FeedbackLogFile>& records);

// The presign request's body (Mac FV2:19-35).
std::string FeedbackPresignBody(
    const std::vector<FeedbackPreparedAttachment>& attachments);

// An entry of the presign answer (Mac FV2:37-51).
struct FeedbackPresigned {
  std::string filename;
  std::string object_key;
  std::string upload_url;
  std::vector<std::pair<std::string, std::string>> headers;
};

// The submit request's body (Mac FV2:57-85): the manifest's description,
// contact email and metadata, and the uploaded attachments.
std::string FeedbackSubmitBody(
    const FeedbackOutboxManifest& manifest,
    const std::vector<FeedbackPreparedAttachment>& uploaded);

// An answer of the account service: "" and the data when it reads as Mac's
// Response<T> (Models/Response.swift:6-10) with code 0, else the error's
// text. The texts never hold the body.
std::string ParseFeedbackPresignAnswer(const std::string& body,
                                       std::vector<FeedbackPresigned>* out);
std::string ParseFeedbackSubmitAnswer(const std::string& body,
                                      int64_t* feedback_id);

// The texts of the failures that are not the server's (Linux choices:
// Mac shows APIError's generic description, which has no text of its own).
inline constexpr char kFeedbackUnreadableAnswer[] =
    "The account service's answer could not be read.";
inline constexpr char kFeedbackNoAccessToken[] =
    "No access token is available for the account service.";
// Mac FeedbackOutboxError (:192, :198).
inline constexpr char kFeedbackInvalidManifest[] =
    "The feedback job could not be read.";
std::string FeedbackUploadFailedError(const std::string& what);
// Mac's sentence, then what happened to the PUT (Windows
// phi_feedback_outbox.cc:1186-1195 tells "could not be sent" from "refused
// (HTTP n)"): no address, no header.
std::string FeedbackUploadFailedError(const std::string& what,
                                      const std::string& kind);
std::string FeedbackPutNotSentError();
std::string FeedbackPutNoAnswerError();
std::string FeedbackPutStatusError(int status);
std::string FeedbackHttpError(int status);
std::string FeedbackTransportError();
std::string FeedbackServerCodeError(int64_t code);

// The job directories of the account's queue (<account_dir>/feedbackOutbox),
// in name order (Mac :1503-1510): directories only, not hidden ones. None
// when there is no queue; nullopt when it could not be read (Mac :1522-1525).
std::optional<std::vector<std::string>> FeedbackJobDirectories(
    const std::string& account_dir);
// The whole file, or nullopt.
std::optional<std::string> ReadFeedbackFile(const std::string& path);
// The file's size, or nullopt when it is not a regular file.
std::optional<int64_t> FeedbackFileSize(const std::string& path);
// Written durably and atomically (the core's WriteFileDurable).
bool WriteFeedbackFile(const std::string& path, const std::string& bytes);
// Removes the directory and what it holds; true when it is gone.
bool RemoveFeedbackDirectory(const std::string& path);
bool MakeFeedbackDirectory(const std::string& path);

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_OUTBOX_H_
