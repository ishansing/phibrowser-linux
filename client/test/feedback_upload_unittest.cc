// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A queued feedback report reaches the account service (Mac
// FeedbackOutboxUploader, FeedbackOutbox.swift:1427-1777): the
// uploader over a fake HTTP port and a job written by the queue's own
// WriteFeedbackJob into a real temporary directory.

#include "client/feedback_upload.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/auth_json.h"
#include "client/auth_session.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/feedback_ui.h"
#include "client/http_client.h"
#include "client/secret_store.h"
#include "client/test/fake_auth.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr char kSub[] = "auth0|fakeuser1";
constexpr char kOther[] = "auth0|someoneelse";
constexpr char kBase[] = "http://127.0.0.1:4321";
constexpr char kPresignPath[] = "/api/auth/feedback/v2/attachments/presign";
constexpr char kSubmitPath[] = "/api/auth/feedback/v2/submit";
constexpr char kUpload[] = "http://127.0.0.1:4321/upload/obj-1";
constexpr char kLogs[] = "line one of the system logs\nline two\n";
constexpr int64_t kNow = 1796212800;  // 2026-12-02 12:00:00 UTC.

// The account, the token and the log lines of a test.
class FakeUploadPort : public FeedbackUploadPort {
 public:
  FeedbackAccount Account() const override {
    ++account_calls;
    FeedbackAccount account;
    if (!signed_in) {
      return account;
    }
    account.signed_in = true;
    account.sub =
        (switch_after >= 0 && account_calls > switch_after) ? kOther : sub;
    account.data_dir = data_dir;
    return account;
  }
  void GetAccessToken(std::function<void(std::string)> done) override {
    ++token_calls;
    if (session) {
      session->GetAccessToken(std::move(done));
      return;
    }
    done(token);
  }
  std::string AccountBaseUrl() const override { return kBase; }
  void DropAccessToken() override {
    ++drops;
    if (session) {
      session->InvalidateAccessToken();
    }
  }
  int64_t Now() const override { return now_ms / 1000; }
  void PostDelayed(int delay_ms, std::function<void()> task) override {
    delayed.push_back({now_ms + delay_ms, delay_ms, std::move(task)});
  }
  bool TellGivenUp() override {
    ++told;
    return window;
  }
  void Log(const std::string& line) override { logs.push_back(line); }

  // Runs the delayed task due first, the clock moved to its time (never
  // back); false when none is pending.
  bool RunNextDelayed() {
    if (delayed.empty()) {
      return false;
    }
    size_t first = 0;
    for (size_t i = 1; i < delayed.size(); ++i) {
      if (delayed[i].due_ms < delayed[first].due_ms) {
        first = i;
      }
    }
    Delayed next = std::move(delayed[first]);
    delayed.erase(delayed.begin() + static_cast<std::ptrdiff_t>(first));
    now_ms = std::max(now_ms, next.due_ms);
    next.task();
    return true;
  }
  // Runs one wait inside a request (shorter than the 60 s rescan); its
  // length, or 0 when none is pending.
  int RunOneWait() {
    for (size_t i = 0; i < delayed.size(); ++i) {
      if (delayed[i].delay_ms < 60000) {
        Delayed next = std::move(delayed[i]);
        delayed.erase(delayed.begin() + static_cast<std::ptrdiff_t>(i));
        now_ms = std::max(now_ms, next.due_ms);
        next.task();
        return next.delay_ms;
      }
    }
    return 0;
  }
  // Runs those waits until none is left; the rescans stay pending.
  void RunWaits() {
    while (RunOneWait() != 0) {
    }
  }
  std::vector<int> Delays() const {
    std::vector<int> out;
    out.reserve(delayed.size());
    for (const Delayed& d : delayed) {
      out.push_back(d.delay_ms);
    }
    return out;
  }

  struct Delayed {
    int64_t due_ms;
    int delay_ms;
    std::function<void()> task;
  };
  int64_t now_ms = kNow * 1000;
  std::vector<Delayed> delayed;
  bool window = true;
  int told = 0;
  int drops = 0;

  bool signed_in = true;
  std::string sub = kSub;
  std::string data_dir;
  std::string token = "TOKEN-1";
  // Account() answers another account after this many calls (-1: never).
  int switch_after = -1;
  mutable int account_calls = 0;
  int token_calls = 0;
  AuthSession* session = nullptr;
  std::vector<std::string> logs;
};

base::DictValue ParseDict(const std::string& text) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict.has_value()) << text;
  return dict ? std::move(*dict) : base::DictValue();
}

std::string ReadAll(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

std::string Header(const HttpRequest& request, const std::string& name) {
  for (const auto& [key, value] : request.headers) {
    if (key == name) {
      return value;
    }
  }
  return "<absent>";
}

std::string PresignOk(int count = 1, const std::string& url = kUpload) {
  std::string entries;
  for (int i = 0; i < count; ++i) {
    entries += std::string(i ? "," : "") +
               R"({"filename":"logs.zip","object_key":"obj-)" +
               std::to_string(i + 1) + R"(","upload_url":")" + url +
               R"(","expires_in":900,"headers":{"x-amz-meta-job":"j"}})";
  }
  return R"({"code":0,"message":"ok","data":{"attachments":[)" + entries +
         "]}}";
}

std::string PresignKeys(const std::vector<std::string>& keys) {
  std::string entries;
  for (size_t i = 0; i < keys.size(); ++i) {
    entries += std::string(i ? "," : "") + R"({"filename":"f","object_key":")" +
               keys[i] + R"(","upload_url":")" + kUpload +
               R"(","expires_in":900,"headers":{}})";
  }
  return R"({"code":0,"message":"ok","data":{"attachments":[)" + entries +
         "]}}";
}

std::string SubmitOk() {
  return R"({"code":0,"message":"ok","data":{"feedback_id":42,)"
         R"("unique_report_identifier":"FB-42","attachment_count":1}})";
}

class FeedbackUploadTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-feedback-upload-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    port_.data_dir = FeedbackAccountDir(root_, kSub);
  }
  void TearDown() override {
    uploader_.reset();
    std::error_code ignored;
    fs::remove_all(root_, ignored);
  }

  FeedbackUploader& Uploader() {
    if (!uploader_) {
      uploader_ = std::make_unique<FeedbackUploader>(port_, http_);
    }
    return *uploader_;
  }

  // A job as Send writes it, with the system logs unless `logs` is
  // nullopt, and the attachments of `attachments`.
  std::string AddJob(const std::string& id,
                     std::optional<std::string> logs = std::string(kLogs),
                     std::vector<FeedbackAttachment> attachments = {}) {
    FeedbackJob job;
    job.id = id;
    job.created_at = 1764633600;
    job.description = "It froze";
    job.page_url = "http://127.0.0.1:8000/a.html";
    job.page_title = "Page A";
    job.contact_email = "fake.person@example.test";
    job.version = "0.0.5";
    job.build_number = "7";
    job.channel = "canary";
    job.locale = "en_US";
    job.os_version = "24.04";
    job.system_logs = std::move(logs);
    job.attachments = std::move(attachments);
    job.phi_logs_dir = phi_logs_dir_;
    EXPECT_EQ("", WriteFeedbackJob(port_.data_dir, job, [] { return true; }));
    return Dir(id);
  }
  std::string Dir(const std::string& id) const {
    return port_.data_dir + "/feedbackOutbox/" + id;
  }
  base::DictValue Manifest(const std::string& id) {
    return ParseDict(ReadAll(Dir(id) + "/manifest.json"));
  }
  static std::string Str(const base::DictValue& dict, const char* path) {
    const std::string* value = dict.FindStringByDottedPath(path);
    return value ? *value : std::string("<absent>");
  }
  static int Int(const base::DictValue& dict, const char* path) {
    return dict.FindIntByDottedPath(path).value_or(-1);
  }
  static const base::DictValue* Prepared(const base::DictValue& manifest,
                                         size_t index = 0) {
    const base::ListValue* list = manifest.FindList("preparedAttachments");
    if (!list || index >= list->size() || !(*list)[index].is_dict()) {
      return nullptr;
    }
    return &(*list)[index].GetDict();
  }
  // The entries of the zip `bytes` (Info-ZIP's unzip, a standard tool).
  std::string ZipNames(const std::string& bytes) { return Unzip(bytes, "-Z1"); }
  std::string ZipEntry(const std::string& bytes, const std::string& name) {
    return Unzip(bytes, "-p", name);
  }
  std::string Unzip(const std::string& bytes,
                    const std::string& flag,
                    const std::string& name = "") {
    const std::string path = root_ + "/sent.zip";
    std::ofstream(path, std::ios::binary) << bytes;
    std::string out;
    FILE* pipe = popen(
        ("/usr/bin/unzip " + flag + " " + path + " " + name).c_str(), "r");
    if (!pipe) {
      return "<no unzip>";
    }
    char buffer[4096];
    size_t got = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
      out.append(buffer, got);
    }
    pclose(pipe);
    return out;
  }

  // The waits of the requests' tries, run to the end (T1).
  void Settle() { port_.RunWaits(); }
  // The wall clock past any job's next try (Mac's longest wait is 1920 s).
  void PastTheNextTry() { port_.now_ms += int64_t{2000} * 1000; }
  // Runs the requests' waits one by one; the length of each.
  std::vector<int> WaitsRun() {
    std::vector<int> waits;
    for (int wait = port_.RunOneWait(); wait != 0; wait = port_.RunOneWait()) {
      waits.push_back(wait);
    }
    return waits;
  }

  std::string root_;
  // The log directory the jobs of AddJob take their snapshot from; unset:
  // jobs in the format before the log snapshot.
  std::optional<std::string> phi_logs_dir_;
  FakeUploadPort port_;
  FakeHttp http_;
  std::unique_ptr<FeedbackUploader> uploader_;
};

// --- The whole job --------------------------------------------------------

