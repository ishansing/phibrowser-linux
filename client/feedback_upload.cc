// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/feedback_upload.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/feedback_prepare.h"
#include "client/feedback_ui.h"
#include "client/feedback_zip.h"
#include "client/http_client.h"

namespace phi_client {

namespace {

// Mac FV2:8-11.
constexpr size_t kBatch = 10;
constexpr int64_t kMaxAttachmentBytes = int64_t{20} * 1024 * 1024;
constexpr char kPresignPath[] = "/api/auth/feedback/v2/attachments/presign";
constexpr char kSubmitPath[] = "/api/auth/feedback/v2/submit";
constexpr char kLogsZip[] = "logs.zip";  // Mac :221
// T1, Mac retrying (:1750-1766): the tries of a presign or a submit
// (:1592, :1660, :1726) and of a PUT (:1685, :1732); a failed try that is not
// the last waits `try * 2` seconds.
constexpr int kPostTries = 3;
constexpr int kPutTries = 2;
constexpr int kWaitPerTryMs = 2000;
// T3, Mac :1488-1492.
constexpr int kRescanMs = 60 * 1000;

std::string BaseName(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// The header names the HTTP port refuses a request for, whatever their case
// (client/curl_http_client.cc HeaderIsValid: they frame the request or name
// its target). `lower` is already lower case.
bool IsReservedHeaderName(const std::string& lower) {
  for (const char* reserved : {"host", "content-length", "transfer-encoding",
                               "connection", "expect", "te", "upgrade"}) {
    if (lower == reserved) {
      return true;
    }
  }
  return false;
}

bool Is2xx(int status) {
  return status >= 200 && status <= 299;
}

}  // namespace

int64_t FeedbackRetryDelaySeconds(int retry_count) {
  // Mac :1768-1770.
  const int exponent = std::clamp(retry_count, 0, 6);
  return std::min<int64_t>(3600, (int64_t{1} << exponent) * 30);
}

bool ShouldGiveUpFeedbackJob(int retry_count, int64_t created_at, int64_t now) {
  // Windows phi_feedback_outbox.h:79-84, :142-146.
  constexpr int kMinTries = 5;
  constexpr int64_t kMaxAgeSeconds = int64_t{7} * 24 * 60 * 60;
  return retry_count >= kMinTries && now - created_at > kMaxAgeSeconds;
}

struct FeedbackUploader::Run {
  std::string sub;
  std::string data_dir;
  std::vector<std::string> jobs;
  size_t next = 0;
  // Mac hasRetryableFailures (:1511-1525): a job waits for its next try.
  bool still_to_retry = false;
  // The jobs this run gave up.
  int given_up = 0;
  // The job in hand.
  std::string dir;
  FeedbackOutboxManifest manifest;
};

FeedbackUploader::FeedbackUploader(FeedbackUploadPort& port, HttpClient& http)
    : port_(port), http_(http), alive_(std::make_shared<bool>(true)) {}

FeedbackUploader::~FeedbackUploader() {
  *alive_ = false;
}

void FeedbackUploader::RequestRun() {
  if (running_) {
    again_ = true;
    return;
  }
  // Mac :1460-1463: only for an authenticated user with an account.
  const FeedbackAccount account = port_.Account();
  if (!account.signed_in || account.sub.empty() || account.data_dir.empty()) {
    return;
  }
  running_ = true;
  run_ = std::make_unique<Run>();
  run_->sub = account.sub;
  run_->data_dir = account.data_dir;
  // Mac :1500-1510: the job directories in name order; a scan that failed
  // is tried again later (:1522-1525).
  std::optional<std::vector<std::string>> jobs =
      FeedbackJobDirectories(account.data_dir);
  if (!jobs) {
    port_.Log("Feedback outbox scan failed");
    run_->still_to_retry = true;
    EndRun();
    return;
  }
  run_->jobs = std::move(*jobs);
  NextJob();
}

bool FeedbackUploader::StillCurrent() const {
  // Mac isCurrentAccount (:1772-1776).
  const FeedbackAccount account = port_.Account();
  return account.signed_in && account.sub == run_->sub;
}

void FeedbackUploader::NextJob() {
  if (run_->next >= run_->jobs.size()) {
    EndRun();
    return;
  }
  // Mac :1515-1517.
  if (!StillCurrent()) {
    EndRun();
    return;
  }
  ProcessJob(run_->jobs[run_->next++]);
}

void FeedbackUploader::EndRun() {
  const bool still_to_retry = run_->still_to_retry;
  const int given_up = run_->given_up;
  run_.reset();
  running_ = false;
  // One notice per run; with no Phi window active it waits for the
  // next one, the log line says so.
  if (given_up > 0 && !port_.TellGivenUp()) {
    port_.Log("Feedback reports given up: " + base::NumberToString(given_up) +
              "; no Phi window is active, the notice waits for the next");
  }
  // Mac :1488-1492.
  if (still_to_retry) {
    ArmRescan();
  }
  if (again_) {
    again_ = false;
    RequestRun();
  }
}

void FeedbackUploader::ArmRescan() {
  // Mac :1468-1478: the newer request replaces the pending one; when it
  // comes it is the same entry as every other request (:1472-1475), for
  // whoever is signed in then. During a run it does nothing: the run asks
  // for its own when it ends (Mac :1480-1482, :1488-1492).
  const uint64_t id = ++rescan_;
  std::shared_ptr<bool> alive = alive_;
  port_.PostDelayed(kRescanMs, [this, alive, id] {
    if (!*alive || id != rescan_ || running_) {
      return;
    }
    RequestRun();
  });
}

bool FeedbackUploader::WriteManifest() {
  const std::string json = FeedbackOutboxManifestJson(run_->manifest);
  if (json.empty() || !WriteFeedbackFile(run_->dir + "/manifest.json", json)) {
    return false;
  }
  run_->manifest.text = json;
  return true;
}

void FeedbackUploader::ProcessJob(const std::string& dir) {
  const std::optional<std::string> text =
      ReadFeedbackFile(dir + "/manifest.json");
  std::optional<FeedbackOutboxManifest> manifest =
      text ? ParseFeedbackOutboxManifest(*text) : std::nullopt;
  if (!manifest) {
    // Mac :1623-1626.
    port_.Log("Feedback job ignored because its manifest is unreadable: " +
              BaseName(dir));
    NextJob();
    return;
  }
  // Mac :1531-1533.
  if (manifest->status == "submitted") {
    NextJob();
    return;
  }
  // T2, Mac :1534-1536: not before its time; it is still to retry.
  const int64_t now = port_.Now();
  if (manifest->next_attempt_at && *manifest->next_attempt_at > now) {
    run_->still_to_retry = true;
    NextJob();
    return;
  }
  // The give-up at Mac's first place (:1537-1541).
  if (ShouldGiveUpFeedbackJob(manifest->retry_count, manifest->created_at,
                              now)) {
    GiveUp(dir, manifest->id, manifest->retry_count, std::string());
    NextJob();
    return;
  }
  // Mac :1543-1545.
  if (!StillCurrent()) {
    EndRun();
    return;
  }
  run_->dir = dir;
  run_->manifest = std::move(*manifest);
  FeedbackOutboxManifest& m = run_->manifest;
  // Mac :1555-1560.
  if (!m.prepared.empty()) {
    for (const FeedbackPreparedAttachment& attachment : m.prepared) {
      if (!FeedbackFileSize(dir + "/" + attachment.relative_path)) {
        port_.Log("Feedback prepared files are incomplete; preparing again: " +
                  m.id);
        RemoveFeedbackDirectory(dir + "/prepared");
        m.prepared.clear();
        break;
      }
    }
  }
  // Mac :1562-1576.
  if (m.prepared.empty()) {
    m.status = "preparing";
    m.last_error.clear();
    if (!WriteManifest()) {
      Fail(FeedbackText(kFeedbackSaveError));
      return;
    }
    if (!Prepare()) {
      return;
    }
    m.archive_strategy_version = kFeedbackArchiveStrategyVersion;
    if (!WriteManifest()) {
      Fail(FeedbackText(kFeedbackSaveError));
      return;
    }
  }
  m.status = "uploading";
  m.last_error.clear();
  if (!WriteManifest()) {
    Fail(FeedbackText(kFeedbackSaveError));
    return;
  }
  UploadNextBatch();
}

bool FeedbackUploader::Prepare() {
  // Mac prepareAttachments (:474-504): the log archive (the job's snapshot,
  // or the legacy one of the saved system logs, :650-664, archived as
  // logs.zip with collection-manifest.json, :683-689, :710-716; no archive
  // without a record, :683), then the user's images and files
  // (PlanFeedbackAttachments).
  FeedbackOutboxManifest& m = run_->manifest;
  m.prepared.clear();
  const int64_t now = port_.Now();
  std::vector<FeedbackPlannedAttachment> logs;
  // Mac :481: a job's own snapshot, else the legacy one (:650-664) of its
  // saved system logs; a retry never takes a newer log.
  std::vector<FeedbackLogFile> records;
  if (m.log_snapshot) {
    records = *m.log_snapshot;
  } else if (m.system_logs) {
    FeedbackLogFile legacy;
    legacy.archive_path = "system_logs.txt";
    legacy.relative_path = m.system_logs->relative_path;
    legacy.original_bytes = m.system_logs->size;
    legacy.collected_bytes = m.system_logs->size;
    legacy.status = "legacy_saved_source";
    legacy.captured_at = now;
    records.push_back(std::move(legacy));
  }
  if (!records.empty()) {
    // Mac snapshotArchiveItems (:697-707): a record with a copy needs the
    // copy, of the size it recorded; one without (a log that could not be
    // read) is only listed.
    std::vector<ZipEntry> entries;
    for (const FeedbackLogFile& record : records) {
      if (record.relative_path.empty()) {
        continue;
      }
      const std::string path = run_->dir + "/" + record.relative_path;
      const std::optional<int64_t> size = FeedbackFileSize(path);
      std::optional<std::string> bytes = size && *size == record.collected_bytes
                                             ? ReadFeedbackFile(path)
                                             : std::nullopt;
      if (!bytes ||
          static_cast<int64_t>(bytes->size()) != record.collected_bytes) {
        Fail(kFeedbackInvalidManifest);
        return false;
      }
      entries.push_back({record.archive_path, std::move(*bytes)});
    }
    entries.push_back(
        {"collection-manifest.json", FeedbackCollectionManifestJson(records)});
    std::string zip = StoredZip(entries, now);
    if (zip.empty()) {
      Fail(FeedbackText(kFeedbackSaveError));
      return false;
    }
    // Mac makeLogZipAttachment (:796-822): an archive over the limit is not
    // attached (Mac repacks other logs; these are two files of at most 5 MB
    // and a few small ones).
    if (static_cast<int64_t>(zip.size()) > kMaxAttachmentBytes) {
      port_.Log("Feedback log archive over the limit, not attached: " + m.id);
    } else {
      FeedbackPlannedAttachment log;
      log.record.id = NewFeedbackJobId();
      log.record.relative_path = std::string("prepared/") + kLogsZip;
      log.record.filename = kLogsZip;
      log.record.mime_type = "application/zip";
      log.record.size = static_cast<int64_t>(zip.size());
      log.record.attachment_type = "log";
      log.record.required = true;
      log.record.status = "queued";
      log.bytes = std::move(zip);
      logs.push_back(std::move(log));
    }
  }
  const std::string dir = run_->dir;
  FeedbackSourceAccess access;
  access.exists = [dir](const FeedbackSourceEntry& source) {
    const std::optional<int64_t> size =
        FeedbackFileSize(dir + "/" + source.relative_path);
    return size && *size == source.size;
  };
  access.read =
      [dir](const FeedbackSourceEntry& source) -> std::optional<std::string> {
    std::optional<std::string> bytes =
        ReadFeedbackFile(dir + "/" + source.relative_path);
    if (!bytes || static_cast<int64_t>(bytes->size()) != source.size) {
      return std::nullopt;
    }
    return bytes;
  };
  std::vector<FeedbackPlannedAttachment> planned;
  std::vector<std::string> warnings;
  const std::string error = PlanFeedbackAttachments(
      std::move(logs), m.source_images, m.source_files, access, now,
      FeedbackPrepareLimits(), &planned, &warnings);
  for (const std::string& warning : warnings) {
    port_.Log("Feedback job " + m.id + ": " + warning);
  }
  if (!error.empty()) {
    Fail(error);
    return false;
  }
  // Only what is kept is written; the user's copies are sent as they are and
  // are not touched.
  bool prepared_dir = false;
  for (FeedbackPlannedAttachment& attachment : planned) {
    if (!attachment.bytes) {
      continue;
    }
    if (!prepared_dir) {
      prepared_dir = MakeFeedbackDirectory(run_->dir + "/prepared");
    }
    if (!prepared_dir ||
        !WriteFeedbackFile(run_->dir + "/" + attachment.record.relative_path,
                           *attachment.bytes)) {
      Fail(FeedbackText(kFeedbackSaveError));
      return false;
    }
  }
  for (FeedbackPlannedAttachment& attachment : planned) {
    m.prepared.push_back(std::move(attachment.record));
  }
  return true;
}

void FeedbackUploader::UploadNextBatch() {
  // Mac uploadAttachments (:1629-1643): the required ones not uploaded, in
  // batches (FV2:8-11).
  FeedbackOutboxManifest& m = run_->manifest;
  std::vector<size_t> batch;
  for (size_t i = 0; i < m.prepared.size() && batch.size() < kBatch; ++i) {
    if (m.prepared[i].required && m.prepared[i].status != "uploaded") {
      batch.push_back(i);
    }
  }
  if (batch.empty()) {
    Submit();
    return;
  }
  // Mac :1653-1655: the account changed fails the job.
  if (!StillCurrent()) {
    Fail(FeedbackUploadFailedError("account changed"));
    return;
  }
  std::vector<FeedbackPreparedAttachment> asked;
  asked.reserve(batch.size());
  for (size_t index : batch) {
    asked.push_back(m.prepared[index]);
  }
  auto presigned = std::make_shared<std::vector<FeedbackPresigned>>();
  Presign(asked, presigned, [this, batch, presigned](const std::string& error) {
    if (!error.empty()) {
      Fail(error);
      return;
    }
    // Mac :1662-1664, outside the tries.
    if (presigned->size() != batch.size()) {
      Fail(kFeedbackUnreadableAnswer);
      return;
    }
    PutNext(batch, *presigned, 0);
  });
}

void FeedbackUploader::Retrying(int attempts,
                                const Try& attempt,
                                Done done,
                                int tried) {
  // Mac :1750-1766. The wait is not written anywhere: a restart starts the
  // job's tries afresh. The account is not looked at during the wait (Mac
  // looks at its steps); the next request does (PostJson).
  std::shared_ptr<bool> alive = alive_;
  Try again = attempt;
  attempt([this, alive, attempts, again = std::move(again),
           done = std::move(done), tried](const std::string& error) mutable {
    if (error.empty() || tried >= attempts) {
      done(error);
      return;
    }
    port_.PostDelayed(tried * kWaitPerTryMs,
                      [this, alive, attempts, again = std::move(again),
                       done = std::move(done), tried]() mutable {
                        if (!*alive) {
                          return;
                        }
                        Retrying(attempts, again, std::move(done), tried + 1);
                      });
  });
}

void FeedbackUploader::Presign(
    const std::vector<FeedbackPreparedAttachment>& asked,
    const std::shared_ptr<std::vector<FeedbackPresigned>>& out,
    Done done) {
  // Mac :1660-1662, :1726-1728: the request and its answer's decoding are
  // tried together (APIClient decodes inside `retrying`).
  const std::string body = FeedbackPresignBody(asked);
  auto dropped = std::make_shared<bool>(false);
  Retrying(
      kPostTries,
      [this, body, dropped,
       out](std::function<void(const std::string&)> tried) {
        PostJson(kPresignPath, body, dropped,
                 [out, tried = std::move(tried)](const std::string& error,
                                                 const std::string& answer) {
                   if (!error.empty()) {
                     tried(error);
                     return;
                   }
                   out->clear();
                   tried(ParseFeedbackPresignAnswer(answer, out.get()));
                 });
      },
      std::move(done));
}

void FeedbackUploader::Put(size_t index,
                           const FeedbackPresigned& target,
                           Done done) {
  // Mac :1685-1687, :1732-1734.
  Retrying(
      kPutTries,
      [this, index, target](std::function<void(const std::string&)> tried) {
        PutFile(index, target, std::move(tried));
      },
      std::move(done));
}

void FeedbackUploader::PutFile(size_t index,
                               const FeedbackPresigned& target,
                               Done done) {
  const FeedbackPreparedAttachment& attachment = run_->manifest.prepared[index];
  // Mac's upload reads the file inside the tries (:1738-1748).
  const std::optional<std::string> bytes =
      ReadFeedbackFile(run_->dir + "/" + attachment.relative_path);
  if (!bytes) {
    done(FeedbackUploadFailedError(attachment.filename,
                                   FeedbackPutNotSentError()));
    return;
  }
  // API:896-921: the presigned headers, and the attachment's type when they
  // have no Content-Type. The address is used as the HTTP port allows it.
  HttpRequest request;
  request.method = "PUT";
  request.url = target.upload_url;
  // The names the HTTP port refuses a whole request for
  // (curl_http_client.cc HeaderIsValid): left out, so that the rest goes.
  std::vector<std::pair<std::string, std::string>> kept;
  std::string left_out;
  bool has_type = false;
  for (const auto& header : target.headers) {
    const std::string name = LowerAscii(header.first);
    if (IsReservedHeaderName(name)) {
      left_out += (left_out.empty() ? "" : ", ") + header.first;
      continue;
    }
    if (name == "content-type") {
      // The server's, in any case, and only one.
      if (has_type) {
        continue;
      }
      has_type = true;
    }
    kept.push_back(header);
  }
  if (!left_out.empty()) {
    port_.Log("Feedback upload: headers of the server left out: " + left_out);
  }
  if (!has_type) {
    request.headers.emplace_back("Content-Type", attachment.mime_type);
  }
  for (const auto& header : kept) {
    request.headers.push_back(header);
  }
  request.body = *bytes;
  std::shared_ptr<bool> alive = alive_;
  http_.Send(request, [alive, filename = attachment.filename,
                       done = std::move(done)](const HttpResponse& response) {
    if (!*alive) {
      return;
    }
    if (!response.transport_ok) {
      done(FeedbackUploadFailedError(filename, FeedbackPutNoAnswerError()));
    } else if (!Is2xx(response.status)) {
      done(FeedbackUploadFailedError(filename,
                                     FeedbackPutStatusError(response.status)));
    } else {
      done(std::string());
    }
  });
}

void FeedbackUploader::PutNext(std::vector<size_t> batch,
                               std::vector<FeedbackPresigned> presigned,
                               size_t position) {
  if (position >= batch.size()) {
    UploadNextBatch();
    return;
  }
  const size_t index = batch[position];
  const FeedbackPresigned target = presigned[position];
  // Mac :1684-1690, :1710-1711.
  auto uploaded = [this, batch, presigned, position,
                   index](const std::string& key) {
    FeedbackPreparedAttachment& a = run_->manifest.prepared[index];
    a.status = "uploaded";
    a.object_key = key;
    a.retry_count = 0;
    if (!WriteManifest()) {
      Fail(FeedbackText(kFeedbackSaveError));
      return;
    }
    PutNext(batch, presigned, position + 1);
  };
  // Mac :1697-1707: a failed upload counts on the attachment and, the
  // attachment being required, fails the job.
  auto failed = [this, index](const std::string& error) {
    FeedbackPreparedAttachment& a = run_->manifest.prepared[index];
    a.retry_count += 1;
    a.status = "failed";
    WriteManifest();
    Fail(error);
  };
  Put(index, target,
      [this, index, key = target.object_key, uploaded,
       failed](const std::string& error) {
        if (error.empty()) {
          uploaded(key);
          return;
        }
        // Mac uploadWithFreshPresign (:1722-1736): one more presign for this
        // file alone and one more PUT, each with its tries.
        auto fresh = std::make_shared<std::vector<FeedbackPresigned>>();
        Presign({run_->manifest.prepared[index]}, fresh,
                [this, index, fresh, uploaded, failed,
                 first_error = error](const std::string& presign_error) {
                  // Mac :1729-1731, outside the tries.
                  if (!presign_error.empty() || fresh->empty()) {
                    failed(first_error);
                    return;
                  }
                  const FeedbackPresigned target = (*fresh)[0];
                  Put(index, target,
                      [uploaded, failed,
                       key = target.object_key](const std::string& put_error) {
                        if (put_error.empty()) {
                          uploaded(key);
                        } else {
                          failed(put_error);
                        }
                      });
                });
      });
}

void FeedbackUploader::Submit() {
  FeedbackOutboxManifest& m = run_->manifest;
  // Mac :1580-1582.
  for (const FeedbackPreparedAttachment& attachment : m.prepared) {
    if (attachment.required && attachment.status != "uploaded") {
      Fail(FeedbackUploadFailedError("required attachments"));
      return;
    }
  }
  // Mac :1584-1586.
  if (!StillCurrent()) {
    EndRun();
    return;
  }
  // Mac :1588-1599.
  m.status = "submitting";
  if (!WriteManifest()) {
    Fail(FeedbackText(kFeedbackSaveError));
    return;
  }
  std::vector<FeedbackPreparedAttachment> uploaded;
  for (const FeedbackPreparedAttachment& attachment : m.prepared) {
    if (attachment.status == "uploaded" && !attachment.object_key.empty()) {
      uploaded.push_back(attachment);
    }
  }
  const std::string body = FeedbackSubmitBody(m, uploaded);
  auto dropped = std::make_shared<bool>(false);
  auto feedback_id = std::make_shared<int64_t>(0);
  Retrying(
      kPostTries,
      [this, body, dropped,
       feedback_id](std::function<void(const std::string&)> tried) {
        PostJson(kSubmitPath, body, dropped,
                 [feedback_id, tried = std::move(tried)](
                     const std::string& error, const std::string& answer) {
                   if (!error.empty()) {
                     tried(error);
                     return;
                   }
                   tried(ParseFeedbackSubmitAnswer(answer, feedback_id.get()));
                 });
      },
      [this, feedback_id](const std::string& error) {
        if (!error.empty()) {
          Fail(error);
          return;
        }
        // Mac :1601-1607.
        FeedbackOutboxManifest& done = run_->manifest;
        port_.Log("Feedback submitted: job=" + done.id +
                  " feedbackID=" + base::NumberToString(*feedback_id));
        done.status = "submitted";
        done.next_attempt_at.reset();
        done.last_error.clear();
        WriteManifest();
        RemoveFeedbackDirectory(run_->dir);
        NextJob();
      });
}

void FeedbackUploader::Fail(const std::string& error) {
  // Mac :1608-1622, with the give-up rule (ShouldGiveUpFeedbackJob) for
  // Mac's.
  FeedbackOutboxManifest& m = run_->manifest;
  m.status = "failedWaitingRetry";
  m.retry_count += 1;
  m.last_error = error;
  const int64_t now = port_.Now();
  if (ShouldGiveUpFeedbackJob(m.retry_count, m.created_at, now)) {
    GiveUp(run_->dir, m.id, m.retry_count, error);
    NextJob();
    return;
  }
  m.next_attempt_at = now + FeedbackRetryDelaySeconds(m.retry_count);
  WriteManifest();
  run_->still_to_retry = true;
  port_.Log("Feedback job failed and will be tried again: job=" + m.id +
            " error=" + error);
  NextJob();
}

void FeedbackUploader::GiveUp(const std::string& dir,
                              const std::string& id,
                              int retry_count,
                              const std::string& error) {
  // Windows phi_feedback_outbox.cc:1575-1582, :1754-1760.
  port_.Log("Feedback job given up after a week of failed tries: job=" + id +
            " retryCount=" + base::NumberToString(retry_count) +
            (error.empty() ? std::string() : " error=" + error));
  RemoveFeedbackDirectory(dir);
  run_->given_up += 1;
}

void FeedbackUploader::PostJson(
    const std::string& path,
    const std::string& body,
    std::shared_ptr<bool> dropped,
    std::function<void(const std::string& error, const std::string& body)>
        done) {
  std::shared_ptr<bool> alive = alive_;
  // The token is asked for each request; none, no request.
  port_.GetAccessToken([this, alive, path, body, dropped = std::move(dropped),
                        done =
                            std::move(done)](const std::string& token) mutable {
    if (!*alive) {
      return;
    }
    if (token.empty()) {
      done(kFeedbackNoAccessToken, std::string());
      return;
    }
    // The token is the account's of this moment; a job of
    // another account is not sent with it.
    if (!StillCurrent()) {
      done(FeedbackUploadFailedError("account changed"), std::string());
      return;
    }
    // API:883-887, :929-933.
    HttpRequest request;
    request.method = "POST";
    request.url = port_.AccountBaseUrl() + path;
    request.headers = {{"Authorization", "Bearer " + token},
                       {"Content-Type", "application/json"}};
    request.body = body;
    http_.Send(request, [this, alive, dropped = std::move(dropped),
                         done = std::move(done)](const HttpResponse& response) {
      if (!*alive) {
        return;
      }
      // Windows phi_feedback_outbox.cc:1073-1075: once per
      // request, so that its next try asks for a fresh token.
      if (response.transport_ok && response.status == 401 && !*dropped) {
        *dropped = true;
        port_.DropAccessToken();
      }
      // API:1061-1073: no answer, or a status outside 200 to 299,
      // whatever it is.
      if (!response.transport_ok) {
        done(FeedbackTransportError(), std::string());
      } else if (!Is2xx(response.status)) {
        done(FeedbackHttpError(response.status), std::string());
      } else {
        done(std::string(), response.body);
      }
    });
  });
}

}  // namespace phi_client
