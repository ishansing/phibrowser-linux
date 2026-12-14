// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The feedback job on disk (client/feedback_job.h). In client/store for the
// core's JSON writer, its durable write and its UUIDs.

#include "client/feedback_job.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/feedback_log_snapshot.h"
#include "client/i18n.h"
#include "client/phi_local_store.h"
#include "client/store/feedback_log_json.h"
#include "client/store/make_directories.h"
#include "client/trim.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

constexpr char kOutbox[] = "feedbackOutbox";       // Mac :217
constexpr char kManifest[] = "manifest.json";      // Mac :218
constexpr char kSystemLogs[] = "system_logs.txt";  // Mac :219

int RemoveEntry(const char* path,
                const struct stat* /*info*/,
                int /*flag*/,
                struct FTW* /*ftw*/) {
  return ::remove(path) == 0 ? 0 : -1;
}

void RemoveTree(const std::string& path) {
  nftw(path.c_str(), RemoveEntry, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
}

// Linux's choice: the MIME type by the name's extension, in any case; Mac asks
// the system's type of the file (UTType, :259-262). A type starting with
// "image/" is an image.
std::string FeedbackMimeType(const std::string& name) {
  static constexpr std::pair<std::string_view, std::string_view> kTypes[] = {
      {"avif", "image/avif"}, {"bmp", "image/bmp"},
      {"gif", "image/gif"},   {"heic", "image/heic"},
      {"heif", "image/heif"}, {"ico", "image/vnd.microsoft.icon"},
      {"jpeg", "image/jpeg"}, {"jpg", "image/jpeg"},
      {"png", "image/png"},   {"svg", "image/svg+xml"},
      {"tif", "image/tiff"},  {"tiff", "image/tiff"},
      {"webp", "image/webp"}, {"json", "application/json"},
      {"log", "text/plain"},  {"pdf", "application/pdf"},
      {"txt", "text/plain"},  {"zip", "application/zip"},
  };
  const size_t dot = name.rfind('.');
  if (dot != std::string::npos && dot > 0) {
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    for (const auto& [key, type] : kTypes) {
      if (ext == key) {
        return std::string(type);
      }
    }
  }
  return "application/octet-stream";  // Mac :262.
}

base::ListValue SourceList(const std::vector<FeedbackSourceEntry>& entries) {
  base::ListValue list;
  for (const FeedbackSourceEntry& entry : entries) {
    base::DictValue dict;
    dict.Set("relativePath", entry.relative_path);
    dict.Set("filename", entry.filename);
    dict.Set("mimeType", entry.mime_type);
    dict.Set("size", static_cast<double>(entry.size));
    list.Append(std::move(dict));
  }
  return list;
}

// Mac sanitizedFilename (:1410-1417).
std::string SanitizedFilename(const std::string& filename) {
  std::string cleaned = filename;
  for (char& c : cleaned) {
    if (c == '/' || c == ':' || c == '\\') {
      c = '-';
    }
  }
  cleaned = TrimSpaces(cleaned);
  return cleaned.empty() ? "attachment" : cleaned;
}

// Mac uniqueFilename (:1397-1408): "base-2.ext", "base-3.ext", ... until
// nothing in `directory` has the name.
std::string UniqueFilename(const std::string& filename,
                           const std::string& directory) {
  const std::string sanitized = SanitizedFilename(filename);
  const size_t dot = sanitized.rfind('.');
  const bool has_ext = dot != std::string::npos && dot > 0;
  const std::string base = has_ext ? sanitized.substr(0, dot) : sanitized;
  const std::string ext = has_ext ? sanitized.substr(dot) : std::string();
  std::string name = sanitized;
  struct stat st{};
  for (int index = 2; ::lstat((directory + "/" + name).c_str(), &st) == 0;
       ++index) {
    name = base + "-" + std::to_string(index) + ext;
  }
  return name;
}

// The bytes of the chosen file at `path`, checked again as it is opened
// (Mac :376): "" when read, else the error's text. The file is only read.
std::string ReadChosenFile(const std::string& path, std::string* bytes) {
  FeedbackFileInfo info;
  std::string error = CheckFeedbackFile(path, &info);
  if (!error.empty()) {
    return error;
  }
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    return FeedbackText(kFeedbackSaveError);
  }
  struct stat st{};
  if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    ::close(fd);
    return FeedbackText(kFeedbackOnlyRegularFiles);
  }
  if (st.st_size > kFeedbackMaxFileBytes) {
    ::close(fd);
    return FeedbackTooLargeError(FeedbackFileName(path));
  }
  bytes->clear();
  std::array<char, 65536> buffer{};
  for (;;) {
    const ssize_t got = ::read(fd, buffer.data(), buffer.size());
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got < 0 || bytes->size() + static_cast<size_t>(got) >
                       static_cast<size_t>(kFeedbackMaxFileBytes)) {
      ::close(fd);
      return got < 0 ? FeedbackText(kFeedbackSaveError)
                     : FeedbackTooLargeError(FeedbackFileName(path));
    }
    if (got == 0) {
      break;
    }
    bytes->append(buffer.data(), static_cast<size_t>(got));
  }
  ::close(fd);
  return std::string();
}

}  // namespace