// Mac :1528-1607, API:874-940, FV2:19-85: presign, PUT, submit; then the
// job's directory goes.
TEST_F(FeedbackUploadTest, AJobIsUploadedSubmittedAndItsDirectoryRemoved) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  const std::string dir = AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();

  ASSERT_EQ(3u, http_.requests.size());
  // Presign (API:874-894): POST, Bearer, JSON, the archive's entry.
  const HttpRequest& presign = http_.requests[0];
  EXPECT_EQ("POST", presign.method);
  EXPECT_EQ(std::string(kBase) + kPresignPath, presign.url);
  EXPECT_EQ("Bearer TOKEN-1", Header(presign, "Authorization"));
  EXPECT_EQ("application/json", Header(presign, "Content-Type"));
  const base::DictValue presign_body = ParseDict(presign.body);
  const base::ListValue* asked = presign_body.FindList("attachments");
  ASSERT_TRUE(asked);
  ASSERT_EQ(1u, asked->size());
  const base::DictValue& entry = (*asked)[0].GetDict();
  EXPECT_EQ("logs.zip", Str(entry, "filename"));
  EXPECT_EQ("application/zip", Str(entry, "mime_type"));
  EXPECT_EQ("log", Str(entry, "attachment_type"));
  EXPECT_EQ(4u, entry.size());

  // The PUT (API:896-921): to the answer's address, its headers, the zip's
  // type, the archive's bytes.
  const HttpRequest& put = http_.requests[1];
  EXPECT_EQ("PUT", put.method);
  EXPECT_EQ(kUpload, put.url);
  EXPECT_EQ("j", Header(put, "x-amz-meta-job"));
  EXPECT_EQ("application/zip", Header(put, "Content-Type"));
  EXPECT_EQ("<absent>", Header(put, "Authorization"));
  EXPECT_EQ(static_cast<int>(put.body.size()), entry.FindInt("size"));
  EXPECT_EQ("system_logs.txt\ncollection-manifest.json\n", ZipNames(put.body));
  EXPECT_EQ(kLogs, ZipEntry(put.body, "system_logs.txt"));
  // Mac legacyLogSnapshot (:650-664) and FeedbackLogSnapshot.File.
  const std::string records = ZipEntry(put.body, "collection-manifest.json");
  std::optional<base::Value> list =
      base::JSONReader::Read(records, base::JSON_PARSE_RFC);
  if (!list || !list->is_list() || list->GetList().size() != 1u) {
    FAIL() << records;
  }
  const base::DictValue& record = list->GetList()[0].GetDict();
  EXPECT_EQ("system_logs.txt", Str(record, "archivePath"));
  EXPECT_EQ("logs/system_logs.txt", Str(record, "relativePath"));
  EXPECT_EQ("legacy_saved_source", Str(record, "status"));
  EXPECT_EQ(static_cast<int>(sizeof(kLogs) - 1), Int(record, "originalBytes"));
  EXPECT_EQ(static_cast<int>(sizeof(kLogs) - 1), Int(record, "collectedBytes"));
  EXPECT_EQ(0, Int(record, "offset"));
  EXPECT_EQ(false, record.FindBool("truncated").value_or(true));
  EXPECT_EQ("2026-12-02T12:00:00Z", Str(record, "capturedAt"));

  // Submit (API:923-940, FV2:57-85).
  const HttpRequest& submit = http_.requests[2];
  EXPECT_EQ("POST", submit.method);
  EXPECT_EQ(std::string(kBase) + kSubmitPath, submit.url);
  EXPECT_EQ("Bearer TOKEN-1", Header(submit, "Authorization"));
  EXPECT_EQ("application/json", Header(submit, "Content-Type"));
  const base::DictValue body = ParseDict(submit.body);
  EXPECT_EQ("[Linux] It froze", Str(body, "description"));
  EXPECT_EQ("fake.person@example.test", Str(body, "contact_email"));
  EXPECT_EQ("http://127.0.0.1:8000/a.html", Str(body, "metadata.page.url"));
  EXPECT_EQ("issue-report", Str(body, "metadata.client_context.category"));
  EXPECT_EQ("JOB-A", Str(body, "metadata.client_context.trace_id"));
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 1u);
  const base::DictValue& item = (*sent)[0].GetDict();
  EXPECT_EQ("obj-1", Str(item, "object_key"));
  EXPECT_EQ("logs.zip", Str(item, "filename"));
  EXPECT_EQ("application/zip", Str(item, "mime_type"));
  EXPECT_EQ("log", Str(item, "attachment_type"));
  EXPECT_EQ(static_cast<int>(put.body.size()), item.FindInt("size"));

  EXPECT_FALSE(fs::exists(dir));
  EXPECT_FALSE(Uploader().running());
  // Log lines: the job and the server's feedback id (Mac :1601), nothing of
  // the addresses.
  bool said = false;
  for (const std::string& line : port_.logs) {
    EXPECT_EQ(std::string::npos, line.find("http")) << line;
    EXPECT_EQ(std::string::npos, line.find("TOKEN")) << line;
    said = said || (line.find("JOB-A") != std::string::npos &&
                    line.find("42") != std::string::npos);
  }
  EXPECT_TRUE(said);
}

