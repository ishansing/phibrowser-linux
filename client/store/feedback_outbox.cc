// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The queue's side of the upload (client/feedback_outbox.h). In client/store
// for the core's JSON reader and writer and its durable write.

#include "client/feedback_outbox.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/store/feedback_log_json.h"
#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

constexpr char kOutbox[] = "feedbackOutbox";  // Mac :217

std::string Pretty(const base::ValueView& value) {
  std::string json;
  base::JSONWriter::WriteWithOptions(
      value,
      base::JSONWriter::OPTIONS_PRETTY_PRINT |
          base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION,
      &json);
  return json;
}

std::string Compact(const base::ValueView& value) {
  std::string json;
  base::JSONWriter::WriteWithOptions(
      value, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION, &json);
  return json;
}

// A time of the manifest: a number of Unix seconds (Mac encodes a Date as a
// number), its whole seconds.
std::optional<int64_t> Seconds(const base::Value* value) {
  if (!value || !(value->is_int() || value->is_double())) {
    return std::nullopt;
  }
  const double d = value->GetDouble();
  if (!(d >= -9007199254740992.0 && d <= 9007199254740992.0)) {
    return std::nullopt;
  }
  return static_cast<int64_t>(std::floor(d));
}

// A JSON number that is a whole number (Swift's Int and Int64 decode only
// those): the core's reader gives an int or, past 2^31, a double.
std::optional<int64_t> WholeNumber(const base::Value* value) {
  if (!value) {
    return std::nullopt;
  }
  if (value->is_int()) {
    return value->GetInt();
  }
  if (value->is_double()) {
    const double d = value->GetDouble();
    if (d >= -9007199254740992.0 && d <= 9007199254740992.0 &&
        static_cast<double>(static_cast<int64_t>(d)) == d) {
      return static_cast<int64_t>(d);
    }
  }
  return std::nullopt;
}

