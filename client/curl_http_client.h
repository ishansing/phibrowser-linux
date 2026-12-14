// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CURL_HTTP_CLIENT_H_
#define CLIENT_CURL_HTTP_CLIENT_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "client/curl_api.h"
#include "client/http_client.h"
#include "client/ui_channel.h"

namespace phi_client {

struct CurlHttpOptions {
  // Linux choices, no counterpart on Mac or Windows to copy (Windows takes
  // WinHTTP's defaults, phibrowser-win/client/phi_http.cc:192; Mac's Auth0
  // sessions use 20 s, phibrowser-mac/Sources/UserInterface/Onboarding/
  // AuthManager.swift:681-683; the keys API 45 s, Sources/Sync/Keys/
  // KeyEnvelopeAPIClient.swift:275): 10 s to connect, 30 s for the whole
  // request.
  int connect_timeout_ms = 10000;
  // 0: none (libcurl's meaning).
  int total_timeout_ms = 30000;
  // When not 0: a transfer during which no byte was sent or received for
  // this long ends as a transport failure. Measured from the end of the
  // connect phase (DNS, TCP, TLS, a proxy's CONNECT: the connect limit's);
  // waiting for the answer counts as no data. Checked when the I/O thread
  // wakes, at least once a second, so it may run up to a second over. The
  // sync requests' limit; off for every other client.
  int idle_timeout_ms = 0;
  // phibrowser-win/client/phi_http.h:35: 8 MB, more is a transport failure.
  size_t max_response_bytes = size_t{8} * 1024 * 1024;
  int max_redirects = 5;
  // A PEM bundle that replaces libcurl's default one. Empty in the product;
  // the tests' CA. Verification of the certificate chain and of the host name
  // is always on.
  std::string ca_file;
  std::string user_agent =
      "PhiBrowser-Linux";  // Windows: "PhiBrowser-Win" (phi_http.cc:98).
  std::vector<std::string> sonames = CurlApi::DefaultSonames();
  // Diagnostics: a short text with libcurl's error code. Never a URL, a
  // header or a body (tokens travel in them). Called on the I/O thread and on
  // the thread that calls Send; without a channel, from several threads at
  // once.
  std::function<void(const std::string&)> log;
};

// True for what the client may connect to: https anywhere, http only to a
// loopback host (127.0.0.1, localhost, [::1]); no credentials in the URL; no
// other scheme. Windows' stream client has the same loopback exception
// (phibrowser-win/client/phi_sync_invalidation_win.cc:126).
bool IsUrlAllowed(const std::string& url);

// The head of a streamed answer: its status and
// every Content-Type, Date and Retry-After field, one value each, in their
// order, trimmed (phi_host.proto, StreamHead).
struct HttpStreamHead {
  int status = 0;
  std::vector<std::string> content_type;
  std::vector<std::string> date;
  std::vector<std::string> retry_after;
};

// What a streamed request reports, on the I/O thread, in this order.
struct HttpStreamCallbacks {
  // Once, when the final head ended (a 1xx head is skipped).
  std::function<void(HttpStreamHead)> on_head;
  // Each read of the body, as it came, after on_head.
  std::function<void(std::string)> on_bytes;
  // Once, last: the transfer ended or failed; |headed| says whether
  // on_head ran. Not after a Cancel.
  std::function<void(bool headed)> on_end;
};

// The HttpClient port over libcurl's multi interface. One I/O thread, any
// number of requests in flight. Never blocks the calling thread: Send
// returns at once; `done` runs once: on the UI thread, through the channel,
// or, in the mode without a channel, on the I/O thread.
//
// Redirects are followed only for a GET whose headers are all of Accept,
// Accept-Language, Cache-Control and Pragma (any other header may carry a
// credential that libcurl would send on to the new host), to https, at most
// max_redirects (Windows: a request with Authorization never follows,
// phibrowser-win/client/phi_http.h:40-42). Cookies are off. Proxy settings
// come from the environment, as libcurl reads them (http_proxy, https_proxy,
// all_proxy, no_proxy). A request whose URL or headers are not acceptable, or
// when libcurl is missing, completes with transport_ok = false.
//
// With a channel: Send, SendCancelable and Cancel are called on the UI thread
// only (they take a hold on the channel, which is UI-thread-only).
//
// Without a channel (the sync requests): Send,
// SendCancelable and Cancel may be called from any thread, but not while the
// destructor runs. An accepted request's `done` runs on the I/O thread, never
// inside Send; a request refused before it is sent (see above) completes
// inside Send. `done` must not destroy the client (the destructor joins the
// thread `done` runs on), and it should return quickly: while it runs, no
// other transfer of the client moves.
//
// After the destructor has run, no `done` is called: not for a request in
// flight, and not for an answer that had already been queued on the channel
// (a liveness flag, checked on the UI thread, drops it). So a caller may
// destroy what `done` uses together with the client.
class CurlHttpClient : public HttpClient {
 public:
  // `channel` outlives this object. UI thread.
  CurlHttpClient(UiChannel* channel, CurlHttpOptions options);
  // The mode without a channel. Any thread.
  explicit CurlHttpClient(CurlHttpOptions options);
  // Cancels every request in flight and joins the I/O thread. Their `done`
  // is not called. With a channel: UI thread; without: any thread but the
  // I/O thread.
  ~CurlHttpClient() override;