// Mac :1562-1576, :1684-1690, :1588-1589: the manifest after each step.
TEST_F(FeedbackUploadTest, TheManifestFollowsEachStep) {
  AddJob("JOB-A");
  http_.hold = true;
  Uploader().RequestRun();
  ASSERT_EQ(1u, http_.held.size());
  base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("uploading", Str(manifest, "status"));
  EXPECT_EQ(kFeedbackArchiveStrategyVersion,
            Int(manifest, "archiveStrategyVersion"));
  EXPECT_EQ(nullptr, manifest.Find("lastError"));
  const base::DictValue* prepared = Prepared(manifest);
  ASSERT_TRUE(prepared);
  // Mac makeLogZipAttachment (:796-822).
  EXPECT_EQ("prepared/logs.zip", Str(*prepared, "relativePath"));
  EXPECT_EQ("logs.zip", Str(*prepared, "filename"));
  EXPECT_EQ("application/zip", Str(*prepared, "mimeType"));
  EXPECT_EQ("log", Str(*prepared, "attachmentType"));
  EXPECT_EQ(true, prepared->FindBool("required").value_or(false));
  EXPECT_EQ("queued", Str(*prepared, "status"));
  EXPECT_EQ(0, Int(*prepared, "retryCount"));
  EXPECT_EQ(nullptr, prepared->Find("objectKey"));
  EXPECT_FALSE(Str(*prepared, "id").empty());
  const std::string zip = ReadAll(Dir("JOB-A") + "/prepared/logs.zip");
  EXPECT_EQ(static_cast<int>(zip.size()), Int(*prepared, "size"));
  EXPECT_EQ(std::string("PK\x03\x04", 4), zip.substr(0, 4));
  // What the uploader does not change stays.
  EXPECT_EQ("It froze", Str(manifest, "description"));
  EXPECT_EQ("Page A", Str(manifest, "metadata.page.title"));
  EXPECT_EQ("logs/system_logs.txt",
            Str(manifest, "chromiumSystemLogs.relativePath"));

  http_.Release(0, FakeHttp::Ok(PresignOk()));
  ASSERT_EQ(2u, http_.held.size());
  EXPECT_EQ("PUT", http_.held[1].request.method);
  EXPECT_EQ(zip, http_.held[1].request.body);

  http_.Release(1, FakeHttp::Status(200, ""));
  ASSERT_EQ(3u, http_.held.size());
  manifest = Manifest("JOB-A");
  EXPECT_EQ("submitting", Str(manifest, "status"));
  prepared = Prepared(manifest);
  ASSERT_TRUE(prepared);
  EXPECT_EQ("uploaded", Str(*prepared, "status"));
  EXPECT_EQ("obj-1", Str(*prepared, "objectKey"));

  http_.Release(2, FakeHttp::Ok(SubmitOk()));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// Mac :683 (no archive without primary files): submitted with no
// attachment.
TEST_F(FeedbackUploadTest, AJobWithoutSystemLogsIsSubmittedWithNoAttachment) {
  AddJob("JOB-A", std::nullopt);
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(1u, http_.requests.size());
  EXPECT_EQ(std::string(kBase) + kSubmitPath, http_.requests[0].url);
  const base::DictValue body = ParseDict(http_.requests[0].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent);
  EXPECT_TRUE(sent->empty());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// --- Failures (Mac :1608-1622; tries of `retrying`, :1750-1766) ----------

struct FailureCase {
  const char* name;
  // The answers up to and including the failing one.
  std::vector<HttpResponse> answers;
};

std::vector<HttpResponse> Times(int n, const HttpResponse& answer) {
  return std::vector<HttpResponse>(static_cast<size_t>(n), answer);
}

std::vector<HttpResponse> Then(std::vector<HttpResponse> a,
                               const std::vector<HttpResponse>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

TEST_F(FeedbackUploadTest, EachFailureFailsTheJobAfterItsLastTry) {
  const HttpResponse ok_put = FakeHttp::Status(204, "");
  const HttpResponse presign = FakeHttp::Ok(PresignOk());
  // Mac: a presign and a submit are tried three times, a PUT twice; a PUT
  // that fails both times gets a fresh presign (three tries) and a PUT (two
  // tries), :1685-1697, :1722-1736. Answers Mac decodes inside `retrying`
  // (a code other than 0, an unreadable body) are tried again; the count
  // check (:1662-1664) and the empty fresh answer (:1729-1731) are not.
  const std::vector<FailureCase> cases = {
      {"presign offline", Times(3, FakeHttp::Offline())},
      {"presign 500", Times(3, FakeHttp::Status(500, PresignOk()))},
      {"presign 401", Times(3, FakeHttp::Status(401, ""))},
      {"presign code 3",
       Times(3, FakeHttp::Ok(
                    R"({"code":3,"message":"no","data":{"attachments":[]}})"))},
      {"presign unreadable", Times(3, FakeHttp::Ok("<html>"))},
      {"presign without upload_url",
       Times(3,
             FakeHttp::Ok(R"({"code":0,"message":"ok","data":{"attachments":[)"
                          R"({"filename":"logs.zip","object_key":"k",)"
                          R"("expires_in":1,"headers":{}}]}})"))},
      {"presign of another count", {FakeHttp::Ok(PresignOk(2))}},
      {"put 500 every time",
       Then(Then({presign}, Times(2, FakeHttp::Status(500, ""))),
            Then({presign}, Times(2, FakeHttp::Status(500, ""))))},
      {"put offline every time",
       Then(Then({presign}, Times(2, FakeHttp::Offline())),
            Then({presign}, Times(2, FakeHttp::Offline())))},
      {"put 500 and the fresh presign 500",
       Then(Then({presign}, Times(2, FakeHttp::Status(500, ""))),
            Times(3, FakeHttp::Status(500, "")))},
      {"put 500 and the fresh presign empty",
       Then(Then({presign}, Times(2, FakeHttp::Status(500, ""))),
            {FakeHttp::Ok(
                R"({"code":0,"message":"ok","data":{"attachments":[]}})")})},
      {"submit 500",
       Then({presign, ok_put}, Times(3, FakeHttp::Status(500, "")))},
      {"submit code 7",
       Then({presign, ok_put},
            Times(3,
                  FakeHttp::Ok(R"({"code":7,"message":"bad","data":null})")))},
      {"submit unreadable",
       Then({presign, ok_put}, Times(3, FakeHttp::Ok("{}")))},
  };
  int n = 0;
  for (const FailureCase& c : cases) {
    SCOPED_TRACE(c.name);
    const std::string id = "JOB-" + std::to_string(n++);
    AddJob(id);
    http_ = FakeHttp();
    for (const HttpResponse& answer : c.answers) {
      http_.Answer(answer);
    }
    // One more answer that must not be asked for.
    http_.Answer(FakeHttp::Ok(SubmitOk()));
    uploader_.reset();
    port_.delayed.clear();
    Uploader().RequestRun();
    Settle();
    EXPECT_EQ(c.answers.size(), http_.requests.size());
    const base::DictValue manifest = Manifest(id);
    EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
    EXPECT_EQ(1, Int(manifest, "retryCount"));
    const std::string error = Str(manifest, "lastError");
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(std::string::npos, error.find("http")) << error;
    // T2: Mac :1618, 60 s after the first failure.
    EXPECT_EQ(static_cast<double>(port_.Now() + 60),
              manifest.FindDouble("nextAttemptAt").value_or(-1));
    EXPECT_FALSE(Uploader().running());
    bool said = false;
    for (const std::string& line : port_.logs) {
      EXPECT_EQ(std::string::npos, line.find("http")) << line;
      said = said || line.find(id) != std::string::npos;
    }
    EXPECT_TRUE(said);
    fs::remove_all(Dir(id));
    PastTheNextTry();
  }
}

// --- T1: the tries inside a job (Mac retrying, :1750-1766) ---------------

struct TryCase {
  const char* name;
  std::vector<HttpResponse> answers;
  // The waits between the tries, in milliseconds, in order.
  std::vector<int> waits;
  bool sent;
};

TEST_F(FeedbackUploadTest, EachRequestIsTriedAgainAfterMacsWaits) {
  const HttpResponse presign = FakeHttp::Ok(PresignOk());
  const HttpResponse ok_put = FakeHttp::Status(200, "");
  const HttpResponse submit = FakeHttp::Ok(SubmitOk());
  const HttpResponse down = FakeHttp::Status(503, "");
  const std::vector<TryCase> cases = {
      {"presign on the second try",
       {FakeHttp::Offline(), presign, ok_put, submit},
       {2000},
       true},
      {"presign on the third try",
       {FakeHttp::Offline(), down, presign, ok_put, submit},
       {2000, 4000},
       true},
      {"presign failing three times", Times(3, down), {2000, 4000}, false},
      {"put on the second try", {presign, down, ok_put, submit}, {2000}, true},
      {"put failing twice, fresh presign and put",
       {presign, down, down, presign, ok_put, submit},
       {2000},
       true},
      {"fresh presign on its third try",
       {presign, down, down, down, down, presign, ok_put, submit},
       {2000, 2000, 4000},
       true},
      {"fresh put on its second try",
       {presign, down, down, presign, down, ok_put, submit},
       {2000, 2000},
       true},
      {"fresh put failing twice",
       {presign, down, down, presign, down, down},
       {2000, 2000},
       false},
      {"submit on the second try",
       {presign, ok_put, down, submit},
       {2000},
       true},
      {"submit on the third try",
       {presign, ok_put, FakeHttp::Offline(), down, submit},
       {2000, 4000},
       true},
      {"submit failing three times",
       Then({presign, ok_put}, Times(3, down)),
       {2000, 4000},
       false},
  };
  int n = 0;
  for (const TryCase& c : cases) {
    SCOPED_TRACE(c.name);
    const std::string id = "JOB-" + std::to_string(n++);
    AddJob(id);
    http_ = FakeHttp();
    for (const HttpResponse& answer : c.answers) {
      http_.Answer(answer);
    }
    http_.Answer(FakeHttp::Ok(SubmitOk()));  // Not to be asked for.
    uploader_.reset();
    port_.delayed.clear();
    Uploader().RequestRun();
    // Each try but the first waits for its timer: nothing is sent at once.
    EXPECT_TRUE(Uploader().running());
    EXPECT_EQ(c.waits, WaitsRun());
    EXPECT_EQ(c.answers.size(), http_.requests.size());
    EXPECT_FALSE(Uploader().running());
    EXPECT_EQ(!c.sent, fs::exists(Dir(id)));
    if (!c.sent) {
      EXPECT_EQ(1, Int(Manifest(id), "retryCount"));
      fs::remove_all(Dir(id));
    }
    PastTheNextTry();
  }
}

// The submit names the key of the PUT that went through: the one of the
// fresh presign after two failed PUTs (Mac :1693-1696).
TEST_F(FeedbackUploadTest, TheFreshPresignsKeyIsSubmitted) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(500, ""));
  http_.Answer(FakeHttp::Status(500, ""));
  http_.Answer(FakeHttp::Ok(PresignKeys({"fresh"})));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(6u, http_.requests.size());
  // The second PUT goes to the same address with the same bytes.
  EXPECT_EQ(http_.requests[1].url, http_.requests[2].url);
  EXPECT_EQ(http_.requests[1].body, http_.requests[2].body);
  const base::DictValue body = ParseDict(http_.requests[5].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 1u);
  EXPECT_EQ("fresh", Str((*sent)[0].GetDict(), "object_key"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// Mac :1580-1582 (an uploaded attachment keeps its key) and :1630-1633 (only
// the ones not uploaded are sent).
TEST_F(FeedbackUploadTest, AnUploadedArchiveIsNotSentAgainAfterAFailedSubmit) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  for (int i = 0; i < 3; ++i) {
    http_.Answer(FakeHttp::Status(503, ""));
  }
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(5u, http_.requests.size());
  base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(1, Int(manifest, "retryCount"));
  ASSERT_TRUE(Prepared(manifest));
  EXPECT_EQ("uploaded", Str(*Prepared(manifest), "status"));

  http_.Answer(FakeHttp::Ok(SubmitOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  ASSERT_EQ(6u, http_.requests.size());
  EXPECT_EQ(std::string(kBase) + kSubmitPath, http_.requests[5].url);
  const base::DictValue body = ParseDict(http_.requests[5].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 1u);
  EXPECT_EQ("obj-1", Str((*sent)[0].GetDict(), "object_key"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// Mac :1555-1560: a prepared file that is missing is prepared again.
TEST_F(FeedbackUploadTest, AMissingArchiveIsPreparedAgain) {
  AddJob("JOB-A");
  for (int i = 0; i < 2; ++i) {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(500, ""));
    http_.Answer(FakeHttp::Status(500, ""));
  }
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(6u, http_.requests.size());
  const std::string first = http_.requests[1].body;
  ASSERT_TRUE(fs::remove(Dir("JOB-A") + "/prepared/logs.zip"));

  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  ASSERT_EQ(9u, http_.requests.size());
  EXPECT_EQ(std::string(kBase) + kPresignPath, http_.requests[6].url);
  // Built again: the same entries, the time stamps of now.
  EXPECT_EQ(first.size(), http_.requests[7].body.size());
  EXPECT_NE(std::string::npos, http_.requests[7].body.find(kLogs));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// --- The browser's own log in logs.zip ------------------------------------

constexpr char kLogName[] = "phi-2026-12-03--01-02-03-004.log";

class FeedbackLogUploadTest : public FeedbackUploadTest {
 protected:
  void SetUp() override {
    FeedbackUploadTest::SetUp();
    logs_ = root_ + "/PhiLogs";
    phi_logs_dir_ = logs_;
  }
  void WriteLog(const std::string& text, bool append = false) {
    fs::create_directories(logs_);
    std::ofstream(logs_ + "/" + kLogName,
                  append ? std::ios::app : std::ios::trunc)
        << text;
  }
  // Runs the job to a submit that succeeds; the archive of the PUT.
  std::string Sent() {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(200, ""));
    http_.Answer(FakeHttp::Ok(SubmitOk()));
    Uploader().RequestRun();
    EXPECT_EQ(3u, http_.requests.size());
    return http_.requests.size() == 3u ? http_.requests[1].body : std::string();
  }
  std::vector<base::DictValue> Records(const std::string& zip) {
    std::vector<base::DictValue> out;
    std::optional<base::Value> list = base::JSONReader::Read(
        ZipEntry(zip, "collection-manifest.json"), base::JSON_PARSE_RFC);
    if (list && list->is_list()) {
      for (const base::Value& item : list->GetList()) {
        out.push_back(item.GetDict().Clone());
      }
    }
    return out;
  }
  std::string logs_;
};

TEST_F(FeedbackLogUploadTest,
       TheArchiveHoldsTheBrowsersLogBesideTheSystemLogs) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  WriteLog("[PhiClient] a line of this run\n");
  AddJob("JOB-A");
  const std::string zip = Sent();
  EXPECT_EQ(std::string("system_logs.txt\nPhiLogs/") + kLogName +
                "\ncollection-manifest.json\n",
            ZipNames(zip));
  EXPECT_EQ(kLogs, ZipEntry(zip, "system_logs.txt"));
  EXPECT_EQ("[PhiClient] a line of this run\n",
            ZipEntry(zip, std::string("PhiLogs/") + kLogName));
  const std::vector<base::DictValue> records = Records(zip);
  ASSERT_EQ(2u, records.size());
  EXPECT_EQ("system_logs.txt", Str(records[0], "archivePath"));
  EXPECT_EQ("logs/primary/system_logs.txt", Str(records[0], "relativePath"));
  EXPECT_EQ("collected", Str(records[0], "status"));
  const base::DictValue& log = records[1];
  EXPECT_EQ(std::string("PhiLogs/") + kLogName, Str(log, "archivePath"));
  EXPECT_EQ(std::string("logs/primary/PhiLogs/") + kLogName,
            Str(log, "relativePath"));
  EXPECT_EQ(31, Int(log, "originalBytes"));
  EXPECT_EQ(0, Int(log, "offset"));
  EXPECT_EQ(31, Int(log, "collectedBytes"));
  EXPECT_EQ(false, log.FindBool("truncated").value_or(true));
  EXPECT_EQ("collected", Str(log, "status"));
  // The time of Send (the job's created_at), not of the packaging, ISO 8601.
  EXPECT_EQ("2025-12-02T00:00:00Z", Str(log, "capturedAt"));
}

TEST_F(FeedbackLogUploadTest, NoLogDirectoryPutsMissingTxtInTheArchive) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  AddJob("JOB-A");
  const std::string zip = Sent();
  EXPECT_EQ("system_logs.txt\nPhiLogs/missing.txt\ncollection-manifest.json\n",
            ZipNames(zip));
  EXPECT_EQ("PhiLogs directory was not found at feedback submission time.\n",
            ZipEntry(zip, "PhiLogs/missing.txt"));
  EXPECT_EQ(2u, Records(zip).size());
}

TEST_F(FeedbackLogUploadTest, AnEmptyLogDirectoryPutsEmptyTxtInTheArchive) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  fs::create_directories(logs_);
  AddJob("JOB-A");
  const std::string zip = Sent();
  EXPECT_EQ("system_logs.txt\nPhiLogs/empty.txt\ncollection-manifest.json\n",
            ZipNames(zip));
  EXPECT_EQ("PhiLogs directory was empty at feedback submission time.\n",
            ZipEntry(zip, "PhiLogs/empty.txt"));
}

TEST_F(FeedbackLogUploadTest, AJobWithoutSystemLogsStillCarriesTheBrowsersLog) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  WriteLog("[PhiClient] a line\n");
  AddJob("JOB-A", std::nullopt);
  const std::string zip = Sent();
  EXPECT_EQ(std::string("PhiLogs/") + kLogName + "\ncollection-manifest.json\n",
            ZipNames(zip));
}

// A job queued in the old format has no snapshot: packaged as before, and it
// does not pick up the log of the session that retries it (Mac :650-664).
TEST_F(FeedbackLogUploadTest, AJobInTheOldFormatIsPackagedAsBefore) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  WriteLog("[PhiClient] a line of the retrying session\n");
  phi_logs_dir_.reset();
  AddJob("JOB-A");
  const std::string zip = Sent();
  EXPECT_EQ("system_logs.txt\ncollection-manifest.json\n", ZipNames(zip));
  EXPECT_EQ(kLogs, ZipEntry(zip, "system_logs.txt"));
  const std::vector<base::DictValue> records = Records(zip);
  ASSERT_EQ(1u, records.size());
  EXPECT_EQ("legacy_saved_source", Str(records[0], "status"));
  EXPECT_EQ("logs/system_logs.txt", Str(records[0], "relativePath"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A") + "/logs/primary"));
}

// A retry, also after a restart, sends the bytes of Send: nothing is
// fetched again (Mac :481).
TEST_F(FeedbackLogUploadTest, ARetryPackagesTheSameBytesAlthoughTheLogGrew) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  WriteLog("[PhiClient] the line at Send\n");
  AddJob("JOB-A");
  for (int i = 0; i < 2; ++i) {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(500, ""));
    http_.Answer(FakeHttp::Status(500, ""));
  }
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(6u, http_.requests.size());
  const std::string first = http_.requests[1].body;

  // The browser goes on writing, then restarts: the log is replaced, the
  // prepared archive is gone.
  WriteLog("[PhiClient] a line written after Send\n", /*append=*/true);
  uploader_.reset();
  ASSERT_TRUE(fs::remove(logs_ + "/" + kLogName));
  WriteLog("[PhiClient] the new session's line\n");
  ASSERT_TRUE(fs::remove(Dir("JOB-A") + "/prepared/logs.zip"));

  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  ASSERT_EQ(9u, http_.requests.size());
  const std::string again = http_.requests[7].body;
  EXPECT_EQ(ZipNames(first), ZipNames(again));
  const std::string name = std::string("PhiLogs/") + kLogName;
  EXPECT_EQ("[PhiClient] the line at Send\n", ZipEntry(again, name));
  EXPECT_EQ(ZipEntry(first, name), ZipEntry(again, name));
  EXPECT_EQ(std::string::npos, again.find("after Send"));
  EXPECT_EQ(std::string::npos, again.find("new session"));
}

// --- Why a PUT failed, and the server's headers ------------------------------

std::string PresignWithHeaders(const std::string& headers_json) {
  return R"({"code":0,"message":"ok","data":{"attachments":[)"
         R"({"filename":"logs.zip","object_key":"obj-1","upload_url":")" +
         std::string(kUpload) + R"(","expires_in":900,"headers":)" +
         headers_json + "}]}}";
}

