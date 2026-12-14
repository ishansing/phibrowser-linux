// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SYNC_STREAM_PORT_H_
#define CLIENT_STORE_DATA_CORE_SYNC_STREAM_PORT_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "client/curl_http_client.h"
#include "client/store/data_core/sync_token_source.h"
#include "datacore/sync/ports.h"

namespace phi_client {

// The options of the invalidation stream's own CurlHttpClient (as Mac): 10 s to
// connect, the stream ends when no byte (not even a heartbeat) came for 45 s
// (phibrowser-mac Sources/DataCore/DataCoreStream.swift:163,
// DataCoreHTTP.swift:99), and no limit on the whole connection (the service
// ends a healthy stream itself within 300 s). No retry: reconnecting is the
// core's.
CurlHttpOptions SyncStreamOptions();

// The platform's StreamPort (datacore/sync/ports.h): each Open fetches the
// account's bearer token, then sends the kernel's GET to the sync host
// through a CurlHttpClient in the mode without a channel, and maps its
// callbacks onto the kernel's StreamEvents (Mac DataCoreStream.swift:
// 102-125, 171-213).
//
// Threads. Open and Close run on the kernel's sequence; the token's answer
// comes on any thread (the UI thread in the product); the stream's events
// come from the curl client's I/O thread. After Close(id) returned, no
// event of that id is reported, but for one that was already being
// reported. A Close that comes while the token is fetched starts nothing.
// A head of 401 drops the token it was sent with (Invalidate) before it is
// reported. The token source and the curl client outlive the port; the
// destructor cancels every open stream, and a token or curl callback that
// comes later does nothing.
//
// Locks. Invalidate and |note| are called with the port's lock held (so
// that the destructor waits for them), and the token's answer takes that
// lock. So the token source must not run Get's `done` while it holds a
// lock that Invalidate takes, and neither Invalidate nor |note| may call
// the port or wait for a thread that does.
class SyncStreamPort : public phi_datacore::sync::StreamPort {
 public:
  // |base_url| is the sync host's ("https://host[/prefix]"); the kernel's
  // path, query included, is appended. |note|, when set, gets one line when
  // a stream's head came (its status) and one when it ended (how long it
  // lasted): nothing of the token, the query or a header. Mac logs nothing
  // here.
  SyncStreamPort(std::string base_url,
                 SyncTokenSource* tokens,
                 CurlHttpClient* client,
                 std::function<void(const std::string&)> note = {});
  SyncStreamPort(const SyncStreamPort&) = delete;
  SyncStreamPort& operator=(const SyncStreamPort&) = delete;
  ~SyncStreamPort() override;

  uint64_t Open(
      phi_datacore::sync::HttpCall call,
      std::shared_ptr<phi_datacore::sync::StreamEvents> events) override;
  void Close(uint64_t id) override;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_SYNC_STREAM_PORT_H_
