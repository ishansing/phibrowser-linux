// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/curl_http_client.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/curl_api.h"
#include "client/http_client.h"
#include "client/ui_channel.h"

namespace phi_client {

namespace {

// libcurl's stable option and info numbers (curl.h, 7.x and 8.x). The type
// bases: long 0, object pointer 10000, function pointer 20000, off_t 30000.
constexpr int kOptWriteData = 10001;
constexpr int kOptUrl = 10002;
constexpr int kOptWriteFunction = 20011;
constexpr int kOptPostFields = 10015;
constexpr int kOptUserAgent = 10018;
constexpr int kOptHttpHeader = 10023;
constexpr int kOptCustomRequest = 10036;
constexpr int kOptNoProgress = 43;
constexpr int kOptPost = 47;
constexpr int kOptFollowLocation = 52;
constexpr int kOptSslVerifyPeer = 64;
constexpr int kOptCaInfo = 10065;
constexpr int kOptMaxRedirs = 68;
constexpr int kOptSslVerifyHost = 81;
constexpr int kOptHttpVersion = 84;
constexpr int kOptHeaderOpt = 229;
constexpr long kHeaderSeparate = 1;  // CURLHEADER_SEPARATE: none to a proxy.
constexpr int kOptSslVersion = 32;
constexpr int kOptNoProxy = 10177;
constexpr long kSslVersionTls12 = 6;  // CURL_SSLVERSION_TLSv1_2: this or newer.
constexpr int kOptNoSignal = 99;
constexpr int kOptTimeoutMs = 155;
constexpr int kOptConnectTimeoutMs = 156;
constexpr int kOptProtocols = 181;
constexpr int kOptRedirProtocols = 182;
constexpr int kOptPostFieldSizeLarge = 30120;
constexpr int kOptMaxFileSizeLarge = 30117;
constexpr int kOptHeaderData = 10029;      // CURLOPT_HEADERDATA, 7.10
constexpr int kOptHeaderFunction = 20079;  // CURLOPT_HEADERFUNCTION, 7.7.2
constexpr int kOptSuppressConnectHeaders = 265;  // 7.54.0
constexpr int kInfoResponseCode = 0x200002;
constexpr int kInfoContentType = 0x100012;  // CURLINFO_CONTENT_TYPE.
// CURLINFO_PRETRANSFER_TIME_T (7.61.0): 0 until the connect phase is over.
constexpr int kInfoPretransferTime = 0x600035;
constexpr int kInfoSizeUpload = 0x600007;  // CURLINFO_SIZE_UPLOAD_T, 7.55.0
constexpr long kHttpVersion11 = 2;
constexpr long kProtoHttp = 1;
constexpr long kProtoHttps = 2;
constexpr int kMsgDone = 1;

struct Msg {  // CURLMsg
  int msg;
  void* easy;
  union {
    void* whatever;
    int result;
  } data;
};

std::string Lower(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

bool IsTokenChar(char c) {
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
      (c >= '0' && c <= '9')) {
    return true;
  }
  return std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
}

bool HeaderIsValid(const std::pair<std::string, std::string>& header) {
  if (header.first.empty()) {
    return false;
  }
  for (char c : header.first) {
    if (!IsTokenChar(c)) {
      return false;
    }
  }
  // Headers that frame the request or name its target are libcurl's: a
  // caller's would override them (request smuggling, a token sent to
  // another host).
  const std::string name = Lower(header.first);
  for (const char* reserved : {"host", "content-length", "transfer-encoding",
                               "connection", "expect", "te", "upgrade"}) {
    if (name == reserved) {
      return false;
    }
  }
  for (char c : header.second) {
    const unsigned char u = static_cast<unsigned char>(c);
    if ((u < 0x20 && u != '\t') || u == 0x7f) {
      return false;
    }
  }
  return true;
}

bool MethodIsKnown(const std::string& method) {
  return method == "GET" || method == "POST" || method == "PUT" ||
         method == "PATCH" || method == "DELETE";
}

}  // namespace

namespace {

enum class Scheme { kNone, kHttp, kHttps };

// The one place the scheme is read: case-insensitive (RFC 3986), as libcurl
// reads it. Everything that depends on it (what IsUrlAllowed accepts, which
// requests never go to a proxy) uses this, so they cannot disagree.
Scheme SchemeOf(const std::string& url, size_t* after_slashes) {
  const std::string head = Lower(url.substr(0, 8));
  if (head.compare(0, 8, "https://") == 0) {
    *after_slashes = 8;
    return Scheme::kHttps;
  }
  if (head.compare(0, 7, "http://") == 0) {
    *after_slashes = 7;
    return Scheme::kHttp;
  }
  return Scheme::kNone;
}

}  // namespace

bool IsUrlAllowed(const std::string& url) {
  for (char c : url) {
    const unsigned char u = static_cast<unsigned char>(c);
    // A backslash is a slash to some parsers: not worth the doubt.
    if (u <= 0x20 || u == 0x7f || c == '\\') {
      return false;
    }
  }
  const std::string lowered = Lower(url);
  size_t start = 0;
  const Scheme scheme = SchemeOf(url, &start);
  if (scheme == Scheme::kNone) {
    return false;
  }
  const bool https = scheme == Scheme::kHttps;
  const size_t end = lowered.find_first_of("/?#", start);
  const std::string authority =
      lowered.substr(start, end == std::string::npos ? end : end - start);
  if (authority.empty() || authority.find('@') != std::string::npos) {
    return false;
  }
  // The host, without the port.
  std::string host;
  if (authority[0] == '[') {
    const size_t close = authority.find(']');
    if (close == std::string::npos) {
      return false;
    }
    host = authority.substr(0, close + 1);
  } else {
    host = authority.substr(0, authority.find(':'));
  }
  if (host.empty()) {
    return false;
  }
  if (https) {
    return true;
  }
  return host == "127.0.0.1" || host == "localhost" || host == "[::1]";
}

struct CurlHttpClient::Job {
  uint64_t id = 0;
  HttpRequest request;
  std::function<void(HttpResponse)> done;
  void* easy = nullptr;
  void* headers = nullptr;
  std::string body;
  std::string content_type;
  std::vector<std::string> date;
  std::vector<std::string> retry_after;
  size_t max_bytes = 0;
  bool too_big = false;
  // The idle limit's bookkeeping (I/O thread): bytes of the head seen, the
  // bytes moved at the last check and when that count last changed.
  size_t header_bytes = 0;
  // The blank line that ends the head came: later lines are a trailer.
  bool head_ended = false;
  int64_t moved = 0;
  std::chrono::steady_clock::time_point quiet_since;
  // A streamed request (OpenStream): its callbacks, the status and the
  // Content-Type fields of the head being read, whether on_head ran, and
  // the body bytes handed on (for the idle limit).
  bool stream = false;
  HttpStreamCallbacks stream_callbacks;
  int head_status = 0;
  std::vector<std::string> content_type_fields;
  bool headed = false;
  size_t streamed = 0;
};

namespace {

size_t WriteBody(char* data, size_t size, size_t count, void* user) {
  auto* job = static_cast<CurlHttpClient::Job*>(user);
  const size_t total = size * count;
  if (job->body.size() + total > job->max_bytes) {
    job->too_big = true;
    return 0;  // libcurl stops with a write error.
  }
  job->body.append(data, total);
  return total;
}

std::string Trim(const std::string& text) {
  const char* space = " \t\r\n";
  const size_t first = text.find_first_not_of(space);
  if (first == std::string::npos) {
    return "";
  }
  return text.substr(first, text.find_last_not_of(space) - first + 1);
}

// One line of a head, as libcurl hands them over (a proxy's CONNECT answer
// is suppressed). A status line starts a new head, so a 1xx head or a
// followed redirect's leaves nothing; the lines after the head's blank line
// (a chunked body's trailer) and a folded continuation line are ignored.
size_t ReadHeader(char* data, size_t size, size_t count, void* user) {
  auto* job = static_cast<CurlHttpClient::Job*>(user);
  const size_t total = size * count;
  job->header_bytes += total;
  const std::string line(data, total);
  if (line.compare(0, 5, "HTTP/") == 0) {
    job->date.clear();
    job->retry_after.clear();
    job->head_ended = false;
    return total;
  }
  if (line == "\r\n" || line == "\n") {
    job->head_ended = true;
    return total;
  }
  if (job->head_ended) {
    return total;
  }
  const size_t colon = line.find(':');
  if (line.empty() || line[0] == ' ' || line[0] == '\t' ||
      colon == std::string::npos) {
    return total;
  }
  const std::string name = Lower(line.substr(0, colon));
  if (name == "date") {
    job->date.push_back(Trim(line.substr(colon + 1)));
  } else if (name == "retry-after") {
    job->retry_after.push_back(Trim(line.substr(colon + 1)));
  }
  return total;
}

// A streamed request's body: each read handed on as it came, nothing kept.
size_t WriteStream(char* data, size_t size, size_t count, void* user) {
  auto* job = static_cast<CurlHttpClient::Job*>(user);
  const size_t total = size * count;
  job->streamed += total;
  if (job->headed) {  // Bytes come after the head (HttpStreamCallbacks).
    job->stream_callbacks.on_bytes(std::string(data, total));
  }
  return total;
}

// A streamed request's head: ReadHeader's fields, plus the status and every
// Content-Type field; on_head at the blank line that ends the first head
// whose status is not 1xx (a trailer's blank line comes after it).
size_t ReadStreamHeader(char* data, size_t size, size_t count, void* user) {
  auto* job = static_cast<CurlHttpClient::Job*>(user);
  const size_t total = ReadHeader(data, size, count, user);
  const std::string line(data, size * count);
  if (line.compare(0, 5, "HTTP/") == 0) {
    const size_t space = line.find(' ');
    int status = 0;
    if (space == std::string::npos ||
        !base::StringToInt(line.substr(space + 1, 3), &status)) {
      status = 0;
    }
    job->head_status = status;
    job->content_type_fields.clear();
    return total;
  }
  if (line == "\r\n" || line == "\n") {
    if (!job->headed && job->head_status >= 200) {
      job->headed = true;
      HttpStreamHead head;
      head.status = job->head_status;
      head.content_type = job->content_type_fields;
      head.date = job->date;
      head.retry_after = job->retry_after;
      job->stream_callbacks.on_head(std::move(head));
    }
    return total;
  }
  const size_t colon = line.find(':');
  if (!job->head_ended && colon != std::string::npos && line[0] != ' ' &&
      line[0] != '\t' && Lower(line.substr(0, colon)) == "content-type") {
    job->content_type_fields.push_back(Trim(line.substr(colon + 1)));
  }
  return total;
}

}  // namespace

CurlHttpClient::CurlHttpClient(UiChannel* channel, CurlHttpOptions options)
    : channel_(channel), options_(std::move(options)) {
  api_ = CurlApi::Load(options_.sonames, &reason_);
  if (!api_) {
    if (options_.log) {
      options_.log("http: libcurl is not available: " + reason_);
    }
    return;
  }
  multi_ = api_->multi_init();
  if (!multi_) {
    reason_ = "curl_multi_init failed";
    api_.reset();
    return;
  }
  thread_ = std::thread([this] { Loop(); });
}

CurlHttpClient::CurlHttpClient(CurlHttpOptions options)
    : CurlHttpClient(nullptr, std::move(options)) {}

CurlHttpClient::~CurlHttpClient() {
  alive_->store(false);  // UI thread: queued completions see it.
  if (!thread_.joinable()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  api_->multi_wakeup(multi_);
  thread_.join();
  // What was in flight is dropped without a call to its `done`; each held the
  // channel.
  for (size_t i = 0; channel_ && i < dropped_ + new_jobs_.size(); ++i) {
    channel_->Release();
  }
  api_->multi_cleanup(multi_);
}

std::string CurlHttpClient::Describe() const {
  return api_ ? "libcurl " + api_->version + " (" + api_->ssl_version + ")"
              : "";
}

void CurlHttpClient::Send(const HttpRequest& request,
                          std::function<void(HttpResponse)> done) {
  SendCancelable(request, std::move(done));
}

uint64_t CurlHttpClient::SendCancelable(
    const HttpRequest& request,
    std::function<void(HttpResponse)> done) {
  auto job = std::make_unique<Job>();
  job->request = request;
  job->done = done ? std::move(done) : [](const HttpResponse&) {};
  job->max_bytes = options_.max_response_bytes;
  if (channel_) {
    channel_->Retain();
  }
  const uint64_t id = next_id_++;
  job->id = id;

  if (!Acceptable(request)) {
    if (options_.log && api_) {
      options_.log("http: a request was refused before it was sent");
    }
    Complete(std::move(job), false, 0);
    return id;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    new_jobs_.push_back(std::move(job));
  }
  api_->multi_wakeup(multi_);
  return id;
}

void CurlHttpClient::Cancel(uint64_t id) {
  if (!api_) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    cancels_.push_back(id);
  }
  api_->multi_wakeup(multi_);
}

bool CurlHttpClient::Acceptable(const HttpRequest& request) const {
  // A GET with a body would go out as a POST: not what was asked for.
  bool acceptable =
      api_ && IsUrlAllowed(request.url) && MethodIsKnown(request.method) &&
      !(request.method == "GET" && (!request.body.empty() || request.has_body));
  for (const auto& header : request.headers) {
    acceptable = acceptable && HeaderIsValid(header);
  }
  return acceptable;
}

uint64_t CurlHttpClient::OpenStream(const HttpRequest& request,
                                    HttpStreamCallbacks callbacks) {
  auto job = std::make_unique<Job>();
  job->request = request;
  job->stream = true;
  job->stream_callbacks = std::move(callbacks);
  HttpStreamCallbacks& set = job->stream_callbacks;
  if (!set.on_head) {
    set.on_head = [](const HttpStreamHead&) {};
  }
  if (!set.on_bytes) {
    set.on_bytes = [](const std::string&) {};
  }
  if (!set.on_end) {
    set.on_end = [](bool) {};
  }
  job->max_bytes = 0;  // No read limit (libcurl's 0).
  const uint64_t id = next_id_++;
  job->id = id;
  if (channel_ || !Acceptable(request)) {
    if (options_.log && api_) {
      options_.log("http: a stream was refused before it was sent");
    }
    Complete(std::move(job), false, 0);
    return id;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    new_jobs_.push_back(std::move(job));
  }
  api_->multi_wakeup(multi_);
  return id;
}

void CurlHttpClient::Complete(std::unique_ptr<Job> job,
                              bool transport_ok,
                              int status) {
  if (job->stream) {
    // On the I/O thread, or inside OpenStream for a refused stream.
    auto on_end = std::move(job->stream_callbacks.on_end);
    const bool headed = job->headed;
    job.reset();
    on_end(headed);
    return;
  }
  HttpResponse response;
  response.transport_ok = transport_ok;
  if (transport_ok) {
    response.status = status;
    response.body = std::move(job->body);
    response.content_type = std::move(job->content_type);
    response.date = std::move(job->date);
    response.retry_after = std::move(job->retry_after);
  }
  if (!channel_) {
    // The mode without a channel: here, on the I/O thread (or inside Send
    // for a refused request). The destructor joins that thread first.
    auto done = std::move(job->done);
    job.reset();
    done(std::move(response));
    return;
  }
  UiChannel* channel = channel_;
  std::shared_ptr<std::atomic<bool>> alive = alive_;
  auto done = std::move(job->done);
  job.reset();
  // The channel runs it on the UI thread, then lets go of the hold taken in
  // SendCancelable.
  channel->Post([channel, alive, done = std::move(done),
                 response = std::move(response)]() mutable {
    // Let go first: `done` may destroy the channel (sign-out, shutdown).
    channel->Release();
    if (alive->load()) {
      done(std::move(response));
    }
  });
}

namespace {

// Sets one option; false when libcurl refuses.
template <typename T>
bool Set(const CurlApi& api, void* easy, int option, T value) {
  return api.easy_setopt(easy, option, value) == 0;
}

}  // namespace

void CurlHttpClient::Loop() {
  const CurlApi& api = *api_;
  std::unordered_map<void*, std::unique_ptr<Job>> active;

  auto finish = [&](void* easy, bool ok, int code) {
    auto found = active.find(easy);
    if (found == active.end()) {
      return;
    }
    std::unique_ptr<Job> job = std::move(found->second);
    active.erase(found);
    api.multi_remove_handle(multi_, easy);
    long status = 0;
    if (ok) {
      api.easy_getinfo(easy, kInfoResponseCode, &status);
      // Owned by the handle: copied before the cleanup below.
      const char* type = nullptr;
      if (api.easy_getinfo(easy, kInfoContentType, &type) == 0 && type) {
        job->content_type = type;
      }
    } else if (options_.log && code != 0) {
      // The code and libcurl's fixed text for it: no URL, header or body.
      options_.log("http: transfer failed, libcurl code " +
                   base::NumberToString(code) + ": " + api.easy_strerror(code));
    }
    api.easy_cleanup(easy);
    api.slist_free_all(job->headers);
    job->easy = nullptr;
    job->headers = nullptr;
    Complete(std::move(job), ok, static_cast<int>(status));
  };

  auto start = [&](std::unique_ptr<Job> job) {
    const HttpRequest& request = job->request;
    void* easy = api.easy_init();
    if (!easy) {
      Complete(std::move(job), false, 0);
      return;
    }
    job->easy = easy;
    // A stream never follows a redirect (phi_host.proto,
    // OpenInvalidationStream).
    bool follow = request.method == "GET" && !job->stream;
    for (const auto& header : request.headers) {
      job->headers = api.slist_append(
          job->headers, (header.first + ": " + header.second).c_str());
      // Only these headers are safe to send to wherever a redirect points;
      // any other may carry a credential (Authorization, Cookie, a key).
      const std::string name = Lower(header.first);
      if (name != "accept" && name != "accept-language" &&
          name != "cache-control" && name != "pragma") {
        follow = false;
      }
    }
    // No "Expect: 100-continue" round trip for a large body.
    job->headers = api.slist_append(job->headers, "Expect:");
    bool ok = true;
    ok = ok && Set(api, easy, kOptNoSignal, 1L);
    ok = ok && Set(api, easy, kOptNoProgress, 1L);
    ok = ok && Set(api, easy, kOptUrl, request.url.c_str());
    ok = ok && Set(api, easy, kOptUserAgent, options_.user_agent.c_str());
    ok = ok &&
         Set(api, easy, kOptWriteFunction,
             reinterpret_cast<void*>(job->stream ? &WriteStream : &WriteBody));
    ok = ok && Set(api, easy, kOptWriteData, static_cast<void*>(job.get()));
    ok = ok && Set(api, easy, kOptHeaderFunction,
                   reinterpret_cast<void*>(job->stream ? &ReadStreamHeader
                                                       : &ReadHeader));
    ok = ok && Set(api, easy, kOptHeaderData, static_cast<void*>(job.get()));
    ok = ok && Set(api, easy, kOptSuppressConnectHeaders, 1L);
    ok = ok && Set(api, easy, kOptProtocols, kProtoHttp | kProtoHttps);
    ok = ok && Set(api, easy, kOptRedirProtocols, kProtoHttps);
    ok = ok && Set(api, easy, kOptHttpVersion, kHttpVersion11);
    ok = ok && Set(api, easy, kOptSslVersion, kSslVersionTls12);
    // Request headers go to the origin only, never in a proxy's CONNECT
    // (libcurl's default, here stated).
    ok = ok && Set(api, easy, kOptHeaderOpt, kHeaderSeparate);
    size_t ignored = 0;
    if (SchemeOf(request.url, &ignored) == Scheme::kHttp) {
      // Plain http is allowed to loopback only; a bearer token in clear text
      // never goes to a proxy.
      ok = ok && Set(api, easy, kOptNoProxy, "*");
    }
    // Never off: the chain and the host name.
    ok = ok && Set(api, easy, kOptSslVerifyPeer, 1L);
    ok = ok && Set(api, easy, kOptSslVerifyHost, 2L);
    if (!options_.ca_file.empty()) {
      ok = ok && Set(api, easy, kOptCaInfo, options_.ca_file.c_str());
    }
    ok = ok && Set(api, easy, kOptTimeoutMs,
                   static_cast<long>(options_.total_timeout_ms));
    ok = ok && Set(api, easy, kOptConnectTimeoutMs,
                   static_cast<long>(options_.connect_timeout_ms));
    ok = ok && Set(api, easy, kOptMaxFileSizeLarge,
                   static_cast<int64_t>(job->max_bytes));
    ok = ok && Set(api, easy, kOptFollowLocation, follow ? 1L : 0L);
    ok = ok && Set(api, easy, kOptMaxRedirs,
                   static_cast<long>(options_.max_redirects));
    ok = ok && Set(api, easy, kOptHttpHeader, job->headers);
    if (!request.body.empty() || request.has_body || request.method == "POST") {
      ok = ok && Set(api, easy, kOptPost, 1L);
      ok = ok && Set(api, easy, kOptPostFields, request.body.c_str());
      ok = ok && Set(api, easy, kOptPostFieldSizeLarge,
                     static_cast<int64_t>(request.body.size()));
    }
    if (request.method != "GET" && request.method != "POST") {
      ok = ok && Set(api, easy, kOptCustomRequest, request.method.c_str());
    }
    if (!ok || api.multi_add_handle(multi_, easy) != 0) {
      api.easy_cleanup(easy);
      api.slist_free_all(job->headers);
      job->easy = nullptr;
      job->headers = nullptr;
      Complete(std::move(job), false, 0);
      return;
    }
    job->quiet_since = std::chrono::steady_clock::now();
    active[easy] = std::move(job);
  };

  // The idle limit: a transfer past its connect phase that moved no byte
  // (head, body, upload) for idle_timeout_ms is ended.
  auto end_idle = [&] {
    if (options_.idle_timeout_ms <= 0) {
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto limit = std::chrono::milliseconds(options_.idle_timeout_ms);
    std::vector<void*> idle;
    for (const auto& [easy, job] : active) {
      int64_t connected = 0;
      int64_t uploaded = 0;
      if (api.easy_getinfo(easy, kInfoPretransferTime, &connected) != 0 ||
          connected == 0) {
        job->quiet_since = now;  // Still connecting: the connect limit's.
        continue;
      }
      api.easy_getinfo(easy, kInfoSizeUpload, &uploaded);
      const int64_t moved = static_cast<int64_t>(job->header_bytes) +
                            static_cast<int64_t>(job->body.size()) +
                            static_cast<int64_t>(job->streamed) + uploaded;
      if (moved != job->moved) {
        job->moved = moved;
        job->quiet_since = now;
      } else if (now - job->quiet_since >= limit) {
        idle.push_back(easy);
      }
    }
    for (void* easy : idle) {
      if (options_.log) {
        options_.log("http: no data for " +
                     base::NumberToString(options_.idle_timeout_ms) + " ms");
      }
      finish(easy, false, 0);
    }
  };

  for (;;) {
    std::vector<std::unique_ptr<Job>> jobs;
    std::vector<uint64_t> cancels;
    bool stop;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      jobs.swap(new_jobs_);
      cancels.swap(cancels_);
      stop = stop_;
      if (stop) {
        new_jobs_ = std::move(jobs);  // Counted by the destructor.
        jobs.clear();
      }
    }
    if (stop) {
      break;
    }
    for (auto& job : jobs) {
      start(std::move(job));
    }
    for (uint64_t id : cancels) {
      for (auto& [easy, job] : active) {
        if (job->id != id) {
          continue;
        }
        if (job->stream) {
          // A cancelled stream reports nothing more.
          void* handle = easy;
          void* headers = job->headers;
          api.multi_remove_handle(multi_, handle);
          api.easy_cleanup(handle);
          api.slist_free_all(headers);
          active.erase(handle);
        } else {
          finish(easy, false, 0);
        }
        break;
      }
    }
    int running = 0;
    api.multi_perform(multi_, &running);
    int queued = 0;
    while (auto* raw =
               static_cast<Msg*>(api.multi_info_read(multi_, &queued))) {
      if (raw->msg == kMsgDone) {
        const int result = raw->data.result;
        finish(raw->easy, result == 0, result);
      }
    }
    end_idle();
    api.multi_poll(multi_, nullptr, 0, 1000, nullptr);
  }
  for (auto& [easy, job] : active) {
    api.multi_remove_handle(multi_, easy);
    api.easy_cleanup(easy);
    api.slist_free_all(job->headers);
    ++dropped_;
  }
  active.clear();
}

}  // namespace phi_client
