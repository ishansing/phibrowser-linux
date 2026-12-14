// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_stream_port.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/curl_http_client.h"
#include "client/http_client.h"
#include "client/store/data_core/sync_token_source.h"
#include "client/sync_endpoint.h"
#include "datacore/sync/ports.h"

namespace phi_client {

namespace {

using phi_datacore::sync::HttpCall;
using phi_datacore::sync::StreamEvents;
using phi_datacore::sync::StreamResponseHead;

}  // namespace

CurlHttpOptions SyncStreamOptions() {
  CurlHttpOptions options;
  options.connect_timeout_ms = 10000;
  options.idle_timeout_ms = 45000;
  options.total_timeout_ms = 0;
  return options;
}

// Shared with the callbacks given to the token source and the curl client,
// which hold it weakly.
//
// Locks: |gate| is held around every use of |client| and around the
// destructor, so that the client is never used once the port is gone, and
// so that a Close and the start of the same stream happen one after the
// other. |mutex| guards the rest. Order: |gate| before |mutex|; a curl
// callback (also one run inside OpenStream) takes |mutex| only.
struct SyncStreamPort::State {
  struct Stream {
    std::shared_ptr<StreamEvents> events;
    uint64_t curl_id = 0;  // 0 until the request was handed to the client.
    std::chrono::steady_clock::time_point opened;
  };

  std::string base_url;
  SyncTokenSource* tokens;
  CurlHttpClient* client;
  std::function<void(const std::string&)> note;

  std::mutex gate;
  std::mutex mutex;
  bool dead = false;
  uint64_t next_id = 1;
  std::map<uint64_t, Stream> streams;  // Open and not closed.

  // The events of stream |id| if it is still open, else null. Under
  // |mutex|.
  std::shared_ptr<StreamEvents> EventsOf(uint64_t id) {
    if (dead) {
      return nullptr;
    }
    auto found = streams.find(id);
    return found == streams.end() ? nullptr : found->second.events;
  }

  void Note(const std::string& line) {
    if (note) {
      note(line);
    }
  }

  // The token's answer for stream |id|.
  void Start(uint64_t id,
             const std::string& url,
             HttpCall call,
             const std::string& token,
             const std::weak_ptr<State>& weak);