int CountHeaders(const HttpRequest& request, const std::string& lower_name) {
  int count = 0;
  for (const auto& [key, value] : request.headers) {
    std::string lower = key;
    for (char& c : lower) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    count += lower == lower_name ? 1 : 0;
  }
  return count;
}

// Each kind of a failed PUT has its own text, after Mac's sentence.
TEST_F(FeedbackUploadTest, AFailedPutSaysWhichKindItWas) {
  struct Kind {
    const char* name;
    HttpResponse answer;
    const char* text;
  };
  const std::vector<Kind> kinds = {
      {"no answer", FakeHttp::Offline(),
       "A required feedback attachment failed to upload: logs.zip. "
       "The upload server did not answer."},
      {"status", FakeHttp::Status(403, ""),
       "A required feedback attachment failed to upload: logs.zip. "
       "The upload server answered HTTP status 403."},
  };
  int n = 0;
  for (const Kind& kind : kinds) {
    SCOPED_TRACE(kind.name);
    const std::string id = "JOB-" + std::to_string(n++);
    AddJob(id);
    http_ = FakeHttp();
    for (int round = 0; round < 2; ++round) {
      http_.Answer(FakeHttp::Ok(PresignOk()));
      http_.Answer(kind.answer);
      http_.Answer(kind.answer);
    }
    uploader_.reset();
    port_.delayed.clear();
    port_.logs.clear();
    Uploader().RequestRun();
    Settle();
    EXPECT_EQ(kind.text, Str(Manifest(id), "lastError"));
    bool said = false;
    for (const std::string& line : port_.logs) {
      said = said || (line.find(id) != std::string::npos &&
                      line.find(kind.text) != std::string::npos);
      EXPECT_EQ(std::string::npos, line.find(kUpload)) << line;
    }
    EXPECT_TRUE(said);
    fs::remove_all(Dir(id));
    PastTheNextTry();
  }
}

TEST_F(FeedbackUploadTest, APutOfAFileThatCannotBeReadWasNotSent) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "root reads anything";
  }
  AddJob("JOB-A");
  for (int round = 0; round < 2; ++round) {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(500, ""));
    http_.Answer(FakeHttp::Status(500, ""));
  }
  Uploader().RequestRun();
  Settle();
  const std::string archive = Dir("JOB-A") + "/prepared/logs.zip";
  ASSERT_EQ(0, chmod(archive.c_str(), 0));
  http_.requests.clear();
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Ok(PresignOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  Settle();
  EXPECT_EQ(
      "A required feedback attachment failed to upload: logs.zip. "
      "The upload request was not sent.",
      Str(Manifest("JOB-A"), "lastError"));
  chmod(archive.c_str(), 0600);
}

// A header the HTTP port reserves (curl_http_client.cc HeaderIsValid)
// would void the whole request; it is left out, named in the log, and the
// others go.
TEST_F(FeedbackUploadTest, AReservedHeaderOfTheServerIsLeftOutAndNamed) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignWithHeaders(
      R"({"Host":"bucket.example.test","Content-Length":"99",)"
      R"("connection":"close","x-amz-meta-job":"j"})")));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(3u, http_.requests.size());
  const HttpRequest& put = http_.requests[1];
  EXPECT_EQ(0, CountHeaders(put, "host"));
  EXPECT_EQ(0, CountHeaders(put, "content-length"));
  EXPECT_EQ(0, CountHeaders(put, "connection"));
  EXPECT_EQ("j", Header(put, "x-amz-meta-job"));
  bool named = false;
  for (const std::string& line : port_.logs) {
    named = named || (line.find("Host") != std::string::npos &&
                      line.find("Content-Length") != std::string::npos &&
                      line.find("connection") != std::string::npos);
    EXPECT_EQ(std::string::npos, line.find("bucket.example.test")) << line;
    EXPECT_EQ(std::string::npos, line.find("close")) << line;
  }
  EXPECT_TRUE(named);
}

// The server's Content-Type, in any case, is the only one.
TEST_F(FeedbackUploadTest, AServersLowerCaseContentTypeIsTheOnlyOne) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(
      PresignWithHeaders(R"({"content-type":"application/octet-stream"})")));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(3u, http_.requests.size());
  const HttpRequest& put = http_.requests[1];
  EXPECT_EQ(1, CountHeaders(put, "content-type"));
  EXPECT_EQ("application/octet-stream", Header(put, "content-type"));
}

TEST_F(FeedbackUploadTest, WithoutAServerContentTypeTheUploadersIsTheOnlyOne) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignWithHeaders("{}")));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(3u, http_.requests.size());
  EXPECT_EQ(1, CountHeaders(http_.requests[1], "content-type"));
  EXPECT_EQ("application/zip", Header(http_.requests[1], "Content-Type"));
}

// --- The token ----------------------------------------------------------

TEST_F(FeedbackUploadTest, AnEmptyTokenFailsTheTryWithoutARequest) {
  AddJob("JOB-A");
  port_.token = "";
  Uploader().RequestRun();
  Settle();
  EXPECT_TRUE(http_.requests.empty());
  const base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(1, Int(manifest, "retryCount"));
  EXPECT_EQ(kFeedbackNoAccessToken, Str(manifest, "lastError"));
}