  bool available() const { return api_ != nullptr; }
  // Why it is not, when it is not.
  const std::string& unavailable_reason() const { return reason_; }
  // "libcurl 8.5.0 (OpenSSL/3.0.13)", or "" when not available.
  std::string Describe() const;

  void Send(const HttpRequest& request,
            std::function<void(HttpResponse)> done) override;
  // As Send; the id goes to Cancel.
  uint64_t SendCancelable(const HttpRequest& request,
                          std::function<void(HttpResponse)> done);
  // The thread Send may be called on. The request completes with
  // transport_ok = false unless its answer is already on its way; `done`
  // still runs once. No effect on an unknown or finished id.
  void Cancel(uint64_t id);

  // A streamed request (the invalidation stream),
  // in the mode without a channel only. The head is reported as soon as it
  // ended and every read of the body as it came: nothing is kept and
  // max_response_bytes does not apply. A redirect is never followed (a 3xx
  // is a head like any other). The instance's time limits apply. A request
  // that is not acceptable (as Send's), or one on a client with a channel,
  // ends inside OpenStream with on_end(false). Cancel(id), from any thread:
  // once the I/O thread handled it, no callback of the stream runs (one
  // that is running while Cancel is called may finish); the destructor ends
  // every stream the same way. The callbacks must return quickly (no other
  // transfer of the client moves meanwhile) and must not destroy the
  // client.
  uint64_t OpenStream(const HttpRequest& request,
                      HttpStreamCallbacks callbacks);

 public:
  struct Job;  // Named for the write callback only.

 private:
  // Whether a request may be sent at all (URL, method, headers, libcurl).
  bool Acceptable(const HttpRequest& request) const;
  void Loop();
  void Complete(std::unique_ptr<Job> job, bool transport_ok, int status);

  UiChannel* channel_;  // Null in the mode without a channel.
  CurlHttpOptions options_;
  std::shared_ptr<const CurlApi> api_;
  std::string reason_;
  void* multi_ = nullptr;

  std::mutex mutex_;
  std::vector<std::unique_ptr<Job>> new_jobs_;
  std::vector<uint64_t> cancels_;
  bool stop_ = false;
  size_t dropped_ = 0;  // Written by the I/O thread, read after the join.
  std::atomic<uint64_t> next_id_{1};
  std::thread thread_;
  // False once the destructor has begun; completions already queued on the
  // channel check it before they call `done`.
  std::shared_ptr<std::atomic<bool>> alive_ =
      std::make_shared<std::atomic<bool>>(true);
};

}  // namespace phi_client

#endif  // CLIENT_CURL_HTTP_CLIENT_H_