std::optional<FeedbackSourceEntry> SourceEntry(const base::Value& value) {
  if (!value.is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = value.GetDict();
  const std::string* path = dict.FindString("relativePath");
  const std::string* filename = dict.FindString("filename");
  const std::string* mime = dict.FindString("mimeType");
  const std::optional<int64_t> size = WholeNumber(dict.Find("size"));
  if (!path || !filename || !mime || !size) {
    return std::nullopt;
  }
  return FeedbackSourceEntry{*path, *filename, *mime, *size};
}

// A list of source entries, all readable; false when it is not.
bool SourceList(const base::DictValue& manifest,
                const char* key,
                std::vector<FeedbackSourceEntry>* out) {
  const base::ListValue* list = manifest.FindList(key);
  if (!list) {
    return false;
  }
  for (const base::Value& item : *list) {
    std::optional<FeedbackSourceEntry> entry = SourceEntry(item);
    if (!entry) {
      return false;
    }
    out->push_back(std::move(*entry));
  }
  return true;
}

std::optional<FeedbackPreparedAttachment> Prepared(const base::Value& value) {
  if (!value.is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = value.GetDict();
  FeedbackPreparedAttachment out;
  const std::string* id = dict.FindString("id");
  const std::string* path = dict.FindString("relativePath");
  const std::string* filename = dict.FindString("filename");
  const std::string* mime = dict.FindString("mimeType");
  const std::optional<int64_t> size = WholeNumber(dict.Find("size"));
  const std::string* type = dict.FindString("attachmentType");
  const std::optional<bool> required = dict.FindBool("required");
  const std::string* status = dict.FindString("status");
  const std::optional<int64_t> retries = WholeNumber(dict.Find("retryCount"));
  if (!id || !path || !filename || !mime || !size || !type || !required ||
      !status || !retries) {
    return std::nullopt;
  }
  // Mac FV2:13-17 and :1815-1819: the only values its decoder takes.
  if ((*type != "screenshot" && *type != "log" && *type != "other") ||
      (*status != "queued" && *status != "uploaded" && *status != "failed")) {
    return std::nullopt;
  }
  out.id = *id;
  out.relative_path = *path;
  out.filename = *filename;
  out.mime_type = *mime;
  out.size = *size;
  out.attachment_type = *type;
  out.required = *required;
  out.status = *status;
  out.retry_count = static_cast<int>(*retries);
  if (const std::string* key = dict.FindString("objectKey")) {
    out.object_key = *key;
  }
  return out;
}

base::DictValue PreparedDict(const FeedbackPreparedAttachment& attachment) {
  base::DictValue dict;
  dict.Set("id", attachment.id);
  dict.Set("relativePath", attachment.relative_path);
  dict.Set("filename", attachment.filename);
  dict.Set("mimeType", attachment.mime_type);
  dict.Set("size", static_cast<double>(attachment.size));
  dict.Set("attachmentType", attachment.attachment_type);
  dict.Set("required", attachment.required);
  dict.Set("status", attachment.status);
  dict.Set("retryCount", attachment.retry_count);
  if (!attachment.object_key.empty()) {
    dict.Set("objectKey", attachment.object_key);
  }
  return dict;
}

// Mac's statuses (:1780-1787).
bool KnownStatus(const std::string& status) {
  for (const char* known : {"queued", "preparing", "uploading", "submitting",
                            "submitted", "failedWaitingRetry"}) {
    if (status == known) {
      return true;
    }
  }
  return false;
}

// Mac's Response<T> (Models/Response.swift:6-10): "" and the data, or the
// error's text.
std::string ResponseData(const std::string& body,
                         const base::DictValue** data,
                         std::optional<base::DictValue>* holder) {
  *holder = base::JSONReader::ReadDict(body, base::JSON_PARSE_RFC);
  if (!*holder) {
    return kFeedbackUnreadableAnswer;
  }
  const std::optional<int64_t> code = WholeNumber((*holder)->Find("code"));
  if (!code || !(*holder)->FindString("message")) {
    return kFeedbackUnreadableAnswer;
  }
  // API:890-892, :936-938: a code other than 0 is the server's error. Mac
  // decodes `data` first (the whole Response<T>); an answer with an error
  // code rarely carries data of the success's shape, so the code is looked
  // at first here: either way it is the try's error.
  if (*code != 0) {
    return FeedbackServerCodeError(*code);
  }
  *data = (*holder)->FindDict("data");
  return *data ? std::string() : std::string(kFeedbackUnreadableAnswer);
}

int RemoveEntry(const char* path,
                const struct stat* /*info*/,
                int /*flag*/,
                struct FTW* /*ftw*/) {
  return ::remove(path) == 0 ? 0 : -1;
}

}  // namespace

std::optional<FeedbackOutboxManifest> ParseFeedbackOutboxManifest(
    const std::string& text) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  FeedbackOutboxManifest manifest;
  manifest.text = text;
  const std::string* id = dict->FindString("id");
  const std::string* description = dict->FindString("description");
  const std::string* status = dict->FindString("status");
  const std::optional<int64_t> retries = WholeNumber(dict->Find("retryCount"));
  const base::ListValue* prepared = dict->FindList("preparedAttachments");
  if (!id || !description || !status || !KnownStatus(*status) || !retries ||
      !prepared || !Seconds(dict->Find("createdAt")) ||
      !dict->FindDict("metadata") ||
      !SourceList(*dict, "sourceImages", &manifest.source_images) ||
      !SourceList(*dict, "sourceFiles", &manifest.source_files)) {
    return std::nullopt;
  }
  manifest.id = *id;
  manifest.description = *description;
  manifest.status = *status;
  manifest.retry_count = static_cast<int>(*retries);
  manifest.created_at = *Seconds(dict->Find("createdAt"));
  if (const base::Value* next = dict->Find("nextAttemptAt")) {
    manifest.next_attempt_at = Seconds(next);
    if (!manifest.next_attempt_at) {
      return std::nullopt;
    }
  }
  if (const std::string* email = dict->FindString("contactEmail")) {
    manifest.contact_email = *email;
  }
  if (const std::string* error = dict->FindString("lastError")) {
    manifest.last_error = *error;
  }
  if (const std::optional<int64_t> version =
          WholeNumber(dict->Find("archiveStrategyVersion"))) {
    manifest.archive_strategy_version = static_cast<int>(*version);
  }
  if (const base::Value* logs = dict->Find("chromiumSystemLogs")) {
    manifest.system_logs = SourceEntry(*logs);
    if (!manifest.system_logs) {
      return std::nullopt;
    }
  }
  if (const base::Value* snapshot = dict->Find("logSnapshot")) {
    // Mac's FeedbackLogSnapshot (FeedbackLogSnapshot.swift:23-26): both lists
    // are keys its decoder needs; an unreadable one is an unreadable job.
    const base::DictValue* snapshot_dict =
        snapshot->is_dict() ? &snapshot->GetDict() : nullptr;
    const base::ListValue* primary =
        snapshot_dict ? snapshot_dict->FindList("primary") : nullptr;
    if (!primary || !snapshot_dict->FindList("sentinel")) {
      return std::nullopt;
    }
    std::vector<FeedbackLogFile> files;
    for (const base::Value& item : *primary) {
      std::optional<FeedbackLogFile> file =
          item.is_dict() ? FeedbackLogFileFromDict(item.GetDict())
                         : std::nullopt;
      if (!file) {
        return std::nullopt;
      }
      files.push_back(std::move(*file));
    }
    manifest.log_snapshot = std::move(files);
  }
  for (const base::Value& item : *prepared) {
    std::optional<FeedbackPreparedAttachment> attachment = Prepared(item);
    if (!attachment) {
      return std::nullopt;
    }
    manifest.prepared.push_back(std::move(*attachment));
  }
  return manifest;
}