std::string FeedbackManifestJson(
    const FeedbackJob& job,
    std::optional<int64_t> system_logs_size,
    const std::vector<FeedbackSourceEntry>& source_images,
    const std::vector<FeedbackSourceEntry>& source_files,
    const std::optional<std::vector<FeedbackLogFile>>& log_snapshot) {
  // Mac makeMetadata (:1265-1295), shape FeedbackV2.swift:87-141.
  base::DictValue browser;
  browser.Set("name", "Phi Browser");
  browser.Set("version", job.version);
  browser.Set("channel", job.channel);
  browser.Set("revision", job.build_number);
  browser.Set("ai_enabled", false);
  browser.Set("use_ntp", job.use_ntp);
  base::DictValue page;
  const std::string url = TrimSpaces(job.page_url);
  if (!url.empty()) {
    page.Set("url", url);
  }
  if (!job.page_title.empty()) {
    page.Set("title", job.page_title);
  }
  base::DictValue context;
  context.Set("category", "issue-report");
  context.Set("locale", job.locale);
  context.Set("trace_id", job.id);
  base::DictValue extra;
  extra.Set("build_number", job.build_number);
  extra.Set("os_version", job.os_version);
  // Which Linux it ran on; a value not found is left out, as Mac's optional
  // maps are (FeedbackOutbox.swift:1250-1263).
  for (const auto& [key, value] :
       {std::pair<const char*, const std::string*>{"os_name", &job.os_name},
        {"os_id", &job.os_id},
        {"cpu_arch", &job.cpu_arch},
        {"kernel_version", &job.kernel_version},
        {"desktop", &job.desktop},
        {"session_type", &job.session_type},
        {"input_method", &job.input_method},
        {"chromium_version", &job.chromium_version},
        {"framework_commit", &job.framework_commit}}) {
    if (!value->empty()) {
      extra.Set(key, *value);
    }
  }
  base::DictValue metadata;
  metadata.Set("browser", std::move(browser));
  metadata.Set("page", std::move(page));
  metadata.Set("client_context", std::move(context));
  metadata.Set("components", base::ListValue());
  metadata.Set("extra", std::move(extra));

  // Mac :407-423; a nil optional has no key, as Swift's Codable writes it.
  base::DictValue manifest;
  manifest.Set("id", job.id);
  manifest.Set("createdAt", static_cast<double>(job.created_at));
  manifest.Set("description", TrimSpaces(job.description));
  if (!job.contact_email.empty()) {
    manifest.Set("contactEmail", job.contact_email);
  }
  manifest.Set("metadata", std::move(metadata));
  manifest.Set("sourceImages", SourceList(source_images));
  manifest.Set("sourceFiles", SourceList(source_files));
  if (system_logs_size) {
    // Mac :396-405.
    base::DictValue logs;
    logs.Set("relativePath", std::string("logs/") + kSystemLogs);
    logs.Set("filename", kSystemLogs);
    logs.Set("mimeType", "text/plain");
    logs.Set("size", static_cast<double>(*system_logs_size));
    manifest.Set("chromiumSystemLogs", std::move(logs));
  }
  if (log_snapshot) {
    // Mac :1804, FeedbackLogSnapshot.swift:23-26; Linux has no Sentinel.
    base::ListValue primary;
    for (const FeedbackLogFile& file : *log_snapshot) {
      primary.Append(FeedbackLogFileToDict(file, /*iso_date=*/false));
    }
    base::DictValue snapshot;
    snapshot.Set("primary", std::move(primary));
    snapshot.Set("sentinel", base::ListValue());
    manifest.Set("logSnapshot", std::move(snapshot));
  }
  manifest.Set("preparedAttachments", base::ListValue());
  manifest.Set("status", "queued");
  manifest.Set("retryCount", 0);
  std::string json;
  base::JSONWriter::WriteWithOptions(
      manifest,
      base::JSONWriter::OPTIONS_PRETTY_PRINT |
          base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION,
      &json);
  return json;
}