// As Windows does (WFO.cc:1049-1075):
// a 401 drops the session's cached token once per request, so that the
// next try asks for a fresh one; a second 401 of that request is only a
// failure; nothing else of the session changes.
class FeedbackTokenTest : public FeedbackUploadTest {
 protected:
  void SetUp() override {
    FeedbackUploadTest::SetUp();
    config_.domain = "auth.example.test";
    config_.client_id = "CLIENT";
    StoredSession stored;
    stored.refresh_token = "RT-1";
    stored.user.sub = kSub;
    secrets_.values[kSessionSecretName] = EncodeStoredSession(stored);
    session_ = std::make_unique<AuthSession>(
        config_, &http_, &secrets_, TokenStorage::kCryptohome,
        [](size_t n) { return std::string(n, 'r'); });
    session_->Restore();
    ASSERT_TRUE(session_->signed_in());
    port_.session = session_.get();
  }
  void TearDown() override {
    uploader_.reset();
    session_.reset();
    FeedbackUploadTest::TearDown();
  }
  static HttpResponse Token(const std::string& token) {
    return FakeHttp::Ok(R"({"access_token":")" + token +
                        R"(","token_type":"Bearer","expires_in":60})");
  }

  AuthConfig config_;
  FakeSecrets secrets_;
  std::unique_ptr<AuthSession> session_;
};

TEST_F(FeedbackTokenTest, A401DropsTheTokenOnceAndTheNextTryRefreshes) {
  AddJob("JOB-A");
  http_.Answer(Token("AT-9"));
  http_.Answer(FakeHttp::Status(401, ""));
  http_.Answer(Token("AT-10"));  // The next try's fresh token.
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(6u, http_.requests.size());
  EXPECT_EQ("Bearer AT-9", Header(http_.requests[1], "Authorization"));
  EXPECT_EQ("Bearer AT-10", Header(http_.requests[3], "Authorization"));
  EXPECT_EQ("Bearer AT-10", Header(http_.requests[5], "Authorization"));
  EXPECT_EQ(1, port_.drops);
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_TRUE(session_->signed_in());
  EXPECT_FALSE(session_->reauth_required());
  EXPECT_EQ(0, secrets_.removes);
}

TEST_F(FeedbackTokenTest, ASecond401OfTheRequestIsOnlyAFailure) {
  AddJob("JOB-A");
  http_.Answer(Token("AT-9"));
  http_.Answer(FakeHttp::Status(401, ""));
  http_.Answer(Token("AT-10"));
  http_.Answer(FakeHttp::Status(401, ""));
  http_.Answer(FakeHttp::Status(401, ""));
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(5u, http_.requests.size());
  EXPECT_EQ("Bearer AT-10", Header(http_.requests[3], "Authorization"));
  EXPECT_EQ("Bearer AT-10", Header(http_.requests[4], "Authorization"));
  EXPECT_EQ(1, port_.drops);
  EXPECT_EQ("failedWaitingRetry", Str(Manifest("JOB-A"), "status"));
  EXPECT_TRUE(session_->signed_in());
  EXPECT_FALSE(session_->reauth_required());
  EXPECT_EQ(0, secrets_.removes);
  std::string token;
  session_->GetAccessToken([&](std::string t) { token = std::move(t); });
  EXPECT_EQ("AT-10", token);
  EXPECT_EQ(5u, http_.requests.size());  // From the cache: no refresh.
}