std::string FeedbackOutboxManifestJson(const FeedbackOutboxManifest& manifest) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(manifest.text, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::string();
  }
  dict->Set("status", manifest.status);
  dict->Set("retryCount", manifest.retry_count);
  // A nil optional has no key (Swift's Codable).
  if (manifest.last_error.empty()) {
    dict->Remove("lastError");
  } else {
    dict->Set("lastError", manifest.last_error);
  }
  if (manifest.archive_strategy_version) {
    dict->Set("archiveStrategyVersion", *manifest.archive_strategy_version);
  }
  // As createdAt (store/feedback_job.cc); none: no key (Mac :1603).
  if (manifest.next_attempt_at) {
    dict->Set("nextAttemptAt", static_cast<double>(*manifest.next_attempt_at));
  } else {
    dict->Remove("nextAttemptAt");
  }
  base::ListValue prepared;
  for (const FeedbackPreparedAttachment& attachment : manifest.prepared) {
    prepared.Append(PreparedDict(attachment));
  }
  dict->Set("preparedAttachments", std::move(prepared));
  return Pretty(*dict);
}

std::string FeedbackCollectionManifestJson(const FeedbackSourceEntry& logs,
                                           int64_t captured_at) {
  // Mac legacyLogSnapshot (:650-664): the saved system logs as a record.
  FeedbackLogFile record;
  record.archive_path = "system_logs.txt";
  record.relative_path = logs.relative_path;
  record.original_bytes = logs.size;
  record.collected_bytes = logs.size;
  record.status = "legacy_saved_source";
  record.captured_at = captured_at;
  return FeedbackCollectionManifestJson(std::vector<FeedbackLogFile>{record});
}

std::string FeedbackCollectionManifestJson(
    const std::vector<FeedbackLogFile>& records) {
  // Mac collectionManifestItem (:710-716): the records, keys sorted, the
  // dates as JSONEncoder's .iso8601.
  base::ListValue list;
  for (const FeedbackLogFile& record : records) {
    list.Append(FeedbackLogFileToDict(record, /*iso_date=*/true));
  }
  return Pretty(list);
}

std::string FeedbackPresignBody(
    const std::vector<FeedbackPreparedAttachment>& attachments) {
  base::ListValue list;
  for (const FeedbackPreparedAttachment& attachment : attachments) {
    base::DictValue entry;
    entry.Set("filename", attachment.filename);
    entry.Set("mime_type", attachment.mime_type);
    entry.Set("size", static_cast<double>(attachment.size));
    entry.Set("attachment_type", attachment.attachment_type);
    list.Append(std::move(entry));
  }
  base::DictValue body;
  body.Set("attachments", std::move(list));
  return Compact(body);
}

std::string FeedbackSubmitBody(
    const FeedbackOutboxManifest& manifest,
    const std::vector<FeedbackPreparedAttachment>& uploaded) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(manifest.text, base::JSON_PARSE_RFC);
  base::DictValue body;
  // Linux-only: a report says where it came from.
  body.Set("description", "[Linux] " + manifest.description);
  if (!manifest.contact_email.empty()) {
    body.Set("contact_email", manifest.contact_email);
  }
  if (dict) {
    if (base::DictValue* metadata = dict->FindDict("metadata")) {
      body.Set("metadata", std::move(*metadata));
    }
  }
  base::ListValue list;
  for (const FeedbackPreparedAttachment& attachment : uploaded) {
    base::DictValue entry;
    entry.Set("object_key", attachment.object_key);
    entry.Set("filename", attachment.filename);
    entry.Set("mime_type", attachment.mime_type);
    entry.Set("size", static_cast<double>(attachment.size));
    entry.Set("attachment_type", attachment.attachment_type);
    list.Append(std::move(entry));
  }
  body.Set("attachments", std::move(list));
  return Compact(body);
}

