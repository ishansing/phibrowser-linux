// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SYNC_HTTP_PORT_H_
#define CLIENT_STORE_DATA_CORE_SYNC_HTTP_PORT_H_

#include <functional>
#include <memory>
#include <string>

#include "client/curl_http_client.h"
#include "client/store/data_core/sync_token_source.h"
#include "datacore/sync/ports.h"

namespace phi_client {

// The limits of every sync request (as Mac DataCoreHTTP.swift:97-99,119): 10 s
// to connect, ended when no byte moved for 45 s, no limit on the whole request;
// answers up to 16 MiB (the core's message limit). The log is
// ProductHttpOptions()'s. `idle_timeout_ms` is the tests' way to a shorter
// no-data limit.
inline constexpr int kSyncIdleTimeoutMs = 45000;
CurlHttpOptions SyncHttpOptions(int idle_timeout_ms = kSyncIdleTimeoutMs);

// The core's `http` effect on the platform (Mac DataCoreHTTP.answer,
// DataCoreHTTP.swift:145-169): the request goes to SyncUrl(base_url, path) with
// the kernel's header fields and the account's bearer token; no token, or a
// path that is no path, answers "no response" and sends nothing. The answer is
// passed on as it came: the status (no filter: the kernel's), the body, every
// Date and Retry-After field; a transport failure (no connection, the connect
// or no-data limit, an answer over the read limit) is "no response". A 401
// drops exactly the token that was sent (SyncTokenSource::Invalidate) and is
// passed on; there is no retry (phi_host.proto HttpRequest: "follows no rule of
// its own about the answer"). `note`, when set, gets one line per request as
// Mac's (DataCoreHTTP.swift:171-187): its method, its path without the query,
// the outcome and the milliseconds of the token and of the request; never the
// token, the query, a header or a body.
//
// Threads: Send on any thread (the kernel's sequence). `done` runs once: on
// the client's I/O thread, on the thread that answered the token, or inside
// Send; never under the port's lock. `note` may be called from those
// threads, under the port's lock: it must not call into the port. `client` is
// in the mode without a channel. The port may be destroyed on any thread but
// the client's I/O thread; after its destructor returned, nothing it started
// touches `tokens`, `client` or `note`, and the `done` of a request still
// under way is dropped (the kernel drops late answers; Mac does not cancel
// at close either, DataCoreEffects.swift:80-84). `tokens` and `client`
// outlive the port.
class SyncHttpPort : public phi_datacore::sync::HttpPort {
 public:
  SyncHttpPort(std::string base_url,
               SyncTokenSource* tokens,
               CurlHttpClient* client,
               std::function<void(const std::string&)> note);
  ~SyncHttpPort() override;
  SyncHttpPort(const SyncHttpPort&) = delete;
  SyncHttpPort& operator=(const SyncHttpPort&) = delete;

  void Send(phi_datacore::sync::HttpCall call,
            std::function<void(phi_datacore::sync::HttpResult)> done) override;

  struct Shared;  // What the requests under way share with the port.

 private:
  std::shared_ptr<Shared> shared_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_SYNC_HTTP_PORT_H_
