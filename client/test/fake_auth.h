// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_AUTH_H_
#define CLIENT_TEST_FAKE_AUTH_H_

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/http_client.h"
#include "client/secret_store.h"

namespace phi_client {

// An HttpClient that records every request. A test either queues the answers
// (each Send takes the next one and calls back before it returns) or holds
// the calls (`hold`) and answers them later, in any order, to see how stale
// answers are treated.
class FakeHttp : public HttpClient {
 public:
  struct Call {
    HttpRequest request;
    std::function<void(HttpResponse)> done;
  };
  void Send(const HttpRequest& request,
            std::function<void(HttpResponse)> done) override {
    requests.push_back(request);
    if (hold) {
      held.push_back({request, std::move(done)});
      return;
    }
    HttpResponse response;
    if (!answers.empty()) {
      response = answers.front();
      answers.pop_front();
    }
    done(response);  // Synchronously, as the interface allows.
  }
  void Answer(HttpResponse response) { answers.push_back(std::move(response)); }
  static HttpResponse Ok(const std::string& body) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = 200;
    r.body = body;
    return r;
  }
  static HttpResponse Status(int status, const std::string& body) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = status;
    r.body = body;
    return r;
  }
  static HttpResponse Offline() { return HttpResponse(); }
  // Answers the held call number `index`.
  void Release(size_t index, HttpResponse response) {
    auto done = std::move(held[index].done);
    done(std::move(response));
  }

  bool hold = false;
  std::vector<HttpRequest> requests;
  std::vector<Call> held;
  std::deque<HttpResponse> answers;
};

// A SecretStore in memory that can be told to fail.
class FakeSecrets : public SecretStore {
 public:
  bool Save(const std::string& name, const std::string& value) override {
    ++saves;
    if (fail_saves) {
      return false;
    }
    values[name] = value;
    return true;
  }
  std::optional<std::string> Load(const std::string& name) override {
    auto it = values.find(name);
    if (it == values.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  bool Remove(const std::string& name) override {
    ++removes;
    if (fail_removes) {
      return false;
    }
    values.erase(name);
    return true;
  }
  std::map<std::string, std::string> values;
  bool fail_saves = false;
  bool fail_removes = false;
  int saves = 0;
  int removes = 0;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_AUTH_H_