// The next request of the job (the submit) may drop it once again.
TEST_F(FeedbackTokenTest, EachRequestMayDropTheTokenOnce) {
  AddJob("JOB-A");
  http_.Answer(Token("AT-1"));
  http_.Answer(FakeHttp::Status(401, ""));
  http_.Answer(Token("AT-2"));
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(401, ""));
  http_.Answer(Token("AT-3"));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(8u, http_.requests.size());
  EXPECT_EQ(2, port_.drops);
  EXPECT_EQ("Bearer AT-3", Header(http_.requests[7], "Authorization"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// --- The account (Mac :1515, :1543, :1584, :1653) -------------------------

TEST_F(FeedbackUploadTest, NothingRunsForAGuest) {
  AddJob("JOB-A");
  port_.signed_in = false;
  Uploader().RequestRun();
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_FALSE(Uploader().running());
  EXPECT_EQ("queued", Str(Manifest("JOB-A"), "status"));
}

// Mac :1584-1586: before the submit the run ends and leaves the job.
TEST_F(FeedbackUploadTest, AnotherAccountBeforeTheSubmitEndsTheRun) {
  AddJob("JOB-A");
  http_.hold = true;
  Uploader().RequestRun();
  http_.Release(0, FakeHttp::Ok(PresignOk()));
  port_.sub = kOther;
  http_.Release(1, FakeHttp::Status(200, ""));
  EXPECT_EQ(2u, http_.held.size());
  EXPECT_FALSE(Uploader().running());
  const base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("uploading", Str(manifest, "status"));
  EXPECT_EQ(0, Int(manifest, "retryCount"));
  ASSERT_TRUE(Prepared(manifest));
  EXPECT_EQ("uploaded", Str(*Prepared(manifest), "status"));
}

// Mac :1515-1517: before the next job; the job in flight finishes.
TEST_F(FeedbackUploadTest, AnotherAccountBeforeTheNextJobEndsTheRun) {
  AddJob("JOB-A");
  AddJob("JOB-B");
  http_.hold = true;
  Uploader().RequestRun();
  http_.Release(0, FakeHttp::Ok(PresignOk()));
  http_.Release(1, FakeHttp::Status(200, ""));
  port_.sub = kOther;
  ASSERT_EQ(3u, http_.held.size());
  // A submit already sent ends as Mac's does (:1599-1607).
  http_.Release(2, FakeHttp::Ok(SubmitOk()));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_EQ(3u, http_.held.size());
  EXPECT_FALSE(Uploader().running());
  EXPECT_EQ("queued", Str(Manifest("JOB-B"), "status"));
}

// Mac :1543-1545 (before the job's preparation) and :1653-1655 (before a
// presign batch: the job fails, "account changed"). The fake answers
// another account from its n-th Account() call: the uploader asks at the
// run's start, before the job, before its preparation and before the batch.
TEST_F(FeedbackUploadTest, AnotherAccountBeforeAJobOrAPresignBatch) {
  AddJob("JOB-A");
  port_.switch_after = 2;  // The run's start and the scan's check pass.
  Uploader().RequestRun();
  EXPECT_TRUE(http_.requests.empty());
  base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("queued", Str(manifest, "status"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A") + "/prepared/logs.zip"));

  port_.account_calls = 0;
  port_.switch_after = 3;  // ... and the job's own check.
  Uploader().RequestRun();
  EXPECT_TRUE(http_.requests.empty());
  manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(1, Int(manifest, "retryCount"));
  EXPECT_EQ(
      "A required feedback attachment failed to upload: account "
      "changed.",
      Str(manifest, "lastError"));
}

// --- The user's attachments ----------------------------------------------

constexpr char kPng[] = "\x89PNG\r\n\x1a\n";

class FeedbackAttachmentsTest : public FeedbackUploadTest {
 protected:
  // A chosen image file, a chosen text file and a pasted image, as the form
  // gives them; the files are in the test's own directory.
  std::string AddJobWithAttachments(const std::string& id) {
    chosen_image_ = std::string(kPng, 8) + "chosen image bytes";
    chosen_text_ = "the text the user chose\nline two\n";
    pasted_ = std::string(kPng, 8) + "pasted image bytes";
    std::ofstream(root_ + "/shot.png", std::ios::binary) << chosen_image_;
    std::ofstream(root_ + "/notes.txt", std::ios::binary) << chosen_text_;
    FeedbackAttachment image;
    image.filename = "shot.png";
    image.is_image = true;
    image.path = root_ + "/shot.png";
    FeedbackAttachment text;
    text.filename = "notes.txt";
    text.path = root_ + "/notes.txt";
    FeedbackAttachment pasted;
    pasted.filename = "image-1.png";
    pasted.is_image = true;
    pasted.png = pasted_;
    return AddJob(id, std::string(kLogs), {image, text, pasted});
  }
  static std::vector<std::string> Names(const HttpRequest& presign) {
    std::vector<std::string> names;
    const base::DictValue body = ParseDict(presign.body);
    const base::ListValue* list = body.FindList("attachments");
    if (list) {
      for (const base::Value& item : *list) {
        names.push_back(Str(item.GetDict(), "filename") + ":" +
                        Str(item.GetDict(), "attachment_type"));
      }
    }
    return names;
  }

  std::string chosen_image_;
  std::string chosen_text_;
  std::string pasted_;
};

// The report is sent whole; each
// attachment has an object key of its own PUT.
TEST_F(FeedbackAttachmentsTest, AReportWithImagesAndFilesIsSentWhole) {
  if (access("/usr/bin/unzip", X_OK) != 0) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  const std::string dir = AddJobWithAttachments("JOB-A");
  http_.Answer(
      FakeHttp::Ok(PresignKeys({"k-logs", "k-shot", "k-pasted", "k-others"})));
  for (int i = 0; i < 4; ++i) {
    http_.Answer(FakeHttp::Status(200, ""));
  }
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(6u, http_.requests.size());
  EXPECT_EQ(
      std::vector<std::string>({"logs.zip:log", "shot.png:screenshot",
                                "image-1.png:screenshot", "others.zip:other"}),
      Names(http_.requests[0]));
  // The images are sent as they were saved; the file inside others.zip.
  EXPECT_EQ(chosen_image_, http_.requests[2].body);
  EXPECT_EQ("image/png", Header(http_.requests[2], "Content-Type"));
  EXPECT_EQ(pasted_, http_.requests[3].body);
  EXPECT_EQ("application/zip", Header(http_.requests[4], "Content-Type"));
  EXPECT_EQ("notes.txt\n", ZipNames(http_.requests[4].body));
  EXPECT_EQ(chosen_text_, ZipEntry(http_.requests[4].body, "notes.txt"));
  const base::DictValue body = ParseDict(http_.requests[5].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 4u);
  const char* keys[] = {"k-logs", "k-shot", "k-pasted", "k-others"};
  const char* names[] = {"logs.zip", "shot.png", "image-1.png", "others.zip"};
  for (size_t i = 0; i < 4; ++i) {
    EXPECT_EQ(keys[i], Str((*sent)[i].GetDict(), "object_key"));
    EXPECT_EQ(names[i], Str((*sent)[i].GetDict(), "filename"));
  }
  EXPECT_EQ(static_cast<int>(chosen_image_.size()),
            (*sent)[1].GetDict().FindInt("size"));
  EXPECT_FALSE(fs::exists(dir));
  // The user's own file is where it was.
  EXPECT_EQ(chosen_text_, ReadAll(root_ + "/notes.txt"));
}

// Mac :1685-1696, :1722-1736 (T1): a PUT that fails twice
// gets one more presign for that file alone and one more PUT.
TEST_F(FeedbackAttachmentsTest, TwoFailedPutsGetOneFreshPresignAndPut) {
  AddJobWithAttachments("JOB-A");
  http_.Answer(
      FakeHttp::Ok(PresignKeys({"k-logs", "k-shot", "k-pasted", "k-others"})));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(403, ""));  // shot.png
  http_.Answer(FakeHttp::Status(403, ""));  // shot.png, 2 s later
  http_.Answer(FakeHttp::Ok(PresignKeys({"k-shot-2"})));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(9u, http_.requests.size());
  EXPECT_EQ("PUT", http_.requests[3].method);
  EXPECT_EQ(std::string(kBase) + kPresignPath, http_.requests[4].url);
  EXPECT_EQ(std::vector<std::string>({"shot.png:screenshot"}),
            Names(http_.requests[4]));
  EXPECT_EQ("PUT", http_.requests[5].method);
  EXPECT_EQ(chosen_image_, http_.requests[5].body);
  const base::DictValue body = ParseDict(http_.requests[8].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 4u);
  EXPECT_EQ("k-shot-2", Str((*sent)[1].GetDict(), "object_key"));
  EXPECT_EQ("k-pasted", Str((*sent)[2].GetDict(), "object_key"));
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// Mac :1697-1704: when the second PUT fails too the attachment is failed with
// its retry count plus one, the manifest is written and the job fails.
TEST_F(FeedbackAttachmentsTest, TheSecondFailedPutFailsTheAttachmentAndTheJob) {
  AddJobWithAttachments("JOB-A");
  const std::string copy = ReadAll(Dir("JOB-A") + "/images/shot.png");
  http_.Answer(
      FakeHttp::Ok(PresignKeys({"k-logs", "k-shot", "k-pasted", "k-others"})));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(403, ""));
  http_.Answer(FakeHttp::Status(403, ""));
  http_.Answer(FakeHttp::Ok(PresignKeys({"k-shot-2"})));
  http_.Answer(FakeHttp::Status(500, ""));
  http_.Answer(FakeHttp::Status(500, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));  // Not to be asked for.
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(7u, http_.requests.size());
  const base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(1, Int(manifest, "retryCount"));
  EXPECT_EQ(
      "A required feedback attachment failed to upload: shot.png. "
      "The upload server answered HTTP status 500.",
      Str(manifest, "lastError"));
  const base::DictValue* logs = Prepared(manifest, 0);
  const base::DictValue* shot = Prepared(manifest, 1);
  ASSERT_TRUE(logs && shot);
  EXPECT_EQ("uploaded", Str(*logs, "status"));
  EXPECT_EQ("k-logs", Str(*logs, "objectKey"));
  EXPECT_EQ("failed", Str(*shot, "status"));
  EXPECT_EQ(1, Int(*shot, "retryCount"));
  // The user's copies are as they were saved.
  EXPECT_EQ(copy, ReadAll(Dir("JOB-A") + "/images/shot.png"));
  EXPECT_EQ(chosen_text_, ReadAll(Dir("JOB-A") + "/files/notes.txt"));
  EXPECT_EQ(pasted_, ReadAll(Dir("JOB-A") + "/images/image-1.png"));

  // The next try sends what is not uploaded, and only that.
  const size_t before = http_.requests.size();
  http_.answers.clear();
  http_.Answer(FakeHttp::Ok(PresignKeys({"k-shot-3", "k-pasted", "k-others"})));
  for (int i = 0; i < 3; ++i) {
    http_.Answer(FakeHttp::Status(200, ""));
  }
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  ASSERT_EQ(before + 5, http_.requests.size());
  EXPECT_EQ(
      std::vector<std::string>({"shot.png:screenshot", "image-1.png:screenshot",
                                "others.zip:other"}),
      Names(http_.requests[before]));
  const base::DictValue body = ParseDict(http_.requests[before + 4].body);
  const base::ListValue* sent = body.FindList("attachments");
  ASSERT_TRUE(sent && sent->size() == 4u);
  EXPECT_EQ("k-logs", Str((*sent)[0].GetDict(), "object_key"));
  EXPECT_EQ("k-shot-3", Str((*sent)[1].GetDict(), "object_key"));
}

// Mac :1555-1560: a prepared file that is missing prepares
// the job again; the user's copies are not touched.
TEST_F(FeedbackAttachmentsTest, AMissingPreparedFileIsPreparedAgain) {
  AddJobWithAttachments("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignKeys({"a", "b", "c", "d"})));
  for (int i = 0; i < 5; ++i) {
    // Two PUTs, then the fresh presign's three tries fail.
    http_.Answer(FakeHttp::Status(500, ""));
  }
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(6u, http_.requests.size());
  ASSERT_TRUE(fs::exists(Dir("JOB-A") + "/prepared/others.zip"));
  ASSERT_TRUE(fs::remove(Dir("JOB-A") + "/prepared/others.zip"));
  const std::string copy = ReadAll(Dir("JOB-A") + "/files/notes.txt");

  http_.Answer(FakeHttp::Ok(PresignKeys({"a", "b", "c", "d"})));
  for (int i = 0; i < 4; ++i) {
    http_.Answer(FakeHttp::Status(200, ""));
  }
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  PastTheNextTry();
  Uploader().RequestRun();
  ASSERT_EQ(12u, http_.requests.size());
  EXPECT_EQ("PUT", http_.requests[10].method);
  EXPECT_NE(std::string::npos, http_.requests[10].body.find("notes.txt"));
  EXPECT_EQ(copy, chosen_text_);
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// No image over 20 MiB can be attached on Linux; one whose
// manifest says so fails the preparation, naming the file, and sends nothing.
TEST_F(FeedbackAttachmentsTest, AnImageOverTheLimitFailsTheJobAndNamesTheFile) {
  AddJobWithAttachments("JOB-A");
  const std::string path = Dir("JOB-A") + "/manifest.json";
  base::DictValue manifest = ParseDict(ReadAll(path));
  base::ListValue* images = manifest.FindList("sourceImages");
  ASSERT_TRUE(images && images->size() == 2u);
  (*images)[0].GetDict().Set("size", 21.0 * 1024 * 1024);
  std::string json;
  base::JSONWriter::WriteWithOptions(
      manifest, base::JSONWriter::OPTIONS_PRETTY_PRINT, &json);
  std::ofstream(path, std::ios::binary) << json;
  Uploader().RequestRun();
  EXPECT_TRUE(http_.requests.empty());
  const base::DictValue after = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(after, "status"));
  EXPECT_NE(std::string::npos, Str(after, "lastError").find("shot.png"));
  EXPECT_TRUE(fs::exists(Dir("JOB-A") + "/images/shot.png"));
}

// Mac invalidManifest: a copy of the user's file that is gone cannot be sent.
TEST_F(FeedbackAttachmentsTest, ACopyThatIsGoneFailsTheJob) {
  AddJobWithAttachments("JOB-A");
  ASSERT_TRUE(fs::remove(Dir("JOB-A") + "/files/notes.txt"));
  Uploader().RequestRun();
  EXPECT_TRUE(http_.requests.empty());
  const base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(kFeedbackInvalidManifest, Str(manifest, "lastError"));
  EXPECT_TRUE(fs::exists(Dir("JOB-A") + "/images/shot.png"));
}

// Mac :1531-1533 (a submitted job is skipped), :1623-1626 (an unreadable
// manifest is logged and left).
TEST_F(FeedbackUploadTest, UnreadableAndSubmittedJobsAreLeftAndTheNextRuns) {
  AddJob("JOB-A");
  AddJob("JOB-B");
  AddJob("JOB-C");
  std::ofstream(Dir("JOB-A") + "/manifest.json") << "{not json";
  std::string b = ReadAll(Dir("JOB-B") + "/manifest.json");
  b.replace(b.find("\"queued\""), 8, "\"submitted\"");
  std::ofstream(Dir("JOB-B") + "/manifest.json") << b;
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  EXPECT_EQ(3u, http_.requests.size());
  EXPECT_FALSE(fs::exists(Dir("JOB-C")));
  EXPECT_EQ("{not json", ReadAll(Dir("JOB-A") + "/manifest.json"));
  EXPECT_EQ(b, ReadAll(Dir("JOB-B") + "/manifest.json"));
}

// --- Over time ------------------------------------------------------------

// Mac backoffDelay (:1768-1770): min(3600, 2^min(n, 6) * 30) seconds after
// the n-th failed try. Worked values, not the formula again.
TEST(FeedbackRetryDelayTest, MacsWaitsForTheFirstEightFailures) {
  const int64_t expected[] = {60, 120, 240, 480, 960, 1920, 1920, 1920};
  for (int n = 1; n <= 8; ++n) {
    EXPECT_EQ(expected[n - 1], FeedbackRetryDelaySeconds(n)) << n;
  }
}

// Windows ShouldDiscardFailedJob (WFO.h:142-146): at least five failed
// tries AND more than seven days old; the count alone never gives up.
TEST(FeedbackGiveUpTest, FiveTriesAndAWeekBothAreNeeded) {
  constexpr int64_t kWeek = int64_t{7} * 24 * 60 * 60;
  constexpr int64_t kCreated = 1764633600;
  EXPECT_TRUE(ShouldGiveUpFeedbackJob(5, kCreated, kCreated + kWeek + 1));
  EXPECT_FALSE(ShouldGiveUpFeedbackJob(5, kCreated, kCreated + kWeek));
  EXPECT_FALSE(ShouldGiveUpFeedbackJob(4, kCreated, kCreated + 30 * kWeek));
  EXPECT_FALSE(ShouldGiveUpFeedbackJob(99, kCreated, kCreated + 60));
  // A clock set back: never old enough.
  EXPECT_FALSE(ShouldGiveUpFeedbackJob(50, kCreated, kCreated - kWeek * 2));
}

// --- T2: the job's next try (Mac :1534-1536, :1603, :1608-1622) ----------

class FeedbackOverTimeTest : public FeedbackUploadTest {
 protected:
  // Changes the job's manifest as a test's set-up.
  void Edit(const std::string& id,
            const std::function<void(base::DictValue&)>& edit) {
    base::DictValue manifest = Manifest(id);
    edit(manifest);
    std::string json;
    base::JSONWriter::WriteWithOptions(
        manifest, base::JSONWriter::OPTIONS_PRETTY_PRINT, &json);
    std::ofstream(Dir(id) + "/manifest.json", std::ios::binary) << json;
  }
  // A job that failed `tries` times, created `age_days` days ago.
  void Aged(const std::string& id, int tries, int age_days) {
    AddJob(id);
    const double created =
        static_cast<double>(port_.Now() - int64_t{age_days} * 24 * 60 * 60);
    Edit(id, [&](base::DictValue& m) {
      m.Set("status", "failedWaitingRetry");
      m.Set("retryCount", tries);
      m.Set("createdAt", created);
    });
  }
  // Answers for one whole successful job.
  void AnswerSuccess() {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(200, ""));
    http_.Answer(FakeHttp::Ok(SubmitOk()));
  }
  // Answers for a job whose submit fails three times.
  void AnswerSubmitDown() {
    http_.Answer(FakeHttp::Ok(PresignOk()));
    http_.Answer(FakeHttp::Status(200, ""));
    for (int i = 0; i < 3; ++i) {
      http_.Answer(FakeHttp::Status(503, ""));
    }
  }
  std::optional<double> NextTry(const std::string& id) {
    return Manifest(id).FindDouble("nextAttemptAt");
  }
};

TEST_F(FeedbackOverTimeTest, AFailedJobWaitsForItsTimeAndIsTriedThen) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  const int64_t failed_at = port_.Now();
  EXPECT_EQ(static_cast<double>(failed_at + 60), NextTry("JOB-A"));
  const size_t sent = http_.requests.size();

  port_.now_ms = (failed_at + 59) * 1000;
  Uploader().RequestRun();
  Settle();
  EXPECT_EQ(sent, http_.requests.size());
  EXPECT_EQ(1, Int(Manifest("JOB-A"), "retryCount"));

  // At its time (not before: Mac's `>`), with the uploaded archive kept.
  port_.now_ms = (failed_at + 60) * 1000;
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(sent + 1, http_.requests.size());
  EXPECT_EQ(std::string(kBase) + kSubmitPath, http_.requests[sent].url);
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

TEST_F(FeedbackOverTimeTest, TheSecondFailureWaitsTwoMinutes) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  PastTheNextTry();
  for (int i = 0; i < 3; ++i) {
    http_.Answer(FakeHttp::Status(503, ""));
  }
  Uploader().RequestRun();
  Settle();
  EXPECT_EQ(2, Int(Manifest("JOB-A"), "retryCount"));
  EXPECT_EQ(static_cast<double>(port_.Now() + 120), NextTry("JOB-A"));
}

// A manifest without nextAttemptAt: tried at once.
TEST_F(FeedbackOverTimeTest, AJobWithoutANextTryIsTriedAtOnce) {
  Aged("JOB-A", 2, 1);
  ASSERT_FALSE(NextTry("JOB-A"));
  AnswerSuccess();
  Uploader().RequestRun();
  EXPECT_EQ(3u, http_.requests.size());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// The time is in the manifest: a new uploader (a restart) keeps to it.
TEST_F(FeedbackOverTimeTest, TheNextTrySurvivesARestart) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  const size_t sent = http_.requests.size();
  uploader_.reset();
  port_.delayed.clear();
  Uploader().RequestRun();
  EXPECT_EQ(sent, http_.requests.size());
  EXPECT_EQ("failedWaitingRetry", Str(Manifest("JOB-A"), "status"));
}

// The wall clock set back: the job waits until the clock reaches its time
// again (Mac's rule; bounded by how far the clock went back). Set forward:
// it is tried early, which is harmless.
TEST_F(FeedbackOverTimeTest, AClockSetBackWaitsAndAClockSetForwardTriesEarly) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  const size_t sent = http_.requests.size();
  const int64_t failed_at_ms = port_.now_ms;
  port_.now_ms = failed_at_ms - int64_t{24} * 3600 * 1000;
  Uploader().RequestRun();
  EXPECT_EQ(sent, http_.requests.size());
  port_.now_ms = failed_at_ms + int64_t{24} * 3600 * 1000;
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  EXPECT_EQ(sent + 1, http_.requests.size());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// --- T3: the rescan 60 s after a run (Mac :1459-1495) ---------------------

TEST_F(FeedbackOverTimeTest, NoRescanWhenNothingIsLeftToRetry) {
  Uploader().RequestRun();  // An empty queue.
  EXPECT_TRUE(port_.delayed.empty());
  AddJob("JOB-A");
  AnswerSuccess();
  Uploader().RequestRun();
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_TRUE(port_.delayed.empty());
}

TEST_F(FeedbackOverTimeTest, AFailedJobIsSentByTheRescanWithNothingPressed) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  EXPECT_EQ(std::vector<int>({60000}), port_.Delays());
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_TRUE(port_.delayed.empty());  // Nothing left: not armed again.
}

// While a job waits for a later time, every pass arms the next rescan.
TEST_F(FeedbackOverTimeTest, TheRescanComesAgainWhileAJobWaits) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  PastTheNextTry();
  for (int i = 0; i < 3; ++i) {
    http_.Answer(FakeHttp::Status(503, ""));
  }
  Uploader().RequestRun();
  Settle();  // Second failure: 120 s.
  port_.delayed.clear();
  const size_t sent = http_.requests.size();
  // A start now: the job is ahead, a rescan is armed.
  Uploader().RequestRun();
  ASSERT_EQ(std::vector<int>({60000}), port_.Delays());
  ASSERT_TRUE(port_.RunNextDelayed());  // At 60 s: still ahead.
  EXPECT_EQ(sent, http_.requests.size());
  ASSERT_EQ(std::vector<int>({60000}), port_.Delays());
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  ASSERT_TRUE(port_.RunNextDelayed());  // At 120 s: tried.
  EXPECT_EQ(sent + 1, http_.requests.size());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_TRUE(port_.delayed.empty());
}