std::string WriteFeedbackJob(const std::string& account_dir,
                             const FeedbackJob& job,
                             const std::function<bool()>& same_account) {
  // Mac :114-117.
  if (TrimSpaces(job.description).empty()) {
    return FeedbackText(kFeedbackEmptyError);
  }
  const std::string root = account_dir + "/" + kOutbox + "/" + job.id;
  // Mac prepareJob's directories (:340-348).
  bool ok = true;
  for (const char* sub : {"images", "files", "logs", "prepared"}) {
    ok = ok && MakeDirectories(root + "/" + sub);
  }
  // Mac :350-394: the attachments, before the logs. The user's chosen files
  // are only read.
  std::vector<FeedbackSourceEntry> images;
  std::vector<FeedbackSourceEntry> files;
  for (const FeedbackAttachment& attachment : job.attachments) {
    if (!ok) {
      break;
    }
    std::string bytes;
    std::string mime_type = "image/png";
    bool is_image = attachment.is_image;
    if (attachment.path.empty()) {
      bytes = attachment.png;
    } else {
      const std::string error = ReadChosenFile(attachment.path, &bytes);
      if (!error.empty()) {
        RemoveTree(root);
        return error;
      }
      mime_type = FeedbackMimeType(FeedbackFileName(attachment.path));
      is_image = is_image || mime_type.starts_with("image/");
    }
    const char* dir = is_image ? "images" : "files";
    const std::string name =
        UniqueFilename(attachment.filename, root + "/" + dir);
    const std::string relative = std::string(dir) + "/" + name;
    ok = port::WriteFileDurable(root + "/" + relative, bytes);
    (is_image ? images : files)
        .push_back(
            {relative, name, mime_type, static_cast<int64_t>(bytes.size())});
  }
  std::optional<int64_t> logs_size;
  if (ok && job.system_logs && !job.system_logs->empty()) {
    ok =
        port::WriteFileDurable(root + "/logs/" + kSystemLogs, *job.system_logs);
    logs_size = static_cast<int64_t>(job.system_logs->size());
  }
  if (!ok) {
    RemoveTree(root);
    return FeedbackText(kFeedbackSaveError);
  }
  // Mac :424-427: the snapshot of the browser's log, taken now, with the job;
  // a retry never takes another. A log that cannot be read is a record with
  // a state, it does not fail the Send.
  std::optional<std::vector<FeedbackLogFile>> snapshot;
  if (job.phi_logs_dir) {
    snapshot = CaptureFeedbackLogs(*job.phi_logs_dir,
                                   job.system_logs.value_or(std::string()),
                                   root, job.created_at);
  }
  // Mac :313-324: the account again, then the manifest last.
  if (!same_account()) {
    RemoveTree(root);
    return FeedbackText(kFeedbackNoAccountError);
  }
  if (!port::WriteFileDurable(
          root + "/" + kManifest,
          FeedbackManifestJson(job, logs_size, std::move(images),
                               std::move(files), snapshot))) {
    RemoveTree(root);
    return FeedbackText(kFeedbackSaveError);
  }
  return std::string();
}

std::string FeedbackAccountDir(const std::string& user_data_dir,
                               const std::string& sub) {
  return port::AccountDirPath(user_data_dir + "/Phi", sub);
}

std::string CheckFeedbackFile(const std::string& path, FeedbackFileInfo* info) {
  struct stat st{};
  if (::lstat(path.c_str(), &st) != 0) {
    return ::strerror(errno);
  }
  // Mac :245-252 (a package is Mac's own; Linux has none).
  if (!S_ISREG(st.st_mode)) {
    return FeedbackText(kFeedbackOnlyRegularFiles);
  }
  const std::string name = FeedbackFileName(path);
  if (st.st_size > kFeedbackMaxFileBytes) {
    return FeedbackTooLargeError(name);
  }
  info->size = st.st_size;
  info->mime_type = FeedbackMimeType(name);
  info->is_image = info->mime_type.starts_with("image/");
  return std::string();
}

std::string FeedbackFileName(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string FeedbackTooLargeError(const std::string& name) {
  return i18n::Tf("linux.feedback.attachmentTooLarge", {name});
}

std::string JoinAttachmentErrors(const std::vector<std::string>& errors) {
  constexpr size_t kShown = 3;
  std::string text;
  for (size_t i = 0; i < errors.size() && i < kShown; ++i) {
    text += (i ? "\n" : "") + errors[i];
  }
  if (errors.size() > kShown) {
    text += "\n+" + std::to_string(errors.size() - kShown) + " more";
  }
  return text;
}

std::vector<std::string> ParseFeedbackPaths(std::string_view json) {
  std::vector<std::string> paths;
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (value && value->is_list()) {
    for (const base::Value& item : value->GetList()) {
      if (item.is_string()) {
        paths.push_back(item.GetString());
      }
    }
  }
  return paths;
}

bool DecodeFeedbackPng(std::string_view base64, std::string* png) {
  // The PNG signature (ISO/IEC 15948, section 5.2).
  constexpr std::string_view kSignature("\x89PNG\r\n\x1a\n", 8);
  std::string bytes;
  if (!base::Base64Decode(base64, &bytes) || !bytes.starts_with(kSignature)) {
    return false;
  }
  *png = std::move(bytes);
  return true;
}

std::string NewFeedbackJobId() {
  return store::NewUppercaseUuid();
}

}  // namespace phi_client
