// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_http_port.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "client/auth_wiring.h"
#include "client/curl_http_client.h"
#include "client/http_client.h"
#include "client/store/data_core/sync_token_source.h"
#include "client/sync_endpoint.h"
#include "datacore/sync/ports.h"

namespace phi_client {

using phi_datacore::sync::HttpCall;
using phi_datacore::sync::HttpResult;

CurlHttpOptions SyncHttpOptions(int idle_timeout_ms) {
  CurlHttpOptions options = ProductHttpOptions();
  options.connect_timeout_ms = 10000;
  options.idle_timeout_ms = idle_timeout_ms;
  options.total_timeout_ms = 0;
  options.max_response_bytes = size_t{16} * 1024 * 1024;
  return options;
}

// The lock is held while a request is handed to the client, so that the
// destructor cannot return in between; `done` always runs after it is let
// go.
struct SyncHttpPort::Shared {
  std::mutex mutex;
  bool alive = true;
  std::string base_url;
  SyncTokenSource* tokens = nullptr;
  CurlHttpClient* client = nullptr;
  std::function<void(const std::string&)> note;
};

namespace {

using Clock = std::chrono::steady_clock;

int64_t WholeMs(Clock::time_point from, Clock::time_point to) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(to - from)
      .count();
}

// One request under way.
struct Request {
  std::string method;
  std::string path;  // Without the query: for the note only.
  HttpRequest http;
  std::string token;
  std::function<void(HttpResult)> done;
  Clock::time_point asked;
  Clock::time_point token_at;
  // The thread inside the client's Send, while it is there: a request the
  // client refuses completes inside Send, on that thread, and its answer
  // waits here until the lock is let go.
  std::atomic<std::thread::id> sending;
  std::optional<HttpResponse> answered_inside_send;
};

// Mac DataCoreHTTP.timing (DataCoreHTTP.swift:171-187). Under the lock.
void Note(const SyncHttpPort::Shared& shared,
          const Request& request,
          const std::string& outcome,
          Clock::time_point answered) {
  if (shared.note) {
    shared.note("http " + request.method + " " + request.path + ": " + outcome +
                ", token " +
                std::to_string(WholeMs(request.asked, request.token_at)) +
                " ms, request " +
                std::to_string(WholeMs(request.token_at, answered)) + " ms");
  }
}

// What the kernel is told of `response`, with the 401 rule and the note.
// Under the lock, the port alive.
HttpResult Settle(const SyncHttpPort::Shared& shared,
                  const Request& request,
                  HttpResponse response) {
  const Clock::time_point answered = Clock::now();
  HttpResult result;
  // A transport failure (no connection, a limit, an answer over the read
  // limit, a refused request) is "no response" (phi_host.proto HttpAnswer).
  if (response.transport_ok) {
    result.responded = true;
    result.status = static_cast<uint32_t>(response.status);
    result.body = std::move(response.body);
    result.date = std::move(response.date);
    result.retry_after = std::move(response.retry_after);
  }
  if (result.responded && result.status == 401) {
    // The token that got the 401 goes; the answer is passed on and nothing is
    // sent again.
    shared.tokens->Invalidate(request.token);
  }
  Note(shared, request,
       result.responded ? "status " + std::to_string(result.status) + ", " +
                              std::to_string(result.body.size()) + " bytes"
                        : "no response",
       answered);
  return result;
}

void Answer(Request& request, HttpResult result) {
  std::function<void(HttpResult)> done = std::move(request.done);
  done(std::move(result));
}

// On the client's I/O thread.
void OnAnswer(const std::shared_ptr<SyncHttpPort::Shared>& shared,
              const std::shared_ptr<Request>& request,
              HttpResponse response) {
  HttpResult result;
  {
    std::lock_guard<std::mutex> lock(shared->mutex);
    if (!shared->alive) {
      return;
    }
    result = Settle(*shared, *request, std::move(response));
  }
  Answer(*request, std::move(result));
}

void OnToken(const std::shared_ptr<SyncHttpPort::Shared>& shared,
             const std::shared_ptr<Request>& request,
             std::string token) {
  request->token_at = Clock::now();
  std::unique_lock<std::mutex> lock(shared->mutex);
  if (!shared->alive) {
    return;
  }
  if (token.empty()) {
    // Mac DataCoreHTTP.swift:151-156: no token, nothing sent.
    Note(*shared, *request, "not sent", request->token_at);
    lock.unlock();
    Answer(*request, HttpResult());
    return;
  }
  HttpRequest http = std::move(request->http);
  http.headers.emplace_back("Authorization", "Bearer " + token);
  request->token = std::move(token);
  request->sending = std::this_thread::get_id();
  shared->client->Send(http, [shared, request](HttpResponse response) {
    if (request->sending.load() == std::this_thread::get_id()) {
      request->answered_inside_send = std::move(response);
      return;
    }
    OnAnswer(shared, request, std::move(response));
  });
  request->sending = std::thread::id();
  std::optional<HttpResponse> inside = std::move(request->answered_inside_send);
  if (!inside.has_value()) {
    return;
  }
  HttpResult result = Settle(*shared, *request, std::move(inside).value());
  lock.unlock();
  Answer(*request, std::move(result));
}

}  // namespace

SyncHttpPort::SyncHttpPort(std::string base_url,
                           SyncTokenSource* tokens,
                           CurlHttpClient* client,
                           std::function<void(const std::string&)> note)
    : shared_(std::make_shared<Shared>()) {
  shared_->base_url = std::move(base_url);
  shared_->tokens = tokens;
  shared_->client = client;
  shared_->note = std::move(note);
}

SyncHttpPort::~SyncHttpPort() {
  std::lock_guard<std::mutex> lock(shared_->mutex);
  shared_->alive = false;
}

void SyncHttpPort::Send(HttpCall call, std::function<void(HttpResult)> done) {
  auto request = std::make_shared<Request>();
  request->asked = Clock::now();
  request->token_at = request->asked;
  request->method = call.method;
  request->path = call.path.substr(0, call.path.find('?'));
  request->done = std::move(done);
  const std::string url = SyncUrl(shared_->base_url, call.path);
  if (url.empty()) {
    // The kernel refuses such a path already; nothing is sent and no token
    // is asked for.
    {
      std::lock_guard<std::mutex> lock(shared_->mutex);
      Note(*shared_, *request, "not sent", request->asked);
    }
    Answer(*request, HttpResult());
    return;
  }
  request->http.method = std::move(call.method);
  request->http.url = url;
  request->http.headers = std::move(call.headers);
  // The body is sent exactly when the call has one, also with no bytes.
  if (call.body) {
    request->http.body = std::move(*call.body);
    request->http.has_body = true;
  }
  shared_->tokens->Get([shared = shared_, request](std::string token) {
    OnToken(shared, request, std::move(token));
  });
}

}  // namespace phi_client