// A newer request replaces the pending one: the older does nothing.
TEST_F(FeedbackOverTimeTest, ANewerRescanReplacesThePendingOne) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  Uploader().RequestRun();  // Ahead: arms a second rescan.
  ASSERT_EQ(std::vector<int>({60000, 60000}), port_.Delays());
  const size_t sent = http_.requests.size();
  // The first one fires at the job's time: replaced, it runs nothing.
  FakeUploadPort::Delayed first = std::move(port_.delayed[0]);
  port_.delayed.erase(port_.delayed.begin());
  port_.now_ms = first.due_ms;
  first.task();
  EXPECT_EQ(sent, http_.requests.size());
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_EQ(sent + 1, http_.requests.size());
}

TEST_F(FeedbackOverTimeTest, ARescanAfterSignOutDoesNothingAndStops) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  const size_t sent = http_.requests.size();
  port_.signed_in = false;
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_EQ(sent, http_.requests.size());
  EXPECT_TRUE(port_.delayed.empty());
  // Mac: the queue stays on the device (no removal at sign-out); the
  // account's next sign-in sends it.
  EXPECT_TRUE(fs::exists(Dir("JOB-A")));
  port_.signed_in = true;
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// Mac :1470-1475: the rescan runs the queue of
// whoever is signed in when it comes; the old account's jobs are not sent.
TEST_F(FeedbackOverTimeTest, ARescanAfterASwitchRunsTheOtherAccountsQueue) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  PastTheNextTry();
  port_.sub = kOther;
  port_.data_dir = FeedbackAccountDir(root_, kOther);
  AddJob("JOB-B");
  const std::string mine =
      FeedbackAccountDir(root_, kSub) + "/feedbackOutbox/JOB-A/manifest.json";
  const std::string before = ReadAll(mine);
  const size_t sent = http_.requests.size();
  AnswerSuccess();
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_EQ(sent + 3, http_.requests.size());
  EXPECT_FALSE(fs::exists(Dir("JOB-B")));
  EXPECT_EQ(before, ReadAll(mine));
}

// During a run a rescan does nothing (Mac :1480-1482): the run arms its own.
TEST_F(FeedbackOverTimeTest, ARescanDuringARunDoesNothing) {
  AddJob("JOB-A");
  AnswerSubmitDown();
  Uploader().RequestRun();
  Settle();
  PastTheNextTry();
  ASSERT_EQ(1u, port_.delayed.size());
  FakeUploadPort::Delayed rescan = std::move(port_.delayed[0]);
  port_.delayed.clear();
  http_ = FakeHttp();
  http_.hold = true;
  Uploader().RequestRun();
  ASSERT_EQ(1u, http_.held.size());
  // A job that appears with no request for a run (not a Send): only a
  // second run would send it now.
  AddJob("JOB-B");
  rescan.task();
  EXPECT_EQ(1u, http_.held.size());
  http_.Release(0, FakeHttp::Ok(SubmitOk()));
  EXPECT_FALSE(Uploader().running());
  EXPECT_EQ(1u, http_.held.size());  // No second run after it.
  EXPECT_TRUE(port_.delayed.empty());
  EXPECT_EQ("queued", Str(Manifest("JOB-B"), "status"));
}

// --- Destruction and quit ------------------------------------------------

TEST_F(FeedbackOverTimeTest, TimersAfterTheUploaderIsGoneDoNothing) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Offline());
  Uploader().RequestRun();
  ASSERT_EQ(std::vector<int>({2000}), port_.Delays());
  const std::string before = ReadAll(Dir("JOB-A") + "/manifest.json");
  uploader_.reset();
  http_.Answer(FakeHttp::Ok(PresignOk()));
  EXPECT_EQ(2000, port_.RunOneWait());
  EXPECT_EQ(1u, http_.requests.size());
  EXPECT_EQ(before, ReadAll(Dir("JOB-A") + "/manifest.json"));

  // A rescan too.
  http_ = FakeHttp();
  AnswerSubmitDown();
  PastTheNextTry();
  Uploader().RequestRun();
  Settle();
  ASSERT_EQ(std::vector<int>({60000}), port_.Delays());
  uploader_.reset();
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_EQ(5u, http_.requests.size());
}

