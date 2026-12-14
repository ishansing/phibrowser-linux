// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_HTTP_CLIENT_H_
#define CLIENT_HTTP_CLIENT_H_

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace phi_client {

// One HTTPS round trip, as much as the account code needs of Windows
// PhiHttpRequest (phibrowser-win phi_http.h): a method, a URL, headers and a
// body in, a status and a body out. The implementation is the system's
// libcurl, loaded at run time (curl_http_client.h).
struct HttpRequest {
  std::string method;  // "GET", "POST", "PUT", "PATCH", "DELETE".
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  // True sends `body` even when it is empty (Content-Length: 0), for a PUT
  // or PATCH whose body is present but has no bytes. A non-empty body, and
  // any POST, are always sent.
  bool has_body = false;
};

struct HttpResponse {
  // False when no HTTP answer came (offline, DNS, TLS, timeout); status and
  // body are then empty. A 4xx or 5xx is transport_ok.
  bool transport_ok = false;
  int status = 0;
  std::string body;
  // The answer's Content-Type as it came ("image/png; charset=x"), "" when
  // it had none.
  std::string content_type;
  // Every Date and every Retry-After field of the final answer's head, in
  // order, one value per field, without the spaces and tabs around it
  // (DC phi_host.proto HttpResponse.date, retry_after). Empty when there
  // were none or no answer came.
  std::vector<std::string> date;
  std::vector<std::string> retry_after;
};

class HttpClient {
 public:
  virtual ~HttpClient() = default;
  // Sends the request. `done` is called exactly once, on the UI thread (the
  // real client does its blocking work elsewhere and posts back; a fake may
  // call it before Send returns; CurlHttpClient's mode without a channel
  // calls it on its I/O thread instead), unless the client is destroyed
  // first: after the destructor no `done` is called, so what `done` uses may
  // be destroyed together with the client (CurlHttpClient enforces it).
  virtual void Send(const HttpRequest& request,
                    std::function<void(HttpResponse)> done) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_HTTP_CLIENT_H_
