// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_JOB_H_
#define CLIENT_FEEDBACK_JOB_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/i18n.h"

namespace phi_client {

// An attachment of the form (Mac FeedbackDraft
// Attachment): a chosen file, by its path, or a pasted image, by its PNG.
struct FeedbackAttachment {
  std::string filename;  // As the form lists it.
  bool is_image = false;
  std::string path;  // A chosen file's absolute path; "" for a pasted image.
  std::string png;   // A pasted image's bytes.
};

// One file of a job's log snapshot (Mac FeedbackLogSnapshot.File,
// FeedbackLogSnapshot.swift:11-20): what the report's logs.zip holds of one
// log, and how it was cut.
struct FeedbackLogFile {
  std::string archive_path;   // In logs.zip, "PhiLogs/<name>".
  std::string relative_path;  // In the job's directory; "" when not saved.
  std::optional<int64_t> original_bytes;  // Unset: not known.
  int64_t offset = 0;                     // Where the bytes taken began.
  int64_t collected_bytes = 0;
  bool truncated = false;
  // "collected", "empty", "legacy_saved_source", or "unavailable_errno_<n>"
  // (Mac Sentinel's failureStatus, FeedbackLogSnapshot.swift:236-239).
  std::string status;
  int64_t captured_at = 0;  // Unix seconds.
};

// One feedback report queued on the device (Mac
// FeedbackOutbox.swift). Written in client/store/feedback_job.cc, which has
// the core's JSON writer and file calls.
struct FeedbackJob {
  std::string id;           // NewFeedbackJobId(); also the trace id.
  int64_t created_at = 0;   // Seconds since the Unix epoch.
  std::string description;  // As typed; stored trimmed.
  std::string page_url;     // Stored trimmed; empty: no page.url.
  std::string page_title;
  std::string contact_email;  // Empty: no contactEmail.
  // Chromium's system logs; unset or empty: no logs file.
  std::optional<std::string> system_logs;
  // The metadata's values (Mac makeMetadata, :1265-1295).
  std::string version;
  std::string build_number;
  std::string channel;
  bool use_ntp = true;
  std::string locale;
  std::string os_version;
  // Which Linux the report ran on: metadata.extra's
  // further keys; an empty one is left out of the report. Never the host
  // name, a user name, a home path or the environment as a whole.
  std::string os_name;           // os-release PRETTY_NAME, else NAME.
  std::string os_id;             // os-release ID.
  std::string cpu_arch;          // uname machine.
  std::string kernel_version;    // uname release.
  std::string desktop;           // XDG_CURRENT_DESKTOP.
  std::string session_type;      // XDG_SESSION_TYPE.
  std::string input_method;      // InputMethodOf (feedback_ui.h).
  std::string chromium_version;  // The framework's chrome/VERSION.
  std::string framework_commit;  // The framework commit built against.
  std::vector<FeedbackAttachment> attachments;
  // The browser's own log directory (<user data dir>/Phi/PhiLogs). Set: Send
  // takes the snapshot of the newest log into the job (Mac captureLogSnapshot,
  // FeedbackOutbox.swift:424, :604-646); unset: no snapshot, the job is
  // packaged from its system logs only (as a job queued before the log
  // snapshot came).
  std::optional<std::string> phi_logs_dir;
};

// Mac FeedbackOutboxError's texts (:187-190).
// These constants hold catalog keys (client/i18n.h); FeedbackText() gives the
// text.
inline constexpr char kFeedbackNoAccountError[] =
    "linux.feedback.noAccountError";
inline constexpr char kFeedbackEmptyError[] = "linux.feedback.emptyError";
// A Linux choice: a directory or file that could not be written. Mac
// shows the file system's own error text there (FeedbackViewController.
// swift:158-161, error.localizedDescription).
inline constexpr char kFeedbackSaveError[] = "linux.feedback.saveError";

// What a chosen file is (Mac FeedbackSelected
// AttachmentInfo, FeedbackOutbox.swift:237-263).
struct FeedbackFileInfo {
  int64_t size = 0;
  std::string mime_type;
  bool is_image = false;
};

// Mac's text for anything but a regular file (:251).
inline constexpr char kFeedbackOnlyRegularFiles[] =
    "linux.feedback.onlyRegularFiles";

// The text of a feedback error constant above, in the current language.
inline std::string FeedbackText(std::string_view key) {
  return std::string(i18n::T(key));
}

// The most a chosen file may have (Mac :212).
inline constexpr int64_t kFeedbackMaxFileBytes = int64_t{10} * 1024 * 1024;

// Mac selectedAttachmentInfo (:237-263) for the file at `path`, without
// following a symbolic link: "" and `*info` filled when it may be attached,
// else the error's text (Mac's texts, :196, :251; the system's when the file
// cannot be looked at).
std::string CheckFeedbackFile(const std::string& path, FeedbackFileInfo* info);

// The last component of `path`, the name a chosen file is listed and told
// by (Mac URL.lastPathComponent).
std::string FeedbackFileName(const std::string& path);

// "<name> is larger than 10 MB." (Mac :196).
std::string FeedbackTooLargeError(const std::string& name);

// The alert's text for the files that could not be added, each "<name>:
// <error>": the first three a line each, then "+N more" (Mac :77-81).
std::string JoinAttachmentErrors(const std::vector<std::string>& errors);

// The paths of OnFilesChosen's JSON array (shell interface rule 55); the
// members that are not strings are left out, nothing for anything else.
std::vector<std::string> ParseFeedbackPaths(std::string_view json);

// The PNG whose base64 is `base64` (a pasted image): false, and
// `*png` untouched, when it is not base64 or not a PNG.
bool DecodeFeedbackPng(std::string_view base64, std::string* png);

// An entry of the manifest's sourceImages or sourceFiles (Mac
// FeedbackOutboxSourceAttachment, :1807-1812): the copy's path in the job's
// directory, its name, type and size.
struct FeedbackSourceEntry {
  std::string relative_path;
  std::string filename;
  std::string mime_type;
  int64_t size = 0;
};

// The job's manifest.json: Mac's keys (:1779-1812), pretty printed with sorted
// keys (:462-467). `system_logs_size` is the size of logs/system_logs.txt,
// unset when the job has no such file; `source_images` and `source_files`
// the entries of the copied attachments.
std::string FeedbackManifestJson(
    const FeedbackJob& job,
    std::optional<int64_t> system_logs_size,
    const std::vector<FeedbackSourceEntry>& source_images = {},
    const std::vector<FeedbackSourceEntry>& source_files = {},
    const std::optional<std::vector<FeedbackLogFile>>& log_snapshot =
        std::nullopt);

// Writes the job to <account_dir>/feedbackOutbox/<id>/: its subdirectories
// images, files, logs and prepared, logs/system_logs.txt when there is text,
// then, only when `same_account` still says true, manifest.json last and
// atomically (Mac :303-325, :327-440). Returns "" when the job is complete,
// else the error's text; a failure anywhere removes the job's directory.
std::string WriteFeedbackJob(const std::string& account_dir,
                             const FeedbackJob& job,
                             const std::function<bool()>& same_account);

// The data directory of the signed-in account `sub` under the user data
// directory: <user_data_dir>/Phi/users/<the core's AccountDirName(sub)>, where
// its local store is (client/store/core_space_source.h; Mac Account.
// userDataStorage, the parent of feedbackOutbox, FeedbackOutbox.swift:223-225).
std::string FeedbackAccountDir(const std::string& user_data_dir,
                               const std::string& sub);

// A new job id: an RFC 4122 version 4 UUID in upper case (Mac UUID()
// .uuidString, :304).
std::string NewFeedbackJobId();

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_JOB_H_