std::string ParseFeedbackPresignAnswer(const std::string& body,
                                       std::vector<FeedbackPresigned>* out) {
  std::optional<base::DictValue> holder;
  const base::DictValue* data = nullptr;
  std::string error = ResponseData(body, &data, &holder);
  if (!error.empty()) {
    return error;
  }
  const base::ListValue* list = data->FindList("attachments");
  if (!list) {
    return kFeedbackUnreadableAnswer;
  }
  std::vector<FeedbackPresigned> entries;
  for (const base::Value& item : *list) {
    // FV2:37-51: every member is required.
    const base::DictValue* dict = item.GetIfDict();
    const std::string* filename = dict ? dict->FindString("filename") : nullptr;
    const std::string* key = dict ? dict->FindString("object_key") : nullptr;
    const std::string* url = dict ? dict->FindString("upload_url") : nullptr;
    const base::DictValue* headers = dict ? dict->FindDict("headers") : nullptr;
    if (!filename || !key || !url || !headers ||
        !WholeNumber(dict->Find("expires_in"))) {
      return kFeedbackUnreadableAnswer;
    }
    FeedbackPresigned entry{*filename, *key, *url, {}};
    for (const auto [name, value] : *headers) {
      if (!value.is_string()) {
        return kFeedbackUnreadableAnswer;
      }
      entry.headers.emplace_back(name, value.GetString());
    }
    entries.push_back(std::move(entry));
  }
  *out = std::move(entries);
  return std::string();
}

std::string ParseFeedbackSubmitAnswer(const std::string& body,
                                      int64_t* feedback_id) {
  std::optional<base::DictValue> holder;
  const base::DictValue* data = nullptr;
  std::string error = ResponseData(body, &data, &holder);
  if (!error.empty()) {
    return error;
  }
  // FV2:145-154.
  const std::optional<int64_t> id = WholeNumber(data->Find("feedback_id"));
  if (!id || !data->FindString("unique_report_identifier") ||
      !WholeNumber(data->Find("attachment_count"))) {
    return kFeedbackUnreadableAnswer;
  }
  *feedback_id = *id;
  return std::string();
}

std::string FeedbackUploadFailedError(const std::string& what) {
  return "A required feedback attachment failed to upload: " + what + ".";
}

std::string FeedbackUploadFailedError(const std::string& what,
                                      const std::string& kind) {
  return FeedbackUploadFailedError(what) + " " + kind;
}

std::string FeedbackPutNotSentError() {
  return "The upload request was not sent.";
}

std::string FeedbackPutNoAnswerError() {
  return "The upload server did not answer.";
}

std::string FeedbackPutStatusError(int status) {
  return "The upload server answered HTTP status " + std::to_string(status) +
         ".";
}

std::string FeedbackHttpError(int status) {
  return "The account service answered HTTP status " + std::to_string(status) +
         ".";
}

std::string FeedbackTransportError() {
  return "The account service could not be reached.";
}

std::string FeedbackServerCodeError(int64_t code) {
  return "The account service answered code " + std::to_string(code) + ".";
}

std::optional<std::vector<std::string>> FeedbackJobDirectories(
    const std::string& account_dir) {
  std::vector<std::string> names;
  const std::string root = account_dir + "/" + kOutbox;
  DIR* dir = ::opendir(root.c_str());
  if (!dir) {
    // Mac creates the queue's directory first (:1504): none is an empty
    // queue, not a failed scan.
    if (errno == ENOENT) {
      return names;
    }
    return std::nullopt;
  }
  while (const struct dirent* entry = ::readdir(dir)) {
    const std::string name = entry->d_name;
    // Mac :1505-1509: no hidden entries, directories only.
    if (name.empty() || name[0] == '.') {
      continue;
    }
    struct stat st{};
    if (::lstat((root + "/" + name).c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      names.push_back(name);
    }
  }
  ::closedir(dir);
  std::sort(names.begin(), names.end());
  for (std::string& name : names) {
    name = root + "/" + name;
  }
  return names;
}

std::optional<std::string> ReadFeedbackFile(const std::string& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    return std::nullopt;
  }
  std::string bytes;
  std::array<char, 65536> buffer{};
  for (;;) {
    const ssize_t got = ::read(fd, buffer.data(), buffer.size());
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got < 0) {
      ::close(fd);
      return std::nullopt;
    }
    if (got == 0) {
      break;
    }
    bytes.append(buffer.data(), static_cast<size_t>(got));
  }
  ::close(fd);
  return bytes;
}

std::optional<int64_t> FeedbackFileSize(const std::string& path) {
  struct stat st{};
  if (::lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    return std::nullopt;
  }
  return static_cast<int64_t>(st.st_size);
}

bool WriteFeedbackFile(const std::string& path, const std::string& bytes) {
  return port::WriteFileDurable(path, bytes);
}

bool RemoveFeedbackDirectory(const std::string& path) {
  nftw(path.c_str(), RemoveEntry, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
  struct stat st{};
  return ::lstat(path.c_str(), &st) != 0;
}

bool MakeFeedbackDirectory(const std::string& path) {
  return MakeDirectories(path);
}

}  // namespace phi_client