  // The curl callbacks of stream |id|, sent with |token|: each looks the
  // stream up and reports only while it is open.
  static HttpStreamCallbacks CallbacksFor(const std::weak_ptr<State>& weak,
                                          uint64_t id,
                                          const std::string& token);
};

void SyncStreamPort::State::Start(uint64_t id,
                                  const std::string& url,
                                  HttpCall call,
                                  const std::string& token,
                                  const std::weak_ptr<State>& weak) {
  std::lock_guard<std::mutex> gate_lock(gate);
  std::shared_ptr<StreamEvents> events;
  {
    std::lock_guard<std::mutex> lock(mutex);
    events = EventsOf(id);
    if (!events) {
      return;  // Closed while the token was fetched: nothing is sent.
    }
    if (token.empty()) {
      streams.erase(id);
    }
  }
  if (token.empty()) {
    // No token: not sent (proto StreamOpened.no_response; Mac
    // DataCoreStream.swift:185-192).
    events->OnNoResponse();
    return;
  }
  HttpRequest request;
  request.method = call.method;
  request.url = url;
  request.headers = std::move(call.headers);
  request.headers.emplace_back("Authorization", "Bearer " + token);
  const uint64_t curl_id =
      client->OpenStream(request, CallbacksFor(weak, id, token));
  std::lock_guard<std::mutex> lock(mutex);
  auto found = streams.find(id);
  if (found != streams.end()) {
    found->second.curl_id = curl_id;
  }
}

HttpStreamCallbacks SyncStreamPort::State::CallbacksFor(
    const std::weak_ptr<State>& weak,
    uint64_t id,
    const std::string& token) {
  HttpStreamCallbacks callbacks;
  callbacks.on_head = [weak, id, token](HttpStreamHead head) {
    auto state = weak.lock();
    if (!state) {
      return;
    }
    std::shared_ptr<StreamEvents> events;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      events = state->EventsOf(id);
      if (!events) {
        return;
      }
      if (head.status == 401) {
        // The service refused the token: drop it before the core hears of the
        // head (as the HTTP port does). Under the lock: the destructor waits
        // for it.
        state->tokens->Invalidate(token);
      }
      state->Note("sync stream: head " + base::NumberToString(head.status));
    }
    StreamResponseHead out;
    out.status = static_cast<uint32_t>(head.status);
    out.content_type = std::move(head.content_type);
    out.date = std::move(head.date);
    out.retry_after = std::move(head.retry_after);
    events->OnHead(std::move(out));
  };
  callbacks.on_bytes = [weak, id](std::string bytes) {
    auto state = weak.lock();
    if (!state) {
      return;
    }
    std::shared_ptr<StreamEvents> events;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      events = state->EventsOf(id);
    }
    if (events) {
      events->OnBytes(std::move(bytes));
    }
  };
  callbacks.on_end = [weak, id](bool headed) {
    auto state = weak.lock();
    if (!state) {
      return;
    }
    std::shared_ptr<StreamEvents> events;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      events = state->EventsOf(id);
      if (!events) {
        return;
      }
      const auto lasted = std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::steady_clock::now() - state->streams[id].opened);
      state->streams.erase(id);
      state->Note("sync stream: ended after " +
                  base::NumberToString(lasted.count()) + " s");
    }
    // Mac DataCoreStream.swift:120-125: ended after a head, else no
    // response.
    if (headed) {
      events->OnEnded();
    } else {
      events->OnNoResponse();
    }
  };
  return callbacks;
}

SyncStreamPort::SyncStreamPort(std::string base_url,
                               SyncTokenSource* tokens,
                               CurlHttpClient* client,
                               std::function<void(const std::string&)> note)
    : state_(std::make_shared<State>()) {
  state_->base_url = std::move(base_url);
  state_->tokens = tokens;
  state_->client = client;
  state_->note = std::move(note);
}

SyncStreamPort::~SyncStreamPort() {
  std::vector<uint64_t> started;
  std::lock_guard<std::mutex> gate_lock(state_->gate);
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->dead = true;
    for (const auto& [id, stream] : state_->streams) {
      if (stream.curl_id != 0) {
        started.push_back(stream.curl_id);
      }
    }
    state_->streams.clear();
  }
  for (uint64_t curl_id : started) {
    state_->client->Cancel(curl_id);
  }
}

uint64_t SyncStreamPort::Open(HttpCall call,
                              std::shared_ptr<StreamEvents> events) {
  uint64_t id;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    id = state_->next_id++;
  }
  // The URL as for every sync request (Mac DataCoreHTTP.swift:20-27).
  const std::string url = SyncUrl(state_->base_url, call.path);
  if (url.empty()) {
    events->OnNoResponse();
    return id;
  }
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    State::Stream& stream = state_->streams[id];
    stream.events = std::move(events);
    stream.opened = std::chrono::steady_clock::now();
  }
  // The token per open, as Mac fetches it (DataCoreStream.swift:184-185).
  std::weak_ptr<State> weak = state_;
  state_->tokens->Get([weak, id, url, call = std::move(call)](
                          const std::string& token) mutable {
    if (auto state = weak.lock()) {
      state->Start(id, url, std::move(call), token, weak);
    }
  });
  return id;
}

void SyncStreamPort::Close(uint64_t id) {
  std::lock_guard<std::mutex> gate_lock(state_->gate);
  uint64_t curl_id = 0;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    auto found = state_->streams.find(id);
    if (found == state_->streams.end()) {
      return;
    }
    curl_id = found->second.curl_id;
    state_->streams.erase(found);
  }
  if (curl_id != 0) {
    state_->client->Cancel(curl_id);
  }
}

}  // namespace phi_client