// A job cut off in a wait (Ctrl+Q) is taken up by the next start where it
// was: the uploaded archive is not sent again and the tries start afresh
// (the waits are not stored).
TEST_F(FeedbackOverTimeTest, AJobCutOffInAWaitGoesOnAtTheNextStart) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Ok(PresignOk()));
  http_.Answer(FakeHttp::Status(200, ""));
  http_.Answer(FakeHttp::Status(503, ""));
  Uploader().RequestRun();
  ASSERT_EQ(std::vector<int>({2000}), port_.Delays());
  EXPECT_EQ("submitting", Str(Manifest("JOB-A"), "status"));
  uploader_.reset();
  port_.delayed.clear();  // The framework drops them at shutdown.
  http_.Answer(FakeHttp::Ok(SubmitOk()));
  Uploader().RequestRun();
  ASSERT_EQ(4u, http_.requests.size());
  EXPECT_EQ(std::string(kBase) + kSubmitPath, http_.requests[3].url);
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// A Send during a run that a wait makes long is served after it.
TEST_F(FeedbackOverTimeTest, ASendDuringAWaitIsNotLost) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Offline());
  Uploader().RequestRun();
  ASSERT_TRUE(Uploader().running());
  AddJob("JOB-B");
  Uploader().RequestRun();
  for (int i = 0; i < 2; ++i) {
    AnswerSuccess();
  }
  Settle();
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_FALSE(fs::exists(Dir("JOB-B")));
}

// --- The account during the tries ----------------------------------------

// Mac looks at the account at its steps, not inside a wait; Linux looks again
// before each request that carries the token, so the old account's job is
// never sent with the new account's token.
TEST_F(FeedbackOverTimeTest, AnAccountSwitchDuringAWaitSendsNothing) {
  AddJob("JOB-A");
  http_.Answer(FakeHttp::Offline());
  Uploader().RequestRun();
  ASSERT_EQ(std::vector<int>({2000}), port_.Delays());
  port_.sub = kOther;
  port_.token = "TOKEN-OF-THE-OTHER";
  AnswerSuccess();
  Settle();
  EXPECT_EQ(1u, http_.requests.size());
  EXPECT_FALSE(Uploader().running());
  const base::DictValue manifest = Manifest("JOB-A");
  EXPECT_EQ("failedWaitingRetry", Str(manifest, "status"));
  EXPECT_EQ(
      "A required feedback attachment failed to upload: account "
      "changed.",
      Str(manifest, "lastError"));
}

// --- The give-up (at Mac's two places) -------------------------------------

TEST_F(FeedbackOverTimeTest, BeforeATryOnlyFiveTriesAndAWeekGiveUp) {
  struct Case {
    int tries;
    int days;
    bool given_up;
  };
  const Case cases[] = {{5, 8, true},
                        {5, 6, false},
                        {4, 8, false},
                        {4, 6, false},
                        {50, 1, false}};
  int n = 0;
  for (const Case& c : cases) {
    SCOPED_TRACE(testing::Message()
                 << c.tries << " tries, " << c.days << " days");
    const std::string id = "JOB-" + std::to_string(n++);
    Aged(id, c.tries, c.days);
    http_ = FakeHttp();
    AnswerSuccess();
    port_.told = 0;
    port_.logs.clear();
    port_.delayed.clear();
    uploader_.reset();
    Uploader().RequestRun();
    EXPECT_FALSE(fs::exists(Dir(id)));
    EXPECT_EQ(c.given_up ? 0u : 3u, http_.requests.size());
    EXPECT_EQ(c.given_up ? 1 : 0, port_.told);
    bool logged = false;
    for (const std::string& line : port_.logs) {
      logged = logged || (line.find("given up") != std::string::npos &&
                          line.find(id) != std::string::npos &&
                          line.find("retryCount=" + std::to_string(c.tries)) !=
                              std::string::npos);
    }
    EXPECT_EQ(c.given_up, logged);
  }
}

TEST_F(FeedbackOverTimeTest, AfterAFailureOnlyFiveTriesAndAWeekGiveUp) {
  struct Case {
    int tries_before;
    int days;
    bool given_up;
  };
  const Case cases[] = {
      {4, 8, true}, {4, 6, false}, {3, 8, false}, {3, 6, false}};
  int n = 0;
  for (const Case& c : cases) {
    SCOPED_TRACE(testing::Message()
                 << c.tries_before << " tries, " << c.days << " days");
    const std::string id = "JOB-" + std::to_string(n++);
    Aged(id, c.tries_before, c.days);
    http_ = FakeHttp();
    for (int i = 0; i < 3; ++i) {
      http_.Answer(FakeHttp::Status(503, ""));
    }
    port_.told = 0;
    port_.delayed.clear();
    uploader_.reset();
    Uploader().RequestRun();
    Settle();
    EXPECT_EQ(3u, http_.requests.size());
    EXPECT_EQ(!c.given_up, fs::exists(Dir(id)));
    EXPECT_EQ(c.given_up ? 1 : 0, port_.told);
    // Nothing else to retry: no rescan after a give-up.
    EXPECT_EQ(c.given_up ? 0u : 1u, port_.delayed.size());
    if (!c.given_up) {
      EXPECT_EQ(c.tries_before + 1, Int(Manifest(id), "retryCount"));
      fs::remove_all(Dir(id));
    }
  }
}

// One notice per run, whatever the number; none without a give-up.
TEST_F(FeedbackOverTimeTest, OneNoticePerRun) {
  Aged("JOB-A", 5, 8);
  Aged("JOB-B", 9, 30);
  Uploader().RequestRun();
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_FALSE(fs::exists(Dir("JOB-B")));
  EXPECT_EQ(1, port_.told);
  AddJob("JOB-C");
  AnswerSuccess();
  Uploader().RequestRun();
  EXPECT_EQ(1, port_.told);
}

// With no Phi window active the port holds the notice; the log says so.
TEST_F(FeedbackOverTimeTest, WithoutAnActiveWindowTheLogSaysTheNoticeWaits) {
  Aged("JOB-A", 5, 8);
  port_.window = false;
  Uploader().RequestRun();
  EXPECT_EQ(1, port_.told);
  bool said = false;
  for (const std::string& line : port_.logs) {
    said = said || line.find("no Phi window is active") != std::string::npos;
  }
  EXPECT_TRUE(said);
}

// The week by the wall clock (an accepted consequence): a clock set
// forward by a week gives up a job with five quick failures; set back, the
// count alone never gives it up.
TEST_F(FeedbackOverTimeTest, TheWeekIsTheWallClocks) {
  AddJob("JOB-A");
  Edit("JOB-A", [&](base::DictValue& m) {
    m.Set("status", "failedWaitingRetry");
    m.Set("retryCount", 5);
    m.Set("createdAt", static_cast<double>(port_.Now()));
  });
  port_.now_ms += int64_t{8} * 24 * 3600 * 1000;
  Uploader().RequestRun();
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
  EXPECT_TRUE(http_.requests.empty());

  AddJob("JOB-B");
  Edit("JOB-B", [&](base::DictValue& m) {
    m.Set("status", "failedWaitingRetry");
    m.Set("retryCount", 40);
    m.Set("createdAt", static_cast<double>(port_.Now()));
  });
  port_.now_ms -= int64_t{30} * 24 * 3600 * 1000;
  AnswerSuccess();
  Uploader().RequestRun();
  EXPECT_EQ(3u, http_.requests.size());
}

// Mac :1522-1525: a queue that cannot be read is tried again by the rescan.
TEST_F(FeedbackOverTimeTest, AScanThatFailedIsTriedAgain) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "root reads anything";
  }
  AddJob("JOB-A");
  const fs::path outbox = fs::path(Dir("JOB-A")).parent_path();
  fs::permissions(outbox, fs::perms::owner_read, fs::perm_options::remove);
  Uploader().RequestRun();
  fs::permissions(outbox, fs::perms::owner_read, fs::perm_options::add);
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_EQ(std::vector<int>({60000}), port_.Delays());
  AnswerSuccess();
  ASSERT_TRUE(port_.RunNextDelayed());
  EXPECT_FALSE(fs::exists(Dir("JOB-A")));
}

// --- Runs -----------------------------------------------------------------

// A request during a run starts nothing beside it and is served by one more
// run when it ends.
TEST_F(FeedbackUploadTest, ARequestDuringARunIsServedAfterIt) {
  AddJob("JOB-A");
  http_.hold = true;
  Uploader().RequestRun();
  ASSERT_EQ(1u, http_.held.size());
  AddJob("JOB-B");  // Stored by a Send during the run.
  Uploader().RequestRun();
  Uploader().RequestRun();
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_TRUE(Uploader().running());

  http_.Release(0, FakeHttp::Ok(PresignOk()));
  http_.Release(1, FakeHttp::Status(200, ""));
  // The run lists its jobs when it starts: JOB-B waits for the next run.
  http_.Release(2, FakeHttp::Ok(SubmitOk()));
  ASSERT_EQ(4u, http_.held.size());
  EXPECT_EQ(std::string(kBase) + kPresignPath, http_.held[3].request.url);
  EXPECT_TRUE(Uploader().running());
  http_.Release(3, FakeHttp::Ok(PresignOk()));
  http_.Release(4, FakeHttp::Status(200, ""));
  http_.Release(5, FakeHttp::Ok(SubmitOk()));
  EXPECT_EQ(6u, http_.held.size());
  EXPECT_FALSE(Uploader().running());
  EXPECT_FALSE(fs::exists(Dir("JOB-B")));
}

// An answer after the uploader is gone changes nothing.
TEST_F(FeedbackUploadTest, AnAnswerAfterTheUploaderIsGoneChangesNothing) {
  AddJob("JOB-A");
  http_.hold = true;
  Uploader().RequestRun();
  ASSERT_EQ(1u, http_.held.size());
  const std::string before = ReadAll(Dir("JOB-A") + "/manifest.json");
  uploader_.reset();
  http_.Release(0, FakeHttp::Ok(PresignOk()));
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_EQ(before, ReadAll(Dir("JOB-A") + "/manifest.json"));
}

}  // namespace
}  // namespace phi_client
